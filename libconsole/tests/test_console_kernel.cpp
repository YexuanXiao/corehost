#include "testing/console_kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <type_traits>

[[nodiscard]] bool write_text(corehost::console::console_kernel &kernel, std::u16string_view text)
{
    auto &state = kernel.state();
    const auto written = kernel.screen().write_text_lines(text, state.measurement, state.ambiguous_is_wide,
                                                          state.default_style, state.auto_wrap(), state.scroll_top(),
                                                          state.scroll_bottom(), true, state.default_hyperlink);
    return written == text.size();
}

int main()
{
    static_assert(!std::is_polymorphic_v<corehost::console::console_kernel>);

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{10, 2},      processes, objects, window, payload, input_event.view(),
        corehost::config::default_text_measurement, false,     {},      16};
    if (!write_text(kernel, u"AB"))
    {
        std::fprintf(stderr, "kernel write failed\n");
        return EXIT_FAILURE;
    }

    if (kernel.screen().at(0, 0).primary() != u'A' || kernel.screen().at(1, 0).primary() != u'B' ||
        kernel.screen().cursor_x() != 2)
    {
        std::fprintf(stderr, "kernel state mismatch\n");
        return EXIT_FAILURE;
    }

    if (!kernel.input().empty() || kernel.processes().size() != 0)
    {
        std::fprintf(stderr, "kernel must start with empty input/process state\n");
        return EXIT_FAILURE;
    }

    // A C0 control inside a CSI sequence executes without ending the sequence.
    (void)kernel.api().output_processor().parse(u"\x1b[31\x07m");
    const auto &style = kernel.screen().styles().at(kernel.state().default_style);
    const auto bell_changed = kernel.state().output.take_bell_changed();
    const auto bell_changed_again = kernel.state().output.take_bell_changed();
    if (kernel.state().bell_count != 1 || !bell_changed || bell_changed_again ||
        style.foreground.kind != corehost::screen::color_kind::indexed || style.foreground.value != 1)
    {
        std::fprintf(stderr, "C0 inside CSI must execute and preserve the sequence\n");
        return EXIT_FAILURE;
    }

    std::printf("console kernel test passed\n");
    return EXIT_SUCCESS;
}
