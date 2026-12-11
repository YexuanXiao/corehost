#include "testing/console_kernel.hpp"
#include "render_state.hpp"
#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"
#include "terminal_writer.hpp"

#include <cstdio>
#include <cstdlib>
#include <span>
#include <string_view>
#include <vector>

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

[[nodiscard]] std::vector<char> read_all(HANDLE pipe)
{
    std::vector<char> bytes;
    char buffer[256];
    DWORD read = 0;
    while (::ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) != FALSE && read != 0)
    {
        bytes.append_range(std::span{buffer, static_cast<std::size_t>(read)});
    }
    return bytes;
}

[[nodiscard]] std::vector<char> old_output()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
        return {};

    corehost::screen::screen_buffer screen{corehost::interop::cell_extent{20, 3}};
    corehost::console::console_state state{20, 3};
    state.measurement = corehost::config::text_measurement::graphemes;
    state.ambiguous_is_wide = true;
    (void)screen.write_text_lines(u"AB", state.measurement, state.ambiguous_is_wide, state.default_style,
                                  (state.output_mode & 0x0001) != 0, state.scroll_top(), state.scroll_bottom(), true,
                                  state.default_hyperlink);
    screen.scroll_up(1);

    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::vtstate::terminal_progress progress;
    corehost::corepty::render_pending_screen(screen, state, progress, writer.buffer());
    writer.flush();
    ::CloseHandle(write_pipe);
    auto bytes = read_all(read_pipe);
    ::CloseHandle(read_pipe);
    return bytes;
}

[[nodiscard]] std::vector<char> new_output()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
        return {};

    corehost::coreio::input_payload_reader kernel_payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 3}, processes, objects, window, kernel_payload, input_event.view()};
    kernel.state().measurement = corehost::config::text_measurement::graphemes;
    kernel.state().ambiguous_is_wide = true;
    (void)kernel.screen().write_text_lines(u"AB", kernel.state().measurement, kernel.state().ambiguous_is_wide,
                                           kernel.state().default_style, (kernel.state().output_mode & 0x0001) != 0,
                                           kernel.state().scroll_top(), kernel.state().scroll_bottom(), true,
                                           kernel.state().default_hyperlink);
    kernel.screen().scroll_up(1);

    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::conptyio::test_terminal_sink sink{writer, kernel};
    const auto frame = sink.compose(kernel.take_output());
    (void)write_all(write_pipe, std::span<const char8_t>{frame.data(), frame.size()});
    ::CloseHandle(write_pipe);
    auto bytes = read_all(read_pipe);
    ::CloseHandle(read_pipe);
    return bytes;
}
} // namespace

int main()
{
    const auto old_bytes = old_output();
    const auto new_bytes = new_output();
    if (old_bytes != new_bytes)
    {
        std::fprintf(stderr, "scroll output mismatch old=%zu new=%zu\n", old_bytes.size(), new_bytes.size());
        return EXIT_FAILURE;
    }

    const std::string_view old_view{old_bytes.data(), old_bytes.size()};
    const std::string_view new_view{new_bytes.data(), new_bytes.size()};
    if (old_view.find("AB") != std::string_view::npos || new_view.find("AB") != std::string_view::npos)
    {
        std::fprintf(stderr, "scrolled history line was replayed into the viewport\n");
        return EXIT_FAILURE;
    }

    std::printf("scroll output equivalence passed\n");
    return EXIT_SUCCESS;
}
