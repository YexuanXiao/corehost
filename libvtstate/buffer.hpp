#pragma once

#include "utility/numeric.hpp"
#include "utility/raw_buffer.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace corehost::vtserializer
{

// Reusable serializer output buffer. clear() keeps capacity so callers can
// serialize batch after batch without reallocating.
class byte_buffer
{
  public:
    using value_type = char8_t;

    void reserve(std::size_t capacity)
    {
        bytes_.reserve(capacity);
    }

    void clear() noexcept
    {
        bytes_.clear();
    }

    void swap(byte_buffer &other) noexcept
    {
        bytes_.swap(other.bytes_);
    }

    [[nodiscard]] bool empty() const noexcept
    {
        return bytes_.empty();
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
        return bytes_.size();
    }

    [[nodiscard]] std::size_t capacity() const noexcept
    {
        return bytes_.capacity();
    }

    [[nodiscard]] std::span<const char8_t> bytes() const noexcept
    {
        return std::span<const char8_t>{bytes_};
    }

    [[nodiscard]] char8_t *mutable_data() noexcept
    {
        return bytes_.data();
    }

    void resize(std::size_t size)
    {
        bytes_.resize(size);
    }

    void append(std::span<const char8_t> value)
    {
        bytes_.append_range(value);
    }

    template <typename Range>
    void append_range(const Range &value)
    {
        bytes_.append_range(value);
    }

    void append_text(std::u8string_view value)
    {
        append(std::span<const char8_t>{value.data(), value.size()});
    }

    void append_number(int value)
    {
        char buffer[16];
        const auto length = utility::format_integer(buffer, buffer + sizeof(buffer), value);
        append_text(std::u8string_view{reinterpret_cast<const char8_t *>(buffer), length});
    }

    void push_back(char8_t value)
    {
        bytes_.push_back(value);
    }

  private:
    utility::raw_byte_vector<char8_t> bytes_;
};

} // namespace corehost::vtserializer