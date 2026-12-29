#pragma once

#include "config.hpp"
#include "color_types.hpp"
#include "utility/numeric.hpp"
#include "utility/abi_string.hpp"
#include "win32/registry_key.hpp"
#include "win32/string.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cwchar>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace corehost::config
{
using namespace std::string_view_literals;

// 十进制文本 → uint32：允许首尾空白；数字解析复用 utility::parse_integer，
// 因此与其它数值解析共享同一套溢出/非法字符判定。
[[nodiscard]] inline bool parse_decimal_u32(std::u16string_view raw, std::uint32_t &value) noexcept
{
    const auto first = raw.find_first_not_of(u" \t");
    if (first == std::u16string_view::npos)
    {
        return false;
    }
    const auto last = raw.find_last_not_of(u" \t");
    const auto parsed = utility::parse_integer<std::uint32_t>(raw.substr(first, last - first + 1));
    if (!parsed.has_value())
    {
        return false;
    }
    value = *parsed;
    return true;
}

class reader
{
  public:
    explicit reader(HKEY key) noexcept : key_{key}
    {
    }

    // 读取无符号 32 位整数。除 REG_DWORD 外也接受十进制 REG_SZ：
    // 注册表是给人/外部设置工具编辑的，regedit 新建值默认是 REG_SZ，
    // 枚举型设置本来也以文本存储。只接受纯十进制数字，其它类型/格式失败。
    bool dword(win32::u16cstring_view name, std::uint32_t &value) const noexcept
    {
        DWORD type = 0;
        DWORD size = sizeof(DWORD);
        DWORD raw = 0;
        const auto result = ::RegGetValueW(key_, nullptr, wide_name(name), RRF_RT_REG_DWORD, &type, &raw, &size);
        if (result == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(DWORD))
        {
            value = raw;
            return true;
        }
        return decimal_text(name, value);
    }

    bool text(win32::u16cstring_view name, std::u16string &value) const noexcept
    {
        DWORD type = 0;
        DWORD size = 0;
        auto result = ::RegGetValueW(key_, nullptr, wide_name(name), RRF_RT_REG_SZ, &type, nullptr, &size);
        if (result != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t))
        {
            return false;
        }
        std::vector<char16_t> buffer(size / sizeof(wchar_t));
        result = ::RegGetValueW(key_, nullptr, wide_name(name), RRF_RT_REG_SZ, &type,
                                reinterpret_cast<wchar_t *>(buffer.data()), &size);
        if (result != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t))
        {
            return false;
        }
        buffer.resize(size / sizeof(wchar_t));
        while (!buffer.empty() && buffer.back() == u'\0')
        {
            buffer.pop_back();
        }
        value.assign(buffer.begin(), buffer.end());
        return true;
    }

    bool boolean(win32::u16cstring_view name, bool &value) const noexcept
    {
        std::uint32_t raw = 0;
        if (!dword(name, raw))
        {
            return false;
        }
        value = raw != 0;
        return true;
    }

    bool float32(win32::u16cstring_view name, float &value) const noexcept
    {
        std::uint32_t raw = 0;
        if (!dword(name, raw))
        {
            return false;
        }
        value = std::bit_cast<float>(raw);
        return true;
    }

    template <typename E, std::size_t N>
    bool enumeration(win32::u16cstring_view name, const std::array<std::pair<std::u16string_view, E>, N> &values,
                     E &value) const noexcept
    {
        std::uint32_t numeric = 0;
        const bool numeric_ok = dword(name, numeric);
        std::u16string text_value;
        const bool text_ok = !numeric_ok && text(name, text_value);
        if (!numeric_ok && !text_ok)
        {
            return false;
        }
        for (const auto &[key, candidate] : values)
        {
            if (numeric_ok)
            {
                if (static_cast<std::uint32_t>(candidate) == numeric)
                {
                    value = candidate;
                    return true;
                }
            }
            else if (text_value == key)
            {
                value = candidate;
                return true;
            }
        }
        return false;
    }

    bool exit_policy(win32::u16cstring_view name, client_exit_policy &value) const noexcept
    {
        std::uint32_t numeric = 0;
        if (dword(name, numeric))
        {
            constexpr std::uint32_t known = static_cast<std::uint8_t>(client_exit_policy::open_always) |
                                            static_cast<std::uint8_t>(client_exit_policy::open_on_error) |
                                            static_cast<std::uint8_t>(client_exit_policy::open_on_readed_input);
            if ((numeric & ~known) != 0)
            {
                return false;
            }
            value = static_cast<client_exit_policy>(numeric);
            return true;
        }

        std::u16string text_value;
        if (!text(name, text_value))
        {
            return false;
        }
        return parse_client_exit_policy(text_value, value);
    }

  private:
    const wchar_t *wide_name(win32::u16cstring_view name) const noexcept
    {
        return utility::as_win32_c_str(name);
    }

    // 十进制 REG_SZ → uint32。
    bool decimal_text(win32::u16cstring_view name, std::uint32_t &value) const noexcept
    {
        std::u16string raw;
        return text(name, raw) && parse_decimal_u32(raw, value);
    }

    HKEY key_{};
};
inline bool read_signed(const reader &source, win32::u16cstring_view name, std::int32_t &target) noexcept
{
    std::uint32_t bits = 0;
    if (!source.dword(name, bits))
    {
        return false;
    }
    target = std::bit_cast<std::int32_t>(bits);
    return true;
}

inline void copy_color(const reader &source, win32::u16cstring_view name, console_color &target) noexcept
{
    std::uint32_t raw = 0;
    if (!source.dword(name, raw))
    {
        return;
    }
    target = console_color{static_cast<std::uint8_t>((raw >> 16) & 0xFF), static_cast<std::uint8_t>((raw >> 8) & 0xFF),
                           static_cast<std::uint8_t>(raw & 0xFF)};
}

inline void read_axes(const reader &source, win32::u16cstring_view prefix, std::array<font_axis, 5> &axes) noexcept
{
    static constexpr std::array<std::u16string_view, 5> names{u"weight", u"width", u"italic", u"slant",
                                                              u"optical_size"};
    std::u16string key{prefix};
    key.reserve(prefix.size() + 16);
    key.push_back(L'.');
    const auto base_size = key.size();
    for (std::size_t index = 0; index < names.size(); ++index)
    {
        key.resize(base_size);
        key.append(names[index]);
        source.float32(key, axes[index].value);
    }
}

// Appends `suffix` to `prefix` in `key` and returns the resulting view. A free
// helper instead of a capturing closure, so the long call list below reads the
// same while carrying an explicit `key` scratch buffer.
[[nodiscard]] inline win32::u16cstring_view make_key(std::u16string &key, win32::u16cstring_view prefix,
                                                     win32::u16cstring_view suffix) noexcept
{
    key.resize(prefix.size());
    key.append(suffix);
    return key;
}

inline void read_scheme(const reader &source, win32::u16cstring_view prefix, color_scheme &scheme) noexcept
{
    std::u16string key{prefix};
    key.reserve(prefix.size() + 32);
    copy_color(source, make_key(key, prefix, u"foreground"), scheme.foreground);
    copy_color(source, make_key(key, prefix, u"background"), scheme.background);
    copy_color(source, make_key(key, prefix, u"selection_background"), scheme.selection_background);
    copy_color(source, make_key(key, prefix, u"underline"), scheme.underline);
    copy_color(source, make_key(key, prefix, u"cursor"), scheme.cursor);
    copy_color(source, make_key(key, prefix, u"hyperlink"), scheme.hyperlink);
    copy_color(source, make_key(key, prefix, u"scrollbar"), scheme.scrollbar);
    copy_color(source, make_key(key, prefix, u"scrollbar_background"), scheme.scrollbar_background);
    source.enumeration(make_key(key, prefix, u"selection_foreground"),
                       std::array{std::pair{u"background"sv, selection_foreground::background},
                                  std::pair{u"reverse"sv, selection_foreground::reverse}},
                       scheme.selection_foreground_mode);
    source.enumeration(make_key(key, prefix, u"cursor_text"),
                       std::array{std::pair{u"background"sv, cursor_text_mode::background},
                                  std::pair{u"reverse"sv, cursor_text_mode::reverse}},
                       scheme.cursor_text);
    source.float32(make_key(key, prefix, u"faint_opacity"), scheme.faint_opacity);
    source.enumeration(make_key(key, prefix, u"palette.faint"),
                       std::array{std::pair{u"blend_background"sv, faint_mode::blend_background},
                                  std::pair{u"alpha"sv, faint_mode::alpha}},
                       scheme.palette.faint);

    static constexpr std::array<std::u16string_view, 16> ansi_names{
        u"black",        u"red",           u"green",       u"yellow",         u"blue",
        u"magenta",      u"cyan",          u"white",       u"bright_black",   u"bright_red",
        u"bright_green", u"bright_yellow", u"bright_blue", u"bright_magenta", u"bright_cyan",
        u"bright_white",
    };
    for (std::size_t index = 0; index < ansi_names.size(); ++index)
    {
        key.resize(prefix.size());
        key.append(u"palette.ansi.");
        key.append(ansi_names[index]);
        copy_color(source, key, scheme.ansi[index]);
    }
    scheme.palette.indexed = scheme.ansi;
    scheme.palette.default_foreground = scheme.foreground;
    scheme.palette.default_background = scheme.background;
}

inline void split_fallbacks(std::u16string_view value, font_fallback_list &list) noexcept
{
    list = {};
    std::size_t start = 0;
    while (start <= value.size() && list.count < max_font_fallbacks)
    {
        const auto end = value.find(u'|', start);
        const auto part = value.substr(start, end == std::u16string_view::npos ? value.size() - start : end - start);
        if (!part.empty())
        {
            auto &entry = list.entries[static_cast<std::size_t>(list.count++)];
            entry.family.assign(part);
        }
        if (end == std::u16string_view::npos)
        {
            break;
        }
        start = end + 1;
    }
}

inline void read_fallbacks(const reader &source, const corehost_config &defaults, font_fallback_list &list) noexcept
{
    std::u16string text;
    if (!source.text(u"font.family_fallback_list", text))
    {
        return;
    }
    split_fallbacks(text, list);
    for (std::uint32_t index = 0; index < list.count; ++index)
    {
        auto &entry = list.entries[static_cast<std::size_t>(index)];
        entry.range = defaults.font.family_fallback_list.entries[0].range;
        std::u16string range_key = entry.family;
        range_key.append(u".range_first");
        std::uint32_t first = 0;
        if (source.dword(range_key, first))
        {
            entry.range.first = first;
        }
        range_key.resize(entry.family.size());
        range_key.append(u".range_last");
        std::uint32_t last = 0;
        if (source.dword(range_key, last))
        {
            entry.range.last = last;
        }
        if (entry.range.last < entry.range.first)
        {
            entry.range.last = entry.range.first;
        }
    }
}

inline constexpr auto language_values = std::array{
    std::pair{u"none"sv, language::none},
    std::pair{u"simplified_chinese"sv, language::simplified_chinese},
    std::pair{u"traditional_chinese"sv, language::traditional_chinese},
    std::pair{u"english"sv, language::english},
    std::pair{u"japanese"sv, language::japanese},
    std::pair{u"korean"sv, language::korean},
    std::pair{u"german"sv, language::german},
    std::pair{u"french"sv, language::french},
    std::pair{u"spanish"sv, language::spanish},
    std::pair{u"italian"sv, language::italian},
    std::pair{u"portuguese"sv, language::portuguese},
    std::pair{u"brazilian_portuguese"sv, language::brazilian_portuguese},
    std::pair{u"russian"sv, language::russian},
    std::pair{u"polish"sv, language::polish},
    std::pair{u"turkish"sv, language::turkish},
    std::pair{u"dutch"sv, language::dutch},
    std::pair{u"hindi"sv, language::hindi},
    std::pair{u"bengali"sv, language::bengali},
    std::pair{u"arabic"sv, language::arabic},
    std::pair{u"urdu"sv, language::urdu},
    std::pair{u"indonesian"sv, language::indonesian},
    std::pair{u"vietnamese"sv, language::vietnamese},
    std::pair{u"marathi"sv, language::marathi},
    std::pair{u"telugu"sv, language::telugu},
    std::pair{u"tamil"sv, language::tamil},
    std::pair{u"gujarati"sv, language::gujarati},
    std::pair{u"punjabi"sv, language::punjabi},
    std::pair{u"persian"sv, language::persian},
    std::pair{u"pashto"sv, language::pashto},
    std::pair{u"hausa"sv, language::hausa},
    std::pair{u"swahili"sv, language::swahili},
    std::pair{u"thai"sv, language::thai},
    std::pair{u"malay"sv, language::malay},
    std::pair{u"filipino"sv, language::filipino},
};

inline language load_language_from_registry() noexcept
{
    const auto key = win32::registry_key{win32::open_noexcept, win32::predefined_key::hkcu, u"Software\\CoreHost"};
    if (!key.valid())
    {
        return language::none;
    }

    language value = language::none;
    const auto source = reader{key.get()};
    source.enumeration(u"localization.language", language_values, value);
    return value;
}

inline corehost_config load_config_from_registry() noexcept
{
    constexpr auto surface_scope_values =
        std::array{std::pair{u"all"sv, surface_scope::all}, std::pair{u"title"sv, surface_scope::title},
                   std::pair{u"content"sv, surface_scope::content}};
    const auto defaults = corehost_config{};
    auto config = defaults;
    const auto key = win32::registry_key{win32::open_noexcept, win32::predefined_key::hkcu, u"Software\\CoreHost"};
    if (!key.valid())
    {
        return config;
    }
    const auto source = reader{key.get()};

    source.enumeration(u"localization.language", language_values, config.language);

    source.enumeration(u"console.text_measurement",
                       std::array{std::pair{u"console"sv, text_measurement::console},
                                  std::pair{u"graphemes"sv, text_measurement::graphemes},
                                  std::pair{u"wcswidth"sv, text_measurement::wcswidth}},
                       config.console.text_measurement);
    source.dword(u"console.start_acp", config.console.start_acp);
    source.dword(u"console.initial_cols", config.console.initial_cols);
    source.dword(u"console.initial_rows", config.console.initial_rows);
    source.boolean(u"console.ambiguous_is_wide", config.console.ambiguous_is_wide);

    source.enumeration(u"color.dark_light",
                       std::array{std::pair{u"light"sv, theme_mode::light}, std::pair{u"dark"sv, theme_mode::dark},
                                  std::pair{u"auto"sv, theme_mode::auto_mode}},
                       config.color.mode);
    read_scheme(source, u"color.light.", config.color.light);
    read_scheme(source, u"color.dark.", config.color.dark);

    source.text(u"background.image", config.background.image);
    source.float32(u"background.image_opacity", config.background.image_opacity);
    source.enumeration(u"background.scope", surface_scope_values, config.background.scope);

    source.enumeration(u"cursor.style",
                       std::array{std::pair{u"automatic"sv, cursor_style::automatic},
                                  std::pair{u"beam"sv, cursor_style::beam}, std::pair{u"block"sv, cursor_style::block},
                                  std::pair{u"underline"sv, cursor_style::underline},
                                  std::pair{u"double_underline"sv, cursor_style::double_underline},
                                  std::pair{u"hollow_block"sv, cursor_style::hollow_block},
                                  std::pair{u"vintage"sv, cursor_style::vintage}},
                       config.cursor.style);
    source.boolean(u"cursor.blink", config.cursor.blink);
    source.dword(u"cursor.blink_rate", config.cursor.blink_rate);

    read_fallbacks(source, defaults, config.font.family_fallback_list);
    source.float32(u"font.size", config.font.size);
    source.text(u"font.lang_id", config.font.lang_id);
    source.boolean(u"font.color_emoji_enable", config.font.color_emoji);
    read_axes(source, u"font.variation", config.font.variation);
    read_axes(source, u"font.variation_bold", config.font.variation_bold);
    read_axes(source, u"font.variation_italic", config.font.variation_italic);
    read_axes(source, u"font.variation_bold_italic", config.font.variation_bold_italic);

    source.boolean(u"text.bold_is_bright", config.text.bold_is_bright);
    source.enumeration(u"text.underline_style",
                       std::array{std::pair{u"none"sv, text_underline_style::none},
                                  std::pair{u"single"sv, text_underline_style::single},
                                  std::pair{u"double"sv, text_underline_style::double_underline},
                                  std::pair{u"curl"sv, text_underline_style::curl},
                                  std::pair{u"dotted"sv, text_underline_style::dotted},
                                  std::pair{u"dashed"sv, text_underline_style::dashed}},
                       config.text.underline);
    source.enumeration(u"text.strikethrough_style",
                       std::array{std::pair{u"none"sv, text_strikethrough_style::none},
                                  std::pair{u"single"sv, text_strikethrough_style::single},
                                  std::pair{u"double"sv, text_strikethrough_style::double_underline}},
                       config.text.strikethrough);
    source.boolean(u"text.blink_enable", config.text.blink_enable);

    source.boolean(u"mouse.hide_while_typing", config.mouse.hide_while_typing);
    source.enumeration(u"mouse.shift_capture",
                       std::array{std::pair{u"never"sv, mouse_shift_capture::never},
                                  std::pair{u"false"sv, mouse_shift_capture::never},
                                  std::pair{u"always"sv, mouse_shift_capture::always},
                                  std::pair{u"true"sv, mouse_shift_capture::always},
                                  std::pair{u"shift"sv, mouse_shift_capture::shift}},
                       config.mouse.shift_capture);
    source.dword(u"mouse.scroll_multiplier", config.mouse.scroll_multiplier);
    source.enumeration(u"mouse.selection_mode",
                       std::array{std::pair{u"line"sv, mouse_selection_mode::line},
                                  std::pair{u"block"sv, mouse_selection_mode::block},
                                  std::pair{u"disable"sv, mouse_selection_mode::disable}},
                       config.mouse.selection_mode);
    source.boolean(u"mouse.selection_copy_on_select", config.mouse.selection_copy_on_select);
    source.boolean(u"mouse.selection_double_click", config.mouse.selection_double_click);
    source.boolean(u"mouse.selection_triple_click", config.mouse.selection_triple_click);
    source.boolean(u"mouse.selection_trim_block", config.mouse.selection_trim_block);
    source.enumeration(u"mouse.right_click_action",
                       std::array{std::pair{u"automatic"sv, right_click_action::automatic},
                                  std::pair{u"copy"sv, right_click_action::copy},
                                  std::pair{u"paste"sv, right_click_action::paste},
                                  std::pair{u"none"sv, right_click_action::none}},
                       config.mouse.right_click);
    source.boolean(u"mouse.middle_click_paste", config.mouse.middle_click_paste);

    constexpr auto policy_values =
        std::array{std::pair{u"deny"sv, clipboard_policy::deny}, std::pair{u"allow"sv, clipboard_policy::allow}};
    source.enumeration(u"clipboard.read_policy", policy_values, config.clipboard.read_policy);
    source.enumeration(u"clipboard.write_policy", policy_values, config.clipboard.write_policy);
    source.enumeration(u"clipboard.selection_policy", policy_values, config.clipboard.selection_policy);
    source.dword(u"clipboard.paste_max_size", config.clipboard.paste_max_size);
    source.enumeration(u"clipboard.copy_format",
                       std::array{std::pair{u"text"sv, clipboard_format::text},
                                  std::pair{u"html"sv, clipboard_format::html},
                                  std::pair{u"rtf"sv, clipboard_format::rtf}},
                       config.clipboard.copy_format);
    source.boolean(u"clipboard.large_paste_warning", config.clipboard.large_paste_warning);
    source.boolean(u"clipboard.multi_line_paste_confirm", config.clipboard.multi_line_paste_confirm);
    source.boolean(u"clipboard.bracketed_paste_enable", config.clipboard.bracketed_paste);

    source.boolean(u"hyperlink.enable", config.hyperlink.enable);
    source.enumeration(u"hyperlink.underline_style",
                       std::array{std::pair{u"none"sv, text_underline_style::none},
                                  std::pair{u"single"sv, text_underline_style::single},
                                  std::pair{u"double"sv, text_underline_style::double_underline},
                                  std::pair{u"dotted"sv, text_underline_style::dotted},
                                  std::pair{u"dashed"sv, text_underline_style::dashed}},
                       config.hyperlink.underline);
    source.enumeration(u"hyperlink.open_policy",
                       std::array{std::pair{u"allow"sv, hyperlink_open_policy::allow},
                                  std::pair{u"deny"sv, hyperlink_open_policy::deny}},
                       config.hyperlink.open_policy);
    source.boolean(u"hyperlink.ctrl_click", config.hyperlink.ctrl_click);
    source.enumeration(
        u"hyperlink.modifier",
        std::array{std::pair{u"none"sv, hyperlink_modifier::none}, std::pair{u"control"sv, hyperlink_modifier::control},
                   std::pair{u"alt"sv, hyperlink_modifier::alt}, std::pair{u"shift"sv, hyperlink_modifier::shift}},
        config.hyperlink.modifier);

    source.boolean(u"title.force_corehost", config.title.force_corehost);
    source.enumeration(u"window.launch_mode",
                       std::array{std::pair{u"automatic"sv, launch_mode::automatic},
                                  std::pair{u"default"sv, launch_mode::automatic},
                                  std::pair{u"maximized"sv, launch_mode::maximized},
                                  std::pair{u"fullscreen"sv, launch_mode::fullscreen}},
                       config.window_behavior.launch);
    read_signed(source, u"window.position_x", config.window_behavior.position_x);
    read_signed(source, u"window.position_y", config.window_behavior.position_y);
    source.boolean(u"window.shadow", config.window_behavior.shadow);
    source.boolean(u"window.allow_move_resize", config.window_behavior.allow_move_resize);

    read_signed(source, u"scrollback.lines", config.scrollback.lines);
    source.boolean(u"scrollback.smooth", config.scrollback.smooth);
    source.boolean(u"scrollback.scroll_on_output", config.scrollback.scroll_on_output);
    source.boolean(u"scrollback.scroll_to_bottom_on_input", config.scrollback.scroll_to_bottom_on_input);
    source.dword(u"scrollback.animation_duration", config.scrollback.animation_duration);
    source.float32(u"scrollback.width", config.scrollback.width);

    source.enumeration(
        u"bell.mode",
        std::array{std::pair{u"none"sv, bell_mode_full::none}, std::pair{u"auditory"sv, bell_mode_full::auditory},
                   std::pair{u"visual"sv, bell_mode_full::visual}, std::pair{u"window"sv, bell_mode_full::window},
                   std::pair{u"taskbar"sv, bell_mode_full::taskbar}},
        config.bell.mode);

    source.boolean(u"notification.enable", config.notification.enable);
    source.enumeration(u"notification.policy", policy_values, config.notification.policy);
    source.boolean(u"notification.sound", config.notification.sound);
    source.boolean(u"notification.only_when_unfocused", config.notification.only_when_unfocused);

    source.enumeration(u"progress.display",
                       std::array{std::pair{u"none"sv, progress_display::none},
                                  std::pair{u"tab"sv, progress_display::tab},
                                  std::pair{u"taskbar"sv, progress_display::taskbar}},
                       config.progress.display);
    source.boolean(u"progress.allow_program", config.progress.allow_program);

    source.text(u"launch.default_shell_path", config.launch.default_shell_path);
    source.text(u"launch.default_shell_title", config.launch.default_shell_title);

    source.text(u"term.term_name", config.term.name);
    source.text(u"term.colorterm", config.term.colorterm);
    source.text(u"term.term_program", config.term.program);
    source.text(u"term.term_program_version", config.term.program_version);

    source.boolean(u"graphics.sixel_enable", config.graphics.sixel);
    source.boolean(u"graphics.kitty_enable", config.graphics.kitty);
    source.boolean(u"graphics.iterm2_enable", config.graphics.iterm2);
    source.boolean(u"graphics.unicode_placeholder", config.graphics.unicode_placeholder);
    source.boolean(u"graphics.confirm_large_image", config.graphics.confirm_large_image);
    source.enumeration(u"graphics.file_path_policy",
                       std::array{std::pair{u"deny"sv, graphics_file_policy::deny},
                                  std::pair{u"allow"sv, graphics_file_policy::allow}},
                       config.graphics.file_path_policy);

    source.dword(u"render.frame_rate_limit", config.render.frame_rate_limit);
    source.enumeration(
        u"render.colorspace",
        std::array{std::pair{u"srgb"sv, colorspace_mode::srgb}, std::pair{u"bt2020"sv, colorspace_mode::bt2020}},
        config.render.colorspace);
    source.boolean(u"render.retro_effect", config.render.retro_effect);
    source.boolean(u"render.use_warp", config.render.use_warp);
    source.boolean(u"render.suspend_gpu_on_minimize", config.render.suspend_gpu_on_minimize);

    source.boolean(u"ime.tsf_enabled", config.ime.tsf_enabled);
    source.dword(u"ime.candidate_offset_cells", config.ime.candidate_offset_cells);

    source.enumeration(u"window.backdrop",
                       std::array{std::pair{u"none"sv, backdrop_mode::none}, std::pair{u"mica"sv, backdrop_mode::mica},
                                  std::pair{u"mica_alt"sv, backdrop_mode::mica_alt},
                                  std::pair{u"acrylic"sv, backdrop_mode::acrylic}},
                       config.window_behavior.backdrop);
    source.enumeration(u"window.backdrop_scope", surface_scope_values, config.window_behavior.backdrop_scope);
    std::uint32_t opacity = 0;
    if (source.dword(u"window.opacity", opacity) && opacity <= 255)
    {
        config.window_behavior.opacity = static_cast<std::uint8_t>(opacity);
    }
    source.enumeration(u"window.opacity_scope", surface_scope_values, config.window_behavior.opacity_scope);
    source.enumeration(u"window.scrollbar",
                       std::array{std::pair{u"auto_hide"sv, scrollbar_visibility::auto_hide},
                                  std::pair{u"always"sv, scrollbar_visibility::always}},
                       config.window_behavior.scrollbar);
    source.exit_policy(u"window.exit_policy", config.window_behavior.exit_policy);

    source.dword(u"mouse.selection_auto_scroll_interval_ms", config.mouse.selection_auto_scroll_interval_ms);
    source.dword(u"mouse.selection_auto_scroll_edge_rows", config.mouse.selection_auto_scroll_edge_rows);

    source.enumeration(
        u"clipboard.copy_line_ending",
        std::array{std::pair{u"crlf"sv, copy_line_ending::crlf}, std::pair{u"lf"sv, copy_line_ending::lf}},
        config.clipboard.copy_ending);

    source.boolean(u"accessibility.uia_enable", config.accessibility.uia_enable);
    source.dword(u"accessibility.high_contrast", config.accessibility.high_contrast);
    source.boolean(u"accessibility.reduce_motion", config.accessibility.reduce_motion);

    return config;
}
} // namespace corehost::config
