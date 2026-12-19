// ConPTY surface forwards application terminal queries before local processing
// and does not serialize a second, locally-generated response.

#include "conpty_console_surface.hpp"
#include "libconsole/console_surface.hpp"
#include "testing/console_kernel.hpp"

#include "libvtparser/vt_parser.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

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
        corehost::conpty::conpty_console_surface surface{carrier};
        corehost::utility::raw_u16buffer raw;
        corehost::vtparser::vt_parser parser{raw};

        constexpr std::u16string_view queries[]{u"\x1b[6n", u"\x1b[?1000$p", u"\x1b[c"};
        for (const auto query : queries)
        {
            parser.reset();
            const auto result = parser.parse(query);
            if (result.id == corehost::vtparser::vt_message_id::continue_)
            {
                std::fprintf(stderr, "query did not parse\n");
                ::CloseHandle(write_pipe);
                ::CloseHandle(read_pipe);
                return EXIT_FAILURE;
            }
            surface.forward_application_vt(result);
            (void)corehost::console::handle_terminal_query(surface, result, kernel.state(), kernel.screen(),
                                                            kernel.input());
            parser.reset();
        }

        parser.reset();
        const auto unknown = parser.parse(u"\x1b[?5x");
        if (unknown.id != corehost::vtparser::vt_message_id::unknown_sequence)
        {
            std::fprintf(stderr, "unknown sequence did not parse\n");
            ::CloseHandle(write_pipe);
            ::CloseHandle(read_pipe);
            return EXIT_FAILURE;
        }
        surface.forward_application_vt(unknown);
        parser.reset();

        if (!kernel.input().empty())
        {
            std::fprintf(stderr, "ConPTY must not deliver local query responses\n");
            ::CloseHandle(write_pipe);
            ::CloseHandle(read_pipe);
            return EXIT_FAILURE;
        }
    }

    char bytes[512]{};
    DWORD read = 0;
    if (::ReadFile(read_pipe, bytes, sizeof(bytes), &read, nullptr) == FALSE || read == 0)
    {
        std::fprintf(stderr, "ConPTY surface output was not written\n");
        ::CloseHandle(write_pipe);
        ::CloseHandle(read_pipe);
        return EXIT_FAILURE;
    }

    const std::string output{bytes, read};
    if (output.find("\x1b[6n") == std::string::npos || output.find("\x1b[?1000$p") == std::string::npos ||
        output.find("\x1b[c") == std::string::npos || output.find("\x1b[?5x") == std::string::npos)
    {
        std::fprintf(stderr, "ConPTY surface did not forward queries/unknown sequences: %s\n", output.c_str());
        ::CloseHandle(write_pipe);
        ::CloseHandle(read_pipe);
        return EXIT_FAILURE;
    }

    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);
    std::printf("ConPTY surface test passed\n");
    return EXIT_SUCCESS;
}
