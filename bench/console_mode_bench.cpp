// Host-mode private-mode throughput benchmark. Uses the real console_api host
// assembly (parser, mode engine and state) without a terminal writer.

#include "testing/console_kernel.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <Windows.h>

namespace
{

std::u16string make_dense_line()
{
    std::u16string line;
    for (int i = 0; i < 8; ++i)
    {
        line += u"\x1b[?25h\x1b[?25l\x1b[?1000h\x1b[?1000l\x1b[?2004h\x1b[?2004l";
    }
    line += u"\x1b[?";
    for (int i = 0; i < 32; ++i)
    {
        if (i != 0)
        {
            line.push_back(u';');
        }
        line += (i % 3 == 0) ? u"1000" : (i % 3 == 1) ? u"1002" : u"1003";
    }
    line += u"l\r\n";
    return line;
}

} // namespace

int wmain()
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{120, 40}, processes, objects, window, payload, input_event.view()};
    kernel.state().output_mode |= corehost::interop::win32::enable_virtual_terminal_processing;

    const auto line = make_dense_line();
    constexpr std::size_t target_chars = 2ull * 1024ull * 1024ull;
    std::size_t produced = 0;
    const auto start = std::chrono::steady_clock::now();
    while (produced < target_chars)
    {
        const auto written = kernel.api().write_console_text(line);
        if (written != line.size())
        {
            std::fprintf(stderr, "write_console_text failed\n");
            return EXIT_FAILURE;
        }
        produced += written;
    }
    const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::printf("host private-mode-dense chars=%zu elapsed_ms=%.3f throughput_MiB_s=%.3f\n", produced, elapsed,
                static_cast<double>(produced * sizeof(char16_t)) / (1024.0 * 1024.0) / (elapsed / 1000.0));
    return EXIT_SUCCESS;
}
