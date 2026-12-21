#pragma once

// 测试专用装配：console_context + console_shared_state + console_api 捆在一起，
// 让测试只写一个对象就能同时驱动状态、API 与输出。
//
// 生产装配不使用它：三个 app 各自持有 context/shared/api。
// 这里没有任何 IO 状态，也不含 unique_ptr/可空成员——测试构造
// 的每个 console_kernel 都一定有 context、锁/事件与 api。

#include "condrv_objects.hpp"
#include "console_api.hpp"
#include "console_context.hpp"
#include "console_output.hpp"
#include "console_shared_state.hpp"
#include "console_state.hpp"
#include "input.hpp"
#include "process_registry.hpp"
#include "screen_buffer.hpp"
#include "win32/event.hpp"

#include <cstddef>
#include <cstdint>

namespace corehost::console
{

class console_kernel
{
  public:
    console_kernel(interop::cell_extent size, coreio::process_registry &processes, coreio::condrv_objects &objects,
                   coreio::window_endpoint &window, coreio::input_payload_reader &payload,
                   win32::handle_view input_event,
                   config::text_measurement measurement = config::default_text_measurement,
                   bool ambiguous_is_wide = false, win32::handle_view space_event = {},
                   std::size_t scrollback_lines = 3000)
        : shared_{}, context_{size,
                              input_event,
                              space_event,
                              measurement,
                              ambiguous_is_wide,
                              console_state::default_output_mode,
                              scrollback_lines},
          processes_{processes}, api_{context_.screen(), context_.state(), context_.input(),      objects, window,
                                      processes_,        payload,          host_console_surface{}}
    {
    }

    console_kernel(const console_kernel &) = delete;
    console_kernel &operator=(const console_kernel &) = delete;

    [[nodiscard]] screen::screen_buffer &screen() noexcept
    {
        return context_.screen();
    }

    [[nodiscard]] const screen::screen_buffer &screen() const noexcept
    {
        return context_.screen();
    }

    [[nodiscard]] console_state &state() noexcept
    {
        return context_.state();
    }

    [[nodiscard]] const console_state &state() const noexcept
    {
        return context_.state();
    }

    [[nodiscard]] consoleinput::input_channel &input() noexcept
    {
        return context_.input();
    }

    [[nodiscard]] console_context &context() noexcept
    {
        return context_;
    }

    [[nodiscard]] console_shared_state &shared_state() noexcept
    {
        return shared_;
    }

    [[nodiscard]] coreio::process_registry &processes() noexcept
    {
        return processes_;
    }

    [[nodiscard]] consoleapi::host_console_api &api() noexcept
    {
        return api_;
    }

    [[nodiscard]] console_output take_output() noexcept
    {
        return context_.take_output();
    }

    [[nodiscard]] win32::srwlock &lock() noexcept
    {
        return shared_.lock();
    }

    void bump_damage() noexcept
    {
        shared_.bump_damage();
    }

    [[nodiscard]] std::uint64_t damage_epoch() const noexcept
    {
        return shared_.damage_epoch();
    }

    [[nodiscard]] win32::event_view damage_event() const noexcept
    {
        return shared_.damage_event();
    }

    void resize(std::uint16_t width, std::uint16_t height) noexcept
    {
        context_.resize(width, height);
    }

    void clear_screen() noexcept
    {
        context_.clear_screen();
    }

  private:
    console_shared_state shared_;
    console_context context_;
    coreio::process_registry &processes_;
    consoleapi::host_console_api api_;
};

} // namespace corehost::console
