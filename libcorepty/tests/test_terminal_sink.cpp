#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"

#include "testing/console_kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <span>
#include <string>

#include <Windows.h>

namespace
{
[[nodiscard]] bool write_all(HANDLE pipe, std::span<const char8_t> bytes)
{
    while (!bytes.empty())
    {
        DWORD written = 0;
        if (::WriteFile(pipe, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) == FALSE ||
            written == 0)
        {
            return false;
        }
        bytes = bytes.subspan(written);
    }
    return true;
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
        corehost::interop::cell_extent{20, 2}, processes, objects, window, payload, input_event.view()};
    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};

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

        ::CloseHandle(write_pipe);
        write_pipe = nullptr;

        std::string bytes;
        char buffer[256];
        DWORD read = 0;
        while (::ReadFile(read_pipe, buffer, sizeof(buffer), &read, nullptr) != FALSE && read != 0)
        {
            bytes.append(buffer, read);
        }

        ::CloseHandle(read_pipe);
        read_pipe = nullptr;
        if (bytes.find('A') == std::string::npos || bytes.find('B') == std::string::npos)
        {
            std::fprintf(stderr, "terminal sink did not serialize text: %s\n", bytes.c_str());
            return EXIT_FAILURE;
        }
    }

    std::printf("terminal sink test passed\n");
    return EXIT_SUCCESS;
}
