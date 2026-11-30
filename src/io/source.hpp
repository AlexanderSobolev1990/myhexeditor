//----------------------------------------------------------------------------------------------------------------------
/// \file source.hpp
/// \brief Позиционный ввод-вывод и проверка неизменности источника

#pragma once

#include "core/types.hpp"

#include <memory>
#include <mutex>
#include <sys/stat.h>

namespace myhexeditor
{

class Source
{
public:
    virtual ~Source() = default;
    virtual Offset size() const = 0;
    virtual void read(Offset offset, std::uint8_t *output, std::size_t length) const = 0;
    virtual void verify() const = 0;
    virtual std::string path() const = 0;
    virtual bool references(dev_t, ino_t) const
    {
        return false;
    }
};

class FileSource final : public Source
{
public:
    explicit FileSource(const std::string &path);
    ~FileSource() override;
    FileSource(const FileSource &) = delete;
    FileSource &operator=(const FileSource &) = delete;
    Offset size() const override;
    void read(Offset offset, std::uint8_t *output, std::size_t length) const override;
    void verify() const override;
    std::string path() const override;
    bool regular() const;
    int fd() const;
    const struct stat &stamp() const;
    void retain(const std::string &directory);
    bool retained() const;
    void adoptRetention();
    void disownRetention() noexcept;
    bool references(dev_t device, ino_t inode) const override;

private:
    int fd_ = -1;
    mutable std::mutex mutex_;
    std::string path_;
    std::string retained_;
    struct stat stamp_
    {
    };
    Offset size_ = 0;
};

class AddSource final : public Source
{
public:
    explicit AddSource(const std::string &path, bool existing = false);
    ~AddSource() override;
    Offset size() const override;
    void read(Offset offset, std::uint8_t *output, std::size_t length) const override;
    void verify() const override;
    std::string path() const override;
    Offset append(const std::uint8_t *input, std::size_t length);
    void sync();

private:
    int fd_ = -1;
    std::string path_;
    std::atomic<Offset> size_{0};
    std::mutex writeMutex_;
};

class PatternSource final : public Source
{
public:
    PatternSource(Bytes pattern, Offset length);
    Offset size() const override;
    void read(Offset offset, std::uint8_t *output, std::size_t length) const override;
    void verify() const override;
    std::string path() const override;
    const Bytes &pattern() const;

private:
    Bytes pattern_;
    Offset size_;
};

std::string systemError(const std::string &operation, const std::string &path);
void writeAll(int fd, const std::uint8_t *data, std::size_t length);
std::string absolutePath(const std::string &path);
std::string parentPath(const std::string &path);
/// \brief Вернуть путь и существующие варианты с другим регистром последнего компонента; точный путь идёт первым
std::vector<std::string> caseVariants(const std::string &path);
std::string createSession();
void removeSession(const std::string &path) noexcept;
std::vector<std::string> recoverySessions();

} // namespace myhexeditor
