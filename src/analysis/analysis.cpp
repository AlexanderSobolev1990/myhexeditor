//----------------------------------------------------------------------------------------------------------------------
/// \file analysis.cpp
/// \brief Аналитические операции с ограниченными буферами и отменой

#include "analysis.hpp"

#include <algorithm>
#include <bitset>
#include <boost/property_tree/ptree.hpp>
#include <boost/property_tree/xml_parser.hpp>
#include <capstone/capstone.h>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <locale>
#include <openssl/evp.h>
#include <sstream>

namespace myhexeditor
{
namespace
{
constexpr std::int64_t UnixTimeMinimum = -62135596800LL;
constexpr std::int64_t UnixTimeMaximum = 253402300799LL;

std::string utcTimestamp(std::int64_t seconds)
{
    if( seconds < UnixTimeMinimum || seconds > UnixTimeMaximum ) {
        return {};
    }
    const auto timestamp = static_cast<std::time_t>(seconds);
    std::tm utc{};
    if( static_cast<std::int64_t>(timestamp) != seconds || !::gmtime_r(&timestamp, &utc) ) {
        return {};
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setfill('0') << std::setw(4) << utc.tm_year + 1900 << '-' << std::setw(2) << utc.tm_mon + 1 << '-'
        << std::setw(2) << utc.tm_mday << ' ' << std::setw(2) << utc.tm_hour << ':' << std::setw(2) << utc.tm_min << ':'
        << std::setw(2) << utc.tm_sec << " UTC";
    return out.str();
}

int digit(char c)
{
    if( c >= '0' && c <= '9' ) {
        return c - '0';
    }
    if( c >= 'a' && c <= 'f' ) {
        return c - 'a' + 10;
    }
    if( c >= 'A' && c <= 'F' ) {
        return c - 'A' + 10;
    }
    return -1;
}
std::uint8_t folded(std::uint8_t c)
{
    return c >= 'A' && c <= 'Z' ? static_cast<std::uint8_t>(c + ('a' - 'A')) : c;
}
bool matches(const std::uint8_t *data, const Search &pattern)
{
    for( std::size_t i = 0; i < pattern.bytes.size(); ++i ) {
        const auto a = pattern.caseInsensitive ? folded(data[i]) : data[i];
        const auto b = pattern.caseInsensitive ? folded(pattern.bytes[i]) : pattern.bytes[i];
        const auto mask = pattern.mask.empty() ? 0xff : pattern.mask[i];
        if( (a & mask) != (b & mask) ) {
            return false;
        }
    }
    return true;
}

void validateXmlStructure(const std::string &xml)
{
    // RapidXML рекурсивен: ограничить глубину до передачи недоверенного файла парсеру.
    std::vector<std::string> names;
    std::size_t elements = 0;
    for( std::size_t at = 0; (at = xml.find('<', at)) != std::string::npos; ) {
        const auto skip = [&](const char *end, std::size_t from) {
            const auto position = xml.find(end, from);
            if( position == std::string::npos ) {
                throw Error("Truncated TAG XML");
            }
            return position + std::strlen(end);
        };
        if( xml.compare(at, 4, "<!--") == 0 ) {
            at = skip("-->", at + 4);
            continue;
        }
        if( xml.compare(at, 9, "<![CDATA[") == 0 ) {
            at = skip("]]>", at + 9);
            continue;
        }
        if( xml.compare(at, 2, "<?") == 0 ) {
            at = skip("?>", at + 2);
            continue;
        }
        if( xml.compare(at, 2, "<!") == 0 ) {
            throw Error("DTD declarations are not supported in TAG files");
        }
        if( ++elements > 700000 ) {
            throw Error("Too many TAG XML elements");
        }
        const bool closing = xml.compare(at, 2, "</") == 0;
        const auto nameAt = at + (closing ? 2 : 1);
        auto nameEnd = nameAt;
        while( nameEnd < xml.size() && !std::isspace(static_cast<unsigned char>(xml[nameEnd])) && xml[nameEnd] != '/' &&
               xml[nameEnd] != '>' ) {
            ++nameEnd;
        }
        const auto name = xml.substr(nameAt, nameEnd - nameAt);
        char quote = 0;
        auto end = at + 1;
        for( ; end < xml.size(); ++end ) {
            const auto c = xml[end];
            if( quote ) {
                if( c == quote ) {
                    quote = 0;
                }
            } else if( c == '\'' || c == '"' ) {
                quote = c;
            } else if( c == '>' ) {
                break;
            }
        }
        if( end == xml.size() ) {
            throw Error("Truncated TAG XML element");
        }
        auto last = end;
        while( last > at && std::isspace(static_cast<unsigned char>(xml[last - 1])) ) {
            --last;
        }
        const bool empty = last > at && xml[last - 1] == '/';
        if( closing ) {
            if( names.empty() || names.back() != name ) {
                throw Error("Unbalanced TAG XML");
            }
            names.pop_back();
        } else if( !empty ) {
            names.push_back(name);
            if( names.size() > 32 ) {
                throw Error("TAG XML nesting exceeds 32 elements");
            }
        }
        at = end + 1;
    }
    if( !names.empty() ) {
        throw Error("Unbalanced TAG XML");
    }
}

class XorSource final : public Source
{
public:
    XorSource(Snapshot snapshot, Bytes key) : snapshot_(std::move(snapshot)), key_(std::move(key)) {}
    Offset size() const override
    {
        return snapshot_.size();
    }
    std::string path() const override
    {
        return {};
    }
    void verify() const override
    {
        snapshot_.verify();
    }
    bool references(dev_t device, ino_t inode) const override
    {
        return snapshot_.references(device, inode);
    }
    void read(Offset offset, std::uint8_t *output, std::size_t length) const override
    {
        snapshot_.read(offset, output, length);
        for( std::size_t i = 0; i < length; ++i ) {
            output[i] ^= key_[(offset + i) % key_.size()];
        }
    }

private:
    Snapshot snapshot_;
    Bytes key_;
};
} // namespace

Offset parseOffset(const std::string &text)
{
    if( text.empty() || text[0] == '-' || text[0] == '+' || std::isspace(static_cast<unsigned char>(text[0])) ) {
        throw Error("Invalid nonnegative offset: " + text);
    }
    std::size_t count = 0;
    Offset value = 0;
    try {
        value = std::stoull(text, &count,
                            text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X') ? 16 : 10);
    } catch( ... ) {
        throw Error("Invalid offset: " + text);
    }
    if( count != text.size() ) {
        throw Error("Invalid offset: " + text);
    }
    return checkedAdd(0, value);
}

Bytes parseHex(const std::string &text)
{
    Bytes bytes;
    int high = -1;
    for( char c : text ) {
        if( std::isspace(static_cast<unsigned char>(c)) ) {
            continue;
        }
        const int value = digit(c);
        if( value < 0 ) {
            throw Error("Invalid hexadecimal byte sequence");
        }
        if( high < 0 ) {
            high = value;
        } else {
            bytes.push_back(static_cast<std::uint8_t>((high << 4) | value));
            high = -1;
        }
    }
    if( high >= 0 ) {
        throw Error("Hexadecimal data must contain complete byte pairs");
    }
    return bytes;
}

Search parseSearchHex(const std::string &text)
{
    std::string compact;
    for( char c : text ) {
        if( !std::isspace(static_cast<unsigned char>(c)) ) {
            compact += c;
        }
    }
    if( compact.empty() || compact.size() % 2 ) {
        throw Error("Search requires hexadecimal byte pairs");
    }
    Search result;
    for( std::size_t i = 0; i < compact.size(); i += 2 ) {
        unsigned byte = 0, mask = 0;
        for( unsigned j = 0; j < 2; ++j ) {
            const char c = compact[i + j];
            byte <<= 4;
            mask <<= 4;
            if( c != '?' ) {
                const int value = digit(c);
                if( value < 0 ) {
                    throw Error("Invalid hexadecimal search pattern");
                }
                byte |= static_cast<unsigned>(value);
                mask |= 15;
            }
        }
        result.bytes.push_back(static_cast<std::uint8_t>(byte));
        result.mask.push_back(static_cast<std::uint8_t>(mask));
    }
    return result;
}

std::string hex(const std::uint8_t *data, std::size_t size, bool spaces)
{
    static const char digits[] = "0123456789ABCDEF";
    std::string result;
    if( size ) {
        result.reserve(size * (spaces ? 3 : 2));
    }
    for( std::size_t i = 0; i < size; ++i ) {
        if( spaces && i ) {
            result += ' ';
        }
        result += digits[data[i] >> 4];
        result += digits[data[i] & 15];
    }
    return result;
}

void find(const Snapshot &snapshot, const Search &pattern, Offset offset, Offset length, const Match &match,
          const Task &task, bool backward)
{
    checkRange(offset, length, snapshot.size());
    if( pattern.bytes.empty() || pattern.bytes.size() > 1024 * 1024 ||
        (!pattern.mask.empty() && pattern.mask.size() != pattern.bytes.size()) ) {
        throw Error("Search pattern must contain 1..1048576 bytes with a matching mask");
    }
    if( length < pattern.bytes.size() ) {
        return;
    }
    // Точный поиск КМП имеет линейную сложность даже на повторяющихся гигабайтах.
    const bool exact = pattern.mask.empty() || std::all_of(pattern.mask.begin(), pattern.mask.end(),
                                                           [](std::uint8_t mask) { return mask == 0xff; });
    if( exact ) {
        Bytes needle = pattern.bytes;
        if( pattern.caseInsensitive ) {
            for( auto &byte : needle ) {
                byte = folded(byte);
            }
        }
        if( backward ) {
            std::reverse(needle.begin(), needle.end());
        }
        std::vector<std::size_t> prefix(needle.size());
        for( std::size_t i = 1, matched = 0; i < needle.size(); ++i ) {
            while( matched && needle[i] != needle[matched] ) {
                matched = prefix[matched - 1];
            }
            if( needle[i] == needle[matched] ) {
                ++matched;
            }
            prefix[i] = matched;
        }
        Bytes block(1024 * 1024);
        Offset done = 0;
        std::size_t matched = 0;
        while( done < length ) {
            task.check();
            const auto count = static_cast<std::size_t>(std::min<Offset>(block.size(), length - done));
            const auto start = backward ? offset + length - done - count : offset + done;
            snapshot.read(start, block.data(), count);
            for( std::size_t i = 0; i < count; ++i ) {
                if( (i & 4095) == 0 ) {
                    task.check();
                }
                auto byte = block[backward ? count - i - 1 : i];
                if( pattern.caseInsensitive ) {
                    byte = folded(byte);
                }
                while( matched && byte != needle[matched] ) {
                    matched = prefix[matched - 1];
                }
                if( byte == needle[matched] ) {
                    ++matched;
                }
                if( matched == needle.size() ) {
                    const auto at = backward ? offset + length - done - i - 1 : offset + done + i + 1 - needle.size();
                    if( !match(at) ) {
                        return;
                    }
                    matched = prefix[matched - 1];
                }
            }
            done += count;
            task.report(done, length);
        }
        snapshot.verify();
        return;
    }
    const Offset candidates = length - pattern.bytes.size() + 1;
    const Offset block = 1024 * 1024;
    Bytes buffer(static_cast<std::size_t>(block) + pattern.bytes.size() - 1);
    Offset done = 0;
    while( done < candidates ) {
        task.check();
        const auto count = std::min(block, candidates - done);
        const auto start = backward ? offset + candidates - done - count : offset + done;
        snapshot.read(start, buffer.data(), static_cast<std::size_t>(count) + pattern.bytes.size() - 1);
        if( backward ) {
            for( Offset i = count; i > 0; --i ) {
                if( (i & 4095) == 0 ) {
                    task.check();
                }
                if( matches(buffer.data() + i - 1, pattern) && !match(start + i - 1) ) {
                    return;
                }
            }
        } else {
            for( Offset i = 0; i < count; ++i ) {
                if( (i & 4095) == 0 ) {
                    task.check();
                }
                if( matches(buffer.data() + i, pattern) && !match(start + i) ) {
                    return;
                }
            }
        }
        done += count;
        task.report(done, candidates);
    }
    snapshot.verify();
}

Replacement replaceMatches(const Snapshot &snapshot, const Search &search, const Bytes &replacement, Offset offset,
                           Offset length, const Task &task,
                           const std::function<void(Offset, Offset, Offset, Offset)> &remap)
{
    checkRange(offset, length, snapshot.size());
    Snapshot inserted;
    if( !replacement.empty() ) {
        const auto source =
            std::make_shared<PatternSource>(replacement, static_cast<Offset>(std::numeric_limits<std::int64_t>::max()));
        inserted = Snapshot::fromPieces({{source, 0, replacement.size()}});
    }
    Replacement result;
    Offset end = 0;
    find(
        snapshot, search, offset, length,
        [&](Offset match) {
            if( match < end ) {
                return true;
            }
            result.snapshot = result.snapshot.appended(snapshot.slice(end, match - end));
            const auto newStart = result.snapshot.size();
            result.snapshot = result.snapshot.appended(inserted);
            if( remap ) {
                remap(match, match + search.bytes.size(), newStart, result.snapshot.size());
            }
            end = match + search.bytes.size();
            ++result.count;
            return true;
        },
        task);
    result.snapshot = result.count ? result.snapshot.appended(snapshot.slice(end, snapshot.size() - end)) : snapshot;
    return result;
}

void compare(const Snapshot &a, const Snapshot &b, const std::function<bool(Difference)> &emit, const Task &task)
{
    const auto total = std::max(a.size(), b.size());
    const auto common = std::min(a.size(), b.size());
    Bytes first(1024 * 1024), second(first.size());
    Offset offset = 0, start = 0;
    bool different = false;
    while( offset < common ) {
        task.check();
        const auto count = static_cast<std::size_t>(std::min<Offset>(first.size(), common - offset));
        a.read(offset, first.data(), count);
        b.read(offset, second.data(), count);
        for( std::size_t i = 0; i < count; ++i ) {
            if( first[i] != second[i] ) {
                if( !different ) {
                    start = offset + i;
                    different = true;
                }
            } else if( different ) {
                if( !emit({start, offset + i - start}) ) {
                    return;
                }
                different = false;
            }
        }
        offset += count;
        task.report(offset, total);
    }
    if( different ) {
        if( !emit({start, total - start}) ) {
            return;
        }
    } else if( total > common ) {
        emit({common, total - common});
    }
    a.verify();
    b.verify();
    task.report(total, total);
}

std::string checksum(const Snapshot &snapshot, const std::string &algorithm, Offset offset, Offset length,
                     const Task &task)
{
    checkRange(offset, length, snapshot.size());
    const bool crc = algorithm == "crc32";
    const auto *method = crc ? nullptr : EVP_get_digestbyname(algorithm.c_str());
    if( !crc && !method ) {
        throw Error("Unknown checksum algorithm: " + algorithm);
    }
    std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), &EVP_MD_CTX_free);
    if( !context || (!crc && EVP_DigestInit_ex(context.get(), method, nullptr) != 1) ) {
        throw Error("Checksum algorithm is unavailable: " + algorithm);
    }
    std::uint32_t value = 0xffffffff;
    Bytes buffer(1024 * 1024);
    Offset done = 0;
    while( done < length ) {
        task.check();
        const auto count = static_cast<std::size_t>(std::min<Offset>(buffer.size(), length - done));
        snapshot.read(offset + done, buffer.data(), count);
        if( crc ) {
            for( std::size_t i = 0; i < count; ++i ) {
                value ^= buffer[i];
                for( unsigned bit = 0; bit < 8; ++bit ) {
                    value = (value >> 1) ^ (0xedb88320U & (0U - (value & 1U)));
                }
            }
        } else if( EVP_DigestUpdate(context.get(), buffer.data(), count) != 1 ) {
            throw Error("Hash update failed");
        }
        done += count;
        task.report(done, length);
    }
    snapshot.verify();
    task.check();
    if( crc ) {
        std::ostringstream out;
        out << std::hex << std::setfill('0') << std::setw(8) << (value ^ 0xffffffffU);
        return out.str();
    }
    Bytes hash(EVP_MAX_MD_SIZE);
    unsigned size = 0;
    if( EVP_DigestFinal_ex(context.get(), hash.data(), &size) != 1 ) {
        throw Error("Hash finalization failed");
    }
    hash.resize(size);
    auto result = hex(hash);
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

Snapshot xorView(const Snapshot &snapshot, const Bytes &key)
{
    if( key.empty() || key.size() > 1024 * 1024 ) {
        throw Error("XOR key must contain 1..1048576 bytes");
    }
    return Snapshot(std::make_shared<XorSource>(snapshot, key));
}

std::vector<InterpretedValue> interpretValues(const Bytes &data, bool bigEndian)
{
    std::vector<InterpretedValue> result;
    if( !data.empty() ) {
        const auto byte = data.front();
        result.push_back({ValueType::Binary, std::bitset<8>(byte).to_string()});
        static const char *controls[] = {"NUL", "SOH", "STX", "ETX", "EOT", "ENQ", "ACK", "BEL", "BS",  "HT",  "LF",
                                         "VT",  "FF",  "CR",  "SO",  "SI",  "DLE", "DC1", "DC2", "DC3", "DC4", "NAK",
                                         "SYN", "ETB", "CAN", "EM",  "SUB", "ESC", "FS",  "GS",  "RS",  "US",  "SP"};
        const auto ascii = byte <= 32    ? std::string(controls[byte])
                           : byte < 127  ? std::string(1, static_cast<char>(byte))
                           : byte == 127 ? std::string("DEL")
                                         : "0x" + hex(&byte, 1);
        result.push_back({ValueType::Ascii, ascii});
    }
    for( std::size_t size = 1; size <= 8; size *= 2 ) {
        if( data.size() < size ) {
            continue;
        }
        std::uint64_t value = 0;
        for( std::size_t i = 0; i < size; ++i ) {
            value |= std::uint64_t(data[bigEndian ? size - i - 1 : i]) << (8 * i);
        }
        std::int64_t signedValue;
        if( size == 8 ) {
            std::memcpy(&signedValue, &value, sizeof(value));
        } else {
            signedValue =
                (value & (std::uint64_t(1) << (size * 8 - 1)))
                    ? static_cast<std::int64_t>(value) - static_cast<std::int64_t>(std::uint64_t(1) << (size * 8))
                    : static_cast<std::int64_t>(value);
        }
        const auto unsignedType = size == 1   ? ValueType::UInt8
                                  : size == 2 ? ValueType::UInt16
                                  : size == 4 ? ValueType::UInt32
                                              : ValueType::UInt64;
        const auto signedType = size == 1   ? ValueType::Int8
                                : size == 2 ? ValueType::Int16
                                : size == 4 ? ValueType::Int32
                                            : ValueType::Int64;
        result.push_back({unsignedType, std::to_string(value)});
        result.push_back({signedType, std::to_string(signedValue)});
        std::ostringstream numberText;
        if( size == 4 ) {
            const auto bits = static_cast<std::uint32_t>(value);
            float number;
            std::memcpy(&number, &bits, sizeof(number));
            numberText << std::setprecision(std::numeric_limits<float>::max_digits10) << number;
            result.push_back({ValueType::Float32, numberText.str()});
        } else if( size == 8 ) {
            double number;
            std::memcpy(&number, &value, sizeof(number));
            numberText << std::setprecision(std::numeric_limits<double>::max_digits10) << number;
            result.push_back({ValueType::Float64, numberText.str()});
        }
        if( size == 4 || size == 8 ) {
            const auto signedDate = utcTimestamp(signedValue);
            const auto unsignedDate = value <= static_cast<std::uint64_t>(UnixTimeMaximum)
                                          ? utcTimestamp(static_cast<std::int64_t>(value))
                                          : std::string();
            result.push_back(
                {size == 4 ? ValueType::UnixTime32 : ValueType::UnixTime64, signedDate, !signedDate.empty()});
            result.push_back({size == 4 ? ValueType::UnixTime32Unsigned : ValueType::UnixTime64Unsigned, unsignedDate,
                              !unsignedDate.empty()});
        }
    }
    return result;
}

std::string interpret(const Bytes &data, bool bigEndian)
{
    static const char *names[] = {"binary", "ascii", "uint8", "int8",   "uint16", "int16",
                                  "uint32", "int32", "float", "uint64", "int64",  "double"};
    std::ostringstream out;
    for( const auto &value : interpretValues(data, bigEndian) ) {
        if( value.type >= ValueType::UInt8 && value.type <= ValueType::Float64 ) {
            out << names[static_cast<std::size_t>(value.type)] << ": " << value.value << '\n';
        }
    }
    return out.str();
}

std::string disassemble(const Bytes &data, Offset address, unsigned bits)
{
    csh handle = 0;
    const auto mode = bits == 16 ? CS_MODE_16 : (bits == 32 ? CS_MODE_32 : CS_MODE_64);
    if( (bits != 16 && bits != 32 && bits != 64) || cs_open(CS_ARCH_X86, mode, &handle) != CS_ERR_OK ) {
        throw Error("Cannot initialize x86 disassembler");
    }
    cs_option(handle, CS_OPT_SKIPDATA, CS_OPT_ON);
    cs_insn *instructions = nullptr;
    const auto count = cs_disasm(handle, data.data(), data.size(), address, 0, &instructions);
    std::ostringstream out;
    for( std::size_t i = 0; i < count; ++i ) {
        const auto &item = instructions[i];
        out << std::hex << std::setw(16) << std::setfill('0') << item.address << "  " << item.mnemonic << ' '
            << item.op_str << '\n';
    }
    cs_free(instructions, count);
    cs_close(&handle);
    return out.str();
}

std::string dump(const Snapshot &snapshot, Offset offset, std::size_t length)
{
    const auto data = snapshot.read(offset, length);
    std::ostringstream out;
    for( std::size_t i = 0; i < data.size(); i += 16 ) {
        out << std::hex << std::uppercase << std::setfill('0') << std::setw(16) << offset + i << "  ";
        for( std::size_t j = 0; j < 16; ++j ) {
            if( i + j < data.size() ) {
                out << std::setw(2) << static_cast<unsigned>(data[i + j]) << ' ';
            } else {
                out << "   ";
            }
        }
        out << " |";
        for( std::size_t j = i; j < std::min(i + 16, data.size()); ++j ) {
            out << (data[j] >= 32 && data[j] < 127 ? char(data[j]) : '.');
        }
        out << "|\n";
    }
    return out.str();
}

std::vector<Annotation> importTags(const std::string &path, Offset size, Offset base)
{
    const auto source = std::make_shared<FileSource>(path);
    if( source->size() > 16 * 1024 * 1024 ) {
        throw Error("TAG file exceeds 16 MiB");
    }
    const auto bytes = Snapshot(source).read(0, static_cast<std::size_t>(source->size()));
    const std::string xml(bytes.begin(), bytes.end());
    validateXmlStructure(xml);
    std::istringstream input(xml);
    boost::property_tree::ptree tree;
    try {
        boost::property_tree::read_xml(input, tree);
    } catch( const std::exception &e ) {
        throw Error(std::string("Invalid TAG XML: ") + e.what());
    }
    std::vector<Annotation> result;
    try {
        for( const auto &file : tree.get_child("wxHexEditor_XML_TAG") ) {
            if( file.first != "filename" ) {
                continue;
            }
            for( const auto &entry : file.second ) {
                if( entry.first != "TAG" ) {
                    continue;
                }
                Annotation tag;
                tag.begin = checkedAdd(base, parseOffset(entry.second.get<std::string>("start_offset")));
                tag.end = checkedAdd(base, checkedAdd(parseOffset(entry.second.get<std::string>("end_offset")), 1));
                if( tag.end < tag.begin ) {
                    throw Error("Reversed TAG range");
                }
                checkRange(tag.begin, tag.end - tag.begin, size);
                tag.text = entry.second.get<std::string>("tag_text", "");
                tag.color = entry.second.get<std::string>("note_colour", "#83cf45");
                result.push_back(std::move(tag));
                if( result.size() > 100000 ) {
                    throw Error("Too many TAG entries");
                }
            }
        }
    } catch( const boost::property_tree::ptree_error &e ) {
        throw Error(std::string("Invalid TAG fields: ") + e.what());
    }
    return result;
}

void exportTags(const std::string &path, const std::string &document, const std::vector<Annotation> &tags)
{
    boost::property_tree::ptree tree, file;
    file.put("<xmlattr>.path", document);
    std::size_t index = 0;
    for( const auto &tag : tags ) {
        if( tag.end <= tag.begin ) {
            throw Error("Cannot export an empty or reversed TAG");
        }
        boost::property_tree::ptree item;
        item.put("<xmlattr>.id", index++);
        item.put("start_offset", tag.begin);
        item.put("end_offset", tag.end - 1);
        item.put("tag_text", tag.text);
        item.put("font_colour", "#000000");
        item.put("note_colour", tag.color);
        file.add_child("TAG", item);
    }
    tree.add_child("wxHexEditor_XML_TAG.filename", file);
    std::ostringstream out;
    boost::property_tree::write_xml(out, tree, boost::property_tree::xml_writer_make_settings<std::string>(' ', 2));
    const auto text = out.str();
    if( text.size() > 16 * 1024 * 1024 ) {
        throw Error("Exported TAG exceeds 16 MiB");
    }
    Document generated;
    generated.replace(0, 0, Bytes(text.begin(), text.end()));
    atomicExport(generated.snapshot(), path, 0, generated.size());
}

} // namespace myhexeditor
