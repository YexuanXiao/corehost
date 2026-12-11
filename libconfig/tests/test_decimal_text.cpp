// 注册表数值的文本形式：REG_SZ 只按纯十进制解析。
// 背景：window.opacity 由设置工具写成 REG_SZ("200")，旧 reader 只认
// REG_DWORD，配置被静默忽略，表现为“窗口透明度设置失效”。

#include "registry_config.hpp"

#include <cstdio>
#include <cstdlib>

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

void expect(std::u16string_view text, bool ok, std::uint32_t expected, const char *what)
{
    std::uint32_t value = 0;
    const auto parsed = corehost::config::parse_decimal_u32(text, value);
    check(parsed == ok, what);
    if (parsed && ok)
    {
        check(value == expected, what);
    }
}
} // namespace

int main()
{
    expect(u"200", true, 200, "decimal text must parse");
    expect(u" 255 ", true, 255, "surrounding blanks must be ignored");
    expect(u"0", true, 0, "zero must parse");
    expect(u"4294967295", true, 0xFFFFFFFFu, "uint32 max must parse");

    expect(u"", false, 0, "empty text must be rejected");
    expect(u"   ", false, 0, "blank text must be rejected");
    expect(u"mica", false, 0, "non-numeric text must be rejected");
    expect(u"-1", false, 0, "negative text must be rejected");
    expect(u"1.5", false, 0, "fractional text must be rejected");
    expect(u"0x10", false, 0, "hex text must be rejected");
    expect(u"4294967296", false, 0, "overflow must be rejected");
    expect(u"123abc", false, 0, "trailing garbage must be rejected");

    if (failures != 0)
    {
        std::fprintf(stderr, "decimal text test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("decimal text test passed\n");
    return EXIT_SUCCESS;
}
