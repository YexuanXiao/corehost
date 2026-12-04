#pragma once

#include "console_api.hpp"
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

// Mode-neutral owner of console state. It deliberately knows nothing about
// HWNDs, ConDrv, ConPTY handles, rendering, or terminal serialization.
class console_kernel
{
  public:
    // input_event 由入口登记并传入；内核只保存非拥有视图，见成员注释。
    console_kernel(std::size_t width, std::size_t height, coreio::input_payload_reader &payload,
                   win32::handle_view input_event, win32::handle_view space_event = {},
                   std::size_t scrollback_lines = 3000)
        : screen_{width, height, scrollback_lines}, state_{width, height}, input_{input_event, space_event},
          processes_{}, api_{screen_, state_, input_, 0, processes_, payload}
    {
    }

    console_kernel(const console_kernel &) = delete;
    console_kernel &operator=(const console_kernel &) = delete;

    [[nodiscard]] screen::screen_buffer &screen() noexcept
    {
        return screen_;
    }

    [[nodiscard]] const screen::screen_buffer &screen() const noexcept
    {
        return screen_;
    }

    [[nodiscard]] console::console_state &state() noexcept
    {
        return state_;
    }

    [[nodiscard]] const console::console_state &state() const noexcept
    {
        return state_;
    }

    [[nodiscard]] consoleinput::input_queue &input() noexcept
    {
        return input_;
    }

    [[nodiscard]] coreio::process_registry &processes() noexcept
    {
        return processes_;
    }

    [[nodiscard]] consoleapi::console_api &api() noexcept
    {
        return api_;
    }

    [[nodiscard]] console_output take_output() noexcept
    {
        console_output output;
        output.screen = &screen_;
        output.state = &state_;
        output.scroll_lines = screen_.take_scroll_up();
        output.alternate_changed = state_.alternate_changed;
        state_.alternate_changed = false;
        output.viewport_changed = state_.take_viewport_changed();
        output.damage = screen_.has_damage();
        output.cursor_changed = state_.take_cursor_changed();
        output.cursor_attributes_changed = state_.take_cursor_attributes_changed();
        return output;
    }

    // ── 跨线程通道（见 iomodel.md）─────────────────────────────
    [[nodiscard]] win32::srwlock &lock() noexcept
    {
        return shared_.lock();
    }

    // 控制台线程持锁调用；一次 drain 只调用一次。
    void bump_damage() noexcept
    {
        shared_.bump_damage();
    }

    [[nodiscard]] std::uint64_t damage_epoch() const noexcept
    {
        return shared_.damage_epoch();
    }

    [[nodiscard]] win32::handle_view damage_event() const noexcept
    {
        return shared_.damage_event();
    }

    // ── 尺寸与清屏：只操作 kernel 自己的 screen/state ──────────────────
    // 这两件事与 VT 解析无关，窗口模式（corehostw）只需要它们，
    // 因此放在 kernel 上，而不是放在需要解析器的 ingress 上。
    void resize(std::uint16_t width, std::uint16_t height) noexcept
    {
        if (width == 0 || height == 0)
        {
            return;
        }

        const auto old_position = screen_.cursor_position();
        screen::coord cursor{static_cast<std::int32_t>(old_position.x), static_cast<std::int32_t>(old_position.y)};
        state_.resize(width, height);
        screen_.resize(width, height, state_.default_style, &cursor);
        screen_.set_viewport(
            screen::rect{0, 0, static_cast<std::int32_t>(width) - 1, static_cast<std::int32_t>(height) - 1});
        screen_.set_cursor_position(cursor);
    }

    void clear_screen() noexcept
    {
        screen_.clear(state_.default_style);
        screen_.set_cursor_position(std::size_t{0}, std::size_t{0});
    }

  private:
    console_shared_state shared_;
    screen::screen_buffer screen_;
    console::console_state state_;
    consoleinput::input_queue input_;
    coreio::process_registry processes_;
    consoleapi::console_api api_;
};

} // namespace corehost::console
