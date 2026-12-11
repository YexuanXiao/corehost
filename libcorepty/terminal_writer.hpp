#pragma once

#include "libvtstate/buffer.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/io.hpp"

#include <algorithm>
#include <cassert>
#include <cstring>
#include <cstdlib>
#include <cstddef>
#include <span>

namespace corehost::conptyio
{

// vt_out sink. The serializer buffer is retained across flushes, and bytes are
// written to the terminal pipe in batches rather than per VT sequence.
class terminal_writer
{
  public:
    static constexpr std::size_t initial_capacity = 64 * 1024;

    explicit terminal_writer(win32::handle_view output)
        : output_{output}, close_requested_event_{win32::create_tag, /*manual_reset=*/true, /*initial=*/false}
    {
        buffer_.reserve(initial_capacity);
    }

    // Signals that the output pipe disappeared. The session loop treats this
    // exactly like a terminal/window close.
    [[nodiscard]] win32::event_view close_requested_event() const noexcept
    {
        return close_requested_event_.view();
    }

    [[nodiscard]] win32::handle_view output() const noexcept
    {
        return output_;
    }

    [[nodiscard]] vtserializer::byte_buffer &buffer() noexcept
    {
        return buffer_;
    }

    [[nodiscard]] bool empty() const noexcept
    {
        return buffer_.empty();
    }

    void flush() noexcept
    {
        if (!output_.valid())
        {
            buffer_.clear();
            return;
        }
        if (buffer_.empty())
        {
            return;
        }
        const auto result = win32::write_all(output_, buffer_.bytes());
        if (result.closed())
        {
            // The terminal disappeared while output was pending.
            // report the broken output pipe to the session loop so it can send
            // CTRL_CLOSE_EVENT and tear the session down cleanly.
            output_ = {};
            close_requested_event_.set();
            buffer_.clear();
            return;
        }
        if (result.failed())
        {
            std::abort();
        }
        buffer_.clear();
    }

  private:
    vtserializer::byte_buffer buffer_;
    win32::handle_view output_;
    win32::event close_requested_event_;
};

} // namespace corehost::conptyio
