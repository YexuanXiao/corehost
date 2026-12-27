#pragma once

#include <cstddef>
#include <cstdint>

namespace corehost::conptyio
{

enum class pty_signal : std::uint16_t
{
    show_hide_window = 1,
    clear_buffer = 2,
    set_parent = 3,
    resize_window = 8,
};

[[nodiscard]] inline std::size_t payload_size_for(std::uint16_t id) noexcept
{
    switch (static_cast<pty_signal>(id))
    {
    case pty_signal::show_hide_window:
    case pty_signal::clear_buffer:
        return sizeof(std::uint16_t);
    case pty_signal::set_parent:
        return sizeof(std::uint64_t);
    case pty_signal::resize_window:
        return sizeof(std::uint32_t);
    default:
        return 0;
    }
}

} // namespace corehost::conptyio
