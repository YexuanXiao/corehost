// ── conpty/vt_parser.hpp ──────────────────────────
// Layer 2: VT/CSI/OSC 序列解析器 (char16_t 输入, 零分配视图)
//
// 设计目标：
//   · 完全以 Unicode 码点 (char16_t) 作为输入，调用方负责 UTF-8 解码。
//   · 无法识别的序列以 unknown_sequence 返回，raw_sequence 指向完整原文；
//     对 OSC 这类可以安全降级的序列，msg.payload.text 只指向可显示部分。
//   · vt_message 中的 title/text 为 std::u16string_view。continue_text 指向
//     本次 parse 输入范围；text/unknown_sequence/set_window_title 指向内部
//     _raw，因为这些消息需要跨字符累计或保留完整控制序列原文。
//   · parse(range) 返回 vt_parse_result，continue_ 表示没有可消费消息，
//     continue_text/text 表示普通文本，unknown_sequence 表示未知/错误序列，
//     其余为具体控制序列 id。
//   · 提供 reset() 方法，在调用方消费 result 后统一清空当前消息和内部
//     raw 缓冲区，让下一次 parse(range) 从 ground 状态继续。
//
// 使用方式：
//   raw_u16buffer raw;
//   vt_parser p{raw};
//   while (!code_points.empty()) {
//       vt_parse_result result = p.parse(code_points);
//       code_points.remove_prefix(result.consumed);
//       if (result.id != vt_message_id::continue_) {
//           switch (result.id) {
//               case vt_message_id::text_ascii:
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
enum class vt_message_id
{
    continue_text = 0, // 非 ASCII ground 文本块 → echo + 插入行缓冲
    continue_ = 1,     // 输入不足 / 转义内部状态 → 无操作
    text_ascii = 2,    // 纯 ASCII ground 文本块（>= 0x20 且 < 0x7F）→ 可批量写 cell
    unknown_sequence,  // 无法识别或语法错误的 ESC/CSI/OSC/SS3 序列

    // 文本之外的 OSC/窗口元数据。title 会写入本地状态；OSC 8 只透传给
    // 宿主终端，corehost 不建模 hyperlink 属性。
    set_window_title,
    private_mode,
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
    cursor_up,
    cursor_down,
    cursor_forward,
    cursor_backward,
    cursor_next_line,
    cursor_prev_line,
    cursor_forward_tab,
    cursor_backward_tab,
    cursor_vert_absolute,
    cursor_horiz_absolute,
    cursor_position,
    save_cursor,
    restore_cursor,
    ansi_restore_cursor,
    set_cursor_shape,

    // Tab、keypad 和 G0 charset 模式。它们影响终端输入/字符解释或本地 tab
    // stop，不属于屏幕内容本身。
    horizontal_tab_set,
    tab_clear_current,
    tab_clear_all,
    keypad_app_mode,
    keypad_numeric_mode,
    designate_charset_line_drawing,
    designate_charset_ascii,

    // 屏幕缓冲区编辑和终端缓冲区模式。这些消息通常同时影响宿主终端 VT
    // 输出和 corehost 的本地 Console API 可见状态。
    scroll_up,
    scroll_down,
    insert_characters,
    delete_characters,
    erase_characters,
    insert_lines,
    delete_lines,
    erase_in_display,
    erase_in_line,
    set_scrolling_region,
    set_left_right_margin,
    set_line_rendition,
    resize_window, // \x1b[8;height;width t — terminal resize notification
    window_show,   // \x1b[1 t — de-iconify / show window (XTWINOPS)
    window_hide,   // \x1b[2 t — iconify / hide window (XTWINOPS)

    // 图形属性修改。payload.sgr 只保存本条消息显式设置/清除的属性，不是完整
    // 当前属性快照；OSC 4 调色板只透传给宿主终端，本地只保存 message payload。
    sgr,
    set_palette_color,

    // 终端命令、查询和响应。查询会注入响应或透传给终端；响应来自终端，不是
    // 用户输入。
    soft_reset,
    full_reset, // ESC c — RIS，硬复位
    report_cursor_position,
    device_attributes,
    vt52_identify, // ESC Z — VT52 Identify
    cpr_response, // \x1b[Pl;PcR — 终端对 DSR CPR 的应答

    // 键盘输入消息。输入方向会转换为 INPUT_RECORD 或 cooked 编辑动作；输出
    // 方向不应把这些 id 写给 vt_out。
    win32_input_key, // \x1b[Vk;Sc;Uc;Kd;Cs;Rc_ — Win32 Input Mode 键盘事件
    mouse_sgr,       // \x1b[<b;x;yM/m — SGR 1006 鼠标（1-based 坐标）
    key_up,
    key_down,
    key_right,
    key_left,
    key_home,
    key_end,
    key_insert,
    key_delete,
    key_page_up,
    key_page_down,
    key_f1,
    key_f2,
    key_f3,
    key_f4,
    key_f5,
    key_f6,
    key_f7,
    key_f8,
    key_f9,
    key_f10,
    key_f11,
    key_f12,
    key_ctrl_up,
    key_ctrl_down,
    key_ctrl_right,
    key_ctrl_left,
    char_backspace,
    char_del,
    char_sub,
    char_esc,
    char_nul,
    char_control, // 其他 C0 控制字符，payload.count 保存原始字符值

    // 方向相关但字节序列唯一的输入/输出序列。解析器只负责识别"是哪条
    // 序列"，语义由消费方决定：输入方向把 CSI I / CSI O 当焦点，输出方向
    // 把 CSI I 当 CHT；ESC + 字符在输入方向是 Alt+字符。
    focus_in,      // CSI I（无参数）
    focus_out,     // CSI O（无参数）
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
    // VT row 参数，1-based。0 不是合法位置；reset 后恢复到 1。
    short row = 1;
    // VT column 参数，1-based。调用方进入 console_state 时再转为 0-based。
    short col = 1;
    // 序列的修饰键参数（1 + SHIFT/ALT/CTRL 位）。0 表示序列没有写这个参数。
    // `CSI 1;5H` 在输入方向是 Ctrl+Home，输出方向是 CUP(1,5)，只能靠它区分。
    // 只有 `CSI 1;NH`（行恒为 1）被当作修饰键形式。
    short modifier = 0;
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

struct vt_palette_payload
{
    // OSC 4 palette index。
    short index = 0;
    // OSC 4 RGB 红色分量。
    uint8_t r = 0;
    // OSC 4 RGB 绿色分量。
    uint8_t g = 0;
    // OSC 4 RGB 蓝色分量。
    uint8_t b = 0;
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
};

// 把 SGR 属性枚举转换成 bit mask，供 set_flags/clear_flags 共用同一位定义。
[[nodiscard]] constexpr uint16_t vt_sgr_flag_bit(vt_sgr_flag flag) noexcept
{
    return static_cast<uint16_t>(flag);
}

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

struct vt_win32_key_payload
{
    // Win32 virtual-key code。
    unsigned short vk = 0;
    // Win32 scan code。
    unsigned short sc = 0;
    // KEY_EVENT_RECORD::uChar.UnicodeChar；0 表示该键没有字符载荷。
    char16_t uc = 0;
    // true 表示 KEY_DOWN，false 表示 KEY_UP。
    bool key_down = false;
    // KEY_EVENT_RECORD::dwControlKeyState 修饰键和键盘状态标志。
    unsigned long control_state = 0;
    // KEY_EVENT_RECORD::wRepeatCount；Win32Input 序列未提供时至少为 1。
    unsigned short repeat_count = 1;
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

union vt_message_payload {
    // continue_text/text/unknown_sequence 的字符视图；continue_text 指向
    // 本次 parse 输入，其它文本消息指向 parser raw 缓冲。
    std::u16string_view text; // OSC 0/2 标题视图，指向 parser raw 缓冲。
    std::u16string_view title;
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
    // OSC 4 调色板参数。
    vt_palette_payload palette;
    // OSC 8 hyperlink 参数。
    vt_hyperlink_payload hyperlink;
    // OSC 133 semantic prompt: kind (A/B/C/D) + argument。
    vt_semantic_payload semantic;
    // CPR 响应坐标，1-based。
    vt_position_payload cpr;
    // SGR 图形属性修改。
    vt_sgr_payload sgr;
    // Win32 Input Mode 键盘事件。
    vt_win32_key_payload win32_key;
    // SGR 1006 鼠标事件。
    vt_mouse_payload mouse;
    // DEC private mode h/l（鼠标、bracketed paste、focus 等）。
    vt_private_mode_payload private_mode;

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
    // 本次结果对应的无损原始输出范围。控制序列和控制字符指向 parser 内部
    // raw 缓冲，文本指向本次 parse 输入；只在下一次 parse/reset 或调用方
    // 修改输入前有效。continue_ 时为空。
    std::u16string_view raw_output;
};

// ── vt_parser ────────────────────────────────────────
class vt_parser
{
    // CSI 参数数量上限。与 conhost 一致：保存前 32 个参数，超出的参数忽略。
    static constexpr size_t MAX_PARAMS = 32;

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

    [[nodiscard]] vt_parse_result parse(std::u16string_view input) noexcept
    {
        if (input.empty())
            return {};

        const auto input_size = input.size();
        size_t i = 0;
        if (_mode == parser_mode::ground)
        {
            // The scanner returns one homogeneous block and reports its kind in
            // the same pass. A pure ASCII block becomes text_ascii so the cell
            // writer can bulk-fill it; a non-ASCII block stays continue_text and
            // keeps the cluster scan. A control character yields length 0 here
            // and is handled by _parse_ground_control below.
            bool ascii = true;
            const auto text_run = _direct_ground_text_run_length(input, ascii);
            if (text_run != 0)
            {
                _msg.payload.text = input.substr(0, text_run);
                return _make_result(ascii ? vt_message_id::text_ascii : vt_message_id::continue_text, text_run, input);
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
        return {vt_message_id::continue_, input_size};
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
        auto message = vt_message{};
        auto raw_sequence = std::u16string_view{};
        auto raw_output = std::u16string_view{};
        if (id != vt_message_id::continue_)
        {
            message = _msg;
            raw_sequence = _raw_sequence();
            raw_output = raw_sequence.empty() ? input.substr(0, std::min(consumed, input.size())) : raw_sequence;
        }
        return {
            id,
            consumed,
            raw_sequence,
            message,
            _vt52_sequence,
            raw_output,
        };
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
            return vt_message_id::char_nul;
        case ground_char_kind::bell:
            return vt_message_id::bell;
        case ground_char_kind::backspace:
            return vt_message_id::char_backspace;
        case ground_char_kind::del:
            return vt_message_id::char_del;
        case ground_char_kind::sub:
            return vt_message_id::char_sub;
        case ground_char_kind::tab:
            return vt_message_id::cursor_forward_tab;
        case ground_char_kind::carriage_return:
            return vt_message_id::carriage_return;
        case ground_char_kind::line_feed:
            return vt_message_id::line_feed;
        default:
            return vt_message_id::char_control;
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

    // APC/DCS 字符串体：BEL 可直接结束 APC；ESC 进入 ST 等待。
    [[nodiscard]] vt_message_id _parse_string(char16_t ch) noexcept
    {
        if (ch == 0x07)
        {
            _mode = parser_mode::ground;
            return _end_string();
        }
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
            _mode = parser_mode::ground;
            return _end_string();
        }

        _set_unknown_sequence(_seq_start);
        _mode = parser_mode::ground;
        return vt_message_id::unknown_sequence;
    }

    [[nodiscard]] vt_message_id _end_string() noexcept
    {
        _msg.payload.text = {_raw.data() + _seq_start, _raw.size() - _seq_start};
        return _string_id;
    }

    [[nodiscard]] vt_message_id _parse_csi(char16_t ch) noexcept
    {
        switch (_classify_csi_char(ch))
        {
        case csi_char_kind::control:
            _set_unknown_sequence(_seq_start);
            _mode = parser_mode::ground;
            _reset_params();
            return vt_message_id::unknown_sequence;
        case csi_char_kind::digit:
            // 参数按 int 累积并饱和到 max_parameter_value，累加过程中不溢出。
            _current_param = _clamp(_current_param * 10 + (ch - u'0'));
            _has_param = true;
            return vt_message_id::continue_;
        case csi_char_kind::semicolon:
            _add_param();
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
        case u'(':
            _intermediate = '(';
            return vt_message_id::continue_; // 等待字符集终态
        case u'#':
            _intermediate = '#';
            return vt_message_id::continue_; // 等待 line rendition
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
        default:
            _mode = parser_mode::ground;
            if (_intermediate == '(')
            {
                _intermediate = 0;
                auto id = _dispatch_charset(ch);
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
        if (ch == 0x7F)
        {
            return vt_message_id::continue_;
        }
        if (_is_c0_or_del(ch))
        {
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
            _msg.payload.count.value = 1;
            return vt_message_id::cursor_up;
        case u'B':
            _msg.payload.count.value = 1;
            return vt_message_id::cursor_down;
        case u'C':
            _msg.payload.count.value = 1;
            return vt_message_id::cursor_forward;
        case u'D':
            _msg.payload.count.value = 1;
            return vt_message_id::cursor_backward;
        case u'F':
            return vt_message_id::designate_charset_line_drawing;
        case u'G':
            return vt_message_id::designate_charset_ascii;
        case u'H':
            _msg.payload.position.row = 1;
            _msg.payload.position.col = 1;
            _msg.payload.position.modifier = 0;
            return vt_message_id::cursor_position;
        case u'I':
            return vt_message_id::reverse_index;
        case u'J':
            _msg.payload.erase_mode = 0;
            return vt_message_id::erase_in_display;
        case u'K':
            _msg.payload.erase_mode = 0;
            return vt_message_id::erase_in_line;
        case u'Z':
            return vt_message_id::vt52_identify;
        case u'=':
            return vt_message_id::keypad_app_mode;
        case u'>':
            return vt_message_id::keypad_numeric_mode;
        case u'<': {
            _last_mode_params[0] = 2;
            auto &payload = _msg.payload.private_mode;
            payload.modes = {_last_mode_params.data(), 1};
            payload.enabled = true;
            payload.query = false;
            _ansi_mode = true;
            return vt_message_id::private_mode;
        }
        default:
            return vt_message_id::continue_;
        }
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

        const auto control_id = _control_id_from_ground_kind(kind);
        if (kind == ground_char_kind::carriage_return || kind == ground_char_kind::line_feed)
        {
            _msg.payload.text = {};
            return control_id;
        }

        if (kind == ground_char_kind::tab)
        {
            // Tab 在状态层表现为 cursor_forward_tab，在输入层表现为 VK_TAB。
            _msg.payload.count.value = 1;
            return control_id;
        }

        // 其他 C0/DEL 控制字符：保存原始值，输入层需要把它还原成
        // KEY_EVENT（例如 Ctrl+Q 的 0x11）或按 VT 原文透传。
        _msg.payload.count.value = static_cast<short>(ch);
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
    // unknown_sequence、OSC title 的 view 指向该缓冲。continue_text 不使用它。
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
    // 当前结果是否来自 VT52 语法，见 vt_parse_result::vt52。
    bool _vt52_sequence = false;
    // ── CSI 参数收集 ──
    // _params 保存已经被 ';' 结束的参数；_current_param 保存正在累积的参数。
    // _param_index 是已提交参数数量，范围 0..MAX_PARAMS。
    // 参数用 int 存储，累积时饱和到 max_parameter_value（65535），避免在 32767 先溢出。
    std::array<int, MAX_PARAMS> _params{};
    // 当前模式命令冻结的参数。vt_private_mode_payload 用 span 指向这里，
    // 因此消费方必须在同一同步 parse 循环中先处理完当前结果。
    std::array<int, MAX_PARAMS> _last_mode_params{};
    size_t _param_index = 0;
    int _current_param = 0;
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

    // ── 内部辅助函数 ──

    // 重置 CSI 参数收集状态；每条 CSI 结束或非法中断后必须调用。
    void _reset_params() noexcept
    {
        _params.fill(0);
        _param_index = 0;
        _current_param = 0;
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
            _params[_param_index++] = _current_param;
        _current_param = 0;
        _has_param = false;
    }

    // 获取第 i 个已收集 CSI 参数；未提供该参数时返回调用方指定的默认值。
    [[nodiscard]] int _get_param(size_t i, int d = 0) const noexcept
    {
        return (i < _param_index) ? _params[i] : d;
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
    [[nodiscard]] static vt_message_id _dispatch_generic_key(short identifier) noexcept
    {
        switch (identifier)
        {
        case 1:
            return vt_message_id::key_home;
        case 2:
            return vt_message_id::key_insert;
        case 3:
            return vt_message_id::key_delete;
        case 4:
            return vt_message_id::key_end;
        case 5:
            return vt_message_id::key_page_up;
        case 6:
            return vt_message_id::key_page_down;
        case 15:
            return vt_message_id::key_f5;
        case 17:
            return vt_message_id::key_f6;
        case 18:
            return vt_message_id::key_f7;
        case 19:
            return vt_message_id::key_f8;
        case 20:
            return vt_message_id::key_f9;
        case 21:
            return vt_message_id::key_f10;
        case 23:
            return vt_message_id::key_f11;
        case 24:
            return vt_message_id::key_f12;
        default:
            return vt_message_id::continue_;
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
            return vt_message_id::horizontal_tab_set;
        case u'c':
            return vt_message_id::full_reset;
        case u'=':
            return vt_message_id::keypad_app_mode;
        case u'>':
            return vt_message_id::keypad_numeric_mode;
        default:
            // ESC + 单个可打印字符：输入方向是 Alt+字符，字符值由 payload 携带。
            _msg.payload.count.value = static_cast<short>(code);
            return vt_message_id::esc_character;
        }
    }

    // 分发 SS3 键盘序列（ESC O + final）；这些输入应转换为结构化键消息。
    vt_message_id _dispatch_ss3(char16_t code) noexcept
    {
        switch (code)
        {
        case u'A':
            return vt_message_id::key_up;
        case u'B':
            return vt_message_id::key_down;
        case u'C':
            return vt_message_id::key_right;
        case u'D':
            return vt_message_id::key_left;
        case u'H':
            return vt_message_id::key_home;
        case u'F':
            return vt_message_id::key_end;
        case u'P':
            return vt_message_id::key_f1;
        case u'Q':
            return vt_message_id::key_f2;
        case u'R':
            return vt_message_id::key_f3;
        case u'S':
            return vt_message_id::key_f4;
        default:
            return vt_message_id::continue_;
        }
    }

    // 分发 ESC # 3/4/5/6 line rendition。
    vt_message_id _dispatch_line_rendition(char16_t final) noexcept
    {
        if (final < u'3' || final > u'6')
        {
            return vt_message_id::continue_;
        }
        _msg.payload.line_rendition = static_cast<short>(final - u'0');
        return vt_message_id::set_line_rendition;
    }

    // 分发 G0 字符集选择；当前只建模 DEC line drawing 和 ASCII。
    vt_message_id _dispatch_charset(char16_t final) noexcept
    {
        if (final == u'0')
            return vt_message_id::designate_charset_line_drawing;
        if (final == u'B')
            return vt_message_id::designate_charset_ascii;
        return vt_message_id::continue_;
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
        const auto value = corehost::utility::parse_integer_prefix<std::uint8_t>(buf, pos, 16, 2);
        if (pos == start)
        {
            return 0;
        }

        // 跳过可能存在的分隔符 '/'
        auto slash_end = std::ranges::find_if(buf.begin() + pos, buf.end(), is_not_slash);
        pos = static_cast<size_t>(slash_end - buf.begin());

        return value.value_or(0);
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
        if (pos >= seq_size || seq[pos] != u';')
            return vt_message_id::continue_;
        ++pos; // 跳过分号

        // 查找终止符：BEL (0x07) 或 ST (ESC \)
        auto indices = std::views::iota(pos, seq.size());
        auto terminator = std::ranges::find_if(indices, osc_terminator_predicate{seq});
        const auto end_pos = terminator == indices.end() ? std::u16string_view::npos : *terminator;
        if (end_pos == std::u16string_view::npos)
            return vt_message_id::continue_;

        // payload 在 _raw 中的绝对位置和长度
        size_t payload_start = _seq_start + pos;
        size_t payload_len = end_pos - pos;
        std::u16string_view payload(_raw.data() + payload_start, payload_len);

        switch (code)
        {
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
            // 设置调色板颜色：索引;rgb:r/g/b
            size_t p = 0;
            m.payload.palette.index = _parse_osc_decimal_8(payload, p);
            // 跳过分号（如果存在）
            if (p < payload.size() && payload[p] == u';')
                ++p;
            // 期望 "rgb:" 前缀
            if (p + 4 <= payload.size() && (payload[p] == u'r' || payload[p] == u'R') &&
                (payload[p + 1] == u'g' || payload[p + 1] == u'G') &&
                (payload[p + 2] == u'b' || payload[p + 2] == u'B') && payload[p + 3] == u':')
            {
                p += 4;
                size_t p_before = p;
                m.payload.palette.r = _parse_osc_hex_8(payload, p);
                m.payload.palette.g = _parse_osc_hex_8(payload, p);
                m.payload.palette.b = _parse_osc_hex_8(payload, p);
                // 至少有一个颜色分量被成功解析才认为成功
                if (p == p_before)
                {
                    _set_unknown_osc_text({});
                    return vt_message_id::unknown_sequence;
                }
                return vt_message_id::set_palette_color;
            }
            _set_unknown_osc_text({});
            return vt_message_id::unknown_sequence;
        }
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
        std::copy_n(_params.begin(), count, _last_mode_params.begin());
        auto &payload = _msg.payload.private_mode;
        payload.modes = {_last_mode_params.data(), count};
        payload.enabled = enabled;
        payload.query = query;
        return vt_message_id::private_mode;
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
            m.payload.count.value = _clamp(n);
            m.payload.count.modifier = _modifier_param();
            return vt_message_id::cursor_up;
        case u'B':
            if (priv)
                return vt_message_id::continue_;
            m.payload.count.value = _clamp(n);
            m.payload.count.modifier = _modifier_param();
            return vt_message_id::cursor_down;
        case u'C':
            if (priv)
                return vt_message_id::continue_;
            m.payload.count.value = _clamp(n);
            m.payload.count.modifier = _modifier_param();
            return vt_message_id::cursor_forward;
        case u'D':
            if (priv)
                return vt_message_id::continue_;
            m.payload.count.value = _clamp(n);
            m.payload.count.modifier = _modifier_param();
            return vt_message_id::cursor_backward;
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
            m.payload.position.col = _get_positive_param(0, 1);
            return vt_message_id::cursor_horiz_absolute;
        case u'd':
            if (priv)
                return vt_message_id::continue_;
            m.payload.position.row = _get_positive_param(0, 1);
            return vt_message_id::cursor_vert_absolute;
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
            if (!priv)
                return vt_message_id::ansi_restore_cursor;
            return vt_message_id::continue_;

        // DEC private h/l
        case u'h':
            if (!priv)
                return vt_message_id::continue_;
            return _dispatch_private_mode(true, false);
        case u'l':
            if (!priv)
                return vt_message_id::continue_;
            return _dispatch_private_mode(false, false);

        // 滚动
        case u'S':
            m.payload.count.value = _clamp(n);
            m.payload.count.modifier = _modifier_param();
            return vt_message_id::scroll_up;
        case u'T':
            m.payload.count.value = _clamp(n);
            return vt_message_id::scroll_down;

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
                return p0 == 1 ? vt_message_id::window_show : vt_message_id::window_hide;
            }
            if (p0 == 8)
            {
                m.payload.resize.rows = static_cast<interop::row_count>(_clamp(_get_param(1)));
                m.payload.resize.cols = static_cast<interop::column_count>(_clamp(_get_param(2)));
                return (m.payload.resize.rows > 0 && m.payload.resize.cols > 0) ? vt_message_id::resize_window
                                                                                : vt_message_id::continue_;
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
        case u'L':
            m.payload.count.value = _clamp(n);
            return vt_message_id::insert_lines;
        case u'M':
            m.payload.count.value = _clamp(n);
            return vt_message_id::delete_lines;
        case u'J':
            m.payload.erase_mode = _clamp(_get_param(0));
            return vt_message_id::erase_in_display;
        case u'K':
            m.payload.erase_mode = _clamp(_get_param(0));
            return vt_message_id::erase_in_line;

        // SGR
        case u'm':
            m.payload.sgr = {};
            for (size_t i = 0; i != _param_index; ++i)
            {
                short v = _params[i];
                if (v == 0)
                    m.payload.sgr.set(vt_sgr_flag::reset);
                else if (v == 1)
                    m.payload.sgr.set(vt_sgr_flag::bold);
                else if (v == 2)
                    m.payload.sgr.set(vt_sgr_flag::faint);
                else if (v == 3)
                    m.payload.sgr.set(vt_sgr_flag::italic);
                else if (v == 4)
                    m.payload.sgr.set(vt_sgr_flag::underline);
                else if (v == 5)
                    m.payload.sgr.set(vt_sgr_flag::blink);
                else if (v == 7)
                    m.payload.sgr.set(vt_sgr_flag::negative);
                else if (v == 8)
                    m.payload.sgr.set(vt_sgr_flag::conceal);
                else if (v == 9)
                    m.payload.sgr.set(vt_sgr_flag::strikethrough);
                else if (v == 22)
                {
                    m.payload.sgr.clear(vt_sgr_flag::bold);
                    m.payload.sgr.clear(vt_sgr_flag::faint);
                }
                else if (v == 23)
                    m.payload.sgr.clear(vt_sgr_flag::italic);
                else if (v == 24)
                    m.payload.sgr.clear(vt_sgr_flag::underline);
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
            if (_intermediate == ' ')
            {
                m.payload.cursor_shape = _clamp(_get_param(0));
                return vt_message_id::set_cursor_shape;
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
                m.payload.count.value = 1;
                return vt_message_id::focus_in;
            }
            m.payload.count.value = _clamp(n);
            return vt_message_id::cursor_forward_tab;
        case u'O':
            // 输出方向对 `CSI O` 没有动作；输入方向是焦点离开。
            if (priv || _intermediate != 0 || has_parameters)
            {
                return vt_message_id::continue_;
            }
            return vt_message_id::focus_out;
        case u'Z':
            m.payload.count.value = _clamp(n);
            return vt_message_id::cursor_backward_tab;
        case u'g':
            switch (_get_param(0))
            {
            case 0:
                return vt_message_id::tab_clear_current;
            case 3:
                return vt_message_id::tab_clear_all;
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
            if (_get_param(0) == 6)
                return vt_message_id::report_cursor_position;
            return vt_message_id::continue_;
        case u'c':
            return vt_message_id::device_attributes;

        // CSI Q 在输入方向是 F2；输出引擎不认它，apply() 走 default 忽略。
        case u'Q':
            m.payload.count.modifier = _modifier_param();
            return vt_message_id::key_f2;

        // CPR 应答: CSI Pl ; Pc R — 终端对 DSR CPR (\x1b[6n) 的应答
        case u'R':
            if (!priv)
            {
                // _param_index 至少为 1（序列结束时 _add_param 会提交一次）；只有
                // 真正写了数字或分号才会继续增长，所以 == 1 表示没有参数，此时
                // 这条序列是 F3 的 CSI 拼写而不是 CPR 应答。
                if (_param_index == 1)
                {
                    return vt_message_id::key_f3;
                }
                m.payload.cpr.row = _clamp(_get_param(0, 1));
                m.payload.cpr.col = _clamp(_get_param(1, 1));
                return (m.payload.cpr.row > 0 && m.payload.cpr.col > 0) ? vt_message_id::cpr_response
                                                                        : vt_message_id::continue_;
            }
            return vt_message_id::continue_;

        // 软复位与 DECRQM private mode 查询
        case u'p':
            if (priv && _intermediate == '$')
                return _dispatch_private_mode(false, true);
            if (_intermediate == '!')
                return vt_message_id::soft_reset;
            return vt_message_id::continue_;

        // Win32 Input Mode 键盘事件: \x1b[Vk;Sc;Uc;Kd;Cs;Rc_
        case u'_': {
            // 参数格式: CSI params _  其中 params = Vk;Sc;Uc;Kd;Cs;Rc
            // 至少需要 Vk + KeyDown (2 个参数), 其余使用默认值
            m.payload.win32_key.vk = static_cast<unsigned short>(_clamp(_get_param(0, 0)));
            m.payload.win32_key.sc = static_cast<unsigned short>(_clamp(_get_param(1, 0)));
            m.payload.win32_key.uc = static_cast<char16_t>(_clamp(_get_param(2, 0)));
            m.payload.win32_key.key_down = _get_param(3, 0) != 0;
            m.payload.win32_key.control_state = static_cast<unsigned long>(_clamp(_get_param(4, 0)));
            m.payload.win32_key.repeat_count = static_cast<unsigned short>(_clamp(_get_param(5, 1)));
            if (m.payload.win32_key.repeat_count == 0)
                m.payload.win32_key.repeat_count = 1;
            return vt_message_id::win32_input_key;
        }

        // 终端键盘功能键。第二个参数是修饰键，输入方向用它算出
        // dwControlKeyState，输出方向忽略。
        case u'~': {
            const auto identifier = _get_param(0);
            auto id = _dispatch_generic_key(identifier);
            if (id == vt_message_id::continue_)
            {
                return id;
            }
            // 记录编号：`~` 序列产生的 key_* 与 SS3 产生的 key_* 共用同一个 id，
            // 只有这里写了编号，输入方向据此区分两者（SS3 不带修饰键，也不加
            // ENHANCED_KEY）。
            m.payload.count.value = identifier;
            m.payload.count.modifier = _modifier_param();
            return id;
        }
        default:
            return vt_message_id::continue_;
        }
    }
};

} // namespace corehost::vtparser
