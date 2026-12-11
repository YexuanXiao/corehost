// renderer_view.sync_from 的增量同步语义：
// 全量/脏行复制、历史只追加、清历史重建、无变化时不报告变化。
#include "console_state.hpp"
#include "renderer_view.hpp"
#include "screen_buffer.hpp"

#include <cstdio>
#include <cstdlib>

namespace
{
using corehost::console::console_state;
using corehost::screen::screen_buffer;
using corehost::window::renderer_sync_input;
using corehost::window::renderer_view;

int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

bool sync(renderer_view &view, screen_buffer &screen, console_state &state, bool force_full, bool cleared = false)
{
    renderer_sync_input input;
    input.screen = &screen;
    input.state = &state;
    input.force_full = force_full;
    input.scrollback_cleared = cleared;
    input.focused = true;
    const bool changed = view.sync_from(input);
    screen.clear_damage();
    return changed;
}
} // namespace

int main()
{
    screen_buffer screen{corehost::interop::cell_extent{4, 2}, 8};
    console_state state{4, 2};
    renderer_view view{corehost::interop::cell_extent{4, 2}};

    const auto style = state.default_style;

    // 1) 首次全量同步复制全部行。
    (void)screen.write_scalar(0, 0, u'A', style);
    check(sync(view, screen, state, true), "first sync reports change");
    check(view.buffer().at(0, 0).primary() == u'A', "first sync copies row 0");
    check(view.dirty_full, "first sync is full");

    // 2) 只有一行变脏时只复制该行，且不破坏其他行。
    (void)screen.write_scalar(1, 1, u'B', style);
    check(sync(view, screen, state, false), "damaged sync reports change");
    check(!view.dirty_full, "damaged sync is not full");
    check(view.dirty_rows.size() == 1 && view.dirty_rows[0] == 1, "damaged sync reports row 1");
    check(view.buffer().at(1, 1).primary() == u'B', "damaged sync copies row 1");
    check(view.buffer().at(0, 0).primary() == u'A', "damaged sync keeps row 0");

    // 3) 没有任何变化时不报告变化。
    check(!sync(view, screen, state, false), "idle sync reports no change");

    // 4) 光标单独移动也必须报告变化，即使没有脏行。
    screen.set_cursor_position(3, 1);
    check(sync(view, screen, state, false), "cursor-only sync reports change");
    check(view.dirty_rows.empty(), "cursor-only sync has no dirty rows");
    check(view.cursor_position().x == 3 && view.cursor_position().y == 1, "cursor-only sync copies position");

    // 5) 滚动后整屏复制，历史按增量追加且与源一致。
    screen.scroll_up(1, style);
    check(sync(view, screen, state, true), "scroll sync reports change");
    check(view.dirty_full, "scroll sync is full");
    check(view.history_size() == screen.history_size(), "scroll sync appends history");
    // 上滚一行后，原来第 1 行（'B'）落到第 0 行。
    check(view.buffer().at(1, 0).primary() == u'B', "scroll sync moves content up");

    // Partial-scroll extra row must be blank when it is past the source end,
    // not a stale row from a previous frame.
    {
        std::vector<corehost::screen::row_block> scrolled(3);
        for (auto &row : scrolled)
        {
            row.cells.assign(4, corehost::screen::cell::scalar(u'X'));
        }
        corehost::screen::style_table styles;
        view.copy_scrolled_rows(0, scrolled, styles, 1);
        check(scrolled.back().cells[0].is_blank(), "partial scroll extra row is blank");
    }

    // 6) 源历史被清空 → 镜像历史重建。
    screen.clear_history();
    check(sync(view, screen, state, false, true), "cleared sync reports change");
    check(view.history_size() == 0, "cleared sync drops history");

    // 7) 标题不属于渲染器：不消费源标志，也不触发渲染视图变化。
    state.title.assign(u"shell-title");
    state.output.title_changed = true;
    check(!sync(view, screen, state, false), "title does not dirty renderer view");
    check(state.output.title_changed, "title flag is left for the UI thread");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("renderer view sync test passed\n");
    return EXIT_SUCCESS;
}
