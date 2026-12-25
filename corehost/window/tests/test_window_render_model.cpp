#include "window_render_model.hpp"

#include "libconfig/config.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "libuitext/text_engine.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>

namespace
{
bool approx(float lhs, float rhs) noexcept
{
    return std::abs(lhs - rhs) <= 0.001f;
}
} // namespace

int main()
{
    try
    {
        corehost::config::corehost_config config{};
        corehost::uitext::text_engine engine{config};
        const auto base = engine.metrics();
        corehost::window::window_render_model model;
        model.initialize(base);
        model.set_dpi(96);
        const auto actual = model.cell_metrics();
        if (!approx(actual.ascent, base.ascent) || !approx(actual.descent, base.descent) ||
            !approx(actual.line_gap, base.line_gap) || !approx(actual.advance, base.advance))
        {
            std::fprintf(stderr, "UI base metrics must stay in DIP\n");
            return EXIT_FAILURE;
        }

        constexpr corehost::interop::window_extent client{1000, 800};
        model.update_viewport(client, 96);
        const auto layout = model.presented_layout();
        const auto grid = model.grid_size();
        if (grid.columns != layout.columns() || grid.rows != layout.rows())
        {
            std::fprintf(stderr, "grid_size differs from presented_layout\n");
            return EXIT_FAILURE;
        }
        if (model.grid_size().columns != grid.columns || model.grid_size().rows != grid.rows)
        {
            std::fprintf(stderr, "grid_size differs from current viewport layout\n");
            return EXIT_FAILURE;
        }

        const auto line_height = base.ascent + base.descent + base.line_gap;
        const auto content_width = 1000.0f - corehost::scrollbar::default_width;
        const auto expected_columns = static_cast<std::size_t>(content_width / base.advance);
        const auto expected_rows = static_cast<std::size_t>(800.0f / line_height);
        if (grid.columns != expected_columns || grid.rows != expected_rows)
        {
            std::fprintf(stderr, "unexpected grid dimensions\n");
            return EXIT_FAILURE;
        }

        model.update_viewport(client, 96);

        corehost::interop::history_row_count lock_top{};
        model.update_scroll_content(lock_top, 100, false, 10, true);
        const auto scroll = model.scroll_snapshot(lock_top, 100);
        if (scroll.history != 100 || scroll.pixels != 0.0f || scroll.row_height <= 0.0f)
        {
            std::fprintf(stderr, "first scroll update did not initialize state\n");
            return EXIT_FAILURE;
        }

        lock_top = model.scroll_by_rows(lock_top, 5.0);
        const auto scrolled = model.scroll_snapshot(lock_top, 100);
        if (!approx(scrolled.pixels, 5.0f * scrolled.row_height) || lock_top != 96 ||
            model.renderer_scroll_snapshot(lock_top, 100).history_lock_top != lock_top)
        {
            std::fprintf(stderr, "scroll_by_rows did not update the UI scroll state\n");
            return EXIT_FAILURE;
        }

        model.update_scroll_content(lock_top, 110, false, 10, false);
        const auto preserved = model.scroll_snapshot(lock_top, 110);
        if (!approx(preserved.pixels, 15.0f * preserved.row_height) ||
            model.renderer_scroll_snapshot(lock_top, 110).history_lock_top != lock_top)
        {
            std::fprintf(stderr, "new history did not preserve F\n");
            return EXIT_FAILURE;
        }
        if (!model.renderer_scroll_snapshot(lock_top, 110).k_active)
        {
            std::fprintf(stderr, "user scroll did not activate K\n");
            return EXIT_FAILURE;
        }
        model.update_scroll_content(lock_top, 110, false, 10, false);
        if (!model.renderer_scroll_snapshot(lock_top, 110).k_active)
        {
            std::fprintf(stderr, "content growth must not clear K\n");
            return EXIT_FAILURE;
        }
        lock_top = model.set_scroll_row(lock_top, 0);
        if (model.renderer_scroll_snapshot(lock_top, 110).k_active)
        {
            std::fprintf(stderr, "scrolling to bottom did not clear K\n");
            return EXIT_FAILURE;
        }
        lock_top = model.scroll_by_rows(lock_top, 5.0);
        if (!model.renderer_scroll_snapshot(lock_top, 110).k_active)
        {
            std::fprintf(stderr, "user scroll did not reactivate K\n");
            return EXIT_FAILURE;
        }
        model.update_scroll_content(lock_top, 110, false, 10, true);
        if (model.renderer_scroll_snapshot(lock_top, 110).k_active)
        {
            std::fprintf(stderr, "window resize did not clear K\n");
            return EXIT_FAILURE;
        }
        lock_top = model.set_scroll_row(lock_top, 0);

        model.set_scrollbar_arrow_pressed(0);
        if (model.scroll_snapshot(lock_top, 110).arrow_pressed != 0)
        {
            std::fprintf(stderr, "arrow state was not retained by the UI model\n");
            return EXIT_FAILURE;
        }

        model.update_scroll_content(lock_top, 110, true, 10, false);
        if (model.scroll_snapshot(lock_top, 110).pixels != 0.0f)
        {
            std::fprintf(stderr, "alternate screen did not reset scroll\n");
            return EXIT_FAILURE;
        }
        if (model.renderer_scroll_snapshot(lock_top, 110).k_active)
        {
            std::fprintf(stderr, "alternate screen did not leave K inactive\n");
            return EXIT_FAILURE;
        }

        model.set_dark(false);
        model.set_transparent(true);
        if (model.dark() || !model.transparent())
        {
            std::fprintf(stderr, "theme/transparency state was not retained by the UI model\n");
            return EXIT_FAILURE;
        }

        {
            corehost::window::window_render_model dpi_model;
            dpi_model.initialize(base);
            dpi_model.set_dpi(96);
            dpi_model.update_viewport(client, 96);
            dpi_model.update_scroll_content(0, 100, false, 10, true);
            dpi_model.update_viewport(corehost::interop::window_extent{2000, 1600}, 192);
            const auto physical_client = dpi_model.physical_client_size();
            if (dpi_model.dpi() != 192 || physical_client.width != 2000 || physical_client.height != 1600 ||
                !approx(dpi_model.client_size().width, 1000.0f) || !approx(dpi_model.client_size().height, 800.0f) ||
                dpi_model.grid_size().columns != expected_columns || dpi_model.grid_size().rows != expected_rows)
            {
                std::fprintf(stderr, "physical input was not converted to DIP viewport correctly\n");
                return EXIT_FAILURE;
            }
            const auto physical = dpi_model.renderer_scroll_snapshot(0, 100);
            corehost::uitext::text_engine physical_engine{config};
            physical_engine.set_dpi(192);
            const auto physical_metrics = physical_engine.metrics();
            const auto physical_line_height =
                physical_metrics.ascent + physical_metrics.descent + physical_metrics.line_gap;
            if (!approx(static_cast<float>(physical.row_height), static_cast<float>(line_height * 2.0)) ||
                !approx(static_cast<float>(physical.row_height), physical_line_height))
            {
                std::fprintf(stderr, "provider snapshot was not converted to physical pixels\n");
                return EXIT_FAILURE;
            }
        }

        {
            corehost::window::window_render_model clamp_model;
            clamp_model.initialize(base);
            clamp_model.set_dpi(96);
            clamp_model.update_viewport(client, 96);
            clamp_model.update_scroll_content(0, 100, false, 10, true);
            const auto scrolled_lock = clamp_model.scroll_by_rows(0, 20.0);
            clamp_model.update_scroll_content(5, 5, false, 10, false);
            const auto clamped = clamp_model.scroll_snapshot(5, 5);
            if (scrolled_lock != 81 || !approx(clamped.pixels, clamped.row_height))
            {
                std::fprintf(stderr, "history shrink did not use the clamped screen F\n");
                return EXIT_FAILURE;
            }
        }

        {
            corehost::window::window_render_model f_model;
            f_model.initialize(base);
            f_model.set_dpi(96);
            f_model.update_viewport(client, 96);
            f_model.update_scroll_content(0, 100, false, 10, true);
            const auto scrolled_lock = f_model.scroll_by_rows(0, 20.0);
            if (scrolled_lock != 81)
            {
                std::fprintf(stderr, "external F setup did not scroll\n");
                return EXIT_FAILURE;
            }
            f_model.update_scroll_content(61, 100, false, 10, false);
            const auto external = f_model.renderer_scroll_snapshot(61, 100);
            const auto external_window =
                corehost::interop::scroll_visible_window(external.history_lock_top, external.history, 10);
            if (external.history_lock_top != 61 || !external.k_active ||
                !approx(external.pixels, 40.0f * external.row_height) || external_window.top != 60 ||
                external_window.rows != 10)
            {
                std::fprintf(stderr, "external F did not become the UI anchor\n");
                return EXIT_FAILURE;
            }
            f_model.update_scroll_content(0, 100, false, 10, false);
            const auto bottom = f_model.renderer_scroll_snapshot(0, 100);
            if (bottom.history_lock_top != 0 || bottom.k_active ||
                corehost::interop::scroll_visible_window(bottom.history_lock_top, bottom.history, 10).top != 100)
            {
                std::fprintf(stderr, "F=0 did not clear K and derive V=M\n");
                return EXIT_FAILURE;
            }
        }

        {
            corehost::window::window_render_model pixel_model;
            pixel_model.initialize(base);
            pixel_model.set_dpi(96);
            pixel_model.update_viewport(client, 96);
            pixel_model.update_scroll_content(0, 100, false, 10, true);
            const auto lock = pixel_model.scroll_by_rows(0, 0.5);
            const auto half = pixel_model.scroll_snapshot(lock, 100);
            const auto physical = pixel_model.renderer_scroll_snapshot(lock, 100);
            const auto display = corehost::interop::scroll_display_window(physical.history_lock_top, physical.history,
                                                                          physical.residual, 10);
            if (lock != 0 || !approx(half.pixels, 0.5f * half.row_height) ||
                !approx(half.pixels / half.row_height, 0.5f) ||
                !approx(physical.residual, 0.5f * physical.row_height) ||
                !approx(corehost::interop::scroll_view_top(physical.history, physical.pixels, physical.row_height),
                        99.5f) ||
                display.top != 99 || display.rows != 11)
            {
                std::fprintf(stderr, "sub-row scroll did not enter the displayed pixel position\n");
                return EXIT_FAILURE;
            }
        }
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "window render model test failed: %s\n", error.what());
        return EXIT_FAILURE;
    }

    return EXIT_SUCCESS;
}
