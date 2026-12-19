// ConPTY startup must announce the same input protocols as conhost before the
// session starts processing client output.

#include "pipe_carrier.hpp"
#include "testing/console_kernel.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <Windows.h>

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
    win32::event render_event{win32::create_tag, false, false};
    win32::event visibility_event{win32::create_tag, false, false};
    std::atomic<bool> visible{};
    {
        corehost::conpty::pipe_carrier carrier{win32::handle_view{write_pipe},
                                              false,
                                              kernel.context(),
                                              kernel.shared_state(),
                                              render_event.view(),
                                              visibility_event.view(),
                                              visible};
    }

    char bytes[256]{};
    DWORD read = 0;
    if (::ReadFile(read_pipe, bytes, sizeof(bytes), &read, nullptr) == FALSE || read == 0)
    {
        std::fprintf(stderr, "startup output was not written\n");
        ::CloseHandle(write_pipe);
        ::CloseHandle(read_pipe);
        return EXIT_FAILURE;
    }

    const std::string output{bytes, read};
    const auto focus = output.find("\x1b[?1004h");
    const auto win32 = output.find("\x1b[?9001h");
    if (focus == std::string::npos || win32 == std::string::npos || focus > win32)
    {
        std::fprintf(stderr, "startup mode order is wrong: %s\n", output.c_str());
        ::CloseHandle(write_pipe);
        ::CloseHandle(read_pipe);
        return EXIT_FAILURE;
    }

    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);
    std::printf("pipe carrier test passed\n");
    return EXIT_SUCCESS;
}
