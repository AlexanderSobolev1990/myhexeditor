//----------------------------------------------------------------------------------------------------------------------
/// \file types.hpp
/// \brief Общие типы, проверка диапазонов и отмена операций; зависимости от Qt отсутствуют

#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace MyHexEditor
{
using Offset = std::uint64_t;
using Bytes = std::vector<std::uint8_t>;

class Error : public std::runtime_error
{
public:
    explicit Error(const std::string &message) : std::runtime_error(message) {}
};

class Cancelled final : public Error
{
public:
    Cancelled() : Error("Operation cancelled") {}
};

/// \brief Содержимое уже заменено, но подтверждение долговечности каталога завершилось ошибкой.
class CommittedSaveError final : public Error
{
public:
    explicit CommittedSaveError(const std::string &message) : Error(message) {}
};

struct Task
{
    const std::atomic<bool> *cancel = nullptr;
    std::function<void(Offset, Offset)> progress;
    void check() const
    {
        if( cancel && cancel->load(std::memory_order_relaxed) ) {
            throw Cancelled();
        }
    }
    void report(Offset done, Offset total) const
    {
        check();
        if( progress ) {
            progress(done, total);
        }
    }
};

inline Offset checkedAdd(Offset first, Offset second)
{
    const auto maximum = static_cast<Offset>(std::numeric_limits<std::int64_t>::max());
    if( first > maximum || second > maximum - first ) {
        throw Error("Document exceeds the supported 64-bit file offset range");
    }
    return first + second;
}

inline void checkRange(Offset offset, Offset length, Offset size)
{
    if( offset > size || length > size - offset ) {
        throw Error("Range exceeds document bounds");
    }
}

} // namespace MyHexEditor
