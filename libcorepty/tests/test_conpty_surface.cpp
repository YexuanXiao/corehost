// ConPTY surface forwards application terminal queries before local processing
// and does not serialize a second, locally-generated response.

#include "conpty_console_surface.hpp"
#include "libconsole/console_surface.hpp"
#include "testing/console_kernel.hpp"

#include "libvtparser/vt_parser.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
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
        corehost::conpty::pipe_carrier carrier{
            win32::handle_view{write_pipe}, false,  kernel.context(), kernel.shared_state(), render_event.view(),
            visibility_event.view(),        visible};
        corehost::conpty::conpty_console_surface surface{carrier};
        corehost::utility::raw_u16buffer raw;
        corehost::vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
        std::unique_lock<win32::srwlock> console_lock{kernel.shared_state().lock()};

        const auto commit = [&](const corehost::vtparser::vt_parse_result &result) {
            surface.begin_application_vt();
            surface.commit_application_vt(result, true);
            surface.end_application_vt();
        };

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
            commit(result);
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
        commit(unknown);
        parser.reset();

        parser.set_ansi_mode(false);
        constexpr std::u16string_view vt52_sequences[]{u"\x1b"
                                                       u"A",
                                                       u"\x1bY #",
                                                       u"\x1b"
                                                       u"Z"};
        for (const auto sequence : vt52_sequences)
        {
            parser.reset();
            const auto result = parser.parse(sequence);
            if (result.id == corehost::vtparser::vt_message_id::continue_ || !result.vt52)
            {
                std::fprintf(stderr, "VT52 sequence did not parse\n");
                ::CloseHandle(write_pipe);
                ::CloseHandle(read_pipe);
                return EXIT_FAILURE;
            }
            commit(result);
            (void)corehost::console::handle_terminal_query(surface, result, kernel.state(), kernel.screen(),
                                                           kernel.input());
            parser.reset();
        }
        parser.set_ansi_mode(true);
        parser.reset();

        const auto sixel = parser.parse(u"\x1bPq#0;2;100;100;100#0!2~\x1b\\");
        if (sixel.id != corehost::vtparser::vt_message_id::dcs_sequence)
        {
            std::fprintf(stderr, "Sixel DCS did not parse\n");
            ::CloseHandle(write_pipe);
            ::CloseHandle(read_pipe);
            return EXIT_FAILURE;
        }
        commit(sixel);
        parser.reset();

        const auto margins = parser.parse(u"\x1b[2;5s");
        if (margins.id != corehost::vtparser::vt_message_id::set_left_right_margin)
        {
            std::fprintf(stderr, "DECSLRM did not parse\n");
            ::CloseHandle(write_pipe);
            ::CloseHandle(read_pipe);
            return EXIT_FAILURE;
        }
        commit(margins);
        parser.reset();

        constexpr std::u16string_view modes[]{
            u"\x1b[?1000h", u"\x1b[?25l",        u"\x1b[?1049h", u"\x1b[?7l",    u"\x1b[?1004l",
            u"\x1b[?9001l", u"\x1b[?1004;9001l", u"\x1b[?47h",   u"\x1b[?2026h", u"\x1b[?25h",
        };
        for (const auto sequence : modes)
        {
            parser.reset();
            const auto result = parser.parse(sequence);
            if (result.id == corehost::vtparser::vt_message_id::continue_)
            {
                std::fprintf(stderr, "mode sequence did not parse\n");
                ::CloseHandle(write_pipe);
                ::CloseHandle(read_pipe);
                return EXIT_FAILURE;
            }
            commit(result);
            parser.reset();
        }

        surface.on_console_api_auto_wrap(false);
        surface.on_console_api_cursor_visibility(false);
        surface.on_console_api_auto_wrap(true);
        surface.on_console_api_cursor_visibility(true);
        surface.on_console_api_mouse_input(true);
        surface.on_console_api_mouse_input(false);
        surface.on_console_api_alternate_screen(true);
        surface.on_console_api_alternate_screen(false);

        (void)kernel.screen().write_text_lines(u"ORDER", kernel.state().measurement, kernel.state().ambiguous_is_wide,
                                               kernel.state().default_style, kernel.state().auto_wrap(),
                                               kernel.state().scroll_top(), kernel.state().scroll_bottom(), true,
                                               kernel.state().default_hyperlink);
        parser.reset();
        const auto ordered = parser.parse(u"\x1b[?31337h");
        if (ordered.id != corehost::vtparser::vt_message_id::private_mode)
        {
            std::fprintf(stderr, "ordered mode did not parse\n");
            ::CloseHandle(write_pipe);
            ::CloseHandle(read_pipe);
            return EXIT_FAILURE;
        }
        commit(ordered);
        parser.reset();

        parser.reset();
        const auto reset = parser.parse(u"\x1b"
                                        u"c");
        if (reset.id != corehost::vtparser::vt_message_id::reset ||
            reset.message.payload.reset.kind != corehost::vtparser::vt_reset_payload::scope::full)
        {
            std::fprintf(stderr, "RIS did not parse\n");
            ::CloseHandle(write_pipe);
            ::CloseHandle(read_pipe);
            return EXIT_FAILURE;
        }
        commit(reset);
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
    constexpr std::string_view expected[]{
        "\x1b[6n",
        "\x1b[?1000$p",
        "\x1b[c",
        "\x1b[?5x",
        "\x1b"
        "A",
        "\x1bY #",
        "\x1b"
        "Z",
        "\x1bPq#0;2;100;100;100#0!2~\x1b\\",
        "\x1b[2;5s",
        "\x1b[?1000h",
        "\x1b[?25l",
        "\x1b[?1049h",
        "\x1b[?7l",
        "\x1b[?47h",
        "\x1b[?2026h",
        "\x1b[?1004l\x1b[?1004h",
        "\x1b[?9001l\x1b[?9001h",
        "\x1b[?1004;9001l\x1b[?1004h\x1b[?9001h",
        "\x1b[?7l\x1b[?25l\x1b[?7h\x1b[?25h",
        "\x1b[?1003;1006h",
        "\x1b[?1003;1006l",
        "\x1b[?1049l",
        "\x1b"
        "c\x1b[?1004h\x1b[?9001h",
    };
    for (const auto sequence : expected)
    {
        if (output.find(sequence) == std::string::npos)
        {
            std::fprintf(stderr, "ConPTY surface did not forward sequence: %s\n", output.c_str());
            ::CloseHandle(write_pipe);
            ::CloseHandle(read_pipe);
            return EXIT_FAILURE;
        }
    }

    const auto ordered_text = output.find("ORDER");
    const auto ordered_mode = output.find("\x1b[?31337h");
    if (ordered_text == std::string::npos || ordered_mode == std::string::npos || ordered_text > ordered_mode)
    {
        std::fprintf(stderr, "pending screen output was not flushed before raw VT: %s\n", output.c_str());
        ::CloseHandle(write_pipe);
        ::CloseHandle(read_pipe);
        return EXIT_FAILURE;
    }

    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);
    std::printf("ConPTY surface test passed\n");
    return EXIT_SUCCESS;
}
