#pragma once

#include "console_output.hpp"
#include "console_output.hpp"
#include "libconsolestate/console_state.hpp"
#include "input.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libscreen/screen_buffer.hpp"
#include "win32/event.hpp"

#include <cstddef>
#include <cstdint>

namespace corehost::console
{

// 控制台状态本体：屏幕、终端状态（含输出增量）、输入缓冲区与输入通道。
// 生产装配直接持有它 + console_shared_state + console_api。
class console_context
{
  public:
    console_context(interop::cell_extent size, win32::handle_view input_event, win32::handle_view space_event,
                    config::text_measurement measurement, bool ambiguous_is_wide, std::uint32_t output_mode,
                    std::size_t scrollback_lines)
        : screen_{size, scrollback_lines}, state_{size.columns, size.rows, output_mode}, input_state_{},
          input_{input_state_, input_event, space_event}
    {
        state_.measurement = measurement;
        state_.ambiguous_is_wide = ambiguous_is_wide;
    }

    console_context(const console_context &) = delete;
    console_context &operator=(const console_context &) = delete;

    [[nodiscard]] screen::screen_buffer &screen() noexcept
    {
        return screen_;
    }

    [[nodiscard]] const screen::screen_buffer &screen() const noexcept
    {
        return screen_;
    }

    [[nodiscard]] console_state &state() noexcept
    {
        return state_;
    }

    [[nodiscard]] const console_state &state() const noexcept
    {
        return state_;
    }

    [[nodiscard]] consoleinput::input_channel &input() noexcept
    {
        return input_;
    }

    // 取走本帧的输出增量。必须在持有装配层锁时调用，一次 drain 只调用一次。
    [[nodiscard]] console_output take_output() noexcept
    {
        console_output output{screen_, state_};
        output.scroll_lines = screen_.take_scroll_up();
        output.alternate_changed = state_.output.alternate_changed;
        state_.output.alternate_changed = false;
        output.viewport_changed = state_.output.take_viewport_changed();
        output.damage = screen_.has_damage();
        output.cursor_changed = state_.output.take_cursor_changed();
        output.title_changed = state_.output.take_title_changed();
        output.cwd_changed = state_.output.take_cwd_changed();
        output.scrollback_cleared = state_.output.take_scrollback_cleared();
        output.window_visibility_changed = state_.output.take_window_visibility_changed();
        return output;
    }

    // 尺寸与清屏只操作状态本身，与 VT 解析、窗口、ConDrv 无关。
    void resize(std::uint16_t width, std::uint16_t height) noexcept
    {
        if (width == 0 || height == 0)
        {
            return;
        }

        state_.resize(width, height);
        screen_.resize(interop::cell_extent{interop::to_column_count(width), interop::to_row_count(height)},
                       state_.default_style);
        screen_.set_viewport(interop::cell_rect{0, 0, interop::to_column_count(width), interop::to_row_count(height)});
    }

    // UI window resize can provide the old visible row window so only the
    // visible history lines are reflowed; non-UI resize keeps the full path.
    void resize_window(std::uint16_t width, std::uint16_t height, interop::row_window visible) noexcept
    {
        if (width == 0 || height == 0)
        {
            return;
        }

        state_.resize(width, height);
        screen_.resize_with_visible_history(
            interop::cell_extent{interop::to_column_count(width), interop::to_row_count(height)}, state_.default_style,
            visible);
        screen_.set_viewport(interop::cell_rect{0, 0, interop::to_column_count(width), interop::to_row_count(height)});
    }

    void clear_screen() noexcept
    {
        screen_.clear(state_.default_style);
        screen_.set_cursor_position(std::size_t{0}, std::size_t{0});
    }

  private:
    // 单 screen buffer 模型；Win32 CreateConsoleScreenBuffer 的独立
    // buffer registry。
    screen::screen_buffer screen_;
    console_state state_;
    consoleinput::input_state input_state_;
    consoleinput::input_channel input_;
};

} // namespace corehost::console
