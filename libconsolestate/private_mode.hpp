#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace corehost::console
{

// The mode identifiers are dense so the state arrays and the metadata table
// can be indexed without a number->index lookup. The DEC mode number is kept
// in private_mode_definitions; it is not the enum value.
enum class private_mode : std::uint8_t
{
    cursor_keys = 0,
    ansi,
    column_mode,
    screen_reversed,
    origin,
    auto_wrap,
    auto_repeat,
    cursor_blinking,
    cursor_visible,
    allow_deccolm,
    page_cursor_coupling,
    keypad_application,
    backarrow_application,
    allow_declrmm,
    sixel_display,
    erase_color,
    mouse_tracking_button,
    mouse_tracking_button_event,
    mouse_tracking_any,
    focus_events,
    mouse_encoding_utf8,
    mouse_encoding_sgr,
    alternate_scroll,
    alternate_screen,
    bracketed_paste,
    synchronized_output,
    text_measurement,
    win32_input,
    invalid,
};

inline constexpr std::size_t private_mode_count = static_cast<std::size_t>(private_mode::invalid);

enum class private_mode_query_kind : std::uint8_t
{
    // State that can be changed with DECSET/DECRST.
    temporary,
    // Permanent state derived from session configuration.
    permanent,
    // State owned by another subsystem (for example the alternate buffer).
    derived,
};

struct private_mode_definition
{
    std::uint16_t number{};
    private_mode mode{private_mode::invalid};
    private_mode_query_kind query{private_mode_query_kind::temporary};
    bool initial{};
    bool reset_on_decstr{};
    bool reset_on_ris{true};
};

// Keep this table in the same order as private_mode. Mode numbers are the
// values used by DECSET/DECRST/DECRQM; all other consumers use the enum.
inline constexpr std::array<private_mode_definition, private_mode_count> private_mode_definitions{{
    {1, private_mode::cursor_keys, private_mode_query_kind::temporary, false, true, true},
    {2, private_mode::ansi, private_mode_query_kind::temporary, true, false, true},
    {3, private_mode::column_mode, private_mode_query_kind::temporary, false, false, true},
    {5, private_mode::screen_reversed, private_mode_query_kind::temporary, false, false, true},
    {6, private_mode::origin, private_mode_query_kind::temporary, false, true, true},
    {7, private_mode::auto_wrap, private_mode_query_kind::temporary, true, true, true},
    {8, private_mode::auto_repeat, private_mode_query_kind::temporary, true, false, true},
    {12, private_mode::cursor_blinking, private_mode_query_kind::temporary, true, false, true},
    {25, private_mode::cursor_visible, private_mode_query_kind::temporary, true, true, true},
    {40, private_mode::allow_deccolm, private_mode_query_kind::temporary, false, false, true},
    {64, private_mode::page_cursor_coupling, private_mode_query_kind::temporary, true, false, true},
    {66, private_mode::keypad_application, private_mode_query_kind::temporary, false, true, true},
    {67, private_mode::backarrow_application, private_mode_query_kind::temporary, false, false, true},
    {69, private_mode::allow_declrmm, private_mode_query_kind::temporary, false, true, true},
    {80, private_mode::sixel_display, private_mode_query_kind::temporary, false, false, true},
    {117, private_mode::erase_color, private_mode_query_kind::temporary, false, false, true},
    {1000, private_mode::mouse_tracking_button, private_mode_query_kind::temporary, false, false, true},
    {1002, private_mode::mouse_tracking_button_event, private_mode_query_kind::temporary, false, false, true},
    {1003, private_mode::mouse_tracking_any, private_mode_query_kind::temporary, false, false, true},
    {1004, private_mode::focus_events, private_mode_query_kind::temporary, false, false, true},
    {1005, private_mode::mouse_encoding_utf8, private_mode_query_kind::temporary, false, false, true},
    {1006, private_mode::mouse_encoding_sgr, private_mode_query_kind::temporary, false, false, true},
    {1007, private_mode::alternate_scroll, private_mode_query_kind::temporary, true, false, true},
    {1049, private_mode::alternate_screen, private_mode_query_kind::derived, false, false, true},
    {2004, private_mode::bracketed_paste, private_mode_query_kind::temporary, false, false, true},
    {2026, private_mode::synchronized_output, private_mode_query_kind::temporary, false, false, true},
    {2027, private_mode::text_measurement, private_mode_query_kind::permanent, true, false, false},
    {9001, private_mode::win32_input, private_mode_query_kind::temporary, false, false, true},
}};

[[nodiscard]] constexpr private_mode private_mode_from_number(std::uint16_t number) noexcept
{
    switch (number)
    {
    case 1:
        return private_mode::cursor_keys;
    case 2:
        return private_mode::ansi;
    case 3:
        return private_mode::column_mode;
    case 5:
        return private_mode::screen_reversed;
    case 6:
        return private_mode::origin;
    case 7:
        return private_mode::auto_wrap;
    case 8:
        return private_mode::auto_repeat;
    case 12:
        return private_mode::cursor_blinking;
    case 25:
        return private_mode::cursor_visible;
    case 40:
        return private_mode::allow_deccolm;
    case 64:
        return private_mode::page_cursor_coupling;
    case 66:
        return private_mode::keypad_application;
    case 67:
        return private_mode::backarrow_application;
    case 69:
        return private_mode::allow_declrmm;
    case 80:
        return private_mode::sixel_display;
    case 117:
        return private_mode::erase_color;
    case 1000:
        return private_mode::mouse_tracking_button;
    case 1002:
        return private_mode::mouse_tracking_button_event;
    case 1003:
        return private_mode::mouse_tracking_any;
    case 1004:
        return private_mode::focus_events;
    case 1005:
        return private_mode::mouse_encoding_utf8;
    case 1006:
        return private_mode::mouse_encoding_sgr;
    case 1007:
        return private_mode::alternate_scroll;
    case 1049:
        return private_mode::alternate_screen;
    case 2004:
        return private_mode::bracketed_paste;
    case 2026:
        return private_mode::synchronized_output;
    case 2027:
        return private_mode::text_measurement;
    case 9001:
        return private_mode::win32_input;
    default:
        return private_mode::invalid;
    }
}

inline constexpr private_mode_definition private_mode_invalid_definition{};

[[nodiscard]] constexpr const private_mode_definition &private_mode_definition_for(private_mode mode) noexcept
{
    assert(mode != private_mode::invalid);
    if (mode == private_mode::invalid)
    {
        return private_mode_invalid_definition;
    }
    return private_mode_definitions[static_cast<std::size_t>(mode)];
}

[[nodiscard]] constexpr std::uint16_t private_mode_number(private_mode mode) noexcept
{
    return private_mode_definition_for(mode).number;
}

[[nodiscard]] constexpr bool is_supported_private_mode(std::uint16_t number) noexcept
{
    return private_mode_from_number(number) != private_mode::invalid;
}

[[nodiscard]] constexpr bool private_mode_catalog_valid() noexcept
{
    for (std::size_t i = 0; i < private_mode_definitions.size(); ++i)
    {
        const auto &definition = private_mode_definitions[i];
        if (static_cast<std::size_t>(definition.mode) != i)
        {
            return false;
        }
        if (private_mode_from_number(definition.number) != definition.mode)
        {
            return false;
        }
        for (std::size_t j = 0; j < i; ++j)
        {
            if (private_mode_definitions[j].number == definition.number)
            {
                return false;
            }
        }
    }
    return true;
}

static_assert(private_mode_catalog_valid(), "private mode catalog must be dense, unique and match the number lookup");

enum class mouse_tracking_mode : std::uint8_t
{
    none,
    button,
    button_event,
    any,
};

enum class mouse_encoding_mode : std::uint8_t
{
    none,
    utf8,
    sgr,
};

// State owned directly by the mode system. Modes whose canonical state lives
// in cursor/screen/console-mode/renderer state are deliberately absent:
//   - 7   output_mode ENABLE_WRAP_AT_EOL_OUTPUT
//   - 12  cursor.blinking
//   - 25  cursor.visible
//   - 1049 screen_buffer::alternate_active()
//   - 2027 session text measurement configuration
class private_mode_state
{
  public:
    [[nodiscard]] bool test(private_mode mode) const noexcept
    {
        switch (mode)
        {
        case private_mode::cursor_keys:
            return cursor_keys_;
        case private_mode::ansi:
            return ansi_;
        case private_mode::column_mode:
            return column_mode_;
        case private_mode::screen_reversed:
            return screen_reversed_;
        case private_mode::origin:
            return origin_;
        case private_mode::auto_repeat:
            return auto_repeat_;
        case private_mode::allow_deccolm:
            return allow_deccolm_;
        case private_mode::page_cursor_coupling:
            return page_cursor_coupling_;
        case private_mode::keypad_application:
            return keypad_application_;
        case private_mode::backarrow_application:
            return backarrow_application_;
        case private_mode::allow_declrmm:
            return allow_declrmm_;
        case private_mode::sixel_display:
            return sixel_display_;
        case private_mode::erase_color:
            return erase_color_;
        case private_mode::focus_events:
            return focus_events_;
        case private_mode::alternate_scroll:
            return alternate_scroll_;
        case private_mode::bracketed_paste:
            return bracketed_paste_;
        case private_mode::synchronized_output:
            return synchronized_output_;
        case private_mode::win32_input:
            return win32_input_;
        case private_mode::mouse_tracking_button:
            return mouse_tracking_ == mouse_tracking_mode::button;
        case private_mode::mouse_tracking_button_event:
            return mouse_tracking_ == mouse_tracking_mode::button_event;
        case private_mode::mouse_tracking_any:
            return mouse_tracking_ == mouse_tracking_mode::any;
        case private_mode::mouse_encoding_utf8:
            return mouse_encoding_ == mouse_encoding_mode::utf8;
        case private_mode::mouse_encoding_sgr:
            return mouse_encoding_ == mouse_encoding_mode::sgr;
        // These modes are owned by cursor/output/session state and must be
        // read through console_state::private_mode_enabled().
        case private_mode::auto_wrap:
        case private_mode::cursor_blinking:
        case private_mode::cursor_visible:
        case private_mode::alternate_screen:
        case private_mode::text_measurement:
            assert(false);
            return false;
        case private_mode::invalid:
            assert(false);
            return false;
        }
        std::unreachable();
    }

    // Returns true when the stored value changed.
    bool set(private_mode mode, bool enabled) noexcept
    {
        switch (mode)
        {
        case private_mode::cursor_keys:
            return update(cursor_keys_, enabled);
        case private_mode::ansi:
            return update(ansi_, enabled);
        case private_mode::column_mode:
            return update(column_mode_, enabled);
        case private_mode::screen_reversed:
            return update(screen_reversed_, enabled);
        case private_mode::origin:
            return update(origin_, enabled);
        case private_mode::auto_repeat:
            return update(auto_repeat_, enabled);
        case private_mode::allow_deccolm:
            return update(allow_deccolm_, enabled);
        case private_mode::page_cursor_coupling:
            return update(page_cursor_coupling_, enabled);
        case private_mode::keypad_application:
            return update(keypad_application_, enabled);
        case private_mode::backarrow_application:
            return update(backarrow_application_, enabled);
        case private_mode::allow_declrmm:
            return update(allow_declrmm_, enabled);
        case private_mode::sixel_display:
            return update(sixel_display_, enabled);
        case private_mode::erase_color:
            return update(erase_color_, enabled);
        case private_mode::focus_events:
            return update(focus_events_, enabled);
        case private_mode::alternate_scroll:
            return update(alternate_scroll_, enabled);
        case private_mode::bracketed_paste:
            return update(bracketed_paste_, enabled);
        case private_mode::synchronized_output:
            return update(synchronized_output_, enabled);
        case private_mode::win32_input:
            return update(win32_input_, enabled);
        case private_mode::mouse_tracking_button:
            return set_mouse_tracking(mouse_tracking_mode::button, enabled);
        case private_mode::mouse_tracking_button_event:
            return set_mouse_tracking(mouse_tracking_mode::button_event, enabled);
        case private_mode::mouse_tracking_any:
            return set_mouse_tracking(mouse_tracking_mode::any, enabled);
        case private_mode::mouse_encoding_utf8:
            return set_mouse_encoding(mouse_encoding_mode::utf8, enabled);
        case private_mode::mouse_encoding_sgr:
            return set_mouse_encoding(mouse_encoding_mode::sgr, enabled);
        case private_mode::auto_wrap:
        case private_mode::cursor_blinking:
        case private_mode::cursor_visible:
        case private_mode::alternate_screen:
        case private_mode::text_measurement:
            assert(false);
            return false;
        case private_mode::invalid:
            assert(false);
            return false;
        }
        std::unreachable();
    }

    [[nodiscard]] bool mouse_tracking() const noexcept
    {
        return mouse_tracking_ != mouse_tracking_mode::none;
    }

    [[nodiscard]] mouse_tracking_mode tracking() const noexcept
    {
        return mouse_tracking_;
    }

    [[nodiscard]] mouse_encoding_mode encoding() const noexcept
    {
        return mouse_encoding_;
    }

    // Monotonic marker for consumers that mirror conhost's reset of the
    // mouse filtering state whenever the tracking mode changes.
    [[nodiscard]] std::uint32_t tracking_generation() const noexcept
    {
        return tracking_generation_;
    }

    void reset_tracking() noexcept
    {
        if (mouse_tracking_ != mouse_tracking_mode::none)
        {
            mouse_tracking_ = mouse_tracking_mode::none;
            ++tracking_generation_;
        }
    }

  private:
    [[nodiscard]] static bool update(bool &field, bool value) noexcept
    {
        if (field == value)
        {
            return false;
        }
        field = value;
        return true;
    }

    [[nodiscard]] bool set_mouse_tracking(mouse_tracking_mode mode, bool enabled) noexcept
    {
        if (enabled)
        {
            if (mouse_tracking_ == mode)
            {
                return false;
            }
            mouse_tracking_ = mode;
            ++tracking_generation_;
            return true;
        }
        if (mouse_tracking_ == mouse_tracking_mode::none)
        {
            return false;
        }
        mouse_tracking_ = mouse_tracking_mode::none;
        ++tracking_generation_;
        return true;
    }

    [[nodiscard]] bool set_mouse_encoding(mouse_encoding_mode mode, bool enabled) noexcept
    {
        if (enabled)
        {
            if (mouse_encoding_ == mode)
            {
                return false;
            }
            mouse_encoding_ = mode;
            return true;
        }
        if (mouse_encoding_ != mode)
        {
            return false;
        }
        mouse_encoding_ = mouse_encoding_mode::none;
        return true;
    }

    bool cursor_keys_{};
    bool ansi_{true};
    bool column_mode_{};
    bool screen_reversed_{};
    bool origin_{};
    bool auto_repeat_{true};
    bool allow_deccolm_{};
    bool page_cursor_coupling_{true};
    bool keypad_application_{};
    bool backarrow_application_{};
    bool allow_declrmm_{};
    bool sixel_display_{};
    bool erase_color_{};
    bool focus_events_{};
    bool alternate_scroll_{true};
    bool bracketed_paste_{};
    bool synchronized_output_{};
    bool win32_input_{};
    mouse_tracking_mode mouse_tracking_{mouse_tracking_mode::none};
    mouse_encoding_mode mouse_encoding_{mouse_encoding_mode::none};
    std::uint32_t tracking_generation_{};
};

} // namespace corehost::console
