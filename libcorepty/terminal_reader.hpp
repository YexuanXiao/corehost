#pragma once

#include "win32/handle.hpp"
#include "win32/io.hpp"

#include "utility/raw_buffer.hpp"
#include "libvtparser/utf8.hpp"

#include <array>
#include <span>

namespace corehost::conptyio
{

// Batched vt_in reader. Bytes are read into a reusable buffer, decoded into a
// reusable UTF-16 buffer, and incomplete UTF-8 tails are retained across reads.
class terminal_reader
{
  public:
    explicit terminal_reader(win32::handle_view input) noexcept : input_{input}
    {
    }

    [[nodiscard]] bool read_batch()
    {
        const auto result = win32::read_some(input_, std::span<char8_t>{bytes_});
        if (result.closed())
        {
            return false;
        }
        if (result.failed())
        {
            throw result.error;
        }
        if (result.bytes == 0)
        {
            return false;
        }

        decoder_.decode(std::span<const char8_t>{bytes_.data(), result.bytes}, codepoints_);
        return true;
    }

    [[nodiscard]] std::span<const char16_t> codepoints() const noexcept
    {
        return codepoints_;
    }

  private:
    win32::handle_view input_;
    std::array<char8_t, 4096> bytes_{};
    vtparser::utf8_decoder decoder_;
    utility::raw_u16buffer codepoints_;
};

} // namespace corehost::conptyio
