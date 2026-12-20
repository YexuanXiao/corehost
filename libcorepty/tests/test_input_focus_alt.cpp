// 输入方向的方向相关序列：解析器给出 focus_in / focus_out / esc_character 后，
// ingress 直接按 id 转成焦点事件或 Alt+键，不再比较 raw_sequence 的字节。
//   CSI I   → FOCUS_EVENT(focused=true)
//   CSI O   → FOCUS_EVENT(focused=false)
//   ESC a   → Alt+a（ENABLE_VIRTUAL_TERMINAL_INPUT 关闭时）
//   ESC C0  → Alt+Ctrl+控制字符
//   CSI 5 I → 不是焦点（带参数时是 CHT）

#include "console_kernel_ingress.hpp"
#include "testing/console_kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>

namespace
{
using corehost::consoleinput::input_event;
using corehost::consoleinput::input_event_type;

int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

struct harness
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 5}, processes, objects, window, payload, input_event.view()};
    corehost::console::host_console_kernel_ingress ingress{kernel.context(), kernel.api()};

    std::size_t read(corehost::consoleinput::input_event *events, std::size_t count)
    {
        return kernel.input().read(std::span{events, count});
    }

    void feed(std::u16string_view text)
    {
        ingress.feed_input(text);
    }

    std::u16string read_units()
    {
        std::u16string result;
        corehost::consoleinput::input_event events[64]{};
        for (;;)
        {
            const auto count = read(events, 64);
            if (count == 0)
            {
                break;
            }
            for (std::size_t i = 0; i < count; ++i)
            {
                if (events[i].type() == input_event_type::key && events[i].key().key_down)
                {
                    result.push_back(events[i].key().character);
                }
            }
        }
        return result;
    }
};
} // namespace

int main()
{
    using corehost::consoleinput::input_event;
    using corehost::consoleinput::input_event_type;
    using corehost::vtparser::vt_message_id;

    // 1) 焦点进入/离开。
    {
        harness h;
        h.feed(u"\x1b[I");
        input_event events[4]{};
        const auto count = h.read(events, 4);
        check(count == 1, "CSI I must produce exactly one event");
        check(events[0].type() == input_event_type::focus, "CSI I must be a focus event");
        check(events[0].focus().focused, "CSI I must set focus");

        h.feed(u"\x1b[O");
        check(h.read(events, 4) == 1, "CSI O must produce exactly one event");
        check(events[0].type() == input_event_type::focus, "CSI O must be a focus event");
        check(!events[0].focus().focused, "CSI O must clear focus");
    }

    // 1b) VT 输入模式下，1004 控制焦点序列是否交回应用；终端仍持续发送
    // 焦点序列时，本地状态必须按该模式过滤。
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        h.feed(u"\x1b[I");
        input_event events[8]{};
        check(h.read(events, 8) == 0, "VT focus without 1004 must be dropped");

        (void)h.kernel.state().set_private_mode(corehost::console::private_mode::focus_events, true);
        h.feed(u"\x1b[O");
        const auto count = h.read(events, 8);
        check(count == 6, "VT focus with 1004 must deliver CSI O characters");
        check(count >= 1 && events[0].type() == input_event_type::key && events[0].key().character == 0x1b,
              "VT focus must deliver the ESC character");
        check(count >= 5 && events[4].key().character == u'O', "VT focus must deliver the final CSI O character");
    }

    // 2) ESC + 字符 = Alt+字符。
    {
        harness h;
        h.feed(u"\x1b"
               u"a");
        input_event events[4]{};
        check(h.read(events, 4) == 1, "ESC a must produce one event");
        check(events[0].type() == input_event_type::key, "ESC a must be a key event");
        check(events[0].key().character == u'a', "ESC a must carry 'a'");
        check(events[0].key().control_state == 0x0002, "ESC a must set Alt only");
        check(events[0].key().key_down, "ESC a must be key-down");
    }

    // 3) ESC + C0 = Alt+Ctrl+控制字符。
    {
        harness h;
        h.feed(u"\x1b\x01");
        input_event events[4]{};
        check(h.read(events, 4) == 1, "ESC C0 must produce one event");
        check(events[0].type() == input_event_type::key, "ESC C0 must be a key event");
        check(events[0].key().character == 0x01, "ESC C0 must carry the control byte");
        check(events[0].key().control_state == 0x000A, "ESC C0 must set Alt and Ctrl");
    }

    // 4) ENABLE_VIRTUAL_TERMINAL_INPUT 打开时按原文交回：
    //    text 事件在 read() 边界展开成逐单元的 down/up 对。
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        h.feed(u"\x1b"
               u"a");
        input_event events[8]{};
        const auto count = h.read(events, 8);
        check(count == 4, "VT input ESC a must expand to two down/up pairs");
        check(events[0].type() == input_event_type::key && events[0].key().key_down,
              "VT input must deliver the ESC unit as key-down");
        check(events[0].key().character == 0x1b, "VT input must keep the ESC unit");
        check(events[1].type() == input_event_type::key && !events[1].key().key_down,
              "VT input must follow with the matching key-up");
        check(events[2].key().character == u'a', "VT input must keep the following character");
    }

    // 4b) VT 输入模式下，终端发来的已识别键序列原样透传；非 VT 输入转换为
    //     Win32 方向键事件。
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        h.feed(u"\x1b[A");
        input_event events[8]{};
        const auto count = h.read(events, 8);
        check(count == 6, "VT input CSI A must deliver three down/up pairs");
        check(events[0].type() == input_event_type::key && events[0].key().character == 0x1b,
              "VT input CSI A must start with ESC");
        check(events[2].type() == input_event_type::key && events[2].key().character == u'[',
              "VT input CSI A must keep the CSI bracket");
        check(events[4].type() == input_event_type::key && events[4].key().character == u'A',
              "VT input CSI A must keep the final byte");
    }
    {
        harness h;
        h.feed(u"\x1b[A");
        input_event events[4]{};
        const auto count = h.read(events, 4);
        check(count == 1, "non-VT CSI A must convert to one key event");
        check(events[0].type() == input_event_type::key &&
                  events[0].key().key == corehost::consoleinput::virtual_key::up,
              "non-VT CSI A must become the Up key");
    }

    // 4c) Win32 Input Mode 序列在 VT 输入模式下必须经过本地键盘模式重新编码：
    //     9001 关闭时得到普通 VT 序列，开启时保持 Win32 序列；模式 1 和
    //     DECARM 同样作用在重新编码路径上。
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        h.feed(u"\x1b[38;72;0;1;0;1_");
        check(h.read_units() == u"\x1b[A", "Win32 Up must encode to normal VT Up");
    }
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        (void)h.kernel.state().set_private_mode(corehost::console::private_mode::cursor_keys, true);
        h.feed(u"\x1b[38;72;0;1;0;1_");
        check(h.read_units() == u"\x1bOA", "Win32 Up must honor DECCKM");
    }
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        (void)h.kernel.state().set_private_mode(corehost::console::private_mode::auto_repeat, false);
        h.feed(u"\x1b[38;72;0;1;0;1_");
        check(h.read_units() == u"\x1b[A", "first Win32 Up must be delivered");
        h.feed(u"\x1b[38;72;0;1;0;1_");
        check(h.read_units().empty(), "repeated Win32 Up must be dropped by DECARM");
    }
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        (void)h.kernel.state().set_private_mode(corehost::console::private_mode::ansi, false);
        h.feed(u"\x1b[38;72;0;1;0;1_");
        check(h.read_units() == u"\x1b"
                                u"A",
              "Win32 Up must encode to VT52 Up");
    }
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        (void)h.kernel.state().set_private_mode(corehost::console::private_mode::backarrow_application, true);
        h.feed(u"\x1b[8;14;0;1;0;1_");
        check(h.read_units() == u"\x08", "Win32 Backspace must honor DECBKM");
    }
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        (void)h.kernel.state().set_private_mode(corehost::console::private_mode::win32_input, true);
        h.feed(u"\x1b[38;72;0;1;0;1_");
        check(h.read_units() == u"\x1b[38;72;0;1;0;1_", "Win32 Up must stay Win32 when 9001 is enabled");
    }
    {
        harness h;
        h.kernel.state().input_mode |= corehost::interop::win32::enable_virtual_terminal_input;
        h.feed(u"\x1b[65;30;97;1;0;1_");
        check(h.read_units() == u"a", "Win32 text must encode to its Unicode character");
    }
    {
        harness h;
        h.feed(u"\x1b[38;72;0;1;0;1_");
        input_event events[4]{};
        const auto count = h.read(events, 4);
        check(count == 1 && events[0].type() == input_event_type::key &&
                  events[0].key().key == corehost::consoleinput::virtual_key::up,
              "non-VT Win32 Up must become a key event");
    }

    // 5) 带参数的 CSI I 不是焦点。
    {
        harness h;
        h.feed(u"\x1b[5I");
        input_event events[4]{};
        const auto count = h.read(events, 4);
        for (std::size_t i = 0; i < count; ++i)
        {
            check(events[i].type() != input_event_type::focus, "CSI 5 I must not be a focus event");
        }
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "input focus/alt test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("input focus/alt test passed\n");
    return EXIT_SUCCESS;
}
