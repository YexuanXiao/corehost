// Request payload tests: outputs larger than the fixed 4 KB message body must
// use the request's output payload and a fixed-size API descriptor completion.

#include "testing/console_kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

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
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel;

    explicit fixture(corehost::interop::cell_extent size)
        : kernel{size, processes, objects, window, payload, input_event.view()}
    {
    }

    [[nodiscard]] corehost::consoleapi::host_console_api &api() noexcept
    {
        return kernel.api();
    }
    [[nodiscard]] corehost::console::console_state &state() noexcept
    {
        return kernel.state();
    }
    [[nodiscard]] corehost::consoleinput::input_channel &input() noexcept
    {
        return kernel.input();
    }
};
} // namespace

int main()
{
    namespace consoleinput = corehost::consoleinput;

    // GetConsoleProcessList: >4 KB list plus a deliberately small buffer.
    {
        fixture f{corehost::interop::cell_extent{20, 5}};
        constexpr std::size_t count = 1100;
        for (std::size_t i = 0; i < count; ++i)
        {
            f.processes.add(static_cast<std::uint32_t>(i + 1));
        }

        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG);
        message.descriptor.OutputSize = sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG) + count * sizeof(std::uint32_t);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepGetConsoleProcessList;
        f.api().handle(message);
        const auto *info =
            reinterpret_cast<const CONSOLE_GETCONSOLEPROCESSLIST_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        check(info->dwProcessCount == count, "large process list reports the full count");
        check(message.complete.IoStatus.Status == 0 &&
                  message.complete.IoStatus.Information == count * sizeof(std::uint32_t),
              "large process list reports the full byte length");
        check(message.complete.Write.Size == sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG),
              "large process list returns only the fixed descriptor through completion");
        check(message.output_external && message.output_offset == sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG),
              "large process list uses the external output payload at the API offset");
        const auto *ids = reinterpret_cast<const std::uint32_t *>(message.output_payload.data());
        check(message.output_payload.size() == count * sizeof(std::uint32_t), "large process list owns all ids");
        check(ids[0] == count && ids[count - 1] == 1, "large process list is ordered newest to oldest");

        corehost::coreio::io_msg small{};
        small.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG);
        small.descriptor.OutputSize = sizeof(CONSOLE_GETCONSOLEPROCESSLIST_MSG) + 10 * sizeof(std::uint32_t);
        auto *small_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(small.body);
        small_header->ApiNumber = ConsolepGetConsoleProcessList;
        f.api().handle(small);
        const auto *small_info =
            reinterpret_cast<const CONSOLE_GETCONSOLEPROCESSLIST_MSG *>(small.body + sizeof(CONSOLE_MSG_HEADER));
        check(small.complete.IoStatus.Status == 0 && small_info->dwProcessCount == count,
              "small process buffer still reports the required count");
        check(small.complete.IoStatus.Information == 0, "small process buffer returns no process ids");
    }

    // GetConsoleTitle: >4 KB title.
    {
        fixture f{corehost::interop::cell_extent{20, 5}};
        constexpr std::size_t units = 3000;
        f.state().title.assign(units, u'A');

        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETTITLE_MSG);
        message.descriptor.OutputSize = sizeof(CONSOLE_GETTITLE_MSG) + units * sizeof(char16_t);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepGetTitle;
        auto *request = reinterpret_cast<CONSOLE_GETTITLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->Unicode = TRUE;
        f.api().handle(message);
        check(message.complete.IoStatus.Status == 0 && request->TitleLength == units,
              "large title reports its full length");
        check(message.complete.IoStatus.Information == units * sizeof(char16_t), "large title reports written bytes");
        check(message.complete.Write.Size == sizeof(CONSOLE_GETTITLE_MSG), "large title fixes the completion size");
        check(message.output_external && message.output_offset == sizeof(CONSOLE_GETTITLE_MSG),
              "large title uses the output payload");
        const auto *title = reinterpret_cast<const char16_t *>(message.output_payload.data());
        check(message.output_payload.size() == units * sizeof(char16_t) && title[0] == u'A' && title[units - 1] == u'A',
              "large title payload is intact");
    }

    // GetConsoleAliases: output larger than the local body. All aliases still
    // follow the fixed descriptor in the response.
    {
        fixture f{corehost::interop::cell_extent{20, 5}};
        constexpr char16_t target[] = u"TARGET_0123456789abcdefghijklmnopqrstuvwxyz";
        for (std::size_t i = 0; i < 120; ++i)
        {
            f.state().aliases.push_back(corehost::console::console_state::alias_entry{
                corehost::utility::raw_u16string{u"source"},
                corehost::utility::raw_u16string{target},
                corehost::utility::raw_u16string{u"exe"},
            });
        }
        constexpr std::size_t capacity = 120 * (6 + 52 + 2) * sizeof(char16_t);

        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_GETALIASES_MSG);
        message.descriptor.OutputSize = sizeof(CONSOLE_GETALIASES_MSG) + capacity;
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepGetAliases;
        auto *request = reinterpret_cast<CONSOLE_GETALIASES_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->Unicode = TRUE;
        f.api().handle(message);
        check(message.complete.IoStatus.Status == 0, "large aliases complete");
        check(message.output_external && message.output_offset == sizeof(CONSOLE_GETALIASES_MSG),
              "large aliases use the external output payload");
        check(message.complete.Write.Size == sizeof(CONSOLE_GETALIASES_MSG),
              "large aliases return only the fixed descriptor through completion");
        check(message.complete.IoStatus.Information == request->AliasesBufferLength &&
                  request->AliasesBufferLength > sizeof(message.body),
              "large aliases report the full written length");
        check(message.output_payload.size() == capacity, "large aliases own the full output buffer");
    }

    // ReadConsole: a long cooked line must not be truncated to 4 KB.
    {
        fixture f{corehost::interop::cell_extent{20, 5}};
        f.state().input_mode = corehost::interop::win32::enable_line_input;
        constexpr std::size_t units = 3000;
        for (std::size_t i = 0; i < units; ++i)
        {
            f.input().push(consoleinput::input_event{consoleinput::key_event{u'A'}});
        }
        f.input().push(consoleinput::input_event{consoleinput::key_event{u'\r'}});

        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
        message.descriptor.OutputSize = sizeof(CONSOLE_READCONSOLE_MSG) + (units + 1) * sizeof(char16_t);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepReadConsole;
        auto *request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->Unicode = TRUE;
        f.api().handle(message);
        while (f.api().has_pending_read())
        {
            f.api().read_console(message, false);
        }
        check(message.complete.IoStatus.Status == 0, "long cooked read completes");
        check(request->NumBytes >= units * sizeof(char16_t), "long cooked read is not truncated");
        check(message.output_external, "long cooked read uses the external output payload");
        check(message.complete.Write.Size == sizeof(CONSOLE_READCONSOLE_MSG),
              "long cooked read fixes the completion size");
        const auto *text = reinterpret_cast<const char16_t *>(message.output_payload.data());
        check(text[0] == u'A' && text[units - 1] == u'A', "long cooked read payload is intact");
    }

    // A cooked alias expansion that exceeds the output buffer must leave the
    // remainder in the input handle's pending-input continuation.
    {
        fixture f{corehost::interop::cell_extent{20, 5}};
        f.state().input_mode = corehost::interop::win32::enable_line_input;
        constexpr char16_t source[] = u"x";
        constexpr char16_t target[] = u"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdefgh";
        f.state().aliases.push_back(corehost::console::console_state::alias_entry{
            corehost::utility::raw_u16string{source},
            corehost::utility::raw_u16string{target},
            corehost::utility::raw_u16string{u"exe"},
        });
        f.input().push(consoleinput::input_event{consoleinput::key_event{u'x'}});
        f.input().push(consoleinput::input_event{consoleinput::key_event{u'\r'}});

        auto read_message = [&f](std::size_t capacity_units) {
            corehost::coreio::io_msg message{};
            message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
            message.descriptor.OutputSize = sizeof(CONSOLE_READCONSOLE_MSG) + capacity_units * sizeof(char16_t);
            auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
            header->ApiNumber = ConsolepReadConsole;
            auto *request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
            request->Unicode = TRUE;
            f.api().handle(message);
            return std::pair{message, *request};
        };

        auto [first, first_request] = read_message(16);
        check(first.complete.IoStatus.Status == 0 && first_request.NumBytes == 16 * sizeof(char16_t),
              "alias expansion must fill the first output buffer");
        auto [second, second_request] = read_message(256);
        check(second.complete.IoStatus.Status == 0, "pending alias continuation must complete");
        std::u16string collected;
        const auto append = [&](const corehost::coreio::io_msg &message, const CONSOLE_READCONSOLE_MSG &request) {
            const auto *data = reinterpret_cast<const char16_t *>(
                message.output_external ? message.output_payload.data()
                                        : message.body + sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG));
            collected.append(data, request.NumBytes / sizeof(char16_t));
        };
        append(first, first_request);
        append(second, second_request);
        const std::u16string expected{target};
        check(collected == expected + u"\r\n", "pending alias continuation must preserve the full expansion");
    }

    // ReadConsoleOutput: a large screen region.
    {
        fixture f{corehost::interop::cell_extent{100, 60}};
        constexpr std::size_t count = 100 * 60;
        corehost::coreio::io_msg message{};
        message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLEOUTPUT_MSG);
        message.descriptor.OutputSize =
            sizeof(CONSOLE_READCONSOLEOUTPUT_MSG) + count * sizeof(corehost::interop::win32::char_info);
        auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
        header->ApiNumber = ConsolepReadConsoleOutput;
        auto *request = reinterpret_cast<CONSOLE_READCONSOLEOUTPUT_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
        request->CharRegion = SMALL_RECT{0, 0, 99, 59};
        request->Unicode = TRUE;
        f.api().handle(message);
        check(message.complete.IoStatus.Status == 0, "large read-output completes");
        check(message.complete.IoStatus.Information == count * sizeof(corehost::interop::win32::char_info),
              "large read-output reports the full screen buffer");
        check(message.complete.Write.Size == sizeof(CONSOLE_READCONSOLEOUTPUT_MSG),
              "large read-output returns only the fixed descriptor through completion");
        check(message.output_external && message.output_offset == sizeof(CONSOLE_READCONSOLEOUTPUT_MSG),
              "large read-output uses the output payload");
    }

    // Input handle validation: every open input object is accepted; an unknown
    // object is not silently treated as an input handle.
    {
        fixture f{corehost::interop::cell_extent{20, 5}};
        f.state().input_mode = 0;
        f.objects.input_object = 0;
        std::vector<std::uintptr_t> input_ids{0x20};
        f.objects.input_objects = input_ids;
        auto read_request = [&f](std::uintptr_t object, corehost::coreio::io_msg &message) {
            message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
            message.descriptor.OutputSize = sizeof(CONSOLE_READCONSOLE_MSG) + 16 * sizeof(char16_t);
            message.descriptor.Object = object;
            auto *header = reinterpret_cast<CONSOLE_MSG_HEADER *>(message.body);
            header->ApiNumber = ConsolepReadConsole;
            auto *request = reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(message.body + sizeof(CONSOLE_MSG_HEADER));
            request->Unicode = TRUE;
            f.api().handle(message);
        };
        corehost::coreio::io_msg known{};
        read_request(0x20, known);
        check(f.api().has_pending_read(), "open input object must be accepted");
        corehost::coreio::io_msg unknown{};
        read_request(0x30, unknown);
        check(unknown.complete.IoStatus.Status == corehost::coreio::error::status_invalid_handle,
              "unknown object must not be treated as an input handle");
        f.objects.input_object = 0x40;
        corehost::coreio::io_msg stale{};
        read_request(0x40, stale);
        check(stale.complete.IoStatus.Status == corehost::coreio::error::status_invalid_handle,
              "current input id outside the open-handle list must not be accepted");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "console payload tests failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("console payload tests passed\n");
    return EXIT_SUCCESS;
}
