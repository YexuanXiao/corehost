#pragma once

#include "color_types.hpp"
#include "font_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace corehost::config
{
enum class bell_mode : std::uint8_t
{
    off,
    visual,
};

enum class client_exit_policy : std::uint8_t
{
    keep_open,
    exit_if_never_read_input,
    always_exit,
};

enum class cursor_style : std::uint8_t
{
    automatic,
    beam,
    block,
    underline,
    double_underline,
    hollow_block,
    vintage,
};

// 光标真正画出来的三类外形。profile 里的 automatic / hollow_block / vintage
// 没有独立外形，解析时收敛到调用方给出的回退外形；此后所有 switch 只需处理
// 这三个值，不必再各自重复一遍七值映射。
enum class cursor_shape : std::uint8_t
{
    block,
    underline,
    beam,
};

[[nodiscard]] constexpr cursor_shape resolve_cursor_shape(cursor_style style, cursor_shape fallback) noexcept
{
    switch (style)
    {
    case cursor_style::block:
        return cursor_shape::block;
    case cursor_style::underline:
    case cursor_style::double_underline:
        return cursor_shape::underline;
    case cursor_style::beam:
        return cursor_shape::beam;
    case cursor_style::automatic:
    case cursor_style::hollow_block:
    case cursor_style::vintage:
    default:
        return fallback;
    }
}

enum class scrollbar_visibility : std::uint8_t
{
    auto_hide,
    always,
};

enum class right_click_action : std::uint8_t
{
    automatic,
    copy,
    paste,
    menu,
    none,
};

enum class hyperlink_modifier : std::uint8_t
{
    none,
    control,
    alt,
    shift,
};

enum class copy_line_ending : std::uint8_t
{
    crlf,
    lf,
};

inline constexpr std::int32_t default_scrollback_lines = 3000;
inline constexpr copy_line_ending default_copy_line_ending = copy_line_ending::crlf;
inline constexpr bell_mode default_bell_mode = bell_mode::visual;
inline constexpr std::uint8_t default_opacity = 255;
inline constexpr client_exit_policy default_exit_policy = client_exit_policy::always_exit;
struct unicode_range
{
    std::uint32_t first{};
    std::uint32_t last{};
};

struct font_fallback
{
    std::u16string family;
    unicode_range range{0, 0x10FFFF};
};

inline constexpr std::uint32_t max_font_fallbacks = 12;

struct font_fallback_list
{
    std::array<font_fallback, max_font_fallbacks> entries{};
    std::uint32_t count{};
};

inline font_fallback_list default_font_fallbacks()
{
    font_fallback_list list;
    list.entries[0] = font_fallback{u"Cascadia Mono"};
    list.count = 1;
    return list;
}
inline constexpr float default_font_size_dip = 16.0f;
inline constexpr cursor_style default_cursor_style = cursor_style::automatic;
inline constexpr scrollbar_visibility default_scrollbar_visibility = scrollbar_visibility::auto_hide;
inline constexpr std::uint32_t default_mouse_wheel_lines = 3;
inline constexpr right_click_action default_right_click_action = right_click_action::automatic;
inline constexpr bool default_uia_enabled = true;
inline constexpr bool default_tsf_enabled = true;
inline constexpr std::uint32_t default_cursor_blink_ms = 530;
inline constexpr std::uint32_t default_selection_auto_scroll_interval_ms = 40;
inline constexpr std::uint32_t default_selection_auto_scroll_edge_rows = 1;
inline constexpr std::uint32_t default_candidate_offset_cells = 2;
inline constexpr hyperlink_modifier default_hyperlink_modifier = hyperlink_modifier::control;

enum class backdrop_mode : std::uint8_t
{
    none,
    mica,
    acrylic,
};

inline constexpr backdrop_mode default_backdrop_mode = backdrop_mode::none;
inline constexpr console_palette default_palette = console_palette::campbell();
} // namespace corehost::config