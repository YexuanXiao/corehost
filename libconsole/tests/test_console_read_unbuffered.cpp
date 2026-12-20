// ENABLE_LINE_INPUT 关闭时的 ReadConsole：
//   - 不做行编辑、不等待回车，有字符就按到达顺序返回；
//   - 重复计数要展开，容量不足时剩余的留在队列里；
//   - ENABLE_ECHO_INPUT 决定是否逐字符回显；
//   - 默认（行输入开）仍然等待回车。

#include "console_api.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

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

struct result
{
    std::uint32_t status{};
    ULONG bytes{};
    std::u16string text;
    bool pending{};
};

struct fixture
{
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{20, 5}};
    corehost::console::console_state state{20, 5};
    win32::event input_event{win32::create_tag, true, false};
    corehost::consoleinput::input_state input_state_storage;
    corehost::consoleinput::input_channel input{input_state_storage, input_event.view()};
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::coreio::process_registry processes;
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    corehost::consoleapi::host_console_api api{buffer, state,     input,   objects,
                                               window, processes, payload, corehost::console::host_console_surface{}};

    result read_console(std::size_t capacity_units)
    {
        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
        // ConDrv 的 OutputSize 从 ApiMsg 起算、不含 CONSOLE_MSG_HEADER。
        message.descriptor.OutputSize = sizeof(CONSOLE_READCONSOLE_MSG) + capacity_units * sizeof(char16_t);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepReadConsole;
        auto *request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->Unicode = TRUE;
        api.handle(message);

        result out;
        out.status = message.complete.IoStatus.Status;
        out.bytes = request->NumBytes;
        const auto *data = reinterpret_cast<const char16_t *>(message.body + sizeof(CONSOLE_MSG_HEADER) +
                                                              sizeof(CONSOLE_READCONSOLE_MSG));
        out.text.assign(data, request->NumBytes / sizeof(char16_t));
        out.pending = api.has_pending_read();
        return out;
    }
};
} // namespace

int main()
{
    namespace consoleinput = corehost::consoleinput;

    // 1) 无行输入：两个字符立即返回，不追加 CRLF。
    {
        fixture f;
        f.state.input_mode = 0;
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'a'}});
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'b'}});

        const auto out = f.read_console(16);
        check(out.status == 0, "unbuffered read must succeed");
        check(out.text == u"ab", "unbuffered read must return characters in order");
        check(out.bytes == 2 * sizeof(char16_t), "unbuffered read must not append CRLF");
        check(!out.pending, "unbuffered read must not stay pending");
    }

    // 2) 重复计数展开，容量不足时剩余留在队列里。
    {
        fixture f;
        f.state.input_mode = 0;
        consoleinput::key_event repeated{u'b'};
        repeated.repeat_count = 5;
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'a'}});
        f.input.push(consoleinput::input_event{repeated});

        const auto first = f.read_console(3);

        const auto second = f.read_console(16);
        check(second.text == u"bbb", "remaining repeats must stay queued");
    }

    // 3) 回显：字符写到光标处。
    {
        fixture f;
        f.state.input_mode = corehost::interop::win32::enable_echo_input; // ENABLE_ECHO_INPUT，无行输入
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'z'}});

        const auto out = f.read_console(16);
        check(out.text == u"z", "echo read must return the character");
        check(f.buffer.at(0, 0).primary() == u'z', "echo must write the character at the cursor");
        check(f.buffer.cursor_x() == 1, "echo must advance the cursor");
    }

    // 4) 默认行输入模式仍然等待回车。
    {
        fixture f;
        f.state.input_mode = corehost::interop::win32::enable_line_input; // ENABLE_LINE_INPUT
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'a'}});

        const auto pending = f.read_console(16);
        check(pending.pending, "line input must wait for Enter");
        check(pending.text.empty(), "line input must not return before Enter");

        f.input.push(consoleinput::input_event{consoleinput::key_event{u'\r'}});
        const auto done = f.read_console(16);
        check(!done.pending, "line input must complete on Enter");
        check(done.text == u"a\r\n", "line input must return the line with CRLF");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "console read unbuffered test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("console read unbuffered test passed\n");
    return EXIT_SUCCESS;
}
