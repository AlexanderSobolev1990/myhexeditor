//----------------------------------------------------------------------------------------------------------------------
/// \file analysis.hpp
/// \brief Потоковый поиск, сравнение, контрольные суммы, кодирование и дизассемблирование

#pragma once

#include "core/document.hpp"

#include <limits>

namespace myhexeditor
{

Offset parseOffset(const std::string &text);
Bytes parseHex(const std::string &text);
std::string hex(const std::uint8_t *data, std::size_t size, bool spaces = false);
inline std::string hex(const Bytes &data, bool spaces = false)
{
    return hex(data.data(), data.size(), spaces);
}

struct Search
{
    Bytes bytes;
    Bytes mask; ///< Пустая маска означает точное совпадение; 0xff сравнивает все биты.
    bool caseInsensitive = false; ///< Независимое от локали сравнение ASCII.
};

Search parseSearchHex(const std::string &text);
using Match = std::function<bool(Offset)>;
void find(const Snapshot &snapshot, const Search &pattern, Offset offset, Offset length, const Match &match,
          const Task &task = {}, bool backward = false);
struct Replacement
{
    Snapshot snapshot;
    Offset count = 0;
};
Replacement replaceMatches(const Snapshot &snapshot, const Search &search, const Bytes &replacement, Offset offset,
                           Offset length, const Task &task = {},
                           const std::function<void(Offset, Offset, Offset, Offset)> &remap = {});

struct Difference
{
    Offset offset = 0;
    Offset length = 0;
};
void compare(const Snapshot &first, const Snapshot &second, const std::function<bool(Difference)> &difference,
             const Task &task = {});
std::string checksum(const Snapshot &snapshot, const std::string &algorithm, Offset offset, Offset length,
                     const Task &task = {});
Snapshot xorView(const Snapshot &snapshot, const Bytes &key);
enum class ValueType {
    Binary,
    Ascii,
    UInt8,
    Int8,
    UInt16,
    Int16,
    UInt32,
    Int32,
    Float32,
    UInt64,
    Int64,
    Float64,
    UnixTime32,
    UnixTime32Unsigned,
    UnixTime64,
    UnixTime64Unsigned
};
struct InterpretedValue
{
    ValueType type;
    std::string value;
    bool valid = true; ///< Для UnixTime: дата находится в диапазоне 0001..9999 года.
};
/// \brief Возвращает только значения, для которых достаточно исходных байтов.
std::vector<InterpretedValue> interpretValues(const Bytes &data, bool bigEndian);
std::string interpret(const Bytes &data, bool bigEndian);
std::string disassemble(const Bytes &data, Offset address, unsigned bits);
std::string dump(const Snapshot &snapshot, Offset offset, std::size_t length);

struct Annotation
{
    Offset begin = 0;
    Offset end = 0; ///< Исключённая правая граница.
    std::string text;
    std::string color = "#83cf45";
};
std::vector<Annotation> importTags(const std::string &path, Offset size, Offset base = 0);
void exportTags(const std::string &path, const std::string &document, const std::vector<Annotation> &tags);

} // namespace myhexeditor
