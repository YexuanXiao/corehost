// renderer_view.sync_from 的增量同步语义：
// 全量/脏行复制、历史只追加、清历史重建、无变化时不报告变化。
#include "console_state.hpp"
#include "renderer_composition_state.hpp"
#include "renderer_content_surface.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_text_style.hpp"
#include "renderer_view.hpp"
#include "screen_buffer.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string_view>

namespace
{
using corehost::console::console_state;
using corehost::screen::screen_buffer;
using corehost::window::renderer_composition_state;
using corehost::window::renderer_row_cache;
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

bool sync(renderer_view &view, screen_buffer &screen, console_state &state, bool force_full, bool cleared = false,
          std::size_t scrolled_rows = 0, UINT dpi = 96)
{
    renderer_sync_input input{screen, state};
    input.history_window = {0, corehost::interop::to_virtual_row_count(screen.history_size())};
    input.force_full = force_full;
    input.scrolled_rows = scrolled_rows;
    input.scrollback_cleared = cleared;
    input.focused = true;
    input.dpi = dpi;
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
    check(view.dirty_full(), "first sync is full");

    // 1a) Terminal colors are part of the synchronization result even when no
    // row, cursor, or screen state changed.
    state.set_terminal_palette_entry(0, 0x123456);
    check(sync(view, screen, state, false), "color-only sync reports change");
    check(view.terminal_colors().indexed[0] == 0x123456, "color-only sync copies terminal palette");

    // 1b) DECSCNM changes force a full content repaint even when no cell data
    // changes, and the renderer flag follows the console state.
    (void)state.set_private_mode(corehost::console::private_mode::screen_reversed, true);
    check(sync(view, screen, state, false), "screen reverse reports change");
    check(view.screen_reversed() && view.dirty_full() && view.dirty_virtual_full(),
          "screen reverse forces full repaint");
    (void)state.set_private_mode(corehost::console::private_mode::screen_reversed, false);
    check(sync(view, screen, state, false), "screen reverse reset reports change");
    check(!view.screen_reversed() && view.dirty_full(), "screen reverse reset forces full repaint");

    corehost::screen::text_style styled{};
    const auto reversed_style = corehost::window::renderer_style(styled, true);
    check(corehost::window::renderer_style(styled, false) == styled, "normal style is unchanged");
    check(reversed_style.attributes != styled.attributes &&
              corehost::window::renderer_style(reversed_style, true) == styled,
          "screen reverse toggles the effective negative bit");

    // 2) 只有一行变脏时只复制该行，且不破坏其他行。
    (void)screen.write_scalar(1, 1, u'B', style);
    check(sync(view, screen, state, false), "damaged sync reports change");
    check(!view.dirty_full(), "damaged sync is not full");
    check(view.dirty_rows().size() == 1 && view.dirty_rows()[0] == 1, "damaged sync reports row 1");
    check(view.buffer().at(1, 1).primary() == u'B', "damaged sync copies row 1");
    check(view.buffer().at(0, 0).primary() == u'A', "damaged sync keeps row 0");

    // 3) 没有任何变化时不报告变化。
    check(!sync(view, screen, state, false), "idle sync reports no change");

    // 3b) UI 提供的 DPI 变化本身必须报告变化，且只存一份 DPI。
    check(sync(view, screen, state, false, false, 0, 120), "dpi change reports change");
    check(view.dpi() == 120, "sync stores UI dpi");
    check(!sync(view, screen, state, false, false, 0, 120), "same dpi reports no change");

    // 3c) IME composition is owned by its own state object and changed
    // detection is driven by the UI generation, not string comparison.
    renderer_composition_state composition;
    composition.update_on_input(u"ni", 1);
    check(composition.changed(), "composition generation change reports change");
    check(composition.text() == u"ni" && composition.active(), "composition content is copied on generation change");
    check(composition.columns() == 2, "composition column extent matches grapheme cells");
    composition.commit();
    check(!composition.changed(), "same composition generation reports no change");
    composition.update_on_input({}, 2);
    check(composition.changed() && !composition.active(), "composition clear reports change");
    check(composition.columns() == 0, "composition clear resets column extent");
    composition.update_on_input(u"e\u0301", 3);
    check(composition.columns() == 2, "combining grapheme is measured as one ambiguous-wide cluster");
    composition.update_on_input(u"\u4E2D", 4);
    check(composition.columns() == 2, "wide grapheme uses two composition columns");

    // 4) 光标单独移动也必须报告变化，即使没有脏行。
    screen.set_cursor_position(3, 1);
    check(sync(view, screen, state, false), "cursor-only sync reports change");
    check(view.dirty_rows().empty(), "cursor-only sync has no dirty rows");
    check(view.cursor_position().x == 3 && view.cursor_position().y == 1, "cursor-only sync copies position");

    // 5) 滚动后整屏复制，历史按增量追加且与源一致。
    screen.scroll_up(1, style);
    check(sync(view, screen, state, true, false, 1), "scroll sync reports change");
    check(view.dirty_full(), "scroll sync is full");
    check(!view.dirty_virtual_full(), "scroll virtual dirty is incremental");
    check(!view.dirty_virtual_rows().empty(), "scroll reports dirty virtual rows");
    check(view.history_size() == screen.history_size(), "scroll sync appends history");
    check(view.buffer().copy_history_row(0).revision == screen.copy_history_row(0).revision,
          "history mirror preserves source row revision");
    // 上滚一行后，原来第 1 行（'B'）落到第 0 行。
    check(view.buffer().at(1, 0).primary() == u'B', "scroll sync moves content up");

    // 6) 源历史被清空 → 镜像历史重建。这里不传 scrollback_cleared，
    // 仅依靠 history_reflow_generation 检测重排。
    screen.clear_history();
    check(sync(view, screen, state, false, false), "cleared sync reports change");
    check(view.history_size() == 0, "cleared sync drops history");
    check(view.history_rebuilt_this_sync(), "history reflow generation forces rebuild");

    // 7) 标题不属于渲染器：不消费源标志，也不触发渲染视图变化。
    state.title.assign(u"shell-title");
    state.output.title_changed = true;
    check(!sync(view, screen, state, false), "title does not dirty renderer view");
    check(state.output.title_changed, "title flag is left for the UI thread");

    // 7b) 渲染器通过行版本/历史计数读取，不能消耗任何源状态标志。
    {
        screen_buffer flag_screen{corehost::interop::cell_extent{4, 2}, 8};
        console_state flag_state{4, 2};
        renderer_view flag_view{corehost::interop::cell_extent{4, 2}};
        const auto flag_style = flag_state.default_style;
        (void)flag_screen.write_scalar(0, 0, u'X', flag_style);
        flag_state.output.alternate_changed = true;

        renderer_sync_input input{flag_screen, flag_state};
        input.history_window = {0, corehost::interop::to_virtual_row_count(flag_screen.history_size())};
        input.force_full = true;
        input.dpi = 96;
        check(flag_view.sync_from(input), "flag sync reports initial change");
        check(flag_screen.has_damage(), "renderer must not clear source damage");
        check(flag_screen.row_damaged(0), "renderer must not clear source row damage");
        check(flag_state.output.alternate_changed, "renderer must not consume output flags");

        (void)flag_screen.write_scalar(1, 1, u'Y', flag_style);
        input.force_full = false;
        check(flag_view.sync_from(input), "revision detects a new row without flags");
        check(flag_view.buffer().at(1, 1).primary() == u'Y', "revision copy updates the row");
        check(flag_screen.has_damage() && flag_screen.row_damaged(1), "renderer still leaves source damage untouched");
    }

    // 7c) 历史达到上限后前端裁剪只做增量对齐，并按新版本刷新虚拟行。
    {
        screen_buffer limit_screen{corehost::interop::cell_extent{4, 2}, 2};
        console_state limit_state{4, 2};
        renderer_view limit_view{corehost::interop::cell_extent{4, 2}};
        const auto limit_style = limit_state.default_style;
        (void)limit_screen.write_scalar(0, 0, u'A', limit_style);
        (void)limit_screen.write_scalar(0, 1, u'B', limit_style);
        check(sync(limit_view, limit_screen, limit_state, true), "limited history initial sync");
        limit_screen.scroll_up(1, limit_style);
        (void)limit_screen.write_scalar(0, 1, u'C', limit_style);
        check(sync(limit_view, limit_screen, limit_state, false), "limited history first scroll");
        limit_screen.scroll_up(1, limit_style);
        (void)limit_screen.write_scalar(0, 1, u'D', limit_style);
        check(sync(limit_view, limit_screen, limit_state, false), "limited history second scroll");
        limit_screen.scroll_up(1, limit_style);
        check(sync(limit_view, limit_screen, limit_state, false), "history trim at limit reports change");
        check(limit_view.history_size() == 2, "history trim keeps the source history size");
        check(limit_view.buffer().history_line(0)[0].primary() == u'B', "history front follows the trim");
        check(limit_view.buffer().history_line(1)[0].primary() == u'C', "history tail follows the trim");
        check(!limit_view.dirty_virtual_full(), "history trim uses slot remap instead of full virtual rebuild");
        check(limit_view.history_trimmed_this_sync() == 1, "history trim delta is available for slot remap");
    }

    // 8) Ring slot mapping: slot = virtual_row % W, rotated by window_top % W.
    {
        screen_buffer ring_screen{corehost::interop::cell_extent{4, 2}, 8};
        console_state ring_state{4, 2};
        renderer_view ring_view{corehost::interop::cell_extent{4, 2}};
        const auto ring_style = ring_state.default_style;
        (void)ring_screen.write_scalar(0, 0, u'A', ring_style);
        (void)ring_screen.write_scalar(0, 1, u'B', ring_style);
        check(sync(ring_view, ring_screen, ring_state, true), "ring sync reports change");
        renderer_row_cache ring_cache;
        ring_cache.reset(4, 2);
        ring_cache.update_on_frame(ring_view, 1, 2, 0, 2);
        check(ring_cache.cell_at(0, 1).primary() == u'B', "rotated ring slot must map to its virtual row");
        check(ring_cache.cell_at(0, 0).is_blank() && ring_cache.cell_at(0, 0).primary() == u'\0' &&
                  ring_cache.cell_at(0, 0).text_unit() == u' ',
              "rotated ring tail must be blank past history");
    }

    // 9) The retained row cache keeps each screen buffer row_block's local
    // grapheme store; cluster refs from different rows must not be flattened.
    {
        screen_buffer cluster_screen{corehost::interop::cell_extent{4, 2}, 8};
        console_state cluster_state{4, 2};
        renderer_view cluster_view{corehost::interop::cell_extent{4, 2}};
        const auto cluster_style = cluster_state.default_style;
        const std::u16string_view first{u"e\u0301"};
        const std::u16string_view second{u"a\u0300"};
        (void)cluster_screen.write_cluster(0, 0, first, cluster_style);
        (void)cluster_screen.write_cluster(0, 1, second, cluster_style);
        check(sync(cluster_view, cluster_screen, cluster_state, true), "cluster row sync reports change");

        renderer_row_cache cache;
        cache.reset(4, 2);
        cache.update_on_frame(cluster_view, 0, 2, 0, 2);
        const auto first_span = cache.cluster_of(cache.cell_at(0, 0), 0);
        const auto second_span = cache.cluster_of(cache.cell_at(0, 1), 1);
        check(std::u16string_view{first_span.data(), first_span.size()} == first,
              "row cache keeps first row's local cluster");
        check(std::u16string_view{second_span.data(), second_span.size()} == second,
              "row cache keeps second row's local cluster");
    }

    // 10) 有界历史窗口：full history 计数与本地镜像切片分离，虚拟行通过 view 读取。
    {
        screen_buffer bounded_screen{corehost::interop::cell_extent{4, 2}, 8};
        console_state bounded_state{4, 2};
        renderer_view bounded_view{corehost::interop::cell_extent{4, 2}};
        const auto bounded_style = bounded_state.default_style;
        (void)bounded_screen.write_scalar(0, 0, u'A', bounded_style);
        (void)bounded_screen.write_scalar(0, 1, u'B', bounded_style);
        for (int i = 0; i < 4; ++i)
        {
            bounded_screen.scroll_up(1, bounded_style);
        }
        check(bounded_screen.history_size() == 4, "bounded setup has four history rows");

        renderer_sync_input input{bounded_screen, bounded_state};
        input.history_window = {1, 2};
        input.force_full = true;
        input.focused = true;
        input.dpi = 96;
        check(bounded_view.sync_from(input), "bounded history sync reports change");
        check(bounded_view.history_size() == 4, "bounded view keeps full history count");
        check(bounded_view.buffer().history_size() == 2, "bounded view mirrors only requested slice");
        corehost::screen::row_block row{};
        check(bounded_view.copy_virtual_row(1, row) && row.revision == bounded_screen.copy_history_row(1).revision,
              "bounded view serves history row by full index");
        check(!bounded_view.copy_virtual_row(0, row), "bounded view does not serve history row outside mirrored slice");
        check(!bounded_view.copy_virtual_row(4 + bounded_screen.height() + 1, row),
              "bounded view reports virtual row beyond active page");
    }

    // 11) Content surface width is anchored to the current column bucket.
    {
        const auto cover = corehost::window::content_surface_width_for_columns(92, 9.5f, 16.0f);
        check(cover == 900, "column bucket cover width includes the next cell boundary");
        const auto next = corehost::window::content_surface_width_for_columns(93, 9.5f, 16.0f);
        check(next == 909, "next column bucket moves the content surface width");
        const auto clamped = corehost::window::content_surface_width_for_columns(65535, 1000.0f, 10.0f);
        check(clamped == std::numeric_limits<corehost::interop::window_dimension>::max(),
              "content surface cover width clamps to the window dimension limit");
    }

    // 1c) A client-only size change updates the sampled window extent but is not
    // a content-change notification; the renderer must not treat it as a cursor
    // or row dirty event.
    {
        screen_buffer client_screen{corehost::interop::cell_extent{4, 2}, 8};
        console_state client_state{4, 2};
        renderer_view client_view{corehost::interop::cell_extent{4, 2}};
        renderer_sync_input input{client_screen, client_state};
        input.history_window = {0, 0};
        input.force_full = true;
        input.focused = true;
        input.dpi = 96;
        input.client_size = corehost::interop::window_extent{640, 480};
        (void)client_view.sync_from(input);
        client_screen.clear_damage();
        input.force_full = false;
        input.client_size = corehost::interop::window_extent{642, 480};
        check(!client_view.sync_from(input), "client-only resize must not report content change");
        check(client_view.client_size().width == 642, "client-only resize updates sampled window extent");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("renderer view sync test passed\n");
    return EXIT_SUCCESS;
}
