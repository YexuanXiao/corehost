#include "cell_grid_layout.hpp"
#include "console_context.hpp"
#include "window_selection.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
using corehost::console::selection_mode;
using corehost::window::window_selection;

struct fake_scroll
{
    corehost::interop::virtual_row_index row{};
    corehost::interop::history_row_count history{};
};

struct fake_renderer
{
    corehost::window::cell_grid_layout layout{corehost::window::cell_grid_layout::make(10.0f, 20.0f, 200.0f, 100.0f)};

    [[nodiscard]] corehost::window::cell_grid_layout presented_layout(UINT) const noexcept
    {
        return layout;
    }

    [[nodiscard]] fake_scroll presented_scroll() const noexcept
    {
        return {};
    }

    int scroll_calls{};
    void scroll_by_rows(double) noexcept
    {
        ++scroll_calls;
    }
};

int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}

void click(window_selection &selection, corehost::console::console_context &context, fake_renderer &renderer,
           const corehost::config::mouse_config &mouse)
{
    selection.on_mouse(context, renderer, mouse, corehost::interop::window_extent{200, 100}, 96, nullptr, 5, 5, true,
                       false);
    selection.on_mouse(context, renderer, mouse, corehost::interop::window_extent{200, 100}, 96, nullptr, 5, 5, false,
                       true);
}
} // namespace

int main()
{
    win32::event input_event{win32::create_tag, true, false};
    corehost::console::console_context context{corehost::interop::cell_extent{20, 5}, input_event.view()};
    for (std::size_t x = 0; x < 3; ++x)
    {
        (void)context.screen().write_scalar(x, 0, static_cast<char16_t>(u'A' + x));
    }
    fake_renderer renderer;
    corehost::config::mouse_config mouse{};
    mouse.selection_auto_scroll_interval_ms = 0;

    // Triple click is independent from double-click: disabling double-click
    // must still allow three clicks to select the line.
    mouse.selection_double_click = false;
    mouse.selection_triple_click = true;
    window_selection selection;
    click(selection, context, renderer, mouse);
    click(selection, context, renderer, mouse);
    click(selection, context, renderer, mouse);
    const auto *range = selection.renderer_override();
    check(range != nullptr, "triple click keeps a selection without double click");
    check(range != nullptr && range->mode == selection_mode::line, "triple click selects a line");

    // With triple-click disabled, the third click must not create a line
    // selection.
    selection.clear(context, nullptr);
    mouse.selection_double_click = false;
    mouse.selection_triple_click = false;
    click(selection, context, renderer, mouse);
    click(selection, context, renderer, mouse);
    click(selection, context, renderer, mouse);
    check(!selection.has_selection(context), "disabled double/triple click leaves no selection");

    // Normal double-click word selection still works and produces text.
    selection.clear(context, nullptr);
    mouse.selection_double_click = true;
    mouse.selection_triple_click = false;
    click(selection, context, renderer, mouse);
    click(selection, context, renderer, mouse);
    std::u16string text;
    check(selection.text_into(context, text), "double click selects text");
    check(text == u"ABC", "double click selects the word");

    // Edge drag starts the timer immediately, and each timer tick asks the
    // renderer for one more row.
    selection.clear(context, nullptr);
    mouse.selection_double_click = false;
    mouse.selection_triple_click = false;
    mouse.selection_auto_scroll_interval_ms = 40;
    mouse.selection_auto_scroll_edge_rows = 1;
    const auto window = ::CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, nullptr, nullptr, nullptr, nullptr);
    check(window != nullptr, "test window creation");
    selection.on_mouse(context, renderer, mouse, corehost::interop::window_extent{200, 100}, 96, window, 5, 80, true,
                       false);
    selection.on_mouse(context, renderer, mouse, corehost::interop::window_extent{200, 100}, 96, window, 5, 4, true,
                       true);
    const auto after_edge = renderer.scroll_calls;
    check(renderer.scroll_calls > 0, "entering the edge scrolls immediately");
    selection.on_auto_scroll_timer(context, renderer, mouse, corehost::interop::window_extent{200, 100}, 96, window);
    check(renderer.scroll_calls > after_edge, "auto-scroll timer requests another row");
    selection.clear(context, window);
    ::DestroyWindow(window);
    selection.clear(context, nullptr);

    // UIA selection uses virtual coordinates and goes through the same state.
    selection.clear(context, nullptr);
    selection.select_virtual_range(context, 0, 0, 2, 0, selection_mode::block);
    check(selection.has_selection(context), "UIA selection becomes active");
    check(selection.renderer_override() != nullptr, "UIA selection is visible to the renderer");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("window selection test passed\n");
    return EXIT_SUCCESS;
}
