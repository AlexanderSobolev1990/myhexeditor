//----------------------------------------------------------------------------------------------------------------------
/// \file document.hpp
/// \brief Неизменяемые снимки двоичного документа и транзакционное редактирование

#pragma once

#include "io/source.hpp"

#include <memory>
#include <vector>

namespace MyHexEditor
{
struct Piece
{
    std::shared_ptr<Source> source;
    Offset offset = 0;
    Offset length = 0;
};

struct Node;

class Snapshot
{
public:
    Snapshot() = default;
    explicit Snapshot(const std::shared_ptr<Source> &source);
    Offset size() const;
    Bytes read(Offset offset, std::size_t length) const;
    void read(Offset offset, std::uint8_t *output, std::size_t length) const;
    void verify() const;
    std::vector<Piece> pieces() const;
    void writeTo(int fd, Offset offset, Offset length, const Task &task = {}) const;
    static Snapshot fromPieces(const std::vector<Piece> &pieces);
    Snapshot replaced(Offset offset, Offset removed, const Snapshot &data) const;
    Snapshot slice(Offset offset, Offset length) const;
    Snapshot appended(const Snapshot &data) const;
    bool references(dev_t device, ino_t inode) const;
    bool sameIdentity(const Snapshot &other) const;

private:
    std::shared_ptr<const Node> root_;
    friend class Document;
};

/// \brief Ограничения истории относятся к метаданным; сами изменённые байты находятся на диске.
class Document
{
public:
    explicit Document(const std::string &path = {});
    ~Document();
    Document(const Document &) = delete;
    Document &operator=(const Document &) = delete;
    Snapshot snapshot() const;
    Offset size() const;
    const std::string &path() const;
    bool dirty() const;
    bool canUndo() const;
    bool canRedo() const;
    void undo();
    void redo();
    void replace(Offset offset, Offset removed, const Bytes &data);
    void fill(Offset offset, Offset removed, Offset inserted, const Bytes &pattern);
    void insertFile(Offset offset, Offset removed, const std::string &path, const Task &task = {});
    Snapshot stageSnapshot(const Snapshot &snapshot, const Task &task = {}) const;
    void replaceSnapshot(Offset offset, Offset removed, const Snapshot &data);
    void applySnapshot(const Snapshot &data);
    void save(const std::string &path, const Task &task = {});
    struct PreparedSave
    {
        Snapshot snapshot;
        std::string path;
        std::size_t ownedHistoryLinks = 0;
        void write(const Task &task = {}) const;
    };
    PreparedSave prepareSave(const std::string &path);
    void finishSave(const PreparedSave &prepared);
    void exportRange(const std::string &path, Offset offset, Offset length, const Task &task = {}) const;
    void checkpoint(bool force = false) const;
    static std::unique_ptr<Document> recover(const std::string &session);
    const std::string &sessionPath() const;

private:
    struct RecoverTag
    {
    };
    Document(RecoverTag, const std::string &session);
    void commit(Snapshot snapshot);
    void initializeSession();
    std::string path_;
    std::string session_;
    std::shared_ptr<AddSource> additions_;
    std::shared_ptr<FileSource> origin_;
    std::vector<Snapshot> history_;
    std::size_t position_ = 0;
    std::shared_ptr<const Node> saved_;
    int lockFd_ = -1;
    bool preserveSession_ = false;
    bool recoveredDirty_ = false;
    std::vector<std::pair<std::string, struct stat>> recoveryLinks_;
};

void atomicExport(const Snapshot &snapshot, const std::string &path, Offset offset, Offset length,
                  const Task &task = {}, std::size_t ownedHistoryLinks = 0);

} // namespace MyHexEditor
