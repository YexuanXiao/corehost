#pragma once

#include "console_state.hpp"
#include "vt_parser.hpp"
#include "apply.hpp"
#include "vtstate.hpp"
#include "terminal_response.hpp"
#include "screen_buffer.hpp"

#include "win32_types.hpp"
#include "input.hpp"
#include "line_editor.hpp"
#include "input_payload.hpp"
#include "process_registry.hpp"

#include "condrv_io.hpp"
#include "console_server_msg.hpp"
#include "os/Console/conmsgl1.h"
#include "os/Console/ntcon.h"
#include "os/Console/conmsgl2.h"
#include "os/Console/conmsgl3.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstring>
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
// ABI projection, while libscreen owns cell storage.
class console_api
{
  public:
    enum class pending_read_kind : std::uint8_t
    {
        none,
        console_read,
        console_input,
    };
    console_api(screen::screen_buffer &buffer, console::console_state &state, consoleinput::input_queue &input,
                std::uintptr_t input_object, coreio::process_registry &processes,
                coreio::input_payload_reader &payload) noexcept
        : buffer_{buffer}, state_{state}, input_{input}, input_object_{input_object}, processes_{processes},
          payload_{payload}
    {
        last_window_width_ = buffer_.width();
        last_window_height_ = buffer_.height();
        state_.plain_style = buffer_.style_for_attributes(0x07);
    }

    [[nodiscard]] bool write_text(std::u16string_view text)
    {
        screen::coord cursor{
            static_cast<std::int32_t>(buffer_.cursor_x()),
            static_cast<std::int32_t>(buffer_.cursor_y()),
        };
        const auto result = buffer_.write_text_row_for(state_.measurement, state_.ambiguous_is_wide, cursor, text, {},
                                                       state_.default_style, (state_.output_mode & 0x0001) != 0,
                                                       state_.default_hyperlink);
        buffer_.set_cursor_position(static_cast<std::size_t>(cursor.x), static_cast<std::size_t>(cursor.y));
        return result.consumed == text.size();
    }

    void fill_cells(screen::rect area, char16_t character, std::uint16_t attributes) noexcept
    {
        buffer_.fill_chars(area, character);
        buffer_.fill_attrs(area, attributes);
    }

    void scroll_cells(screen::rectangle source, screen::rectangle clip, bool use_clip,
                      screen::coord destination) noexcept
    {
        buffer_.copy_rect(source, clip, use_clip, destination);
    }

    // ConDrv 的 input/output/alternate 对象与句柄由驱动在连接握手时给出，
    // 运行中会随对象创建/关闭变化，因此是"系统提供且动态变化"的一类（iomodel.md §10.1）。
    // 它们总是一起变化，用一次调用统一更新，保证 api 内部不会看到半更新的组合。
    struct console_objects
    {
        std::uintptr_t input_object{};
        std::uintptr_t input_handle{};
        std::uintptr_t output_object{};
        std::uintptr_t output_handle{};
        std::uintptr_t alternate_object{};
    };

    void update_objects(const console_objects &objects) noexcept
    {
        if (input_object_ == objects.input_object && input_handle_ == objects.input_handle &&
            output_object_ == objects.output_object && output_handle_ == objects.output_handle &&
            alternate_object_ == objects.alternate_object)
        {
            return;
        }
        input_object_ = objects.input_object;
        input_handle_ = objects.input_handle;
        output_object_ = objects.output_object;
        output_handle_ = objects.output_handle;
        alternate_object_ = objects.alternate_object;
        LOG2("console objects in=%llu/%p out=%llu/%p alt=%llu", static_cast<unsigned long long>(input_object_),
             reinterpret_cast<void *>(input_handle_), static_cast<unsigned long long>(output_object_),
             reinterpret_cast<void *>(output_handle_), static_cast<unsigned long long>(alternate_object_));
    }

    // 窗口句柄同样属于"本项目自有但创建较晚"的一类：窗口线程 ready 之后才有值
    // （iomodel.md §10.1），只能事后注入。
    void set_window_handle(std::uintptr_t window) noexcept
    {
        window_handle_ = window;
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
                get_mode(message, !is_output_object(message.descriptor.Object));
                break;
            case level1_api::set_mode:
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

    void queue_window_buffer_size_event()
    {
        if ((state_.input_mode & 0x0008) == 0)
        {
            return;
        }
        const auto width = buffer_.width();
        const auto height = buffer_.height();
        if (width == last_window_width_ && height == last_window_height_)
        {
            return;
        }
        last_window_width_ = width;
        last_window_height_ = height;
        consoleinput::input_event event;
        event.reset(consoleinput::input_event_type::window);
        event.window().width = static_cast<std::int16_t>(width);
        event.window().height = static_cast<std::int16_t>(height);
        input_.push(std::move(event));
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

    void resume_console_input(coreio::io_msg &message) noexcept
    {
        read_console_input(message, false);
    }

    [[nodiscard]] pending_read_kind take_pending_read_kind() noexcept
    {
        return std::exchange(pending_read_kind_, pending_read_kind::none);
    }

    [[nodiscard]] bool has_pending_read() const noexcept
    {
        return pending_read_kind_ != pending_read_kind::none;
    }

    void cancel_cooked_read(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::api_in<CONSOLE_READCONSOLE_MSG>(message);
        request->NumBytes = 0;
        request->ControlKeyState = 0;
        coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, coreio::error::status_alerted);
        pending_read_kind_ = pending_read_kind::none;
        return;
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
        if ((request->Flags & ~CONSOLE_READ_VALID) != 0)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto local = coreio::api_out_capacity<CONSOLE_GETCONSOLEINPUT_MSG>();
        if (!coreio::has_out<CONSOLE_GETCONSOLEINPUT_MSG>(message))
        {
            request->NumRecords = 0;
            coreio::prepare_completion<CONSOLE_GETCONSOLEINPUT_MSG>(message, 0);
            return;
        }
        const auto capacity = std::min<std::size_t>(coreio::extra_out<CONSOLE_GETCONSOLEINPUT_MSG>(message), local);
        const auto max_records = capacity / sizeof(INPUT_RECORD);
        auto *output = reinterpret_cast<INPUT_RECORD *>(coreio::api_out<CONSOLE_GETCONSOLEINPUT_MSG>(message));

        std::size_t count = 0;
        auto &events = read_events_;
        const auto requested = std::min<std::size_t>(max_records, events.size());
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
                if (request->Unicode)
                {
                    record.Event.KeyEvent.uChar.UnicodeChar = event.key().character;
                }
                else
                {
                    const auto code_page = state_.output_code_page;
                    char narrow = 0;
                    (void)::WideCharToMultiByte(code_page, 0, reinterpret_cast<const wchar_t *>(&event.key().character),
                                                1, &narrow, 1, nullptr, nullptr);
                    record.Event.KeyEvent.uChar.AsciiChar = narrow;
                }
                record.Event.KeyEvent.dwControlKeyState = event.key().control_state;
            }
            else if (event.type() == consoleinput::input_event_type::mouse)
            {
                record.EventType = MOUSE_EVENT;
                record.Event.MouseEvent.dwMousePosition =
                    COORD{static_cast<SHORT>(event.mouse().x), static_cast<SHORT>(event.mouse().y)};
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
                record.Event.WindowBufferSizeEvent.dwSize = COORD{event.window().width, event.window().height};
            }
        }
        if (count == 0 && pending_allowed && (request->Flags & CONSOLE_READ_NOWAIT) == 0)
        {
            pending_read_kind_ = pending_read_kind::console_input;
            return;
        }
        pending_read_kind_ = pending_read_kind::none;
        request->NumRecords = static_cast<ULONG>(count);
        const auto data_bytes = static_cast<ULONG>(count * sizeof(INPUT_RECORD));
        coreio::prepare_completion<CONSOLE_GETCONSOLEINPUT_MSG>(message, 0, data_bytes);
        return;
    }

    void resume_read(coreio::io_msg &message) noexcept
    {
        read_console(message, false);
    }

    [[nodiscard]] bool input_handle_matches(const coreio::io_msg &message) const noexcept
    {
        if (message.descriptor.Object == 0)
        {
            return true;
        }
        if (message.descriptor.Object == input_object_ ||
            (input_handle_ != 0 && message.descriptor.Object == input_handle_))
        {
            return true;
        }
        // Unknown objects are treated as input handles, matching corehost.
        return !is_output_object(message.descriptor.Object);
    }

    [[nodiscard]] bool is_output_object(std::uintptr_t object) const noexcept
    {
        return (output_object_ != 0 && object == output_object_) || (output_handle_ != 0 && object == output_handle_) ||
               (alternate_object_ != 0 && object == alternate_object_);
    }
    void read_console(coreio::io_msg &message, bool pending_allowed = true) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_READCONSOLE_MSG>(message);
        if (!request)
        {
            return;
        }
        const auto local = coreio::api_out_capacity<CONSOLE_READCONSOLE_MSG>();
        if (!coreio::has_out<CONSOLE_READCONSOLE_MSG>(message))
        {
            request->NumBytes = 0;
            coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, 0);
            return;
        }
        const auto capacity = std::min<std::size_t>(coreio::extra_out<CONSOLE_READCONSOLE_MSG>(message), local);
        auto *output = reinterpret_cast<char16_t *>(coreio::api_out<CONSOLE_READCONSOLE_MSG>(message));
        const auto max_units = capacity / sizeof(char16_t);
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

        const bool echo = (state_.input_mode & 0x0004) != 0;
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

        auto &events = read_events_;
        const auto parsed = input_.read(std::span<consoleinput::input_event>{events.data(), events.size()});
        if (parsed == 0 && pending_allowed)
        {
            pending_read_kind_ = pending_read_kind::console_read;
            return;
        }
        pending_read_kind_ = pending_read_kind::none;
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
                if (character == 3 && (state_.input_mode & 0x0001) != 0)
                {
                    cooked_active_ = false;
                    editor.reset();
                    request->NumBytes = 0;
                    request->ControlKeyState = 0;
                    coreio::prepare_completion<CONSOLE_READCONSOLE_MSG>(message, coreio::error::status_alerted);
                    return;
                }
                if (request->ProcessControlZ != FALSE && character == 26 && (state_.input_mode & 0x0001) != 0)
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
                        ++echo_cursor.y;
                        state_.echo_line_feed = true;
                    }
                    auto &expanded = scratch1_;
                    expanded.assign(editor.text());
                    expand_console_alias(expanded);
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
            pending_read_kind_ = pending_read_kind::console_read;
            if (echo)
            {
                buffer_.set_cursor_position(static_cast<std::size_t>(echo_cursor.x),
                                            static_cast<std::size_t>(echo_cursor.y));
            }
            return;
        }
        if (units + 2 <= max_units)
        {
            output[units++] = u'\r';
            output[units++] = u'\n';
        }
        cooked_active_ = false;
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
        if (source.Left > source.Right || source.Top > source.Bottom ||
            (source.Left == request->DestinationOrigin.X && source.Top == request->DestinationOrigin.Y))
        {
            coreio::prepare_completion(message);
            return;
        }
        const screen::rectangle source_rect{static_cast<std::size_t>(source.Left), static_cast<std::size_t>(source.Top),
                                            static_cast<std::size_t>(source.Right - source.Left + 1),
                                            static_cast<std::size_t>(source.Bottom - source.Top + 1)};
        const screen::rectangle clip_rect{
            static_cast<std::size_t>(request->ClipRectangle.Left), static_cast<std::size_t>(request->ClipRectangle.Top),
            static_cast<std::size_t>(request->ClipRectangle.Right - request->ClipRectangle.Left + 1),
            static_cast<std::size_t>(request->ClipRectangle.Bottom - request->ClipRectangle.Top + 1)};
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
            state_.scrollback_cleared = true;
            buffer_.set_cursor_position(std::size_t{0}, std::size_t{0});
        }
        state_.viewport_changed = true;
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
        if (window.Left > window.Right || window.Top > window.Bottom)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        auto area = screen::rect{window.Left, window.Top, window.Right, window.Bottom};
        if (!request->Absolute)
        {
            const auto origin = buffer_.viewport_origin();
            area =
                screen::rect{area.left + origin.x, area.top + origin.y, area.right + origin.x, area.bottom + origin.y};
        }
        const auto window_width = static_cast<std::size_t>(area.right - area.left + 1);
        const auto window_height = static_cast<std::size_t>(area.bottom - area.top + 1);
        if (window_width > buffer_.width() || window_height > buffer_.height())
        {
            const auto width = std::max<std::size_t>(buffer_.width(), window_width);
            const auto height = std::max<std::size_t>(buffer_.height(), window_height);
            state_.resize(width, height);
            buffer_.resize(width, height, state_.default_style);
            queue_window_buffer_size_event();
        }
        buffer_.set_viewport(area);
        state_.viewport_changed = true;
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
        for (std::size_t i = 0; i < records; ++i)
        {
            consoleinput::input_event converted;
            if (input[i].EventType == KEY_EVENT)
            {
                consoleinput::key_event key;
                if (request->Unicode)
                {
                    key.character = input[i].Event.KeyEvent.uChar.UnicodeChar;
                }
                else
                {
                    const auto code_page = state_.input_code_page;
                    char bytes[2]{input[i].Event.KeyEvent.uChar.AsciiChar, 0};
                    int byte_count = 1;
                    if (::IsDBCSLeadByteEx(code_page, static_cast<BYTE>(bytes[0])) && i + 1 < records &&
                        input[i + 1].EventType == KEY_EVENT)
                    {
                        bytes[1] = input[i + 1].Event.KeyEvent.uChar.AsciiChar;
                        byte_count = 2;
                        ++i;
                    }
                    wchar_t wide[2];
                    const auto units = ::MultiByteToWideChar(code_page, 0, bytes, byte_count, wide, 2);
                    key.character = units > 0 ? static_cast<char16_t>(wide[0]) : 0;
                }
                key.key = static_cast<consoleinput::virtual_key>(input[i].Event.KeyEvent.wVirtualKeyCode);
                key.scan_code = input[i].Event.KeyEvent.wVirtualScanCode;
                key.control_state = input[i].Event.KeyEvent.dwControlKeyState;
                key.repeat_count = input[i].Event.KeyEvent.wRepeatCount;
                key.key_down = input[i].Event.KeyEvent.bKeyDown != FALSE;
                converted.key() = key;
            }
            else if (input[i].EventType == MOUSE_EVENT)
            {
                converted.reset(consoleinput::input_event_type::mouse);
                converted.mouse().x = input[i].Event.MouseEvent.dwMousePosition.X;
                converted.mouse().y = input[i].Event.MouseEvent.dwMousePosition.Y;
                converted.mouse().button_state = input[i].Event.MouseEvent.dwButtonState;
                converted.mouse().control_state = input[i].Event.MouseEvent.dwControlKeyState;
                converted.mouse().event_flags = input[i].Event.MouseEvent.dwEventFlags;
            }
            else if (input[i].EventType == WINDOW_BUFFER_SIZE_EVENT)
            {
                converted.reset(consoleinput::input_event_type::window);
                converted.window().width = input[i].Event.WindowBufferSizeEvent.dwSize.X;
                converted.window().height = input[i].Event.WindowBufferSizeEvent.dwSize.Y;
            }
            else
            {
                continue;
            }
            if (request->Append)
            {
                input_.push(std::move(converted));
            }
            else
            {
                prepend.push_back(std::move(converted));
            }
            ++written;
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
        state_.resize(static_cast<std::size_t>(request->Size.X), static_cast<std::size_t>(request->Size.Y));
        buffer_.resize(static_cast<std::size_t>(request->Size.X), static_cast<std::size_t>(request->Size.Y),
                       state_.default_style);
        queue_window_buffer_size_event();
        state_.default_attributes = request->Attributes;
        state_.default_style = buffer_.style_for_attributes(request->Attributes);
        state_.popup_attributes = request->PopupAttributes;
        const auto color_count = state_.color_table.size();
        for (std::size_t i = 0; i < color_count; ++i)
        {
            state_.color_table[i] = request->ColorTable[i];
        }
        const auto origin = buffer_.viewport_origin();
        buffer_.set_viewport(screen::rect{origin.x, origin.y, origin.x + request->CurrentWindowSize.X - 1,
                                          origin.y + request->CurrentWindowSize.Y - 1});
        state_.viewport_changed = true;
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
        info->Mode = input ? (state_.input_mode | 0x0080 | state_.input_private_mode) : state_.output_mode;
        coreio::prepare_completion<CONSOLE_MODE_MSG>(message, 0);
        return;
    }

    void set_mode(coreio::io_msg &message, bool input) noexcept
    {
        const auto *info = coreio::try_api_in<CONSOLE_MODE_MSG>(const_cast<coreio::io_msg &>(message));
        if (!info)
        {
            return;
        }
        constexpr std::uint32_t valid_input = 0x0001 | 0x0002 | 0x0004 | 0x0008 | 0x0010 | 0x0200;
        constexpr std::uint32_t private_input = 0x0020 | 0x0040 | 0x0080 | 0x0100;
        constexpr std::uint32_t valid_output = 0x0001 | 0x0002 | 0x0004 | 0x0008 | 0x0010;
        if (input)
        {
            const auto requested = info->Mode;
            state_.input_mode = requested & ~private_input;
            if ((requested & 0x0080) != 0)
            {
                state_.input_private_mode = requested & private_input;
            }
            else
            {
                state_.input_private_mode |= requested & private_input;
            }
            if ((requested & ~(valid_input | private_input)) != 0)
            {
                coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
                return;
            }
            // Win32Input 是 ConPTY 宿主协议，不是应用的输入模式。启用
            // ENABLE_VIRTUAL_TERMINAL_INPUT 的应用（例如 edit.exe）仍会调用
            // ReadConsoleInputEx 并需要结构化的 VK/Uc/ControlKeyState 记录，
            // 因此保持 Win32Input 开启。

            // ENABLE_MOUSE_INPUT 只控制 Win32 MOUSE_EVENT 的生成。VT mouse
            // tracking（1000/1002/1003/1006）由应用自己的输出序列管理；
            // edit.exe 会在不设置 ENABLE_MOUSE_INPUT 的情况下启用 SGR
            // mouse tracking，SetConsoleMode 不应清除这些私有模式。
            state_.set_private_mode(1004, (state_.input_mode & 0x0008) != 0);
        }
        else
        {
            if ((info->Mode & ~valid_output) != 0)
            {
                coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
                return;
            }
            state_.output_mode = info->Mode;
        }
        coreio::prepare_completion(message);
        return;
    }

    void set_active_screen_buffer(coreio::io_msg &message) noexcept
    {
        const bool alternate = alternate_object_ != 0 && message.descriptor.Object == alternate_object_;
        buffer_.set_alternate(alternate);
        state_.alternate_changed = true;
        coreio::prepare_completion(message);
        return;
    }

    void flush_input_buffer(coreio::io_msg &message) noexcept
    {
        input_.clear();
        cancel_pending_ = true;
        coreio::prepare_completion(message);
        return;
    }

    // 输入侧识别到 Ctrl+C / Ctrl+Break 时调用：这两个键要转成控制台控制事件、
    // 不写进输入缓冲，这里复用 generate_ctrl_event 的投递队列交给进程。
    void raise_ctrl_event(DWORD event) noexcept
    {
        ctrl_targets_.resize(processes_.size());
        const auto count = processes_.copy_for_group(0, ctrl_targets_);
        for (std::size_t i = 0; i < count; ++i)
        {
            ctrl_events_.push_back({event, static_cast<DWORD>(ctrl_targets_[i])});
        }
    }

    template <typename Output>
    void take_ctrl_events(Output &output)
    {
        output.append_range(ctrl_events_);
        ctrl_events_.clear();
    }

    [[nodiscard]] bool take_cancel_pending() noexcept
    {
        return std::exchange(cancel_pending_, false);
    }

    void get_process_list(coreio::io_msg &message) noexcept
    {
        auto *info = coreio::try_api_in<CONSOLE_GETCONSOLEPROCESSLIST_MSG>(message);
        if (!info)
        {
            return;
        }
        const auto local = coreio::api_out_capacity<CONSOLE_GETCONSOLEPROCESSLIST_MSG>();
        const auto capacity =
            !coreio::has_out<CONSOLE_GETCONSOLEPROCESSLIST_MSG>(message)
                ? 0
                : std::min<std::size_t>(coreio::extra_out<CONSOLE_GETCONSOLEPROCESSLIST_MSG>(message), local) /
                      sizeof(std::uint32_t);
        const auto count = std::min<std::size_t>(processes_.size(), capacity);
        info->dwProcessCount = static_cast<ULONG>(count);
        auto *output = reinterpret_cast<std::uint32_t *>(coreio::api_out<CONSOLE_GETCONSOLEPROCESSLIST_MSG>(message));
        for (std::size_t i = 0; i < count; ++i)
        {
            output[i] = static_cast<std::uint32_t>(processes_.processes()[processes_.size() - 1 - i]);
        }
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
        state_.font_size = screen::coord{request->FontSize.X, request->FontSize.Y};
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
    static void alias_exe_from_message_into(const coreio::io_msg &message, std::size_t descriptor_size, bool unicode,
                                            String &exe)
    {
        exe.clear();
        const auto offset = sizeof(CONSOLE_MSG_HEADER) + descriptor_size;
        if (offset >= message.descriptor.InputSize)
        {
            return;
        }
        const auto bytes = message.descriptor.InputSize - offset;
        if (unicode)
        {
            const auto *chars = reinterpret_cast<const char16_t *>(message.body + offset);
            exe.assign(chars, bytes / sizeof(char16_t));
        }
        else
        {
            for (std::size_t i = 0; i < bytes; ++i)
            {
                exe.push_back(static_cast<unsigned char>(message.body[offset + i]));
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
        const auto unit = info->Unicode ? sizeof(char16_t) : sizeof(char);
        alias_exe_from_message_into(message, sizeof(CONSOLE_GETALIASESLENGTH_MSG), info->Unicode != FALSE, scratch1_);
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
        auto *output = coreio::api_out<CONSOLE_GETALIASES_MSG>(message);
        const auto capacity = coreio::extra_out<CONSOLE_GETALIASES_MSG>(message);
        const auto unit = info->Unicode ? sizeof(char16_t) : sizeof(char);
        alias_exe_from_message_into(message, sizeof(CONSOLE_GETALIASES_MSG), info->Unicode != FALSE, scratch1_);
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
                break;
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
        auto *output = coreio::api_out<CONSOLE_GETALIASEXES_MSG>(message);
        const auto capacity = coreio::extra_out<CONSOLE_GETALIASEXES_MSG>(message);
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
                break;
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
        const auto *data = reinterpret_cast<const char *>(request + 1);
        const auto unit = request->Unicode ? sizeof(char16_t) : sizeof(char);
        const auto exe_end = static_cast<std::size_t>(request->ExeLength) * unit;
        const auto source_end = exe_end + static_cast<std::size_t>(request->SourceLength) * unit;
        const auto target_end = source_end + static_cast<std::size_t>(request->TargetLength) * unit;
        if (exe_end > coreio::extra_in<CONSOLE_ADDALIAS_MSG>(message))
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
        const auto *data = reinterpret_cast<const char *>(request + 1);
        const auto unit = request->Unicode ? sizeof(char16_t) : sizeof(char);
        const auto source_bytes = static_cast<std::size_t>(request->SourceLength) * unit;
        const auto exe_bytes = static_cast<std::size_t>(request->ExeLength) * unit;
        if (source_bytes + exe_bytes > coreio::extra_in<CONSOLE_GETALIAS_MSG>(message))
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }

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
                const auto available = coreio::extra_out<CONSOLE_GETALIAS_MSG>(message);
                auto *output = reinterpret_cast<char *>(request + 1);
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
        auto *output = coreio::api_out<CONSOLE_GETCOMMANDHISTORY_MSG>(message);
        const auto capacity = coreio::extra_out<CONSOLE_GETCOMMANDHISTORY_MSG>(message);
        std::size_t written = 0;
        for (const auto &command : state_.command_history)
        {
            const auto code_page = state_.input_code_page;
            const auto bytes =
                info->Unicode ? (command.size() + 1) * sizeof(char16_t) : console_text_length(command, code_page) + 1;
            if (written + bytes > capacity)
            {
                break;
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
        info->hwnd = reinterpret_cast<HWND>(window_handle_);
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
        info->ScreenBufferDimensions = COORD{static_cast<SHORT>(buffer_.width()), static_cast<SHORT>(buffer_.height())};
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
        info->FontSize = COORD{static_cast<SHORT>(state_.font_size.x), static_cast<SHORT>(state_.font_size.y)};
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
        info->FontSize = COORD{static_cast<SHORT>(state_.font_size.x), static_cast<SHORT>(state_.font_size.y)};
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
            info->SelectionInfo.dwSelectionAnchor =
                COORD{static_cast<SHORT>(selection.anchor_x), static_cast<SHORT>(selection.anchor_y)};
            const auto left = std::min(selection.anchor_x, selection.caret_x);
            const auto top = std::min(selection.anchor_y, selection.caret_y);
            const auto right = std::max(selection.anchor_x, selection.caret_x);
            const auto bottom = std::max(selection.anchor_y, selection.caret_y);
            info->SelectionInfo.srSelection = SMALL_RECT{static_cast<SHORT>(left), static_cast<SHORT>(top),
                                                         static_cast<SHORT>(right), static_cast<SHORT>(bottom)};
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
        const auto local = coreio::api_out_capacity<CONSOLE_GETTITLE_MSG>();
        if (!coreio::has_out<CONSOLE_GETTITLE_MSG>(message))
        {
            request->TitleLength = 0;
            coreio::prepare_completion<CONSOLE_GETTITLE_MSG>(message, 0);
            return;
        }
        const auto capacity = std::min<std::size_t>(coreio::extra_out<CONSOLE_GETTITLE_MSG>(message), local);
        const auto &title = request->Original ? state_.original_title : state_.title;
        auto *output = coreio::api_out<CONSOLE_GETTITLE_MSG>(message);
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
        coreio::prepare_completion(message, 0, sizeof(CONSOLE_GETTITLE_MSG) + written, coreio::api_body(message),
                                   sizeof(CONSOLE_GETTITLE_MSG) + written);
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
        state_.title_changed = true;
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
        ctrl_targets_.resize(processes_.size());
        const auto count = processes_.copy_for_group(request->ProcessGroupId, ctrl_targets_);
        for (std::size_t i = 0; i < count; ++i)
        {
            ctrl_events_.push_back({static_cast<DWORD>(request->CtrlEvent), static_cast<DWORD>(ctrl_targets_[i])});
        }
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
        if (info->CodePage == 0)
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
        state_.resize(static_cast<std::size_t>(request->Size.X), static_cast<std::size_t>(request->Size.Y));
        buffer_.resize(static_cast<std::size_t>(request->Size.X), static_cast<std::size_t>(request->Size.Y),
                       state_.default_style);
        queue_window_buffer_size_event();
        state_.viewport_changed = true;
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
        const auto local = coreio::api_out_capacity<CONSOLE_READCONSOLEOUTPUTSTRING_MSG>();
        if (coreio::require_out<CONSOLE_READCONSOLEOUTPUTSTRING_MSG>(message))
        {
            return;
        }
        const auto capacity =
            std::min<std::size_t>(coreio::extra_out<CONSOLE_READCONSOLEOUTPUTSTRING_MSG>(message), local);
        auto *data = coreio::api_out<CONSOLE_READCONSOLEOUTPUTSTRING_MSG>(message);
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
        const auto *data =
            reinterpret_cast<const std::byte *>(coreio::api_out<CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG>(message));
        const auto data_size = coreio::extra_in<CONSOLE_WRITECONSOLEOUTPUTSTRING_MSG>(message);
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

        std::size_t remaining = request->Length;
        auto x = static_cast<std::size_t>(request->WriteCoord.X);
        auto y = static_cast<std::size_t>(request->WriteCoord.Y);
        const auto width = buffer_.width();
        while (remaining != 0 && y < buffer_.height() && x < width)
        {
            const auto count = std::min(remaining, width - x);
            const screen::rect area{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y),
                                    static_cast<std::int32_t>(x + count - 1), static_cast<std::int32_t>(y)};
            if (request->ElementType == CONSOLE_ATTRIBUTE)
            {
                buffer_.fill_attrs(area, request->Element);
            }
            else
            {
                buffer_.fill_chars(area, fill);
            }
            remaining -= count;
            x = 0;
            ++y;
        }

        if (request->ElementType != CONSOLE_ATTRIBUTE && request->WriteCoord.X == 0 && request->WriteCoord.Y == 0 &&
            fill == u' ' && request->Length >= width * buffer_.height())
        {
            buffer_.clear_history();
            state_.scrollback_cleared = true;
        }

        coreio::prepare_completion(message, 0, request->Length - remaining);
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
            coreio::prepare_completion<CONSOLE_READCONSOLEOUTPUT_MSG>(message, 0);
            return;
        }

        const auto local = coreio::api_out_capacity<CONSOLE_READCONSOLEOUTPUT_MSG>();
        if (coreio::require_out<CONSOLE_READCONSOLEOUTPUT_MSG>(message))
        {
            return;
        }
        const auto capacity = std::min<std::size_t>(coreio::extra_out<CONSOLE_READCONSOLEOUTPUT_MSG>(message), local);
        const auto width = static_cast<int>(region.Right) - static_cast<int>(region.Left) + 1;
        const auto height = static_cast<int>(region.Bottom) - static_cast<int>(region.Top) + 1;
        const auto required =
            static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * sizeof(interop::win32::char_info);
        if (width <= 0 || height <= 0 || required > capacity)
        {
            request->CharRegion = SMALL_RECT{0, 0, 0, 0};
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }

        auto *out =
            reinterpret_cast<interop::win32::char_info *>(coreio::api_out<CONSOLE_READCONSOLEOUTPUT_MSG>(message));
        std::memset(out, 0, required);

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
            coreio::prepare_completion(message, 0, required, coreio::api_body(message),
                                       sizeof(CONSOLE_READCONSOLEOUTPUT_MSG) + required);
            return;
        }

        const auto code_page = state_.output_code_page;
        for (auto y = clipped.Top; y <= clipped.Bottom; ++y)
        {
            auto *row = out + static_cast<std::size_t>(y - region.Top) * static_cast<std::size_t>(width) +
                        static_cast<std::size_t>(clipped.Left - region.Left);
            (void)buffer_.read_char_info_abi(
                screen::rect{clipped.Left, y, clipped.Right, y},
                std::span<interop::win32::char_info>{row, static_cast<std::size_t>(clipped.Right - clipped.Left + 1)});
            if (!request->Unicode)
            {
                for (auto x = clipped.Left; x <= clipped.Right; ++x)
                {
                    auto &target = row[x - clipped.Left];
                    char mb = ' ';
                    (void)::WideCharToMultiByte(code_page, 0,
                                                reinterpret_cast<const wchar_t *>(&target.char_data.unicode_char), 1,
                                                &mb, 1, nullptr, nullptr);
                    target.char_data.ascii_char = mb;
                }
            }
        }

        request->CharRegion = clipped;
        coreio::prepare_completion(message, 0, required, coreio::api_body(message),
                                   sizeof(CONSOLE_READCONSOLEOUTPUT_MSG) + required);
        return;
    }

    void write_console_output(coreio::io_msg &message) noexcept
    {
        auto *request = coreio::try_api_in<CONSOLE_WRITECONSOLEOUTPUT_MSG>(message);
        if (!request)
        {
            return;
        }
        if (request->CharRegion.Left < 0 || request->CharRegion.Top < 0 ||
            request->CharRegion.Right < request->CharRegion.Left ||
            request->CharRegion.Bottom < request->CharRegion.Top)
        {
            coreio::prepare_completion(message, coreio::error::status_invalid_parameter);
            return;
        }
        const auto width = static_cast<std::size_t>(request->CharRegion.Right - request->CharRegion.Left + 1);
        const auto height = static_cast<std::size_t>(request->CharRegion.Bottom - request->CharRegion.Top + 1);
        const auto count = width * height;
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
        const screen::rect area{request->CharRegion.Left, request->CharRegion.Top, request->CharRegion.Right,
                                request->CharRegion.Bottom};
        const auto written =
            buffer_.write_char_info_abi(area, std::span<const interop::win32::char_info>{cells, count});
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
        state_.cursor().visible = info->Visible != FALSE;
        state_.cursor_attributes_changed = true;
        state_.cursor().size = info->CursorSize;
        state_.cursor_changed = true;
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
        buffer_.set_cursor_position(static_cast<std::size_t>(position->CursorPosition.X),
                                    static_cast<std::size_t>(position->CursorPosition.Y));
        state_.cursor_changed = true;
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
        info->Size = COORD{static_cast<SHORT>(size.x), static_cast<SHORT>(size.y)};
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
        info->Size = COORD{static_cast<SHORT>(size.x), static_cast<SHORT>(size.y)};
        info->CursorPosition = COORD{static_cast<SHORT>(cursor.x), static_cast<SHORT>(cursor.y)};
        info->ScrollPosition = COORD{static_cast<SHORT>(origin.x), static_cast<SHORT>(origin.y)};
        info->Attributes = state_.default_attributes;
        info->CurrentWindowSize = COORD{static_cast<SHORT>(window.x), static_cast<SHORT>(window.y)};
        // headless 下最大窗口尺寸等于 buffer 尺寸，直接复用 Size。
        info->MaximumWindowSize = info->Size;
        info->PopupAttributes = state_.popup_attributes;
        LOG2("screen_info size=%dx%d window=%dx%d origin=%d,%d cursor=%d,%d", info->Size.X, info->Size.Y,
             info->CurrentWindowSize.X, info->CurrentWindowSize.Y, info->ScrollPosition.X, info->ScrollPosition.Y,
             info->CursorPosition.X, info->CursorPosition.Y);
        info->FullscreenSupported = FALSE;
        const auto color_count = state_.color_table.size();
        for (std::size_t i = 0; i < color_count; ++i)
        {
            info->ColorTable[i] = state_.color_table[i];
        }

        coreio::prepare_completion<CONSOLE_SCREENBUFFERINFO_MSG>(message, 0);
        return;
    }

    [[nodiscard]] std::size_t read_cells(screen::rect area, std::span<interop::win32::char_info> output) noexcept
    {
        return buffer_.read_char_info_abi(area, output);
    }

    // 把 WriteConsole 的文本按 VT 解释进 screen/state。终端查询的回应写回输入队列，
    // 与原先 ingress 的输出方向实现一致。
    std::size_t parse_output_text(std::u16string_view input) noexcept
    {
        LOG2("parse_output_text attrs=%04x style=%u len=%zu", state_.default_attributes,
             static_cast<unsigned>(state_.default_style), input.size());
        const auto size = input.size();
        auto remaining = input;
        while (!remaining.empty())
        {
            const auto result = vt_parser_.parse(remaining);
            remaining.remove_prefix(result.consumed);
            if (result.id == vtparser::vt_message_id::continue_)
            {
                break;
            }
            if (append_terminal_response(result))
            {
                vt_parser_.reset();
                continue;
            }
            if ((result.id == vtparser::vt_message_id::apc_sequence ||
                 result.id == vtparser::vt_message_id::dcs_sequence) &&
                vt_applier_.apply_image(result.raw_sequence, buffer_, state_))
            {
                vt_parser_.reset();
                continue;
            }
            (void)vtstate::apply(result.id, result.message, buffer_, state_, vt_applier_);
            vt_parser_.reset();
        }
        return size;
    }

    // 终端查询（如 CPR）的回应必须回到输入队列，供客户端 ReadConsoleInput 读到。
    [[nodiscard]] bool append_terminal_response(const vtparser::vt_parse_result &result)
    {
        consoleinput::input_event event{};
        event.reset(consoleinput::input_event_type::text);
        if (!vtstate::append_terminal_response(result.id, state_, buffer_, event.text()))
        {
            return false;
        }
        const auto size = event.text().size();
        input_.push(std::move(event));
        LOG2("terminal response id=%d size=%zu", static_cast<int>(result.id), size);
        return true;
    }

    std::size_t write_console_text(std::u16string_view text) noexcept
    {
        // ENABLE_VIRTUAL_TERMINAL_PROCESSING: 输出文本带转义序列，由 api 自己的
        // 解析器解释，不经过上层模块。
        if ((state_.output_mode & 0x0004) != 0)
        {
            return parse_output_text(text);
        }
        screen::coord cursor{static_cast<std::int32_t>(buffer_.cursor_x()),
                             static_cast<std::int32_t>(buffer_.cursor_y())};
        const auto text_size = text.size();
        std::size_t written = 0;
        std::size_t offset = 0;
        while (offset < text_size)
        {
            auto segment_end = offset;
            while (segment_end < text_size && text[segment_end] != u'\r' && text[segment_end] != u'\n')
            {
                ++segment_end;
            }
            if (segment_end > offset)
            {
                const auto result = buffer_.write_text_row_for(
                    state_.measurement, state_.ambiguous_is_wide, cursor, text.substr(offset, segment_end - offset), {},
                    state_.default_style, (state_.output_mode & 0x0001) != 0, state_.default_hyperlink);
                written += result.consumed;
                if (cursor.x >= static_cast<std::int32_t>(buffer_.width()))
                {
                    cursor.x = 0;
                    ++cursor.y;
                }
            }
            if (segment_end >= text.size())
            {
                break;
            }
            cursor.x = 0;
            if (text[segment_end] == u'\n')
            {
                ++cursor.y;
            }
            ++segment_end;
            ++written;
            if (cursor.y >= static_cast<std::int32_t>(buffer_.height()))
            {
                const auto top = state_.scroll_top();
                const auto bottom = state_.scroll_bottom();
                buffer_.scroll_region_up(screen::rectangle{0, top, buffer_.width(), bottom - top + 1}, 1,
                                         state_.default_style);
                cursor.y = static_cast<std::int32_t>(bottom);
            }
            offset = segment_end;
        }
        buffer_.set_cursor_position(static_cast<std::size_t>(cursor.x), static_cast<std::size_t>(cursor.y));
        return written;
    }

  private:
    // 变长输入负载可能超出本地 io_msg body，交由 reader 按需用 IOCTL 取回。
    // 返回的 span 在下次读取前有效。
    template <typename ApiMsg>
    [[nodiscard]] std::span<const std::byte> read_input_payload(coreio::io_msg &message) const noexcept
    {
        static_assert(std::is_trivially_copyable_v<ApiMsg>);
        return payload_.read(message, sizeof(CONSOLE_MSG_HEADER) + sizeof(ApiMsg));
    }

    template <typename String>
    void expand_console_alias(String &line)
    {
        if (line.empty())
        {
            return;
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
            return;
        }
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
    // Draws one echo cluster at `column`, then advances it. A member instead of a
    // capturing closure so the echo loop has no closure object to materialize.
    void draw_echo_cluster(screen::coord origin, std::int32_t width, std::int32_t height, std::size_t &column,
                           std::span<const char16_t> cluster, int cluster_width) const noexcept
    {
        if (cluster_width <= 0)
        {
            return;
        }
        std::int32_t x = 0;
        std::int32_t y = 0;
        echo_position(origin, width, column, x, y);
        if (y >= 0 && y < height)
        {
            const auto cell_width = cluster_width >= 2 ? screen::cell_width::wide : screen::cell_width::narrow;
            if (cluster.size() == 1)
            {
                (void)buffer_.write_scalar(static_cast<std::size_t>(x), static_cast<std::size_t>(y), cluster[0],
                                           state_.default_style, cell_width, state_.default_hyperlink);
            }
            else
            {
                (void)buffer_.write_cluster(static_cast<std::size_t>(x), static_cast<std::size_t>(y), cluster,
                                            state_.default_style, cell_width, state_.default_hyperlink);
            }
        }
        column += static_cast<std::size_t>(std::max(cluster_width, 1));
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
        const auto echo_columns = static_cast<std::size_t>(
            std::max(screen::text_width_for(state_.measurement, text, state_.ambiguous_is_wide), 0));

        std::size_t column = 0;
        switch (state_.measurement)
        {
        case config::text_measurement::console:
            for (const auto cluster : screen::grapheme_range<config::text_measurement::console>{text})
                draw_echo_cluster(
                    origin, width, height, column, cluster.text,
                    screen::console_glyph_width(std::u16string_view{cluster.text.data(), cluster.text.size()}));
            break;
        case config::text_measurement::graphemes:
            if (state_.ambiguous_is_wide)
            {
                for (const auto cluster : screen::grapheme_range<config::text_measurement::graphemes, true>{text})
                    draw_echo_cluster(origin, width, height, column, cluster.text, cluster.width);
            }
            else
            {
                for (const auto cluster : screen::grapheme_range<config::text_measurement::graphemes, false>{text})
                    draw_echo_cluster(origin, width, height, column, cluster.text, cluster.width);
            }
            break;
        case config::text_measurement::wcswidth:
            if (state_.ambiguous_is_wide)
            {
                for (const auto cluster : screen::grapheme_range<config::text_measurement::wcswidth, true>{text})
                    draw_echo_cluster(
                        origin, width, height, column, cluster.text,
                        screen::wcswidth_glyph_width(std::u16string_view{cluster.text.data(), cluster.text.size()},
                                                     state_.ambiguous_is_wide));
            }
            else
            {
                for (const auto cluster : screen::grapheme_range<config::text_measurement::wcswidth, false>{text})
                    draw_echo_cluster(
                        origin, width, height, column, cluster.text,
                        screen::wcswidth_glyph_width(std::u16string_view{cluster.text.data(), cluster.text.size()},
                                                     state_.ambiguous_is_wide));
            }
            break;
        }
        const auto clear_from = std::max(column, echo_columns);
        for (std::size_t i = clear_from; i < echo_length; ++i)
        {
            std::int32_t x = 0;
            std::int32_t y = 0;
            echo_position(origin, width, i, x, y);
            if (y >= 0 && y < height)
            {
                (void)buffer_.write_scalar(static_cast<std::size_t>(x), static_cast<std::size_t>(y), u' ',
                                           state_.default_style, screen::cell_width::narrow, state_.default_hyperlink);
            }
        }
        echo_length = std::max(column, echo_columns);

        const auto cursor_units = std::min(cursor, text.size());
        const auto cursor_column = static_cast<std::size_t>(std::max(
            screen::text_width_for(state_.measurement, text.substr(0, cursor_units), state_.ambiguous_is_wide), 0));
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
        const screen::rect segment{static_cast<std::int32_t>(x), static_cast<std::int32_t>(y),
                                   static_cast<std::int32_t>(x + width - 1), static_cast<std::int32_t>(y)};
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
    screen::screen_buffer &buffer_;
    console::console_state &state_;
    consoleinput::input_queue &input_;
    std::uintptr_t input_object_{};
    std::size_t last_window_width_{};
    std::size_t last_window_height_{};
    std::uintptr_t input_handle_{};
    std::uintptr_t output_handle_{};
    std::uintptr_t output_object_{};
    std::uintptr_t alternate_object_{};
    // 输出方向的 VT 解析器。输入方向在 console_kernel_ingress 里另有自己的一份，
    // 两者不共享状态（iomodel.md §12）。
    utility::raw_u16buffer vt_raw_;
    vtparser::vt_parser vt_parser_{vt_raw_};
    vtstate::state_applier vt_applier_{state_.measurement, state_.ambiguous_is_wide};
    std::uintptr_t window_handle_{};
    coreio::process_registry &processes_;
    coreio::input_payload_reader &payload_;
    utility::raw_byte_vector<std::u16string_view> alias_exes_seen_;
    utility::raw_byte_vector<std::int32_t> ctrl_targets_;
    // Large enough for one complete terminal reply (for example an OSC 4
    // palette response) expanded into key down/up records.
    std::array<consoleinput::input_event, 256> read_events_;
    // 解码/编码用的临时缓冲。编号表示它们可以同时存活：AddConsoleAlias
    // 需要 source/target/executable 三份并存，GetConsoleAlias 需要两份并存，
    // 其余接口只用到一份。复用前必须确认不再需要上一份的内容。
    utility::raw_u16string scratch1_;
    utility::raw_u16string scratch2_;
    utility::raw_u16string scratch3_;
    utility::raw_byte_vector<char> ansi_buffer_;
    std::vector<consoleinput::input_event> prepend_buffer_;
    consoleinput::line_editor cooked_editor_;
    screen::coord cooked_origin_{};
    std::size_t cooked_echo_length_{};
    bool cooked_active_{};
    pending_read_kind pending_read_kind_{};
    bool cancel_pending_{};
    utility::raw_byte_vector<std::pair<DWORD, DWORD>> ctrl_events_;
};

} // namespace corehost::consoleapi
