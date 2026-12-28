#include "config.hpp"
#include "testing/console_kernel.hpp"
#include "real_window_source.hpp"
#include "test_noop_receiver.hpp"
#include "renderer_overlay_painter.hpp"
#include "renderer_view.hpp"
#include "renderer_view_worker.hpp"

#include "win32/event.hpp"

#include <Windows.h>

#include <atomic>
#include <cstdio>

struct kernel_view_provider
{
    explicit kernel_view_provider(corehost::console::console_kernel *value, float row_height)
        : kernel{value}, row_height{row_height}
    {
    }

    corehost::console::console_kernel *kernel;
    float row_height;
    std::atomic<int> provide_calls{};

    bool provide(corehost::window::renderer_view &view, corehost::window::renderer_composition_state &)
    {
        ++provide_calls;
        corehost::window::renderer_sync_input input{kernel->screen(), kernel->state()};
        input.history_window = {0, corehost::interop::to_virtual_row_count(kernel->screen().history_size())};
        input.force_full = true;
        input.focused = true;
        input.client_size = {320, 200};
        input.dpi = 96;
        const bool changed = view.sync_from(input);
        kernel->screen().clear_damage();
        return changed;
    }

    [[nodiscard]] corehost::window::window_scroll_snapshot provide_scroll_snapshot() noexcept
    {
        corehost::window::window_scroll_snapshot result{};
        result.row_height = row_height;
        return result;
    }

    [[nodiscard]] bool provide_dark() const noexcept
    {
        return true;
    }

    [[nodiscard]] bool provide_transparent() const noexcept
    {
        return false;
    }

    void provide_terminal_metrics(const corehost::console::terminal_metrics &) noexcept
    {
    }

    void report_renderer_failure() noexcept
    {
    }
};

int main()
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{40, 10}, processes, objects, window, payload, input_event.view()};
    auto &state = kernel.state();
    (void)kernel.screen().write_text_lines(u"kernel view", state.measurement, state.ambiguous_is_wide,
                                           state.default_style, state.processed_output(), state.scroll_top(),
                                           state.scroll_bottom(), true, state.default_hyperlink);

    corehost::window::test::noop_receiver receiver;
    corehost::config::corehost_config config{};
    config.render.suspend_gpu_on_minimize = true;
    corehost::window::real_window_source<corehost::window::test::noop_receiver> source{config, {}, receiver};
    source.set_initial_size(SIZE{320, 200});
    source.set_initial_title(u"test");
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }

    win32::event damage{win32::create_tag, true, false};
    corehost::uitext::text_engine expected_engine{config};
    const auto expected_metrics = expected_engine.metrics();
    const auto row_height = expected_metrics.ascent + expected_metrics.descent + expected_metrics.line_gap;
    // Debug builds assert that the provider's row height matches text_engine.
    kernel_view_provider provider{&kernel, row_height};
    corehost::window::renderer_view_worker<kernel_view_provider> worker{config, provider, damage.view()};
    const auto initial_metrics = worker.initial_metrics();
    if (initial_metrics.ascent != expected_metrics.ascent || initial_metrics.descent != expected_metrics.descent ||
        initial_metrics.line_gap != expected_metrics.line_gap || initial_metrics.advance != expected_metrics.advance)
    {
        std::fprintf(stderr, "renderer initial metrics differ from text engine\n");
        return 1;
    }
    worker.start(source.handle(), 96, corehost::interop::window_extent{320, 200});
    if (!worker.wait_for_initial_grid())
    {
        std::fprintf(stderr, "renderer did not report an initial frame\n");
        worker.stop_and_join();
        source.stop_and_join();
        return 1;
    }

    worker.set_window_minimized(true);
    ::Sleep(500);
    const auto calls_before_restore = provider.provide_calls.load(std::memory_order_acquire);
    worker.set_window_minimized(false);
    for (int i = 0; i < 300 && provider.provide_calls.load(std::memory_order_acquire) <= calls_before_restore; ++i)
    {
        ::Sleep(10);
    }
    if (provider.provide_calls.load(std::memory_order_acquire) <= calls_before_restore)
    {
        std::fprintf(stderr, "renderer did not resume after minimize\n");
        worker.stop_and_join();
        source.stop_and_join();
        return 1;
    }

    worker.stop_and_join();
    source.stop_and_join();

    {
        corehost::config::corehost_config disabled_config{};
        kernel_view_provider disabled_provider{&kernel, row_height};
        corehost::window::renderer_view_worker<kernel_view_provider> disabled_worker{disabled_config, disabled_provider,
                                                                                     damage.view()};
        disabled_worker.set_window_minimized(true);
        if (disabled_worker.window_minimized())
        {
            std::fprintf(stderr, "disabled minimize changed the renderer state\n");
            return 1;
        }
    }

    {
        corehost::window::renderer_overlay_painter overlay;
        corehost::window::renderer_view overlay_view{corehost::interop::cell_extent{1, 1}};
        corehost::window::window_scroll_snapshot overlay_scroll{};
        corehost::window::renderer_scrollbar_state overlay_scrollbar{};
        corehost::uitext::text_engine overlay_text{config};
        corehost::window::renderer_glyph_cache overlay_glyphs{overlay_text};
        const auto overlay_extent = corehost::interop::window_extent{100, 100};
        if (overlay.update_on_frame(overlay_view, overlay_scroll, overlay_scrollbar, overlay_glyphs, config.color.light,
                                    overlay_extent, 96, 1, false))
        {
            std::fprintf(stderr, "overlay painted without a change\n");
            return 1;
        }
        overlay.invalidate_gpu_surface();
        if (!overlay.update_on_frame(overlay_view, overlay_scroll, overlay_scrollbar, overlay_glyphs,
                                     config.color.light, overlay_extent, 96, 1, false))
        {
            std::fprintf(stderr, "overlay GPU invalidation did not force a repaint\n");
            return 1;
        }
    }

    std::printf("kernel renderer smoke passed\n");
    return 0;
}
