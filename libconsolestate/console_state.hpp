#pragma once

#include "libscreen/cell.hpp"
#include "libscreen/whitespace.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libinterop/text_geometry.hpp"
#include "libinterop/virtual_geometry.hpp"
#include "deque.hpp"
#include "utility/raw_buffer.hpp"
#include "utility/numeric.hpp"
#include "libconfig/config.hpp"
#include "libinterop/win32_types.hpp"
#include "output_state.hpp"
#include "private_mode.hpp"
#include "terminal_colors.hpp"
#include "terminal_metrics.hpp"
#include "libscreen/screen_buffer.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace corehost::console
{

// The default console code page is UTF-8 when the build opts into it,
// otherwise the system OEM code page.
[[nodiscard]] inline std::uint32_t initial_console_code_page()
{
#ifdef COREHOST_DEFAULT_UTF8
    return CP_UTF8;
#elif defined(COREHOST_RUN_AS_UTF8)
    wchar_t buffer[6]{};
    DWORD size = sizeof(buffer);
    const auto result = ::RegGetValueW(HKEY_LOCAL_MACHINE, L"SYSTEM\\CurrentControlSet\\Control\\Nls\\CodePage",
                                       L"OEMCP", RRF_RT_REG_SZ, nullptr, buffer, &size);
    if (result != ERROR_SUCCESS || size < 2 || size > sizeof(buffer))
    {
        return CP_UTF8;
    }
    char narrow[6]{};
    const auto length = size / sizeof(wchar_t) - 1;
    for (std::size_t index = 0; index < length; ++index)
    {
        if (buffer[index] > 0xFF)
        {
            return CP_UTF8;
        }
        narrow[index] = static_cast<char>(buffer[index]);
    }
    const auto code_page = corehost::utility::parse_integer<UINT>(std::string_view{narrow, length});
    return code_page.value_or(CP_UTF8);
#else
    return ::GetOEMCP();
#endif
}

struct cursor_state
{
    std::uint32_t size{25};
    // 光标形状与 profile 共用同一枚举（libconfig），避免两套枚举互相映射。
    config::cursor_style style{config::cursor_style::beam};
    bool visible{true};
    bool blinking{true};
    // DECSCUSR 0 表示“恢复终端 profile 的默认光标”，不能折叠成 block/bar。
    bool default_shape{};

    friend bool operator==(const cursor_state &, const cursor_state &) noexcept = default;
};

static_assert(sizeof(cursor_state) == 8);

class tab_stop_table
{
  public:
    void assign(interop::column_count columns, bool value);
    void resize(interop::column_count columns, bool value);
    [[nodiscard]] interop::column_count size() const noexcept;
    [[nodiscard]] bool operator[](interop::column_count column) const noexcept;
    void set(interop::column_count column, bool value) noexcept;
    void clear() noexcept;

  private:
    utility::raw_byte_vector<std::uint8_t> values_;
};

enum class selection_mode : std::uint8_t
{
    block = 0,
    line = 1,
    text = 2,
};

enum class charset_kind : std::uint8_t
{
    ascii = 0,
    dec_line_drawing = 1,
};

struct selection_range
{
    bool active{};
    selection_mode mode{selection_mode::block};
    interop::column_count anchor_x{};
    interop::virtual_row_index anchor_y{};
    interop::column_count caret_x{};
    interop::virtual_row_index caret_y{};

    [[nodiscard]] bool contains(interop::column_count x, interop::virtual_row_index y) const noexcept;

    friend bool operator==(const selection_range &, const selection_range &) noexcept = default;
};

static_assert(sizeof(selection_range) == 16);

// Console-level state shared by VT and Console API paths. This deliberately
// remains separate from page/cell storage: cursor, tabs, margins, selection and
// search matches are screen state, not persistent cell content.
class console_state
{
  public:
    static constexpr std::uint32_t default_output_mode =
        interop::win32::enable_processed_output | interop::win32::enable_wrap_at_eol_output;
    static constexpr std::uint32_t terminal_output_mode =
        default_output_mode | interop::win32::enable_virtual_terminal_processing;

    console_state(interop::column_count width, interop::row_count height,
                  std::uint32_t initial_output_mode = default_output_mode);

    void resize(interop::column_count width, interop::row_count height);

    [[nodiscard]] cursor_state &cursor() noexcept
    {
        return cursor_;
    }

    [[nodiscard]] const cursor_state &cursor() const noexcept
    {
        return cursor_;
    }

    void initialize_terminal_colors(const terminal_colors &defaults) noexcept
    {
        default_colors = defaults;
        colors = defaults;
        color_overrides = 0;
    }

    // Theme changes update only entries that OSC/Console API did not override.
    void apply_terminal_theme(const terminal_colors &defaults) noexcept
    {
        default_colors = defaults;
        for (std::size_t index = 0; index < colors.indexed.size(); ++index)
        {
            const auto bit = std::uint32_t{1} << index;
            if ((color_overrides & bit) == 0)
            {
                colors.indexed[index] = defaults.indexed[index];
            }
        }
        if ((color_overrides & foreground_override) == 0)
        {
            colors.foreground = defaults.foreground;
        }
        if ((color_overrides & background_override) == 0)
        {
            colors.background = defaults.background;
        }
        if ((color_overrides & cursor_override) == 0)
        {
            colors.cursor = defaults.cursor;
        }
    }

    void set_terminal_palette_entry(std::size_t index, std::uint32_t value) noexcept
    {
        if (index >= colors.indexed.size())
        {
            return;
        }
        colors.indexed[index] = value;
        color_overrides |= std::uint32_t{1} << index;
    }

    void set_terminal_foreground(std::uint32_t value) noexcept
    {
        colors.foreground = value;
        color_overrides |= foreground_override;
    }

    void set_terminal_background(std::uint32_t value) noexcept
    {
        colors.background = value;
        color_overrides |= background_override;
    }

    void set_terminal_cursor(std::uint32_t value) noexcept
    {
        colors.cursor = value;
        color_overrides |= cursor_override;
    }

    void set_terminal_metrics(const terminal_metrics &value) noexcept
    {
        metrics = value;
    }

    void set_terminal_identity(std::u16string_view name, std::u16string_view program,
                               std::u16string_view program_version)
    {
        terminal_name.assign(name);
        terminal_program.assign(program);
        terminal_program_version.assign(program_version);
    }

    void reset_terminal_palette() noexcept
    {
        colors.indexed = default_colors.indexed;
        color_overrides &= ~std::uint32_t{0xFFFF};
    }

    void reset_terminal_palette_entry(std::size_t index) noexcept
    {
        if (index >= colors.indexed.size())
        {
            return;
        }
        colors.indexed[index] = default_colors.indexed[index];
        color_overrides &= ~(std::uint32_t{1} << index);
    }

    void reset_terminal_foreground() noexcept
    {
        colors.foreground = default_colors.foreground;
        color_overrides &= ~foreground_override;
    }

    void reset_terminal_background() noexcept
    {
        colors.background = default_colors.background;
        color_overrides &= ~background_override;
    }

    void reset_terminal_cursor() noexcept
    {
        colors.cursor = default_colors.cursor;
        color_overrides &= ~cursor_override;
    }

    // DECSC/DECRC 需要同时保存光标位置与外观；位置由 screen_buffer 持有，
    // 因此调用方把屏幕一起传进来。
    void save_cursor(screen::screen_buffer &screen) noexcept;
    [[nodiscard]] bool restore_cursor(screen::screen_buffer &screen) noexcept;
    void save_alt_cursor(screen::screen_buffer &screen) noexcept;
    [[nodiscard]] bool restore_alt_cursor(screen::screen_buffer &screen) noexcept;

    bool insert_mode{false};
    bool dec_line_drawing_mode{false};
    screen::cell_style default_style{screen::default_cell_style};
    screen::cell_style plain_style{screen::default_cell_style};
    screen::cell_hyperlink default_hyperlink{screen::no_cell_hyperlink};
    // Last printed Unicode scalar for REP (CSI Ps b).
    char32_t previous_character{};
    bool has_previous_character{};
    std::uint16_t default_attributes{0x07};
    std::uint16_t popup_attributes{0x07};

    // Console-mode state kept platform-neutral; libinterop converts to WORD/DWORD.
    std::uint32_t input_mode{};
    std::uint32_t output_mode{default_output_mode};
    std::uint32_t input_private_mode{};
    std::uint32_t input_code_page{};
    std::uint16_t language_id{0x0409};
    std::uint32_t history_buffer_size{50};
    std::uint32_t history_buffers{4};
    std::uint32_t history_flags{};
    struct alias_entry
    {
        utility::raw_u16string source;
        utility::raw_u16string target;
        utility::raw_u16string executable;
    };
    std::vector<alias_entry> aliases;
    bizwen::deque<utility::raw_u16string> command_history;
    std::size_t history_browse_index{no_history_selection};
    utility::raw_u16string history_saved_input;
    std::size_t command_history_limit{50};
    std::uint32_t display_mode{};
    bool line_drawing_charset{};
    bool character_protected{};
    std::array<charset_kind, 4> charset_banks{charset_kind::ascii, charset_kind::ascii, charset_kind::ascii,
                                              charset_kind::ascii};
    std::uint8_t gl_charset{};
    static constexpr std::uint8_t kitty_flag_disambiguate = 1u;
    static constexpr std::size_t kitty_stack_capacity = 8;
    std::array<std::uint8_t, kitty_stack_capacity> kitty_stack{};
    std::uint8_t kitty_stack_length{};
    // 输出侧一次性增量（光标/标题/历史/私有模式…），由当前载体一帧一次取走。
    output_state output;
    bool has_read_input{};
    // 最近一次上报给客户端的窗口尺寸；用于抑制重复的 window-buffer-size 事件。
    interop::cell_extent last_window_size{};

    bool echo_line_feed{};
    std::uint32_t output_code_page{};
    std::uint32_t font_index{};
    interop::font_extent font_size{8, 12};
    terminal_metrics metrics{};
    std::uint32_t font_family{};
    std::uint32_t font_weight{400};
    utility::raw_u16string face_name{u"Consolas"};
    terminal_colors colors{default_terminal_colors()};
    terminal_colors default_colors{colors};
    // Bits 0..15 are indexed colors; 16/17/18 are foreground/background/cursor.
    std::uint32_t color_overrides{};
    static constexpr std::uint32_t foreground_override = 1u << 16;
    static constexpr std::uint32_t background_override = 1u << 17;
    static constexpr std::uint32_t cursor_override = 1u << 18;
    std::uint64_t bell_count{};
    utility::raw_u16string title;
    utility::raw_u16string original_title;
    utility::raw_u16string cwd;
    utility::raw_u16string clipboard_text;
    utility::raw_u16string notification_title;
    utility::raw_u16string notification_body;
    std::u16string terminal_name{u"corehost"};
    std::u16string terminal_program{u"corehost"};
    std::u16string terminal_program_version{};
    bool window_visible{true};
    utility::raw_u16string selected_text_scratch_;
    utility::raw_u16string selected_text_line_;
    config::text_measurement measurement{config::text_measurement::console};
    bool ambiguous_is_wide{false};
    // sixel 图像 id 的分配计数器（S）；两个 applier 共用同一个，避免 id 冲突。
    std::uint32_t next_sixel_image_id{1};

    struct saved_cursor_state
    {
        screen::cell_style style{screen::default_cell_style};
        bool valid{};
    };

    saved_cursor_state saved_cursor;
    saved_cursor_state alt_saved_cursor;

    [[nodiscard]] interop::row_count scroll_top() const noexcept
    {
        return scroll_top_;
    }

    [[nodiscard]] interop::row_count scroll_bottom() const noexcept
    {
        return scroll_bottom_;
    }

    [[nodiscard]] interop::column_count scroll_left() const noexcept
    {
        return scroll_left_;
    }

    [[nodiscard]] interop::column_count scroll_right() const noexcept
    {
        return scroll_right_;
    }

    [[nodiscard]] bool in_horizontal_margins(interop::column_count x) const noexcept
    {
        return x >= scroll_left_ && x <= scroll_right_;
    }

    // 尺寸来自 screen_buffer，这里只在设置滚动区时按需传入。
    void set_scroll_region(interop::row_count top, interop::row_count bottom, interop::row_count height);
    void reset_scroll_region(interop::row_count height) noexcept;
    void set_horizontal_margins(interop::column_count left, interop::column_count right) noexcept;
    void reset_horizontal_margins(interop::column_count width) noexcept;
    [[nodiscard]] bool in_scroll_region(interop::row_count y) const noexcept;

    [[nodiscard]] tab_stop_table &tabs() noexcept
    {
        return tabs_;
    }

    [[nodiscard]] const tab_stop_table &tabs() const noexcept
    {
        return tabs_;
    }

    void reset_tab_stops(interop::column_count width);
    [[nodiscard]] interop::column_count next_tab_stop(interop::column_count column) const noexcept;
    [[nodiscard]] interop::column_count previous_tab_stop(interop::column_count column) const noexcept;

    [[nodiscard]] const selection_range &selection() const noexcept
    {
        return selection_;
    }

    void set_selection(interop::column_count anchor_x, interop::virtual_row_index anchor_y,
                       interop::column_count caret_x, interop::virtual_row_index caret_y, interop::column_count width,
                       interop::row_count height) noexcept;
    void set_selection(interop::column_count anchor_x, interop::virtual_row_index anchor_y,
                       interop::column_count caret_x, interop::virtual_row_index caret_y, interop::column_count width,
                       interop::row_count height, console::selection_mode mode) noexcept;
    template <typename String>
    void selected_text_into(const screen::screen_buffer &buffer, String &result);
    void set_keypad_application(bool value) noexcept
    {
        (void)set_private_mode(private_mode::keypad_application, value);
    }

    [[nodiscard]] bool mouse_tracking() const noexcept
    {
        return private_modes_.mouse_tracking();
    }

    [[nodiscard]] mouse_tracking_mode tracking_mode() const noexcept
    {
        return private_modes_.tracking();
    }

    [[nodiscard]] mouse_encoding_mode mouse_encoding() const noexcept
    {
        return private_modes_.encoding();
    }

    [[nodiscard]] std::uint32_t mouse_tracking_generation() const noexcept
    {
        return private_modes_.tracking_generation();
    }

    [[nodiscard]] bool processed_input() const noexcept
    {
        return (input_mode & interop::win32::enable_processed_input) != 0;
    }

    [[nodiscard]] bool line_input() const noexcept
    {
        return (input_mode & interop::win32::enable_line_input) != 0;
    }

    [[nodiscard]] bool echo_input() const noexcept
    {
        return (input_mode & interop::win32::enable_echo_input) != 0;
    }

    [[nodiscard]] bool window_input() const noexcept
    {
        return (input_mode & interop::win32::enable_window_input) != 0;
    }

    [[nodiscard]] bool mouse_input() const noexcept
    {
        return (input_mode & interop::win32::enable_mouse_input) != 0;
    }

    [[nodiscard]] bool virtual_terminal_input() const noexcept
    {
        return (input_mode & interop::win32::enable_virtual_terminal_input) != 0;
    }

    [[nodiscard]] bool input_insert_mode() const noexcept
    {
        return ((input_mode | input_private_mode) & interop::win32::enable_insert_mode) != 0;
    }

    [[nodiscard]] bool quick_edit_mode() const noexcept
    {
        return ((input_mode | input_private_mode) & interop::win32::enable_quick_edit_mode) != 0;
    }

    [[nodiscard]] bool input_auto_position_mode() const noexcept
    {
        return ((input_mode | input_private_mode) & interop::win32::enable_auto_position) != 0;
    }

    [[nodiscard]] bool processed_output() const noexcept
    {
        return (output_mode & interop::win32::enable_processed_output) != 0;
    }

    [[nodiscard]] bool auto_wrap() const noexcept
    {
        return (output_mode & interop::win32::enable_wrap_at_eol_output) != 0;
    }

    [[nodiscard]] bool virtual_terminal_processing() const noexcept
    {
        return (output_mode & interop::win32::enable_virtual_terminal_processing) != 0;
    }

    [[nodiscard]] bool disable_newline_auto_return() const noexcept
    {
        return (output_mode & interop::win32::disable_newline_auto_return) != 0;
    }

    [[nodiscard]] bool line_feed_new_line() const noexcept
    {
        return !disable_newline_auto_return();
    }

    void set_line_feed_new_line(bool enabled) noexcept
    {
        if (enabled)
        {
            output_mode &= ~interop::win32::disable_newline_auto_return;
        }
        else
        {
            output_mode |= interop::win32::disable_newline_auto_return;
        }
    }

    void designate_charset(std::uint8_t slot, charset_kind kind) noexcept
    {
        assert(slot < charset_banks.size());
        charset_banks[slot] = kind;
        if (slot == gl_charset)
        {
            line_drawing_charset = kind == charset_kind::dec_line_drawing;
        }
    }

    void set_gl_charset(std::uint8_t slot) noexcept
    {
        assert(slot < charset_banks.size());
        gl_charset = slot;
        line_drawing_charset = charset_banks[slot] == charset_kind::dec_line_drawing;
    }

    void reset_charsets() noexcept
    {
        charset_banks.fill(charset_kind::ascii);
        gl_charset = 0;
        line_drawing_charset = false;
    }

    void reset_g0_charset() noexcept
    {
        charset_banks[0] = charset_kind::ascii;
        if (gl_charset == 0)
        {
            line_drawing_charset = false;
        }
    }

    [[nodiscard]] std::uint8_t kitty_keyboard_flags() const noexcept
    {
        return kitty_stack_length == 0 ? std::uint8_t{} : kitty_stack[kitty_stack_length - 1];
    }

    void set_kitty_keyboard_flags(std::uint16_t flags, std::uint16_t mode) noexcept
    {
        const auto supported = static_cast<std::uint8_t>(flags & kitty_flag_disambiguate);
        if (kitty_stack_length == 0)
        {
            kitty_stack[0] = 0;
            kitty_stack_length = 1;
        }
        auto &current = kitty_stack[kitty_stack_length - 1];
        switch (mode)
        {
        case 1:
            current = supported;
            break;
        case 2:
            current = static_cast<std::uint8_t>(current | supported);
            break;
        case 3:
            current = static_cast<std::uint8_t>(current & ~supported);
            break;
        default:
            break;
        }
    }

    void push_kitty_keyboard_flags(std::uint16_t flags) noexcept
    {
        const auto supported = static_cast<std::uint8_t>(flags & kitty_flag_disambiguate);
        assert(kitty_stack_length <= kitty_stack.size());
        if (kitty_stack_length == kitty_stack.size())
        {
            std::copy(kitty_stack.begin() + 1, kitty_stack.end(), kitty_stack.begin());
            --kitty_stack_length;
        }
        kitty_stack[kitty_stack_length++] = supported;
    }

    void pop_kitty_keyboard_flags(std::uint16_t count) noexcept
    {
        const auto removed = std::min<std::size_t>(count, kitty_stack_length);
        kitty_stack_length = static_cast<std::uint8_t>(kitty_stack_length - removed);
    }

    void reset_kitty_keyboard() noexcept
    {
        kitty_stack_length = 0;
    }

    [[nodiscard]] bool private_mode_enabled(private_mode mode) const noexcept
    {
        switch (mode)
        {
        case private_mode::auto_wrap:
            return auto_wrap();
        case private_mode::cursor_blinking:
            return cursor_.blinking;
        case private_mode::cursor_visible:
            return cursor_.visible;
        case private_mode::alternate_screen_no_save:
        case private_mode::alternate_screen_clear:
        case private_mode::save_cursor:
        case private_mode::alternate_screen:
            assert(false);
            return false;
        case private_mode::text_measurement:
            assert(false);
            return false;
        case private_mode::invalid:
            assert(false);
            return false;
        default:
            return private_modes_.test(mode);
        }
    }

    [[nodiscard]] bool private_mode_enabled(std::uint16_t number) const noexcept
    {
        const auto mode = private_mode_from_number(number);
        return mode != private_mode::invalid && private_mode_enabled(mode);
    }

    // Returns true when the stored value changed.
    bool set_private_mode(private_mode mode, bool enabled) noexcept
    {
        switch (mode)
        {
        case private_mode::auto_wrap: {
            const auto mask = interop::win32::enable_wrap_at_eol_output;
            const auto previous = (output_mode & mask) != 0;
            if (previous == enabled)
            {
                return false;
            }
            if (enabled)
            {
                output_mode |= mask;
            }
            else
            {
                output_mode &= ~mask;
            }
            return true;
        }
        case private_mode::cursor_blinking:
            if (cursor_.blinking == enabled)
            {
                return false;
            }
            cursor_.blinking = enabled;
            return true;
        case private_mode::cursor_visible:
            if (cursor_.visible == enabled)
            {
                return false;
            }
            cursor_.visible = enabled;
            return true;
        case private_mode::alternate_screen_no_save:
        case private_mode::alternate_screen_clear:
        case private_mode::save_cursor:
        case private_mode::alternate_screen:
        case private_mode::text_measurement:
            return false;
        case private_mode::ansi:
            // DECANM always soft-resets the G0 charset selection, even when
            // ANSI/VT52 mode itself does not change.
            reset_g0_charset();
            return private_modes_.set(mode, enabled);
        case private_mode::invalid:
            return false;
        default:
            if (!private_modes_.set(mode, enabled))
            {
                return false;
            }
            return true;
        }
    }

    void set_private_mode(std::uint16_t number, bool enabled) noexcept
    {
        const auto mode = private_mode_from_number(number);
        if (mode == private_mode::invalid)
        {
            return;
        }
        (void)set_private_mode(mode, enabled);
    }

    void reset_private_modes(bool ris) noexcept
    {
        for (const auto &definition : private_mode_definitions)
        {
            if (definition.query != private_mode_query_kind::temporary)
            {
                continue;
            }
            const auto reset = ris ? definition.reset_on_ris : definition.reset_on_decstr;
            if (!reset)
            {
                continue;
            }
            (void)set_private_mode(definition.mode, definition.initial);
        }
    }

    static constexpr std::size_t no_history_selection = static_cast<std::size_t>(-1);
    void add_command(std::u16string_view command);
    void reset_history_browse() noexcept
    {
        history_browse_index = no_history_selection;
        history_saved_input.clear();
    }

    void break_history_browse() noexcept
    {
        if (history_browse_index != no_history_selection)
        {
            reset_history_browse();
        }
    }

    template <typename String>
    [[nodiscard]] bool browse_history_up(std::u16string_view current_input, String &selected)
    {
        if (command_history.empty())
        {
            return false;
        }
        if (history_browse_index == no_history_selection)
        {
            history_saved_input.assign(current_input);
            history_browse_index = command_history.size() - 1;
        }
        else if (history_browse_index != 0)
        {
            --history_browse_index;
        }
        selected.assign(command_history[history_browse_index]);
        return true;
    }

    template <typename String>
    [[nodiscard]] bool browse_history_down(String &selected)
    {
        if (history_browse_index == no_history_selection)
        {
            return false;
        }
        if (history_browse_index + 1 < command_history.size())
        {
            ++history_browse_index;
            selected.assign(command_history[history_browse_index]);
        }
        else
        {
            selected.assign(history_saved_input);
            reset_history_browse();
        }
        return true;
    }
    void expunge_commands() noexcept
    {
        command_history.clear();
    }

    void set_command_limit(std::size_t limit)
    {
        command_history_limit = limit;
        while (command_history.size() > limit)
        {
            command_history.pop_front();
        }
    }

    void clear_selection() noexcept;
    [[nodiscard]] bool has_selection() const noexcept;
    [[nodiscard]] bool is_selected(interop::column_count x, interop::virtual_row_index y) const noexcept;

  private:
    private_mode_state private_modes_;
    cursor_state cursor_;
    interop::row_count scroll_top_{};
    interop::row_count scroll_bottom_{};
    interop::column_count scroll_left_{};
    interop::column_count scroll_right_{};
    tab_stop_table tabs_;
    selection_range selection_;
};

inline void tab_stop_table::assign(interop::column_count columns, bool value)
{
    values_.assign(columns, static_cast<std::uint8_t>(value ? 1 : 0));
}

inline void tab_stop_table::resize(interop::column_count columns, bool value)
{
    values_.resize(columns, static_cast<std::uint8_t>(value ? 1 : 0));
}

inline interop::column_count tab_stop_table::size() const noexcept
{
    return interop::to_column_count(values_.size());
}

inline bool tab_stop_table::operator[](interop::column_count column) const noexcept
{
    assert(column < values_.size());
    return values_[column] != 0;
}

inline void tab_stop_table::set(interop::column_count column, bool value) noexcept
{
    assert(column < values_.size());
    values_[column] = static_cast<std::uint8_t>(value ? 1 : 0);
}

inline void tab_stop_table::clear() noexcept
{
    std::fill(values_.begin(), values_.end(), std::uint8_t{0});
}

inline bool selection_range::contains(interop::column_count x, interop::virtual_row_index y) const noexcept
{
    if (!active)
    {
        return false;
    }

    const auto left = std::min(anchor_x, caret_x);
    const auto right = std::max(anchor_x, caret_x);
    const auto top = std::min(anchor_y, caret_y);
    const auto bottom = std::max(anchor_y, caret_y);
    if (mode == selection_mode::line)
    {
        return y >= top && y <= bottom;
    }
    if (mode == selection_mode::text)
    {
        const bool forward = anchor_y < caret_y || (anchor_y == caret_y && anchor_x <= caret_x);
        const auto start_x = forward ? anchor_x : caret_x;
        const auto end_x = forward ? caret_x : anchor_x;
        if (top == bottom)
        {
            return y == top && x >= left && x <= right;
        }
        if (y == top)
        {
            return x >= start_x;
        }
        if (y == bottom)
        {
            return x <= end_x;
        }
        return y > top && y < bottom;
    }
    return x >= left && x <= right && y >= top && y <= bottom;
}

inline console_state::console_state(interop::column_count width, interop::row_count height,
                                    std::uint32_t initial_output_mode)
    : output_mode{initial_output_mode}
{
    assert(width != 0 && height != 0);

    input_code_page = initial_console_code_page();
    output_code_page = input_code_page;
    scroll_bottom_ = interop::to_row_count(height - 1);
    reset_horizontal_margins(width);
    input_mode = interop::win32::enable_processed_input | interop::win32::enable_line_input |
                 interop::win32::enable_echo_input | interop::win32::enable_mouse_input |
                 interop::win32::enable_quick_edit_mode;
    input_private_mode = interop::win32::enable_insert_mode | interop::win32::enable_quick_edit_mode |
                         interop::win32::enable_auto_position;
    reset_tab_stops(width);
}

inline void console_state::resize(interop::column_count width, interop::row_count height)
{
    assert(width != 0 && height != 0);

    tabs_.resize(width, false);
    reset_scroll_region(height);
    reset_horizontal_margins(width);
    clear_selection();
}

inline void console_state::save_cursor(screen::screen_buffer &screen) noexcept
{
    saved_cursor.valid = true;
    saved_cursor.style = default_style;
    screen.save_cursor();
}

inline bool console_state::restore_cursor(screen::screen_buffer &screen) noexcept
{
    if (!saved_cursor.valid || !screen.restore_cursor())
    {
        return false;
    }
    output.cursor_changed = true;
    default_style = saved_cursor.style;
    return true;
}
inline void console_state::save_alt_cursor(screen::screen_buffer &screen) noexcept
{
    alt_saved_cursor.valid = true;
    alt_saved_cursor.style = default_style;
    screen.save_alternate_cursor();
}

inline bool console_state::restore_alt_cursor(screen::screen_buffer &screen) noexcept
{
    if (!alt_saved_cursor.valid)
    {
        return false;
    }
    const bool keep_default_shape = cursor_.default_shape;
    if (!screen.restore_alternate_cursor())
    {
        return false;
    }
    default_style = alt_saved_cursor.style;
    if (keep_default_shape)
    {
        // DECSCUSR 0 restores the host terminal's profile cursor. It is a
        // global terminal state and must survive the alternate-buffer switch
        // that edit.exe performs after emitting "0 q".
        cursor_.default_shape = true;
    }
    return true;
}

inline void console_state::set_scroll_region(interop::row_count top, interop::row_count bottom,
                                             interop::row_count height)
{
    assert(top < height && bottom < height && top <= bottom);

    scroll_top_ = top;
    scroll_bottom_ = bottom;
}

inline void console_state::reset_scroll_region(interop::row_count height) noexcept
{
    assert(height != 0);
    scroll_top_ = 0;
    scroll_bottom_ = interop::to_row_count(height - 1);
}

inline bool console_state::in_scroll_region(interop::row_count y) const noexcept
{
    return y >= scroll_top_ && y <= scroll_bottom_;
}

inline void console_state::set_horizontal_margins(interop::column_count left, interop::column_count right) noexcept
{
    assert(left <= right);
    scroll_left_ = left;
    scroll_right_ = right;
}

inline void console_state::reset_horizontal_margins(interop::column_count width) noexcept
{
    assert(width != 0);
    scroll_left_ = 0;
    scroll_right_ = interop::to_column_count(width - 1);
}

inline void console_state::reset_tab_stops(interop::column_count width)
{
    tabs_.assign(width, false);
    for (std::size_t column = 0; column < width; column += 8)
    {
        tabs_.set(interop::to_column_count(column), true);
    }
}

inline interop::column_count console_state::next_tab_stop(interop::column_count column) const noexcept
{
    for (auto next = static_cast<std::size_t>(column) + 1; next < tabs_.size(); ++next)
    {
        if (tabs_[interop::to_column_count(next)])
        {
            return interop::to_column_count(next);
        }
    }
    return column;
}

inline interop::column_count console_state::previous_tab_stop(interop::column_count column) const noexcept
{
    for (auto next = std::min<std::size_t>(column, tabs_.size()); next > 0; --next)
    {
        if (tabs_[interop::to_column_count(next - 1)])
        {
            return interop::to_column_count(next - 1);
        }
    }
    return 0;
}

inline void console_state::set_selection(interop::column_count anchor_x, interop::virtual_row_index anchor_y,
                                         interop::column_count caret_x, interop::virtual_row_index caret_y,
                                         interop::column_count width, interop::row_count height) noexcept
{
    set_selection(anchor_x, anchor_y, caret_x, caret_y, width, height, selection_mode::block);
}

inline void console_state::set_selection(interop::column_count anchor_x, interop::virtual_row_index anchor_y,
                                         interop::column_count caret_x, interop::virtual_row_index caret_y,
                                         interop::column_count width, interop::row_count height,
                                         selection_mode mode) noexcept
{
    selection_.active = true;
    selection_.mode = mode;
    selection_.anchor_x = std::min<interop::column_count>(anchor_x, width - 1);
    selection_.anchor_y = std::min<interop::virtual_row_index>(anchor_y, height - 1);
    selection_.caret_x = std::min<interop::column_count>(caret_x, width - 1);
    selection_.caret_y = std::min<interop::virtual_row_index>(caret_y, height - 1);
}

template <typename String>
inline void selection_text_into(const screen::screen_buffer &buffer, const selection_range &range, String &result)
{
    result.clear();
    if (!range.active)
    {
        return;
    }

    const auto left = std::min(range.anchor_x, range.caret_x);
    const auto right = std::max(range.anchor_x, range.caret_x);
    const auto top = std::min(range.anchor_y, range.caret_y);
    const auto bottom = std::max(range.anchor_y, range.caret_y);
    const bool forward =
        range.anchor_y < range.caret_y || (range.anchor_y == range.caret_y && range.anchor_x <= range.caret_x);
    const auto start_x = forward ? range.anchor_x : range.caret_x;
    const auto end_x = forward ? range.caret_x : range.anchor_x;

    String scratch;
    String line;
    for (auto y = top; y <= bottom; ++y)
    {
        if (y >= buffer.virtual_height())
        {
            break;
        }
        if (range.mode == selection_mode::line)
        {
            buffer.virtual_line_text_into(y, scratch);
        }
        else if (range.mode == selection_mode::text)
        {
            auto begin = std::size_t{0};
            auto end = buffer.width();
            if (top == bottom)
            {
                begin = left;
                end = std::min<std::size_t>(static_cast<std::size_t>(right) + 1, buffer.width());
            }
            else if (y == top)
            {
                begin = std::min<std::size_t>(start_x, buffer.width());
            }
            else if (y == bottom)
            {
                end = std::min<std::size_t>(static_cast<std::size_t>(end_x) + 1, buffer.width());
            }

            line.clear();
            for (auto x = begin; x < end; ++x)
            {
                if (!buffer.virtual_is_trailing(x, y))
                {
                    buffer.virtual_glyph_at_into(x, y, scratch);
                    line.append(scratch);
                }
            }
            scratch = std::move(line);
        }
        else
        {
            for (auto x = left; x <= right && x < buffer.width(); ++x)
            {
                if (!buffer.virtual_is_trailing(x, y))
                {
                    buffer.virtual_glyph_at_into(x, y, scratch);
                    result.append(scratch);
                }
            }
            if (y != bottom)
            {
                result.push_back(u'\n');
            }
            continue;
        }
        while (!scratch.empty() && is_white_space(scratch.back()))
        {
            scratch.pop_back();
        }
        result.append(scratch);
        if (y != bottom)
        {
            result.push_back(u'\n');
        }
    }
}

template <typename String>
inline void console_state::selected_text_into(const screen::screen_buffer &buffer, String &result)
{
    // console_state 的 selection_ 是可见行坐标；虚拟选区从历史行 0 起算。
    auto range = selection_;
    const auto history = static_cast<interop::virtual_row_index>(buffer.history_size());
    range.anchor_y += history;
    range.caret_y += history;
    selection_text_into(buffer, range, result);
}

inline void console_state::add_command(std::u16string_view command)
{
    if (command.empty())
    {
        return;
    }
    command_history.emplace_back(command);
    if (command_history.size() > command_history_limit)
    {
        command_history.pop_front();
    }
}

inline void console_state::clear_selection() noexcept
{
    selection_ = {};
}

inline bool console_state::has_selection() const noexcept
{
    return selection_.active;
}

inline bool console_state::is_selected(interop::column_count x, interop::virtual_row_index y) const noexcept
{
    return selection_.contains(x, y);
}

} // namespace corehost::console
