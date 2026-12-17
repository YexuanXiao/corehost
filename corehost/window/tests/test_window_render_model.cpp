#include "window_render_model.hpp"

#include "libconfig/config.hpp"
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

        model.update_scroll_content(100, false, 10, true);
        const auto scroll = model.scroll_snapshot();
        if (scroll.history != 100 || scroll.current_row != 0 || scroll.pixels != 0.0f || scroll.row_height <= 0.0f)
        {
            std::fprintf(stderr, "first scroll update did not initialize state\n");
            return EXIT_FAILURE;
        }

        model.scroll_by_rows(5.0);
        const auto scrolled = model.scroll_snapshot();
        if (!approx(static_cast<float>(scrolled.current_row), 5.0f) ||
            !approx(scrolled.pixels, 5.0f * scrolled.row_height))
        {
            std::fprintf(stderr, "scroll_by_rows did not update the UI scroll state\n");
            return EXIT_FAILURE;
        }

        model.update_scroll_content(110, false, 10, false);
        const auto preserved = model.scroll_snapshot();
        if (!approx(static_cast<float>(preserved.current_row), 15.0f))
        {
            std::fprintf(stderr, "new history did not preserve the viewed row\n");
            return EXIT_FAILURE;
        }

        model.set_scrollbar_arrow_pressed(0);
        if (model.scroll_snapshot().arrow_pressed != 0)
        {
            std::fprintf(stderr, "arrow state was not retained by the UI model\n");
            return EXIT_FAILURE;
        }

        model.update_scroll_content(110, true, 10, false);
        if (model.scroll_snapshot().pixels != 0.0f)
        {
            std::fprintf(stderr, "alternate screen did not reset scroll\n");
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
            dpi_model.update_scroll_content(100, false, 10, true);
            dpi_model.update_viewport(corehost::interop::window_extent{2000, 1600}, 192);
            if (dpi_model.dpi() != 192 || !approx(dpi_model.client_size().width, 1000.0f) ||
                !approx(dpi_model.client_size().height, 800.0f) || dpi_model.grid_size().columns != expected_columns ||
                dpi_model.grid_size().rows != expected_rows)
            {
                std::fprintf(stderr, "physical input was not converted to DIP viewport correctly\n");
                return EXIT_FAILURE;
            }
            const auto physical = dpi_model.renderer_scroll_snapshot();
            corehost::uitext::text_engine physical_engine{config};
            physical_engine.set_dpi(192);
            const auto physical_metrics = physical_engine.metrics();
            const auto physical_line_height =
                physical_metrics.ascent + physical_metrics.descent + physical_metrics.line_gap;
            if (!approx(physical.row_height, static_cast<float>(line_height * 2.0)) ||
                !approx(physical.row_height, physical_line_height))
            {
                std::fprintf(stderr, "provider snapshot was not converted to physical pixels\n");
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
