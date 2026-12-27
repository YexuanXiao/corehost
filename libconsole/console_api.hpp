#pragma once

#include "libconsolestate/console_state.hpp"
#include "libvtparser/vt_parser.hpp"
#include "libvtstate/apply.hpp"
#include "libvtstate/vtstate.hpp"
#include "libvtstate/terminal_response.hpp"
#include "libscreen/screen_buffer.hpp"

#include "libinterop/win32_types.hpp"
#include "console_surface.hpp"
#include "input.hpp"
#include "key_input.hpp"
#include "vt_output_processor.hpp"
#include "line_editor.hpp"
#include "libcoreio/input_payload.hpp"
#include "libcoreio/process_registry.hpp"
#include "libcoreio/condrv_objects.hpp"

#include "libcoreio/condrv_io.hpp"
#include "libcoreio/console_ctrl.hpp"
#include "libcoreio/console_server_msg.hpp"
#include "os/Console/conmsgl1.h"
#include "os/Console/ntcon.h"
#include "os/Console/conmsgl2.h"
#include "os/Console/conmsgl3.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cassert>
#include <cstring>
#include <ranges>
#include <span>
#include <string>
#include <utility>
#include <vector>
#include <string_view>

namespace corehost::consoleapi
{

namespace detail
{
// Mirrors the cooked editor into the caller's output buffer. It is a free
// function taking the editor by reference so the read loop needs no capturing
// closure; `units` and `cursor` are updated in place.
inline void refresh_cooked_echo(const consoleinput::line_editor &editor, char16_t *output, std::size_t max_units,
                                std::size_t &units, std::size_t &cursor) noexcept
{
    units = std::min<std::size_t>(editor.text().size(), max_units);
    if (units != 0)
    {
        std::copy_n(editor.text().data(), units, output);
    }
    cursor = std::min(editor.cursor(), units);
}

// COLORREF uses 0x00BBGGRR while console_state stores terminal colors as
// 0x00RRGGBB. Swapping the red and blue channels converts either direction.
constexpr std::uint32_t swap_red_blue(std::uint32_t color) noexcept
{
    return ((color & 0x000000FFu) << 16) | (color & 0x0000FF00u) | ((color & 0x00FF0000u) >> 16);
}
} // namespace detail

// API numbers are level-tagged in their high byte. Keep the per-level
// normalized order identical to the ABI enums so callers can switch on a
// zero-based value.
enum class level1_api : std::uint32_t
{
    get_cp,
    get_mode,
    set_mode,
    get_number_of_input_events,
    get_console_input,
    read_console,
    write_console,
    notify_last_close,
    get_lang_id,
    map_bitmap,
};

enum class level2_api : std::uint32_t
{
    fill_console_output,
    generate_ctrl_event,
    set_active_screen_buffer,
    flush_input_buffer,
    set_cp,
    get_cursor_info,
    set_cursor_info,
    get_screen_buffer_info,
    set_screen_buffer_info,
    set_screen_buffer_size,
    set_cursor_position,
    get_largest_window_size,
    scroll_screen_buffer,
    set_text_attribute,
    set_window_info,
    read_console_output_string,
    write_console_input,
    write_console_output,
    write_console_output_string,
    read_console_output,
    get_title,
    set_title,
};

enum class level3_api : std::uint32_t
{
    get_number_of_fonts,
    get_mouse_info,
    get_font_info,
    get_font_size,
    get_current_font,
    set_font,
    set_icon,
    invalidate_bitmap_rect,
    vdm_operation,
    set_cursor,
    show_cursor,
    menu_control,
    set_palette,
    set_display_mode,
    register_vdm,
    get_hardware_state,
    set_hardware_state,
    get_display_mode,
    add_alias,
    get_alias,
    get_aliases_length,
    get_alias_exes_length,
    get_aliases,
    get_alias_exes,
    expunge_command_history,
    set_number_of_commands,
    get_command_history_length,
    get_command_history,
    set_key_shortcuts,
    set_menu_close,
    get_keyboard_layout_name,
    get_console_window,
    char_type,
    set_local_eudc,
    set_cursor_mode,
    get_cursor_mode,
    register_os2,
    set_os2_oem_format,
    get_nls_mode,
    set_nls_mode,
    get_selection_info,
    get_console_process_list,
    get_history,
    set_history,
    set_current_font,
};

static_assert(static_cast<std::uint32_t>(level1_api::map_bitmap) ==
              static_cast<std::uint32_t>(ConsolepMapBitmap - CONSOLE_FIRST_API_NUMBER(1)));
static_assert(static_cast<std::uint32_t>(level2_api::set_title) ==
              static_cast<std::uint32_t>(ConsolepSetTitle - CONSOLE_FIRST_API_NUMBER(2)));
static_assert(static_cast<std::uint32_t>(level3_api::get_console_process_list) ==
              static_cast<std::uint32_t>(ConsolepGetConsoleProcessList - CONSOLE_FIRST_API_NUMBER(3)));
static_assert(static_cast<std::uint32_t>(level3_api::set_current_font) ==
              static_cast<std::uint32_t>(ConsolepSetCurrentFont - CONSOLE_FIRST_API_NUMBER(3)));

// Native console-facing operations. This layer owns cursor advancement and
// ABI projection, while libscreen owns cell storage. The compile-time Surface
// isolates terminal-less and ConPTY output/query policy without virtual calls.
enum class pending_read_kind : std::uint8_t
{
    none,
    console_read,
    console_read_unbuffered,
    console_input,
};

enum class read_termination : std::uint8_t
{
    none,
    ctrl_c,
    ctrl_break,
    handle_closing,
    thread_dying,
};

// 一次控制台事务内尚未收尾的控制事件状态。字段由控制台锁保护，由
// console_session::finish_control_events 统一取走并在锁外交付。目标进程
// 缓冲区也属于这里，避免在 console_api 顶层散落控制事件字段。
class pending_control_state
{
  public:
    void raise_api_event(DWORD event, DWORD process_group) noexcept
    {
        flags_ |= coreio::console_ctrl_flags(event);
        limiting_process_id_ = process_group;
    }

    void record_ctrl_c() noexcept
    {
        flags_ |= coreio::console_ctrl_c_flag;
        // 保持既有优先级：同一事务内 Ctrl+Break 终止原因优先于 Ctrl+C。
        if (termination_ != read_termination::ctrl_break)
        {
            termination_ = read_termination::ctrl_c;
        }
    }

    void record_ctrl_break() noexcept
    {
        flags_ |= coreio::console_ctrl_break_flag;
        termination_ = read_termination::ctrl_break;
    }

    std::vector<std::pair<DWORD, DWORD>> take_events(coreio::process_registry &processes)
    {
        const auto flags = std::exchange(flags_, 0);
        const auto limiting_process = std::exchange(limiting_process_id_, 0);
        if (flags == 0)
        {
            return {};
        }
        targets_.resize(processes.size());
        const auto count = processes.copy_for_group(limiting_process, targets_);
        if (count == 0)
        {
            return {};
        }
        const bool ctrl_c = (flags & coreio::console_ctrl_c_flag) != 0;
        const bool ctrl_break = (flags & coreio::console_ctrl_break_flag) != 0;
        if (!ctrl_c && !ctrl_break)
        {
            return {};
        }
        std::vector<std::pair<DWORD, DWORD>> events;
        events.reserve(static_cast<std::size_t>(count) * (static_cast<std::size_t>(ctrl_c) +
                                                         static_cast<std::size_t>(ctrl_break)));
        const auto targets = std::span{targets_}.first(static_cast<std::size_t>(count));
        for (const auto process : targets)
        {
            if (ctrl_c)
            {
                events.emplace_back(CTRL_C_EVENT, static_cast<DWORD>(process));
            }
            if (ctrl_break)
            {
                events.emplace_back(CTRL_BREAK_EVENT, static_cast<DWORD>(process));
            }
        }
        return events;
    }

    [[nodiscard]] read_termination take_termination() noexcept
    {
        return std::exchange(termination_, read_termination::none);
    }

  private:
    utility::raw_byte_vector<std::int32_t> targets_{};
    std::uint32_t flags_{};
    DWORD limiting_process_id_{};
    read_termination termination_{read_termination::none};
};

template <typename Surface>
class console_api
{
    // INPUT_READ_HANDLE_DATA equivalent: text left over from an alias
    // expansion or a multiline read on one input handle. It must survive until
    // the next ReadConsole on that handle consumes it.
    struct pending_input_state
    {
        std::u16string input;
        std::uintptr_t object{};
        std::uintptr_t process{};
        bool multiline{};
    };

  public:
    using pending_read_kind = corehost::consoleapi::pending_read_kind;
    console_api(screen::screen_buffer &buffer, console::console_state &state, consoleinput::input_channel &input,
                coreio::condrv_objects &objects, coreio::window_endpoint &window, coreio::process_registry &processes,
                coreio::input_payload_reader &payload, Surface surface) noexcept
        : buffer_{buffer}, state_{state}, input_{input}, objects_{objects}, window_{window}, processes_{processes},
          payload_{payload}, surface_{std::move(surface)}, output_processor_{surface_, buffer_, state_, input_}
    {
        state_.last_window_size = interop::cell_extent{buffer_.width(), buffer_.height()};
        state_.plain_style = buffer_.style_for_attributes(0x07);
    }

    [[nodiscard]] console::vt_output_processor<Surface> &output_processor() noexcept
    {
        return output_processor_;
    }

    void fill_cells(interop::cell_rect area, char16_t character, std::uint16_t attributes) noexcept
    {
        buffer_.fill_chars(area, character);
        buffer_.fill_attrs(area, attributes);
    }

    void scroll_cells(interop::cell_rect source, interop::cell_rect clip, bool use_clip,
                      screen::coord destination) noexcept
    {
        buffer_.copy_rect(source, clip, use_clip, destination);
    }

    // 校验 CONSOLE_MSG_HEADER 并拆出 ApiNumber 的层号与 API 序号。层号 0 表示
    // 消息非法，此时已按对应状态完成；真实层号从 1 开始，不会与 0 冲突。
    [[nodiscard]] static std::pair<std::uint32_t, std::uint32_t> classify_message(coreio::io_msg &message) noexcept
    {
        if (message.descriptor.InputSize < sizeof(CONSOLE_MSG_HEADER))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return {0, 0};
        }

        const auto *header = reinterpret_cast<const CONSOLE_MSG_HEADER *>(message.body);
        const auto body_size = static_cast<std::size_t>(message.descriptor.InputSize - sizeof(CONSOLE_MSG_HEADER));
        if (header->ApiDescriptorSize != 0 &&
            (header->ApiDescriptorSize > sizeof(message.body) || header->ApiDescriptorSize > body_size))
        {
            coreio::prepare_completion(message, coreio::error::status_illegal_function);
            return {0, 0};
        }
        return {header->ApiNumber >> 24, header->ApiNumber & 0x00FFFFFFu};
    }

    void handle(coreio::io_msg &message) noexcept
    {
        // dispatch_read_kind_ describes only the request currently being
        // dispatched. The ConDrv reader keeps dispatching unrelated requests
        // while earlier reads are suspended, so a stale value must never make
        // a later control/query request look pending.
        dispatch_read_kind_ = pending_read_kind::none;
        const auto [layer, api] = classify_message(message);
        switch (layer)
        {
        case 0:
            break;
        case 1:
            switch (static_cast<level1_api>(api))
            {
            case level1_api::get_cp:
                get_code_page(message);
                break;
            case level1_api::get_mode:
                if (message.descriptor.Object != 0 && !is_input_object(message.descriptor.Object) &&
                    !is_output_object(message.descriptor.Object))
                {
                    coreio::prepare_completion(message, coreio::error::status_invalid_handle);
                    break;
                }
                get_mode(message, !is_output_object(message.descriptor.Object));
                break;
            case level1_api::set_mode:
                if (message.descriptor.Object != 0 && !is_input_object(message.descriptor.Object) &&
                    !is_output_object(message.descriptor.Object))
                {
                    coreio::prepare_completion(message, coreio::error::status_invalid_handle);
                    break;
                }
                set_mode(message, !is_output_object(message.descriptor.Object));
                break;
            case level1_api::get_number_of_input_events:
                get_number_of_input_events(message);
                break;
            case level1_api::get_console_input:
                read_console_input(message);
                break;
            case level1_api::read_console:
                read_console(message);
                break;
            case level1_api::write_console:
                write_console(message);
                break;
            case level1_api::notify_last_close:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level1_api::get_lang_id:
                get_language_id(message);
                break;
            case level1_api::map_bitmap:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            default:
                coreio::reject(message, coreio::error::status_invalid_parameter);
                return;
            }
            break;
        case 2:
            switch (static_cast<level2_api>(api))
            {
            case level2_api::fill_console_output:
                fill_console_output(message);
                break;
            case level2_api::generate_ctrl_event:
                generate_ctrl_event(message);
                break;
            case level2_api::set_active_screen_buffer:
                set_active_screen_buffer(message);
                break;
            case level2_api::flush_input_buffer:
                flush_input_buffer(message);
                break;
            case level2_api::set_cp:
                set_code_page(message);
                break;
            case level2_api::get_cursor_info:
                get_cursor_info(message);
                break;
            case level2_api::set_cursor_info:
                set_cursor_info(message);
                break;
            case level2_api::get_screen_buffer_info:
                get_screen_buffer_info(message);
                break;
            case level2_api::set_screen_buffer_info:
                set_screen_buffer_info(message);
                break;
            case level2_api::set_screen_buffer_size:
                set_screen_buffer_size(message);
                break;
            case level2_api::set_cursor_position:
                set_cursor_position(message);
                break;
            case level2_api::get_largest_window_size:
                get_largest_window_size(message);
                break;
            case level2_api::scroll_screen_buffer:
                scroll_console_buffer(message);
                break;
            case level2_api::set_text_attribute:
                set_text_attribute(message);
                break;
            case level2_api::set_window_info:
                set_window_info(message);
                break;
            case level2_api::read_console_output_string:
                read_console_output_string(message);
                break;
            case level2_api::write_console_input:
                write_console_input(message);
                break;
            case level2_api::write_console_output:
                write_console_output(message);
                break;
            case level2_api::write_console_output_string:
                write_console_output_string(message);
                break;
            case level2_api::read_console_output:
                read_console_output(message);
                break;
            case level2_api::get_title:
                get_title(message);
                break;
            case level2_api::set_title:
                set_title(message);
                break;
            default:
                coreio::reject(message, coreio::error::status_invalid_parameter);
                return;
            }
            break;
        case 3:
            switch (static_cast<level3_api>(api))
            {
            case level3_api::get_number_of_fonts:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_mouse_info:
                get_mouse_info(message);
                break;
            case level3_api::get_font_info:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_font_size:
                get_font_size(message);
                break;
            case level3_api::get_current_font:
                get_current_font(message);
                break;
            case level3_api::set_font:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_icon:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::invalidate_bitmap_rect:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::vdm_operation:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_cursor:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::show_cursor:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::menu_control:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_palette:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_display_mode:
                set_display_mode(message);
                break;
            case level3_api::register_vdm:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_hardware_state:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_hardware_state:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_display_mode:
                get_display_mode(message);
                break;
            case level3_api::add_alias:
                add_alias(message);
                break;
            case level3_api::get_alias:
                get_alias(message);
                break;
            case level3_api::get_aliases_length:
                get_aliases_length(message);
                break;
            case level3_api::get_alias_exes_length:
                get_alias_exes_length(message);
                break;
            case level3_api::get_aliases:
                get_aliases(message);
                break;
            case level3_api::get_alias_exes:
                get_alias_exes(message);
                break;
            case level3_api::expunge_command_history:
                expunge_command_history(message);
                break;
            case level3_api::set_number_of_commands:
                set_number_of_commands(message);
                break;
            case level3_api::get_command_history_length:
                get_command_history_length(message);
                break;
            case level3_api::get_command_history:
                get_command_history(message);
                break;
            case level3_api::set_key_shortcuts:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_menu_close:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_keyboard_layout_name:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_console_window:
                get_console_window(message);
                break;
            case level3_api::char_type:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_local_eudc:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_cursor_mode:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_cursor_mode:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::register_os2:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_os2_oem_format:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_nls_mode:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::set_nls_mode:
                coreio::reject(message, coreio::error::status_not_implemented);
                return;
            case level3_api::get_selection_info:
                get_selection_info(message);
                break;
            case level3_api::get_console_process_list:
                get_process_list(message);
                break;
            case level3_api::get_history:
                get_history_info(message);
                break;
            case level3_api::set_history:
                set_history_info(message);
                break;
            case level3_api::set_current_font:
                set_current_font(message);
                break;
            default:
                coreio::reject(message, coreio::error::status_invalid_parameter);
                return;
            }
            break;
        default:
            coreio::reject(message, coreio::error::status_invalid_parameter);
            break;
        }
    }

    bool queue_window_buffer_size_event()
    {
        if (!state_.window_input())
        {
            return false;
        }
        const auto size = interop::cell_extent{buffer_.width(), buffer_.height()};
        if (size == state_.last_window_size)
        {
            return false;
        }
        state_.last_window_size = size;
        input_.push(consoleinput::input_event{consoleinput::window_event{.size = size}});
        return true;
    }

    void get_cursor_info(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETCURSORINFO_MSG>(message);
        if (!info)
        {
            return;
        }
        info->CursorSize = state_.cursor().size;
        info->Visible = state_.cursor().visible ? TRUE : FALSE;
        coreio::prepare_completion<CONSOLE_GETCURSORINFO_MSG>(message, 0);
        return;
    }

    [[nodiscard]] static std::uint64_t request_identifier(const coreio::io_msg &message) noexcept
    {
        return std::bit_cast<std::uint64_t>(message.descriptor.Identifier);
    }

    [[nodiscard]] bool has_pending_read() const noexcept
    {
        return dispatch_read_kind_ != pending_read_kind::none;
    }

    [[nodiscard]] pending_read_kind pending_kind() const noexcept
    {
        return dispatch_read_kind_;
    }

    void terminate_read(coreio::io_msg &message, pending_read_kind kind, LONG status) noexcept
    {
        switch (kind)
        {
        case pending_read_kind::console_read:
            if (cooked_active_ && cooked_process_ == static_cast<std::uintptr_t>(message.descriptor.Process) &&
                cooked_request_ == request_identifier(message))
            {
                cooked_active_ = false;
                cooked_editor_.reset();
                cooked_process_ = 0;
                cooked_request_ = 0;
            }
            [[fallthrough]];
        case pending_read_kind::console_read_unbuffered: {
            auto *request = coreio::try_api_in<CONSOLE_READCONSOLE_MSG>(message);
            if (!request)
            {
                return;
            }
            request->NumBytes = 0;
            request->ControlKeyState = 0;
            coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, status, 0);
            break;
        }
        case pending_read_kind::console_input: {
            auto *request = coreio::try_api_in<CONSOLE_GETCONSOLEINPUT_MSG>(message);
            if (!request)
            {
                return;
            }
            request->NumRecords = 0;
            coreio::prepare_completion<CONSOLE_GETCONSOLEINPUT_MSG>(message, status, 0);
            break;
        }
        case pending_read_kind::none:
            return;
        }
        dispatch_read_kind_ = pending_read_kind::none;
    }

    // The active cooked line moves when the console buffer is reflowed. Keep
    // its echo origin on the same logical line; otherwise the next redraw puts
    // the prompt and cursor back on the old row.
    [[nodiscard]] bool close_input_handle(std::uintptr_t object) noexcept
    {
        const bool is_input = object == 0 || objects_.input_object == object ||
                              std::ranges::find(objects_.input_objects, object) != objects_.input_objects.end();
        if (object == 0)
        {
            clear_pending_input();
            return true;
        }
        const auto current = objects_.input_object == object;
        std::erase_if(pending_inputs_, [&](const pending_input_state &state) {
            return state.object == object || (state.object == 0 && current);
        });
        return is_input;
    }

    void close_process(std::uintptr_t process) noexcept
    {
        std::erase_if(pending_inputs_, [&](const pending_input_state &state) { return state.process == process; });
    }

    void on_screen_resize() noexcept
    {
        if (!cooked_active_)
        {
            return;
        }
        cooked_origin_.y = buffer_.cursor_y();
    }

    void read_console_input(coreio::io_msg &message, bool pending_allowed = true) noexcept
    {
        if (coreio::require_in<CONSOLE_GETCONSOLEINPUT_MSG>(message))
        {
            return;
        }
        if (!input_handle_matches(message))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_handle);
            return;
        }
        auto *request = coreio::api_in<CONSOLE_GETCONSOLEINPUT_MSG>(message);
        state_.has_read_input = true;
        if ((request->Flags & ~CONSOLE_READ_VALID) != 0)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        if (!coreio::has_out<CONSOLE_GETCONSOLEINPUT_MSG>(message))
        {
            request->NumRecords = 0;
            coreio::prepare_completion<CONSOLE_GETCONSOLEINPUT_MSG>(message, 0);
            return;
        }
        std::size_t capacity = 0;
        auto *output =
            reinterpret_cast<INPUT_RECORD *>(coreio::api_output<CONSOLE_GETCONSOLEINPUT_MSG>(message, capacity));
        const auto max_records = capacity / sizeof(INPUT_RECORD);

        std::size_t count = 0;
        auto &events = read_events_;
        const bool unicode = request->Unicode != FALSE;
        const auto output_code_page = state_.output_code_page;
        const auto requested = std::min<std::size_t>(max_records, input_.record_count());
        if (requested > events.size())
        {
            events.resize(requested);
        }
        count = (request->Flags & CONSOLE_READ_NOREMOVE) != 0
                    ? input_.peek(std::span<consoleinput::input_event>{events.data(), requested})
                    : input_.read(std::span<consoleinput::input_event>{events.data(), requested});
        LOG2("get_input out=%u max=%zu count=%zu flags=%u", static_cast<unsigned>(message.descriptor.OutputSize),
             max_records, count, static_cast<unsigned>(request->Flags));
        for (std::size_t i = 0; i < count; ++i)
        {
            auto &record = output[i];
            const auto &event = events[i];
            if (event.type() == consoleinput::input_event_type::key)
            {
                record.EventType = KEY_EVENT;
                record.Event.KeyEvent.bKeyDown = event.key().key_down ? TRUE : FALSE;
                record.Event.KeyEvent.wRepeatCount = event.key().repeat_count;
                record.Event.KeyEvent.wVirtualKeyCode = static_cast<WORD>(std::to_underlying(event.key().key));
                record.Event.KeyEvent.wVirtualScanCode = event.key().scan_code;
                if (unicode)
                {
                    record.Event.KeyEvent.uChar.UnicodeChar = event.key().character;
                }
                else
                {
                    char narrow = 0;
                    (void)::WideCharToMultiByte(output_code_page, 0,
                                                reinterpret_cast<const wchar_t *>(&event.key().character), 1, &narrow,
                                                1, nullptr, nullptr);
                    record.Event.KeyEvent.uChar.AsciiChar = narrow;
                }
                record.Event.KeyEvent.dwControlKeyState = event.key().control_state;
            }
            else if (event.type() == consoleinput::input_event_type::mouse)
            {
                record.EventType = MOUSE_EVENT;
                const auto mouse =
                    interop::to_console_position(interop::cell_position{event.mouse().x, event.mouse().y});
                record.Event.MouseEvent.dwMousePosition = COORD{mouse.x, mouse.y};
                record.Event.MouseEvent.dwButtonState = event.mouse().button_state;
                record.Event.MouseEvent.dwControlKeyState = event.mouse().control_state;
                record.Event.MouseEvent.dwEventFlags = event.mouse().event_flags;
            }
            else if (event.type() == consoleinput::input_event_type::focus)
            {
                record.EventType = FOCUS_EVENT;
                record.Event.FocusEvent.bSetFocus = event.focus().focused ? TRUE : FALSE;
            }
            else
            {
                record.EventType = WINDOW_BUFFER_SIZE_EVENT;
                const auto console_size = interop::to_console_size(event.window().size);
                record.Event.WindowBufferSizeEvent.dwSize = COORD{console_size.x, console_size.y};
            }
        }
        if (count == 0 && pending_allowed && (request->Flags & CONSOLE_READ_NOWAIT) == 0)
        {
            dispatch_read_kind_ = pending_read_kind::console_input;
            return;
        }
        dispatch_read_kind_ = pending_read_kind::none;
        request->NumRecords = static_cast<ULONG>(count);
        const auto data_bytes = static_cast<ULONG>(count * sizeof(INPUT_RECORD));
        coreio::prepare_completion<CONSOLE_GETCONSOLEINPUT_MSG>(message, 0, data_bytes);
        return;
    }

    [[nodiscard]] bool input_handle_matches(const coreio::io_msg &message) const noexcept
    {
        if (message.descriptor.Object == 0)
        {
            return true;
        }
        for (const auto id : objects_.input_objects)
        {
            if (id == message.descriptor.Object)
            {
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] bool is_input_object(std::uintptr_t object) const noexcept
    {
        return object != 0 && std::ranges::find(objects_.input_objects, object) != objects_.input_objects.end();
    }

    [[nodiscard]] bool is_output_object(std::uintptr_t object) const noexcept
    {
        return object != 0 && std::ranges::find(objects_.output_objects, object) != objects_.output_objects.end();
    }
    void read_console(coreio::io_msg &message, bool pending_allowed = true) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_READCONSOLE_MSG>(message);
        if (!request)
        {
            return;
        }
        if (!input_handle_matches(message))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_handle);
            return;
        }
        state_.has_read_input = true;
        if (!coreio::has_out<CONSOLE_READCONSOLE_MSG>(message))
        {
            request->NumBytes = 0;
            coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, 0);
            return;
        }
        std::size_t capacity = 0;
        auto *output = reinterpret_cast<char16_t *>(coreio::api_output<CONSOLE_READCONSOLE_MSG>(message, capacity));
        const auto max_units = capacity / sizeof(char16_t);
        if (cooked_active_ &&
            (cooked_process_ != static_cast<std::uintptr_t>(message.descriptor.Process) ||
             cooked_request_ != request_identifier(message)))
        {
            dispatch_read_kind_ = state_.line_input() ? pending_read_kind::console_read
                                                       : pending_read_kind::console_read_unbuffered;
            return;
        }
        if (consume_pending_input(message, request, output, max_units, capacity))
        {
            return;
        }
        if (!state_.line_input())
        {
            read_console_unbuffered(message, pending_allowed, request, output, max_units);
            return;
        }

        auto &editor = cooked_editor_;
        std::size_t units = 0;
        if (cooked_active_)
        {
            units = std::min<std::size_t>(editor.text().size(), max_units);
            std::copy_n(editor.text().data(), units, output);
        }
        else
        {
            editor.reset();
            if (request->Unicode && request->InitialNumBytes != 0)
            {
                const auto payload = read_input_payload<CONSOLE_READCONSOLE_MSG>(message);
                const auto exe_bytes = static_cast<std::size_t>(request->ExeNameLength) * sizeof(char16_t);
                if (exe_bytes <= payload.size())
                {
                    const auto *initial = reinterpret_cast<const char16_t *>(payload.data() + exe_bytes);
                    const auto available = (payload.size() - exe_bytes) / sizeof(char16_t);
                    const auto initial_units = std::min(
                        {static_cast<std::size_t>(request->InitialNumBytes / sizeof(char16_t)), available, max_units});
                    editor.assign(std::u16string_view{initial, initial_units}, initial_units);
                    units = initial_units;
                }
            }
        }

        const bool echo = state_.echo_input();
        const screen::coord echo_origin = cooked_active_ ? cooked_origin_
                                                         : screen::coord{static_cast<std::int32_t>(buffer_.cursor_x()),
                                                                         static_cast<std::int32_t>(buffer_.cursor_y())};
        screen::coord echo_cursor = echo_origin;
        std::size_t cursor = std::min(editor.cursor(), units);
        std::size_t echo_length = cooked_active_ ? cooked_echo_length_ : 0;
        if (!cooked_active_)
        {
            state_.reset_history_browse();
        }
        bool line_complete = false;
        bool alias_expanded = false;
        std::u16string alias_pending;
        bool alias_pending_multiline = false;

        auto &events = read_events_;
        const auto parsed = input_.read(std::span<consoleinput::input_event>{events.data(), events.size()});
        if (parsed == 0 && pending_allowed)
        {
            dispatch_read_kind_ = pending_read_kind::console_read;
            return;
        }
        dispatch_read_kind_ = pending_read_kind::none;
        std::size_t consumed_events = 0;
        for (std::size_t i = 0; i < parsed; ++i)
        {
            consumed_events = i + 1;
            const auto &event = events[i];
            if (event.type() != consoleinput::input_event_type::key || !event.key().key_down)
            {
                continue;
            }
            const auto character = event.key().character;
            LOG2("cooked event char=%04x key=%04x down=%d", static_cast<unsigned>(character),
                 static_cast<unsigned>(event.key().key), event.key().key_down);
            if (event.key().repeat_count > 1)
            {
                auto remaining = event;
                --remaining.key().repeat_count;
                input_.push_front(std::move(remaining));
            }
            if (character == 0)
            {
                switch (event.key().key)
                {
                case consoleinput::virtual_key::left:
                    editor.left();
                    detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    break;
                case consoleinput::virtual_key::right:
                    editor.right();
                    detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    break;
                case consoleinput::virtual_key::home:
                    editor.home();
                    detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    break;
                case consoleinput::virtual_key::end:
                    editor.end();
                    detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    break;
                case consoleinput::virtual_key::insert:
                    editor.toggle_insert();
                    break;
                case consoleinput::virtual_key::del:
                    editor.del();
                    detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    break;
                case consoleinput::virtual_key::up: {
                    auto &selected = scratch1_;
                    if (state_.browse_history_up(std::u16string_view{output, units}, selected))
                    {
                        editor.assign(selected, selected.size());
                        editor.truncate(max_units);
                        detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    }
                    break;
                }
                case consoleinput::virtual_key::down: {
                    auto &selected = scratch1_;
                    if (state_.browse_history_down(selected))
                    {
                        editor.assign(selected, selected.size());
                        editor.truncate(max_units);
                        detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    }
                    break;
                }
                default:
                    break;
                }
                redraw_echo_line(output, units, cursor, echo, echo_origin, echo_length, echo_cursor);
                continue;
            }

            if (character < u' ')
            {
                if (request->ProcessControlZ != FALSE && character == 26 && state_.processed_input())
                {
                    line_complete = true;
                    break;
                }
                if (character >= 1 && character <= 26 && (request->CtrlWakeupMask & (1u << (character - 1))) != 0)
                {
                    editor.insert(character);
                    editor.truncate(max_units);
                    detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    redraw_echo_line(output, units, cursor, echo, echo_origin, echo_length, echo_cursor);
                    line_complete = true;
                    break;
                }
                if (character == u'\u000D' || character == u'\u000A')
                {
                    redraw_echo_line(output, units, cursor, echo, echo_origin, echo_length, echo_cursor);
                    if (echo)
                    {
                        echo_cursor.x = 0;
                        if (echo_cursor.y + 1 >= static_cast<std::int32_t>(buffer_.height()))
                        {
                            // At the bottom the echoed command line must enter
                            // history before the command output starts. Merely
                            // clamping the cursor would let that output overwrite
                            // the command line.
                            buffer_.scroll_up(1, state_.default_style);
                            echo_cursor.y = static_cast<std::int32_t>(buffer_.height()) - 1;
                        }
                        else
                        {
                            ++echo_cursor.y;
                        }
                        state_.echo_line_feed = true;
                    }
                    auto &expanded = scratch1_;
                    expanded.assign(editor.text());
                    alias_expanded = expand_console_alias(expanded);
                    if (alias_expanded)
                    {
                        if (const auto line_end = expanded.find(u'\n'); line_end != std::u16string::npos)
                        {
                            alias_pending.assign(expanded, line_end + 1, std::u16string::npos);
                            expanded.resize(line_end + 1);
                            alias_pending_multiline = true;
                        }
                        if (expanded.size() > max_units)
                        {
                            alias_pending.insert(0, expanded.substr(max_units));
                            expanded.resize(max_units);
                        }
                    }
                    editor.assign(expanded, expanded.size());
                    editor.truncate(max_units);
                    detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    state_.add_command(std::u16string_view{output, units});
                    line_complete = true;
                    break;
                }
                if (character == u'\u0008')
                {
                    if (editor.backspace() != consoleinput::line_editor::change::none)
                    {
                        detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                        state_.break_history_browse();
                    }
                    redraw_echo_line(output, units, cursor, echo, echo_origin, echo_length, echo_cursor);
                    continue;
                }
                if (character == u'\t')
                {
                    // Tab 走到下一个制表位：用空格填充，保证回显宽度与客户端一致。
                    constexpr std::size_t tab_stop = 8;
                    const auto prefix = editor.text().substr(0, editor.cursor());
                    const auto column = static_cast<std::size_t>(
                        std::max(screen::text_width_for(state_.measurement, prefix, state_.ambiguous_is_wide), 0));
                    const auto target = (column / tab_stop + 1) * tab_stop;

                    for (auto cell = column; cell < target; ++cell)
                    {
                        editor.insert(u' ');
                    }

                    editor.truncate(max_units);
                    detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
                    redraw_echo_line(output, units, cursor, echo, echo_origin, echo_length, echo_cursor);
                    continue;
                }

                // 其余控制字符不插入行内。
                continue;
            }
            state_.break_history_browse();
            editor.insert(character);
            editor.truncate(max_units);
            detail::refresh_cooked_echo(editor, output, max_units, units, cursor);
            redraw_echo_line(output, units, cursor, echo, echo_origin, echo_length, echo_cursor);
        }
        for (std::size_t i = parsed; i > consumed_events; --i)
        {
            input_.push_front(std::move(events[i - 1]));
        }
        if (!line_complete)
        {
            cooked_origin_ = echo_origin;
            cooked_echo_length_ = echo_length;
            cooked_active_ = true;
            cooked_process_ = static_cast<std::uintptr_t>(message.descriptor.Process);
            cooked_request_ = request_identifier(message);
            dispatch_read_kind_ = pending_read_kind::console_read;
            if (echo)
            {
                buffer_.set_cursor_position(static_cast<std::size_t>(echo_cursor.x),
                                            static_cast<std::size_t>(echo_cursor.y));
            }
            return;
        }
        const bool output_has_line_end = units != 0 && (output[units - 1] == u'\n' || output[units - 1] == u'\r');
        const bool needs_crlf = !alias_expanded || !output_has_line_end;
        const bool crlf_fits = needs_crlf && units + 2 <= max_units;
        if (crlf_fits)
        {
            output[units++] = u'\r';
            output[units++] = u'\n';
        }
        if (alias_expanded)
        {
            if (alias_pending.empty() && needs_crlf && !crlf_fits)
            {
                alias_pending.assign(u"\r\n");
            }
            if (!alias_pending.empty() && alias_pending.back() != u'\n')
            {
                alias_pending.append(u"\r\n");
            }
            if (!alias_pending.empty())
            {
                save_pending_input(alias_pending, alias_pending_multiline, message);
            }
        }
        cooked_active_ = false;
        cooked_process_ = 0;
        cooked_request_ = 0;
        editor.reset();

        if (echo)
        {
            buffer_.set_cursor_position(static_cast<std::size_t>(echo_cursor.x),
                                        static_cast<std::size_t>(echo_cursor.y));
        }
        request->ControlKeyState = 0;
        std::size_t bytes = 0;
        if (request->Unicode)
        {
            bytes = units * sizeof(char16_t);
            request->NumBytes = static_cast<ULONG>(bytes);
        }
        else
        {
            const auto code_page = state_.input_code_page;
            const auto capacity = max_units * sizeof(char16_t);
            ansi_buffer_.resize(capacity);
            const auto converted =
                ::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(output), static_cast<int>(units),
                                      ansi_buffer_.data(), static_cast<int>(ansi_buffer_.size()), nullptr, nullptr);
            if (converted == 0 && units != 0)
            {
                coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
                return;
            }
            bytes = static_cast<std::size_t>(converted);
            std::memcpy(output, ansi_buffer_.data(), bytes);
            request->NumBytes = static_cast<ULONG>(bytes);
        }
        coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, 0, bytes);
        return;
    }

    // ENABLE_LINE_INPUT 关闭时的 ReadConsole：不做行编辑、不等待 CR，
    // 有字符就按到达顺序返回；ENABLE_ECHO_INPUT 决定是否回显。
    void read_console_unbuffered(coreio::io_msg &message, bool pending_allowed, CONSOLE_READCONSOLE_MSG *request,
                                 char16_t *output, std::size_t max_units) noexcept
    {
        // 行模式遗留的编辑会话不能带进无行模式。
        cooked_active_ = false;
        cooked_process_ = 0;
        cooked_request_ = 0;
        cooked_editor_.reset();

        if (max_units == 0)
        {
            request->NumBytes = 0;
            request->ControlKeyState = 0;
            coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, 0, 0);
            return;
        }

        auto &events = read_events_;
        const auto parsed = input_.read(std::span<consoleinput::input_event>{events.data(), events.size()});
        if (parsed == 0 && pending_allowed)
        {
            dispatch_read_kind_ = pending_read_kind::console_read_unbuffered;
            return;
        }
        dispatch_read_kind_ = pending_read_kind::none;

        const bool echo = state_.echo_input();
        std::size_t units = 0;
        std::size_t index = 0;
        for (; index < parsed; ++index)
        {
            const auto &event = events[index];
            if (event.type() != consoleinput::input_event_type::key || !event.key().key_down ||
                event.key().character == 0)
            {
                continue;
            }
            const auto character = event.key().character;
            const auto repeats = std::max<std::size_t>(event.key().repeat_count, 1);
            const auto take = std::min(repeats, max_units - units);
            for (std::size_t repeat = 0; repeat < take; ++repeat)
            {
                output[units++] = character;
                if (echo && character >= 0x20)
                {
                    echo_console_character(character);
                }
            }
            if (take < repeats)
            {
                auto remainder = event;
                remainder.key().repeat_count = static_cast<decltype(remainder.key().repeat_count)>(repeats - take);
                input_.push_front(std::move(remainder));
                ++index;
                break;
            }
            if (units == max_units)
            {
                ++index;
                break;
            }
        }
        for (std::size_t i = parsed; i > index; --i)
        {
            input_.push_front(std::move(events[i - 1]));
        }

        request->ControlKeyState = 0;
        if (request->Unicode)
        {
            const auto bytes = units * sizeof(char16_t);
            request->NumBytes = static_cast<ULONG>(bytes);
            coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, 0, bytes);
            return;
        }

        const auto code_page = state_.input_code_page;
        ansi_buffer_.resize(max_units * sizeof(char16_t));
        const auto converted =
            ::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(output), static_cast<int>(units),
                                  ansi_buffer_.data(), static_cast<int>(ansi_buffer_.size()), nullptr, nullptr);
        if (converted == 0 && units != 0)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        std::memcpy(output, ansi_buffer_.data(), static_cast<std::size_t>(converted));
        request->NumBytes = static_cast<ULONG>(converted);
        coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, 0, static_cast<std::size_t>(converted));
    }

    // 无行模式下的逐字符回显：不做行重绘，直接按控制台的换行/滚动规则写入。
    void echo_console_character(char16_t character) noexcept
    {
        const char16_t text[1]{character};
        // Echo is best effort: with wrapping disabled the character may not fit
        // at the current margin, and no state depends on the consumed count.
        (void)buffer_.write_text_lines(std::u16string_view{text, 1}, state_.measurement, state_.ambiguous_is_wide,
                                       state_.default_style, state_.auto_wrap(), state_.scroll_top(),
                                       state_.scroll_bottom(), character < 0x80, state_.default_hyperlink);
    }

    void set_text_attribute(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_SETTEXTATTRIBUTE_MSG>(message);
        if (!request)
        {
            return;
        }
        LOG2("set_text_attribute attributes=%04x", request->Attributes);
        state_.default_attributes = request->Attributes;
        state_.default_style = buffer_.style_for_attributes(request->Attributes);
        coreio::prepare_completion(message);
        return;
    }

    void scroll_console_buffer(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_SCROLLSCREENBUFFER_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto source = request->ScrollRectangle;
        if (source.Left < 0 || source.Top < 0 || source.Right < source.Left || source.Bottom < source.Top ||
            request->ClipRectangle.Left < 0 || request->ClipRectangle.Top < 0 ||
            request->ClipRectangle.Right < request->ClipRectangle.Left ||
            request->ClipRectangle.Bottom < request->ClipRectangle.Top ||
            (source.Left == request->DestinationOrigin.X && source.Top == request->DestinationOrigin.Y))
        {
            coreio::prepare_completion(message);
            return;
        }
        const auto source_rect = interop::from_console_rect(
            interop::win32::small_rect{source.Left, source.Top, source.Right, source.Bottom});
        const auto clip_rect = interop::from_console_rect(
            interop::win32::small_rect{request->ClipRectangle.Left, request->ClipRectangle.Top,
                                       request->ClipRectangle.Right, request->ClipRectangle.Bottom});
        const screen::coord destination{request->DestinationOrigin.X, request->DestinationOrigin.Y};
        buffer_.copy_rect(source_rect, clip_rect, request->Clip != FALSE, destination);

        char16_t fill_char = request->Fill.Char.UnicodeChar;
        if (!request->Unicode)
        {
            const auto code_page = state_.output_code_page;
            const char byte = request->Fill.Char.AsciiChar;
            wchar_t wide[4]{};
            const auto units = ::MultiByteToWideChar(code_page, 0, &byte, 1, wide, 4);
            fill_char = units > 0 ? static_cast<char16_t>(wide[0]) : u'?';
        }
        auto fill_attributes = request->Fill.Attributes;
        if (fill_char == 0 && fill_attributes == 0)
        {
            fill_char = u' ';
            fill_attributes = state_.default_attributes;
        }
        auto copy_left = source_rect.x;
        auto copy_top = source_rect.y;
        auto copy_right = source_rect.x + source_rect.width;
        auto copy_bottom = source_rect.y + source_rect.height;
        if (request->Clip != FALSE)
        {
            copy_left = std::max(copy_left, clip_rect.x);
            copy_top = std::max(copy_top, clip_rect.y);
            copy_right = std::min(copy_right, clip_rect.x + clip_rect.width);
            copy_bottom = std::min(copy_bottom, clip_rect.y + clip_rect.height);
        }
        if (copy_left < copy_right && copy_top < copy_bottom)
        {
            const auto dest_left = destination.x + static_cast<std::int32_t>(copy_left - source_rect.x);
            const auto dest_top = destination.y + static_cast<std::int32_t>(copy_top - source_rect.y);
            const auto dest_right = dest_left + static_cast<std::int32_t>(copy_right - copy_left);
            const auto copy_width = static_cast<std::int32_t>(copy_right - copy_left);
            for (auto y = copy_top; y < copy_bottom; ++y)
            {
                const auto dest_y = dest_top + static_cast<std::int32_t>(y - copy_top);
                if (dest_y < 0 || dest_y >= static_cast<std::int32_t>(buffer_.height()))
                {
                    fill_rect_segment(copy_left, y, copy_width, fill_char, fill_attributes);
                    continue;
                }
                if (copy_left < dest_left)
                {
                    fill_rect_segment(copy_left, y,
                                      std::min(dest_left, static_cast<std::int32_t>(copy_right)) -
                                          static_cast<std::int32_t>(copy_left),
                                      fill_char, fill_attributes);
                }
                const auto right_start = std::max(dest_right, static_cast<std::int32_t>(copy_left));
                if (right_start < static_cast<std::int32_t>(copy_right))
                {
                    fill_rect_segment(right_start, y, static_cast<std::int32_t>(copy_right) - right_start, fill_char,
                                      fill_attributes);
                }
            }
        }
        const auto full_screen_scroll =
            source.Left <= 0 && source.Top <= 0 && source.Right >= static_cast<SHORT>(buffer_.width() - 1) &&
            source.Bottom >= static_cast<SHORT>(buffer_.height() - 1) && request->DestinationOrigin.X == 0 &&
            request->DestinationOrigin.Y <= -static_cast<SHORT>(buffer_.height()) && request->Clip == FALSE &&
            fill_char == u' ';
        if (full_screen_scroll)
        {
            buffer_.clear_history();
            state_.output.scrollback_cleared = true;
            buffer_.set_cursor_position(std::size_t{0}, std::size_t{0});
        }
        state_.output.viewport_changed = true;
        coreio::prepare_completion(message);
        return;
    }

    void set_window_info(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_SETWINDOWINFO_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto &window = request->Window;
        // Relative 模式的负偏移是合法的（用于滚动窗口），Absolute 才要求非负。
        if (window.Left > window.Right || window.Top > window.Bottom ||
            (request->Absolute && (window.Left < 0 || window.Top < 0)))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto origin = buffer_.viewport_origin();
        const auto left = static_cast<std::int32_t>(window.Left) + (request->Absolute ? 0 : origin.x);
        const auto top = static_cast<std::int32_t>(window.Top) + (request->Absolute ? 0 : origin.y);
        const auto width = static_cast<std::int32_t>(window.Right - window.Left + 1);
        const auto height = static_cast<std::int32_t>(window.Bottom - window.Top + 1);
        // Win32 规则：窗口必须完全落在屏幕缓冲区里；越界返回 ERROR_INVALID_PARAMETER。
        // 真正改变缓冲区尺寸是 SetConsoleScreenBufferSize 的职责，不在这里隐式扩容。
        if (left < 0 || top < 0 || left + width > static_cast<std::int32_t>(buffer_.width()) ||
            top + height > static_cast<std::int32_t>(buffer_.height()))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        buffer_.set_viewport(interop::cell_rect{interop::to_column_count(static_cast<std::size_t>(left)),
                                                interop::to_row_count(static_cast<std::size_t>(top)),
                                                interop::to_column_count(static_cast<std::size_t>(width)),
                                                interop::to_row_count(static_cast<std::size_t>(height))});
        state_.output.viewport_changed = true;
        coreio::prepare_completion(message);
        return;
    }

    void write_console(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_WRITECONSOLE_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto payload = read_input_payload<CONSOLE_WRITECONSOLE_MSG>(message);
        if (payload.empty())
        {
            request->NumBytes = 0;
            coreio::prepare_completion(message, 0);
            return;
        }

        std::size_t written = 0;
        if (request->Unicode)
        {
            const auto *data = reinterpret_cast<const char16_t *>(payload.data());
            const auto count = payload.size() / sizeof(char16_t);
            written = write_console_text(std::u16string_view{data, count});
            request->NumBytes = static_cast<ULONG>(written * sizeof(char16_t));
        }
        else
        {
            const auto code_page = state_.output_code_page;
            const auto *bytes_data = reinterpret_cast<const char *>(payload.data());
            decode_console_text_into(scratch1_, bytes_data, 0, payload.size(), false, code_page);
            written = write_console_text(scratch1_);
            encode_console_text_into(ansi_buffer_, std::u16string_view{scratch1_.data(), written}, code_page);
            request->NumBytes = static_cast<ULONG>(ansi_buffer_.size());
        }
        coreio::prepare_completion<CONSOLE_WRITECONSOLE_MSG>(message, 0);
        return;
    }
    void write_console_input(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_WRITECONSOLEINPUT_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto payload = read_input_payload<CONSOLE_WRITECONSOLEINPUT_MSG>(message);
        const auto records = std::min<std::size_t>(request->NumRecords, payload.size() / sizeof(INPUT_RECORD));
        const auto *input = reinterpret_cast<const INPUT_RECORD *>(payload.data());
        std::size_t written = 0;
        prepend_buffer_.clear();
        auto &prepend = prepend_buffer_;
        const bool append = request->Append != FALSE;
        const bool unicode = request->Unicode != FALSE;
        const auto input_code_page = state_.input_code_page;
        for (std::size_t i = 0; i < records; ++i)
        {
            if (input[i].EventType == KEY_EVENT)
            {
                consoleinput::key_event key;
                if (unicode)
                {
                    key.character = input[i].Event.KeyEvent.uChar.UnicodeChar;
                }
                else
                {
                    char bytes[2]{input[i].Event.KeyEvent.uChar.AsciiChar, 0};
                    int byte_count = 1;
                    if (::IsDBCSLeadByteEx(input_code_page, static_cast<BYTE>(bytes[0])) && i + 1 < records &&
                        input[i + 1].EventType == KEY_EVENT)
                    {
                        bytes[1] = input[i + 1].Event.KeyEvent.uChar.AsciiChar;
                        byte_count = 2;
                        ++i;
                    }
                    wchar_t wide[2];
                    const auto units = ::MultiByteToWideChar(input_code_page, 0, bytes, byte_count, wide, 2);
                    key.character = units > 0 ? static_cast<char16_t>(wide[0]) : 0;
                }
                key.key = static_cast<consoleinput::virtual_key>(input[i].Event.KeyEvent.wVirtualKeyCode);
                key.scan_code = input[i].Event.KeyEvent.wVirtualScanCode;
                key.control_state = input[i].Event.KeyEvent.dwControlKeyState;
                key.repeat_count = input[i].Event.KeyEvent.wRepeatCount;
                key.key_down = input[i].Event.KeyEvent.bKeyDown != FALSE;
                push_converted_input(consoleinput::input_event{key}, append, written);
            }
            else if (input[i].EventType == MOUSE_EVENT)
            {
                consoleinput::mouse_event mouse{};
                const auto position = interop::from_console_position(interop::win32::coord{
                    input[i].Event.MouseEvent.dwMousePosition.X, input[i].Event.MouseEvent.dwMousePosition.Y});
                mouse.x = position.x;
                mouse.y = position.y;
                mouse.button_state = input[i].Event.MouseEvent.dwButtonState;
                mouse.control_state = input[i].Event.MouseEvent.dwControlKeyState;
                mouse.event_flags = input[i].Event.MouseEvent.dwEventFlags;
                push_converted_input(consoleinput::input_event{mouse}, append, written);
            }
            else if (input[i].EventType == WINDOW_BUFFER_SIZE_EVENT)
            {
                push_converted_input(consoleinput::input_event{consoleinput::window_event{
                                         .size = interop::from_console_size(
                                             interop::win32::coord{input[i].Event.WindowBufferSizeEvent.dwSize.X,
                                                                   input[i].Event.WindowBufferSizeEvent.dwSize.Y})}},
                                     append, written);
            }
            else
            {
                continue;
            }
        }
        for (auto iterator = prepend.rbegin(); iterator != prepend.rend(); ++iterator)
        {
            input_.push_front(std::move(*iterator));
        }
        request->NumRecords = static_cast<ULONG>(written);
        coreio::prepare_completion<CONSOLE_WRITECONSOLEINPUT_MSG>(message, 0);
        return;
    }

    void set_screen_buffer_info(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_SCREENBUFFERINFO_MSG>(message);
        if (!request)
        {
            return;
        }
        if (request->Size.X <= 0 || request->Size.Y <= 0 || request->Size.X == SHRT_MAX ||
            request->Size.Y == SHRT_MAX || request->CurrentWindowSize.X <= 0 || request->CurrentWindowSize.Y <= 0 ||
            request->CurrentWindowSize.X > request->Size.X || request->CurrentWindowSize.Y > request->Size.Y)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto requested = interop::from_console_size(interop::win32::coord{request->Size.X, request->Size.Y});
        state_.resize(requested.columns, requested.rows);
        buffer_.resize(requested, state_.default_style);
        queue_window_buffer_size_event();
        state_.default_attributes = request->Attributes;
        state_.default_style = buffer_.style_for_attributes(request->Attributes);
        state_.popup_attributes = request->PopupAttributes;
        const auto color_count = state_.colors.indexed.size();
        for (std::size_t i = 0; i < color_count; ++i)
        {
            const auto ansi_index = screen::legacy_ansi_index(static_cast<std::uint16_t>(i));
            state_.set_terminal_palette_entry(ansi_index, detail::swap_red_blue(request->ColorTable[i]));
        }
        const auto origin = buffer_.viewport_origin();
        const auto window = interop::from_console_size(
            interop::win32::coord{request->CurrentWindowSize.X, request->CurrentWindowSize.Y});
        buffer_.set_viewport(interop::make_cell_rect(static_cast<std::size_t>(origin.x),
                                                     static_cast<std::size_t>(origin.y), window.columns, window.rows));
        state_.output.viewport_changed = true;
        coreio::prepare_completion(message);
        return;
    }

    void get_mode(coreio::io_msg &message, bool input) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_MODE_MSG>(message);
        if (!info)
        {
            return;
        }
        info->Mode = input ? (state_.input_mode | interop::win32::enable_extended_flags | state_.input_private_mode)
                           : state_.output_mode;
        coreio::prepare_completion<CONSOLE_MODE_MSG>(message, 0);
        return;
    }

    void set_mode(coreio::io_msg &message, bool input) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_MODE_MSG>(message);
        if (!info)
        {
            return;
        }
        constexpr std::uint32_t valid_input = interop::win32::enable_processed_input |
                                              interop::win32::enable_line_input | interop::win32::enable_echo_input |
                                              interop::win32::enable_window_input | interop::win32::enable_mouse_input |
                                              interop::win32::enable_virtual_terminal_input;
        constexpr std::uint32_t private_input =
            interop::win32::enable_insert_mode | interop::win32::enable_quick_edit_mode |
            interop::win32::enable_extended_flags | interop::win32::enable_auto_position;
        constexpr std::uint32_t valid_output =
            interop::win32::enable_processed_output | interop::win32::enable_wrap_at_eol_output |
            interop::win32::enable_virtual_terminal_processing | interop::win32::disable_newline_auto_return |
            interop::win32::enable_lvb_grid_worldwide;
        if (input)
        {
            const auto requested = info->Mode;
            if ((requested & ~(valid_input | private_input)) != 0)
            {
                coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
                return;
            }
            const auto old_input_mode = state_.input_mode;
            state_.input_mode = requested & ~private_input;
            if ((requested & interop::win32::enable_extended_flags) != 0)
            {
                state_.input_private_mode = requested & private_input;
            }
            else
            {
                state_.input_private_mode |= requested & private_input;
            }
            // Win32Input 是 ConPTY 宿主协议，不是应用的输入模式。启用
            // ENABLE_VIRTUAL_TERMINAL_INPUT 的应用（例如 edit.exe）仍会调用
            // ReadConsoleInputEx 并需要结构化的 VK/Uc/ControlKeyState 记录，
            // 因此保持 Win32Input 开启。

            // ENABLE_MOUSE_INPUT 只控制 Win32 MOUSE_EVENT 的生成。VT mouse
            // tracking（1000/1002/1003/1006）由应用自己的输出序列管理；
            // edit.exe 会在不设置 ENABLE_MOUSE_INPUT 的情况下启用 SGR
            // mouse tracking，SetConsoleMode 不应清除这些私有模式。
            // 1004 同样是 VT 输入模式，不受 ENABLE_WINDOW_INPUT 控制；非 VT
            // 输入模式的窗口焦点始终产生 FOCUS_EVENT。
            //
            // Conhost nevertheless tells the terminal about the effective API
            // mouse-input switch with ?1003;1006, without changing the local
            // private-mode state (the two sources are independent).
            const bool quick_edit = state_.quick_edit_mode();
            const bool old_mouse = ((old_input_mode & interop::win32::enable_mouse_input) != 0) && !quick_edit;
            const bool new_mouse = ((state_.input_mode & interop::win32::enable_mouse_input) != 0) && !quick_edit;
            if (old_mouse != new_mouse)
            {
                output_processor_.mode_engine().set_console_api_mouse_input(new_mouse);
            }
        }
        else
        {
            if ((info->Mode & ~valid_output) != 0)
            {
                coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
                return;
            }
            output_processor_.mode_engine().set_console_api_output_mode(info->Mode);
        }
        coreio::prepare_completion(message);
        return;
    }

    void set_active_screen_buffer(coreio::io_msg &message) noexcept
    {
        if (message.descriptor.Object != 0 && !is_output_object(message.descriptor.Object))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_handle);
            return;
        }
        // 当前只支持主 buffer 与 VT alternate screen 之间的切换，
        // 不支持 Win32 的独立 screen buffer；CreateConsoleScreenBuffer
        // 创建的 handle 不会走到这里产生真正的 buffer 切换。
        const bool alternate = std::ranges::find(objects_.alternate_objects, message.descriptor.Object) !=
                               objects_.alternate_objects.end();
        const bool was_alternate = buffer_.alternate_active();
        if (was_alternate == alternate)
        {
            coreio::prepare_completion(message);
            return;
        }
        output_processor_.mode_engine().set_console_api_alternate_screen(alternate);
        coreio::prepare_completion(message);
        return;
    }

    void flush_input_buffer(coreio::io_msg &message) noexcept
    {
        if (!input_handle_matches(message))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_handle);
            return;
        }
        input_.clear();
        coreio::prepare_completion(message);
        return;
    }

    // 唯一的输入控制键入口。窗口和 ConPTY 解码出 key_event 后都调用它。
    // 返回 true 表示按键已被控制台消费；未消费时由调用者继续 VT/普通文本编码。
    [[nodiscard]] bool handle_control_key(const consoleinput::key_event &key) noexcept
    {
        const bool control = console::key_control(key.control_state);
        const bool alt = console::key_alt(key.control_state);
        const auto vk = std::to_underlying(key.key);

        if (!alt)
        {
            if (((control && vk == 'C') || key.character == u'\x03') && state_.processed_input())
            {
                if (key.key_down)
                {
                    pending_control_.record_ctrl_c();
                }
                return true;
            }
            if (control && vk == VK_CANCEL)
            {
                if (key.key_down)
                {
                    input_.clear();
                    pending_control_.record_ctrl_break();
                }
                return true;
            }
            if (control && vk == VK_ESCAPE)
            {
                return true;
            }
        }
        if (alt && vk == VK_ESCAPE)
        {
            return true;
        }
        return false;
    }

    // 锁内调用：把控制位转换成目标进程快照。实现严格遵循原版顺序，
    // 放在 pending_control_state::take_events。
    [[nodiscard]] std::vector<std::pair<DWORD, DWORD>> collect_ctrl_events()
    {
        return pending_control_.take_events(processes_);
    }

    [[nodiscard]] read_termination take_input_termination() noexcept
    {
        return pending_control_.take_termination();
    }

  public:
    void get_process_list(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETCONSOLEPROCESSLIST_MSG>(message);
        if (!info)
        {
            return;
        }
        std::size_t capacity_bytes = 0;
        auto *output_bytes = coreio::api_output<CONSOLE_GETCONSOLEPROCESSLIST_MSG>(message, capacity_bytes);
        auto *output = reinterpret_cast<std::uint32_t *>(output_bytes);
        const auto capacity = capacity_bytes / sizeof(std::uint32_t);
        const auto total = processes_.size();
        if (capacity < total)
        {
            info->dwProcessCount = static_cast<ULONG>(total);
            coreio::prepare_completion_payload<CONSOLE_GETCONSOLEPROCESSLIST_MSG>(message, 0, 0);
            return;
        }
        const auto count = processes_.copy_recent(std::span<std::uint32_t>{output, capacity});
        info->dwProcessCount = static_cast<ULONG>(count);
        coreio::prepare_completion_payload<CONSOLE_GETCONSOLEPROCESSLIST_MSG>(message, 0,
                                                                              count * sizeof(std::uint32_t));
        return;
    }

    void get_mouse_info(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETMOUSEINFO_MSG>(message);
        if (!info)
        {
            return;
        }
        info->NumButtons = 5;
        coreio::prepare_completion<CONSOLE_GETMOUSEINFO_MSG>(message, 0);
        return;
    }

    void set_current_font(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_CURRENTFONT_MSG>(message);
        if (!request)
        {
            return;
        }
        state_.font_index = request->FontIndex;
        state_.font_size = interop::from_console_font(interop::win32::coord{request->FontSize.X, request->FontSize.Y});
        state_.font_family = request->FontFamily;
        state_.font_weight = request->FontWeight;
        state_.face_name.clear();
        for (const wchar_t ch : request->FaceName)
        {
            if (ch == 0)
            {
                break;
            }
            state_.face_name.push_back(static_cast<char16_t>(ch));
        }
        coreio::prepare_completion(message);
        return;
    }

    template <typename String>
    static void alias_exe_from_payload_into(std::span<const std::byte> input, bool unicode, String &exe)
    {
        exe.clear();
        if (unicode)
        {
            const auto *chars = reinterpret_cast<const char16_t *>(input.data());
            exe.assign(chars, input.size() / sizeof(char16_t));
        }
        else
        {
            for (const auto byte : input)
            {
                exe.push_back(static_cast<unsigned char>(byte));
            }
        }
    }
    void get_aliases_length(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETALIASESLENGTH_MSG>(message);
        if (!info)
        {
            return;
        }
        const auto input = read_input_payload<CONSOLE_GETALIASESLENGTH_MSG>(message);
        alias_exe_from_payload_into(input, info->Unicode != FALSE, scratch1_);
        const auto &exe = scratch1_;
        std::size_t length = 0;
        for (const auto &alias : state_.aliases)
        {
            if (!exe.empty() && alias.executable != exe)
            {
                continue;
            }
            if (info->Unicode)
            {
                length += (alias.source.size() + alias.target.size() + 2) * sizeof(char16_t);
            }
            else
            {
                const auto code_page = state_.input_code_page;
                length +=
                    console_text_length(alias.source, code_page) + console_text_length(alias.target, code_page) + 2;
            }
        }
        info->AliasesLength = static_cast<ULONG>(length);
        coreio::prepare_completion<CONSOLE_GETALIASESLENGTH_MSG>(message, 0);
        return;
    }

    void get_alias_exes_length(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETALIASEXESLENGTH_MSG>(message);
        if (!info)
        {
            return;
        }
        const auto unit = info->Unicode ? sizeof(char16_t) : sizeof(char);
        std::size_t length = 0;
        auto &seen = alias_exes_seen_;
        seen.clear();
        for (const auto &alias : state_.aliases)
        {
            if (std::ranges::find(seen, alias.executable) != seen.end())
            {
                continue;
            }
            seen.push_back(alias.executable);
            if (info->Unicode)
            {
                length += (alias.executable.size() + 1) * sizeof(char16_t);
            }
            else
            {
                length += console_text_length(alias.executable, state_.input_code_page) + 1;
            }
        }
        info->AliasExesLength = static_cast<ULONG>(length);
        coreio::prepare_completion<CONSOLE_GETALIASEXESLENGTH_MSG>(message, 0);
        return;
    }

    void get_aliases(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETALIASES_MSG>(message);
        if (!info)
        {
            return;
        }
        std::size_t capacity = 0;
        auto *output = coreio::api_output<CONSOLE_GETALIASES_MSG>(message, capacity);
        const auto input = read_input_payload<CONSOLE_GETALIASES_MSG>(message);
        alias_exe_from_payload_into(input, info->Unicode != FALSE, scratch1_);
        const auto &exe = scratch1_;
        std::size_t written = 0;
        for (const auto &alias : state_.aliases)
        {
            if (!exe.empty() && alias.executable != exe)
            {
                continue;
            }
            const auto bytes = info->Unicode ? (alias.source.size() + alias.target.size() + 2) * sizeof(char16_t)
                                             : console_text_length(alias.source, state_.input_code_page) +
                                                   console_text_length(alias.target, state_.input_code_page) + 2;
            if (written + bytes > capacity)
            {
                info->AliasesBufferLength = 0;
                coreio::prepare_completion_payload<CONSOLE_GETALIASES_MSG>(message,
                                                                           coreio::error::status_buffer_too_small, 0);
                return;
            }
            append_alias_value(reinterpret_cast<char *>(output), written, capacity, alias.source,
                               info->Unicode != FALSE);
            if (info->Unicode)
            {
                *reinterpret_cast<char16_t *>(output + written - sizeof(char16_t)) = u'=';
            }
            else
            {
                output[written - 1] = '=';
            }
            append_alias_value(reinterpret_cast<char *>(output), written, capacity, alias.target,
                               info->Unicode != FALSE);
        }
        info->AliasesBufferLength = static_cast<ULONG>(written);
        coreio::prepare_completion_payload<CONSOLE_GETALIASES_MSG>(message, 0, written);
        return;
    }

    void get_alias_exes(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETALIASEXES_MSG>(message);
        if (!info)
        {
            return;
        }
        std::size_t capacity = 0;
        auto *output = coreio::api_output<CONSOLE_GETALIASEXES_MSG>(message, capacity);
        const auto unit = info->Unicode ? sizeof(char16_t) : sizeof(char);
        std::size_t written = 0;
        auto &seen = alias_exes_seen_;
        seen.clear();
        for (const auto &alias : state_.aliases)
        {
            if (std::ranges::find(seen, alias.executable) != seen.end())
            {
                continue;
            }
            seen.push_back(alias.executable);
            const auto bytes = (alias.executable.size() + 1) * unit;
            if (written + bytes > capacity)
            {
                info->AliasExesBufferLength = 0;
                coreio::prepare_completion_payload<CONSOLE_GETALIASEXES_MSG>(message,
                                                                             coreio::error::status_buffer_too_small, 0);
                return;
            }
            if (info->Unicode)
            {
                std::memcpy(output + written, alias.executable.data(), alias.executable.size() * sizeof(char16_t));
                written += alias.executable.size() * sizeof(char16_t);
                output[written] = 0;
                written += sizeof(char16_t);
            }
            else
            {
                const auto code_page = state_.input_code_page;
                const auto units =
                    ::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(alias.executable.data()),
                                          static_cast<int>(alias.executable.size()), nullptr, 0, nullptr, nullptr);
                const auto size = static_cast<std::size_t>(std::max(units, 0));
                if (written + size + 1 > capacity)
                {
                    break;
                }
                if (size != 0)
                {
                    (void)::WideCharToMultiByte(
                        code_page, 0, reinterpret_cast<const wchar_t *>(alias.executable.data()),
                        static_cast<int>(alias.executable.size()), reinterpret_cast<char *>(output + written),
                        static_cast<int>(size), nullptr, nullptr);
                    written += size;
                }
                output[written++] = 0;
            }
        }
        info->AliasExesBufferLength = static_cast<ULONG>(written);
        coreio::prepare_completion_payload<CONSOLE_GETALIASEXES_MSG>(message, 0, written);
        return;
    }

    void add_alias(coreio::io_msg &message)
    {
        auto *request = coreio::try_api_in<CONSOLE_ADDALIAS_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto input = read_input_payload<CONSOLE_ADDALIAS_MSG>(message);
        const auto *data = reinterpret_cast<const char *>(input.data());
        const auto unit = request->Unicode ? sizeof(char16_t) : sizeof(char);
        const auto exe_end = static_cast<std::size_t>(request->ExeLength) * unit;
        const auto source_end = exe_end + static_cast<std::size_t>(request->SourceLength) * unit;
        const auto target_end = source_end + static_cast<std::size_t>(request->TargetLength) * unit;
        if (target_end > input.size())
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }

        auto &source = scratch2_;
        decode_console_text_into(source, reinterpret_cast<const char *>(data), exe_end, source_end - exe_end,
                                 request->Unicode != FALSE, state_.input_code_page);
        auto &target = scratch1_;
        decode_console_text_into(target, reinterpret_cast<const char *>(data), source_end, target_end - source_end,
                                 request->Unicode != FALSE, state_.input_code_page);
        auto &executable = scratch3_;
        decode_console_text_into(executable, reinterpret_cast<const char *>(data), 0, exe_end,
                                 request->Unicode != FALSE, state_.input_code_page);
        auto entry = console::console_state::alias_entry{std::move(source), std::move(target), std::move(executable)};
        if (entry.source.empty())
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        if (entry.target.empty())
        {
            for (auto iterator = state_.aliases.begin(); iterator != state_.aliases.end();)
            {
                if (iterator->source == entry.source && iterator->executable == entry.executable)
                {
                    iterator = state_.aliases.erase(iterator);
                }
                else
                {
                    ++iterator;
                }
            }
            coreio::prepare_completion(message);
            return;
        }
        auto existing = state_.aliases.begin();
        while (existing != state_.aliases.end() &&
               !(existing->source == entry.source && existing->executable == entry.executable))
        {
            ++existing;
        }
        if (existing != state_.aliases.end())
        {
            existing->target = std::move(entry.target);
        }
        else
        {
            state_.aliases.push_back(std::move(entry));
        }
        coreio::prepare_completion(message);
        return;
    }

    void get_alias(coreio::io_msg &message)
    {
        auto *request = coreio::try_api_in<CONSOLE_GETALIAS_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto input = read_input_payload<CONSOLE_GETALIAS_MSG>(message);
        const auto unit = request->Unicode ? sizeof(char16_t) : sizeof(char);
        const auto source_bytes = static_cast<std::size_t>(request->SourceLength) * unit;
        const auto exe_bytes = static_cast<std::size_t>(request->ExeLength) * unit;
        if (source_bytes + exe_bytes > input.size())
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto *data = reinterpret_cast<const char *>(input.data());

        auto &executable = scratch1_;
        decode_console_text_into(executable, reinterpret_cast<const char *>(data), 0, exe_bytes,
                                 request->Unicode != FALSE, state_.input_code_page);
        auto &source = scratch2_;
        decode_console_text_into(source, reinterpret_cast<const char *>(data), exe_bytes, source_bytes,
                                 request->Unicode != FALSE, state_.input_code_page);
        for (const auto &alias : state_.aliases)
        {
            if (alias.source == source && alias.executable == executable)
            {
                std::size_t available = 0;
                auto *output = reinterpret_cast<char *>(coreio::api_output<CONSOLE_GETALIAS_MSG>(message, available));
                std::size_t bytes = 0;
                if (request->Unicode)
                {
                    bytes = (alias.target.size() + 1) * sizeof(char16_t);
                    if (bytes > available)
                    {
                        request->TargetLength = static_cast<USHORT>(available);
                        coreio::prepare_completion<CONSOLE_GETALIAS_MSG>(message,
                                                                         coreio::error::status_buffer_too_small);
                        return;
                    }
                    std::memcpy(output, alias.target.data(), alias.target.size() * sizeof(char16_t));
                    *reinterpret_cast<char16_t *>(output + alias.target.size() * sizeof(char16_t)) = 0;
                }
                else
                {
                    const auto code_page = state_.input_code_page;
                    const auto units = console_text_length(alias.target, code_page);
                    if (units + 1 > available)
                    {
                        request->TargetLength = static_cast<USHORT>(available);
                        coreio::prepare_completion<CONSOLE_GETALIAS_MSG>(message,
                                                                         coreio::error::status_buffer_too_small);
                        return;
                    }
                    if (units != 0)
                    {
                        (void)::WideCharToMultiByte(
                            code_page, 0, reinterpret_cast<const wchar_t *>(alias.target.data()),
                            static_cast<int>(alias.target.size()), output, static_cast<int>(units), nullptr, nullptr);
                    }
                    output[units] = 0;
                    bytes = units + 1;
                }
                request->TargetLength = static_cast<USHORT>(bytes);
                coreio::prepare_completion_payload<CONSOLE_GETALIAS_MSG>(message, 0, bytes);
                return;
            }
        }
        coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
        return;
    }
    void expunge_command_history(coreio::io_msg &message) noexcept
    {
        if (coreio::require_in<CONSOLE_EXPUNGECOMMANDHISTORY_MSG>(message))
        {
            return;
        }
        state_.expunge_commands();
        coreio::prepare_completion(message);
        return;
    }

    void set_number_of_commands(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_SETNUMBEROFCOMMANDS_MSG>(message);
        if (!info)
        {
            return;
        }
        state_.set_command_limit(info->NumCommands);
        coreio::prepare_completion(message);
        return;
    }

    void get_command_history_length(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETCOMMANDHISTORYLENGTH_MSG>(message);
        if (!info)
        {
            return;
        }
        std::size_t length = 0;
        for (const auto &command : state_.command_history)
        {
            if (info->Unicode)
            {
                length += (command.size() + 1) * sizeof(char16_t);
            }
            else
            {
                length += console_text_length(command, state_.input_code_page) + 1;
            }
        }
        info->CommandHistoryLength = static_cast<ULONG>(length);
        coreio::prepare_completion<CONSOLE_GETCOMMANDHISTORYLENGTH_MSG>(message, 0);
        return;
    }

    void get_command_history(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETCOMMANDHISTORY_MSG>(message);
        if (!info)
        {
            return;
        }
        std::size_t capacity = 0;
        auto *output = coreio::api_output<CONSOLE_GETCOMMANDHISTORY_MSG>(message, capacity);
        std::size_t written = 0;
        for (const auto &command : state_.command_history)
        {
            const auto code_page = state_.input_code_page;
            const auto bytes =
                info->Unicode ? (command.size() + 1) * sizeof(char16_t) : console_text_length(command, code_page) + 1;
            if (written + bytes > capacity)
            {
                info->CommandBufferLength = 0;
                coreio::prepare_completion_payload<CONSOLE_GETCOMMANDHISTORY_MSG>(
                    message, coreio::error::status_buffer_too_small, 0);
                return;
            }
            if (info->Unicode)
            {
                std::memcpy(output + written, command.data(), command.size() * sizeof(char16_t));
                written += command.size() * sizeof(char16_t);
                output[written] = 0;
                written += sizeof(char16_t);
            }
            else
            {
                const auto units = bytes - 1;
                if (units != 0)
                {
                    (void)::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(command.data()),
                                                static_cast<int>(command.size()),
                                                reinterpret_cast<char *>(output + written), static_cast<int>(units),
                                                nullptr, nullptr);
                    written += units;
                }
                output[written++] = 0;
            }
        }
        info->CommandBufferLength = static_cast<ULONG>(written);
        coreio::prepare_completion_payload<CONSOLE_GETCOMMANDHISTORY_MSG>(message, 0, written);
        return;
    }

    void get_history_info(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_HISTORY_MSG>(message);
        if (!info)
        {
            return;
        }
        info->HistoryBufferSize = state_.history_buffer_size;
        info->NumberOfHistoryBuffers = state_.history_buffers;
        info->dwFlags = state_.history_flags;
        coreio::prepare_completion<CONSOLE_HISTORY_MSG>(message, 0);
        return;
    }

    void set_history_info(coreio::io_msg &message) noexcept
    {
        const auto *info = coreio::try_api_in<CONSOLE_HISTORY_MSG>(const_cast<coreio::io_msg &>(message));
        if (!info)
        {
            return;
        }
        state_.history_buffer_size = info->HistoryBufferSize;
        state_.history_buffers = info->NumberOfHistoryBuffers;
        state_.history_flags = info->dwFlags;
        coreio::prepare_completion(message);
        return;
    }

    void get_console_window(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETCONSOLEWINDOW_MSG64>(message);
        if (!info)
        {
            return;
        }
        info->hwnd = reinterpret_cast<HWND>(window_.hwnd);
        coreio::prepare_completion<CONSOLE_GETCONSOLEWINDOW_MSG64>(message, 0);
        return;
    }

    void get_display_mode(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETDISPLAYMODE_MSG>(message);
        if (!info)
        {
            return;
        }
        info->ModeFlags = state_.display_mode;
        coreio::prepare_completion<CONSOLE_GETDISPLAYMODE_MSG>(message, 0);
        return;
    }

    void set_display_mode(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_SETDISPLAYMODE_MSG>(message);
        if (!info)
        {
            return;
        }
        if ((info->dwFlags & (CONSOLE_FULLSCREEN_MODE | CONSOLE_WINDOWED_MODE)) == 0)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        state_.display_mode = (info->dwFlags & CONSOLE_FULLSCREEN_MODE) != 0 ? CONSOLE_FULLSCREEN_MODE : 0;
        const auto screen_size = interop::to_console_size(buffer_.buffer_size());
        info->ScreenBufferDimensions = COORD{screen_size.x, screen_size.y};
        coreio::prepare_completion<CONSOLE_SETDISPLAYMODE_MSG>(message, 0);
        return;
    }

    void get_font_size(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETFONTSIZE_MSG>(message);
        if (!info)
        {
            return;
        }
        if (info->FontIndex != 0)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto font = interop::to_console_font(state_.font_size);
        info->FontSize = COORD{font.x, font.y};
        coreio::prepare_completion<CONSOLE_GETFONTSIZE_MSG>(message, 0);
        return;
    }

    void get_current_font(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_CURRENTFONT_MSG>(message);
        if (!info)
        {
            return;
        }
        info->FontIndex = state_.font_index;
        const auto font = interop::to_console_font(state_.font_size);
        info->FontSize = COORD{font.x, font.y};
        info->FontFamily = state_.font_family;
        info->FontWeight = state_.font_weight;
        const auto units = std::min<std::size_t>(state_.face_name.size(), LF_FACESIZE - 1);
        std::memcpy(info->FaceName, state_.face_name.data(), units * sizeof(char16_t));
        info->FaceName[units] = 0;
        coreio::prepare_completion<CONSOLE_CURRENTFONT_MSG>(message, 0);
        return;
    }

    void get_selection_info(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETSELECTIONINFO_MSG>(message);
        if (!info)
        {
            return;
        }
        info->SelectionInfo = CONSOLE_SELECTION_INFO{};
        const auto &selection = state_.selection();
        if (selection.active)
        {
            info->SelectionInfo.dwFlags = CONSOLE_SELECTION_IN_PROGRESS | CONSOLE_SELECTION_NOT_EMPTY;
            const auto anchor = interop::to_console_position(
                interop::cell_position{selection.anchor_x, static_cast<std::int32_t>(selection.anchor_y)});
            info->SelectionInfo.dwSelectionAnchor = COORD{anchor.x, anchor.y};
            const auto left = std::min(selection.anchor_x, selection.caret_x);
            const auto top = std::min(selection.anchor_y, selection.caret_y);
            const auto right = std::max(selection.anchor_x, selection.caret_x);
            const auto bottom = std::max(selection.anchor_y, selection.caret_y);
            const auto selection_rect = interop::make_cell_rect(left, top, static_cast<std::size_t>(right - left + 1),
                                                                static_cast<std::size_t>(bottom - top + 1));
            const auto selection_abi = interop::to_console_rect(selection_rect);
            info->SelectionInfo.srSelection =
                SMALL_RECT{selection_abi.left, selection_abi.top, selection_abi.right, selection_abi.bottom};
        }
        coreio::prepare_completion<CONSOLE_GETSELECTIONINFO_MSG>(message, 0);
        return;
    }

    void get_title(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_GETTITLE_MSG>(message);
        if (!request)
        {
            return;
        }
        if (!coreio::has_out<CONSOLE_GETTITLE_MSG>(message))
        {
            request->TitleLength = 0;
            coreio::prepare_completion<CONSOLE_GETTITLE_MSG>(message, 0);
            return;
        }
        std::size_t capacity = 0;
        auto *output = coreio::api_output<CONSOLE_GETTITLE_MSG>(message, capacity);
        const auto &title = request->Original ? state_.original_title : state_.title;
        std::size_t written = 0;
        if (request->Unicode)
        {
            const auto units = std::min<std::size_t>(title.size(), capacity / sizeof(char16_t));
            std::memcpy(output, title.data(), units * sizeof(char16_t));
            if (units < capacity / sizeof(char16_t))
            {
                *reinterpret_cast<char16_t *>(output + units * sizeof(char16_t)) = 0;
            }
            written = units * sizeof(char16_t);
            request->TitleLength = static_cast<ULONG>(title.size());
        }
        else
        {
            encode_console_text_into(ansi_buffer_, title, state_.input_code_page);
            const auto total = ansi_buffer_.size();
            const auto units = std::min<std::size_t>(total, capacity);
            std::memcpy(output, ansi_buffer_.data(), units);
            if (units < capacity)
            {
                output[units] = 0;
            }
            written = units;
            request->TitleLength = static_cast<ULONG>(total);
        }
        coreio::prepare_completion<CONSOLE_GETTITLE_MSG>(message, 0, written);
        return;
    }

    void set_title(coreio::io_msg &message) noexcept
    {
        const auto *request = coreio::try_api_in<CONSOLE_SETTITLE_MSG>(const_cast<coreio::io_msg &>(message));
        if (!request)
        {
            return;
        }
        const auto payload = read_input_payload<CONSOLE_SETTITLE_MSG>(message);

        auto &title = scratch1_;
        title.clear();
        if (request->Unicode)
        {
            const auto *chars = reinterpret_cast<const char16_t *>(payload.data());
            title.assign(chars, payload.size() / sizeof(char16_t));
        }
        else
        {
            decode_console_text_into(title, reinterpret_cast<const char *>(payload.data()), 0, payload.size(), false,
                                     state_.input_code_page);
        }

        if (state_.title.empty())
        {
            state_.original_title = title;
        }
        state_.title = title;
        state_.output.title_changed = true;
        coreio::prepare_completion(message);
        return;
    }

    // This API is intended for Windows internal use only, and its behavior is
    // very strange. For corehost, the most correct approach is to return
    // status_not_supported. For the original behavior of this API, refer to
    // GetConsoleLangId in Windows Terminal.
    void get_language_id(coreio::io_msg &message) noexcept
    {
        coreio::prepare_completion(message, coreio::error::status_not_supported);
        return;
    }

    void generate_ctrl_event(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_CTRLEVENT_MSG>(message);
        if (!request)
        {
            return;
        }
        if (request->CtrlEvent != 0 && request->CtrlEvent != 1)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        if (request->ProcessGroupId != 0 && !processes_.contains_group(request->ProcessGroupId))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        pending_control_.raise_api_event(request->CtrlEvent, request->ProcessGroupId);
        coreio::prepare_completion(message);
        return;
    }

    void get_code_page(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETCP_MSG>(message);
        if (!info)
        {
            return;
        }
        info->CodePage = info->Output ? state_.output_code_page : state_.input_code_page;
        coreio::prepare_completion<CONSOLE_GETCP_MSG>(message, 0);
        return;
    }

    void set_code_page(coreio::io_msg &message) noexcept
    {
        const auto *info = coreio::try_api_in<CONSOLE_SETCP_MSG>(const_cast<coreio::io_msg &>(message));
        if (!info)
        {
            return;
        }
        if (info->CodePage == 0 || ::IsValidCodePage(info->CodePage) == FALSE)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        if (info->Output)
        {
            state_.output_code_page = info->CodePage;
        }
        else
        {
            state_.input_code_page = info->CodePage;
        }
        coreio::prepare_completion(message);
        return;
    }

    void get_number_of_input_events(coreio::io_msg &message) noexcept
    {
        if (coreio::require_in<CONSOLE_GETNUMBEROFINPUTEVENTS_MSG>(message))
        {
            return;
        }
        if (!input_handle_matches(message))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_handle);
            return;
        }
        auto *info = coreio::api_in<CONSOLE_GETNUMBEROFINPUTEVENTS_MSG>(message);
        info->ReadyEvents = static_cast<ULONG>(input_.record_count());
        LOG2("get_number ready=%u", static_cast<unsigned>(info->ReadyEvents));
        coreio::prepare_completion<CONSOLE_GETNUMBEROFINPUTEVENTS_MSG>(message, 0);
        return;
    }

    void set_screen_buffer_size(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_SETSCREENBUFFERSIZE_MSG>(message);
        if (!request)
        {
            return;
        }
        if (request->Size.X <= 0 || request->Size.Y <= 0 || request->Size.X == SHRT_MAX || request->Size.Y == SHRT_MAX)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto requested = interop::from_console_size(interop::win32::coord{request->Size.X, request->Size.Y});
        // Win32 规则：缓冲区不能小于窗口；否则 SetConsoleScreenBufferSize 失败。
        const auto window = buffer_.viewport_size();
        if (requested.columns < window.columns || requested.rows < window.rows)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        state_.resize(requested.columns, requested.rows);
        buffer_.resize(requested, state_.default_style);
        queue_window_buffer_size_event();
        state_.output.viewport_changed = true;
        coreio::prepare_completion(message);
        return;
    }

    void read_console_output_string(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_READCONSOLEOUTPUTSTRING_MSG>(message);
        if (!request)
        {
            return;
        }
        if (request->StringType != CONSOLE_ASCII && request->StringType != CONSOLE_REAL_UNICODE &&
            request->StringType != CONSOLE_FALSE_UNICODE && request->StringType != CONSOLE_ATTRIBUTE)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        if (coreio::require_out<CONSOLE_READCONSOLEOUTPUTSTRING_MSG>(message))
        {
            return;
        }
        std::size_t capacity = 0;
        auto *data = coreio::api_output<CONSOLE_READCONSOLEOUTPUTSTRING_MSG>(message, capacity);
        std::memset(data, 0, capacity);
        const auto unit = request->StringType == CONSOLE_ATTRIBUTE ? sizeof(std::uint16_t)
                          : request->StringType == CONSOLE_ASCII   ? sizeof(char)
                                                                   : sizeof(char16_t);
        const auto requested =
            request->NumRecords != 0 ? std::min<std::size_t>(request->NumRecords, capacity / unit) : capacity / unit;
        request->NumRecords = 0;
        std::size_t written = 0;
        const auto coordinate = screen::coord{request->ReadCoord.X, request->ReadCoord.Y};
        if (request->StringType == CONSOLE_ATTRIBUTE)
        {
            const auto count = requested;
            written = buffer_.read_attrs(coordinate,
                                         std::span<std::uint16_t>{reinterpret_cast<std::uint16_t *>(data), count});
        }
        else if (request->StringType == CONSOLE_REAL_UNICODE || request->StringType == CONSOLE_FALSE_UNICODE)
        {
            const auto count = requested;
            written = buffer_.read_chars(coordinate, std::span<char16_t>{reinterpret_cast<char16_t *>(data), count});
        }
        else if (request->StringType == CONSOLE_ASCII)
        {
            const auto count = requested;
            scratch1_.resize(count);
            const auto read = buffer_.read_chars(coordinate, std::span<char16_t>{scratch1_});
            const auto code_page = state_.output_code_page;
            const auto converted = ::WideCharToMultiByte(
                code_page, 0, reinterpret_cast<const wchar_t *>(scratch1_.data()), static_cast<int>(read),
                reinterpret_cast<char *>(data), static_cast<int>(capacity), nullptr, nullptr);
            written = static_cast<std::size_t>(std::max(converted, 0));
        }
        request->NumRecords = static_cast<ULONG>(written);
        coreio::prepare_completion<CONSOLE_READCONSOLEOUTPUTSTRING_MSG>(message, 0, written * unit);
        return;
    }

    void write_console_output_string(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG>(message);
        if (!request)
        {
            return;
        }
        if (request->StringType != CONSOLE_ASCII && request->StringType != CONSOLE_REAL_UNICODE &&
            request->StringType != CONSOLE_FALSE_UNICODE && request->StringType != CONSOLE_ATTRIBUTE)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto input = read_input_payload<CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG>(message);
        const auto *data = reinterpret_cast<const std::byte *>(input.data());
        const auto data_size = input.size();
        const auto coordinate = screen::coord{request->WriteCoord.X, request->WriteCoord.Y};
        std::size_t written = 0;
        if (request->StringType == CONSOLE_ATTRIBUTE)
        {
            const auto count = data_size / sizeof(std::uint16_t);
            written = buffer_.write_attrs(
                coordinate, std::span<const std::uint16_t>{reinterpret_cast<const std::uint16_t *>(data), count});
        }
        else if (request->StringType == CONSOLE_REAL_UNICODE || request->StringType == CONSOLE_FALSE_UNICODE)
        {
            const auto count = data_size / sizeof(char16_t);
            written =
                buffer_.write_chars(coordinate, std::u16string_view{reinterpret_cast<const char16_t *>(data), count});
        }
        else if (request->StringType == CONSOLE_ASCII)
        {
            decode_console_text_into(scratch1_, reinterpret_cast<const char *>(data), 0, data_size, false,
                                     state_.output_code_page);
            written = buffer_.write_chars(coordinate, scratch1_);
        }
        request->NumRecords = static_cast<ULONG>(written);
        coreio::prepare_completion<CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG>(message, 0);
        return;
    }

    void fill_console_output(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_FILLCONSOLEOUTPUT_MSG>(message);
        if (!request)
        {
            return;
        }
        // Length is IN OUT. Keep the request value for the fill, but reset the
        // returned field first so every failure path still reports zero.
        const auto requested = request->Length;
        request->Length = 0;
        if (request->WriteCoord.X < 0 || request->WriteCoord.Y < 0)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }

        if (request->ElementType != CONSOLE_ASCII && request->ElementType != CONSOLE_REAL_UNICODE &&
            request->ElementType != CONSOLE_FALSE_UNICODE && request->ElementType != CONSOLE_ATTRIBUTE)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }

        char16_t fill = static_cast<char16_t>(request->Element);
        if (request->ElementType == CONSOLE_ASCII)
        {
            const auto code_page = state_.output_code_page;
            const char byte = static_cast<char>(request->Element & 0xFF);
            wchar_t wide[4]{};
            const auto units = ::MultiByteToWideChar(code_page, 0, &byte, 1, wide, 4);
            if (units > 0)
            {
                fill = static_cast<char16_t>(wide[0]);
            }
        }

        std::size_t remaining = requested;
        const auto start_x = static_cast<std::size_t>(request->WriteCoord.X);
        const auto start_y = static_cast<std::size_t>(request->WriteCoord.Y);
        const auto width = buffer_.width();
        const auto height = buffer_.height();
        if (request->ElementType == CONSOLE_ATTRIBUTE)
        {
            auto x = start_x;
            auto y = start_y;
            while (remaining != 0 && y < height && x < width)
            {
                const auto count = std::min(remaining, static_cast<std::size_t>(width) - x);
                buffer_.fill_attrs(interop::make_cell_rect(x, y, count, 1), request->Element);
                remaining -= count;
                x = 0;
                ++y;
            }
        }
        else
        {
            auto x = start_x;
            auto y = start_y;
            while (remaining != 0 && y < height && x < width)
            {
                const auto count = std::min(remaining, static_cast<std::size_t>(width) - x);
                buffer_.fill_chars(interop::make_cell_rect(x, y, count, 1), fill);
                remaining -= count;
                x = 0;
                ++y;
            }
        }

        if (request->ElementType != CONSOLE_ATTRIBUTE && request->WriteCoord.X == 0 && request->WriteCoord.Y == 0 &&
            fill == u' ' && requested >= static_cast<std::size_t>(width) * height)
        {
            buffer_.clear_history();
            state_.output.scrollback_cleared = true;
        }

        const auto written = requested - remaining;
        request->Length = static_cast<ULONG>(written);
        // FillConsoleOutput has no variable output payload, but the fixed
        // message carries the IN OUT Length. Return that message body while
        // Information still reports the number of cells filled.
        coreio::prepare_completion(message, 0, written, coreio::api_body(message),
                                   sizeof(CONSOLE_FILLCONSOLEOUTPUT_MSG));
        return;
    }

    void read_console_output(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_READCONSOLEOUTPUT_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto &region = request->CharRegion;
        if (region.Left > region.Right || region.Top > region.Bottom)
        {
            request->CharRegion = SMALL_RECT{0, 0, 0, 0};
            coreio::prepare_completion<CONSOLE_READCONSOLEOUTPUT_MSG>(message, coreio::error::status_invalid_parameter);
            return;
        }

        if (coreio::require_out<CONSOLE_READCONSOLEOUTPUT_MSG>(message))
        {
            return;
        }
        std::size_t capacity = 0;
        auto *out = reinterpret_cast<interop::win32::char_info *>(
            coreio::api_output<CONSOLE_READCONSOLEOUTPUT_MSG>(message, capacity));
        const auto width = static_cast<int>(region.Right) - static_cast<int>(region.Left) + 1;
        const auto height = static_cast<int>(region.Bottom) - static_cast<int>(region.Top) + 1;
        if (width <= 0 || height <= 0)
        {
            request->CharRegion = SMALL_RECT{0, 0, 0, 0};
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto required =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * sizeof(interop::win32::char_info);
        if (required > capacity)
        {
            request->CharRegion = SMALL_RECT{0, 0, 0, 0};
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }

        std::memset(out, 0, capacity);

        auto clipped = region;
        if (clipped.Left < 0)
        {
            clipped.Left = 0;
        }
        if (clipped.Top < 0)
        {
            clipped.Top = 0;
        }
        if (clipped.Right >= static_cast<SHORT>(buffer_.width()))
        {
            clipped.Right = static_cast<SHORT>(buffer_.width() - 1);
        }
        if (clipped.Bottom >= static_cast<SHORT>(buffer_.height()))
        {
            clipped.Bottom = static_cast<SHORT>(buffer_.height() - 1);
        }
        if (clipped.Left > clipped.Right || clipped.Top > clipped.Bottom)
        {
            request->CharRegion = SMALL_RECT{0, 0, 0, 0};
            coreio::prepare_completion<CONSOLE_READCONSOLEOUTPUT_MSG>(message, 0, capacity);
            return;
        }

        const auto clipped_rect =
            interop::make_cell_rect(static_cast<std::size_t>(clipped.Left), static_cast<std::size_t>(clipped.Top),
                                    static_cast<std::size_t>(clipped.Right - clipped.Left + 1),
                                    static_cast<std::size_t>(clipped.Bottom - clipped.Top + 1));

        const auto code_page = state_.output_code_page;
        const auto row_end = static_cast<std::size_t>(clipped_rect.y) + clipped_rect.height;
        if (request->Unicode)
        {
            for (std::size_t y = clipped_rect.y; y < row_end; ++y)
            {
                read_console_output_row(out, y, region, width, clipped_rect);
            }
        }
        else
        {
            for (std::size_t y = clipped_rect.y; y < row_end; ++y)
            {
                const auto row_offset = static_cast<std::size_t>(
                    (static_cast<std::int64_t>(y) - region.Top) * static_cast<std::int64_t>(width) +
                    (static_cast<std::int64_t>(clipped_rect.x) - region.Left));
                auto *row = out + row_offset;
                for (std::size_t x = clipped_rect.x; x < static_cast<std::size_t>(clipped_rect.x) + clipped_rect.width;
                     ++x)
                {
                    auto &target = row[x - clipped_rect.x];
                    char mb = ' ';
                    (void)::WideCharToMultiByte(code_page, 0,
                                                reinterpret_cast<const wchar_t *>(&target.char_data.unicode_char), 1,
                                                &mb, 1, nullptr, nullptr);
                    target.char_data.ascii_char = mb;
                }
            }
        }

        request->CharRegion = clipped;
        coreio::prepare_completion<CONSOLE_READCONSOLEOUTPUT_MSG>(message, 0, capacity);
        return;
    }

    void write_console_output(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_WRITECONSOLEOUTPUT_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto &requested = request->CharRegion;
        if (requested.Right < requested.Left || requested.Bottom < requested.Top)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }

        // Win32 语义：区域可以越过缓冲区边界，函数把它裁剪到可见部分；
        // 源单元格按原始区域的行列偏移取用（越界部分被跳过，不右移）。
        const auto full_width = static_cast<std::size_t>(static_cast<int>(requested.Right) - requested.Left + 1);
        const auto full_height = static_cast<std::size_t>(static_cast<int>(requested.Bottom) - requested.Top + 1);
        const auto count = full_width * full_height;
        const auto required = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_WRITECONSOLEOUTPUT_MSG) +
                              count * sizeof(interop::win32::char_info);
        if (message.descriptor.InputSize < required)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }

        const auto cell_bytes = read_input_payload<CONSOLE_WRITECONSOLEOUTPUT_MSG>(message);
        if (cell_bytes.size() < count * sizeof(interop::win32::char_info))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto *cells = reinterpret_cast<const interop::win32::char_info *>(cell_bytes.data());

        const auto left = std::max<int>(requested.Left, 0);
        const auto top = std::max<int>(requested.Top, 0);
        const auto right = std::min<int>(requested.Right, static_cast<int>(buffer_.width()) - 1);
        const auto bottom = std::min<int>(requested.Bottom, static_cast<int>(buffer_.height()) - 1);
        if (left > right || top > bottom)
        {
            // 完全在缓冲区外：没有可写的单元格。
            request->CharRegion = SMALL_RECT{0, 0, 0, 0};
            coreio::prepare_completion(message, 0, 0);
            return;
        }

        const auto clipped_width = static_cast<std::size_t>(right - left + 1);
        const auto source_x = static_cast<std::size_t>(left - requested.Left);
        std::size_t written = 0;
        for (auto y = top; y <= bottom; ++y)
        {
            const auto source_y = static_cast<std::size_t>(y - requested.Top);
            const auto row = cells + source_y * full_width + source_x;
            written += buffer_.write_char_info_abi(
                interop::make_cell_rect(static_cast<std::size_t>(left), static_cast<std::size_t>(y), clipped_width, 1),
                std::span<const interop::win32::char_info>{row, clipped_width});
        }
        request->CharRegion = SMALL_RECT{static_cast<SHORT>(left), static_cast<SHORT>(top), static_cast<SHORT>(right),
                                         static_cast<SHORT>(bottom)};
        coreio::prepare_completion(message, 0, written);
        return;
    }

    void set_cursor_info(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_SETCURSORINFO_MSG>(message);
        if (!info)
        {
            return;
        }
        if (info->CursorSize == 0 || info->CursorSize > 100)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        state_.cursor().size = info->CursorSize;
        output_processor_.mode_engine().set_console_api_cursor_visibility(info->Visible != FALSE);
        coreio::prepare_completion(message);
        return;
    }

    void set_cursor_position(coreio::io_msg &message) noexcept
    {
        auto *position = coreio::try_api_in<CONSOLE_SETCURSORPOSITION_MSG>(message);
        if (!position)
        {
            return;
        }
        if (position->CursorPosition.X < 0 || position->CursorPosition.Y < 0 ||
            static_cast<std::size_t>(position->CursorPosition.X) >= buffer_.width() ||
            static_cast<std::size_t>(position->CursorPosition.Y) >= buffer_.height())
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto cursor = interop::from_console_position(
            interop::win32::coord{position->CursorPosition.X, position->CursorPosition.Y});
        buffer_.set_cursor_position(screen::coord{cursor.x, cursor.y});
        state_.output.cursor_changed = true;
        coreio::prepare_completion(message);
        return;
    }

    void get_largest_window_size(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETLARGESTWINDOWSIZE_MSG>(message);
        if (!info)
        {
            return;
        }
        // headless（ConPTY）下最大窗口尺寸就是 buffer 尺寸。
        const auto size = buffer_.buffer_size();
        const auto console_size = interop::to_console_size(size);
        info->Size = COORD{console_size.x, console_size.y};
        coreio::prepare_completion<CONSOLE_GETLARGESTWINDOWSIZE_MSG>(message, 0);
        return;
    }

    void get_screen_buffer_info(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_SCREENBUFFERINFO_MSG>(message);
        if (!info)
        {
            return;
        }
        std::memset(info, 0, sizeof(*info));
        const auto size = buffer_.buffer_size();
        const auto cursor = buffer_.cursor_position();
        const auto origin = buffer_.viewport_origin();
        const auto window = buffer_.viewport_size();
        const auto cursor_position = interop::to_console_position(interop::cell_position{cursor.x, cursor.y});
        const auto origin_position = interop::to_console_position(interop::cell_position{origin.x, origin.y});
        const auto console_size = interop::to_console_size(size);
        info->Size = COORD{console_size.x, console_size.y};
        info->CursorPosition = COORD{cursor_position.x, cursor_position.y};
        info->ScrollPosition = COORD{origin_position.x, origin_position.y};
        info->Attributes = state_.default_attributes;
        const auto window_size = interop::to_console_size(window);
        info->CurrentWindowSize = COORD{window_size.x, window_size.y};
        // headless 下最大窗口尺寸等于 buffer 尺寸，直接复用 Size。
        info->MaximumWindowSize = info->Size;
        info->PopupAttributes = state_.popup_attributes;
        LOG2("screen_info size=%dx%d window=%dx%d origin=%d,%d cursor=%d,%d", info->Size.X, info->Size.Y,
             info->CurrentWindowSize.X, info->CurrentWindowSize.Y, info->ScrollPosition.X, info->ScrollPosition.Y,
             info->CursorPosition.X, info->CursorPosition.Y);
        info->FullscreenSupported = FALSE;
        const auto color_count = state_.colors.indexed.size();
        for (std::size_t i = 0; i < color_count; ++i)
        {
            const auto ansi_index = screen::legacy_ansi_index(static_cast<std::uint16_t>(i));
            info->ColorTable[i] = detail::swap_red_blue(state_.colors.indexed[ansi_index]);
        }

        coreio::prepare_completion<CONSOLE_SCREENBUFFERINFO_MSG>(message, 0);
        return;
    }

    [[nodiscard]] std::size_t read_cells(interop::cell_rect area, std::span<interop::win32::char_info> output) noexcept
    {
        return buffer_.read_char_info_abi(area, output);
    }

    void read_console_output_row(interop::win32::char_info *out, std::size_t y, const SMALL_RECT &region,
                                 std::int32_t width, interop::cell_rect clipped) noexcept
    {
        const auto row_offset =
            static_cast<std::size_t>((static_cast<std::int64_t>(y) - region.Top) * static_cast<std::int64_t>(width) +
                                     (static_cast<std::int64_t>(clipped.x) - region.Left));
        auto *row = out + row_offset;
        const auto count =
            buffer_.read_char_info_abi(interop::cell_rect{clipped.x, interop::to_row_count(y), clipped.width, 1},
                                       std::span<interop::win32::char_info>{row, clipped.width});
        assert(count == static_cast<std::size_t>(clipped.width));
        if (count != static_cast<std::size_t>(clipped.width))
        {
            return;
        }
    }

    // 把 WriteConsole 的文本按 VT 解释进 screen/state。终端查询的回应写回输入队列，
    // 与原先 ingress 的输出方向实现一致。
    std::size_t parse_output_text(std::u16string_view input) noexcept
    {
        LOG2("parse_output_text attrs=%04x style=%u len=%zu", state_.default_attributes,
             static_cast<unsigned>(state_.default_style), input.size());
        return output_processor_.parse(input);
    }

    void push_converted_input(consoleinput::input_event event, bool append, std::size_t &written)
    {
        if (append)
        {
            input_.push(std::move(event));
        }
        else
        {
            prepend_buffer_.push_back(std::move(event));
        }
        ++written;
    }

    std::size_t write_console_text(std::u16string_view text) noexcept
    {
        // ENABLE_VIRTUAL_TERMINAL_PROCESSING: 输出文本带转义序列，由 api 自己的
        // 解析器解释，不经过上层模块。
        if (state_.virtual_terminal_processing())
        {
            return parse_output_text(text);
        }
        return buffer_.write_text_lines(text, state_.measurement, state_.ambiguous_is_wide, state_.default_style,
                                        state_.auto_wrap(), state_.scroll_top(), state_.scroll_bottom(),
                                        consoleinput::is_ascii_text(text), state_.default_hyperlink);
    }

  private:
    void clear_pending_input() noexcept
    {
        pending_inputs_.clear();
    }

    [[nodiscard]] static bool pending_input_matches(const pending_input_state &state, std::uintptr_t object,
                                                    std::uintptr_t process) noexcept
    {
        return (state.object == 0 || object == 0 || state.object == object) &&
               (state.process == 0 || process == 0 || state.process == process);
    }

    [[nodiscard]] pending_input_state *find_pending_input(const coreio::io_msg &message) noexcept
    {
        const auto object = message.descriptor.Object != 0 ? message.descriptor.Object : objects_.input_object;
        for (auto &state : pending_inputs_)
        {
            if (pending_input_matches(state, object, message.descriptor.Process))
            {
                return &state;
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool has_pending_input_for(const coreio::io_msg &message) const noexcept
    {
        const auto object = message.descriptor.Object != 0 ? message.descriptor.Object : objects_.input_object;
        for (const auto &state : pending_inputs_)
        {
            if (pending_input_matches(state, object, message.descriptor.Process))
            {
                return true;
            }
        }
        return false;
    }

    void save_pending_input(std::u16string_view input, bool multiline, const coreio::io_msg &message)
    {
        const auto object = message.descriptor.Object != 0 ? message.descriptor.Object : objects_.input_object;
        if (auto *state = find_pending_input(message))
        {
            state->input.assign(input);
            state->multiline = multiline;
            return;
        }
        pending_inputs_.push_back(
            pending_input_state{std::u16string{input}, object, message.descriptor.Process, multiline});
    }

    [[nodiscard]] bool consume_pending_input(coreio::io_msg &message, CONSOLE_READCONSOLE_MSG *request,
                                             char16_t *output, std::size_t max_units, std::size_t capacity)
    {
        auto *state = find_pending_input(message);
        if (!state)
        {
            return false;
        }
        const auto state_index = static_cast<std::size_t>(state - pending_inputs_.data());

        std::u16string_view source{state->input};
        if (state->multiline)
        {
            const auto line_end = source.find(u'\n');
            if (line_end != std::u16string_view::npos)
            {
                source = source.substr(0, line_end + 1);
            }
        }
        if (max_units == 0)
        {
            request->NumBytes = 0;
            request->ControlKeyState = 0;
            coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, 0, 0);
            return true;
        }

        auto take = std::min(source.size(), max_units);
        std::size_t bytes = 0;
        if (request->Unicode)
        {
            std::memcpy(output, source.data(), take * sizeof(char16_t));
            bytes = take * sizeof(char16_t);
        }
        else
        {
            const auto code_page = state_.input_code_page;
            ansi_buffer_.resize(capacity);
            int converted = 0;
            while (take != 0)
            {
                converted = ::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(source.data()),
                                                  static_cast<int>(take), reinterpret_cast<char *>(ansi_buffer_.data()),
                                                  static_cast<int>(capacity), nullptr, nullptr);
                if (converted != 0)
                {
                    break;
                }
                --take;
            }
            if (converted > 0)
            {
                std::memcpy(output, ansi_buffer_.data(), static_cast<std::size_t>(converted));
                bytes = static_cast<std::size_t>(converted);
            }
        }

        state->input.erase(0, take);
        if (state->input.empty())
        {
            pending_inputs_.erase(pending_inputs_.begin() + static_cast<std::ptrdiff_t>(state_index));
        }
        request->NumBytes = static_cast<ULONG>(bytes);
        request->ControlKeyState = 0;
        coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, 0, bytes);
        return true;
    }

    // 变长输入负载可能超出本地 io_msg body，交由 reader 按需用 IOCTL 取回。
    // 返回的 span 在下次读取前有效。
    template <typename ApiMsg>
    [[nodiscard]] std::span<const std::byte> read_input_payload(coreio::io_msg &message) const
    {
        static_assert(std::is_trivially_copyable_v<ApiMsg>);
        return payload_.read(message, sizeof(CONSOLE_MSG_HEADER) + sizeof(ApiMsg));
    }

    template <typename String>
    bool expand_console_alias(String &line)
    {
        if (line.empty())
        {
            return false;
        }
        const auto word_end = line.find(u' ');
        const auto end = word_end == std::u16string::npos ? line.size() : word_end;
        const std::u16string_view source{line.data(), end};
        for (const auto &alias : state_.aliases)
        {
            if (alias.source != source)
            {
                continue;
            }
            auto &expanded = scratch1_;
            expanded.assign(alias.target);
            if (word_end != std::u16string::npos)
            {
                expanded.append(line, word_end, std::u16string::npos);
            }
            line = std::move(expanded);
            return true;
        }
        return false;
    }
    static void echo_position(screen::coord origin, std::int32_t width, std::size_t index, std::int32_t &x,
                              std::int32_t &y) noexcept
    {
        const auto first_capacity = std::max(width - origin.x, 1);
        if (index < static_cast<std::size_t>(first_capacity))
        {
            x = origin.x + static_cast<std::int32_t>(index);
            y = origin.y;
            return;
        }
        const auto rest = index - static_cast<std::size_t>(first_capacity);
        x = static_cast<std::int32_t>(rest % static_cast<std::size_t>(width));
        y = origin.y + 1 + static_cast<std::int32_t>(rest / static_cast<std::size_t>(width));
    }

    [[nodiscard]] bool advance_echo_cluster(screen::coord origin, std::int32_t width, std::int32_t height,
                                            std::size_t &column, int cluster_width, std::int32_t &x, std::int32_t &y,
                                            screen::cell_width &cell_width) const noexcept
    {
        if (cluster_width <= 0)
        {
            return false;
        }
        echo_position(origin, width, column, x, y);
        if (x + cluster_width > width)
        {
            // A wide cluster cannot span the row boundary. Move it to the next
            // row and keep the linear column mapping consistent with the wrap.
            ++column;
            echo_position(origin, width, column, x, y);
        }
        const bool fits = x + cluster_width <= width;
        cell_width = cluster_width >= 2 ? screen::cell_width::wide : screen::cell_width::narrow;
        column += static_cast<std::size_t>(std::max(cluster_width, 1));
        return fits && y >= 0 && y < height;
    }

    // Draws one echo cluster at `column`, then advances it.
    void draw_echo_cluster(screen::coord origin, std::int32_t width, std::int32_t height, std::size_t &column,
                           std::span<const char16_t> cluster, int cluster_width) const noexcept
    {
        std::int32_t x = 0;
        std::int32_t y = 0;
        screen::cell_width cell_width{};
        if (!advance_echo_cluster(origin, width, height, column, cluster_width, x, y, cell_width))
        {
            return;
        }
        const bool written = buffer_.write_cluster(static_cast<std::size_t>(x), static_cast<std::size_t>(y), cluster,
                                                   state_.default_style, cell_width, state_.default_hyperlink);
        assert(written);
        if (!written)
        {
            return;
        }
    }

    void draw_echo_cluster(screen::coord origin, std::int32_t width, std::int32_t height, std::size_t &column,
                           char16_t primary, int cluster_width) const noexcept
    {
        std::int32_t x = 0;
        std::int32_t y = 0;
        screen::cell_width cell_width{};
        if (!advance_echo_cluster(origin, width, height, column, cluster_width, x, y, cell_width))
        {
            return;
        }
        const bool written = buffer_.write_scalar(static_cast<std::size_t>(x), static_cast<std::size_t>(y), primary,
                                                  state_.default_style, cell_width, state_.default_hyperlink);
        assert(written);
        if (!written)
        {
            return;
        }
    }

    template <typename Range>
    void draw_echo_clusters(Range clusters, screen::coord origin, std::int32_t width, std::int32_t height,
                            std::size_t &column, std::size_t &drawn_units, std::size_t cursor_units,
                            std::size_t &cursor_column, bool &cursor_column_set) const noexcept
    {
        for (const auto &cluster : clusters)
        {
            if (!cursor_column_set && drawn_units >= cursor_units)
            {
                cursor_column = column;
                cursor_column_set = true;
            }
            if (cluster.has_primary())
            {
                draw_echo_cluster(origin, width, height, column, cluster.primary(), cluster.width);
            }
            else
            {
                draw_echo_cluster(origin, width, height, column, cluster.text, cluster.width);
            }
            drawn_units += cluster.text.size();
        }
    }

    void redraw_echo_line(const char16_t *output, std::size_t units, std::size_t cursor, bool echo,
                          screen::coord origin, std::size_t &echo_length, screen::coord &echo_cursor) const noexcept
    {
        if (!echo)
        {
            return;
        }
        const auto width = static_cast<std::int32_t>(buffer_.width());
        const auto height = static_cast<std::int32_t>(buffer_.height());
        const auto text = std::u16string_view{output, units};

        std::size_t column = 0;
        const auto cursor_units = std::min(cursor, text.size());
        std::size_t drawn_units = 0;
        std::size_t cursor_column = 0;
        bool cursor_column_set = false;
        switch (state_.measurement)
        {
        case config::text_measurement::console:
            draw_echo_clusters(screen::grapheme_range<config::text_measurement::console>{text}, origin, width, height,
                               column, drawn_units, cursor_units, cursor_column, cursor_column_set);
            break;
        case config::text_measurement::graphemes:
            if (state_.ambiguous_is_wide)
            {
                draw_echo_clusters(screen::grapheme_range<config::text_measurement::graphemes, true>{text}, origin,
                                   width, height, column, drawn_units, cursor_units, cursor_column, cursor_column_set);
            }
            else
            {
                draw_echo_clusters(screen::grapheme_range<config::text_measurement::graphemes, false>{text}, origin,
                                   width, height, column, drawn_units, cursor_units, cursor_column, cursor_column_set);
            }
            break;
        case config::text_measurement::wcswidth:
            if (state_.ambiguous_is_wide)
            {
                draw_echo_clusters(screen::grapheme_range<config::text_measurement::wcswidth, true>{text}, origin,
                                   width, height, column, drawn_units, cursor_units, cursor_column, cursor_column_set);
            }
            else
            {
                draw_echo_clusters(screen::grapheme_range<config::text_measurement::wcswidth, false>{text}, origin,
                                   width, height, column, drawn_units, cursor_units, cursor_column, cursor_column_set);
            }
            break;
        }
        if (!cursor_column_set)
        {
            cursor_column = column;
        }
        const auto clear_from = column;
        for (std::size_t i = clear_from; i < echo_length; ++i)
        {
            std::int32_t x = 0;
            std::int32_t y = 0;
            echo_position(origin, width, i, x, y);
            if (x >= 0 && x < width && y >= 0 && y < height)
            {
                buffer_.write_cell(static_cast<std::size_t>(x), static_cast<std::size_t>(y),
                                   screen::cell::blank(state_.default_style, state_.default_hyperlink));
            }
        }
        echo_length = column;

        std::int32_t cursor_x = origin.x;
        std::int32_t cursor_y = origin.y;
        echo_position(origin, width, cursor_column, cursor_x, cursor_y);
        echo_cursor = screen::coord{cursor_x, cursor_y};
    }
    void fill_rect_segment(std::size_t x, std::size_t y, std::size_t width, char16_t fill_char,
                           std::uint16_t attributes) noexcept
    {
        if (width == 0)
        {
            return;
        }
        const auto segment = interop::make_cell_rect(x, y, width, 1);
        buffer_.fill_chars(segment, fill_char);
        buffer_.fill_attrs(segment, attributes);
    }

    // Exact conversion length. Only use this when the caller needs the exact
    // byte/unit count (for example a Win32 length query).
    static std::size_t console_text_length(std::u16string_view value, UINT code_page) noexcept
    {
        const auto units = ::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(value.data()),
                                                 static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
        return static_cast<std::size_t>(std::max(units, 0));
    }

    template <typename String>
    static void encode_console_text_into(String &value, std::u16string_view text, UINT code_page)
    {
        value.clear();
        if (text.empty())
            return;
        value.resize(utility::narrow_capacity_from_wide(text.size(), code_page == CP_UTF8));
        const auto units = ::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(text.data()),
                                                 static_cast<int>(text.size()), value.data(),
                                                 static_cast<int>(value.size()), nullptr, nullptr);
        assert(units > 0);
        value.resize(static_cast<std::size_t>(units));
    }

    template <typename String>
    static void decode_console_text_into(String &value, const char *data, std::size_t offset, std::size_t bytes,
                                         bool unicode, UINT code_page)
    {
        value.clear();
        if (unicode)
        {
            const auto *chars = reinterpret_cast<const char16_t *>(data + offset);
            value.assign(chars, chars + bytes / sizeof(char16_t));
        }
        else
        {
            value.resize(bytes);
            const auto units =
                ::MultiByteToWideChar(code_page, 0, data + offset, static_cast<int>(bytes),
                                      reinterpret_cast<LPWSTR>(value.data()), static_cast<int>(value.size()));
            assert(units > 0);
            value.resize(static_cast<std::size_t>(units));
        }
    }

    void append_alias_value(char *output, std::size_t &written, std::size_t capacity, std::u16string_view value,
                            bool unicode) const
    {
        if (unicode)
        {
            const auto bytes = value.size() * sizeof(char16_t);
            if (written + bytes + sizeof(char16_t) > capacity)
            {
                return;
            }
            std::memcpy(output + written, value.data(), bytes);
            written += bytes;
            *reinterpret_cast<char16_t *>(output + written) = 0;
            written += sizeof(char16_t);
            return;
        }

        const auto code_page = state_.input_code_page;
        const auto units = console_text_length(value, code_page);
        const auto available = capacity - written - 1;
        assert(units <= available);
        if (units != 0)
        {
            (void)::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(value.data()),
                                        static_cast<int>(value.size()), output + written, static_cast<int>(units),
                                        nullptr, nullptr);
            written += units;
        }
        output[written++] = 0;
    }
    // 单 buffer 模型：所有 output API 都作用于这个 buffer。
    // Win32 CreateConsoleScreenBuffer 的独立 buffer 尚未实现，
    screen::screen_buffer &buffer_;
    console::console_state &state_;
    consoleinput::input_channel &input_;
    // ConDrv 的通道对象由入口拥有，这里只持引用（C3）。
    coreio::condrv_objects &objects_;
    // 窗口通路的端点由入口拥有，这里只读引用。
    coreio::window_endpoint &window_;
    coreio::process_registry &processes_;
    coreio::input_payload_reader &payload_;
    Surface surface_;
    console::vt_output_processor<Surface> output_processor_;
    utility::raw_byte_vector<std::u16string_view> alias_exes_seen_;
    pending_control_state pending_control_;
    // ReadConsoleInput 的客户端缓冲区可以要求数千条 INPUT_RECORD（例如
    // PowerShell 一次请求 4096 条）；输入队列的 text/repeat 还会展开记录。
    // 保留 256 条常用容量，只有单次请求的记录数超过它时才增长，不能再用固定
    // 256 数组把合法的 ReadConsoleInput 截断。
    std::vector<consoleinput::input_event> read_events_{256};
    // 解码/编码用的临时缓冲。编号表示它们可以同时存活：AddConsoleAlias
    // 需要 source/target/executable 三份并存，GetConsoleAlias 需要两份并存，
    // 其余接口只用到一份。复用前必须确认不再需要上一份的内容。
    utility::raw_u16string scratch1_;
    utility::raw_u16string scratch2_;
    utility::raw_u16string scratch3_;
    utility::raw_byte_vector<char> ansi_buffer_;
    std::vector<consoleinput::input_event> prepend_buffer_;
    // CONSOLE_READCONSOLE 的请求级会话状态：只在该读请求挂起期间有效，完成即复位。
    // 它不是控制台共享状态，因此不放进 input_state。RAW_READ 在 ENABLE_LINE_INPUT
    // 下有自己的行会话（console_raw_ingress::line_）；两条读 API 可以交错挂起，
    // 共用一份行缓冲会互相污染。
    consoleinput::line_editor cooked_editor_;
    screen::coord cooked_origin_{};
    std::size_t cooked_echo_length_{};
    std::uintptr_t cooked_process_{};
    std::uint64_t cooked_request_{};
    bool cooked_active_{};
    pending_read_kind dispatch_read_kind_{};
    // Per-input-handle INPUT_READ_HANDLE_DATA pending input (alias expansion).
    std::vector<pending_input_state> pending_inputs_;
};

using host_console_api = console_api<console::host_console_surface>;

} // namespace corehost::consoleapi
