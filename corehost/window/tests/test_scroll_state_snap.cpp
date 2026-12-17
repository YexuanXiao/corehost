// Regression: a residual scroll offset below the row-cache threshold must be
// snapped consistently for painting and selection invalidation. Otherwise
// view_top() reports a fractional position while the row cache is built from
// the integer row, and clearing a selection can invalidate the wrong screen row.
#include "renderer_frame_state.hpp"
#include "renderer_content_window.hpp"
#include "renderer_cursor_state.hpp"
#include "window_scroll_state.hpp"
#include "renderer_selection_state.hpp"
#include "renderer_view.hpp"

#include <cmath>
#include <cstdio>

namespace
{
int failures = 0;

void check(bool condition, const char *what)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}
} // namespace

int main()
{
    using namespace corehost::window;
    using corehost::interop::cell_extent;
    using corehost::interop::dip_extent;

    renderer_view view{cell_extent{1, 102}};
    view.buffer().set_history_limit(300);
    view.buffer().scroll_up(102);
    view.buffer().scroll_up(9);
    check(view.history_size() == 111, "test setup must have 111 history rows");

    window_scroll_state state;
    state.set_client_size(dip_extent{1141, 2050});

    state.update_on_frame(view.history_size(), view.alternate_active(), 102, 20.0f, false, 0.0);
    check(state.pixels() == 0.0, "first update must build rows");

    // The reported drag value: 47 pixels of thumb travel gives 100.00999000999.
    state.update_on_frame(view.history_size(), view.alternate_active(), 102, 20.0f, false, 100.00999000999);
    check(state.pixels() == 100.0, "near-zero scroll must snap to the integer row");
    check(state.view_top(20.0f) == 106.0, "view top must match the row cache mapping");

    // An exact integer offset has the same mapping and must remain unchanged.
    state.update_on_frame(view.history_size(), view.alternate_active(), 102, 20.0f, false, 100.0);
    check(state.pixels() == 100.0, "exact offset must stay unchanged");
    check(state.view_top(20.0f) == 106.0, "exact offset must keep the same view top");

    // Drag scrolling must stay on whole-row boundaries so the row cache and
    // the published scroll position cannot disagree while the UI coalesces
    // pointer movement.
    renderer_view drag_view{cell_extent{1, 10}};
    drag_view.buffer().set_history_limit(300);
    drag_view.buffer().scroll_up(20);
    window_scroll_state drag_state;
    drag_state.set_client_size(dip_extent{100, 400});
    drag_state.update_on_frame(drag_view.history_size(), drag_view.alternate_active(), 10, 20.0f, false, 0.0);
    check(drag_state.pixels() == 0.0, "drag test setup must build rows");
    for (int i = 0; i < 100; ++i)
    {
        drag_state.request_drag(1);
        drag_state.update_on_frame(drag_view.history_size(), drag_view.alternate_active(), 10, 20.0f, false,
                                   drag_state.pixels());
    }
    check(drag_state.pixels() > 0.0, "accumulated drag must scroll");
    check(std::fmod(drag_state.pixels(), 20.0) == 0.0, "drag scrolling must move by whole rows");
    drag_state.request_drag_end();
    drag_state.update_on_frame(drag_view.history_size(), drag_view.alternate_active(), 10, 20.0f, false,
                               drag_state.pixels());
    check(std::fmod(drag_state.pixels(), 20.0) == 0.0, "drag end must keep a whole-row offset");

    // Content-window scrolling must not move the window origin while the
    // viewport is already covered; only rebase when the viewport leaves it.
    renderer_content_window content_window;
    content_window.configure(30, 91, 18.6);
    content_window.set_total_rows(60);
    content_window.locate(30.0);
    check(content_window.window_rows() == 91, "content window must use the configured capacity");
    check(content_window.safe_slide_chunk(32) == 15, "slide chunk must stay inside the ring guard budget");
    check(content_window.window_top() == 0, "content window must start at virtual row zero");
    check(content_window.covered(), "bottom viewport must be covered");
    check(content_window.offset_px() == 558, "bottom offset must be the ceiled virtual pixel position");
    content_window.locate(15.0);
    check(content_window.window_top() == 0, "scroll within the window must not move window_top");
    check(content_window.offset_px() == 279, "scroll within the window must only change offset");
    check(content_window.covered(), "mid viewport must remain covered");
    content_window.set_total_rows(200);
    content_window.locate(170.0);
    check(content_window.needs_rebase(), "viewport beyond the retained window must request a rebase");
    content_window.rebase(170.0);
    check(content_window.covered(), "rebase must cover the viewport");
    check(content_window.window_top() == 110, "rebase must retain the bottom guard row");
    check(content_window.offset_px() == 1116, "rebase offset must be computed in the new window");

    // The ring window slides continuously in small aligned chunks; retained
    // rows keep their slots and the viewport stays covered throughout.
    renderer_content_window sliding_window;
    sliding_window.configure(30, 91, 18.6);
    sliding_window.set_total_rows(300);
    check(sliding_window.slide(140.0, 8) == 104, "first slide must jump from zero to the aligned origin");
    check(sliding_window.window_top() == 104 && sliding_window.covered(), "aligned slide must cover the viewport");
    check(sliding_window.slide(142.0, 8) == 8, "consecutive rows must advance the window by one chunk");
    check(sliding_window.window_top() == 112 && sliding_window.covered(),
          "chunk slide must preserve viewport coverage");
    check(sliding_window.slide(141.0, 8) == -8, "reverse scroll must evict the same chunk");
    check(sliding_window.window_top() == 104 && sliding_window.covered(),
          "reverse slide must preserve viewport coverage");

    // A history trim shifts every virtual row index down; the slot-shift keeps
    // previously retained rows in the same physical ring slots.
    renderer_content_window shift_window;
    shift_window.configure(2, 8, 10.0);
    const auto old_slot = shift_window.slot_for_virtual(5);
    shift_window.note_history_trim(2);
    check(shift_window.slot_for_virtual(3) == old_slot, "trim remap must preserve retained row slots");
    shift_window.reset_slot_shift();
    check(shift_window.slot_for_virtual(5) == old_slot, "reset must restore direct virtual slot mapping");

    // Cursor and selection rows must use the same slot_shift mapping as the
    // content window and row cache.
    renderer_content_window mapped_window;
    mapped_window.configure(4, 10, 10.0);
    mapped_window.set_total_rows(20);
    mapped_window.note_history_trim(1);
    renderer_view mapped_view{cell_extent{1, 4}};
    corehost::console::cursor_state appearance;
    appearance.visible = true;
    appearance.blinking = false;
    renderer_frame_state frame_state;
    frame_state.record(corehost::screen::coord{0, 2}, appearance, {}, true, true, true, 96);
    renderer_cursor_state cursor;
    bool damage_full = false;
    bool old_valid = false;
    bool new_valid = false;
    bool composition_old_valid = false;
    bool composition_new_valid = false;
    corehost::interop::row_count old_row = 0;
    corehost::interop::row_count new_row = 0;
    corehost::interop::row_count composition_old_row = 0;
    corehost::interop::row_count composition_new_row = 0;
    cursor.update_on_frame(mapped_view, frame_state, 0.0, mapped_window, true, false, false, false, damage_full,
                           old_valid, old_row, new_valid, new_row, composition_old_valid, composition_old_row,
                           composition_new_valid, composition_new_row);
    check(new_valid && new_row == mapped_window.slot_for_virtual(2), "cursor row follows slot shift");

    corehost::console::selection_range selection;
    selection.active = true;
    selection.anchor_y = corehost::interop::to_virtual_row_index(2);
    selection.caret_y = selection.anchor_y;
    frame_state.record(corehost::screen::coord{0, 2}, appearance, selection, true, true, true, 96);
    renderer_selection_state selection_state;
    selection_state.update_on_frame(frame_state, mapped_window, true);
    const auto dirty_rows = selection_state.dirty_rows();
    check(dirty_rows.size() == 1 && static_cast<std::size_t>(dirty_rows[0]) == mapped_window.slot_for_virtual(2),
          "selection row follows slot shift");

    if (failures != 0)
    {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    return 0;
}
