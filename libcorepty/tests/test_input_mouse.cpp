// 鼠标按键状态（S）归 input_state，由 ingress 的输入解析读写：
//   press → 0x0001；移动事件保持按下的键；release 之后清零；
//   非鼠标输入不影响它。
// 这里通过真实的 SGR 鼠标序列验证这条状态链。

#include "testing/console_kernel.hpp"
#include "console_kernel_ingress.hpp"

#include <cstdio>
#include <cstdlib>
#include <span>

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

namespace consoleinput = corehost::consoleinput;

// 读完当前所有输入事件，返回最后一条鼠标事件的 button_state；没有鼠标事件时返回 0xFFFFFFFF。
std::uint32_t drain_mouse_state(corehost::console::console_kernel &kernel)
{
    consoleinput::input_event events[16]{};
    std::uint32_t result = 0xFFFFFFFFu;
    for (;;)
    {
        const auto count = kernel.input().read(std::span{events, std::size(events)});
        if (count == 0)
        {
            break;
        }
        for (std::size_t i = 0; i < count; ++i)
        {
            if (events[i].type() == consoleinput::input_event_type::mouse)
            {
                result = events[i].mouse().button_state;
            }
        }
    }
    return result;
}
} // namespace

int main()
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 5}, processes, objects, window, payload, input_event.view()};
    corehost::console::console_kernel_ingress<> ingress{kernel.context(), kernel.api()};
    kernel.state().set_private_mode(1000, true);

    // 左键按下：事件与状态都应显示 0x0001。
    ingress.feed_input(u"\x1b[<0;10;5M");
    check(drain_mouse_state(kernel) == 0x0001, "press event state");
    check(kernel.input().mouse_buttons() == 0x0001, "press stored state");

    // 非鼠标输入不应清掉按键状态。
    ingress.feed_input(u"a");
    (void)drain_mouse_state(kernel);
    check(kernel.input().mouse_buttons() == 0x0001, "text input must not clear mouse state");

    // 移动事件（motion + 左键）应保持按下的键。
    ingress.feed_input(u"\x1b[<32;11;5M");
    check(drain_mouse_state(kernel) == 0x0001, "motion keeps pressed button");
    check(kernel.input().mouse_buttons() == 0x0001, "motion stored state");

    // 释放：状态清零。
    ingress.feed_input(u"\x1b[<0;11;5m");
    check(drain_mouse_state(kernel) == 0, "release event clears button");
    check(kernel.input().mouse_buttons() == 0, "release stored state");

    if (failures != 0)
    {
        std::fprintf(stderr, "input mouse test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("input mouse test passed\n");
    return EXIT_SUCCESS;
}
