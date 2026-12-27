// ConDrv 的 OutputSize 约定：从 ApiMsg 起算，**不含** CONSOLE_MSG_HEADER。
// 客户端 ReadConsoleInput(1) 发来 OutputSize = 8 + 20 = 28；服务端必须按
// (OutputSize - sizeof(ApiMsg)) / sizeof(INPUT_RECORD) 算容量，否则会把 28
// 误判成 0 条记录，PowerShell/PSReadLine 永远读不到输入（打字无反应）。

#include "console_api.hpp"
#include "win32/event.hpp"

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

    void get_input(std::size_t payload_bytes, USHORT flags = 0)
    {
        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG);
        message.descriptor.OutputSize = static_cast<ULONG>(sizeof(CONSOLE_GETCONSOLEINPUT_MSG) + payload_bytes);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepGetConsoleInput;
        auto *request = reinterpret_cast<CONSOLE_GETCONSOLEINPUT_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->Flags = flags;
        request->Unicode = TRUE;
        api.handle(message);
        last = message.complete.IoStatus.Information;
        write_size = message.complete.Write.Size;
        output_external = message.output_external;
        output_offset = message.output_offset;
        output_size = message.output_payload.size();
        num_records = request->NumRecords;
        const auto *payload = message.output_external
                                  ? message.output_payload.data()
                                  : message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEINPUT_MSG);
        if (num_records != 0)
        {
            record = *reinterpret_cast<const INPUT_RECORD *>(payload);
        }
    }

    ULONG_PTR last{};
    ULONG write_size{};
    ULONG output_size{};
    bool output_external{};
    ULONG output_offset{};
    ULONG num_records{};
    INPUT_RECORD record{};
};
} // namespace

int main()
{
    namespace consoleinput = corehost::consoleinput;

    // 1) OutputSize = sizeof(ApiMsg) + 1 条记录：必须返回 1 条。
    {
        fixture f;
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'x'}});
        f.get_input(sizeof(INPUT_RECORD));
        check(f.num_records == 1, "one-record buffer must yield one record");
        check(f.last == sizeof(INPUT_RECORD), "Information must be the payload size");
        check(f.record.EventType == KEY_EVENT, "record must be a key event");
        check(f.record.Event.KeyEvent.uChar.UnicodeChar == u'x', "record must carry the character");
    }

    // 2) 恰好 sizeof(ApiMsg)：容量为 0 条，但仍是合法请求。
    {
        fixture f;
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'x'}});
        f.get_input(0);
        check(f.num_records == 0, "zero-payload buffer must return no records");
        check(f.last == 0, "zero-payload buffer must report zero bytes");
        check(!f.input.empty(), "peek with zero capacity must not consume input");
    }

    // 3) 两条记录的空间只取一条，剩余留在队列。
    {
        fixture f;
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'a'}});
        f.input.push(consoleinput::input_event{consoleinput::key_event{u'b'}});
        f.get_input(sizeof(INPUT_RECORD));
        check(f.num_records == 1, "one-record buffer must take only one");
        check(f.input.record_count() == 1, "second record must stay queued");
    }

    // 4) 超过 4 KB 的 INPUT_RECORD 数组必须走请求级 output payload，而不是截断。
    {
        fixture f;
        constexpr std::size_t count = 300;
        for (std::size_t i = 0; i < count; ++i)
        {
            f.input.push(consoleinput::input_event{consoleinput::key_event{u'a'}});
        }
        f.get_input(count * sizeof(INPUT_RECORD));
        check(f.num_records == count, "large record buffer must return every record");
        check(f.last == count * sizeof(INPUT_RECORD), "large record buffer must report all bytes");
        check(f.output_external, "large record buffer must use external output payload");
        check(f.output_offset == sizeof(CONSOLE_GETCONSOLEINPUT_MSG),
              "large record output must start after the fixed API descriptor");
        check(f.write_size == sizeof(CONSOLE_GETCONSOLEINPUT_MSG),
              "large output completion must return only the fixed API descriptor");
        check(f.output_size == count * sizeof(INPUT_RECORD), "large output payload must own every byte");
        check(f.input.empty(), "large record buffer must consume all queued records");
        check(f.record.EventType == KEY_EVENT && f.record.Event.KeyEvent.uChar.UnicodeChar == u'a',
              "large record output must contain valid records");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "read console input capacity test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("read console input capacity test passed\n");
    return EXIT_SUCCESS;
}
