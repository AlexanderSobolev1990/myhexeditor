//----------------------------------------------------------------------------------------------------------------------
/// \file main.cpp
/// \brief Консольный интерфейс редактора: потоковая обработка без Qt и рабочего стола

#include "analysis/analysis.hpp"

#include <algorithm>
#include <csignal>
#include <iostream>
#include <map>
#include <set>

using namespace MyHexEditor;

namespace
{
volatile std::sig_atomic_t interrupted = 0;
void interrupt(int)
{
    interrupted = 1;
}

const char *help = R"(myhexeditor-cli — binary file tools (C++14, no Qt)
Usage: myhexeditor-cli COMMAND FILE [SECOND_FILE] [OPTIONS]

Commands:
  info                  Show file size
  dump                  Hexadecimal dump (default: first 256 bytes)
  find                  Stream matching offsets; --hex or --text
  compare               Stream difference ranges; exit 1 when files differ
  hash                  Calculate --algorithm (default sha256; also crc32)
  interpret             Decode integers and floats at --offset
  disassemble           Decode x86 instructions; --bits 16|32|64
  patch                 Overwrite bytes with --hex
  insert                Insert --hex or --input FILE
  delete                Delete --length bytes
  fill                  Fill --length bytes with repeating --hex pattern
  replace               Replace all --hex/--text matches with --with HEX
  extract               Save the selected range
  xor                   Export XOR view using --hex key
  tags                  List wxHexEditor TAG ranges; --input TAG_FILE
  recover               Recover SESSION_DIRECTORY into --output FILE
  sessions              List recovery sessions

Options:
  --offset N            Decimal or 0x-prefixed address (default 0)
  --length N            Range length (default: remainder, except dump)
  --output FILE         Write result to a different file
  --in-place            Explicitly permit replacing the input file atomically
  --force               Permit overwriting an existing --output file
  --backward            Search from the end of the selected range
  --ignore-case         ASCII case-insensitive text search
  --limit N             Stop after N results (default unlimited)
  --json                Emit newline-delimited JSON records
  --big-endian          Interpret values in big-endian order

No input file is modified without --in-place. Saves use a temporary file.
Read-only block devices can be dumped, searched, hashed or copied with extract.
Exit status: 0 success, 1 differences/no matches, 2 error, 130 interrupted.
)";

std::string json(const std::string &value)
{
    std::string out = "\"";
    static const char digits[] = "0123456789abcdef";
    for( char raw : value ) {
        const auto c = static_cast<unsigned char>(raw);
        if( c == '"' || c == '\\' ) {
            out += '\\';
            out += static_cast<char>(c);
        } else if( c < 32 ) {
            out += "\\u00";
            out += digits[c >> 4];
            out += digits[c & 15];
        } else {
            out += static_cast<char>(c);
        }
    }
    return out + '"';
}

struct Arguments
{
    std::string command;
    std::vector<std::string> files;
    std::map<std::string, std::string> options;
    Arguments(int argc, char **argv)
    {
        if( argc < 2 ) {
            throw Error("Missing command; use --help");
        }
        command = argv[1];
        const std::set<std::string> flags = {"in-place", "force", "backward", "ignore-case", "json", "big-endian"};
        const std::set<std::string> values = {"offset",    "length", "output", "hex",   "text",
                                              "algorithm", "bits",   "limit",  "input", "with"};
        bool positional = false;
        for( int i = 2; i < argc; ++i ) {
            std::string value = argv[i];
            if( value == "--" && !positional ) {
                positional = true;
                continue;
            }
            if( !positional && value.compare(0, 2, "--") == 0 ) {
                const auto name = value.substr(2);
                if( options.count(name) ) {
                    throw Error("Duplicate option: " + value);
                }
                if( flags.count(name) ) {
                    options[name] = "1";
                } else if( values.count(name) ) {
                    if( i + 1 >= argc ) {
                        throw Error("Missing value: " + value);
                    }
                    options[name] = argv[++i];
                } else {
                    throw Error("Unknown option: " + value);
                }
            } else {
                files.push_back(value);
            }
        }
    }
    bool has(const std::string &name) const
    {
        return options.count(name) != 0;
    }
    std::string get(const std::string &name, const std::string &fallback = {}) const
    {
        const auto it = options.find(name);
        return it == options.end() ? fallback : it->second;
    }
    Offset number(const std::string &name, Offset fallback = 0) const
    {
        return has(name) ? parseOffset(get(name)) : fallback;
    }
    Search pattern() const
    {
        if( has("hex") == has("text") ) {
            throw Error("Specify exactly one of --hex and --text");
        }
        Search search;
        if( has("hex") ) {
            search = parseSearchHex(get("hex"));
        } else {
            const auto text = get("text");
            search.bytes = Bytes(text.begin(), text.end());
        }
        search.caseInsensitive = has("ignore-case");
        return search;
    }
    std::string destination() const
    {
        if( has("output") == has("in-place") ) {
            throw Error("Specify exactly one of --output FILE and --in-place");
        }
        const auto path = has("in-place") ? files.at(0) : get("output");
        struct stat target
        {
        }, source{};
        const bool exists = ::stat(path.c_str(), &target) == 0;
        const bool same = exists && ::stat(files.at(0).c_str(), &source) == 0 && source.st_dev == target.st_dev &&
                          source.st_ino == target.st_ino;
        if( same && !has("in-place") ) {
            throw Error("Output aliases the input; use --in-place explicitly");
        }
        if( exists && !has("in-place") && !has("force") ) {
            throw Error("Output exists; use --force to overwrite");
        }
        return path;
    }
};
} // namespace

int main(int argc, char **argv)
{
    try {
        if( argc == 1 || (argc == 2 && std::string(argv[1]) == "--help") ) {
            std::cout << help;
            return 0;
        }
        if( argc == 2 && std::string(argv[1]) == "--version" ) {
            std::cout << "myhexeditor-cli " MYHEXEDITOR_VERSION "\n";
            return 0;
        }
        std::signal(SIGINT, interrupt);
        std::signal(SIGTERM, interrupt);
        const Arguments args(argc, argv);
        const auto &command = args.command;
        Task task;
        task.progress = [](Offset, Offset) {
            if( interrupted ) {
                throw Cancelled();
            }
        };
        if( command == "sessions" ) {
            for( const auto &path : recoverySessions() ) {
                std::cout << path << '\n';
            }
            return 0;
        }
        if( args.files.size() != (command == "compare" ? 2U : 1U) ) {
            throw Error("Wrong number of file arguments; use --help");
        }
        if( command == "recover" ) {
            if( !args.has("output") || args.has("in-place") ) {
                throw Error("Recovery requires --output FILE");
            }
            const auto destination = args.destination();
            auto document = Document::recover(args.files[0]);
            document->save(destination, task);
            return 0;
        }
        Document document(args.files[0]);
        auto snapshot = document.snapshot();
        const auto offset = args.number("offset");
        checkRange(offset, 0, snapshot.size());
        const auto length = args.number("length", snapshot.size() - offset);
        checkRange(offset, length, snapshot.size());
        if( command == "info" ) {
            if( args.has("json") ) {
                std::cout << "{\"path\":" << json(document.path()) << ",\"size\":" << document.size() << "}\n";
            } else {
                std::cout << document.path() << "\nSize: " << document.size() << " bytes\n";
            }
        } else if( command == "dump" ) {
            Offset remaining = args.has("length") ? length : std::min<Offset>(length, 256);
            Offset at = offset;
            while( remaining ) {
                task.report(at - offset, length);
                const auto count = static_cast<std::size_t>(std::min<Offset>(remaining, 65536));
                std::cout << dump(snapshot, at, count);
                remaining -= count;
                at += count;
            }
        } else if( command == "find" ) {
            const auto pattern = args.pattern();
            const auto limit = args.number("limit", std::numeric_limits<std::int64_t>::max());
            if( limit == 0 ) {
                throw Error("Result limit must be positive");
            }
            Offset found = 0;
            find(
                snapshot, pattern, offset, length,
                [&](Offset match) {
                    if( interrupted ) {
                        throw Cancelled();
                    }
                    if( args.has("json") ) {
                        std::cout << "{\"offset\":" << match << "}\n";
                    } else {
                        std::cout << "0x" << std::hex << match << std::dec << '\n';
                    }
                    return ++found < limit;
                },
                task, args.has("backward"));
            return found ? 0 : 1;
        } else if( command == "compare" ) {
            Snapshot other(std::make_shared<FileSource>(args.files[1]));
            Offset found = 0;
            compare(
                snapshot, other,
                [&](Difference diff) {
                    if( args.has("json") ) {
                        std::cout << "{\"offset\":" << diff.offset << ",\"length\":" << diff.length << "}\n";
                    } else {
                        std::cout << "0x" << std::hex << diff.offset << std::dec << " +" << diff.length << '\n';
                    }
                    return ++found < args.number("limit", std::numeric_limits<std::int64_t>::max());
                },
                task);
            return found ? 1 : 0;
        } else if( command == "hash" ) {
            const auto value = checksum(snapshot, args.get("algorithm", "sha256"), offset, length, task);
            if( args.has("json") ) {
                std::cout << "{\"algorithm\":" << json(args.get("algorithm", "sha256")) << ",\"digest\":" << json(value)
                          << "}\n";
            } else {
                std::cout << value << '\n';
            }
        } else if( command == "interpret" || command == "disassemble" ) {
            const auto count = static_cast<std::size_t>(std::min<Offset>(length, command == "interpret" ? 8 : 65536));
            const auto data = snapshot.read(offset, count);
            std::cout << (command == "interpret"
                              ? interpret(data, args.has("big-endian"))
                              : disassemble(data, offset, static_cast<unsigned>(args.number("bits", 64))));
        } else if( command == "tags" ) {
            if( !args.has("input") ) {
                throw Error("tags requires --input TAG_FILE");
            }
            for( const auto &tag : importTags(args.get("input"), snapshot.size(), offset) ) {
                if( args.has("json") ) {
                    std::cout << "{\"begin\":" << tag.begin << ",\"end\":" << tag.end << ",\"text\":" << json(tag.text)
                              << "}\n";
                } else {
                    std::cout << tag.begin << ".." << tag.end << " " << tag.text << '\n';
                }
            }
        } else if( command == "extract" || command == "xor" ) {
            if( args.has("in-place") ) {
                throw Error("Export requires a separate --output FILE");
            }
            const auto destination = args.destination();
            if( command == "extract" ) {
                document.exportRange(destination, offset, length, task);
            } else {
                atomicExport(xorView(snapshot, parseHex(args.get("hex"))), destination, offset, length, task);
            }
        } else if( command == "patch" || command == "insert" || command == "delete" || command == "fill" ||
                   command == "replace" ) {
            const auto destination = args.destination();
            if( command == "patch" ) {
                const auto data = parseHex(args.get("hex"));
                if( data.empty() ) {
                    throw Error("patch requires nonempty --hex");
                }
                document.replace(offset, data.size(), data);
            } else if( command == "insert" ) {
                if( args.has("hex") == args.has("input") ) {
                    throw Error("insert requires --hex or --input FILE");
                }
                if( args.has("input") ) {
                    document.insertFile(offset, 0, args.get("input"), task);
                } else {
                    document.replace(offset, 0, parseHex(args.get("hex")));
                }
            } else if( command == "delete" || command == "fill" ) {
                if( !args.has("length") ) {
                    throw Error("Operation requires --length");
                }
                if( command == "delete" ) {
                    document.replace(offset, length, {});
                } else {
                    document.fill(offset, length, length, parseHex(args.get("hex")));
                }
            } else {
                if( !args.has("with") ) {
                    throw Error("replace requires --with HEX");
                }
                const auto pattern = args.pattern();
                const auto replacement = parseHex(args.get("with"));
                document.applySnapshot(replaceMatches(snapshot, pattern, replacement, offset, length, task).snapshot);
            }
            if( interrupted ) {
                throw Cancelled();
            }
            document.save(destination, task);
        } else {
            throw Error("Unknown command: " + command);
        }
        if( !std::cout ) {
            throw Error("Cannot write standard output");
        }
        return 0;
    } catch( const Cancelled & ) {
        std::cerr << "Cancelled\n";
        return 130;
    } catch( const std::exception &error ) {
        std::cerr << "myhexeditor-cli: " << error.what() << '\n';
        return 2;
    }
}
