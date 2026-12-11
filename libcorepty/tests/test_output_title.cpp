// 标题变化必须随 console_output 发布，并由 VT 载体写成 OSC 0：
//   - 只有标题变化的帧也算"有变化"（否则会被整帧丢弃）；
//   - 只有私有模式变化的帧同理；
//   - 标题只发一次，且 UTF-16 正确编码。

#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"

#include "testing/console_kernel.hpp"
#include "console_output.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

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
    // 1) 只有标题/只有私有模式的帧必须被判定为"有变化"。
    {
        corehost::console::console_output output;
        check(!corehost::console::output_changed(output), "empty output must not be publishable");

        output.title_changed = true;
        check(corehost::console::output_changed(output), "title-only frame must be publishable");

        output.title_changed = false;
        output.private_modes_changed = true;
        check(corehost::console::output_changed(output), "mode-only frame must be publishable");
    }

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

    // 2) 标题写成 OSC 0，且只发一次。
    {
        corehost::conptyio::test_terminal_sink sink{writer, kernel};

        const std::u16string title = u"corehost \u4E2D\u6587";
        kernel.state().title.assign(title.data(), title.size());
        kernel.state().output.title_changed = true;

        auto frame = kernel.take_output();
        check(frame.title_changed, "take_output must carry the title change");
        check(corehost::console::output_changed(frame), "title-only frame must be publishable");

        const auto emitted = view_of(sink.compose(frame));
        check(emitted.find("\x1b]0;corehost \xE4\xB8\xAD\xE6\x96\x87\x07") != std::string::npos,
              "title must be serialized as OSC 0 in UTF-8");

        auto idle = kernel.take_output();
        check(!idle.title_changed, "title change must not survive the drain");
        check(sink.compose(idle).empty(), "title must not be serialized again");

        // 3) 控制字符（BEL/ESC）必须被过滤，不能提前终止 OSC 或注入序列。
        const std::u16string hostile = u"a\x07"
                                       u"b\x1b"
                                       u"[2Jc";
        kernel.state().title.assign(hostile.data(), hostile.size());
        kernel.state().output.title_changed = true;
        const auto sanitized = view_of(sink.compose(kernel.take_output()));
        check(sanitized.find("\x1b]0;ab[2Jc\x07") != std::string::npos,
              "control characters must be stripped from the title");
        check(sanitized.find("a\x07b") == std::string::npos, "BEL must not reach the stream");
    }

    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);

    if (failures != 0)
    {
        std::fprintf(stderr, "output title test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("output title test passed\n");
    return EXIT_SUCCESS;
}
