#pragma once

#include "color_types.hpp"
#include "font_types.hpp"
#include "libinterop/render_geometry.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace corehost::config
{
using namespace std::string_view_literals;

enum class bell_mode : std::uint8_t
{
    off,
    visual,
};

enum class client_exit_policy : std::uint8_t
{
    none = 0,
    open_always = 1u << 0,
    open_on_error = 1u << 1,
    open_on_readed_input = 1u << 2,
};

[[nodiscard]] constexpr client_exit_policy operator|(client_exit_policy lhs, client_exit_policy rhs) noexcept
{
    return static_cast<client_exit_policy>(static_cast<std::uint8_t>(lhs) | static_cast<std::uint8_t>(rhs));
}

[[nodiscard]] constexpr client_exit_policy operator&(client_exit_policy lhs, client_exit_policy rhs) noexcept
{
    return static_cast<client_exit_policy>(static_cast<std::uint8_t>(lhs) & static_cast<std::uint8_t>(rhs));
}

[[nodiscard]] constexpr bool has_flag(client_exit_policy value, client_exit_policy flag) noexcept
{
    return (value & flag) == flag;
}

[[nodiscard]] constexpr bool is_abnormal_client_exit(std::uint32_t exit_code) noexcept
{
    // Any non-zero code is abnormal, including Ctrl+C (0xC000013A).
    return exit_code != 0;
}

[[nodiscard]] constexpr bool keeps_window_on_client_exit(client_exit_policy policy, bool abnormal_exit,
                                                         bool has_read_input) noexcept
{
    return has_flag(policy, client_exit_policy::open_always) ||
           (abnormal_exit && has_flag(policy, client_exit_policy::open_on_error)) ||
           (has_read_input && has_flag(policy, client_exit_policy::open_on_readed_input));
}

[[nodiscard]] inline bool parse_client_exit_policy(std::u16string_view value, client_exit_policy &result) noexcept
{
    static constexpr std::pair<std::u16string_view, client_exit_policy> names[]{
        {u"none"sv, client_exit_policy::none},
        {u"open_always"sv, client_exit_policy::open_always},
        {u"open_on_error"sv, client_exit_policy::open_on_error},
        {u"open_on_readed_input"sv, client_exit_policy::open_on_readed_input}};

    const auto trim = [](std::u16string_view token) noexcept {
        while (!token.empty() && (token.front() == u' ' || token.front() == u'\t'))
        {
            token.remove_prefix(1);
        }
        while (!token.empty() && (token.back() == u' ' || token.back() == u'\t'))
        {
            token.remove_suffix(1);
        }
        return token;
    };

    client_exit_policy parsed = client_exit_policy::none;
    bool any = false;
    std::size_t begin = 0;
    while (begin <= value.size())
    {
        const auto end = value.find_first_of(u"|,", begin);
        const auto token =
            trim(value.substr(begin, end == std::u16string_view::npos ? std::u16string_view::npos : end - begin));
        if (token.empty())
        {
            return false;
        }

        bool matched = false;
        for (const auto &[key, candidate] : names)
        {
            if (token == key)
            {
                parsed = static_cast<client_exit_policy>(static_cast<std::uint8_t>(parsed) |
                                                         static_cast<std::uint8_t>(candidate));
                matched = true;
                any = true;
                break;
            }
        }
        if (!matched)
        {
            return false;
        }
        if (end == std::u16string_view::npos)
        {
            break;
        }
        begin = end + 1;
    }

    if (!any)
    {
        return false;
    }
    result = parsed;
    return true;
}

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
inline constexpr client_exit_policy default_exit_policy =
    client_exit_policy::open_on_error | client_exit_policy::open_on_readed_input;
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
inline constexpr interop::dip default_font_size_dip = 16.0f;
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
    mica_alt,
    acrylic,
};

inline constexpr backdrop_mode default_backdrop_mode = backdrop_mode::none;

// 背景透明度 / backdrop 的生效范围。
// all：整个窗口；title：只作用于窗口客户区（标题栏保持系统默认）；
// content：只作用于终端内容区，行列号所在区域保持系统背景。
enum class surface_scope : std::uint8_t
{
    all,
    title,
    content,
};

inline constexpr surface_scope default_surface_scope = surface_scope::all;
inline constexpr console_palette default_palette = console_palette::campbell();
} // namespace corehost::config
