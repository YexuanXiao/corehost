// renderer_wait::blink_timeout 是渲染线程唯一的周期性唤醒来源。
// 它必须保证：不需要闪烁时返回 INFINITE（线程彻底静止），需要时返回不超过
// 一个闪烁间隔的期限。
#include "console_state.hpp"
#include "renderer_wait_timeout.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>

namespace
{
using corehost::console::cursor_state;

int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

corehost::config::corehost_config make_config()
{
    corehost::config::corehost_config config{};
    config.cursor.blink = true;
    config.cursor.blink_rate = 500;
    config.text.blink_enable = false;
    config.accessibility.reduce_motion = false;
    return config;
}

cursor_state make_cursor()
{
    cursor_state cursor{};
    cursor.visible = true;
    cursor.blinking = true;
    return cursor;
}
} // namespace

int main()
{
    using corehost::window::renderer_wait::blink_timeout;

    auto config = make_config();
    const auto cursor = make_cursor();

    // 闪烁开启 + 聚焦 + 光标可见 → 有限期限，且不大于一个间隔。
    const auto finite = blink_timeout(config, false, true, cursor, false);
    check(finite != INFINITE, "blinking cursor yields a finite deadline");
    check(finite <= config.cursor.blink_rate, "deadline is within one blink interval");

    // 关闭闪烁 → 无限等待（渲染线程彻底静止）。
    config.cursor.blink = false;
    check(blink_timeout(config, false, true, cursor, false) == INFINITE, "disabled blink yields infinite");
    config.cursor.blink = true;

    // 失焦 → 无限等待。
    check(blink_timeout(config, false, false, cursor, false) == INFINITE, "unfocused yields infinite");

    // reduce motion → 无限等待。
    config.accessibility.reduce_motion = true;
    check(blink_timeout(config, false, true, cursor, false) == INFINITE, "reduce motion yields infinite");
    config.accessibility.reduce_motion = false;

    // 光标不可见 → 无限等待。
    auto hidden = cursor;
    hidden.visible = false;
    check(blink_timeout(config, false, true, hidden, false) == INFINITE, "hidden cursor yields infinite");

    // 光标不闪烁 → 无限等待。
    auto steady = cursor;
    steady.blinking = false;
    check(blink_timeout(config, false, true, steady, false) == INFINITE, "non-blinking cursor yields infinite");

    // 有 IME composition → 光标不闪烁 → 无限等待。
    check(blink_timeout(config, false, true, cursor, true) == INFINITE, "composition suppresses cursor blink");

    // 正在滚动历史 → 光标不闪烁 → 无限等待。
    check(blink_timeout(config, false, true, cursor, true) == INFINITE, "scrolling suppresses cursor blink");

    // 光标闪烁关闭、但存在闪烁文本 → 仍然需要周期唤醒。
    config.cursor.blink = false;
    config.text.blink_enable = true;
    check(blink_timeout(config, true, true, cursor, false) != INFINITE, "blinking text still yields a finite deadline");

    // 闪烁文本 + 失焦 → 不再需要唤醒。
    check(blink_timeout(config, true, false, cursor, false) == INFINITE, "unfocused blinking text yields infinite");

    // 闪烁间隔为 0 视为关闭。
    auto zero_rate = make_config();
    zero_rate.cursor.blink_rate = 0;
    check(blink_timeout(zero_rate, false, true, cursor, false) == INFINITE, "zero blink rate yields infinite");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("renderer blink timeout test passed\n");
    return EXIT_SUCCESS;
}
