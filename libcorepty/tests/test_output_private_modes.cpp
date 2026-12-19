// DEC private mode 的转发语义：
//   - console_output 只报告"本帧可能变了"（一个 bool），不携带逐次变化队列；
//   - VT 载体用当前位图与自己上次发给宿主的快照求差，只发最终值；
//   - 同一帧里来回翻转多次 → 净变化为零 → 不产生任何转义；
//   - 未列入白名单的模式不发给宿主，但快照仍会同步，不会反复比较。

#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"

#include "testing/console_kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

#include <Windows.h>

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

[[nodiscard]] std::string view_of(std::span<const char8_t> bytes)
{
    return std::string{reinterpret_cast<const char *>(bytes.data()), bytes.size()};
}
} // namespace

int main()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 5}, processes, objects, window, payload, input_event.view()};
    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};

    {
        corehost::conptyio::test_terminal_sink sink{writer, kernel};

        kernel.state().set_private_mode(1000, true); // 过渡期最终状态同步：会转发成 "\x1b[?1000h"
        kernel.state().set_private_mode(1001, true); // 不支持的编号由模式状态忽略
        kernel.state().set_private_mode(7, false);   // 输出模式与模式 7 共享，会转发成 "\x1b[?7l"

        auto frame = kernel.take_output();
        check(frame.private_modes_changed, "take_output must report a pending mode change");
        check(!kernel.take_output().private_modes_changed, "the dirty flag must be consumed once");

        const auto emitted = view_of(sink.compose(frame));
        check(emitted.find("\x1b[?1000h") != std::string::npos, "forwarded mode must be serialized");
        check(emitted.find("\x1b[?7l") != std::string::npos, "mode 7 transition must be serialized");
        check(emitted.find("?1001h") == std::string::npos, "unforwarded mode must not be serialized");

        // 没有新变化时不应重发。
        auto idle = kernel.take_output();
        check(!idle.private_modes_changed, "idle frame must have no mode change");
        check(sink.compose(idle).empty(), "idle frame must produce no bytes");

        // 同一帧内来回翻转，净变化为零：不应产生任何转义。
        kernel.state().set_private_mode(1000, false);
        kernel.state().set_private_mode(1000, true);
        auto net_zero = kernel.take_output();
        check(net_zero.private_modes_changed, "toggling must still mark the frame dirty");
        check(sink.compose(net_zero).empty(), "net-zero change must not emit escapes");

        // 真正的关闭只发一次 l。
        kernel.state().set_private_mode(1000, false);
        const auto disabled = view_of(sink.compose(kernel.take_output()));
        check(disabled.find("\x1b[?1000l") != std::string::npos, "disable must be serialized");
    }

    // 反复切换不需要消费者：位图是固定大小，没有可增长的队列。
    kernel.state().set_private_mode(25, false);
    (void)kernel.take_output();
    for (int i = 0; i < 100; ++i)
    {
        kernel.state().set_private_mode(25, (i % 2) == 0);
    }
    check(kernel.take_output().private_modes_changed, "toggling must mark dirty");
    check(!kernel.take_output().private_modes_changed, "dirty flag must not accumulate");

    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);

    if (failures != 0)
    {
        std::fprintf(stderr, "output private modes test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("output private modes test passed\n");
    return EXIT_SUCCESS;
}
