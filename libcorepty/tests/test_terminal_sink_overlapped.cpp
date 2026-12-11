#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"

#include "testing/console_kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>

#include <Windows.h>

int main()
{
    wchar_t name[128]{};
    std::swprintf(name, sizeof(name) / sizeof(name[0]), L"\\\\.\\pipe\\corehost-sink-overlapped-%u",
                  static_cast<unsigned>(::GetCurrentProcessId()));

    HANDLE server = ::CreateNamedPipeW(name, PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED,
                                       PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, nullptr);
    if (server == INVALID_HANDLE_VALUE)
    {
        std::fprintf(stderr, "CreateNamedPipe failed: %lu\n", ::GetLastError());
        return EXIT_FAILURE;
    }
    HANDLE client = ::CreateFileW(name, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (client == INVALID_HANDLE_VALUE)
    {
        std::fprintf(stderr, "CreateFile failed: %lu\n", ::GetLastError());
        ::CloseHandle(server);
        return EXIT_FAILURE;
    }
    if (::ConnectNamedPipe(server, nullptr) == FALSE && ::GetLastError() != ERROR_PIPE_CONNECTED)
    {
        std::fprintf(stderr, "ConnectNamedPipe failed: %lu\n", ::GetLastError());
        ::CloseHandle(client);
        ::CloseHandle(server);
        return EXIT_FAILURE;
    }

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 2}, processes, objects, window, payload, input_event.view()};
    corehost::conptyio::terminal_writer writer{win32::handle_view{server}};

    {
        corehost::conptyio::test_terminal_sink sink{writer, kernel};
        sink.start();
        if (kernel.screen().write_text_lines(u"AB", kernel.state().measurement, kernel.state().ambiguous_is_wide,
                                             kernel.state().default_style, (kernel.state().output_mode & 0x0001) != 0,
                                             kernel.state().scroll_top(), kernel.state().scroll_bottom(), true,
                                             kernel.state().default_hyperlink) != 2)
        {
            std::fprintf(stderr, "kernel write failed\n");
            return EXIT_FAILURE;
        }

        sink.kick();
        sink.stop_and_join();
    }

    ::CloseHandle(server);

    std::string bytes;
    char buffer[256];
    DWORD read = 0;
    while (::ReadFile(client, buffer, sizeof(buffer), &read, nullptr) != FALSE && read != 0)
    {
        bytes.append(buffer, read);
    }
    ::CloseHandle(client);

    if (bytes.find('A') == std::string::npos || bytes.find('B') == std::string::npos)
    {
        std::fprintf(stderr, "overlapped sink did not serialize text: %s\n", bytes.c_str());
        return EXIT_FAILURE;
    }

    std::printf("terminal sink overlapped test passed\n");
    return EXIT_SUCCESS;
}
