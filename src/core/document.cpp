//----------------------------------------------------------------------------------------------------------------------
/// \file document.cpp
/// \brief Персистентное AVL-дерево диапазонов и атомарное сохранение с сохранением разреженности

#include "document.hpp"

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <set>
#include <sys/file.h>
#include <sys/xattr.h>
#include <unistd.h>

namespace myhexeditor
{

struct Node
{
    std::shared_ptr<const Node> left;
    std::shared_ptr<const Node> right;
    Piece piece;
    Offset bytes;
    unsigned height;
    explicit Node(Piece value) : piece(std::move(value)), bytes(piece.length), height(1) {}
    Node(std::shared_ptr<const Node> a, std::shared_ptr<const Node> b)
        : left(std::move(a)), right(std::move(b)), bytes(checkedAdd(left->bytes, right->bytes)),
          height(1 + std::max(left->height, right->height))
    {
    }
    bool leaf() const
    {
        return !left;
    }
};

namespace
{
using Tree = std::shared_ptr<const Node>;
constexpr std::size_t NoOpComparisonLimit = 1024 * 1024;
unsigned height(const Tree &tree)
{
    return tree ? tree->height : 0;
}
Offset size(const Tree &tree)
{
    return tree ? tree->bytes : 0;
}

Tree leaf(const Piece &piece)
{
    return piece.length ? std::make_shared<Node>(piece) : nullptr;
}

Tree branch(const Tree &left, const Tree &right)
{
    if( !left ) {
        return right;
    }
    if( !right ) {
        return left;
    }
    return std::make_shared<Node>(left, right);
}

Tree balance(const Tree &tree)
{
    const auto &a = tree->left;
    const auto &b = tree->right;
    if( height(a) > height(b) + 1 ) {
        if( height(a->left) >= height(a->right) ) {
            return branch(a->left, branch(a->right, b));
        }
        return branch(branch(a->left, a->right->left), branch(a->right->right, b));
    }
    if( height(b) > height(a) + 1 ) {
        if( height(b->right) >= height(b->left) ) {
            return branch(branch(a, b->left), b->right);
        }
        return branch(branch(a, b->left->left), branch(b->left->right, b->right));
    }
    return tree;
}

Tree join(const Tree &a, const Tree &b)
{
    if( !a ) {
        return b;
    }
    if( !b ) {
        return a;
    }
    if( a->leaf() && b->leaf() && a->piece.source == b->piece.source &&
        checkedAdd(a->piece.offset, a->piece.length) == b->piece.offset ) {
        return leaf({a->piece.source, a->piece.offset, checkedAdd(a->bytes, b->bytes)});
    }
    if( a->leaf() && b->leaf() && a->piece.source == b->piece.source ) {
        const auto pattern = std::dynamic_pointer_cast<PatternSource>(a->piece.source);
        if( pattern &&
            (a->piece.offset + a->bytes) % pattern->pattern().size() == b->piece.offset % pattern->pattern().size() &&
            a->bytes <= pattern->size() - a->piece.offset &&
            b->bytes <= pattern->size() - a->piece.offset - a->bytes ) {
            return leaf({pattern, a->piece.offset, checkedAdd(a->bytes, b->bytes)});
        }
    }
    if( height(a) > height(b) + 1 ) {
        return balance(branch(a->left, join(a->right, b)));
    }
    if( height(b) > height(a) + 1 ) {
        return balance(branch(join(a, b->left), b->right));
    }
    return branch(a, b);
}

std::pair<Tree, Tree> split(const Tree &tree, Offset offset)
{
    if( !tree ) {
        return {};
    }
    if( offset == 0 ) {
        return {nullptr, tree};
    }
    if( offset == tree->bytes ) {
        return {tree, nullptr};
    }
    if( tree->leaf() ) {
        const auto &p = tree->piece;
        return {leaf({p.source, p.offset, offset}), leaf({p.source, p.offset + offset, p.length - offset})};
    }
    const auto leftSize = tree->left->bytes;
    if( offset < leftSize ) {
        const auto halves = split(tree->left, offset);
        return {halves.first, join(halves.second, tree->right)};
    }
    const auto halves = split(tree->right, offset - leftSize);
    return {join(tree->left, halves.first), halves.second};
}

void readTree(const Tree &tree, Offset offset, std::uint8_t *out, std::size_t length)
{
    if( !length ) {
        return;
    }
    if( tree->leaf() ) {
        tree->piece.source->read(tree->piece.offset + offset, out, length);
        return;
    }
    const auto leftSize = tree->left->bytes;
    if( offset < leftSize ) {
        const auto first = static_cast<std::size_t>(std::min<Offset>(length, leftSize - offset));
        readTree(tree->left, offset, out, first);
        out += first;
        length -= first;
        offset = 0;
    } else {
        offset -= leftSize;
    }
    if( length ) {
        readTree(tree->right, offset, out, length);
    }
}

void collect(const Tree &tree, std::vector<Piece> &pieces)
{
    if( !tree ) {
        return;
    }
    if( tree->leaf() ) {
        pieces.push_back(tree->piece);
        return;
    }
    collect(tree->left, pieces);
    collect(tree->right, pieces);
}

class Output
{
public:
    int fd = -1;
    std::string path;
    ~Output()
    {
        if( fd >= 0 ) {
            ::close(fd);
        }
        if( !path.empty() ) {
            ::unlink(path.c_str());
        }
    }
};

void copyAttributes(int from, int to)
{
    const auto length = ::flistxattr(from, nullptr, 0);
    if( length < 0 ) {
        if( errno == ENOTSUP ) {
            return;
        }
        throw Error(systemError("list file attributes", "source"));
    }
    std::vector<char> names(static_cast<std::size_t>(length));
    if( length && ::flistxattr(from, names.data(), names.size()) != length ) {
        throw Error("File attributes changed during save");
    }
    std::size_t position = 0;
    while( position < names.size() ) {
        const char *name = names.data() + position;
        const auto n = ::fgetxattr(from, name, nullptr, 0);
        if( n < 0 ) {
            throw Error(systemError("read file attribute", name));
        }
        Bytes value(static_cast<std::size_t>(n));
        if( ::fgetxattr(from, name, value.data(), value.size()) != n ||
            ::fsetxattr(to, name, value.data(), value.size(), 0) != 0 ) {
            throw Error(systemError("preserve file attribute", name));
        }
        position += std::strlen(name) + 1;
    }
}

bool unchanged(const struct stat &a, const struct stat &b)
{
    return a.st_dev == b.st_dev && a.st_ino == b.st_ino && a.st_size == b.st_size &&
           a.st_mtim.tv_sec == b.st_mtim.tv_sec && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec;
}
} // namespace

Snapshot::Snapshot(const std::shared_ptr<Source> &source) : root_(source ? leaf({source, 0, source->size()}) : nullptr)
{
}
bool Snapshot::sameIdentity(const Snapshot &other) const
{
    return root_ == other.root_;
}

Offset Snapshot::size() const
{
    return myhexeditor::size(root_);
}

void Snapshot::read(Offset offset, std::uint8_t *output, std::size_t length) const
{
    checkRange(offset, length, size());
    readTree(root_, offset, output, length);
}

Bytes Snapshot::read(Offset offset, std::size_t length) const
{
    checkRange(offset, length, size());
    if( length > 64 * 1024 * 1024 ) {
        throw Error("Single read exceeds 64 MiB; use streaming operations");
    }
    Bytes result(length);
    read(offset, result.data(), length);
    return result;
}

std::vector<Piece> Snapshot::pieces() const
{
    std::vector<Piece> result;
    collect(root_, result);
    return result;
}

Snapshot Snapshot::fromPieces(const std::vector<Piece> &pieces)
{
    Snapshot snapshot;
    for( const auto &piece : pieces ) {
        if( !piece.source ) {
            throw Error("Missing piece source");
        }
        checkRange(piece.offset, piece.length, piece.source->size());
        snapshot.root_ = join(snapshot.root_, leaf(piece));
    }
    return snapshot;
}

void Snapshot::verify() const
{
    std::set<const Source *> seen;
    for( const auto &piece : pieces() ) {
        if( seen.insert(piece.source.get()).second ) {
            piece.source->verify();
        }
    }
}

bool Snapshot::references(dev_t device, ino_t inode) const
{
    for( const auto &piece : pieces() ) {
        if( piece.source->references(device, inode) ) {
            return true;
        }
    }
    return false;
}

void Snapshot::writeTo(int fd, Offset offset, Offset length, const Task &task) const
{
    checkRange(offset, length, size());
    verify();
    const Offset total = length;
    const auto selected = split(split(root_, offset).second, length).first;
    std::vector<Piece> ranges;
    collect(selected, ranges);
    Bytes buffer(1024 * 1024);
    Offset done = 0;
    auto skip = [&](Offset count) {
        if( ::lseek(fd, static_cast<off_t>(count), SEEK_CUR) < 0 ) {
            throw Error(systemError("create sparse extent", "output"));
        }
        done += count;
        task.report(done, total);
    };
    for( const auto &piece : ranges ) {
        const auto pattern = std::dynamic_pointer_cast<PatternSource>(piece.source);
        if( pattern && std::all_of(pattern->pattern().begin(), pattern->pattern().end(),
                                   [](std::uint8_t byte) { return byte == 0; }) ) {
            skip(piece.length);
            continue;
        }
        const auto file = std::dynamic_pointer_cast<FileSource>(piece.source);
        Offset cursor = piece.offset;
        const Offset end = checkedAdd(cursor, piece.length);
        bool sparse = file && file->regular();
        while( cursor < end ) {
            task.check();
            Offset dataEnd = end;
            if( sparse ) {
                errno = 0;
                const auto data = ::lseek(file->fd(), static_cast<off_t>(cursor), SEEK_DATA);
                if( data < 0 && errno == ENXIO ) {
                    skip(end - cursor);
                    break;
                }
                if( data < 0 ) {
                    if( errno != EINVAL && errno != ENOTSUP ) {
                        throw Error(systemError("locate data extent", file->path()));
                    }
                    sparse = false;
                } else {
                    const auto start = std::min<Offset>(static_cast<Offset>(data), end);
                    if( start > cursor ) {
                        skip(start - cursor);
                        cursor = start;
                    }
                    if( cursor == end ) {
                        break;
                    }
                    const auto hole = ::lseek(file->fd(), static_cast<off_t>(cursor), SEEK_HOLE);
                    if( hole < 0 ) {
                        throw Error(systemError("locate hole", file->path()));
                    }
                    dataEnd = std::min<Offset>(static_cast<Offset>(hole), end);
                    if( dataEnd <= cursor ) {
                        throw Error("Invalid sparse extent reported by filesystem");
                    }
                }
            }
            while( cursor < dataEnd ) {
                task.check();
                const auto count = static_cast<std::size_t>(std::min<Offset>(buffer.size(), dataEnd - cursor));
                piece.source->read(cursor, buffer.data(), count);
                writeAll(fd, buffer.data(), count);
                cursor += count;
                done += count;
                task.report(done, total);
            }
        }
    }
    if( ::ftruncate(fd, static_cast<off_t>(total)) != 0 ) {
        throw Error(systemError("set output length", "output"));
    }
    verify();
    task.report(total, total);
}

Document::Document(const std::string &path)
{
    if( !path.empty() ) {
        path_ = absolutePath(path);
        origin_ = std::make_shared<FileSource>(path_);
    }
    history_.push_back(Snapshot(origin_));
    saved_ = history_.front().root_;
    initializeSession();
}

void Document::initializeSession()
{
    session_ = createSession();
    try {
        lockFd_ = ::open((session_ + "/active.lock").c_str(), O_CREAT | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0600);
        if( lockFd_ < 0 || ::flock(lockFd_, LOCK_EX | LOCK_NB) != 0 ) {
            throw Error("Cannot lock recovery session");
        }
        additions_ = std::make_shared<AddSource>(session_ + "/changes.bin");
    } catch( ... ) {
        if( lockFd_ >= 0 ) {
            ::close(lockFd_);
            lockFd_ = -1;
        }
        removeSession(session_);
        throw;
    }
}

Document::~Document()
{
    if( lockFd_ >= 0 ) {
        ::close(lockFd_);
    }
    if( !preserveSession_ ) {
        removeSession(session_);
    }
    if( !preserveSession_ ) {
        for( const auto &link : recoveryLinks_ ) {
            struct stat now
            {
            };
            if( ::lstat(link.first.c_str(), &now) == 0 && now.st_dev == link.second.st_dev &&
                now.st_ino == link.second.st_ino ) {
                ::unlink(link.first.c_str());
            }
        }
    }
}

Snapshot Document::snapshot() const
{
    return history_[position_];
}
Offset Document::size() const
{
    return snapshot().size();
}
const std::string &Document::path() const
{
    return path_;
}
const std::string &Document::sessionPath() const
{
    return session_;
}
bool Document::dirty() const
{
    return recoveredDirty_ || snapshot().root_ != saved_;
}
bool Document::canUndo() const
{
    return position_ != 0;
}
bool Document::canRedo() const
{
    return position_ + 1 < history_.size();
}
void Document::undo()
{
    if( canUndo() ) {
        --position_;
    }
}
void Document::redo()
{
    if( canRedo() ) {
        ++position_;
    }
}

void Document::commit(Snapshot next)
{
    if( next.sameIdentity(snapshot()) ) {
        return;
    }
    // Подготовить новую историю до изменения состояния: bad_alloc оставляет документ прежним.
    std::vector<Snapshot> history(history_.begin(), history_.begin() + static_cast<std::ptrdiff_t>(position_ + 1));
    history.push_back(std::move(next));
    if( history.size() > 4096 ) {
        history.erase(history.begin());
    }
    history_.swap(history);
    position_ = history_.size() - 1;
}

void Document::replaceSnapshot(Offset offset, Offset removed, const Snapshot &data)
{
    checkRange(offset, removed, size());
    checkedAdd(size() - removed, data.size());
    if( !removed && !data.size() ) {
        return;
    }
    const auto current = snapshot();
    if( offset == 0 && removed == size() && data.sameIdentity(current) ) {
        return;
    }
    // Проверять только небольшой заменяемый диапазон, не сканируя большие файлы и шаблоны.
    if( removed == data.size() && removed <= NoOpComparisonLimit &&
        current.read(offset, static_cast<std::size_t>(removed)) == data.read(0, static_cast<std::size_t>(removed)) ) {
        return;
    }
    commit(current.replaced(offset, removed, data));
}

Snapshot Snapshot::replaced(Offset offset, Offset removed, const Snapshot &data) const
{
    checkRange(offset, removed, size());
    checkedAdd(size() - removed, data.size());
    const auto prefix = split(root_, offset);
    const auto suffix = split(prefix.second, removed);
    Snapshot result;
    result.root_ = join(join(prefix.first, data.root_), suffix.second);
    return result;
}

Snapshot Snapshot::slice(Offset offset, Offset length) const
{
    checkRange(offset, length, size());
    Snapshot result;
    result.root_ = split(split(root_, offset).second, length).first;
    return result;
}

Snapshot Snapshot::appended(const Snapshot &data) const
{
    Snapshot result;
    result.root_ = join(root_, data.root_);
    return result;
}

void Document::replace(Offset offset, Offset removed, const Bytes &data)
{
    checkRange(offset, removed, size());
    checkedAdd(size() - removed, data.size());
    if( removed == data.size() && removed <= NoOpComparisonLimit && snapshot().read(offset, data.size()) == data ) {
        return;
    }
    Snapshot inserted;
    if( !data.empty() ) {
        const auto start = additions_->append(data.data(), data.size());
        inserted.root_ = leaf({additions_, start, data.size()});
    }
    replaceSnapshot(offset, removed, inserted);
}

void Document::fill(Offset offset, Offset removed, Offset inserted, const Bytes &pattern)
{
    checkRange(offset, removed, size());
    checkedAdd(size() - removed, inserted);
    Snapshot data(std::make_shared<PatternSource>(pattern, inserted));
    replaceSnapshot(offset, removed, data);
}

void Document::insertFile(Offset offset, Offset removed, const std::string &path, const Task &task)
{
    checkRange(offset, removed, size());
    const auto source = std::make_shared<FileSource>(path);
    checkedAdd(size() - removed, source->size());
    const auto start = additions_->size();
    Bytes buffer(1024 * 1024);
    Offset done = 0;
    while( done < source->size() ) {
        task.check();
        const auto count = static_cast<std::size_t>(std::min<Offset>(buffer.size(), source->size() - done));
        source->read(done, buffer.data(), count);
        additions_->append(buffer.data(), count);
        done += count;
        task.report(done, source->size());
    }
    source->verify();
    task.check();
    replaceSnapshot(offset, removed, Snapshot::fromPieces({{additions_, start, done}}));
}

void Document::applySnapshot(const Snapshot &data)
{
    replaceSnapshot(0, size(), data);
}

Snapshot Document::stageSnapshot(const Snapshot &source, const Task &task) const
{
    const auto start = additions_->size();
    Offset done = 0;
    Bytes buffer(1024 * 1024);
    while( done < source.size() ) {
        task.check();
        const auto count = static_cast<std::size_t>(std::min<Offset>(buffer.size(), source.size() - done));
        source.read(done, buffer.data(), count);
        additions_->append(buffer.data(), count);
        done += count;
        task.report(done, source.size());
    }
    source.verify();
    task.check();
    return Snapshot::fromPieces({{additions_, start, done}});
}

void atomicExport(const Snapshot &snapshot, const std::string &name, Offset offset, Offset length, const Task &task,
                  std::size_t ownedHistoryLinks)
{
    checkRange(offset, length, snapshot.size());
    const auto path = absolutePath(name);
    const auto directory = parentPath(path);
    struct stat before
    {
    };
    const bool exists = ::lstat(path.c_str(), &before) == 0;
    if( !exists && errno != ENOENT ) {
        throw Error(systemError("stat destination", path));
    }
    if( exists && (!S_ISREG(before.st_mode) || before.st_nlink != 1 + ownedHistoryLinks) ) {
        throw Error("Atomic save requires a regular file without symbolic or multiple hard links; use Save As: " +
                    path);
    }
    if( exists && !ownedHistoryLinks && snapshot.references(before.st_dev, before.st_ino) ) {
        throw Error("Output aliases a snapshot source; use Document::save to preserve undo and recovery");
    }
    Output original;
    if( exists ) {
        original.fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if( original.fd < 0 || ::flock(original.fd, LOCK_EX | LOCK_NB) != 0 ) {
            throw Error(systemError("lock destination", path));
        }
    }
    Output output;
    std::string pattern = directory + "/.myhexeditor-save-XXXXXX";
    std::vector<char> temporary(pattern.begin(), pattern.end());
    temporary.push_back(0);
    output.fd = ::mkstemp(temporary.data());
    if( output.fd < 0 ) {
        throw Error(systemError("create save file", directory));
    }
    output.path = temporary.data();
    snapshot.writeTo(output.fd, offset, length, task);
    if( exists ) {
        if( ::fchown(output.fd, before.st_uid, before.st_gid) != 0 ||
            ::fchmod(output.fd, before.st_mode & 07777) != 0 ) {
            throw Error(systemError("preserve permissions", path));
        }
        copyAttributes(original.fd, output.fd);
    } else {
        // Не менять umask процесса: вычисление режима не должно влиять на рабочие потоки.
        if( ::fchmod(output.fd, 0600) != 0 ) {
            throw Error(systemError("set file mode", path));
        }
    }
    task.check();
    snapshot.verify();
    if( ::fsync(output.fd) != 0 ) {
        throw Error(systemError("sync output", path));
    }
    if( ::close(output.fd) != 0 ) {
        output.fd = -1;
        throw Error(systemError("close output", path));
    }
    output.fd = -1;
    struct stat now
    {
    };
    if( exists ? (::lstat(path.c_str(), &now) != 0 || !unchanged(before, now))
               : (::lstat(path.c_str(), &now) == 0 || errno != ENOENT) ) {
        throw Error("Destination changed during save: " + path);
    }
    task.check();
    if( ::rename(output.path.c_str(), path.c_str()) != 0 ) {
        throw Error(systemError("replace destination", path));
    }
    output.path.clear();
    Output parent;
    parent.fd = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if( parent.fd < 0 || ::fsync(parent.fd) != 0 ) {
        throw CommittedSaveError("File replaced, but directory sync failed; verify storage durability: " + path);
    }
}

Document::PreparedSave Document::prepareSave(const std::string &name)
{
    const auto destination = absolutePath(name);
    snapshot().verify();
    if( origin_ && destination == path_ ) {
        origin_->verify();
    }
    struct stat target
    {
    };
    const bool exists = ::lstat(destination.c_str(), &target) == 0;
    if( origin_ && destination == path_ && (!exists || !unchanged(origin_->stamp(), target)) ) {
        throw Error("Document destination changed outside myhexeditor; choose Save As");
    }
    std::set<std::shared_ptr<FileSource>> sources;
    auto collectSources = [&](const Snapshot &state) {
        for( const auto &piece : state.pieces() ) {
            auto source = std::dynamic_pointer_cast<FileSource>(piece.source);
            if( source && exists && source->stamp().st_dev == target.st_dev &&
                source->stamp().st_ino == target.st_ino ) {
                sources.insert(source);
            }
        }
    };
    for( const auto &state : history_ ) {
        collectSources(state);
    }
    Snapshot saved;
    saved.root_ = saved_;
    collectSources(saved);
    if( origin_ && exists && origin_->stamp().st_dev == target.st_dev && origin_->stamp().st_ino == target.st_ino ) {
        sources.insert(origin_);
    }
    std::size_t alreadyOwned = 0;
    for( const auto &source : sources ) {
        if( source->retained() ) {
            ++alreadyOwned;
        }
    }
    if( exists && (!S_ISREG(target.st_mode) || target.st_nlink != 1 + alreadyOwned) ) {
        throw Error("Use Save As for devices, symbolic links or files with multiple hard links");
    }
    // Сохранить исходник для Undo до замены. Повторная попытка после ошибки учитывает собственные ссылки.
    for( const auto &source : sources ) {
        source->retain(parentPath(destination));
    }
    checkpoint();
    return {snapshot(), destination, sources.size()};
}

void Document::PreparedSave::write(const Task &task) const
{
    atomicExport(snapshot, path, 0, snapshot.size(), task, ownedHistoryLinks);
}

void Document::finishSave(const PreparedSave &prepared)
{
    if( prepared.snapshot.root_ != snapshot().root_ ) {
        throw Error("Document changed during save");
    }
    auto source = std::make_shared<FileSource>(prepared.path);
    Snapshot clean(source);
    history_[position_] = clean;
    saved_ = clean.root_;
    recoveredDirty_ = false;
    origin_ = std::move(source);
    path_ = prepared.path;
    // Разметка GUI хранится отдельно, но ей по-прежнему нужен актуальный снимок документа.
    checkpoint();
}

void Document::save(const std::string &path, const Task &task)
{
    const auto prepared = prepareSave(path);
    try {
        prepared.write(task);
    } catch( const CommittedSaveError & ) {
        finishSave(prepared);
        throw;
    }
    finishSave(prepared);
}

void Document::exportRange(const std::string &path, Offset offset, Offset length, const Task &task) const
{
    struct stat target
    {
    };
    if( ::stat(path.c_str(), &target) == 0 ) {
        for( const auto &piece : snapshot().pieces() ) {
            const auto source = std::dynamic_pointer_cast<FileSource>(piece.source);
            if( source && source->stamp().st_dev == target.st_dev && source->stamp().st_ino == target.st_ino ) {
                throw Error("Export destination is a document source; use Save or choose a different file");
            }
        }
    }
    atomicExport(snapshot(), path, offset, length, task);
}

} // namespace myhexeditor
