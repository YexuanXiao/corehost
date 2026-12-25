#include "testing/console_kernel.hpp"
#include "renderer_view.hpp"

#include <cstdio>
#include <cstdlib>

namespace
{
[[nodiscard]] corehost::window::renderer_view capture_renderer_view(
    corehost::console::console_context &source, bool focused = false,
    const corehost::console::selection_range *selection_override = nullptr)
{
    corehost::window::renderer_view view{source.screen().buffer_size()};
    corehost::window::renderer_sync_input input{source.screen(), source.state()};
    input.history_window = {0, corehost::interop::to_virtual_row_count(source.screen().history_size())};
    input.force_full = true;
    input.virtual_full = true;
    input.focused = focused;
    input.dpi = 96;
    input.selection_override = selection_override;
    (void)view.sync_from(input);
    return view;
}
} // namespace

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
                                           state.processed_output(), state.scroll_top(), state.scroll_bottom(), true,
                                           state.default_hyperlink);
    kernel.state().set_selection(0, 0, 1, 0, kernel.screen().width(), kernel.screen().height());
    std::fprintf(stderr, "before capture\n");
    const auto view = capture_renderer_view(kernel.context(), true);
    std::fprintf(stderr, "after capture\n");
    if (view.width() != 20 || view.buffer().at(0, 0).primary() != u'A' || view.buffer().at(1, 0).primary() != u'B' ||
        !view.has_focus() || !view.selection().active)
    {
        std::fprintf(stderr, "kernel renderer view failed\n");
        return EXIT_FAILURE;
    }
    std::printf("kernel renderer view passed\n");
    return EXIT_SUCCESS;
}
