#include "testing/console_kernel.hpp"
#include "renderer_view.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 2}, processes, objects, window, payload, input_event.view()};
    auto &state = kernel.state();
    (void)kernel.screen().write_text_lines(u"AB", state.measurement, state.ambiguous_is_wide, state.default_style,
                                           (state.output_mode & 0x0001) != 0, state.scroll_top(), state.scroll_bottom(),
                                           true, state.default_hyperlink);
    kernel.state().set_selection(0, 0, 1, 0, kernel.screen().width(), kernel.screen().height());
    std::fprintf(stderr, "before capture\n");
    const auto view = corehost::window::capture_renderer_view(kernel.context(), u"ni", true);
    std::fprintf(stderr, "after capture\n");
    if (view.width() != 20 || view.buffer().at(0, 0).primary() != u'A' || view.buffer().at(1, 0).primary() != u'B' ||
        view.ime_composition() != u"ni" || !view.focused_ || !view.selection().active)
    {
        std::fprintf(stderr, "kernel renderer view failed\n");
        return EXIT_FAILURE;
    }
    std::printf("kernel renderer view passed\n");
    return EXIT_SUCCESS;
}
