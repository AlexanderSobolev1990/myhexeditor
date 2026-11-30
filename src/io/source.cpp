//----------------------------------------------------------------------------------------------------------------------
/// \file source.cpp
/// \brief Проверяемый POSIX ввод-вывод; временные данные доступны для восстановления после аварии

#include "source.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <limits>
#include <linux/fs.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <unistd.h>

namespace myhexeditor
{
namespace
{
bool sameStamp(const struct stat &a, const struct stat &b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec;
}

void readExact(int fd, Offset offset, std::uint8_t *out, std::size_t length, const std::string &path)
{
    while( length ) {
        const auto count = ::pread(fd, out, length, static_cast<off_t>(offset));
        if( count < 0 && errno == EINTR ) {
            continue;
        }
        if( count <= 0 ) {
            throw Error(count == 0 ? "Unexpected end of source: " + path : systemError("read", path));
        }
        const auto n = static_cast<std::size_t>(count);
        length -= n;
        out += n;
        offset += n;
    }
}

void mkdirTree(const std::string &path)
{
    if( path.empty() ) {
        throw Error("Empty state directory");
    }
    for( std::size_t pos = 1; pos <= path.size(); ++pos ) {
        if( pos != path.size() && path[pos] != '/' ) {
            continue;
        }
        const auto part = path.substr(0, pos);
        if( ::mkdir(part.c_str(), 0700) != 0 && errno != EEXIST ) {
            throw Error(systemError("create state directory", part));
        }
    }
}

std::string stateDirectory()
{
    const char *state = std::getenv("XDG_STATE_HOME");
    const char *home = std::getenv("HOME");
    if( state && state[0] == '/' ) {
        return std::string(state) + "/myhexeditor";
    }
    if( home && home[0] == '/' ) {
        return std::string(home) + "/.local/state/myhexeditor";
    }
    return "/tmp/myhexeditor-" + std::to_string(::getuid());
}
} // namespace

std::string systemError(const std::string &operation, const std::string &path)
{
    const int error = errno;
    return operation + " '" + path + "': " + std::strerror(error);
}

std::string absolutePath(const std::string &path)
{
    if( path.empty() ) {
        throw Error("Empty file path");
    }
    if( path[0] == '/' ) {
        return path;
    }
    std::unique_ptr<char, decltype(&std::free)> cwd(::getcwd(nullptr, 0), &std::free);
    if( !cwd ) {
        throw Error(systemError("get working directory", path));
    }
    return std::string(cwd.get()) + "/" + path;
}

std::string parentPath(const std::string &path)
{
    const auto absolute = absolutePath(path);
    const auto slash = absolute.find_last_of('/');
    return slash == 0 ? "/" : absolute.substr(0, slash);
}

std::vector<std::string> caseVariants(const std::string &path)
{
    const auto absolute = absolutePath(path);
    const auto parent = parentPath(absolute);
    const auto name = absolute.substr(absolute.find_last_of('/') + 1);
    std::vector<std::string> paths{absolute};
    const auto closeDirectory = [](DIR *directory) { ::closedir(directory); };
    std::unique_ptr<DIR, decltype(closeDirectory)> directory(::opendir(parent.c_str()), closeDirectory);
    if( directory ) {
        while( auto *entry = ::readdir(directory.get()) ) {
            const std::string candidate = entry->d_name;
            if( candidate != name && candidate.size() == name.size() &&
                std::equal(candidate.begin(), candidate.end(), name.begin(),
                           [](unsigned char a, unsigned char b) { return std::tolower(a) == std::tolower(b); }) ) {
                paths.push_back(parent + "/" + candidate);
            }
        }
    }
    std::sort(paths.begin() + 1, paths.end());
    return paths;
}

FileSource::FileSource(const std::string &path) : path_(absolutePath(path))
{
    fd_ = ::open(path_.c_str(), O_RDONLY | O_CLOEXEC | O_NONBLOCK);
    if( fd_ < 0 ) {
        throw Error(systemError("open", path_));
    }
    try {
        if( ::fstat(fd_, &stamp_) != 0 ) {
            throw Error(systemError("stat", path_));
        }
        if( S_ISBLK(stamp_.st_mode) ) {
            if( ::ioctl(fd_, BLKGETSIZE64, &size_) != 0 ) {
                throw Error(systemError("get device size", path_));
            }
        } else if( S_ISREG(stamp_.st_mode) && stamp_.st_size >= 0 ) {
            size_ = static_cast<Offset>(stamp_.st_size);
        } else {
            throw Error("Source must be a regular file or block device: " + path_);
        }
        checkedAdd(0, size_);
    } catch( ... ) {
        ::close(fd_);
        fd_ = -1;
        throw;
    }
}

FileSource::~FileSource()
{
    if( fd_ >= 0 ) {
        ::close(fd_);
    }
    if( !retained_.empty() ) {
        struct stat current
        {
        };
        if( ::lstat(retained_.c_str(), &current) == 0 && current.st_dev == stamp_.st_dev &&
            current.st_ino == stamp_.st_ino ) {
            ::unlink(retained_.c_str());
        }
    }
}

Offset FileSource::size() const
{
    return size_;
}
bool FileSource::regular() const
{
    return S_ISREG(stamp_.st_mode);
}
int FileSource::fd() const
{
    return fd_;
}
const struct stat &FileSource::stamp() const
{
    return stamp_;
}
bool FileSource::references(dev_t device, ino_t inode) const
{
    return stamp_.st_dev == device && stamp_.st_ino == inode;
}
void FileSource::disownRetention() noexcept
{
    retained_.clear();
}

std::string FileSource::path() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return path_;
}

void FileSource::verify() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    struct stat now
    {
    }, named{};
    if( ::fstat(fd_, &now) != 0 || !sameStamp(stamp_, now) || ::stat(path_.c_str(), &named) != 0 ||
        !sameStamp(stamp_, named) ) {
        throw Error("Source changed outside myhexeditor: " + path_);
    }
}

void FileSource::read(Offset offset, std::uint8_t *output, std::size_t length) const
{
    checkRange(offset, length, size_);
    verify();
    readExact(fd_, offset, output, length, path());
    verify();
}

void FileSource::retain(const std::string &directory)
{
    verify();
    std::lock_guard<std::mutex> lock(mutex_);
    if( !retained_.empty() || !regular() ) {
        return;
    }
    std::string name = directory + "/.myhexeditor-history-XXXXXX";
    std::vector<char> writable(name.begin(), name.end());
    writable.push_back(0);
    const int temporary = ::mkstemp(writable.data());
    if( temporary < 0 ) {
        throw Error(systemError("reserve history link", directory));
    }
    ::close(temporary);
    ::unlink(writable.data());
    if( ::link(path_.c_str(), writable.data()) != 0 ) {
        throw Error(systemError("retain original for undo", path_));
    }
    retained_ = writable.data();
    path_ = retained_;
    const int parent = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if( parent < 0 ) {
        throw Error(systemError("open history directory", directory));
    }
    const auto synced = ::fsync(parent);
    const auto error = errno;
    ::close(parent);
    errno = error;
    if( synced != 0 ) {
        throw Error(systemError("sync history link", directory));
    }
}

bool FileSource::retained() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return !retained_.empty();
}

void FileSource::adoptRetention()
{
    std::lock_guard<std::mutex> lock(mutex_);
    const auto slash = path_.find_last_of('/');
    if( path_.compare(slash + 1, 21, ".myhexeditor-history-") != 0 ) {
        throw Error("Invalid recovery history link");
    }
    retained_ = path_;
}

AddSource::AddSource(const std::string &path, bool existing) : path_(path)
{
    fd_ = ::open(path.c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW | (existing ? 0 : O_CREAT | O_EXCL), 0600);
    if( fd_ < 0 ) {
        throw Error(systemError("open change storage", path));
    }
    struct stat st
    {
    };
    if( ::fstat(fd_, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != ::getuid() || st.st_size < 0 ) {
        ::close(fd_);
        throw Error("Unsafe change storage: " + path);
    }
    size_.store(static_cast<Offset>(st.st_size));
}

AddSource::~AddSource()
{
    ::close(fd_);
}
Offset AddSource::size() const
{
    return size_.load(std::memory_order_acquire);
}
std::string AddSource::path() const
{
    return path_;
}
void AddSource::verify() const {}

void AddSource::read(Offset offset, std::uint8_t *output, std::size_t length) const
{
    checkRange(offset, length, size());
    readExact(fd_, offset, output, length, path_);
}

Offset AddSource::append(const std::uint8_t *input, std::size_t length)
{
    const std::lock_guard<std::mutex> lock(writeMutex_);
    const Offset start = size();
    const Offset end = checkedAdd(start, length);
    Offset offset = start;
    while( length ) {
        const auto count = ::pwrite(fd_, input, length, static_cast<off_t>(offset));
        if( count < 0 && errno == EINTR ) {
            continue;
        }
        if( count <= 0 ) {
            throw Error(systemError("append changes", path_));
        }
        const auto n = static_cast<std::size_t>(count);
        offset += n;
        input += n;
        length -= n;
    }
    size_.store(end, std::memory_order_release);
    return start;
}

void AddSource::sync()
{
    const std::lock_guard<std::mutex> lock(writeMutex_);
    if( ::fsync(fd_) != 0 ) {
        throw Error(systemError("sync changes", path_));
    }
}

PatternSource::PatternSource(Bytes pattern, Offset length) : pattern_(std::move(pattern)), size_(length)
{
    if( pattern_.empty() || pattern_.size() > 1024 * 1024 ) {
        throw Error("Fill pattern must contain 1..1048576 bytes");
    }
    checkedAdd(0, length);
}
Offset PatternSource::size() const
{
    return size_;
}
std::string PatternSource::path() const
{
    return {};
}
void PatternSource::verify() const {}
const Bytes &PatternSource::pattern() const
{
    return pattern_;
}
void PatternSource::read(Offset offset, std::uint8_t *output, std::size_t length) const
{
    checkRange(offset, length, size_);
    for( std::size_t i = 0; i < length; ++i ) {
        output[i] = pattern_[static_cast<std::size_t>((offset + i) % pattern_.size())];
    }
}

void writeAll(int fd, const std::uint8_t *data, std::size_t length)
{
    while( length ) {
        const auto count = ::write(fd, data, length);
        if( count < 0 && errno == EINTR ) {
            continue;
        }
        if( count <= 0 ) {
            throw Error(systemError("write", "output"));
        }
        const auto n = static_cast<std::size_t>(count);
        data += n;
        length -= n;
    }
}

std::string createSession()
{
    const auto root = stateDirectory();
    mkdirTree(root);
    struct stat st
    {
    };
    if( ::lstat(root.c_str(), &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != ::getuid() ||
        (st.st_mode & 0077) != 0 ) {
        throw Error("State directory must be owned by the user and have mode 0700: " + root);
    }
    std::string pattern = root + "/session-XXXXXX";
    std::vector<char> name(pattern.begin(), pattern.end());
    name.push_back(0);
    if( !::mkdtemp(name.data()) ) {
        throw Error(systemError("create recovery session", root));
    }
    return name.data();
}

void removeSession(const std::string &path) noexcept
{
    if( path.empty() ) {
        return;
    }
    ::unlink((path + "/recovery.bin").c_str());
    ::unlink((path + "/recovery.tmp").c_str());
    ::unlink((path + "/annotations.tags").c_str());
    ::unlink((path + "/changes.bin").c_str());
    ::unlink((path + "/active.lock").c_str());
    ::rmdir(path.c_str());
}

std::vector<std::string> recoverySessions()
{
    std::vector<std::string> sessions;
    // Manifest хранит абсолютные пути: старые сессии находить на месте, не перемещая их каталог.
    for( const auto &root : caseVariants(stateDirectory()) ) {
        struct stat rootStamp
        {
        };
        if( ::lstat(root.c_str(), &rootStamp) != 0 || !S_ISDIR(rootStamp.st_mode) || rootStamp.st_uid != ::getuid() ||
            (rootStamp.st_mode & 0077) != 0 ) {
            continue;
        }
        const auto closeDirectory = [](DIR *directory) { ::closedir(directory); };
        std::unique_ptr<DIR, decltype(closeDirectory)> directory(::opendir(root.c_str()), closeDirectory);
        if( !directory ) {
            continue;
        }
        while( auto *entry = ::readdir(directory.get()) ) {
            const std::string name = entry->d_name;
            if( name.compare(0, 8, "session-") == 0 ) {
                const auto path = root + "/" + name;
                struct stat st
                {
                };
                if( ::lstat((path + "/recovery.bin").c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
                    st.st_uid == ::getuid() ) {
                    const int lock = ::open((path + "/active.lock").c_str(), O_RDWR | O_CLOEXEC | O_NOFOLLOW);
                    if( lock >= 0 ) {
                        if( ::flock(lock, LOCK_EX | LOCK_NB) == 0 ) {
                            sessions.push_back(path);
                        }
                        ::close(lock);
                    }
                }
            }
        }
    }
    return sessions;
}

} // namespace myhexeditor
