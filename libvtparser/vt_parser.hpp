// ── conpty/vt_parser.hpp ──────────────────────────
// Layer 2: VT/CSI/OSC 序列解析器 (char16_t 输入, 零分配视图)
//
// 设计目标：
//   · 完全以 Unicode 码点 (char16_t) 作为输入，调用方负责 UTF-8 解码。
//   · 无法识别的序列以 unknown_sequence 返回，raw_sequence 指向完整原文；
//     对 OSC 这类可以安全降级的序列，msg.payload.text 只指向可显示部分。
//   · vt_message 中的 title/text 为 std::u16string_view。vt_direction::input 的
//     文本视图指向本次 parse 输入范围；输出文本、unknown_sequence 和
//     set_window_title 指向内部 _raw，因为这些消息需要批量写入、累计或保留
//     完整控制序列原文。
//   · parse(range) 返回 vt_parse_result，continue_ 表示没有可消费消息，
//     text/input_text 表示普通文本，unknown_sequence 表示未知/错误序列，
//     其余为具体操作 id。方向由 vt_parser 模板参数固定，消费者不再根据方向
//     重新解释同一个 id。
//   · 提供 reset() 方法，在调用方消费 result 后统一清空当前消息和内部
//     raw 缓冲区，让下一次 parse(range) 从 ground 状态继续。
//
// 使用方式：
//   raw_u16buffer raw;
//   vt_parser<vt_direction::input> p{raw};
//   while (!code_points.empty()) {
//       vt_parse_result result = p.parse(code_points);
//       code_points.remove_prefix(result.consumed);
//       if (result.id != vt_message_id::continue_) {
//           switch (result.id) {
//               case vt_message_id::input_text:
//                   // 使用 result.message.payload.text (u16string_view)
//                   // p.reset();
//                   break;
//               case vt_message_id::unknown_sequence:
//                   // 使用 result.raw_sequence 诊断完整原文；payload.text 是可显示降级文本
//                   // p.reset();
//                   break;
//               case vt_message_id::set_window_title:
//                   // 使用 result.message.payload.title (u16string_view)
//                   // p.reset();
//                   break;
//               ...
//           }
//       }
//   }
//
#pragma once
#include <algorithm>
#include <array>
#include <cassert>
#include <bit>
#include <ranges>
#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <libunicode/convert.h>
#include <array>
#include <vector>
#include "simd/simd.hpp"
#include "libinterop/cell_geometry.hpp"
#include "utility/numeric.hpp"
#include "utility/raw_buffer.hpp"
#include "utf8.hpp"

namespace corehost::vtparser
{

[[nodiscard]] inline bool is_not_space(char16_t ch) noexcept
{
    return ch != u' ';
}

[[nodiscard]] inline bool is_not_slash(char16_t ch) noexcept
{
    return ch != u'/';
}

struct osc_terminator_predicate final
{
    std::u16string_view sequence;

    [[nodiscard]] bool operator()(std::size_t index) const noexcept
    {
        return sequence[index] == 0x07 ||
               (sequence[index] == 0x1B && index + 1 < sequence.size() && sequence[index + 1] == u'\\');
    }
};

// ── vt_message_id ────────────────────────────────────
// 所有可能的解析结果标识。
// continue_: 需要继续喂入字符，当前未产出完整消息。
// text:      普通文本。
// unknown_sequence: 无法识别或语法错误的控制序列。
enum class vt_direction : std::uint8_t
{
    input,
    output,
};

enum class vt_message_id
{
    text = 0,
    continue_ = 1,    // 输入不足 / 转义内部状态 → 无操作
    unknown_sequence, // 无法识别或语法错误的 ESC/CSI/OSC/SS3 序列

    // 已识别但输出方向没有状态动作的序列（例如 CSI O）。
    noop,

    // 输入方向独有消息。输入消费者把这些结果交给输入管道，不能交给
    // 输出状态机解释。
    input_text,
    input_control,
    key,
    focus,
    terminal_response,

    // 文本之外的 OSC/窗口元数据。title 会写入本地状态；OSC 8 只透传给
    // 宿主终端，corehost 不建模 hyperlink 属性。
    set_window_title,
    set_working_directory,
    clipboard,
    private_mode,
    ansi_mode,
    kitty_keyboard,
    set_character_protection,
    show_desktop_notification,
    osc8_hyperlink,
    semantic_prompt_mark,
    apc_sequence,
    dcs_sequence,

    // C0/ESC 基础控制。输入方向用于行编辑和 RAW_READ 行终止判断；输出方向会
    // 更新本地 cursor/screen 并序列化为对应 VT。
    bell,
    carriage_return, // \r
    line_feed,
    next_line, // \n
    index,
    reverse_index,

    // 光标移动和光标状态。相对移动的 count payload 默认 1；绝对定位保持
    // VT 1-based 坐标，调用方进入 console_state 时再转为本地坐标。
    cursor_relative,
    cursor_next_line,
    cursor_prev_line,
    cursor_forward_tab,
    cursor_backward_tab,
    cursor_position,
    save_cursor,
    restore_cursor,
    set_cursor_shape,

    // Tab、keypad 和 G0 charset 模式。它们影响终端输入/字符解释或本地 tab
    // stop，不属于屏幕内容本身。
    tab_stop,
    keypad_mode,
    designate_charset,
    charset_shift,

    // 屏幕缓冲区编辑和终端缓冲区模式。这些消息通常同时影响宿主终端 VT
    // 输出和 corehost 的本地 Console API 可见状态。
    scroll,
    insert_characters,
    delete_characters,
    repeat_character,
    insert_columns,
    delete_columns,
    erase_characters,
    insert_lines,
    delete_lines,
    erase_in_display,
    erase_in_line,
    set_scrolling_region,
    set_left_right_margin,
    set_line_rendition,
    screen_alignment_pattern,
    resize_window, // \x1b[8;height;width t — terminal resize notification
    window_visibility,
    terminal_query,

    // 图形属性修改。payload.sgr 只保存本条消息显式设置/清除的属性，不是完整
    // 当前属性快照；OSC 4 调色板只透传给宿主终端，本地只保存 message payload。
    sgr,
    terminal_color,

    // 终端命令、查询和响应。查询会注入响应或透传给终端；响应来自终端，不是
    // 用户输入。
    reset,
    cpr_response, // \x1b[Pl;PcR — 终端对 DSR CPR 的应答，payload.cpr.extended 区分扩展形式

    // 输入方向鼠标事件。
    mouse_sgr, // \x1b[<b;x;yM/m — SGR 1006 鼠标（1-based 坐标）
    char_backspace,

    // 输入方向的 Alt+字符序列。
    esc_character, // ESC + 单个字符，payload.count 保存该字符
};

struct vt_count_payload
{
    // VT count 参数。默认 1 表示序列未显式提供数量或提供 0 时按 1 处理。
    int value = 1;
    // 序列的修饰键参数（VT 约定：1 + SHIFT/ALT/CTRL 位）。0 表示序列没有写这个
    // 参数，此时按 VT 默认值 1（无修饰键）理解。方向键这类 id 的输出方向含义不
    // 关心它，输入方向据此算出 KEY_EVENT 的 dwControlKeyState。
    short modifier = 0;
};

struct vt_position_payload
{
    // VT row 参数，1-based。0 表示该轴未给出（CHA/VPA 与 CUP 共用此 payload）。
    short row = 1;
    // VT column 参数，1-based。0 表示该轴未给出。
    short col = 1;
    // 序列的修饰键参数（1 + SHIFT/ALT/CTRL 位）。0 表示序列没有写这个参数。
    // `CSI 1;5H` 在输入方向是 Ctrl+Home，输出方向是 CUP(1,5)，只能靠它区分。
    // 只有 `CSI 1;NH`（行恒为 1）被当作修饰键形式。
    short modifier = 0;
};

struct vt_cpr_payload
{
    // CPR 坐标，1-based。Extended CPR 还带有 page 参数。
    short row = 1;
    short col = 1;
    short page = 1;
    bool extended{};
};

enum class vt_decrqss_setting : std::uint8_t
{
    invalid,
    sgr,
    top_bottom_margins,
    left_right_margins,
    cursor_style,
};

struct vt_scroll_region_payload
{
    // DECSTBM top margin，1-based viewport-relative 行号。
    short top = 1;
    // DECSTBM bottom margin，0 表示未显式提供，调用方使用 viewport 最后一行。
    short bottom = 0;
};

struct vt_horizontal_margin_payload
{
    // DECSLRM left/right margins，1-based；0 表示使用默认边界。
    short left = 0;
    short right = 0;
};

struct vt_resize_payload
{
    // CSI 8 ; rows ; cols t 的行数。0 表示没有有效 resize payload。
    interop::row_count rows{};
    // CSI 8 ; rows ; cols t 的列数。0 表示没有有效 resize payload。
    interop::column_count cols{};
};

enum class vt_sgr_flag : uint16_t
{
    reset = 1 << 0,
    bold = 1 << 1,
    faint = 1 << 2,
    italic = 1 << 3,
    underline = 1 << 4,
    blink = 1 << 5,
    negative = 1 << 6,
    conceal = 1 << 7,
    strikethrough = 1 << 8,
    overline = 1 << 9,
};

// 把 SGR 属性枚举转换成 bit mask，供 set_flags/clear_flags 共用同一位定义。
[[nodiscard]] constexpr uint16_t vt_sgr_flag_bit(vt_sgr_flag flag) noexcept
{
    return static_cast<uint16_t>(flag);
}

enum class vt_underline_style : uint8_t
{
    unspecified = 0,
    single,
    double_underline,
    curl,
    dotted,
    dashed,
    none,
};

enum class vt_sgr_color_kind : uint8_t
{
    // 本条 SGR 没有修改该颜色通道。
    none,
    // 本条 SGR 要求恢复默认色，来自 39/49。
    default_,
    // value 保存 ANSI 16 色或 256 色索引。
    indexed,
    // value/g/b 保存 RGB 真彩色。
    rgb,
};

struct vt_sgr_color_payload
{
    // 当前颜色 payload 类型；none 时 value/g/b 无意义。
    vt_sgr_color_kind kind = vt_sgr_color_kind::none;
    // indexed 时是颜色索引；rgb 时是红色分量。
    uint8_t value = 0;
    // rgb 时是绿色分量。
    uint8_t g = 0;
    // rgb 时是蓝色分量。
    uint8_t b = 0;

    // 记录 SGR 39/49 语义：恢复终端默认前景/背景色。
    void set_default() noexcept
    {
        kind = vt_sgr_color_kind::default_;
        value = g = b = 0;
    }

    // 记录 ANSI 16 色或 256 色索引；value 保存索引，g/b 不参与读取。
    void set_index(short index) noexcept
    {
        kind = vt_sgr_color_kind::indexed;
        value = static_cast<uint8_t>(index);
        g = b = 0;
    }

    // 记录 SGR 38;2/48;2 RGB 真彩色参数。
    void set_rgb(uint8_t r, uint8_t green, uint8_t blue) noexcept
    {
        kind = vt_sgr_color_kind::rgb;
        value = r;
        g = green;
        b = blue;
    }

    friend constexpr bool operator==(const vt_sgr_color_payload &, const vt_sgr_color_payload &) noexcept = default;

    // true 表示该颜色参数要求恢复默认色，而不是设置具体颜色。
    [[nodiscard]] bool is_default() const noexcept
    {
        return kind == vt_sgr_color_kind::default_;
    }

    // true 表示 value 保存的是 ANSI/256 色索引。
    [[nodiscard]] bool is_indexed() const noexcept
    {
        return kind == vt_sgr_color_kind::indexed;
    }
};

struct vt_sgr_payload
{
    // 本条 SGR 显式打开的属性 bit 集合。
    uint16_t set_flags = 0;
    // 本条 SGR 显式关闭的属性 bit 集合。
    uint16_t clear_flags = 0;
    // 前景色修改；kind==none 表示本条消息不改前景。
    vt_sgr_color_payload fg;
    // 背景色修改；kind==none 表示本条消息不改背景。
    vt_sgr_color_payload bg;
    // 下划线颜色修改；kind==none 表示本条消息不改下划线颜色。
    vt_sgr_color_payload underline;
    // SGR 4:x 的下划线样式；unspecified 表示本条消息未指定样式。
    vt_underline_style underline_style{vt_underline_style::unspecified};

    friend constexpr bool operator==(const vt_sgr_payload &, const vt_sgr_payload &) noexcept = default;

    // 标记某个文本属性需要启用，并取消同一属性的清除标记。
    void set(vt_sgr_flag flag) noexcept
    {
        const auto bit = vt_sgr_flag_bit(flag);
        set_flags |= bit;
        clear_flags &= static_cast<uint16_t>(~bit);
    }

    // 标记某个文本属性需要关闭，并取消同一属性的启用标记。
    void clear(vt_sgr_flag flag) noexcept
    {
        const auto bit = vt_sgr_flag_bit(flag);
        clear_flags |= bit;
        set_flags &= static_cast<uint16_t>(~bit);
    }

    // 查询本条 SGR 消息是否显式启用某属性。
    [[nodiscard]] bool has(vt_sgr_flag flag) const noexcept
    {
        return (set_flags & vt_sgr_flag_bit(flag)) != 0;
    }

    // 查询本条 SGR 消息是否显式关闭某属性。
    [[nodiscard]] bool clears(vt_sgr_flag flag) const noexcept
    {
        return (clear_flags & vt_sgr_flag_bit(flag)) != 0;
    }
};

enum class vt_color_action : uint8_t
{
    set,
    query,
    reset,
};

enum class vt_color_target : uint8_t
{
    palette,
    foreground,
    background,
    cursor,
};

struct vt_color_payload
{
    vt_color_action action{vt_color_action::set};
    vt_color_target target{vt_color_target::foreground};
    // Palette index; -1 resets all 16 indexed colors.
    short index{-1};
    vt_sgr_color_payload color;
};

struct vt_mouse_payload
{
    // 0-based 光标列/行（SGR 原始坐标是 1-based）。
    short x = 0;
    short y = 0;
    // SGR 第一个参数：BBDM'MMBB，低两位是按钮，bit5 移动、bit6 滚轮、
    // bit2/3/4 是 Shift/Alt/Ctrl。
    unsigned short encoding = 0;
    // final 字符为 'm' 表示松开；'M' 表示按下/移动。
    bool release = false;
};

struct vt_private_mode_payload
{
    // 指向 parser 为当前结果保留的模式参数；仅在下一次 parse/reset 前有效。
    // 参数上限与 conhost 一致：最多 32 项，超出的参数被忽略。
    std::span<const int> modes{};
    bool enabled{};
    bool query{};
};

struct vt_ansi_mode_payload
{
    // ANSI SM/RM/DECRQM 的模式号；生命周期与 vt_private_mode_payload 相同。
    std::span<const int> modes{};
    bool enabled{};
    bool query{};
};

enum class vt_kitty_keyboard_action : std::uint8_t
{
    set,
    push,
    pop,
    query,
};

struct vt_kitty_keyboard_payload
{
    vt_kitty_keyboard_action action{vt_kitty_keyboard_action::set};
    std::uint16_t flags{};
    std::uint16_t mode{};
};

struct vt_protection_payload
{
    bool protected_mode{};
};

struct vt_text_payload
{
    std::u16string_view text;
    bool ascii{};
};

struct vt_notification_payload
{
    std::u16string_view title;
    std::u16string_view body;
};

enum class vt_key_code : std::uint8_t
{
    invalid,
    up,
    down,
    left,
    right,
    home,
    end,
    insert,
    delete_,
    page_up,
    page_down,
    f1,
    f2,
    f3,
    f4,
    f5,
    f6,
    f7,
    f8,
    f9,
    f10,
    f11,
    f12,
    tab,
};

// 输入方向的统一键事件。VT/SS3 键只填 code/modifiers/enhanced；Win32 Input
// Mode 的事件填 win32=true 及原始 KEY_EVENT 字段。
struct vt_key_payload
{
    vt_key_code code{vt_key_code::invalid};
    std::uint16_t modifiers{};
    bool enhanced{};
    bool win32{};
    std::uint16_t virtual_key{};
    std::uint16_t scan_code{};
    char16_t character{};
    bool key_down{true};
    std::uint32_t control_state{};
    std::uint16_t repeat_count{1};
};

struct vt_control_payload
{
    char16_t character{};
};

struct vt_focus_payload
{
    bool focused{};
};

enum class vt_terminal_response_kind : std::uint8_t
{
    generic,
    cursor_position,
    device_attributes,
    palette_color,
    terminal_color,
    window_title,
    clipboard,
};

struct vt_terminal_response_payload
{
    vt_terminal_response_kind kind{vt_terminal_response_kind::generic};
};

enum class vt_terminal_query_kind : std::uint8_t
{
    cursor_position,
    extended_cursor_position,
    operating_status,
    device_attributes,
    secondary_device_attributes,
    tertiary_device_attributes,
    decrqss,
    vt52_identify,
    text_area_pixels,
    cell_size_pixels,
    text_area_chars,
    xtgettcap,
    xtversion,
};

struct vt_reset_payload
{
    enum class scope : std::uint8_t
    {
        soft,
        full,
    };

    scope kind{scope::soft};
};

struct vt_terminal_query_payload
{
    vt_terminal_query_kind kind{vt_terminal_query_kind::cursor_position};
    vt_decrqss_setting decrqss{vt_decrqss_setting::invalid};
    std::span<const std::u8string_view> xtgettcap_keys;
};

struct vt_visibility_payload
{
    bool visible{};
};

struct vt_keypad_payload
{
    bool application{};
};

enum class vt_tab_stop_action : std::uint8_t
{
    set,
    clear_current,
    clear_all,
};

struct vt_tab_stop_payload
{
    vt_tab_stop_action action{vt_tab_stop_action::set};
};

struct vt_charset_shift_payload
{
    std::uint8_t slot{};
    bool single{};
};

struct vt_scroll_payload
{
    short count{1};
    short modifier{};
    bool up{true};
};

struct vt_erase_payload
{
    short mode{};
    bool selective{};
};

struct vt_cursor_relative_payload
{
    short row_delta{};
    short col_delta{};
    short count{1};
    short modifier{};
};

struct vt_hyperlink_payload
{
    // OSC 8 params（例如 id=foo）、URI、从 params 提取的 id。
    std::u16string_view params;
    std::u16string_view uri;
    std::u16string_view id;
};

struct vt_semantic_payload
{
    char16_t kind{};
    std::u16string_view argument;
};

struct vt_clipboard_payload
{
    enum class action : std::uint8_t
    {
        write,
        read,
    };

    action kind{action::write};
    // OSC 52 decoded clipboard text. Empty is a valid write request.
    std::u16string_view text;
};

enum class vt_charset_kind : std::uint8_t
{
    ascii,
    dec_line_drawing,
};

struct vt_charset_payload
{
    // 0..3 maps to G0..G3.
    std::uint8_t slot{};
    vt_charset_kind kind{vt_charset_kind::ascii};
};

union vt_message_payload {
    // text/unknown_sequence/title 的字符串视图；输入文本指向本次 parse 输入，
    // 输出文本、unknown_sequence 和 OSC title 指向 parser 的 _raw 缓冲。
    std::u16string_view text; // OSC 0/2 标题视图，指向 parser raw 缓冲。
    vt_text_payload text_run;
    std::u16string_view title;
    std::u16string_view cwd;
    // 共用 count 参数，适用于 cursor/scroll/insert/delete 等消息。
    vt_count_payload count;
    // 共用 1-based row/col 参数，适用于 CUP/HVP/CHA/VPA/CPR。
    vt_position_payload position;
    // ED/EL erase mode，0/1/2/3 由对应消息解释。
    short erase_mode;
    // DECSTBM 滚动区域参数。
    vt_scroll_region_payload scroll_region;
    // DECSLRM 左右边距参数。
    vt_horizontal_margin_payload horizontal_margin;
    // DEC line rendition: 3/4/5/6（DECDWL/DECDHL top/bottom）。
    short line_rendition = 0;
    // DECSCUSR 光标形状参数，0 表示未指定形状。
    short cursor_shape;
    // DECCOLM 目标宽度；当前主要由 message id 表达 80/132。
    short window_width;
    // 终端 resize 通知参数。
    vt_resize_payload resize;
    // 终端颜色/调色板统一操作。
    vt_color_payload color;
    // OSC 8 hyperlink 参数。
    vt_hyperlink_payload hyperlink;
    // OSC 52 clipboard 参数。
    vt_clipboard_payload clipboard;
    // G0..G3 charset designation.
    vt_charset_payload charset;
    // OSC 133 semantic prompt: kind (A/B/C/D) + argument。
    vt_semantic_payload semantic;
    // CPR 响应坐标，1-based。
    vt_cpr_payload cpr;
    // 输出方向合并后的终端查询。
    vt_terminal_query_payload terminal_query;
    // 软复位/硬复位。
    vt_reset_payload reset;
    // SGR 图形属性修改。
    vt_sgr_payload sgr;
    // SGR 1006 鼠标事件。
    vt_mouse_payload mouse;
    // DEC private mode h/l（鼠标、bracketed paste、focus 等）。
    vt_private_mode_payload private_mode;
    // ANSI mode h/l/query。
    vt_ansi_mode_payload ansi_mode;
    // Kitty keyboard protocol 参数。
    vt_kitty_keyboard_payload kitty_keyboard;
    // DECSCA character protection.
    vt_protection_payload protection;
    // 输出方向的合并操作参数。
    vt_visibility_payload visibility;
    vt_keypad_payload keypad;
    vt_tab_stop_payload tab_stop;
    vt_charset_shift_payload charset_shift;
    vt_scroll_payload scroll;
    vt_erase_payload erase;
    vt_cursor_relative_payload cursor_relative;
    // OSC 9/777 desktop notification.
    vt_notification_payload notification;
    // 输入方向键盘、控制字符、焦点和终端响应。
    vt_key_payload key;
    vt_control_payload control;
    vt_focus_payload focus;
    vt_terminal_response_payload terminal_response;

    // 默认构造为 sgr 分支，使 union 内含对象处于可析构/可赋值的平凡状态。
    constexpr vt_message_payload() noexcept : sgr{}
    {
    }
};

// ── vt_message ───────────────────────────────────────
// 解析出的单条消息。payload 成员由 vt_message_id 决定；视图仅在下一次
// parse(range) 调用或 reset() 前有效。
struct vt_message
{
    vt_message_payload payload;
};

struct vt_parse_result
{
    // 本次产出的消息类型；continue_ 表示还没有完整消息。
    vt_message_id id = vt_message_id::continue_;
    // 本次从输入范围中实际消费的 codepoint 数。continue_ 时可能等于输入
    // 长度；其它消息表示该消息结束位置。
    size_t consumed = 0;
    // 可透传的完整原始 ESC/CSI/OSC/SS3 序列。只有已完成的控制序列可能非空；
    // 普通 text/ground 控制字符为空。它和 message 中的 string_view 生命周期一致。
    std::u16string_view raw_sequence;
    // 当前 result 对应的结构化 payload。continue_ 时内容无效。调用方必须在
    // 下一次 parse/reset 前消费其中的 string_view。
    vt_message message;
    // true 表示当前序列按 VT52 语法解析。VT52 序列在 ConPTY 中同样必须原样
    // 转发给终端，且不能与 ANSI 模式下同 id 的 CSI 序列混淆。
    bool vt52 = false;
    // 本次结果对应的无损原始输出范围。对文本和控制字符是本次 parse 输入的
    // 已消费部分；对跨多次 parse 完成的控制序列也只是本次新增的部分（此前
    // 的部分已在各自的结果中输出）；continue_ 时同样返回本次已消费的部分。
    // 视图指向本次 parse 输入，只在下一次 parse/reset 或调用方修改输入前有效。
    std::u16string_view raw_output;
};

// ── vt_parser ────────────────────────────────────────
template <vt_direction Direction>
class vt_parser
{
    // CSI 参数数量上限。与 conhost 一致：保存前 32 个参数，超出的参数忽略。
    static constexpr size_t MAX_PARAMS = 32;
    // 单条 XTGETTCAP 查询保存的 capability 名上限，超过则按未知查询处理。
    static constexpr size_t MAX_XTGETTCAP_KEYS = 32;

    enum class parser_mode
    {
        // 普通文本状态，可累积 payload.text。
        ground,
        // 已读取 ESC，等待 final/intermediate 或 CSI/OSC/SS3 入口。
        esc,
        // CSI 参数收集状态，等待 final 字符。
        csi,
        // OSC 字符串状态，等待 BEL 或 ST 终止。
        osc,
        // SS3 键盘序列状态。
        ss3,
        // OSC 中读到 ESC，等待 '\' 确认 ST。
        osc_st,
        // APC/DCS 字符串，等待 ST。
        apc,
        dcs,
        string_st,
        // VT52 的 Direct Cursor Address 参数状态（ESC Y 后的两个字符）。
        vt52_param,
    };

  public:
    // raw 由调用方持有，parser 把当前消息文本/标题 view 指向该缓冲。
    explicit vt_parser(utility::raw_u16buffer &raw) noexcept : _raw(raw), _ground_text{simd::select_ground_backend()}
    {
    }

    // DECANM 模式切换后由调用方同步解析语法。VT52 模式下 ESC 后的单字符
    // 序列按 VT52 解析；ANSI 模式下按 CSI/OSC/SS3/ESC 解析。
    void set_ansi_mode(bool ansi) noexcept
    {
        _ansi_mode = ansi;
    }

    // Charset locking shifts are output semantics. Input parsing keeps ESC
    // characters for Alt input and C0 bytes for Ctrl input.
    void set_charset_shifts(bool enabled) noexcept
    {
        _charset_shifts = enabled;
    }

    [[nodiscard]] vt_parse_result parse(std::u16string_view input) noexcept
    {
        if (input.empty())
            return {};

        const auto input_size = input.size();
        size_t i = 0;
        if (_mode == parser_mode::ground)
        {
            // The scanner returns one homogeneous block and reports its kind in
            // the same pass. Output text carries the ASCII fast-path flag in its
            // payload; input text uses its separate input_text message.
            bool ascii = true;
            const auto text_run = _direct_ground_text_run_length(input, ascii);
            if (text_run != 0)
            {
                if constexpr (Direction == vt_direction::input)
                {
                    _msg.payload.text = input.substr(0, text_run);
                    return _make_result(vt_message_id::input_text, text_run, input);
                }
                _msg.payload.text_run = vt_text_payload{input.substr(0, text_run), ascii};
                return _make_result(vt_message_id::text, text_run, input);
            }

            auto id = _parse_ground_control(input[0]);
            if (id != vt_message_id::continue_)
                return _make_result(id, 1, input);
            i = 1;
        }

        for (; i != input_size; ++i)
        {
            auto id = _parse_sequence_char(input[i]);
            if (id != vt_message_id::continue_)
                return _make_result(id, i + 1, input);
        }
        return {vt_message_id::continue_, input_size, {}, {}, false, input.substr(0, input_size)};
    }

  private:
    // 返回输入开头可直接作为 ground 文本消费的 codepoint 数，并在同一次扫描里
    // 报告该块是否为可打印 ASCII（见 simd::ground_text_* 的契约）。
    [[nodiscard]] size_t _direct_ground_text_run_length(std::u16string_view text, bool &ascii) const noexcept
    {
        if (text.size() >= 8)
            return _ground_text(text.data(), text.size(), ascii);
        return simd::ground_text_scalar(text.data(), text.size(), ascii);
    }
    // 返回当前正在解析的 ESC 序列原文；不在 ESC 序列内时返回空 view。
    [[nodiscard]] std::u16string_view _raw_sequence() const noexcept
    {
        if (_seq_start >= _raw.size() || _raw[_seq_start] != u'\x1b')
            return {};
        return {_raw.data() + _seq_start, _raw.size() - _seq_start};
    }

    [[nodiscard]] vt_parse_result _make_result(vt_message_id id, size_t consumed,
                                               std::u16string_view input) const noexcept
    {
        assert(id != vt_message_id::continue_);
        auto message = _msg;
        const auto raw_sequence = _raw_sequence();
        id = _adapt_direction(id, message);
        return {
            id, consumed, raw_sequence, message, _vt52_sequence, input.substr(0, std::min(consumed, input.size())),
        };
    }

    static void _set_key(vt_message &message, vt_key_code code, std::uint16_t modifiers, bool enhanced) noexcept
    {
        vt_key_payload key{};
        key.code = code;
        key.modifiers = modifiers;
        key.enhanced = enhanced;
        message.payload.key = key;
    }

    static void _set_control(vt_message &message, char16_t character) noexcept
    {
        vt_control_payload control{};
        control.character = character;
        message.payload.control = control;
    }

    static void _set_response(vt_message &message, vt_terminal_response_kind kind) noexcept
    {
        vt_terminal_response_payload response{};
        response.kind = kind;
        message.payload.terminal_response = response;
    }

    [[nodiscard]] static vt_message_id _adapt_input_message(vt_message_id id, vt_message &message) noexcept
    {
        switch (id)
        {
        case vt_message_id::input_text:
        case vt_message_id::input_control:
        case vt_message_id::key:
        case vt_message_id::focus:
        case vt_message_id::terminal_response:
        case vt_message_id::mouse_sgr:
        case vt_message_id::esc_character:
        case vt_message_id::unknown_sequence:
            return id;
        case vt_message_id::cursor_relative: {
            const auto &cursor = message.payload.cursor_relative;
            vt_key_code code{vt_key_code::invalid};
            if (cursor.row_delta < 0)
            {
                code = vt_key_code::up;
            }
            else if (cursor.row_delta > 0)
            {
                code = vt_key_code::down;
            }
            else if (cursor.col_delta < 0)
            {
                code = vt_key_code::left;
            }
            else if (cursor.col_delta > 0)
            {
                code = vt_key_code::right;
            }
            assert(code != vt_key_code::invalid);
            _set_key(message, code, cursor.modifier, true);
            return vt_message_id::key;
        }
        case vt_message_id::cursor_prev_line:
            _set_key(message, vt_key_code::end, message.payload.count.modifier, true);
            return vt_message_id::key;
        case vt_message_id::cursor_position:
            if (message.payload.position.row == 1 && message.payload.position.col != 0)
            {
                _set_key(message, vt_key_code::home, message.payload.position.modifier, true);
                return vt_message_id::key;
            }
            return vt_message_id::unknown_sequence;
        case vt_message_id::delete_characters:
            _set_key(message, vt_key_code::f1, message.payload.count.modifier, false);
            return vt_message_id::key;
        case vt_message_id::scroll:
            if (!message.payload.scroll.up)
            {
                return vt_message_id::unknown_sequence;
            }
            _set_key(message, vt_key_code::f4, message.payload.scroll.modifier, false);
            return vt_message_id::key;
        case vt_message_id::cursor_backward_tab:
            _set_key(message, vt_key_code::tab, 2, false);
            return vt_message_id::key;
        case vt_message_id::cpr_response:
            _set_response(message, vt_terminal_response_kind::cursor_position);
            return vt_message_id::terminal_response;
        case vt_message_id::terminal_query:
            _set_response(message, vt_terminal_response_kind::generic);
            return vt_message_id::terminal_response;
        case vt_message_id::terminal_color:
            if (message.payload.color.action != vt_color_action::set)
            {
                return vt_message_id::unknown_sequence;
            }
            _set_response(message, message.payload.color.target == vt_color_target::palette
                                       ? vt_terminal_response_kind::palette_color
                                       : vt_terminal_response_kind::terminal_color);
            return vt_message_id::terminal_response;
        case vt_message_id::set_window_title:
            _set_response(message, vt_terminal_response_kind::window_title);
            return vt_message_id::terminal_response;
        case vt_message_id::clipboard:
            if (message.payload.clipboard.kind != vt_clipboard_payload::action::write)
            {
                return vt_message_id::unknown_sequence;
            }
            _set_response(message, vt_terminal_response_kind::clipboard);
            return vt_message_id::terminal_response;
        default:
            return vt_message_id::unknown_sequence;
        }
    }

    [[nodiscard]] static vt_message_id _adapt_output_message(vt_message_id id) noexcept
    {
        switch (id)
        {
        case vt_message_id::mouse_sgr:
        case vt_message_id::esc_character:
        case vt_message_id::input_text:
        case vt_message_id::input_control:
        case vt_message_id::key:
        case vt_message_id::focus:
        case vt_message_id::terminal_response:
            return vt_message_id::unknown_sequence;
        default:
            return id;
        }
    }

    [[nodiscard]] vt_message_id _adapt_direction(vt_message_id id, vt_message &message) const noexcept
    {
        if constexpr (Direction == vt_direction::input)
        {
            return _adapt_input_message(id, message);
        }
        else
        {
            return _adapt_output_message(id);
        }
    }

    enum class ground_char_kind
    {
        printable,
        esc,
        bell,
        carriage_return,
        line_feed,
        tab,
        nul,
        backspace,
        sub,
        del,
        other_control,
    };

    enum class csi_char_kind
    {
        control,
        digit,
        semicolon,
        colon,
        private_marker,
        intermediate,
        final,
        invalid,
    };

    [[nodiscard]] static constexpr bool _is_c0_or_del(char16_t ch) noexcept
    {
        return ch <= 0x1F || ch == 0x7F;
    }

    // Ground 状态只分类一次，结果同时服务 echo、文本累计和控制消息生成。
    [[nodiscard]] static constexpr ground_char_kind _classify_ground_char(char16_t ch) noexcept
    {
        if (ch > 0x1F && ch != 0x7F)
            return ground_char_kind::printable;
        switch (ch)
        {
        case 0x00:
            return ground_char_kind::nul;
        case 0x07:
            return ground_char_kind::bell;
        case 0x08:
            return ground_char_kind::backspace;
        case u'\t':
            return ground_char_kind::tab;
        case u'\n':
        case 0x0B:
        case 0x0C:
            return ground_char_kind::line_feed;
        case u'\r':
            return ground_char_kind::carriage_return;
        case u'\x1b':
            return ground_char_kind::esc;
        case 0x1A:
            return ground_char_kind::sub;
        case 0x7F:
            return ground_char_kind::del;
        default:
            return ground_char_kind::other_control;
        }
    }

    [[nodiscard]] static constexpr vt_message_id _control_id_from_ground_kind(ground_char_kind kind) noexcept
    {
        switch (kind)
        {
        case ground_char_kind::nul:
            return vt_message_id::noop;
        case ground_char_kind::bell:
            return vt_message_id::bell;
        case ground_char_kind::backspace:
            return vt_message_id::char_backspace;
        case ground_char_kind::del:
            return vt_message_id::noop;
        case ground_char_kind::sub:
            return vt_message_id::noop;
        case ground_char_kind::tab:
            return vt_message_id::cursor_forward_tab;
        case ground_char_kind::carriage_return:
            return vt_message_id::carriage_return;
        case ground_char_kind::line_feed:
            return vt_message_id::line_feed;
        default:
            return vt_message_id::noop;
        }
    }

    // CSI 状态下的字符类别互斥。dispatch 只在 final 类别发生，参数收集只在
    // digit/semicolon/private/intermediate 类别发生。
    [[nodiscard]] static constexpr csi_char_kind _classify_csi_char(char16_t ch) noexcept
    {
        if (_is_c0_or_del(ch))
            return csi_char_kind::control;
        if (ch >= u'0' && ch <= u'9')
            return csi_char_kind::digit;
        if (ch == u';')
            return csi_char_kind::semicolon;
        if (ch == u':')
            return csi_char_kind::colon;
        // VT 语法里 0x3C..0x3F（< = > ?）是私有参数字节：SGR 鼠标用 '<'，
        // 私有模式用 '?'。
        if (ch >= 0x3C && ch <= 0x3F)
            return csi_char_kind::private_marker;
        if (ch >= 0x20 && ch <= 0x2F)
            return csi_char_kind::intermediate;
        if (ch >= 0x40 && ch <= 0x7E)
            return csi_char_kind::final;
        return csi_char_kind::invalid;
    }

    // 消费 ESC/CSI/OSC/SS3 序列中的一个 codepoint。_raw 只保存控制序列
    // 原文，ground 文本和 ground 控制字符不进入该缓冲。
    [[nodiscard]] vt_message_id _parse_sequence_char(char16_t ch) noexcept
    {
        // 合法序列用结构化字段返回；非法序列则用 _raw 切片作为 text
        // 透传，避免吞字节。
        _raw.push_back(ch);

        // 每个输入字符只按当前 mode 分派一次；各 mode helper 内部再做
        // 互斥字符分类，避免同一个位置反复检查 parser 状态。
        switch (_mode)
        {
        case parser_mode::ground:
            std::unreachable();
        case parser_mode::esc:
            return _parse_esc(ch);
        case parser_mode::csi:
            return _parse_csi(ch);
        case parser_mode::osc:
            return _parse_osc(ch);
        case parser_mode::osc_st:
            return _parse_osc_st(ch);
        case parser_mode::ss3:
            return _parse_ss3(ch);
        case parser_mode::apc:
        case parser_mode::dcs:
            return _parse_string(ch);
        case parser_mode::string_st:
            return _parse_string_st(ch);
        case parser_mode::vt52_param:
            return _parse_vt52_param(ch);
        }
        std::unreachable();
    }

    [[nodiscard]] vt_message_id _parse_osc(char16_t ch) noexcept
    {
        const bool control = _is_c0_or_del(ch);
        if (control)
        {
            if (ch == 0x07) // BEL 正常结束 OSC
            {
                // OSC 以 BEL 结束时，BEL 本身保留在 _raw 里，dispatch 通过
                // 终止符位置计算 payload 范围。
                auto id = _dispatch_osc();
                _mode = parser_mode::ground;
                return _finish_seq(id);
            }
            if (ch == 0x1B) // ST 的开始 (ESC \)
            {
                // ESC 可能是 OSC ST 的第一字节，也可能是非法中断。先切换到
                // ESC 状态，下一字符为 '\' 时才完成 OSC。
                _mode = parser_mode::osc_st;
                return vt_message_id::continue_;
            }
            // 其他控制字符：OSC 被打断，序列转为文本。
            _set_unknown_sequence(_seq_start);
            _mode = parser_mode::ground;
            _osc_code = 0;
            _osc_len = 0;
            _osc_had_semi = false;
            return vt_message_id::unknown_sequence;
        }

        // 尚未遇到分号，解析 OSC 数字操作码。未知操作码也继续收集，
        // 最终 dispatch 失败后作为 text 透传。
        if (!_osc_had_semi)
        {
            if (ch >= u'0' && ch <= u'9')
            {
                _osc_code = static_cast<short>(_osc_code * 10 + (ch - u'0'));
                return vt_message_id::continue_;
            }
            if (ch == u';')
            {
                _osc_had_semi = true;
                return vt_message_id::continue_;
            }
            return vt_message_id::continue_; // 忽略其他字符（如空格）
        }

        // 标题内容直接留在 raw 中，dispatch 时再定位。调色板等参数需要窄
        // ASCII 缓冲供解析，非 ASCII 仅保留在 raw 中。
        if (_osc_code != 0 && _osc_code != 2 && _osc_len < _osc_buf.size() - 1 && ch < 0x80)
            _osc_buf[_osc_len++] = static_cast<char8_t>(ch);
        return vt_message_id::continue_;
    }

    // ST 终止符检测 (ESC \) — 仅当 ESC 来自 OSC 终止时触发。若不是 ST，
    // 同一个字符立刻按普通 ESC final 处理，不回到 parse 主入口重复分派。
    [[nodiscard]] vt_message_id _parse_osc_st(char16_t ch) noexcept
    {
        if (ch == u'\\')
        {
            auto id = _dispatch_osc();
            _mode = parser_mode::ground;
            return _finish_seq(id);
        }

        // 不是 \：ESC 退化为普通序列（如 OSC 被非 ST 字符打断）。
        _mode = parser_mode::esc;
        return _parse_esc(ch);
    }

    // APC/DCS 字符串体：ST 终止；BEL 不是 DCS/APC 的终止符。
    [[nodiscard]] vt_message_id _parse_string(char16_t ch) noexcept
    {
        if (ch == 0x1B)
        {
            _mode = parser_mode::string_st;
            return vt_message_id::continue_;
        }
        return vt_message_id::continue_;
    }

    [[nodiscard]] vt_message_id _parse_string_st(char16_t ch) noexcept
    {
        if (ch == u'\\')
        {
            assert(_string_id == vt_message_id::apc_sequence || _string_id == vt_message_id::dcs_sequence);
            _mode = parser_mode::ground;
            return _end_string(_string_id);
        }

        _set_unknown_sequence(_seq_start);
        _mode = parser_mode::ground;
        return vt_message_id::unknown_sequence;
    }

    [[nodiscard]] static constexpr int _hex_digit(char16_t ch) noexcept
    {
        if (ch >= u'0' && ch <= u'9')
            return static_cast<int>(ch - u'0');
        if (ch >= u'a' && ch <= u'f')
            return static_cast<int>(ch - u'a') + 10;
        if (ch >= u'A' && ch <= u'F')
            return static_cast<int>(ch - u'A') + 10;
        return -1;
    }

    [[nodiscard]] bool _parse_xtgettcap(std::u16string_view data) noexcept
    {
        _xtgettcap_bytes.clear();
        _xtgettcap_key_count = 0;
        _xtgettcap_bytes.reserve(data.size());

        std::size_t begin = 0;
        while (begin < data.size())
        {
            const auto separator = data.find(u';', begin);
            const auto end = separator == std::u16string_view::npos ? data.size() : separator;
            if (end == begin || ((end - begin) & 1u) != 0 || _xtgettcap_key_count == _xtgettcap_keys.size())
            {
                return false;
            }
            const auto start = _xtgettcap_bytes.size();
            for (auto index = begin; index < end; index += 2)
            {
                const auto high = _hex_digit(data[index]);
                const auto low = _hex_digit(data[index + 1]);
                if (high < 0 || low < 0)
                {
                    return false;
                }
                _xtgettcap_bytes.push_back(static_cast<char8_t>((high << 4) | low));
            }
            _xtgettcap_keys[_xtgettcap_key_count++] = {_xtgettcap_bytes.data() + start,
                                                       _xtgettcap_bytes.size() - start};
            if (separator == std::u16string_view::npos)
            {
                break;
            }
            begin = separator + 1;
        }
        return true;
    }

    [[nodiscard]] static vt_decrqss_setting _parse_decrqss_setting(std::u16string_view value) noexcept
    {
        if (value == u"m")
        {
            return vt_decrqss_setting::sgr;
        }
        if (value == u"r")
        {
            return vt_decrqss_setting::top_bottom_margins;
        }
        if (value == u"s")
        {
            return vt_decrqss_setting::left_right_margins;
        }
        if (value == u" q")
        {
            return vt_decrqss_setting::cursor_style;
        }
        return vt_decrqss_setting::invalid;
    }

    [[nodiscard]] vt_message_id _end_string(vt_message_id string_id) noexcept
    {
        assert(string_id == vt_message_id::dcs_sequence || string_id == vt_message_id::apc_sequence);
        if (string_id == vt_message_id::dcs_sequence)
        {
            const auto raw = _raw_sequence();
            static constexpr std::u16string_view xtgettcap_prefix = u"\x1bP+q";
            if (raw.starts_with(xtgettcap_prefix))
            {
                constexpr std::size_t terminator_size = 2;
                if (raw.size() < xtgettcap_prefix.size() + terminator_size)
                {
                    _set_unknown_sequence(_seq_start);
                    return vt_message_id::unknown_sequence;
                }
                const auto data =
                    raw.substr(xtgettcap_prefix.size(), raw.size() - xtgettcap_prefix.size() - terminator_size);
                if (!_parse_xtgettcap(data))
                {
                    _set_unknown_sequence(_seq_start);
                    return vt_message_id::unknown_sequence;
                }
                _msg.payload.terminal_query.kind = vt_terminal_query_kind::xtgettcap;
                _msg.payload.terminal_query.xtgettcap_keys = {_xtgettcap_keys.data(), _xtgettcap_key_count};
                return vt_message_id::terminal_query;
            }
            static constexpr std::u16string_view decrqss_prefix = u"\x1bP$q";
            if (raw.starts_with(decrqss_prefix) && raw.size() > decrqss_prefix.size())
            {
                constexpr std::size_t terminator_size = 2;
                if (raw.size() >= decrqss_prefix.size() + terminator_size)
                {
                    const auto setting =
                        raw.substr(decrqss_prefix.size(), raw.size() - decrqss_prefix.size() - terminator_size);
                    _msg.payload.terminal_query.kind = vt_terminal_query_kind::decrqss;
                    _msg.payload.terminal_query.decrqss = _parse_decrqss_setting(setting);
                    return vt_message_id::terminal_query;
                }
            }
        }
        _msg.payload.text = {_raw.data() + _seq_start, _raw.size() - _seq_start};
        return string_id;
    }

    [[nodiscard]] vt_message_id _parse_csi(char16_t ch) noexcept
    {
        switch (_classify_csi_char(ch))
        {
        case csi_char_kind::control:
            if constexpr (Direction == vt_direction::output)
            {
                return _parse_embedded_control(ch);
            }
            _set_unknown_sequence(_seq_start);
            _mode = parser_mode::ground;
            _reset_params();
            return vt_message_id::unknown_sequence;
        case csi_char_kind::digit:
            // 参数按 int 累积并饱和到 max_parameter_value，累加过程中不溢出。
            if (_current_subparam >= 0)
                _current_subparam = _clamp(_current_subparam * 10 + (ch - u'0'));
            else
                _current_param = _clamp(_current_param * 10 + (ch - u'0'));
            _has_param = true;
            return vt_message_id::continue_;
        case csi_char_kind::semicolon:
            _add_param();
            return vt_message_id::continue_;
        case csi_char_kind::colon:
            // SGR 的子参数语法（例如 4:3）。当前只接受一个子参数；多级冒号
            // 留给不支持的颜色语法，在 dispatch 前按 unknown 处理。
            if (_current_subparam >= 0)
            {
                _subparam_overflow = true;
                return vt_message_id::continue_;
            }
            _current_subparam = 0;
            _has_param = true;
            return vt_message_id::continue_;
        case csi_char_kind::private_marker:
            // 记录具体标记字符：'?' 是普通私有模式，'<' 是 SGR 鼠标。
            _private_marker = ch;
            return vt_message_id::continue_;
        case csi_char_kind::intermediate:
            // intermediate 只保留最后一个字节；当前支持的序列都只需要一个
            // intermediate，例如 DECSTR 的 '!p'。
            _intermediate = static_cast<char>(ch);
            return vt_message_id::continue_;
        case csi_char_kind::final: {
            // 在补默认参数之前记录"用户是否写了参数"：CSI I / CSI O 只有
            // 无参数形式才是焦点序列，带参数时 CSI I 是 CHT。
            const bool has_parameters = _has_param || _param_index != 0;
            _add_param();
            if (_subparam_overflow)
            {
                _set_unknown_sequence(_seq_start);
                _mode = parser_mode::ground;
                _reset_params();
                return vt_message_id::unknown_sequence;
            }
            auto id = _dispatch_csi(ch, has_parameters);
            _mode = parser_mode::ground;
            _reset_params();
            return _finish_seq(id);
        }
        case csi_char_kind::invalid:
            _set_unknown_sequence(_seq_start);
            _mode = parser_mode::ground;
            _reset_params();
            return vt_message_id::unknown_sequence;
        }
        std::unreachable();
    }

    [[nodiscard]] vt_message_id _parse_ss3(char16_t ch) noexcept
    {
        if (_is_c0_or_del(ch))
        {
            if constexpr (Direction == vt_direction::output)
            {
                return _parse_embedded_control(ch);
            }
            _set_unknown_sequence(_seq_start);
            _mode = parser_mode::ground;
            return vt_message_id::unknown_sequence;
        }
        if (ch >= 0x40 && ch <= 0x7E)
        {
            auto id = _dispatch_ss3(ch);
            _mode = parser_mode::ground;
            return _finish_seq(id);
        }
        // 非法 SS3 终态
        _set_unknown_sequence(_seq_start);
        _mode = parser_mode::ground;
        return vt_message_id::unknown_sequence;
    }

    [[nodiscard]] vt_message_id _parse_esc(char16_t ch) noexcept
    {
        if (_is_c0_or_del(ch))
        {
            if constexpr (Direction == vt_direction::output)
            {
                return _parse_embedded_control(ch);
            }
            _mode = parser_mode::ground;
            if (ch == 0x1B)
            {
                // ESC ESC 不是 Alt 前缀，按未知序列透传。
                _set_unknown_sequence(_seq_start);
                return vt_message_id::unknown_sequence;
            }
            // ESC + C0/DEL：输入方向是 Alt+控制键（字符值由 payload 携带）。
            _msg.payload.count.value = static_cast<short>(ch);
            return vt_message_id::esc_character;
        }

        if (!_ansi_mode)
        {
            return _parse_vt52_esc(ch);
        }

        switch (ch)
        {
        case u'[':
            _mode = parser_mode::csi;
            _reset_params();
            return vt_message_id::continue_;
        case u']':
            _mode = parser_mode::osc;
            _osc_code = 0;
            _osc_len = 0;
            _osc_had_semi = false;
            return vt_message_id::continue_;
        case u'O':
            _mode = parser_mode::ss3;
            return vt_message_id::continue_;
        case u'_':
            _string_id = vt_message_id::apc_sequence;
            _mode = parser_mode::apc;
            return vt_message_id::continue_;
        case u'P':
            _string_id = vt_message_id::dcs_sequence;
            _mode = parser_mode::dcs;
            return vt_message_id::continue_;
        case u'X':
            _string_id = vt_message_id::apc_sequence;
            _mode = parser_mode::apc;
            return vt_message_id::continue_;
        case u'(':
        case u')':
        case u'*':
        case u'+':
        case u'#':
            if constexpr (Direction == vt_direction::output)
            {
                _intermediate = static_cast<char>(ch);
                return vt_message_id::continue_; // 等待字符集或行属性终态
            }
            [[fallthrough]];
        default:
            _mode = parser_mode::ground;
            if (_intermediate == '(' || _intermediate == ')' || _intermediate == '*' || _intermediate == '+')
            {
                const auto slot = _intermediate == '('   ? std::uint8_t{0}
                                  : _intermediate == ')' ? std::uint8_t{1}
                                  : _intermediate == '*' ? std::uint8_t{2}
                                                         : std::uint8_t{3};
                _intermediate = 0;
                auto id = _dispatch_charset(ch, slot);
                return _finish_seq(id);
            }
            if (_intermediate == '#')
            {
                _intermediate = 0;
                auto id = _dispatch_line_rendition(ch);
                return _finish_seq(id);
            }
            if (_intermediate != 0)
            {
                _set_unknown_sequence(_seq_start);
                _intermediate = 0;
                return vt_message_id::unknown_sequence;
            }
            if (_charset_shifts)
            {
                if (ch == u'N')
                {
                    _msg.payload.charset_shift = vt_charset_shift_payload{0, true};
                    return _finish_seq(vt_message_id::charset_shift);
                }
                if (ch == u'n')
                {
                    _msg.payload.charset_shift = vt_charset_shift_payload{2, false};
                    return _finish_seq(vt_message_id::charset_shift);
                }
                if (ch == u'o')
                {
                    _msg.payload.charset_shift = vt_charset_shift_payload{3, false};
                    return _finish_seq(vt_message_id::charset_shift);
                }
            }
            // 普通 ESC 序列
            auto id = _dispatch_esc(ch);
            return _finish_seq(id);
        }
    }

    [[nodiscard]] vt_message_id _parse_vt52_esc(char16_t ch) noexcept
    {
        _vt52_sequence = true;
        if (ch == u'Y')
        {
            _reset_params();
            _mode = parser_mode::vt52_param;
            return vt_message_id::continue_;
        }
        auto id = _dispatch_vt52(ch);
        _mode = parser_mode::ground;
        return _finish_seq(id);
    }

    [[nodiscard]] vt_message_id _parse_vt52_param(char16_t ch) noexcept
    {
        if (_is_c0_or_del(ch))
        {
            if constexpr (Direction == vt_direction::output)
            {
                return _parse_embedded_control(ch);
            }
            if (ch == 0x7F)
            {
                return vt_message_id::continue_;
            }
            _set_unknown_sequence(_seq_start);
            _mode = parser_mode::ground;
            _reset_params();
            return vt_message_id::unknown_sequence;
        }
        assert(_param_index < 2);
        _params[_param_index++] = static_cast<int>(ch);
        if (_param_index < 2)
        {
            return vt_message_id::continue_;
        }

        const auto row = static_cast<int>(_params[0]) - u' ' + 1;
        const auto col = static_cast<int>(_params[1]) - u' ' + 1;
        _reset_params();
        _mode = parser_mode::ground;
        _vt52_sequence = true;
        _msg.payload.position.row =
            static_cast<short>(std::clamp(row, 0, static_cast<int>(std::numeric_limits<short>::max())));
        _msg.payload.position.col =
            static_cast<short>(std::clamp(col, 0, static_cast<int>(std::numeric_limits<short>::max())));
        _msg.payload.position.modifier = 0;
        return vt_message_id::cursor_position;
    }

    [[nodiscard]] vt_message_id _dispatch_vt52(char16_t code) noexcept
    {
        switch (code)
        {
        case u'A':
            _msg.payload.cursor_relative = vt_cursor_relative_payload{-1, 0, 1, 0};
            return vt_message_id::cursor_relative;
        case u'B':
            _msg.payload.cursor_relative = vt_cursor_relative_payload{1, 0, 1, 0};
            return vt_message_id::cursor_relative;
        case u'C':
            _msg.payload.cursor_relative = vt_cursor_relative_payload{0, 1, 1, 0};
            return vt_message_id::cursor_relative;
        case u'D':
            _msg.payload.cursor_relative = vt_cursor_relative_payload{0, -1, 1, 0};
            return vt_message_id::cursor_relative;
        case u'F':
            _msg.payload.charset.slot = 0;
            _msg.payload.charset.kind = vt_charset_kind::dec_line_drawing;
            return vt_message_id::designate_charset;
        case u'G':
            _msg.payload.charset.slot = 0;
            _msg.payload.charset.kind = vt_charset_kind::ascii;
            return vt_message_id::designate_charset;
        case u'H':
            _msg.payload.position.row = 1;
            _msg.payload.position.col = 1;
            _msg.payload.position.modifier = 0;
            return vt_message_id::cursor_position;
        case u'I':
            return vt_message_id::reverse_index;
        case u'J':
            _msg.payload.erase = vt_erase_payload{0, false};
            return vt_message_id::erase_in_display;
        case u'K':
            _msg.payload.erase = vt_erase_payload{0, false};
            return vt_message_id::erase_in_line;
        case u'Z':
            _msg.payload.terminal_query.kind = vt_terminal_query_kind::vt52_identify;
            return vt_message_id::terminal_query;
        case u'=':
            _msg.payload.keypad.application = true;
            return vt_message_id::keypad_mode;
        case u'>':
            _msg.payload.keypad.application = false;
            return vt_message_id::keypad_mode;
        case u'<': {
            _params[0] = 2;
            auto &payload = _msg.payload.private_mode;
            payload.modes = {_params.data(), 1};
            payload.enabled = true;
            payload.query = false;
            _ansi_mode = true;
            return vt_message_id::private_mode;
        }
        default:
            return vt_message_id::continue_;
        }
    }

    // Output-direction C0/DEL handling inside an unfinished ESC/CSI/SS3/VT52
    // sequence. Controls execute without changing the sequence state; CAN/SUB
    // cancel and ESC starts a new sequence.
    [[nodiscard]] vt_message_id _parse_embedded_control(char16_t ch) noexcept
    {
        assert(_mode != parser_mode::ground);
        if (ch == 0x1B)
        {
            assert(!_raw.empty() && _raw.back() == 0x1B);
            _seq_start = _raw.size() - 1;
            _mode = parser_mode::esc;
            _vt52_sequence = false;
            _reset_params();
            return vt_message_id::continue_;
        }
        if (ch == 0x18 || ch == 0x1A)
        {
            _mode = parser_mode::ground;
            _vt52_sequence = false;
            _reset_params();
            return vt_message_id::noop;
        }
        if (ch == 0x7F)
        {
            return vt_message_id::continue_;
        }
        if (_charset_shifts && ch == 0x0E)
        {
            _msg.payload.charset_shift = vt_charset_shift_payload{1, false};
            return vt_message_id::charset_shift;
        }
        if (_charset_shifts && ch == 0x0F)
        {
            _msg.payload.charset_shift = vt_charset_shift_payload{0, false};
            return vt_message_id::charset_shift;
        }

        const auto kind = _classify_ground_char(ch);
        const auto id = _control_id_from_ground_kind(kind);
        if (id == vt_message_id::noop)
        {
            return vt_message_id::continue_;
        }
        if (kind == ground_char_kind::tab)
        {
            _msg.payload.count.value = 1;
        }
        return id;
    }

    [[nodiscard]] vt_message_id _parse_ground_control(char16_t ch) noexcept
    {
        const auto kind = _classify_ground_char(ch);
        if (kind == ground_char_kind::printable)
            std::unreachable();

        if (kind == ground_char_kind::esc)
        {
            _raw.push_back(ch);
            _seq_start = _raw.size() - 1;
            _mode = parser_mode::esc;
            return vt_message_id::continue_;
        }

        if (_charset_shifts && ch == 0x0E)
        {
            _msg.payload.charset_shift = vt_charset_shift_payload{1, false};
            return vt_message_id::charset_shift;
        }
        if (_charset_shifts && ch == 0x0F)
        {
            _msg.payload.charset_shift = vt_charset_shift_payload{0, false};
            return vt_message_id::charset_shift;
        }

        if constexpr (Direction == vt_direction::input)
        {
            char16_t character = ch;
            if (ch == u'\r' || ch == u'\n')
            {
                character = 0x0D;
            }
            else if (kind == ground_char_kind::tab)
            {
                character = 0x09;
            }
            _set_control(_msg, character);
            return vt_message_id::input_control;
        }

        const auto control_id = _control_id_from_ground_kind(kind);
        if (kind == ground_char_kind::tab)
        {
            // Tab 在状态层表现为 cursor_forward_tab，在输入层表现为 VK_TAB。
            _msg.payload.count.value = 1;
            return control_id;
        }
        return control_id;
    }

  public:
    // 调用方消费完 vt_parse_result 后调用。vt_message 很小，直接整体重置比
    // 按 id 清理 union 分支更简单；string_view payload 在 reset 后全部失效。
    void reset() noexcept
    {
        _msg = {};
        _reset_parser_state_after_message();
    }

    // C0 controls can be emitted while an ESC/CSI/SS3/VT52 sequence remains
    // pending. The consumer must discard the control message without resetting
    // the pending sequence state.
    [[nodiscard]] bool sequence_pending() const noexcept
    {
        return _mode != parser_mode::ground;
    }

    void clear_message() noexcept
    {
        _msg = {};
    }

  private:
    // 消息被消费后清理中央 raw 序列，并把 parser 拉回 ground。
    void _reset_parser_state_after_message() noexcept
    {
        _raw.clear();
        _seq_start = 0;
        _mode = parser_mode::ground;
        _vt52_sequence = false;
    }

    // 解析出的消息体；消息类型由 parse(range) 返回的 vt_parse_result::id 给出。
    // union payload 中只有与该 id 对应的分支有效，reset() 后全部失效。
    vt_message _msg;

    // ── 中央缓冲区与视图位置 ──
    // _raw 保存当前跨字符累计的文本或控制序列；text-before-control、
    // unknown_sequence、输出文本、OSC title 的 view 指向该缓冲。
    utility::raw_u16buffer &_raw;
    simd::ground_text_function _ground_text;

    // 当前 ESC/CSI/OSC 序列在 _raw 中的起始偏移。vt_parse_result::raw_sequence
    // 和 unknown_sequence 都依赖它返回完整原文。
    size_t _seq_start = 0;

    // ── 解析状态 ──
    // 当前 VT 状态机模式。ground 表示可接收普通文本。
    parser_mode _mode = parser_mode::ground;
    vt_message_id _string_id = vt_message_id::apc_sequence;
    // true 表示当前 CSI 使用 '?' private marker；只在 _mode==csi 时有意义。
    // CSI 私有标记字符（0 表示没有）：?\'?\' 或 \'<\'。
    char16_t _private_marker = 0;
    // DECANM：true 为 ANSI，false 为 VT52。由调用方在模式命令生效后同步。
    bool _ansi_mode = true;
    bool _charset_shifts = false;
    // 当前结果是否来自 VT52 语法，见 vt_parse_result::vt52。
    bool _vt52_sequence = false;
    // ── CSI 参数收集 ──
    // _params 保存已经被 ';' 结束的参数；_current_param 保存正在累积的参数。
    // _param_index 是已提交参数数量，范围 0..MAX_PARAMS。
    // 参数用 int 存储，累积时饱和到 max_parameter_value（65535），避免在 32767 先溢出。
    std::array<int, MAX_PARAMS> _params{};
    // Mode payloads point into _params. _reset_params only reset counters, so
    // the values remain valid until the next parse overwrites them; consumers
    // must still consume the result before the next parse/reset.
    // 每个主参数对应的单级子参数；-1 表示没有冒号子参数。
    std::array<int, MAX_PARAMS> _subparams{};
    size_t _param_index = 0;
    int _current_param = 0;
    int _current_subparam = -1;
    bool _subparam_overflow = false;
    // false 表示当前参数为空，dispatch 通过 _get_param 的默认值补 VT 默认参数。
    bool _has_param = false;
    // CSI/ESC intermediate 字节；0 表示当前序列没有 intermediate。
    char _intermediate = 0;

    // ── OSC 参数收集 ──
    // OSC 操作码；0 既可能表示尚未解析，也可能是 OSC 0 标题，是否进入 payload
    // 由 _osc_had_semi 区分。
    short _osc_code = 0;
    // OSC 4 调色板参数的窄字符缓冲。标题 OSC 不使用它，标题直接 view 到 _raw。
    std::array<char8_t, 32> _osc_buf{};
    // _osc_buf 的有效长度，范围 0.._osc_buf.size()。
    size_t _osc_len = 0;
    // true 表示已经读到 OSC 操作码后的 ';'，后续字符属于 payload。
    bool _osc_had_semi = false;
    // OSC 7 百分号转义的 UTF-8 临时字节与解码后的 UTF-16 路径。
    utility::raw_u8string _osc7_bytes;
    utility::raw_u16string _osc7_path;
    // OSC 52 base64 解码后的 UTF-8 字节与 UTF-16 文本。
    utility::raw_u8string _osc52_bytes;
    utility::raw_u16string _osc52_text;
    // XTGETTCAP 解码后的 capability 名，按 ';' 分隔的查询逐项保存。
    utility::raw_u8string _xtgettcap_bytes;
    std::array<std::u8string_view, MAX_XTGETTCAP_KEYS> _xtgettcap_keys{};
    std::size_t _xtgettcap_key_count{};

    // ── 内部辅助函数 ──

    // 重置 CSI 参数收集状态；每条 CSI 结束或非法中断后必须调用。
    void _reset_params() noexcept
    {
        _param_index = 0;
        _current_param = 0;
        _current_subparam = -1;
        _subparam_overflow = false;
        _has_param = false;
        _private_marker = 0;
        _intermediate = 0;
    }

    // 将当前正在收集的 CSI 参数保存到参数数组；与 conhost 一致，超出的
    // 参数继续被消费但不保存。
    void _add_param() noexcept
    {
        // 空参数通过 _has_param=false 表示；这里仍保存 0，dispatch 使用
        // _get_param(i, default) 决定默认值。
        if (_param_index < MAX_PARAMS)
        {
            _params[_param_index] = _current_param;
            _subparams[_param_index] = _current_subparam;
            ++_param_index;
        }
        _current_param = 0;
        _current_subparam = -1;
        _has_param = false;
    }

    // 获取第 i 个已收集 CSI 参数；未提供该参数时返回调用方指定的默认值。
    [[nodiscard]] int _get_param(size_t i, int d = 0) const noexcept
    {
        return (i < _param_index) ? _params[i] : d;
    }

    [[nodiscard]] int _get_subparam(size_t i, int d = -1) const noexcept
    {
        return i < _param_index && _subparams[i] >= 0 ? _subparams[i] : d;
    }

    // VT 的 1-based 位置参数把缺省值和显式 0 都解释为默认位置。
    [[nodiscard]] int _get_positive_param(size_t i, int d) const noexcept
    {
        const auto value = _get_param(i, d);
        return value == 0 ? d : _clamp(value);
    }

    // CSI 序列第二个参数是修饰键（1 + SHIFT/ALT/CTRL 位）。没写这个参数时返回
    // 0，调用方按「无修饰键」处理；这样 `CSI A` 与 `CSI 1;1A` 能被区分开。
    [[nodiscard]] short _modifier_param() const noexcept
    {
        return _param_index > 1 ? _get_param(1, 1) : static_cast<short>(0);
    }

    // CSI Ps ~ 的按键映射。
    [[nodiscard]] static vt_key_code _generic_key_code(short identifier) noexcept
    {
        switch (identifier)
        {
        case 1:
            return vt_key_code::home;
        case 2:
            return vt_key_code::insert;
        case 3:
            return vt_key_code::delete_;
        case 4:
            return vt_key_code::end;
        case 5:
            return vt_key_code::page_up;
        case 6:
            return vt_key_code::page_down;
        case 15:
            return vt_key_code::f5;
        case 17:
            return vt_key_code::f6;
        case 18:
            return vt_key_code::f7;
        case 19:
            return vt_key_code::f8;
        case 20:
            return vt_key_code::f9;
        case 21:
            return vt_key_code::f10;
        case 23:
            return vt_key_code::f11;
        case 24:
            return vt_key_code::f12;
        default:
            return vt_key_code::invalid;
        }
    }

    // 参数上限：累积时就饱和到这个值，而不是等 dispatch 再截断。
    static constexpr int max_parameter_value = 65535;

    // 把解析出的参数限制在 VT handler 可接受的正数范围内。
    [[nodiscard]] static int _clamp(int v) noexcept
    {
        return v > max_parameter_value ? max_parameter_value : v;
    }

    // 把从 start 开始的原文标记为 unknown_sequence payload；非 OSC 错误
    // 没有安全的可见降级文本，因此 text 仍指向完整原文。
    void _set_unknown_sequence(size_t start) noexcept
    {
        _msg.payload.text = {_raw.data() + start, _raw.size() - start};
    }

    // 标记一个已完整解析但 corehost 不支持的 OSC。raw_sequence 仍由
    // _raw_sequence() 提供完整控制序列；text 只保存该 OSC 能安全降级显示的
    // 内容。OSC 8 hyperlink 的控制序列本身不可见，所以这里为空。
    void _set_unknown_osc_text(std::u16string_view text) noexcept
    {
        _msg.payload.text = text;
    }

    // 完成一个序列；continue_ 表示 dispatch 未识别，整段序列按 unknown 返回。
    vt_message_id _finish_seq(vt_message_id id) noexcept
    {
        if (id == vt_message_id::continue_)
        {
            // 未识别/非法序列按独立消息返回，调用方可以选择记录
            // raw_sequence，或显示 payload.text 中的降级文本。
            _set_unknown_sequence(_seq_start);
            id = vt_message_id::unknown_sequence;
        }
        return id;
    }

    // ── 分发函数 ──

    // 分发普通 ESC 序列（ESC + 单个 final 字符）。
    vt_message_id _dispatch_esc(char16_t code) noexcept
    {
        switch (code)
        {
        case u'M':
            return vt_message_id::reverse_index;
        case u'D':
            return vt_message_id::index;
        case u'E':
            return vt_message_id::next_line;
        case u'7':
            return vt_message_id::save_cursor;
        case u'8':
            return vt_message_id::restore_cursor;
        case u'H':
            _msg.payload.tab_stop.action = vt_tab_stop_action::set;
            return vt_message_id::tab_stop;
        case u'c':
            _msg.payload.reset.kind = vt_reset_payload::scope::full;
            return vt_message_id::reset;
        case u'=':
            _msg.payload.keypad.application = true;
            return vt_message_id::keypad_mode;
        case u'>':
            _msg.payload.keypad.application = false;
            return vt_message_id::keypad_mode;
        default:
            // ESC + 单个可打印字符：输入方向是 Alt+字符，字符值由 payload 携带。
            _msg.payload.count.value = static_cast<short>(code);
            return vt_message_id::esc_character;
        }
    }

    // 分发 SS3 键盘序列（ESC O + final）；这些输入应转换为结构化键消息。
    vt_message_id _dispatch_ss3(char16_t code) noexcept
    {
        if constexpr (Direction != vt_direction::input)
        {
            return vt_message_id::continue_;
        }

        vt_key_code key_code{vt_key_code::invalid};
        switch (code)
        {
        case u'A':
            key_code = vt_key_code::up;
            break;
        case u'B':
            key_code = vt_key_code::down;
            break;
        case u'C':
            key_code = vt_key_code::right;
            break;
        case u'D':
            key_code = vt_key_code::left;
            break;
        case u'H':
            key_code = vt_key_code::home;
            break;
        case u'F':
            key_code = vt_key_code::end;
            break;
        case u'P':
            key_code = vt_key_code::f1;
            break;
        case u'Q':
            key_code = vt_key_code::f2;
            break;
        case u'R':
            key_code = vt_key_code::f3;
            break;
        case u'S':
            key_code = vt_key_code::f4;
            break;
        default:
            return vt_message_id::continue_;
        }
        _set_key(_msg, key_code, 0, false);
        return vt_message_id::key;
    }

    // 分发 ESC # 3/4/5/6 line rendition 与 ESC # 8 DECALN。
    vt_message_id _dispatch_line_rendition(char16_t final) noexcept
    {
        if (final == u'8')
        {
            return vt_message_id::screen_alignment_pattern;
        }
        if (final < u'3' || final > u'6')
        {
            return vt_message_id::continue_;
        }
        _msg.payload.line_rendition = static_cast<short>(final - u'0');
        return vt_message_id::set_line_rendition;
    }

    // 分发 G0..G3 字符集选择；当前只建模 DEC line drawing 和 ASCII。
    vt_message_id _dispatch_charset(char16_t final, std::uint8_t slot) noexcept
    {
        vt_charset_kind kind{};
        if (final == u'0')
            kind = vt_charset_kind::dec_line_drawing;
        else if (final == u'B')
            kind = vt_charset_kind::ascii;
        else
            return vt_message_id::continue_;
        _msg.payload.charset.slot = slot;
        _msg.payload.charset.kind = kind;
        return vt_message_id::designate_charset;
    }

    // ── OSC 载荷解析辅助函数（接受 u16string_view，无异常） ──

    // 从 OSC payload 的 pos 位置解析最多 5 位十进制数；pos 返回首个非数字位置。
    short _parse_osc_decimal_8(std::u16string_view s, size_t &pos) const noexcept
    {
        auto first = std::ranges::find_if(s.begin() + pos, s.end(), is_not_space);
        pos = static_cast<size_t>(first - s.begin());
        const auto value = corehost::utility::parse_integer_prefix<std::uint16_t>(s, pos, 10, 5);
        if (!value || *value > static_cast<std::uint16_t>(std::numeric_limits<short>::max()))
        {
            return 0;
        }
        return static_cast<short>(*value);
    }

    // 从 OSC RGB payload 的 pos 位置解析最多 2 位十六进制分量，并跳过后续 '/'。
    uint8_t _parse_osc_hex_8(std::u16string_view buf, size_t &pos) const noexcept
    {
        const auto start = pos;
        const auto value = corehost::utility::parse_integer_prefix<std::uint16_t>(buf, pos, 16, 4);
        if (pos == start)
        {
            return 0;
        }
        const auto digits = pos - start;
        const auto narrow = digits <= 2 ? static_cast<std::uint8_t>(value.value_or(0))
                                        : static_cast<std::uint8_t>(value.value_or(0) >> ((digits - 2) * 4));

        // 跳过可能存在的分隔符 '/'
        auto slash_end = std::ranges::find_if(buf.begin() + pos, buf.end(), is_not_slash);
        pos = static_cast<size_t>(slash_end - buf.begin());

        return narrow;
    }

    // 解析 rgb:RR/GG/BB 或 rgb:RRRR/GGGG/BBBB 三元组。
    [[nodiscard]] bool _parse_osc_rgb(std::u16string_view payload, size_t pos, std::uint8_t &r, std::uint8_t &g,
                                      std::uint8_t &b) const noexcept
    {
        if (pos + 4 > payload.size() || (payload[pos] != u'r' && payload[pos] != u'R') ||
            (payload[pos + 1] != u'g' && payload[pos + 1] != u'G') ||
            (payload[pos + 2] != u'b' && payload[pos + 2] != u'B') || payload[pos + 3] != u':')
        {
            return false;
        }
        pos += 4;
        const auto before = pos;
        r = _parse_osc_hex_8(payload, pos);
        g = _parse_osc_hex_8(payload, pos);
        b = _parse_osc_hex_8(payload, pos);
        return pos != before;
    }

    [[nodiscard]] static int _osc_hex_digit(char16_t ch) noexcept
    {
        if (ch >= u'0' && ch <= u'9')
        {
            return ch - u'0';
        }
        if (ch >= u'a' && ch <= u'f')
        {
            return ch - u'a' + 10;
        }
        if (ch >= u'A' && ch <= u'F')
        {
            return ch - u'A' + 10;
        }
        return -1;
    }

    void _flush_osc7_bytes()
    {
        if (_osc7_bytes.empty())
        {
            return;
        }
        utf8_decoder decoder;
        utility::raw_u16string decoded;
        const auto bytes = std::span<const char8_t>{_osc7_bytes.data(), _osc7_bytes.size()};
        decoder.decode(bytes, decoded);
        _osc7_path.append(decoded);
        _osc7_bytes.clear();
    }

    [[nodiscard]] static int _base64_digit(char16_t ch) noexcept
    {
        if (ch >= u'A' && ch <= u'Z')
        {
            return ch - u'A';
        }
        if (ch >= u'a' && ch <= u'z')
        {
            return ch - u'a' + 26;
        }
        if (ch >= u'0' && ch <= u'9')
        {
            return ch - u'0' + 52;
        }
        if (ch == u'+')
        {
            return 62;
        }
        if (ch == u'/')
        {
            return 63;
        }
        return -1;
    }

    [[nodiscard]] bool _decode_osc52(std::u16string_view input) noexcept
    {
        _osc52_bytes.clear();
        if (input.size() % 4 != 0)
        {
            return false;
        }
        for (size_t index = 0; index < input.size(); index += 4)
        {
            const auto first = _base64_digit(input[index]);
            const auto second = _base64_digit(input[index + 1]);
            if (first < 0 || second < 0)
            {
                return false;
            }
            const bool pad2 = input[index + 2] == u'=';
            const bool pad3 = input[index + 3] == u'=';
            if ((pad2 || pad3) && index + 4 != input.size())
            {
                return false;
            }
            if (pad2 && !pad3)
            {
                return false;
            }
            _osc52_bytes.push_back(static_cast<char8_t>((first << 2) | (second >> 4)));
            if (pad2)
            {
                break;
            }
            const auto third = _base64_digit(input[index + 2]);
            if (third < 0)
            {
                return false;
            }
            _osc52_bytes.push_back(static_cast<char8_t>((second << 4) | (third >> 2)));
            if (pad3)
            {
                break;
            }
            const auto fourth = _base64_digit(input[index + 3]);
            if (fourth < 0)
            {
                return false;
            }
            _osc52_bytes.push_back(static_cast<char8_t>((third << 6) | fourth));
        }
        return true;
    }

    void _decode_osc52_text()
    {
        utf8_decoder decoder;
        utility::raw_u16string text;
        const auto bytes = std::span<const char8_t>{_osc52_bytes.data(), _osc52_bytes.size()};
        decoder.decode(bytes, text);
        _osc52_text = std::move(text);
    }

    // 分发完整 OSC 序列。支持标题和 OSC 4 调色板；未知 OSC 保留原文返回 unknown。
    vt_message_id _dispatch_osc() noexcept
    {
        auto &m = _msg;
        // seq 覆盖完整 OSC 序列，包括 ESC ] 和终止符；payload 在后面根据
        // 操作码后的分号与终止符位置切片出来。
        std::u16string_view seq(_raw.data() + _seq_start, _raw.size() - _seq_start);
        if (seq.size() < 3 || seq[0] != u'\x1B' || seq[1] != u']')
            return vt_message_id::continue_;

        // 解析操作码（数字）
        const auto seq_size = seq.size();
        size_t pos = 2;
        short code = 0;
        while (pos < seq_size && seq[pos] >= u'0' && seq[pos] <= u'9')
        {
            code = code * 10 + (seq[pos] - u'0');
            ++pos;
        }
        const bool has_parameters = pos < seq_size && seq[pos] == u';';
        if (has_parameters)
            ++pos; // 跳过分号

        // 查找终止符：BEL (0x07) 或 ST (ESC \)。无参数的 OSC（例如 OSC 104）
        // 直接以终止符结束，仍应先于 payload 解析确认。
        size_t end_pos{};
        if (has_parameters)
        {
            auto indices = std::views::iota(pos, seq.size());
            auto terminator = std::ranges::find_if(indices, osc_terminator_predicate{seq});
            end_pos = terminator == indices.end() ? std::u16string_view::npos : *terminator;
        }
        else if (pos < seq_size && seq[pos] == 0x07)
        {
            end_pos = pos;
        }
        else if (pos + 1 < seq_size && seq[pos] == 0x1B && seq[pos + 1] == u'\\')
        {
            end_pos = pos;
        }
        else
        {
            return vt_message_id::continue_;
        }
        if (end_pos == std::u16string_view::npos)
            return vt_message_id::continue_;

        // payload 在 _raw 中的绝对位置和长度
        size_t payload_start = _seq_start + pos;
        size_t payload_len = has_parameters ? end_pos - pos : 0;
        std::u16string_view payload(_raw.data() + payload_start, payload_len);

        switch (code)
        {
        case 7: {
            // OSC 7: file:///percent-encoded-UTF-8-path。仅接受本地 file URI；
            // 远程 host 形式在这里拒绝，避免把不可信主机当成 cwd。
            constexpr auto prefix = std::u16string_view{u"file:///"};
            if (payload.size() <= prefix.size() || payload.substr(0, prefix.size()) != prefix)
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            _osc7_bytes.clear();
            _osc7_path.clear();
            size_t p = prefix.size();
            while (p < payload.size())
            {
                const auto ch = payload[p];
                if (ch == u'%')
                {
                    if (p + 2 >= payload.size())
                    {
                        _set_unknown_osc_text({});
                        return vt_message_id::unknown_sequence;
                    }
                    const auto high = _osc_hex_digit(payload[p + 1]);
                    const auto low = _osc_hex_digit(payload[p + 2]);
                    if (high < 0 || low < 0)
                    {
                        _set_unknown_osc_text({});
                        return vt_message_id::unknown_sequence;
                    }
                    _osc7_bytes.push_back(static_cast<char8_t>((high << 4) | low));
                    p += 3;
                }
                else
                {
                    _flush_osc7_bytes();
                    _osc7_path.push_back(ch);
                    ++p;
                }
            }
            _flush_osc7_bytes();
            if (_osc7_path.empty())
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            m.payload.cwd = {_osc7_path.data(), _osc7_path.size()};
            return vt_message_id::set_working_directory;
        }

        case 52: {
            const auto separator = payload.find(u';');
            if (separator == std::u16string_view::npos)
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            const auto selection = payload.substr(0, separator);
            if (!selection.empty() && selection != u"c")
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            const auto data = payload.substr(separator + 1);
            if (data == u"?")
            {
                m.payload.clipboard = {};
                m.payload.clipboard.kind = vt_clipboard_payload::action::read;
                return vt_message_id::clipboard;
            }
            if (!_decode_osc52(data))
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            _decode_osc52_text();
            m.payload.clipboard.kind = vt_clipboard_payload::action::write;
            m.payload.clipboard.text = _osc52_text.empty()
                                           ? std::u16string_view{}
                                           : std::u16string_view{_osc52_text.data(), _osc52_text.size()};
            return vt_message_id::clipboard;
        }

        case 8: {
            const auto separator = payload.find(u';');
            if (separator == std::u16string_view::npos)
            {
                m.payload.hyperlink.params = payload;
                m.payload.hyperlink.uri = {};
                m.payload.hyperlink.id = {};
                return vt_message_id::osc8_hyperlink;
            }

            m.payload.hyperlink.params = payload.substr(0, separator);
            m.payload.hyperlink.uri = payload.substr(separator + 1);
            m.payload.hyperlink.id = {};

            const auto id_start = m.payload.hyperlink.params.find(u"id=");
            if (id_start != std::u16string_view::npos)
            {
                const auto value_start = id_start + 3;
                auto id_end = m.payload.hyperlink.params.find(u':', value_start);
                if (id_end == std::u16string_view::npos)
                {
                    id_end = m.payload.hyperlink.params.size();
                }
                m.payload.hyperlink.id = m.payload.hyperlink.params.substr(value_start, id_end - value_start);
            }
            return vt_message_id::osc8_hyperlink;
        }

        case 133: {
            if (payload.empty())
            {
                return vt_message_id::unknown_sequence;
            }
            m.payload.semantic.kind = static_cast<char16_t>(payload[0]);
            m.payload.semantic.argument =
                payload.size() > 1 && payload[1] == u';' ? payload.substr(2) : std::u16string_view{};
            return vt_message_id::semantic_prompt_mark;
        }
        case 0:
        case 2:
            // OSC 0 和 OSC 2 都作为窗口标题处理；icon title 不单独建模。
            m.payload.title = payload; // 直接指向原始缓冲区
            return vt_message_id::set_window_title;

        case 4: {
            // 设置/查询调色板颜色：索引;rgb:r/g/b 或 索引;?
            size_t p = 0;
            const auto index = _parse_osc_decimal_8(payload, p);
            if (p == 0 || index < 0 || index >= 16)
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            m.payload.color.target = vt_color_target::palette;
            m.payload.color.index = static_cast<short>(index);
            if (p < payload.size() && payload[p] == u';')
                ++p;
            if (p < payload.size() && payload[p] == u'?')
            {
                m.payload.color.action = vt_color_action::query;
                return vt_message_id::terminal_color;
            }
            std::uint8_t r{};
            std::uint8_t g{};
            std::uint8_t b{};
            if (!_parse_osc_rgb(payload, p, r, g, b))
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            m.payload.color.action = vt_color_action::set;
            m.payload.color.color.set_rgb(r, g, b);
            return vt_message_id::terminal_color;
        }

        case 9:
            m.payload.notification.title = {};
            m.payload.notification.body = payload;
            return vt_message_id::show_desktop_notification;

        case 777: {
            const auto first = payload.find(u';');
            if (first == std::u16string_view::npos || payload.substr(0, first) != u"notify")
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            const auto second = payload.find(u';', first + 1);
            if (second == std::u16string_view::npos)
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            m.payload.notification.title = payload.substr(first + 1, second - first - 1);
            m.payload.notification.body = payload.substr(second + 1);
            return vt_message_id::show_desktop_notification;
        }

        case 10:
        case 11:
        case 12: {
            m.payload.color.target = code == 10   ? vt_color_target::foreground
                                     : code == 11 ? vt_color_target::background
                                                  : vt_color_target::cursor;
            if (payload.size() == 1 && payload[0] == u'?')
            {
                m.payload.color.action = vt_color_action::query;
                m.payload.color.color = {};
                return vt_message_id::terminal_color;
            }
            std::uint8_t r{};
            std::uint8_t g{};
            std::uint8_t b{};
            if (!_parse_osc_rgb(payload, 0, r, g, b))
            {
                _set_unknown_osc_text({});
                return vt_message_id::unknown_sequence;
            }
            m.payload.color.action = vt_color_action::set;
            m.payload.color.color.set_rgb(r, g, b);
            return vt_message_id::terminal_color;
        }

        case 104: {
            short index = -1;
            if (!payload.empty())
            {
                size_t p = 0;
                index = _parse_osc_decimal_8(payload, p);
                if (p == 0 || index < 0 || index >= 16)
                {
                    _set_unknown_osc_text({});
                    return vt_message_id::unknown_sequence;
                }
            }
            m.payload.color.action = vt_color_action::reset;
            m.payload.color.target = vt_color_target::palette;
            m.payload.color.index = index;
            return vt_message_id::terminal_color;
        }

        case 110:
        case 111:
        case 112:
            m.payload.color.action = vt_color_action::reset;
            m.payload.color.target = code == 110   ? vt_color_target::foreground
                                     : code == 111 ? vt_color_target::background
                                                   : vt_color_target::cursor;
            return vt_message_id::terminal_color;

        default:
            _set_unknown_osc_text({});
            return vt_message_id::unknown_sequence;
        }
    }

    // 所有 private mode set/reset/query 都走同一条消息路径；模式号的含义由
    // 上层模式引擎按目录解释，parser 不再为任何具体模式号生成专用消息。
    vt_message_id _dispatch_private_mode(bool enabled, bool query) noexcept
    {
        const auto count = std::min<std::size_t>(_param_index, MAX_PARAMS);
        auto &payload = _msg.payload.private_mode;
        payload.modes = {_params.data(), count};
        payload.enabled = enabled;
        payload.query = query;
        return vt_message_id::private_mode;
    }

    vt_message_id _dispatch_ansi_mode(bool enabled, bool query) noexcept
    {
        const auto count = std::min<std::size_t>(_param_index, MAX_PARAMS);
        auto &payload = _msg.payload.ansi_mode;
        payload.modes = {_params.data(), count};
        payload.enabled = enabled;
        payload.query = query;
        return vt_message_id::ansi_mode;
    }

    // 根据 CSI final 字符和已收集参数生成消息；不支持的组合返回 continue_，
    // 由 _finish_seq 转成 unknown_sequence 供调用方决定是否透传。
    vt_message_id _dispatch_csi(char16_t terminator, bool has_parameters) noexcept
    {
        auto &m = _msg;
        const bool priv = _private_marker == u'?';

        // SGR 1006 鼠标：ESC [ < b ; x ; y M/m。坐标是 1-based，转入 payload
        // 时换算成 0-based；b 的位含义由 bridge 解释。
        if (_private_marker == u'<' || _intermediate == '<')
        {
            if (terminator == u'M' || terminator == u'm')
            {
                m.payload.mouse.encoding = static_cast<unsigned short>(_get_param(0, 0));
                m.payload.mouse.x = static_cast<short>(_get_positive_param(1, 1) - 1);
                m.payload.mouse.y = static_cast<short>(_get_positive_param(2, 1) - 1);
                m.payload.mouse.release = terminator == u'm';
                return vt_message_id::mouse_sgr;
            }
            if (!(_private_marker == u'<' && terminator == u'u'))
                return vt_message_id::continue_;
        }

        // 默认 count = 第一个参数，若未提供则为 1，0 也视为 1
        auto n = (_param_index > 0) ? _get_param(0, 1) : static_cast<short>(1);
        if (n == 0)
            n = 1;

        switch (terminator)
        {
        // 相对光标移动；dispatch 生成钳制后的 count payload。第二个参数是修饰键，
        // 输入方向用它算出 dwControlKeyState，输出方向忽略。
        case u'A':
            if (priv)
                return vt_message_id::continue_;
            m.payload.cursor_relative =
                vt_cursor_relative_payload{-1, 0, static_cast<short>(_clamp(n)), _modifier_param()};
            return vt_message_id::cursor_relative;
        case u'B':
            if (priv)
                return vt_message_id::continue_;
            m.payload.cursor_relative =
                vt_cursor_relative_payload{1, 0, static_cast<short>(_clamp(n)), _modifier_param()};
            return vt_message_id::cursor_relative;
        case u'C':
            if (priv)
                return vt_message_id::continue_;
            m.payload.cursor_relative =
                vt_cursor_relative_payload{0, 1, static_cast<short>(_clamp(n)), _modifier_param()};
            return vt_message_id::cursor_relative;
        case u'D':
            if (priv)
                return vt_message_id::continue_;
            m.payload.cursor_relative =
                vt_cursor_relative_payload{0, -1, static_cast<short>(_clamp(n)), _modifier_param()};
            return vt_message_id::cursor_relative;
        case u'E':
            if (priv)
                return vt_message_id::continue_;
            m.payload.count.value = _clamp(n);
            return vt_message_id::cursor_next_line;
        case u'F':
            if (priv)
                return vt_message_id::continue_;
            m.payload.count.value = _clamp(n);
            m.payload.count.modifier = _modifier_param();
            return vt_message_id::cursor_prev_line;
        // 绝对/坐标型光标定位；dispatch 生成钳制后的 position payload。
        case u'G':
            if (priv)
                return vt_message_id::continue_;
            m.payload.position.row = 0;
            m.payload.position.col = _get_positive_param(0, 1);
            return vt_message_id::cursor_position;
        case u'd':
            if (priv)
                return vt_message_id::continue_;
            m.payload.position.row = _get_positive_param(0, 1);
            m.payload.position.col = 0;
            return vt_message_id::cursor_position;
        case u'H':
        case u'f':
            if (priv)
                return vt_message_id::continue_;
            m.payload.position.row = _get_positive_param(0, 1);
            m.payload.position.col = _get_positive_param(1, 1);
            // Home/End 的带修饰键写法是 `CSI 1 ; N H`：行恒为 1，第二个参数是
            // 修饰键而不是列。输入方向据此识别 Shift/Ctrl+Home，输出方向仍然按
            // CUP(1,N) 处理。
            m.payload.position.modifier =
                (m.payload.position.row == 1 && _param_index > 1) ? _get_param(1, 1) : static_cast<short>(0);
            return vt_message_id::cursor_position;
        case u'u':
            if (_private_marker == '=')
            {
                m.payload.kitty_keyboard.action = vt_kitty_keyboard_action::set;
                m.payload.kitty_keyboard.flags = static_cast<std::uint16_t>(_clamp(_get_param(0, 0)));
                m.payload.kitty_keyboard.mode = static_cast<std::uint16_t>(_clamp(_get_param(1, 1)));
                return vt_message_id::kitty_keyboard;
            }
            if (_private_marker == '>')
            {
                m.payload.kitty_keyboard.action = vt_kitty_keyboard_action::push;
                m.payload.kitty_keyboard.flags = static_cast<std::uint16_t>(_clamp(_get_param(0, 0)));
                return vt_message_id::kitty_keyboard;
            }
            if (_private_marker == '<')
            {
                m.payload.kitty_keyboard.action = vt_kitty_keyboard_action::pop;
                m.payload.kitty_keyboard.mode = static_cast<std::uint16_t>(_clamp(_get_param(0, 1)));
                return vt_message_id::kitty_keyboard;
            }
            if (priv)
            {
                if (!has_parameters)
                {
                    m.payload.kitty_keyboard.action = vt_kitty_keyboard_action::query;
                    return vt_message_id::kitty_keyboard;
                }
                return vt_message_id::continue_;
            }
            if (!_private_marker)
                return vt_message_id::restore_cursor;
            return vt_message_id::continue_;

        // DEC private h/l / ANSI SM/RM
        case u'h':
            if (priv)
                return _dispatch_private_mode(true, false);
            return _dispatch_ansi_mode(true, false);
        case u'l':
            if (priv)
                return _dispatch_private_mode(false, false);
            return _dispatch_ansi_mode(false, false);

        // 滚动
        case u'S':
            m.payload.scroll = vt_scroll_payload{static_cast<short>(_clamp(n)), _modifier_param(), true};
            return vt_message_id::scroll;
        case u'T':
            m.payload.scroll = vt_scroll_payload{static_cast<short>(_clamp(n)), 0, false};
            return vt_message_id::scroll;

        // 窗口操作 (CSI … t)
        case u't': {
            if (priv)
            {
                return vt_message_id::continue_;
            }
            // CSI 8 ; height ; width t — resize text area (WT sends this on resize)
            auto p0 = _get_param(0);
            if (p0 == 1 || p0 == 2)
            {
                if (_private_marker != 0 || _intermediate != 0)
                {
                    return vt_message_id::continue_;
                }
                m.payload.visibility.visible = p0 == 1;
                return vt_message_id::window_visibility;
            }
            if (p0 == 8)
            {
                m.payload.resize.rows = static_cast<interop::row_count>(_clamp(_get_param(1)));
                m.payload.resize.cols = static_cast<interop::column_count>(_clamp(_get_param(2)));
                return (m.payload.resize.rows > 0 && m.payload.resize.cols > 0) ? vt_message_id::resize_window
                                                                                : vt_message_id::continue_;
            }
            if (p0 == 14)
            {
                m.payload.terminal_query.kind = vt_terminal_query_kind::text_area_pixels;
                return vt_message_id::terminal_query;
            }
            if (p0 == 16)
            {
                m.payload.terminal_query.kind = vt_terminal_query_kind::cell_size_pixels;
                return vt_message_id::terminal_query;
            }
            if (p0 == 18)
            {
                m.payload.terminal_query.kind = vt_terminal_query_kind::text_area_chars;
                return vt_message_id::terminal_query;
            }
            // CSI 4 ; height ; width t — resize in pixels (not supported, become text)
            return vt_message_id::continue_;
        }

        // 文本修改
        case u'@':
            m.payload.count.value = _clamp(n);
            return vt_message_id::insert_characters;
        case u'P':
            m.payload.count.value = _clamp(n);
            m.payload.count.modifier = _modifier_param();
            return vt_message_id::delete_characters;
        case u'X':
            m.payload.count.value = _clamp(n);
            return vt_message_id::erase_characters;
        case u'b':
            if (priv || _intermediate != 0)
                return vt_message_id::continue_;
            m.payload.count.value = _clamp(n);
            return vt_message_id::repeat_character;
        case u'L':
            m.payload.count.value = _clamp(n);
            return vt_message_id::insert_lines;
        case u'M':
            m.payload.count.value = _clamp(n);
            return vt_message_id::delete_lines;
        case u'J':
            m.payload.erase = vt_erase_payload{static_cast<short>(_clamp(_get_param(0))), priv};
            return vt_message_id::erase_in_display;
        case u'K':
            m.payload.erase = vt_erase_payload{static_cast<short>(_clamp(_get_param(0))), priv};
            return vt_message_id::erase_in_line;

        // SGR
        case u'm':
            m.payload.sgr = {};
            for (size_t i = 0; i != _param_index; ++i)
            {
                short v = _params[i];
                if (v == 0)
                {
                    // SGR parameters are applied left to right. A zero resets
                    // everything accumulated before it; later parameters still
                    // apply after the reset.
                    m.payload.sgr = {};
                    m.payload.sgr.set(vt_sgr_flag::reset);
                }
                else if (v == 1)
                    m.payload.sgr.set(vt_sgr_flag::bold);
                else if (v == 2)
                    m.payload.sgr.set(vt_sgr_flag::faint);
                else if (v == 3)
                    m.payload.sgr.set(vt_sgr_flag::italic);
                else if (v == 4)
                {
                    const auto sub = _get_subparam(i);
                    switch (sub)
                    {
                    case 0:
                        m.payload.sgr.clear(vt_sgr_flag::underline);
                        m.payload.sgr.underline_style = vt_underline_style::none;
                        break;
                    case 2:
                        m.payload.sgr.set(vt_sgr_flag::underline);
                        m.payload.sgr.underline_style = vt_underline_style::double_underline;
                        break;
                    case 3:
                        m.payload.sgr.set(vt_sgr_flag::underline);
                        m.payload.sgr.underline_style = vt_underline_style::curl;
                        break;
                    case 4:
                        m.payload.sgr.set(vt_sgr_flag::underline);
                        m.payload.sgr.underline_style = vt_underline_style::dotted;
                        break;
                    case 5:
                        m.payload.sgr.set(vt_sgr_flag::underline);
                        m.payload.sgr.underline_style = vt_underline_style::dashed;
                        break;
                    case -1:
                        m.payload.sgr.set(vt_sgr_flag::underline);
                        m.payload.sgr.underline_style = vt_underline_style::unspecified;
                        break;
                    case 1:
                        m.payload.sgr.set(vt_sgr_flag::underline);
                        m.payload.sgr.underline_style = vt_underline_style::single;
                        break;
                    default:
                        break;
                    }
                }
                else if (v == 21)
                {
                    m.payload.sgr.set(vt_sgr_flag::underline);
                    m.payload.sgr.underline_style = vt_underline_style::double_underline;
                }
                else if (v == 5)
                    m.payload.sgr.set(vt_sgr_flag::blink);
                else if (v == 7)
                    m.payload.sgr.set(vt_sgr_flag::negative);
                else if (v == 8)
                    m.payload.sgr.set(vt_sgr_flag::conceal);
                else if (v == 9)
                    m.payload.sgr.set(vt_sgr_flag::strikethrough);
                else if (v == 53)
                    m.payload.sgr.set(vt_sgr_flag::overline);
                else if (v == 55)
                    m.payload.sgr.clear(vt_sgr_flag::overline);
                else if (v == 22)
                {
                    m.payload.sgr.clear(vt_sgr_flag::bold);
                    m.payload.sgr.clear(vt_sgr_flag::faint);
                }
                else if (v == 23)
                    m.payload.sgr.clear(vt_sgr_flag::italic);
                else if (v == 24)
                {
                    m.payload.sgr.clear(vt_sgr_flag::underline);
                    m.payload.sgr.underline_style = vt_underline_style::none;
                }
                else if (v == 25)
                    m.payload.sgr.clear(vt_sgr_flag::blink);
                else if (v == 27)
                    m.payload.sgr.clear(vt_sgr_flag::negative);
                else if (v == 28)
                    m.payload.sgr.clear(vt_sgr_flag::conceal);
                else if (v == 29)
                    m.payload.sgr.clear(vt_sgr_flag::strikethrough);
                else if (v >= 30 && v <= 37)
                    m.payload.sgr.fg.set_index(static_cast<short>(v - 30));
                else if (v == 38 && i + 1 < _param_index)
                {
                    if (_params[i + 1] == 5 && i + 2 < _param_index)
                    {
                        m.payload.sgr.fg.set_index(_params[i + 2]);
                        i += 2;
                    }
                    else if (_params[i + 1] == 2 && i + 4 < _param_index)
                    {
                        m.payload.sgr.fg.set_rgb(static_cast<uint8_t>(_params[i + 2]),
                                                 static_cast<uint8_t>(_params[i + 3]),
                                                 static_cast<uint8_t>(_params[i + 4]));
                        i += 4;
                    }
                    else
                        return vt_message_id::continue_;
                }
                else if (v == 39)
                    m.payload.sgr.fg.set_default();
                else if (v >= 40 && v <= 47)
                    m.payload.sgr.bg.set_index(static_cast<short>(v - 40));
                else if (v == 48 && i + 1 < _param_index)
                {
                    if (_params[i + 1] == 5 && i + 2 < _param_index)
                    {
                        m.payload.sgr.bg.set_index(_params[i + 2]);
                        i += 2;
                    }
                    else if (_params[i + 1] == 2 && i + 4 < _param_index)
                    {
                        m.payload.sgr.bg.set_rgb(static_cast<uint8_t>(_params[i + 2]),
                                                 static_cast<uint8_t>(_params[i + 3]),
                                                 static_cast<uint8_t>(_params[i + 4]));
                        i += 4;
                    }
                    else
                        return vt_message_id::continue_;
                }
                else if (v == 58 && i + 1 < _param_index)
                {
                    if (_params[i + 1] == 5 && i + 2 < _param_index)
                    {
                        m.payload.sgr.underline.set_index(_params[i + 2]);
                        i += 2;
                    }
                    else if (_params[i + 1] == 2 && i + 4 < _param_index)
                    {
                        m.payload.sgr.underline.set_rgb(static_cast<uint8_t>(_params[i + 2]),
                                                        static_cast<uint8_t>(_params[i + 3]),
                                                        static_cast<uint8_t>(_params[i + 4]));
                        i += 4;
                    }
                    else
                        return vt_message_id::continue_;
                }
                else if (v == 59)
                    m.payload.sgr.underline.set_default();
                else if (v == 49)
                    m.payload.sgr.bg.set_default();
                else if (v >= 90 && v <= 97)
                    m.payload.sgr.fg.set_index(static_cast<short>(v - 90 + 8));
                else if (v >= 100 && v <= 107)
                    m.payload.sgr.bg.set_index(static_cast<short>(v - 100 + 8));
            }
            return vt_message_id::sgr;

        // 光标形状
        case u'q':
            if (_private_marker == u'>' && _intermediate == 0)
            {
                m.payload.terminal_query.kind = vt_terminal_query_kind::xtversion;
                return vt_message_id::terminal_query;
            }
            if (_intermediate == ' ')
            {
                m.payload.cursor_shape = _clamp(_get_param(0));
                return vt_message_id::set_cursor_shape;
            }
            if (_intermediate == '"')
            {
                m.payload.protection.protected_mode = _get_param(0, 0) == 1;
                return vt_message_id::set_character_protection;
            }
            return vt_message_id::continue_;

        // 制表符。`CSI I` 没有任何参数、私有标记或 intermediate 时同时是
        // 输入方向的焦点进入；输出方向按 CHT 1 处理（见 apply）。
        case u'I':
            if (priv || _intermediate != 0)
            {
                return vt_message_id::continue_;
            }
            if (!has_parameters)
            {
                if constexpr (Direction == vt_direction::input)
                {
                    m.payload.focus = vt_focus_payload{true};
                    return vt_message_id::focus;
                }
                m.payload.count.value = 1;
                return vt_message_id::cursor_forward_tab;
            }
            if constexpr (Direction == vt_direction::input)
            {
                m.payload.control = vt_control_payload{0x09};
                return vt_message_id::input_control;
            }
            m.payload.count.value = _clamp(n);
            return vt_message_id::cursor_forward_tab;
        case u'O':
            // 输出方向对 `CSI O` 没有动作；输入方向是焦点离开。
            if (priv || _intermediate != 0 || has_parameters)
            {
                return vt_message_id::continue_;
            }
            if constexpr (Direction == vt_direction::input)
            {
                m.payload.focus = vt_focus_payload{false};
                return vt_message_id::focus;
            }
            return vt_message_id::noop;
        case u'Z':
            m.payload.count.value = _clamp(n);
            return vt_message_id::cursor_backward_tab;
        case u'g':
            switch (_get_param(0))
            {
            case 0:
                m.payload.tab_stop.action = vt_tab_stop_action::clear_current;
                return vt_message_id::tab_stop;
            case 3:
                m.payload.tab_stop.action = vt_tab_stop_action::clear_all;
                return vt_message_id::tab_stop;
            default:
                return vt_message_id::continue_;
            }

        // 滚动边距
        case u'r':
            m.payload.scroll_region.top = _clamp(_get_param(0, 1));
            m.payload.scroll_region.bottom = _clamp(_get_param(1, 0));
            return vt_message_id::set_scrolling_region;

        // 左右边距；模式 69 关闭时由上层解释为 ANSI 保存光标。
        case u's':
            if (priv)
            {
                return vt_message_id::continue_;
            }
            m.payload.horizontal_margin.left = _get_param(0, 0);
            m.payload.horizontal_margin.right = _get_param(1, 0);
            return vt_message_id::set_left_right_margin;

        // 查询
        case u'n':
            if (priv)
            {
                if (_get_param(0) == 6)
                {
                    m.payload.terminal_query.kind = vt_terminal_query_kind::extended_cursor_position;
                    return vt_message_id::terminal_query;
                }
                return vt_message_id::continue_;
            }
            if (_get_param(0) == 5)
            {
                m.payload.terminal_query.kind = vt_terminal_query_kind::operating_status;
                return vt_message_id::terminal_query;
            }
            if (_get_param(0) == 6)
            {
                m.payload.terminal_query.kind = vt_terminal_query_kind::cursor_position;
                return vt_message_id::terminal_query;
            }
            return vt_message_id::continue_;
        case u'c':
            switch (_private_marker)
            {
            case 0:
                m.payload.terminal_query.kind = vt_terminal_query_kind::device_attributes;
                return vt_message_id::terminal_query;
            case u'>':
                m.payload.terminal_query.kind = vt_terminal_query_kind::secondary_device_attributes;
                return vt_message_id::terminal_query;
            case u'=':
                m.payload.terminal_query.kind = vt_terminal_query_kind::tertiary_device_attributes;
                return vt_message_id::terminal_query;
            default:
                return vt_message_id::continue_;
            }

        // CSI Q 在输入方向是 F2；输出引擎不认它，apply() 走 default 忽略。
        case u'Q':
            if constexpr (Direction == vt_direction::input)
            {
                _set_key(_msg, vt_key_code::f2, _modifier_param(), false);
                return vt_message_id::key;
            }
            return vt_message_id::continue_;

        // CPR 应答: CSI Pl ; Pc R — 终端对 DSR CPR (\x1b[6n) 的应答；
        // extended CPR 应答额外带 page: CSI ? Pl ; Pc ; Pp R。
        case u'R':
            if (priv)
            {
                if (_param_index < 2)
                {
                    return vt_message_id::continue_;
                }
                m.payload.cpr.row = _clamp(_get_param(0, 1));
                m.payload.cpr.col = _clamp(_get_param(1, 1));
                m.payload.cpr.page = _clamp(_get_param(2, 1));
                m.payload.cpr.extended = true;
                return (m.payload.cpr.row > 0 && m.payload.cpr.col > 0 && m.payload.cpr.page > 0)
                           ? vt_message_id::cpr_response
                           : vt_message_id::continue_;
            }
            // _param_index 至少为 1（序列结束时 _add_param 会提交一次）；只有
            // 真正写了数字或分号才会继续增长，所以 == 1 表示没有参数，此时
            // 这条序列是 F3 的 CSI 拼写而不是 CPR 应答。
            if (_param_index == 1)
            {
                if constexpr (Direction == vt_direction::input)
                {
                    _set_key(_msg, vt_key_code::f3, _modifier_param(), false);
                    return vt_message_id::key;
                }
                return vt_message_id::continue_;
            }
            m.payload.cpr.row = _clamp(_get_param(0, 1));
            m.payload.cpr.col = _clamp(_get_param(1, 1));
            m.payload.cpr.page = 1;
            m.payload.cpr.extended = false;
            return (m.payload.cpr.row > 0 && m.payload.cpr.col > 0) ? vt_message_id::cpr_response
                                                                    : vt_message_id::continue_;

        // 软复位、ANSI/DECRQM mode 查询
        case u'p':
            if (priv && _intermediate == '$')
                return _dispatch_private_mode(false, true);
            if (!priv && _intermediate == '$')
                return _dispatch_ansi_mode(false, true);
            if (_intermediate == '!')
            {
                _msg.payload.reset.kind = vt_reset_payload::scope::soft;
                return vt_message_id::reset;
            }
            return vt_message_id::continue_;

        // Win32 Input Mode 键盘事件: \x1b[Vk;Sc;Uc;Kd;Cs;Rc_
        case u'_': {
            if constexpr (Direction != vt_direction::input)
            {
                return vt_message_id::continue_;
            }
            // 参数格式: CSI params _  其中 params = Vk;Sc;Uc;Kd;Cs;Rc
            // 至少需要 Vk + KeyDown (2 个参数), 其余使用默认值
            vt_key_payload key{};
            key.win32 = true;
            key.virtual_key = static_cast<unsigned short>(_clamp(_get_param(0, 0)));
            key.scan_code = static_cast<unsigned short>(_clamp(_get_param(1, 0)));
            key.character = static_cast<char16_t>(_clamp(_get_param(2, 0)));
            key.key_down = _get_param(3, 0) != 0;
            key.control_state = static_cast<unsigned long>(_clamp(_get_param(4, 0)));
            key.repeat_count = static_cast<unsigned short>(_clamp(_get_param(5, 1)));
            if (key.repeat_count == 0)
                key.repeat_count = 1;
            m.payload.key = key;
            return vt_message_id::key;
        }

        // DECIC/DECDC: CSI Ps ' } / CSI Ps ' ~
        case u'}':
            if (_intermediate == '\'' && !priv)
            {
                m.payload.count.value = _clamp(n);
                return vt_message_id::insert_columns;
            }
            return vt_message_id::continue_;

        // 终端键盘功能键。第二个参数是修饰键，输入方向用它算出
        // dwControlKeyState，输出方向忽略。
        case u'~': {
            if (_intermediate == '\'' && !priv)
            {
                m.payload.count.value = _clamp(n);
                return vt_message_id::delete_columns;
            }
            const auto identifier = _get_param(0);
            if constexpr (Direction == vt_direction::input)
            {
                const auto code = _generic_key_code(identifier);
                if (code == vt_key_code::invalid)
                {
                    return vt_message_id::continue_;
                }
                _set_key(m, code, _modifier_param(), identifier >= 1 && identifier <= 6);
                return vt_message_id::key;
            }
            return vt_message_id::continue_;
        }
        default:
            return vt_message_id::continue_;
        }
    }
};

} // namespace corehost::vtparser
