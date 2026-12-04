#pragma once

#include "cell.hpp"
#include "deque.hpp"
#include "utility/raw_buffer.hpp"
#include "config.hpp"
#include "screen_buffer.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <charconv>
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
    UINT code_page = CP_UTF8;
    const auto parsed = std::from_chars(narrow, narrow + length, code_page);
    if (parsed.ec != std::errc{})
    {
        return CP_UTF8;
    }
    return code_page;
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
};

static_assert(sizeof(cursor_state) == 8);

class tab_stop_table
{
  public:
    void assign(std::size_t columns, bool value);
    void resize(std::size_t columns, bool value);
    [[nodiscard]] std::size_t size() const noexcept;
    [[nodiscard]] bool operator[](std::size_t column) const noexcept;
    void set(std::size_t column, bool value) noexcept;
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

struct selection_range
{
    bool active{};
    selection_mode mode{selection_mode::block};
    std::size_t anchor_x{};
    std::size_t anchor_y{};
    std::size_t caret_x{};
    std::size_t caret_y{};

    [[nodiscard]] bool contains(std::size_t x, std::size_t y) const noexcept;
};

// DEC private modes are sparse but the valid range is 0..2047. This small
// fixed bitset keeps the same range while avoiding std::bitset's checked
// narrow API on the per-input mouse_tracking() path.
class private_mode_set
{
  public:
    static constexpr std::size_t capacity = 2048;
    static constexpr std::size_t word_bits = 64;
    static constexpr std::size_t word_count = capacity / word_bits;

    [[nodiscard]] bool test(std::size_t mode) const noexcept
    {
        assert(mode < capacity);
        const auto mask = std::uint64_t{1} << (mode % word_bits);
        return (words_[mode / word_bits] & mask) != 0;
    }

    // Returns true when the bit changed.
    bool set(std::size_t mode, bool enabled) noexcept
    {
        assert(mode < capacity);
        const auto mask = std::uint64_t{1} << (mode % word_bits);
        auto &word = words_[mode / word_bits];
        const auto previous = word;
        if (enabled)
            word |= mask;
        else
            word &= ~mask;
        return ((previous & mask) != 0) != enabled;
    }

    // 1000/1002/1003 are all in the same bitmap word. Check them with one load
    // on the input hot path instead of three independent test() calls.
    [[nodiscard]] bool mouse_tracking() const noexcept
    {
        constexpr auto word_index = std::size_t{1000} / word_bits;
        static_assert(std::size_t{1002} / word_bits == word_index);
        static_assert(std::size_t{1003} / word_bits == word_index);
        constexpr auto mask = (std::uint64_t{1} << (1000 % word_bits)) | (std::uint64_t{1} << (1002 % word_bits)) |
                              (std::uint64_t{1} << (1003 % word_bits));
        return (words_[word_index] & mask) != 0;
    }

  private:
    std::array<std::uint64_t, word_count> words_{};
};

// Console-level state shared by VT and Console API paths. This deliberately
// remains separate from page/cell storage: cursor, tabs, margins, selection and
// search matches are screen state, not persistent cell content.
class console_state
{
  public:
    console_state(std::size_t width, std::size_t height);

    void resize(std::size_t width, std::size_t height);

    [[nodiscard]] cursor_state &cursor() noexcept
    {
        return cursor_;
    }

    [[nodiscard]] const cursor_state &cursor() const noexcept
    {
        return cursor_;
    }

    // DECSC/DECRC 需要同时保存光标位置与外观；位置由 screen_buffer 持有，
    // 因此调用方把屏幕一起传进来。
    void save_cursor(const screen::screen_buffer &screen) noexcept;
    [[nodiscard]] bool restore_cursor(screen::screen_buffer &screen) noexcept;
    void save_alt_cursor(const screen::screen_buffer &screen) noexcept;
    [[nodiscard]] bool restore_alt_cursor(screen::screen_buffer &screen) noexcept;

    bool wrap_at_eol{true};
    bool insert_mode{false};
    bool origin_mode{false};
    bool dec_line_drawing_mode{false};
    screen::cell_style default_style{screen::default_cell_style};
    screen::cell_style plain_style{screen::default_cell_style};
    screen::cell_hyperlink default_hyperlink{screen::no_cell_hyperlink};
    std::uint16_t default_attributes{0x07};
    std::uint16_t popup_attributes{0x07};

    // Console-mode state kept platform-neutral; libinterop converts to WORD/DWORD.
    std::uint32_t input_mode{};
    std::uint32_t output_mode{};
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
    bool keypad_application{};
    bool keypad_changed{};
    bool alternate_changed{};
    bool title_changed{};
    bool scrollback_cleared{};
    bool cursor_changed{};
    bool cursor_attributes_changed{true};
    bool terminal_cursor_valid{};
    std::int32_t terminal_cursor_x{};
    std::int32_t terminal_cursor_y{};
    bool viewport_changed{};

    void note_terminal_cursor(std::int32_t x, std::int32_t y) noexcept
    {
        terminal_cursor_x = x;
        terminal_cursor_y = y;
        terminal_cursor_valid = true;
    }

    void invalidate_terminal_cursor() noexcept
    {
        terminal_cursor_valid = false;
    }

    bool win32_input_mode{true};
    bool win32_input_changed{};
    bool echo_line_feed{};
    private_mode_set private_modes;
    utility::raw_byte_vector<std::pair<std::uint16_t, bool>> private_mode_changes;
    std::uint32_t output_code_page{};
    std::uint32_t font_index{};
    screen::coord font_size{8, 12};
    std::uint32_t font_family{};
    std::uint32_t font_weight{400};
    utility::raw_u16string face_name{u"Consolas"};
    std::array<std::uint32_t, 16> color_table{};
    std::uint64_t bell_count{};
    utility::raw_u16string title;
    utility::raw_u16string original_title;
    utility::raw_u16string selected_text_scratch_;
    utility::raw_u16string selected_text_line_;
    config::text_measurement measurement{config::text_measurement::console};
    bool ambiguous_is_wide{false};

    struct saved_cursor_state
    {
        screen::coord position;
        screen::cell_style style{screen::default_cell_style};
        bool valid{};
    };

    saved_cursor_state saved_cursor;
    saved_cursor_state alt_saved_cursor;

    [[nodiscard]] std::size_t scroll_top() const noexcept
    {
        return scroll_top_;
    }

    [[nodiscard]] std::size_t scroll_bottom() const noexcept
    {
        return scroll_bottom_;
    }

    // 尺寸来自 screen_buffer，这里只在设置滚动区时按需传入。
    void set_scroll_region(std::size_t top, std::size_t bottom, std::size_t height);
    void reset_scroll_region(std::size_t height) noexcept;
    [[nodiscard]] bool in_scroll_region(std::size_t y) const noexcept;

    [[nodiscard]] tab_stop_table &tabs() noexcept
    {
        return tabs_;
    }

    [[nodiscard]] const tab_stop_table &tabs() const noexcept
    {
        return tabs_;
    }

    void reset_tab_stops(std::size_t width);
    [[nodiscard]] std::size_t next_tab_stop(std::size_t column) const noexcept;
    [[nodiscard]] std::size_t previous_tab_stop(std::size_t column) const noexcept;

    [[nodiscard]] const selection_range &selection() const noexcept
    {
        return selection_;
    }

    void set_selection(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y,
                       std::size_t width, std::size_t height) noexcept;
    void set_selection(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y,
                       std::size_t width, std::size_t height, console::selection_mode mode) noexcept;
    template <typename String>
    void selected_text_into(const screen::screen_buffer &buffer, String &result);
    void set_keypad_application(bool value) noexcept
    {
        if (keypad_application == value)
        {
            return;
        }
        keypad_application = value;
        keypad_changed = true;
    }

    [[nodiscard]] bool mouse_tracking() const noexcept
    {
        return private_modes.mouse_tracking();
    }

    void set_private_mode(std::uint16_t mode, bool enabled)
    {
        if (mode >= private_mode_set::capacity)
        {
            return;
        }
        if (!private_modes.set(mode, enabled))
        {
            return;
        }
        private_mode_changes.emplace_back(mode, enabled);
    }

    [[nodiscard]] utility::raw_byte_vector<std::pair<std::uint16_t, bool>> take_private_modes()
    {
        return std::move(private_mode_changes);
    }

    static constexpr std::size_t no_history_selection = static_cast<std::size_t>(-1);

    [[nodiscard]] bool take_cursor_changed() noexcept
    {
        const auto changed = cursor_changed;
        cursor_changed = false;
        return changed;
    }

    // 光标可见性与形状共用一次变化标志：渲染侧收到 true 时两者都重发。
    [[nodiscard]] bool take_cursor_attributes_changed() noexcept
    {
        const auto changed = cursor_attributes_changed;
        cursor_attributes_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_viewport_changed() noexcept
    {
        const auto changed = viewport_changed;
        viewport_changed = false;
        return changed;
    }

    [[nodiscard]] bool take_scrollback_cleared() noexcept
    {
        const auto cleared = scrollback_cleared;
        scrollback_cleared = false;
        return cleared;
    }

    [[nodiscard]] bool take_title_changed() noexcept
    {
        const auto changed = title_changed;
        title_changed = false;
        return changed;
    }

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
    [[nodiscard]] bool is_selected(std::size_t x, std::size_t y) const noexcept;

  private:
    cursor_state cursor_;
    std::size_t scroll_top_{};
    std::size_t scroll_bottom_{};
    tab_stop_table tabs_;
    selection_range selection_;
};

inline void tab_stop_table::assign(std::size_t columns, bool value)
{
    values_.assign(columns, static_cast<std::uint8_t>(value ? 1 : 0));
}

inline void tab_stop_table::resize(std::size_t columns, bool value)
{
    values_.resize(columns, static_cast<std::uint8_t>(value ? 1 : 0));
}

inline std::size_t tab_stop_table::size() const noexcept
{
    return values_.size();
}

inline bool tab_stop_table::operator[](std::size_t column) const noexcept
{
    assert(column < values_.size());
    return values_[column] != 0;
}

inline void tab_stop_table::set(std::size_t column, bool value) noexcept
{
    assert(column < values_.size());
    values_[column] = static_cast<std::uint8_t>(value ? 1 : 0);
}

inline void tab_stop_table::clear() noexcept
{
    std::fill(values_.begin(), values_.end(), std::uint8_t{0});
}

inline bool selection_range::contains(std::size_t x, std::size_t y) const noexcept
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

inline console_state::console_state(std::size_t width, std::size_t height)
{
    assert(width != 0 && height != 0);

    input_code_page = initial_console_code_page();
    output_code_page = input_code_page;
    scroll_bottom_ = height - 1;
    input_mode = 0x0001 | 0x0002 | 0x0004 | 0x0010 | 0x0040;
    input_private_mode = 0x0020 | 0x0040 | 0x0100;
    output_mode = 0x0001 | 0x0002;
    reset_tab_stops(width);
}

inline void console_state::resize(std::size_t width, std::size_t height)
{
    assert(width != 0 && height != 0);

    tabs_.resize(width, false);
    reset_scroll_region(height);
    clear_selection();
}

inline void console_state::save_cursor(const screen::screen_buffer &screen) noexcept
{
    saved_cursor.valid = true;
    saved_cursor.position = screen.cursor_position();
    saved_cursor.style = default_style;
}

inline bool console_state::restore_cursor(screen::screen_buffer &screen) noexcept
{
    if (!saved_cursor.valid)
    {
        return false;
    }
    screen.set_cursor_position(saved_cursor.position);
    cursor_changed = true;
    default_style = saved_cursor.style;
    return true;
}
inline void console_state::save_alt_cursor(const screen::screen_buffer &screen) noexcept
{
    alt_saved_cursor.valid = true;
    alt_saved_cursor.position = screen.cursor_position();
    alt_saved_cursor.style = default_style;
}

inline bool console_state::restore_alt_cursor(screen::screen_buffer &screen) noexcept
{
    if (!alt_saved_cursor.valid)
    {
        return false;
    }
    const bool keep_default_shape = cursor_.default_shape;
    screen.set_cursor_position(alt_saved_cursor.position);
    cursor_changed = true;
    default_style = alt_saved_cursor.style;
    if (keep_default_shape)
    {
        // DECSCUSR 0 restores the host terminal's profile cursor. It is a
        // global terminal state and must survive the alternate-buffer switch
        // that edit.exe performs after emitting "0 q".
        cursor_.default_shape = true;
        cursor_attributes_changed = true;
        cursor_changed = true;
    }
    return true;
}

inline void console_state::set_scroll_region(std::size_t top, std::size_t bottom, std::size_t height)
{
    assert(top < height && bottom < height && top <= bottom);

    scroll_top_ = top;
    scroll_bottom_ = bottom;
}

inline void console_state::reset_scroll_region(std::size_t height) noexcept
{
    scroll_top_ = 0;
    scroll_bottom_ = height - 1;
}

inline bool console_state::in_scroll_region(std::size_t y) const noexcept
{
    return y >= scroll_top_ && y <= scroll_bottom_;
}

inline void console_state::reset_tab_stops(std::size_t width)
{
    tabs_.assign(width, false);
    for (std::size_t column = 0; column < width; column += 8)
    {
        tabs_.set(column, true);
    }
}

inline std::size_t console_state::next_tab_stop(std::size_t column) const noexcept
{
    for (auto next = column + 1; next < tabs_.size(); ++next)
    {
        if (tabs_[next])
        {
            return next;
        }
    }
    return column;
}

inline std::size_t console_state::previous_tab_stop(std::size_t column) const noexcept
{
    for (auto next = std::min(column, tabs_.size()); next > 0; --next)
    {
        if (tabs_[next - 1])
        {
            return next - 1;
        }
    }
    return 0;
}

inline void console_state::set_selection(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x,
                                         std::size_t caret_y, std::size_t width, std::size_t height) noexcept
{
    set_selection(anchor_x, anchor_y, caret_x, caret_y, width, height, selection_mode::block);
}

inline void console_state::set_selection(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x,
                                         std::size_t caret_y, std::size_t width, std::size_t height,
                                         selection_mode mode) noexcept
{
    selection_.active = true;
    selection_.mode = mode;
    selection_.anchor_x = std::min(anchor_x, width - 1);
    selection_.anchor_y = std::min(anchor_y, height - 1);
    selection_.caret_x = std::min(caret_x, width - 1);
    selection_.caret_y = std::min(caret_y, height - 1);
}

template <typename String>
inline void console_state::selected_text_into(const screen::screen_buffer &buffer, String &result)
{
    result.clear();
    if (!selection_.active)
    {
        return;
    }

    const auto left = std::min(selection_.anchor_x, selection_.caret_x);
    const auto right = std::max(selection_.anchor_x, selection_.caret_x);
    const auto top = std::min(selection_.anchor_y, selection_.caret_y);
    const auto bottom = std::max(selection_.anchor_y, selection_.caret_y);
    const bool forward = selection_.anchor_y < selection_.caret_y ||
                         (selection_.anchor_y == selection_.caret_y && selection_.anchor_x <= selection_.caret_x);
    const auto start_x = forward ? selection_.anchor_x : selection_.caret_x;
    const auto end_x = forward ? selection_.caret_x : selection_.anchor_x;

    for (auto y = top; y <= bottom; ++y)
    {
        if (y >= buffer.height())
        {
            break;
        }
        if (selection_.mode == selection_mode::line)
        {
            buffer.line_text_into(y, selected_text_scratch_);
        }
        else if (selection_.mode == selection_mode::text)
        {
            auto begin = std::size_t{0};
            auto end = buffer.width();
            if (top == bottom)
            {
                begin = left;
                end = std::min(right + 1, buffer.width());
            }
            else if (y == top)
            {
                begin = std::min(start_x, buffer.width());
            }
            else if (y == bottom)
            {
                end = std::min(end_x + 1, buffer.width());
            }

            selected_text_line_.clear();
            for (auto x = begin; x < end; ++x)
            {
                if (!buffer.is_trailing(x, y))
                {
                    buffer.glyph_at_into(x, y, selected_text_scratch_);
                    selected_text_line_.append(selected_text_scratch_);
                }
            }
            selected_text_scratch_ = std::move(selected_text_line_);
        }
        else
        {
            for (auto x = left; x <= right && x < buffer.width(); ++x)
            {
                if (!buffer.is_trailing(x, y))
                {
                    buffer.glyph_at_into(x, y, selected_text_scratch_);
                    result.append(selected_text_scratch_);
                }
            }
            if (y != bottom)
            {
                result.push_back(u'\n');
            }
            continue;
        }
        while (!selected_text_scratch_.empty() && selected_text_scratch_.back() == u' ')
        {
            selected_text_scratch_.pop_back();
        }
        result.append(selected_text_scratch_);
        if (y != bottom)
        {
            result.push_back(u'\n');
        }
    }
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

inline bool console_state::is_selected(std::size_t x, std::size_t y) const noexcept
{
    return selection_.contains(x, y);
}

} // namespace corehost::console
