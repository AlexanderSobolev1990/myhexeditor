//----------------------------------------------------------------------------------------------------------------------
/// \file recovery.cpp
/// \brief Контрольная точка текущего документа с SHA-256 и блокировкой активной сессии

#include "core/document.hpp"

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <map>
#include <openssl/evp.h>
#include <sstream>
#include <sys/file.h>
#include <unistd.h>

namespace myhexeditor
{
namespace
{
void put(std::ostream &out, Offset value)
{
    for( unsigned i = 0; i < 8; ++i ) {
        out.put(static_cast<char>((value >> (i * 8)) & 0xff));
    }
}
Offset get(std::istream &in)
{
    Offset value = 0;
    for( unsigned i = 0; i < 8; ++i ) {
        const auto byte = in.get();
        if( byte == EOF ) {
            throw Error("Truncated recovery manifest");
        }
        value |= static_cast<Offset>(static_cast<unsigned char>(byte)) << (i * 8);
    }
    return value;
}
void putString(std::ostream &out, const std::string &text)
{
    put(out, text.size());
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
}
std::string getString(std::istream &in)
{
    const auto length = get(in);
    if( length > 1024 * 1024 ) {
        throw Error("Recovery field exceeds size limit");
    }
    std::string value(static_cast<std::size_t>(length), '\0');
    in.read(&value[0], static_cast<std::streamsize>(length));
    if( !in ) {
        throw Error("Truncated recovery field");
    }
    return value;
}
Bytes digest(const std::string &text)
{
    Bytes hash(32);
    unsigned size = 0;
    if( EVP_Digest(text.data(), text.size(), hash.data(), &size, EVP_sha256(), nullptr) != 1 || size != 32 ) {
        throw Error("Cannot calculate recovery checksum");
    }
    return hash;
}
void putStamp(std::ostream &out, const struct stat &st)
{
    put(out, st.st_dev);
    put(out, st.st_ino);
    put(out, static_cast<Offset>(st.st_size));
    put(out, static_cast<Offset>(st.st_mtim.tv_sec));
    put(out, static_cast<Offset>(st.st_mtim.tv_nsec));
}
void checkStamp(std::istream &in, const struct stat &st)
{
    const auto device = get(in), inode = get(in), size = get(in), seconds = get(in), nanos = get(in);
    if( device != st.st_dev || inode != st.st_ino || size != static_cast<Offset>(st.st_size) ||
        seconds != static_cast<Offset>(st.st_mtim.tv_sec) || nanos != static_cast<Offset>(st.st_mtim.tv_nsec) ) {
        throw Error("Recovery source changed; original session was preserved");
    }
}
} // namespace

void Document::checkpoint(bool force) const
{
    if( !dirty() && !force && ::access((session_ + "/annotations.tags").c_str(), F_OK) != 0 ) {
        if( ::unlink((session_ + "/recovery.bin").c_str()) != 0 ) {
            if( errno != ENOENT ) {
                throw Error(systemError("remove stale recovery manifest", session_));
            }
            return;
        }
        const int directory = ::open(session_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if( directory < 0 ) {
            throw Error(systemError("open recovery directory", session_));
        }
        const auto synced = ::fsync(directory);
        const auto error = errno;
        ::close(directory);
        errno = error;
        if( synced != 0 ) {
            throw Error(systemError("sync recovery directory", session_));
        }
        return;
    }
    const auto state = snapshot();
    state.verify();
    additions_->sync();
    std::ostringstream out(std::ios::binary);
    out.write("MYHEX14\0", 8);
    put(out, 2);
    putString(out, path_);
    put(out, origin_ ? 1 : 0);
    if( origin_ ) {
        putStamp(out, origin_->stamp());
    }
    const auto pieces = state.pieces();
    if( pieces.size() > 1000000 ) {
        throw Error("Recovery piece limit exceeded");
    }
    put(out, pieces.size());
    for( const auto &piece : pieces ) {
        const auto pattern = std::dynamic_pointer_cast<PatternSource>(piece.source);
        const auto file = std::dynamic_pointer_cast<FileSource>(piece.source);
        put(out, pattern ? 2 : (file ? (file->retained() ? 3 : 1) : 0));
        put(out, piece.offset);
        put(out, piece.length);
        if( pattern ) {
            put(out, pattern->size());
            putString(out, std::string(pattern->pattern().begin(), pattern->pattern().end()));
        } else {
            putString(out, piece.source->path());
            if( file ) {
                putStamp(out, file->stamp());
            }
        }
    }
    std::map<std::string, struct stat> links;
    auto collectLinks = [&](const Snapshot &snapshot) {
        for( const auto &piece : snapshot.pieces() ) {
            const auto file = std::dynamic_pointer_cast<FileSource>(piece.source);
            if( file && file->retained() ) {
                links.emplace(file->path(), file->stamp());
            }
        }
    };
    for( const auto &history : history_ ) {
        collectLinks(history);
    }
    if( origin_ && origin_->retained() ) {
        links.emplace(origin_->path(), origin_->stamp());
    }
    for( const auto &link : recoveryLinks_ ) {
        links.emplace(link);
    }
    put(out, links.size());
    for( const auto &link : links ) {
        putString(out, link.first);
        putStamp(out, link.second);
    }
    const auto text = out.str();
    if( text.size() > 64 * 1024 * 1024 ) {
        throw Error("Recovery manifest exceeds 64 MiB");
    }
    const auto hash = digest(text);
    const auto temporary = session_ + "/recovery.tmp";
    const int fd = ::open(temporary.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if( fd < 0 ) {
        throw Error(systemError("create recovery manifest", temporary));
    }
    bool open = true;
    try {
        writeAll(fd, reinterpret_cast<const std::uint8_t *>(text.data()), text.size());
        writeAll(fd, hash.data(), hash.size());
        if( ::fsync(fd) != 0 ) {
            throw Error(systemError("sync recovery", temporary));
        }
        const auto result = ::close(fd);
        open = false;
        if( result != 0 ) {
            throw Error(systemError("close recovery", temporary));
        }
        if( ::rename(temporary.c_str(), (session_ + "/recovery.bin").c_str()) != 0 ) {
            throw Error(systemError("commit recovery", temporary));
        }
        const int directory = ::open(session_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if( directory < 0 ) {
            throw Error(systemError("open recovery directory", session_));
        }
        const auto synced = ::fsync(directory);
        const auto error = errno;
        ::close(directory);
        errno = error;
        if( synced != 0 ) {
            throw Error(systemError("sync recovery directory", session_));
        }
    } catch( ... ) {
        if( open ) {
            ::close(fd);
        }
        ::unlink(temporary.c_str());
        throw;
    }
}

Document::Document(RecoverTag, const std::string &session) : session_(absolutePath(session)), preserveSession_(true)
{
    struct stat st
    {
    };
    if( ::lstat(session_.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != ::getuid() ||
        (st.st_mode & 0077) != 0 ) {
        throw Error("Unsafe recovery directory");
    }
    lockFd_ = ::open((session_ + "/active.lock").c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if( lockFd_ < 0 || ::flock(lockFd_, LOCK_EX | LOCK_NB) != 0 ) {
        if( lockFd_ >= 0 ) {
            ::close(lockFd_);
            lockFd_ = -1;
        }
        throw Error("Recovery session is active in another process");
    }
    try {
        additions_ = std::make_shared<AddSource>(session_ + "/changes.bin", true);
    } catch( ... ) {
        ::close(lockFd_);
        lockFd_ = -1;
        throw;
    }
}

std::unique_ptr<Document> Document::recover(const std::string &session)
{
    std::unique_ptr<Document> document(new Document(RecoverTag{}, session));
    const auto manifest = document->session_ + "/recovery.bin";
    struct stat st
    {
    };
    if( ::lstat(manifest.c_str(), &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::getuid() || st.st_size < 48 ||
        st.st_size > 64 * 1024 * 1024 + 32 ) {
        throw Error("Invalid recovery manifest");
    }
    std::ifstream file(manifest, std::ios::binary);
    std::string content(static_cast<std::size_t>(st.st_size), '\0');
    file.read(&content[0], st.st_size);
    if( !file ) {
        throw Error("Cannot read recovery manifest");
    }
    const std::string payload = content.substr(0, content.size() - 32);
    const auto hash = digest(payload);
    if( std::memcmp(content.data() + payload.size(), hash.data(), hash.size()) != 0 ) {
        throw Error("Recovery checksum mismatch; session was preserved");
    }
    std::istringstream in(payload, std::ios::binary);
    char magic[8];
    in.read(magic, 8);
    if( std::memcmp(magic, "MYHEX14\0", 8) != 0 ) {
        throw Error("Unknown recovery format");
    }
    const auto version = get(in);
    if( version != 1 && version != 2 ) {
        throw Error("Unknown recovery version");
    }
    document->path_ = getString(in);
    if( version >= 2 && get(in) ) {
        std::shared_ptr<FileSource> origin;
        try {
            origin = std::make_shared<FileSource>(document->path_);
        } catch( const Error & ) {
        }
        struct stat absent
        {
        };
        try {
            checkStamp(in, origin ? origin->stamp() : absent);
            if( origin ) {
                document->origin_ = origin;
            }
        } catch( const Error & ) {
            document->path_.clear();
        }
        if( !origin ) {
            document->path_.clear();
        }
    }
    const auto count = get(in);
    if( count > 1000000 ) {
        throw Error("Too many recovery pieces");
    }
    std::vector<Piece> pieces;
    std::map<std::string, std::shared_ptr<FileSource>> sources;
    std::vector<std::shared_ptr<FileSource>> retained;
    for( Offset i = 0; i < count; ++i ) {
        const auto type = get(in), offset = get(in), length = get(in);
        std::shared_ptr<Source> source;
        if( type == 2 ) {
            const auto size = get(in);
            const auto pattern = getString(in);
            source = std::make_shared<PatternSource>(Bytes(pattern.begin(), pattern.end()), size);
        } else {
            const auto path = getString(in);
            if( type == 0 ) {
                if( path != document->additions_->path() ) {
                    throw Error("Invalid recovery change storage");
                }
                source = document->additions_;
            } else if( type == 1 || type == 3 ) {
                auto &fileSource = sources[path];
                if( !fileSource ) {
                    fileSource = std::make_shared<FileSource>(path);
                }
                checkStamp(in, fileSource->stamp());
                if( type == 3 ) {
                    retained.push_back(fileSource);
                }
                source = fileSource;
            } else {
                throw Error("Unknown recovery piece type");
            }
        }
        pieces.push_back({source, offset, length});
    }
    if( version >= 2 ) {
        const auto linkCount = get(in);
        if( linkCount > 100000 ) {
            throw Error("Too many recovery links");
        }
        for( Offset i = 0; i < linkCount; ++i ) {
            const auto path = getString(in);
            const auto device = get(in), inode = get(in), size = get(in), seconds = get(in), nanos = get(in);
            (void) size;
            (void) seconds;
            (void) nanos;
            const auto slash = path.find_last_of('/');
            if( slash == std::string::npos || path.compare(slash + 1, 21, ".myhexeditor-history-") != 0 ) {
                throw Error("Invalid recovery cleanup link");
            }
            struct stat stamp
            {
            };
            stamp.st_dev = static_cast<dev_t>(device);
            stamp.st_ino = static_cast<ino_t>(inode);
            document->recoveryLinks_.push_back({path, stamp});
        }
    }
    if( in.peek() != EOF ) {
        throw Error("Trailing recovery data");
    }
    auto snapshot = Snapshot::fromPieces(pieces);
    snapshot.verify();
    document->history_.push_back(snapshot);
    document->recoveredDirty_ = true;
    if( version == 1 && !document->path_.empty() ) {
        document->origin_ = std::make_shared<FileSource>(document->path_);
    }
    try {
        for( const auto &source : retained ) {
            source->adoptRetention();
        }
    } catch( ... ) {
        for( const auto &source : retained ) {
            source->disownRetention();
        }
        throw;
    }
    document->preserveSession_ = false;
    return document;
}

} // namespace myhexeditor
