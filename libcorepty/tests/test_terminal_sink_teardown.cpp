#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"

#include "testing/console_kernel.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>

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

    {
        corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
        corehost::conptyio::test_terminal_sink sink{writer, kernel};
        sink.start();

        if (kernel.screen().write_text_lines(u"TE", kernel.state().measurement, kernel.state().ambiguous_is_wide,
                                             kernel.state().default_style, kernel.state().auto_wrap(),
                                             kernel.state().scroll_top(), kernel.state().scroll_bottom(), true,
                                             kernel.state().default_hyperlink) != 2)
        {
            std::fprintf(stderr, "kernel write failed\n");
            return EXIT_FAILURE;
        }

        {
            std::unique_lock lock{kernel.shared_state().lock()};
            sink.flush_pending_output();
            sink.write_private_mode(corehost::console::private_mode::focus_events, false);
        }
        sink.stop_and_join();
    }
    ::CloseHandle(write_pipe);

    std::string bytes;
    char buffer[256];
    DWORD read = 0;
    while (::ReadFile(read_pipe, buffer, sizeof(buffer), &read, nullptr) != FALSE && read != 0)
    {
        bytes.append(buffer, read);
    }
    ::CloseHandle(read_pipe);

    const auto text = bytes.find("TE");
    const auto mode = bytes.find("\x1b[?1004l");
    if (text == std::string::npos || mode == std::string::npos || mode < text)
    {
        std::fprintf(stderr, "teardown mode was written before pending output: %s\n", bytes.c_str());
        return EXIT_FAILURE;
    }

    std::printf("terminal sink teardown order test passed\n");
    return EXIT_SUCCESS;
}
