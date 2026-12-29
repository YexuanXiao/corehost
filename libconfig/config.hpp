#pragma once

#include "console_config.hpp"
#include "color_types.hpp"
#include "font_types.hpp"
#include "language.hpp"
#include "window_types.hpp"
#include "libinterop/render_geometry.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

// Complete configuration schema derived from 配置.txt. The active window/console
// objects remain the compatibility subset used by the current implementation;
// corehost_config aggregates them with the remaining documented groups.
namespace corehost::config
{
enum class theme_mode : std::uint8_t
{
    light,
    dark,
    auto_mode,
};

[[nodiscard]] constexpr bool theme_is_dark(theme_mode mode, bool fallback_dark) noexcept
{
    return mode == theme_mode::dark || (mode == theme_mode::auto_mode && fallback_dark);
}

enum class selection_foreground : std::uint8_t
{
    background,
    reverse,
};

enum class cursor_text_mode : std::uint8_t
{
    background,
    reverse,
};

enum class text_underline_style : std::uint8_t
{
    none,
    single,
    double_underline,
    curl,
    dotted,
    dashed,
};

enum class text_strikethrough_style : std::uint8_t
{
    none,
    single,
    double_underline,
};

enum class launch_mode : std::uint8_t
{
    automatic,
    maximized,
    fullscreen,
};

enum class mouse_selection_mode : std::uint8_t
{
    line,
    block,
    disable,
};

enum class mouse_shift_capture : std::uint8_t
{
    never,
    always,
    shift,
};

enum class bell_mode_full : std::uint8_t
{
    none,
    auditory,
    visual,
    window,
    taskbar,
};

enum class clipboard_policy : std::uint8_t
{
    deny,
    allow,
};

enum class clipboard_format : std::uint8_t
{
    text,
    html,
    rtf,
};

enum class hyperlink_open_policy : std::uint8_t
{
    allow,
    deny,
};

enum class colorspace_mode : std::uint8_t
{
    srgb,
    bt2020,
};

enum class progress_display : std::uint8_t
{
    none,
    tab,
    taskbar,
};

enum class graphics_file_policy : std::uint8_t
{
    deny,
    allow,
};

// 成员按对齐从大到小排列：array<console_color,16>（对齐 1，48 字节）→
// console_palette（对齐 1，51 字节）→ console_color（对齐 1）→ 枚举（对齐 1）
// → float（对齐 4）。console_scheme 前置字节块后，float 落到 4 字节边界，
// 尾部只补到 4 的倍数。
struct color_scheme
{
    std::array<console_color, 16> ansi{};
    console_palette palette{};
    console_color foreground{};
    console_color background{};
    console_color selection_background{};
    console_color underline{};
    console_color cursor{};
    console_color hyperlink{};
    console_color scrollbar{};
    console_color scrollbar_background{};
    selection_foreground selection_foreground_mode{selection_foreground::background};
    cursor_text_mode cursor_text{};
    interop::render faint_opacity{0.5f};
};

struct color_config
{
    color_scheme light{};
    color_scheme dark{};
    theme_mode mode{theme_mode::auto_mode};
};

// float（对齐 4）放在 u16string（对齐 8）之后：先在末字节块内放 float，
// 再把字符串放在前面，尾部只补到 8 的倍数。
struct background_config
{
    std::u16string image;
    interop::render image_opacity{1.0f};
    surface_scope scope{default_surface_scope};
};

// 断言字段顺序与紧凑性（float 紧随字符串之后、无额外填充），而不是写死
// 具体字节数：std::u16string 的大小取决于标准库配置（Debug/ASan 下是 40 字节，
// Release 下是 32 字节），写死会在 Debug 构建里失败。
static_assert(offsetof(background_config, image_opacity) == sizeof(std::u16string));
static_assert(offsetof(background_config, scope) == sizeof(std::u16string) + sizeof(float));
static_assert(sizeof(background_config) <= sizeof(std::u16string) + 2 * sizeof(float) + alignof(background_config));

struct cursor_config
{
    std::uint32_t blink_rate{530};
    cursor_style style{cursor_style::automatic};
    bool blink{true};
};

// 对齐：font_fallback_list(8) → u16string(8) → array<font_axis,5>(4) → float(4) → bool(1)。
struct font_config
{
    font_fallback_list family_fallback_list{default_font_fallbacks()};
    std::u16string lang_id{};
    std::array<font_axis, 5> variation{default_font_variation()};
    std::array<font_axis, 5> variation_bold{default_font_variation_bold()};
    std::array<font_axis, 5> variation_italic{default_font_variation_italic()};
    std::array<font_axis, 5> variation_bold_italic{default_font_variation_bold_italic()};
    interop::dip size{16.0f};
    bool color_emoji{true};
};

// 全部 1 字节对齐成员，顺序不影响大小，保持语义分组。
struct text_style_config
{
    bool bold_is_bright{};
    text_underline_style underline{text_underline_style::single};
    text_strikethrough_style strikethrough{text_strikethrough_style::single};
    bool blink_enable{};
};

// 对齐：int32_t(4) → 枚举(1) → bool(1)。两个坐标先放，尾部剩 1 字节的枚举
// 与 5 个 bool。
struct window_behavior_config
{
    std::int32_t position_x{};
    std::int32_t position_y{};
    launch_mode launch{launch_mode::automatic};
    backdrop_mode backdrop{default_backdrop_mode};
    scrollbar_visibility scrollbar{default_scrollbar_visibility};
    client_exit_policy exit_policy{default_exit_policy};
    surface_scope backdrop_scope{default_surface_scope};
    surface_scope opacity_scope{default_surface_scope};
    bool shadow{true};
    bool allow_move_resize{true};
    std::uint8_t opacity{default_opacity};
};

// 对齐：uint32_t(4) → 枚举(1) → bool(1)。三个 uint32_t 放最前面，避免
// 中间插入 1 字节成员产生 3 字节填充。
struct mouse_config
{
    std::uint32_t scroll_multiplier{default_mouse_wheel_lines};
    std::uint32_t selection_auto_scroll_interval_ms{default_selection_auto_scroll_interval_ms};
    std::uint32_t selection_auto_scroll_edge_rows{default_selection_auto_scroll_edge_rows};
    mouse_shift_capture shift_capture{mouse_shift_capture::shift};
    mouse_selection_mode selection_mode{mouse_selection_mode::line};
    right_click_action right_click{right_click_action::automatic};
    bool hide_while_typing{};
    bool selection_copy_on_select{};
    bool selection_double_click{true};
    bool selection_triple_click{true};
    bool selection_trim_block{};
    bool middle_click_paste{};
};

// 对齐：uint32_t(4) → 枚举(1) → bool(1)。仅一个 uint32_t，放在最前即最小。
struct clipboard_config
{
    std::uint32_t paste_max_size{};
    clipboard_policy read_policy{clipboard_policy::allow};
    clipboard_policy write_policy{clipboard_policy::allow};
    clipboard_policy selection_policy{clipboard_policy::deny};
    clipboard_format copy_format{clipboard_format::text};
    copy_line_ending copy_ending{default_copy_line_ending};
    bool large_paste_warning{};
    bool multi_line_paste_confirm{};
    bool bracketed_paste{true};
};

static_assert(sizeof(clipboard_config) == 12);

// 全部 1 字节对齐成员。
struct hyperlink_config
{
    bool enable{true};
    text_underline_style underline{text_underline_style::single};
    hyperlink_open_policy open_policy{hyperlink_open_policy::allow};
    bool ctrl_click{true};
    hyperlink_modifier modifier{default_hyperlink_modifier};
};

struct title_config
{
    bool force_corehost{};
};

// 对齐：int32_t(4) → uint32_t(4) → float(4) → bool(1)。
struct scrollback_config
{
    std::int32_t lines{3000};
    std::uint32_t animation_duration{};
    interop::dip width{16.0f};
    bool smooth{};
    bool scroll_on_output{true};
    bool scroll_to_bottom_on_input{true};
};

struct bell_config
{
    bell_mode_full mode{bell_mode_full::visual};
};

struct notification_config
{
    bool enable{};
    clipboard_policy policy{clipboard_policy::deny};
    bool sound{};
    bool only_when_unfocused{true};
};

struct progress_config
{
    progress_display display{progress_display::none};
    bool allow_program{};
};

// u16string 对齐 8，四个连续放置即可，尾部不留填充。
struct term_config
{
    std::u16string name{u"corehost"};
    std::u16string colorterm{u"true"};
    std::u16string program{u"corehost"};
    std::u16string program_version{};
};

// 启动配置：默认 shell 的路径与窗口标题。留空表示"未配置"，交由注册表/系统探测。
struct launch_config
{
    std::u16string default_shell_path{};
    std::u16string default_shell_title{};
};

struct graphics_config
{
    bool sixel{true};
    bool kitty{};
    bool iterm2{};
    bool unicode_placeholder{};
    bool confirm_large_image{};
    graphics_file_policy file_path_policy{graphics_file_policy::deny};
};

struct render_config
{
    std::uint32_t frame_rate_limit{};
    colorspace_mode colorspace{colorspace_mode::srgb};
    bool retro_effect{};
    bool use_warp{};
    bool suspend_gpu_on_minimize{false};
};

struct ime_config
{
    std::uint32_t candidate_offset_cells{2};
    bool tsf_enabled{true};
};

static_assert(sizeof(ime_config) == 8);

struct accessibility_config
{
    std::uint32_t high_contrast{};
    bool uia_enable{true};
    bool reduce_motion{};
};

static_assert(sizeof(accessibility_config) == 8);

inline color_scheme campbell_scheme()
{
    color_scheme result;
    const auto palette = console_palette::campbell();
    result.ansi = palette.indexed;
    result.palette = palette;
    result.foreground = palette.default_foreground;
    result.background = palette.default_background;
    result.selection_background = console_color{0x26, 0x4F, 0x78};
    result.underline = palette.default_foreground;
    result.cursor = palette.default_foreground;
    result.hyperlink = console_color{0x3B, 0x78, 0xFF};
    result.scrollbar = console_color{0x9A, 0x9A, 0x9A};
    result.scrollbar_background = console_color{0x30, 0x30, 0x30};
    return result;
}

inline color_scheme one_half_light_scheme()
{
    // One Half Light 的色相，按 WCAG 对比度重新压暗：前景/普通色 ≥ 4.5:1，
    // 亮色也不低于 4.5:1（背景 #FAFAFA）。原版黄/青/亮色在浅底上只有 2~3:1。
    color_scheme result;
    result.foreground = console_color{0x38, 0x3A, 0x42};
    result.background = console_color{0xFA, 0xFA, 0xFA};
    result.selection_background = console_color{0xD0, 0xD0, 0xD0};
    result.underline = result.foreground;
    result.cursor = console_color{0x3B, 0x57, 0xE0};
    result.hyperlink = console_color{0x00, 0x6A, 0x93};
    result.scrollbar = console_color{0x76, 0x76, 0x76};
    result.scrollbar_background = console_color{0xE0, 0xE0, 0xE0};
    result.ansi = {
        console_color{0x38, 0x3A, 0x42}, console_color{0xA5, 0x3E, 0x35}, console_color{0x35, 0x6C, 0x35},
        console_color{0x81, 0x58, 0x01}, console_color{0x01, 0x66, 0x92}, console_color{0xA3, 0x25, 0xA2},
        console_color{0x06, 0x69, 0x7D}, console_color{0x60, 0x60, 0x60}, console_color{0x4F, 0x52, 0x5E},
        console_color{0xB4, 0x57, 0x5E}, console_color{0x60, 0x7B, 0x4D}, console_color{0x86, 0x71, 0x48},
        console_color{0x43, 0x78, 0xA5}, console_color{0x99, 0x5C, 0xAA}, console_color{0x3B, 0x7D, 0x86},
        console_color{0x73, 0x73, 0x73},
    };
    result.palette.indexed = result.ansi;
    result.palette.default_foreground = result.foreground;
    result.palette.default_background = result.background;
    return result;
}

inline color_config default_color_config()
{
    return color_config{
        .light = one_half_light_scheme(),
        .dark = campbell_scheme(),
        .mode = theme_mode::auto_mode,
    };
}

// 尺寸回归保护：重排后各结构体都不应超过这些值。
static_assert(sizeof(cursor_config) == 8);
static_assert(sizeof(window_behavior_config) <= 24);
static_assert(sizeof(mouse_config) == 24);
static_assert(sizeof(scrollback_config) == 16);
static_assert(sizeof(console_config) == 16);

// 成员按各自对齐从大到小聚合：对齐 8 的 term/background/font/color 在最前，
// 之后是对齐 4 的 console/scrollback/render/ime/accessibility，最后是
// 对齐 1 的小结构体，避免尾部出现大块填充。
struct corehost_config
{
    language language{language::none};
    term_config term;
    launch_config launch;
    background_config background;
    font_config font;
    color_config color{default_color_config()};
    console_config console;
    scrollback_config scrollback;
    render_config render;
    ime_config ime;
    accessibility_config accessibility;
    cursor_config cursor;
    window_behavior_config window_behavior;
    mouse_config mouse;
    clipboard_config clipboard;
    text_style_config text;
    hyperlink_config hyperlink;
    title_config title;
    bell_config bell;
    notification_config notification;
    progress_config progress;
    graphics_config graphics;
};

[[nodiscard]] constexpr bool keeps_window_on_client_exit(const corehost_config &config, bool abnormal_exit,
                                                         bool has_read_input) noexcept
{
    const auto policy = config.window_behavior.exit_policy;
    return has_flag(policy, client_exit_policy::open_always) ||
           (abnormal_exit && has_flag(policy, client_exit_policy::open_on_error)) ||
           (has_read_input && has_flag(policy, client_exit_policy::open_on_readed_input));
}

[[nodiscard]] constexpr bool may_keep_window_on_client_exit(const corehost_config &config) noexcept
{
    const auto policy = config.window_behavior.exit_policy;
    return has_flag(policy, client_exit_policy::open_always) || has_flag(policy, client_exit_policy::open_on_error) ||
           has_flag(policy, client_exit_policy::open_on_readed_input);
}

inline bool clipboard_read_allowed(const corehost_config &config) noexcept
{
    return config.clipboard.read_policy == clipboard_policy::allow;
}

inline bool clipboard_write_allowed(const corehost_config &config) noexcept
{
    return config.clipboard.write_policy == clipboard_policy::allow;
}

inline bool clipboard_paste_fits(const corehost_config &config, std::uint32_t bytes, std::uint32_t cells) noexcept
{
    const auto limit =
        config.clipboard.paste_max_size == 0 ? cells * sizeof(char16_t) : config.clipboard.paste_max_size;
    return bytes <= limit;
}

} // namespace corehost::config
