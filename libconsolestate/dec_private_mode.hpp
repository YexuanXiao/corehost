#pragma once

#include <cstddef>
#include <cstdint>

namespace corehost::console
{

// DEC private mode identifiers and their protocol numbers are centralized
// here. Implementation code uses private_mode or these constants; no other
// production code uses a numeric literal for a mode number.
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

// Supported DEC private mode numbers. The order intentionally follows the
// catalog in private_mode.hpp.
namespace dec_private_mode
{

inline constexpr std::uint16_t cursor_keys = 1;                    // DECCKM
inline constexpr std::uint16_t ansi = 2;                           // DECANM
inline constexpr std::uint16_t column_mode = 3;                    // DECCOLM
inline constexpr std::uint16_t screen_reversed = 5;                // DECSCNM
inline constexpr std::uint16_t origin = 6;                         // DECOM
inline constexpr std::uint16_t auto_wrap = 7;                      // DECAWM
inline constexpr std::uint16_t auto_repeat = 8;                    // DECARM
inline constexpr std::uint16_t cursor_blinking = 12;               // ATT610
inline constexpr std::uint16_t cursor_visible = 25;                // DECTCEM
inline constexpr std::uint16_t allow_deccolm = 40;                 // XTERM
inline constexpr std::uint16_t page_cursor_coupling = 64;          // DECPCCM
inline constexpr std::uint16_t keypad_application = 66;            // DECNKM
inline constexpr std::uint16_t backarrow_application = 67;         // DECBKM
inline constexpr std::uint16_t allow_declrmm = 69;                 // DECLRMM
inline constexpr std::uint16_t sixel_display = 80;                 // DECSDM
inline constexpr std::uint16_t erase_color = 117;                  // DECECM
inline constexpr std::uint16_t mouse_tracking_button = 1000;       // VT200 mouse
inline constexpr std::uint16_t mouse_tracking_button_event = 1002; // button-event mouse
inline constexpr std::uint16_t mouse_tracking_any = 1003;          // any-event mouse
inline constexpr std::uint16_t focus_events = 1004;                // focus event mode
inline constexpr std::uint16_t mouse_encoding_utf8 = 1005;         // UTF-8 mouse
inline constexpr std::uint16_t mouse_encoding_sgr = 1006;          // SGR mouse
inline constexpr std::uint16_t alternate_scroll = 1007;            // alternate scroll
inline constexpr std::uint16_t alternate_screen = 1049;            // alternate screen
inline constexpr std::uint16_t bracketed_paste = 2004;             // bracketed paste
inline constexpr std::uint16_t synchronized_output = 2026;         // synchronized output
inline constexpr std::uint16_t text_measurement = 2027;            // grapheme cluster mode
inline constexpr std::uint16_t win32_input = 9001;                 // Win32 input mode

// Mode numbers documented as conhost-unsupported. They are kept here so even
// unsupported protocol identifiers have one named source; they are not added
// to private_mode or the supported catalog.
inline constexpr std::uint16_t alternate_screen_no_save = 47;
inline constexpr std::uint16_t urxvt_mouse = 1015;
inline constexpr std::uint16_t alternate_screen_clear = 1047;
inline constexpr std::uint16_t save_cursor = 1048;

} // namespace dec_private_mode

} // namespace corehost::console
