// Regression coverage for the F-anchored UI scroll state: F remains the
// history/resize anchor, while drag/wheel residual is part of the displayed
// pixel position. The renderer/content-window checks below cover row-cache and
// compositor alignment under that model.
#include "renderer_frame_state.hpp"
#include "renderer_content_window.hpp"
#include "renderer_cursor_state.hpp"
#include "libinterop/window_geometry_calculations.hpp"
#include "window_scroll_state.hpp"
#include "renderer_selection_state.hpp"
#include "renderer_view.hpp"
#include "window_scroll_snapshot.hpp"
#include "libscrollbar/scrollbar.hpp"

#include <algorithm>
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

    constexpr std::size_t history = 111;
    constexpr std::size_t row_count = 102;
    constexpr corehost::interop::scroll_render row_height = 20.0;

    window_scroll_state state;
    state.set_client_size(dip_extent{1141, 2050});
    auto lock_top = state.update_on_frame(0, history, false, row_count, row_height, false);
    check(lock_top == 0, "first update keeps F"
                         " unlocked");
    check(state.pixels(0, history, row_height) == 0.0, "first update must build rows");
    check(!state.k_active(), "F=0 must not keep K active");

    state.request_rows(5.0);
    lock_top = state.update_on_frame(lock_top, history, false, row_count, row_height, false);
    check(lock_top == 107, "row scroll derives the screen F");
    check(state.pixels(lock_top, history, row_height) == 100.0, "scroll_by_rows must update pixels");
    check(state.k_active(), "user scroll must activate K");

    state.request_rows(-5.0);
    lock_top = state.update_on_frame(lock_top, history, false, row_count, row_height, false);
    check(lock_top == 0, "scroll to bottom clears F");
    check(!state.k_active(), "F=0 must clear K");

    window_scroll_state boundary_state;
    boundary_state.set_client_size(dip_extent{1141, 2050});
    auto boundary_lock = boundary_state.update_on_frame(0, history, false, row_count, row_height, false);
    boundary_state.request_rows(1.0);
    boundary_lock = boundary_state.update_on_frame(boundary_lock, history, false, row_count, row_height, false);
    check(boundary_lock == history, "one row above bottom uses the F=history boundary");
    check(boundary_state.k_active(), "F=history with K active remains valid");
    boundary_state.request_rows(-1.0);
    boundary_lock = boundary_state.update_on_frame(boundary_lock, history, false, row_count, row_height, false);
    check(boundary_lock == 0, "scrolling down from F=history returns to F=0");
    check(!boundary_state.k_active(), "returning to F=0 clears K");

    window_scroll_state drag_state;
    drag_state.set_client_size(dip_extent{1000, 800});
    auto drag_lock = drag_state.update_on_frame(0, history, false, row_count, row_height, false);
    drag_state.request_drag(1.0);
    drag_lock = drag_state.update_on_frame(drag_lock, history, false, row_count, row_height, false);
    check(drag_lock == 0, "a sub-row drag leaves F at zero");
    check(drag_state.residual() > 0.0 && drag_state.residual() < row_height,
          "drag must retain its sub-row residual relative to F");
    const auto drag_geometry =
        corehost::scrollbar::compute(0.0f, 0.0f, corehost::scrollbar::default_width, 800.0f,
                                     corehost::scrollbar::state{corehost::interop::scroll_total_rows(
                                                                    corehost::interop::to_history_row_count(history),
                                                                    corehost::interop::to_row_count(row_count)),
                                                                corehost::interop::to_row_count(row_count), 0.0f},
                                     corehost::scrollbar::track_inset);
    const auto drag_travel = std::max(1.0f, drag_geometry.track_height - drag_geometry.thumb_height);
    const auto expected_drag_residual =
        static_cast<corehost::interop::scroll_render>(history) / drag_travel * row_height;
    check(std::abs(drag_state.residual() - expected_drag_residual) <= 0.0001,
          "drag uses the shared scrollbar track/thumb travel");
    check(std::abs(drag_state.pixels(drag_lock, history, row_height) - drag_state.residual()) <= 0.0001,
          "F=0 display position must include the sub-row residual");
    const auto drag_residual = drag_state.residual();
    drag_state.end_drag();
    check(std::abs(drag_state.residual() - drag_residual) <= 0.0001,
          "ending a drag must preserve the F-relative residual");
    drag_state.request_drag(10.0);
    drag_lock = drag_state.update_on_frame(drag_lock, history, false, row_count, row_height, false);
    check(drag_lock > 0, "accumulated drag must cross a row boundary");
    check(drag_state.residual() < row_height, "drag residual must stay inside one row");
    check(std::abs(drag_state.pixels(drag_lock, history, row_height) - (80.0 - drag_state.residual())) <= 0.0001,
          "display position must include the sub-row residual");

    const auto preserved_residual = drag_state.residual();
    drag_lock = drag_state.update_on_frame(50, history, false, row_count, row_height, false);
    check(drag_lock == 50, "external screen F must become the UI anchor");
    check(std::abs(drag_state.residual() - preserved_residual) <= 0.0001,
          "external F change must preserve the sub-row residual");
    drag_lock = drag_state.update_on_frame(0, history, false, row_count, row_height, false);
    check(drag_lock == 0, "external F=0 must remain the UI anchor");
    check(std::abs(drag_state.residual() - preserved_residual) <= 0.0001, "F=0 must preserve the sub-row residual");

    drag_lock = drag_state.update_on_frame(50, history, false, row_count, 10.0, false);
    check(drag_lock == 50, "row height change must preserve F");
    check(drag_state.residual() < 10.0, "row height change must clamp the sub-row residual");
    check(std::abs(drag_state.pixels(50, history, 10.0) - (620.0 - drag_state.residual())) <= 0.0001,
          "display top must include the clamped residual after a row height change");
    drag_state.request_rows(-1.0);
    drag_lock = drag_state.update_on_frame(50, history, false, row_count, 10.0, false);
    check(drag_lock == 51, "row scroll from a clamped residual must use F-relative position");

    // Shared K-window capacity is used by both the renderer ring and UI-side
    // F/K derivation. Keep the guard floor and budget rule in one place.
    check(corehost::interop::scroll_window_rows(30, 10) == 32, "scroll window keeps the two-row guard minimum");
    check(corehost::interop::scroll_window_rows(30, 91) == 91, "scroll window uses the retained capacity");
    check(corehost::interop::scroll_window_max_rows(30, 800.0, 20.0) == 349,
          "scroll window budget uses the shared layout formula");
    const auto bottom_window = corehost::interop::scroll_window(30, 91, 0, 200);
    check(bottom_window.top == 109 && bottom_window.rows == 91, "bottom K window clamps to the row range");
    const auto locked_window = corehost::interop::scroll_window(30, 91, 101, 200);
    check(locked_window.top == 70 && locked_window.rows == 91, "K window centers on the locked F top");
    const auto top_window = corehost::interop::scroll_window(30, 91, 1, 200);
    check(top_window.top == 0 && top_window.rows == 91, "top K window clamps to history top");

    corehost::window::renderer_content_window active_window;
    active_window.update_on_layout(30, 800.0, 20.0, true);
    check(active_window.window_rows() == 91, "active K uses the shared retained-row budget");
    corehost::window::renderer_content_window inactive_window;
    inactive_window.update_on_layout(30, 800.0, 20.0, false);
    check(inactive_window.window_rows() == 32, "inactive K retains only the N+2 boundary window");

    corehost::window::window_scroll_snapshot lock_snapshot{};
    lock_snapshot.history = 10;
    lock_snapshot.history_lock_top = 0;
    const auto bottom_visible =
        corehost::interop::scroll_visible_window(lock_snapshot.history_lock_top, lock_snapshot.history, 2);
    check(bottom_visible.top == 10 && bottom_visible.rows == 2, "F=0 visible window covers M");
    lock_snapshot.history_lock_top = 10;
    const auto aligned_visible =
        corehost::interop::scroll_visible_window(lock_snapshot.history_lock_top, lock_snapshot.history, 2);
    check(aligned_visible.top == 9 && aligned_visible.rows == 2,
          "row-aligned scroll visible window covers N integer rows");
    lock_snapshot.history_lock_top = 1;
    const auto top_visible =
        corehost::interop::scroll_visible_window(lock_snapshot.history_lock_top, lock_snapshot.history, 2);
    check(top_visible.top == 0 && top_visible.rows == 2, "F=1 visible window starts at history top");

    lock_snapshot.history_lock_top = 0;
    lock_snapshot.pixels = 5.0;
    lock_snapshot.row_height = 20.0;
    check(std::abs(corehost::interop::scroll_view_top(lock_snapshot.history, lock_snapshot.pixels,
                                                      lock_snapshot.row_height) -
                   9.75) <= 0.0001,
          "F=0 view top subtracts the sub-row pixel residual");
    lock_snapshot.history_lock_top = 5;
    lock_snapshot.pixels = 115.0;
    check(std::abs(corehost::interop::scroll_view_top(lock_snapshot.history, lock_snapshot.pixels,
                                                      lock_snapshot.row_height) -
                   4.25) <= 0.0001,
          "F>0 view top adds the sub-row pixel residual");
    lock_snapshot.residual = 5.0;
    const auto partial_bottom = corehost::interop::scroll_display_window(
        lock_snapshot.history_lock_top, lock_snapshot.history, lock_snapshot.residual, 2);
    check(partial_bottom.top == 4 && partial_bottom.rows == 3,
          "F>0 residual extends the display window by a partial bottom row");
    lock_snapshot.history_lock_top = 0;
    const auto partial_top = corehost::interop::scroll_display_window(lock_snapshot.history_lock_top,
                                                                      lock_snapshot.history, lock_snapshot.residual, 2);
    check(partial_top.top == 9 && partial_top.rows == 3,
          "F=0 residual includes the partially visible history row above M");
    lock_snapshot.residual = 0.0;
    const auto exact_bottom = corehost::interop::scroll_display_window(
        lock_snapshot.history_lock_top, lock_snapshot.history, lock_snapshot.residual, 2);
    check(exact_bottom.top == 10 && exact_bottom.rows == 2, "zero residual keeps the exact M display window");
    lock_snapshot.history_lock_top = 0;
    lock_snapshot.pixels = 0.0;

    // Content-window scrolling must not move the window origin while the
    // viewport is already covered; only rebase when the viewport leaves it.
    renderer_content_window content_window;
    content_window.configure(30, 91, 18.6);
    content_window.set_total_rows(60);
    content_window.locate(30.0);
    check(content_window.window_rows() == 91, "content window must use the configured capacity");
    check(content_window.safe_slide_chunk(32) == 15, "slide chunk must stay inside the ring guard budget");
    check(content_window.window_top() == 0, "content window must start at virtual row zero");
    check(content_window.is_covered(30.0), "bottom viewport must be covered");
    check(content_window.offset_px() == 558, "bottom offset must be the ceiled virtual pixel position");
    content_window.locate(15.0);
    check(content_window.window_top() == 0, "scroll within the window must not move window_top");
    check(content_window.offset_px() == 279, "scroll within the window must only change offset");
    check(content_window.is_covered(15.0), "mid viewport must remain covered");
    content_window.set_total_rows(200);
    content_window.locate(170.0);
    check(!content_window.is_covered(170.0), "viewport beyond the retained window must request a rebase");
    content_window.rebase(170.0);
    check(content_window.is_covered(170.0), "rebase must cover the viewport");
    check(content_window.window_top() == 110, "rebase must retain the bottom guard row");
    check(content_window.offset_px() == 1116, "rebase offset must be computed in the new window");

    // The ring window slides continuously in small aligned chunks; retained
    // rows keep their slots and the viewport stays covered throughout.
    renderer_content_window sliding_window;
    sliding_window.configure(30, 91, 18.6);
    sliding_window.set_total_rows(300);
    check(sliding_window.slide(140.0, 8) == 104, "first slide must jump from zero to the aligned origin");
    check(sliding_window.window_top() == 104 && sliding_window.is_covered(140.0),
          "aligned slide must cover the viewport");
    check(sliding_window.slide(142.0, 8) == 8, "consecutive rows must advance the window by one chunk");
    check(sliding_window.window_top() == 112 && sliding_window.is_covered(142.0),
          "chunk slide must preserve viewport coverage");
    check(sliding_window.slide(141.0, 8) == -8, "reverse scroll must evict the same chunk");
    check(sliding_window.window_top() == 104 && sliding_window.is_covered(141.0),
          "reverse slide must preserve viewport coverage");

    // At the bottom with K inactive the window capacity is only N+2 rows.
    // Fractional top positions consume the leading guard, so the origin must
    // stay at the first visible row instead of sliding one row early.
    renderer_content_window fractional_window;
    fractional_window.configure(30, 32, 18.6);
    fractional_window.set_total_rows(60);
    (void)fractional_window.slide(30.0, 1);
    check(fractional_window.window_top() == 29, "integer bottom slide keeps the leading guard");
    check(fractional_window.slide(29.9, 1) == 0 && fractional_window.window_top() == 29 &&
              fractional_window.is_covered(29.9),
          "fractional bottom scroll must keep the window covered without a needless slide");
    check(fractional_window.offset_px() == 17, "fractional bottom scroll must move by pixels");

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
