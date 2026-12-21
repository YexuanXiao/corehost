// 解析器必须直接识别"方向相关但字节唯一"的序列，调用方不再二次比较原文：
//   - CSI I（无参数）→ focus；带参数才是 cursor_forward_tab
//   - CSI O（无参数）→ focus；带参数是未知序列
//   - ESC + 单个字符 → esc_character，字符值在 payload.count 里
//   - ESC + C0/DEL 同样是 esc_character（输入方向 Alt+控制键）

#include "vt_parser.hpp"

#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace
{
int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

struct parse_result
{
    corehost::vtparser::vt_message_id id{};
    corehost::vtparser::vt_message message{};
    std::u16string_view raw{};
};

parse_result parse(std::u16string_view input)
{
    static corehost::utility::raw_u16buffer raw;
    raw.clear();
    corehost::vtparser::vt_parser<corehost::vtparser::vt_direction::input> parser{raw};
    parse_result last{};
    auto remaining = input;
    while (!remaining.empty())
    {
        const auto result = parser.parse(remaining);
        remaining.remove_prefix(result.consumed);
        if (result.id == corehost::vtparser::vt_message_id::continue_)
        {
            break;
        }
        last = parse_result{result.id, result.message, result.raw_sequence};
    }
    return last;
}
} // namespace

int main()
{
    namespace vtparser = corehost::vtparser;

    // 1) CSI I 无参数：焦点进入。
    {
        const auto r = parse(u"\x1b[I");
        check(r.id == vtparser::vt_message_id::focus, "CSI I must parse as focus");
        check(r.message.payload.focus.focused, "CSI I must carry focused=true");
    }

    // 2) CSI 5 I：输出方向的 CHT；输入方向仍是 tab 控制字符。
    {
        const auto r = parse(u"\x1b[5I");
        check(r.id == vtparser::vt_message_id::input_control, "CSI 5 I must stay tab input");
        check(r.message.payload.control.character == 0x09, "CSI 5 I must keep tab control");
    }

    // 3) CSI O 无参数：焦点离开。
    {
        const auto r = parse(u"\x1b[O");
        check(r.id == vtparser::vt_message_id::focus, "CSI O must parse as focus");
        check(!r.message.payload.focus.focused, "CSI O must carry focused=false");
    }

    // 4) CSI 1 O：带参数则没有焦点含义，按未知序列透传。
    {
        const auto r = parse(u"\x1b[1O");
        check(r.id == vtparser::vt_message_id::unknown_sequence, "CSI 1 O must be unknown");
    }

    // 5) ESC + 可打印字符：esc_character 携带字符。
    {
        const auto r = parse(u"\x1b"
                             u"a");
        check(r.id == vtparser::vt_message_id::esc_character, "ESC a must parse as esc_character");
        check(r.message.payload.count.value == u'a', "esc_character must carry the character");
        check(r.raw == u"\x1b"
                       u"a",
              "esc_character must keep the raw sequence");
    }

    // 5b) 输出侧的字符集/行属性前缀在输入侧仍是 ESC + 字符的 Alt 组合。
    for (const char16_t prefix : {u'(', u')', u'*', u'+', u'#'})
    {
        const char16_t input[]{u'\x1b', prefix};
        const auto r = parse(std::u16string_view{input, 2});
        check(r.id == vtparser::vt_message_id::esc_character, "ESC prefix must stay esc_character in input");
        check(r.message.payload.count.value == prefix, "ESC prefix must carry the character");
    }

    // 6) ESC + C0：同样是 esc_character（输入方向 Alt+Ctrl+A）。
    {
        const auto r = parse(u"\x1b\x01");
        check(r.id == vtparser::vt_message_id::esc_character, "ESC C0 must parse as esc_character");
        check(r.message.payload.count.value == 0x01, "esc_character must carry the control byte");
    }

    // 7) CSI ? I 是私有模式，不是焦点。
    {
        const auto r = parse(u"\x1b[?I");
        check(r.id == vtparser::vt_message_id::unknown_sequence, "CSI ? I must not be focus");
    }

    // 8) 双 ESC 不是 Alt 前缀：仍按未知序列。
    {
        const auto r = parse(u"\x1b\x1b");
        check(r.id == vtparser::vt_message_id::unknown_sequence, "ESC ESC must stay unknown");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "focus sequences test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("focus sequences test passed\n");
    return EXIT_SUCCESS;
}
