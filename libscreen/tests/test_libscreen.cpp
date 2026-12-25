#include "console_state.hpp"
#include "screen_buffer.hpp"

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace corehost::screen;

constexpr cell_style style0{0};
constexpr cell_style style1{1};
constexpr cell_style style3{3};
constexpr cell_style style4{4};
constexpr cell_style style7{7};
constexpr cell_hyperlink link9{9};
constexpr cell_hyperlink link11{11};
constexpr cell_hyperlink link12{12};
constexpr cell_flags flags12{0x12};
constexpr cell_flags flag1{1};

void check(bool condition, const char *message)
{
    if (!condition)
    {
        std::cerr << "FAILED: " << message << '\n';
        assert(condition);
        std::abort();
    }
}

void test_cell()
{
    static_assert(sizeof(cell) == 16);
    static_assert(alignof(cell) == alignof(std::int32_t));
    static_assert(std::is_trivially_copyable_v<cell>);

    const cell blank = cell::blank(style7, link9);
    check(blank.is_blank(), "blank cell");
    check(blank.primary() == u'\0' && blank.text_unit() == u' ', "blank primary");
    check(blank.style() == style7, "blank style");
    check(blank.hyperlink() == link9, "blank hyperlink");
    check(blank.type() == cell_type::blank, "blank type");

    const cell defaulted{};
    check(defaulted.is_blank() && defaulted.primary() == u'\0' && defaulted.text_unit() == u' ',
          "default cell is blank");

    const cell scalar = cell::scalar(u'A', style3, cell_width::narrow, link11, flags12);
    check(!scalar.is_blank(), "scalar not blank");
    check(scalar.primary() == u'A', "scalar primary");
    check(scalar.type() == cell_type::scalar, "scalar type");
    check(scalar.style() == style3, "scalar style");
    check(scalar.hyperlink() == link11, "scalar hyperlink");
    check(!scalar.has(cell_flags::protected_cell), "scalar flags");

    const cell replacement = cell::scalar(0xD83D, style0);
    check(replacement.primary() == u'\uFFFD', "isolated surrogate becomes replacement");

    constexpr std::uint32_t offset = 0x123456;
    const cell complex = cell::complex(offset, 2, style4, cell_width::wide, link12, flag1);
    check(complex.has_cluster(), "complex has cluster");
    check(complex.primary() == u'\uFFFD', "complex primary is replacement");
    check(complex.offset() == offset, "complex offset");
    check(complex.length() == 2, "complex length");
    check(complex.width() == cell_width::wide, "complex width");
    check(complex.hyperlink() == link12, "complex hyperlink");
    check(complex.has(cell_flags::protected_cell), "complex flag");

    const cell surrogate = cell::surrogate(1, 2);
    const cell grapheme = cell::grapheme(1, 2);
    check(surrogate.type() == cell_type::complex, "surrogate alias");
    check(grapheme.type() == cell_type::complex, "grapheme alias");
    check(surrogate.type() == grapheme.type(), "type aliases equal");

    const cell image = cell::image(17, style4, cell_width::wide, link12, flag1);
    check(image.has_image(), "image cell");
    check(image.image_fragment_id() == 17, "image fragment id");
    check(image.type() == cell_type::image, "image type");
    check(image.width() == cell_width::wide, "image width");
    check(image.has_image(), "image predicate");
}

void test_grapheme_store()
{
    grapheme_store store;
    check(store.size() == 0, "store initial size");
    check(store.can_append(1), "store can append 1");
    check(!store.can_append(0), "store cannot append 0");

    const std::vector<char16_t> cluster{0xD83D, 0xDE00, 0x200D, 0xD83D, 0xDCBB};
    const auto ref = store.append(cluster);
    check(ref.offset == 0, "first store offset");
    check(ref.length == 5, "first store length");
    const auto view = store.view(ref);
    check(view.size() == cluster.size(), "store view size");
    check(std::equal(view.begin(), view.end(), cluster.begin(), cluster.end()), "store view data");

    const std::vector<char16_t> cluster2{0x0041};
    const auto ref2 = store.append(cluster2);
    check(ref2.offset == 5, "second store offset");
    check(ref2.length == 1, "second store length");
    check(store.size() == 6, "store total size");
    check(store.view(ref2)[0] == u'A', "second store data");
    check(!store.can_append(256), "store respects 8-bit cluster max");
}

void test_styles_and_hyperlinks()
{
    style_table styles;
    check(styles.size() == 1, "default style exists");
    check(styles.at(style0) == text_style{}, "default style is zero");

    text_style style;
    style.foreground = color{color_kind::rgb, 0x112233};
    style.attributes = 0x0042;
    style.legacy_attributes = 0x0007;
    const auto first = styles.intern(style);
    const auto second = styles.intern(style);
    check(first == second, "style interning");
    check(first != style0, "interned style is not default");
    check(styles.at(first) == style, "stored style");
    check(styles.size() == 2, "style table size");

    hyperlink_table links;
    check(links.size() == 1, "default hyperlink exists");
    const auto link = links.intern(u"https://example.test/", u"id-1");
    check(link == links.intern(u"https://example.test/", u"id-1"), "hyperlink interning");
    check(links.at(link).id == u"id-1", "hyperlink id");
    check(links.size() == 2, "hyperlink table size");
}

void test_line_flags_and_images()
{
    screen_buffer screen{corehost::interop::cell_extent{4, 3}, 4};
    screen.add_flags(0, line_flag::wrapped);
    screen.add_flags(0, line_flag::prompt_end);
    check(screen.has_flag(0, line_flag::wrapped), "wrapped flag");
    check(screen.has_flag(0, line_flag::prompt_end), "prompt-end flag");
    check(screen.has_flag(0, line_flag::command_start) == false, "unset flag");

    screen.remove_flags(0, line_flag::prompt_end);
    check(!screen.has_flag(0, line_flag::prompt_end), "remove flag");
    screen.set_flags(0, line_flag_ops::raw(line_flag::double_width));
    check(screen.is_double_width(0), "line rendition flag");
    screen.set_flags(0, line_flag_ops::combine(line_flag_ops::raw(line_flag::wrapped),
                                               line_flag_ops::raw(line_flag::command_start)));
    check(screen.has_flag(0, line_flag::command_start), "command-start flag");
    screen.set_command_exit_code(0, 7);
    check(screen.command_exit_code(0).value_or(-1) == 7, "command exit code");

    screen.scroll_up(1);
    check(screen.history_flags(0) == line_flag_ops::combine(line_flag_ops::raw(line_flag::wrapped),
                                                            line_flag_ops::raw(line_flag::command_start)),
          "history keeps line flags");
    check(screen.history_command_exit_code(0).value_or(-1) == 7, "history keeps command exit code");

    const image_fragment fragment{42, 7, 0, 0, 16, 16, image_layer::replace};
    const auto fragment_id = screen.images().intern(fragment);
    check(fragment_id != 0, "image fragment interned");
    check(screen.images().intern(fragment) == fragment_id, "image fragment dedup");
    check(!screen.write_image(0, 1, 0), "invalid image id");
    check(screen.write_image(0, 1, fragment_id), "image write");
    const auto image_cell = screen.at(0, 1);
    check(image_cell.has_image(), "image cell type");
    const auto *stored_image = screen.image_of(image_cell);
    check(stored_image != nullptr, "image lookup");
    check(stored_image->image_id == 42, "image id");
    check(stored_image->layer == image_layer::replace, "image layer");
}

void test_console_state()
{
    corehost::screen::screen_buffer state_buffer{corehost::interop::cell_extent{20, 5}};
    corehost::console::console_state state(20, 5);
    state_buffer.set_cursor_position(std::size_t{3}, std::size_t{2});
    check(state_buffer.cursor_x() == 3 && state_buffer.cursor_y() == 2, "console cursor");
    state_buffer.set_cursor_position(state_buffer.cursor_x() + 100, std::size_t{0});
    check(state_buffer.cursor_x() == 19 && state_buffer.cursor_y() == 0, "console cursor clamp");

    check(state.tabs()[0], "tab 0");
    check(state.tabs()[8], "tab 8");
    check(state.next_tab_stop(0) == 8, "next tab");
    check(state.previous_tab_stop(8) == 0, "previous tab");
    state.tabs().set(4, true);
    check(state.previous_tab_stop(8) == 4, "custom tab");

    state.set_scroll_region(1, 3, state_buffer.height());
    check(state.in_scroll_region(1) && state.in_scroll_region(3), "scroll region");
    check(!state.in_scroll_region(0), "outside scroll region");
    state.reset_scroll_region(state_buffer.height());
    check(state.scroll_top() == 0 && state.scroll_bottom() == 4, "reset scroll region");

    state.set_selection(2, 1, 5, 3, state_buffer.width(), state_buffer.height());
    check(state.has_selection(), "selection active");
    check(state.is_selected(4, 2), "selection contains");
    check(!state.is_selected(1, 2), "selection excludes");
    state.clear_selection();
    check(!state.has_selection(), "selection cleared");

    state.resize(10, 4);
    check(state_buffer.width() == 20 && state_buffer.height() == 5, "console resize");
    check(!state.has_selection(), "resize clears selection");
}
void test_reflow_scroll_wrap()
{
    screen_buffer screen{corehost::interop::cell_extent{5, 2}};
    screen.set_cursor_position(0, 1);

    const auto first = screen.write_text_row_ascii(u"ABCDEFGHIJ", style0, true);
    check(first.consumed == 5, "wrap-at-bottom writes first row");
    check(screen.has_flag(1, line_flag::wrap), "wrap-at-bottom marks wrapping row");
    screen.scroll_up(1);

    screen.set_cursor_position(0, 1);
    (void)screen.write_text_row_ascii(u"FGHIJ", style0, true);
    check(!screen.has_flag(1, line_flag::wrapped), "scrolled continuation has no wrapped flag");

    screen.resize(corehost::interop::to_cell_extent(10, 2), style0);
    constexpr std::u16string_view expected = u"ABCDEFGHIJ";
    for (std::size_t x = 0; x < expected.size(); ++x)
    {
        check(screen.at(x, 1).primary() == expected[x], "wrap-at-bottom reflow joins rows");
    }
    for (std::size_t x = expected.size(); x < screen.width(); ++x)
    {
        check(screen.at(x, 1).is_blank(), "wrap-at-bottom reflow has no padding");
    }
    for (std::size_t x = 0; x < screen.width(); ++x)
    {
        check(screen.at(x, 0).is_blank(), "wrap-at-bottom reflow anchors to bottom");
    }
}

void test_partial_reflow_visible_anchor()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer anchor{corehost::interop::to_cell_extent(8, 6), 10};
    for (std::size_t y = 0; y < 6; ++y)
    {
        (void)anchor.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }
    anchor.add_flags(1, line_flag::wrap);
    anchor.add_flags(2, line_flag::wrapped);
    anchor.resize(corehost::interop::to_cell_extent(8, 2), style0);
    anchor.set_cursor_position(0, 0);
    anchor.set_history_lock_top(3);
    anchor.resize_with_visible_history(corehost::interop::to_cell_extent(4, 2), style0,
                                       corehost::interop::row_window{2, 2});
    check(anchor.history_lock_top() == 2, "mid-line V anchor maps to its logical line start");
    check(anchor.history_size() == 3, "mid-line V reflow keeps the prefix and tail rows");
    check(anchor.history_row_stale(0), "prefix before the V logical line remains stale");
    check(!anchor.history_row_stale(1) && !anchor.history_row_stale(2),
          "the V logical line and following V rows are rebuilt");
    check(anchor.history_has_stale_rows(), "partial V reflow marks hidden history stale");
    anchor.set_history_limit(0);
    check(anchor.history_size() == 0, "zero history limit trims H to empty");
    check(anchor.history_lock_top() == 0, "empty H clears F");
    check(!anchor.history_has_stale_rows(), "empty H has no stale rows");

    screen_buffer expand{corehost::interop::to_cell_extent(4, 6), 10};
    for (std::size_t y = 0; y < 6; ++y)
    {
        (void)expand.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }
    expand.add_flags(0, line_flag::wrap);
    expand.add_flags(1, line_flag::wrapped);
    expand.resize(corehost::interop::to_cell_extent(4, 2), style0);
    expand.set_cursor_position(0, 0);
    expand.resize_with_visible_history(corehost::interop::to_cell_extent(8, 2), style0,
                                       corehost::interop::row_window{0, 2});
    check(expand.history_lock_top() == 1, "width growth keeps the V logical line at the viewport top");
    check(expand.history_size() == 3, "V accumulation consumes a following H logical line");
    check(!expand.history_row_stale(0) && !expand.history_row_stale(1), "the V rows accumulated from H are current");
    check(expand.history_row_stale(2), "H after the accumulated V rows remains stale");
    check(expand.at(0, 0).primary() == u'E' && expand.at(0, 1).primary() == u'F',
          "M is rebuilt independently of the V segment");

    screen_buffer repair{corehost::interop::to_cell_extent(8, 4), 10};
    for (std::size_t x = 0; x < 6; ++x)
    {
        (void)repair.write_scalar(x, 0, u'A', style0);
    }
    for (std::size_t y = 1; y < 4; ++y)
    {
        for (std::size_t x = 0; x < 4; ++x)
        {
            (void)repair.write_scalar(x, y, static_cast<char16_t>(u'B' + y - 1), style0);
        }
    }
    repair.resize(corehost::interop::to_cell_extent(8, 2), style0);
    repair.set_history_lock_top(2);
    repair.resize_with_visible_history(corehost::interop::to_cell_extent(4, 2), style0,
                                       corehost::interop::row_window{1, 2});
    check(repair.history_size() == 2 && repair.history_lock_top() == 2, "partial repair setup keeps the B line at F");
    repair.ensure_history_layout();
    check(repair.history_size() == 3, "full history repair may change the H row count");
    check(repair.history_lock_top() == 3, "full history repair maps F to the same logical line");
    check(repair.history_line(2).size() == 4 && repair.history_line(2)[0].primary() == u'B',
          "F points at the repaired B line");
}

void test_lazy_history_resize()
{
    screen_buffer screen{corehost::interop::to_cell_extent(4, 6), 10};
    for (std::size_t y = 0; y < 6; ++y)
    {
        (void)screen.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }
    screen.resize(corehost::interop::to_cell_extent(4, 2), style0);
    check(screen.history_size() == 4, "lazy setup leaves four history rows");
    const auto revision0 = screen.copy_history_row(0).revision;
    const auto revision1 = screen.copy_history_row(1).revision;
    const auto revision2 = screen.copy_history_row(2).revision;
    const auto revision3 = screen.copy_history_row(3).revision;
    const auto partial_reflow_before = screen.history_reflow_generation();
    screen.set_history_lock_top(2);
    screen.resize_with_visible_history(corehost::interop::to_cell_extent(6, 2), style0,
                                       corehost::interop::row_window{1, 2});
    check(screen.history_size() == 4, "visible-only resize preserves history size");
    check(screen.history_reflow_generation() > partial_reflow_before,
          "visible-only resize advances history reflow generation");
    check(screen.history_lock_top() == 2, "visible-only resize preserves F when H count is unchanged");
    check(screen.history_has_stale_rows(), "history stale flag is set after partial resize");
    check(screen.history_row_stale(0), "history row before V stays stale");
    check(!screen.history_row_stale(1) && !screen.history_row_stale(2), "history rows in V are rebuilt");
    check(screen.history_row_stale(3), "history row after V stays stale");
    check(screen.history_row_revision(0) == revision0 && screen.history_row_revision(3) == revision3,
          "unreflowed history rows keep their revisions");
    check(screen.copy_history_row(1).revision != revision1 && screen.copy_history_row(2).revision != revision2,
          "reflowed history rows receive new revisions");
    check(screen.history_line(1).size() == 6 && screen.history_line(2).size() == 6,
          "rebuilt history rows use new width");
    check(screen.at(0, 0).primary() == u'E' && screen.at(0, 1).primary() == u'F', "M is always rebuilt");
    const auto ensure_reflow_before = screen.history_reflow_generation();
    screen.ensure_history_layout();
    check(!screen.history_has_stale_rows(), "ensure clears the history stale flag");
    check(!screen.history_row_stale(0) && !screen.history_row_stale(3), "ensure repairs all stale history rows");
    check(screen.history_line(0).size() == 6, "ensure uses current width");
    check(screen.history_reflow_generation() > ensure_reflow_before, "first ensure advances reflow generation");
    const auto repeated_ensure_reflow = screen.history_reflow_generation();
    screen.ensure_history_layout();
    check(!screen.history_has_stale_rows(), "repeated ensure uses the cached stale flag");
    check(screen.history_reflow_generation() == repeated_ensure_reflow,
          "repeated ensure does not advance reflow generation");

    screen_buffer m_only_screen{corehost::interop::to_cell_extent(4, 4), 10};
    for (std::size_t y = 0; y < 4; ++y)
    {
        (void)m_only_screen.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }
    m_only_screen.resize(corehost::interop::to_cell_extent(4, 2), style0);
    check(m_only_screen.history_size() == 2, "M-only setup has two history rows");
    m_only_screen.resize_with_visible_history(corehost::interop::to_cell_extent(6, 2), style0,
                                              corehost::interop::row_window{2, 2});
    check(m_only_screen.history_size() == 2, "M-only visible resize keeps history size");
    check(m_only_screen.history_lock_top() == 0, "M-only visible resize leaves F unlocked");
    check(m_only_screen.history_has_stale_rows(), "hidden history sets stale flag");
    check(m_only_screen.history_row_stale(0) && m_only_screen.history_row_stale(1),
          "M-only visible resize leaves hidden history stale");
    m_only_screen.ensure_history_layout();
    check(!m_only_screen.history_has_stale_rows(), "M-only ensure clears stale flag");
    check(!m_only_screen.history_row_stale(0) && !m_only_screen.history_row_stale(1),
          "M-only stale history is repaired on access");
}

void test_lazy_history_tail_and_height()
{
    screen_buffer screen{corehost::interop::to_cell_extent(4, 4), 10};
    const char16_t rows[4][4] = {
        {u'A', u'A', u'A', u'A'},
        {u'B', u'B', u'B', u'B'},
        {u'C', u'D', u'E', u'F'},
        {u'G', u'H', u'I', u'J'},
    };
    for (std::size_t y = 0; y < 4; ++y)
    {
        for (std::size_t x = 0; x < 4; ++x)
        {
            (void)screen.write_scalar(x, y, rows[y][x], style0);
        }
    }
    screen.resize(corehost::interop::to_cell_extent(4, 2), style0);
    check(screen.history_size() == 2, "tail setup creates two history rows");
    screen.add_flags(0, line_flag::wrap);
    screen.add_flags(1, line_flag::wrapped);
    screen.set_cursor_position(2, 1);
    screen.resize_with_visible_history(corehost::interop::to_cell_extent(8, 2), style0,
                                       corehost::interop::row_window{2, 2});
    check(screen.history_size() == 1, "M reflow shrinkage pulls one H row into M");
    check(screen.history_has_stale_rows(), "width change marks remaining H stale");
    check(screen.history_row_stale(0), "unpulled H rows remain stale");
    check(screen.at(0, 0).primary() == u'B' && screen.at(0, 1).primary() == u'C', "M/H tail keeps active rows");
    check(screen.at(7, 1).primary() == u'J', "wrapped active rows reflow at new width");
    check(screen.cursor_x() == 6 && screen.cursor_y() == 1, "cursor follows wrapped row into active page");

    screen_buffer height_screen{corehost::interop::to_cell_extent(4, 4), 10};
    for (std::size_t y = 0; y < 4; ++y)
    {
        (void)height_screen.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }
    height_screen.resize(corehost::interop::to_cell_extent(4, 2), style0);
    height_screen.set_history_lock_top(1);
    height_screen.set_cursor_position(0, 1);
    height_screen.resize_with_visible_history(corehost::interop::to_cell_extent(4, 3), style0,
                                              corehost::interop::row_window{2, 2});
    check(height_screen.history_size() == 1, "height growth pulls H rows into M");
    check(height_screen.history_lock_top() == 0, "H row-count change clears F");
    check(!height_screen.history_has_stale_rows(), "height-only resize does not mark H stale");
    check(height_screen.at(0, 0).primary() == u'B' && height_screen.at(0, 2).primary() == u'D',
          "height growth keeps active page bottom-anchored");
    check(height_screen.cursor_y() == 2, "height growth remaps cursor");
}

void test_height_shrink_keeps_cursor_row()
{
    screen_buffer prompt_screen{corehost::interop::to_cell_extent(20, 10), 100};
    const std::u16string_view prompt{u"prompt>"};
    for (std::size_t x = 0; x < prompt.size(); ++x)
    {
        (void)prompt_screen.write_scalar(x, 0, prompt[x], style0);
    }
    prompt_screen.set_cursor_position(prompt.size(), 0);
    prompt_screen.resize_with_visible_history(corehost::interop::to_cell_extent(20, 5), style0,
                                              corehost::interop::row_window{0, 10});
    check(prompt_screen.history_size() == 0, "prompt-only height shrink keeps content out of history");
    check(prompt_screen.at(0, 0).primary() == u'p' && prompt_screen.at(6, 0).primary() == u'>',
          "prompt stays on the visible row");
    check(prompt_screen.cursor_y() == 0, "cursor stays on the prompt row");

    screen_buffer banner_screen{corehost::interop::to_cell_extent(20, 10), 100};
    const std::u16string_view banner{u"BANNER"};
    const std::u16string_view copyright{u"COPYRIGHT"};
    for (std::size_t x = 0; x < banner.size(); ++x)
    {
        (void)banner_screen.write_scalar(x, 0, banner[x], style0);
    }
    for (std::size_t x = 0; x < copyright.size(); ++x)
    {
        (void)banner_screen.write_scalar(x, 1, copyright[x], style0);
    }
    banner_screen.set_cursor_position(copyright.size(), 1);
    banner_screen.resize_with_visible_history(corehost::interop::to_cell_extent(20, 5), style0,
                                              corehost::interop::row_window{0, 10});
    check(banner_screen.history_size() == 0, "banner rows stay out of history on height shrink");
    check(banner_screen.at(0, 0).primary() == u'B' && banner_screen.at(0, 1).primary() == u'C',
          "all content above trailing blank rows stays visible");
    check(banner_screen.cursor_y() == 1, "cursor row remains aligned with the banner");

    screen_buffer history_prompt{corehost::interop::to_cell_extent(20, 10), 100};
    (void)history_prompt.write_scalar(0, 0, u'H', style0);
    history_prompt.scroll_up(1);
    check(history_prompt.history_size() == 1, "history prompt setup has one history row");
    for (std::size_t x = 0; x < prompt.size(); ++x)
    {
        (void)history_prompt.write_scalar(x, 0, prompt[x], style0);
    }
    history_prompt.set_cursor_position(prompt.size(), 0);
    history_prompt.resize_with_visible_history(corehost::interop::to_cell_extent(20, 5), style0,
                                               corehost::interop::row_window{1, 10});
    check(history_prompt.history_size() == 0, "height shrink trims trailing blanks before repartition");
    check(history_prompt.at(0, 0).primary() == u'H' && history_prompt.at(0, 1).primary() == u'p',
          "history above the prompt becomes visible when content fits the new height");
    check(history_prompt.cursor_y() == 1, "cursor follows the prompt row after repartition");

    screen_buffer full_screen{corehost::interop::to_cell_extent(4, 4), 10};
    for (std::size_t y = 0; y < 4; ++y)
    {
        (void)full_screen.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }
    full_screen.set_cursor_position(0, 3);
    full_screen.resize_with_visible_history(corehost::interop::to_cell_extent(4, 2), style0,
                                            corehost::interop::row_window{0, 4});
    check(full_screen.history_size() == 2, "full-height shrink moves top rows into history");
    check(full_screen.at(0, 0).primary() == u'C' && full_screen.at(0, 1).primary() == u'D',
          "full-height shrink keeps the bottom rows visible");
    check(full_screen.cursor_y() == 1, "full-height shrink keeps the cursor on its content row");
}

void test_lazy_history_cross_boundary()
{
    screen_buffer screen{corehost::interop::to_cell_extent(4, 2), 10};
    for (std::size_t x = 0; x < 4; ++x)
    {
        (void)screen.write_scalar(x, 0, static_cast<char16_t>(u'A' + x), style0);
        (void)screen.write_scalar(x, 1, static_cast<char16_t>(u'E' + x), style0);
    }
    screen.add_flags(0, line_flag::wrap);
    screen.scroll_up(1);
    screen.add_flags(0, line_flag::wrapped);
    for (std::size_t x = 0; x < 4; ++x)
    {
        (void)screen.write_scalar(x, 1, static_cast<char16_t>(u'I' + x), style0);
    }
    screen.set_history_lock_top(1);
    screen.resize_with_visible_history(corehost::interop::to_cell_extent(8, 2), style0,
                                       corehost::interop::row_window{0, 2});
    check(screen.history_size() == 0, "cross-boundary group can be absorbed into M");
    check(screen.history_lock_top() == 0, "cross-boundary H count change clears F");
    check(!screen.history_has_stale_rows(), "empty history has no stale rows");
    check(screen.at(0, 0).primary() == u'A' && screen.at(7, 0).primary() == u'H',
          "cross-boundary wrapped group is rebuilt");
    check(screen.at(0, 1).primary() == u'I' && screen.at(3, 1).primary() == u'L',
          "following active group remains after the wrapped group");
}

void test_history_lock_state()
{
    screen_buffer screen{corehost::interop::to_cell_extent(4, 4), 10};
    check(screen.history_lock_top() == 0, "F starts unlocked");
    for (std::size_t y = 0; y < 4; ++y)
    {
        (void)screen.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }

    const auto generation_before = screen.history_layout_generation();
    const auto reflow_before = screen.history_reflow_generation();
    screen.resize(corehost::interop::to_cell_extent(4, 2), style0);
    check(screen.history_size() == 2, "resize moves two rows into history");
    check(!screen.history_has_stale_rows(), "full resize leaves history current");
    check(screen.history_layout_generation() > generation_before, "resize advances layout generation");
    check(screen.history_reflow_generation() > reflow_before, "resize advances history reflow generation");

    screen.set_history_lock_top(1);
    check(screen.history_lock_active() && screen.history_lock_top() == 1, "F stores top+1");
    screen.resize(corehost::interop::to_cell_extent(4, 2), style0);
    check(screen.history_lock_top() == 1, "F survives resize with unchanged history row count");
    screen.ensure_history_layout();
    check(screen.history_lock_top() == 1, "current history ensure is a no-op");

    screen.resize(corehost::interop::to_cell_extent(4, 4), style0);
    check(screen.history_size() == 0, "growing height empties history");
    check(screen.history_lock_top() == 0, "H row-count change clears F");

    screen_buffer append_screen{corehost::interop::to_cell_extent(4, 2), 10};
    (void)append_screen.write_scalar(0, 0, u'A', style0);
    const auto append_generation = append_screen.history_layout_generation();
    const auto append_reflow_generation = append_screen.history_reflow_generation();
    append_screen.scroll_up(1);
    check(append_screen.history_size() == 1, "scroll creates history");
    const auto first_append_revision = append_screen.copy_history_row(0).revision;
    check(append_screen.history_layout_generation() == append_generation,
          "bottom history append does not advance layout generation");
    check(!append_screen.history_has_stale_rows(), "bottom history append keeps current rows");
    append_screen.set_history_lock_top(1);
    append_screen.scroll_up(1);
    check(append_screen.history_size() == 2, "scroll appends at history bottom");
    check(append_screen.copy_history_row(0).revision == first_append_revision &&
              append_screen.copy_history_row(1).revision > first_append_revision,
          "history rows receive monotonic revisions on insertion");
    check(append_screen.history_layout_generation() == append_generation,
          "second bottom history append does not advance layout generation");
    check(append_screen.history_reflow_generation() == append_reflow_generation,
          "bottom history append does not advance reflow generation");
    check(append_screen.history_lock_top() == 1, "bottom history append preserves F");
    check(!append_screen.history_has_stale_rows(), "appending current rows keeps cached stale false");

    append_screen.set_history_limit(1);
    check(append_screen.history_size() == 1, "history limit trims top rows");
    check(append_screen.history_layout_generation() > append_generation, "history trim advances layout generation");
    check(append_screen.history_reflow_generation() == append_reflow_generation,
          "history trim does not advance reflow generation");
    check(append_screen.history_lock_top() == 1, "history trim preserves F while it remains in H");

    append_screen.set_history_lock_top(1);
    append_screen.clear_history();
    check(append_screen.history_lock_top() == 0, "clear history clears F");
    check(append_screen.history_reflow_generation() > append_reflow_generation,
          "clear history advances reflow generation");
    check(!append_screen.history_has_stale_rows(), "clear history clears stale flag");

    screen_buffer clamp_screen{corehost::interop::to_cell_extent(4, 2), 10};
    (void)clamp_screen.write_scalar(0, 0, u'A', style0);
    clamp_screen.scroll_up(1);
    clamp_screen.scroll_up(1);
    check(clamp_screen.history_size() == 2, "trim clamp setup has two history rows");
    clamp_screen.set_history_lock_top(2);
    clamp_screen.set_history_limit(1);
    check(clamp_screen.history_size() == 1, "history limit trims H below F");
    check(clamp_screen.history_lock_top() == 1, "trim clamps F to the new last history row");
    clamp_screen.set_history_limit(0);
    check(clamp_screen.history_size() == 0, "zero history limit trims remaining H");
    check(clamp_screen.history_lock_top() == 0, "empty history clears F");
    check(!clamp_screen.history_has_stale_rows(), "empty history cannot hold stale rows");

    screen_buffer output_trim{corehost::interop::to_cell_extent(4, 2), 2};
    (void)output_trim.write_scalar(0, 0, u'A', style0);
    output_trim.scroll_up(1);
    output_trim.scroll_up(1);
    check(output_trim.history_size() == 2, "output trim setup reaches the history limit");
    output_trim.set_history_lock_top(2);
    output_trim.scroll_up(1);
    check(output_trim.history_size() == 2, "output trim keeps history at its limit");
    check(output_trim.history_lock_top() == 2, "output trim preserves F while H remains long enough");
}

void test_screen_buffer()
{
    screen_buffer screen{corehost::interop::cell_extent{4, 3}, 2};
    check(screen.width() == 4, "screen width");
    check(screen.height() == 3, "screen height");
    check(!screen.alternate_active(), "main active");

    (void)screen.write_scalar(0, 0, u'A', style0);
    check(screen.at(0, 0).primary() == u'A', "scalar write");
    check(screen.at(0, 0).style() == style0, "scalar style");
    check(screen.write_codepoint(2, 0, U'\U0001F600', style1), "codepoint write");
    std::u16string read_text;
    screen.glyph_at_into(2, 0, read_text);
    check(read_text == u"\xD83D\xDE00", "codepoint glyph");
    check(screen.codepoint_at(2, 0) == U'\U0001F600', "codepoint decode");
    screen.line_text_into(0, read_text);
    check(read_text.find(u"\xD83D\xDE00") != std::u16string::npos, "line text codepoint");
    check(screen.write_legacy_scalar(0, 2, u'Q', 0x1F), "legacy scalar");
    check(screen.legacy_at(0, 2).attributes == 0x1F, "legacy attributes");
    const auto legacy_color_style = screen.styles().at(screen.style_for_attributes(0x1C));
    check(legacy_color_style.foreground.kind == color_kind::indexed && legacy_color_style.foreground.value == 9,
          "legacy foreground color");
    check(legacy_color_style.background.kind == color_kind::indexed && legacy_color_style.background.value == 4,
          "legacy background color");
    const auto default_style = screen.styles().at(screen.style_for_attributes(0x07));
    check(default_style.foreground.kind == color_kind::default_color &&
              default_style.background.kind == color_kind::default_color,
          "legacy default attributes use terminal defaults");
    const auto red_foreground_style = screen.styles().at(screen.style_for_attributes(0x0C));
    check(red_foreground_style.foreground.kind == color_kind::indexed && red_foreground_style.foreground.value == 9 &&
              red_foreground_style.background.kind == color_kind::default_color,
          "legacy red foreground keeps default background");
    check(screen.row_damaged(0), "scalar damage");
    screen.clear_damage();
    check(!screen.row_damaged(0), "damage cleared");

    const std::vector<char16_t> cluster{0xD83D, 0xDE00};
    check(screen.write_cluster(1, 0, cluster, style1), "cluster write");
    const auto cluster_cell = screen.at(1, 0);
    check(cluster_cell.has_cluster(), "cluster cell type");
    check(cluster_cell.primary() == u'\uFFFD', "cluster primary");
    check(cluster_cell.style() == style1, "cluster style");
    const auto cluster_view = screen.cluster_of(0, cluster_cell);
    check(cluster_view.size() == 2, "cluster view size");
    check(cluster_view[0] == 0xD83D && cluster_view[1] == 0xDE00, "cluster data");
    screen.copy_rect(corehost::interop::make_cell_rect(1, 0, 1, 1), corehost::interop::cell_rect{}, false, coord{1, 1});
    const auto copied_cluster = screen.cluster_of(1, screen.at(1, 1));
    check(copied_cluster.size() == 2 && copied_cluster[0] == 0xD83D, "cross-row cluster remap");

    // 原地整理后已写入的 cluster 必须保持完整。
    screen.compact_row_graphemes(0);
    const auto compacted_cluster = screen.cluster_of(0, screen.at(1, 0));
    check(compacted_cluster.size() == 2 && compacted_cluster[0] == 0xD83D, "cluster survives compaction");

    check(screen.write_scalar(2, 1, u'\u4E2D', style0, cell_width::wide), "wide write");
    check(screen.at(2, 1).is_wide(), "wide head");
    check(screen.at(3, 1).is_continuation(), "wide tail");
    check(!screen.write_scalar(3, 1, u'X', style0, cell_width::wide), "wide write without room");
    check(screen.row(1).used_columns == 4, "wide write marks used columns");

    const cell wide = cell::scalar(u'Y', style0, cell_width::wide);
    screen.write_cell(0, 1, wide);
    check(screen.at(1, 1).is_continuation(), "direct wide tail");
    (void)screen.write_scalar(0, 1, u'Z', style0);
    check(screen.at(0, 1).primary() == u'Z', "overwrite wide head");
    check(screen.at(1, 1).is_blank(), "overwrite wide clears tail");

    screen.fill_rect(corehost::interop::make_cell_rect(0, 2, 4, 1), cell::blank(style3));
    check(screen.at(0, 2).style() == style3, "fill corehost::interop::cell_rect");

    screen.clear_damage();
    screen.scroll_up(1);
    check(screen.history_size() == 1, "scroll records history");
    check(screen.history_line(0).size() == 4, "history line width");
    check(screen.at(0, 0).primary() == u'Z', "scroll moves row 1 to row 0");
    check(screen.history_line(0)[0].primary() == u'A', "scroll history keeps old row 0");
    check(screen.at(0, 2).is_blank(), "scroll bottom line");
    check(screen.has_pending_scroll(), "scroll pending");
    check(screen.take_scroll_up() == 1, "scroll count");
    screen.scroll_up(1);
    screen.clear_damage();
    check(!screen.has_pending_scroll(), "clear damage consumes scroll");

    screen.clear_damage();
    (void)screen.write_scalar(0, 0, u'M', style0);
    screen.set_alternate(true);
    check(screen.alternate_active(), "alternate active");
    check(screen.at(0, 0).is_blank(), "alternate starts blank");
    (void)screen.write_scalar(0, 0, u'Z', style0);
    check(screen.at(0, 0).primary() == u'Z', "alternate write");
    screen.set_alternate(false);
    check(screen.at(0, 0).primary() == u'M', "main preserved after alt");

    screen.resize(corehost::interop::to_cell_extent(6, 2));
    check(screen.width() == 6 && screen.height() == 2, "resize dimensions");
    check(screen.at(0, 0).primary() == u'Z', "resize keeps viewport bottom");
    check(screen.at(0, 1).primary() == u'M', "resize keeps newest line");
    check(screen.at(5, 0).is_blank(), "resize new cells are blank");
    check(screen.history_size() == 1, "resize retains history");
    check(screen.row_damaged(0), "resize marks damage");

    {
        screen_buffer wrapped{corehost::interop::cell_extent{4, 2}};
        wrapped.set_cursor_position(0, 0);
        (void)wrapped.write_grapheme_text_row(u"ABCDEF", {}, false, style0);
        check(wrapped.has_flag(1, line_flag::wrapped), "writer marks wrapped row");
        wrapped.set_cursor_position(0, 0);
        wrapped.resize(corehost::interop::to_cell_extent(3, 2));
        check(wrapped.at(0, 0).primary() == u'A' && wrapped.at(2, 0).primary() == u'C', "reflow first wrapped row");
        check(wrapped.at(0, 1).primary() == u'D' && wrapped.at(2, 1).primary() == u'F', "reflow second wrapped row");
    }

    {
        screen_buffer anchored{corehost::interop::cell_extent{4, 4}};
        for (std::size_t y = 0; y < 4; ++y)
        {
            (void)anchored.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
        }
        anchored.resize(corehost::interop::to_cell_extent(4, 2), style0);
        check(anchored.at(0, 0).primary() == u'C' && anchored.at(0, 1).primary() == u'D',
              "resize shrink anchors bottom");
        anchored.resize(corehost::interop::to_cell_extent(4, 4), style0);
        check(anchored.at(0, 2).primary() == u'C' && anchored.at(0, 3).primary() == u'D', "resize grow anchors bottom");
    }

    {
        screen_buffer blank_line{corehost::interop::cell_extent{10, 4}};
        (void)blank_line.write_scalar(0, 0, u'A', style0);
        (void)blank_line.write_scalar(0, 2, u'C', style0);
        blank_line.set_cursor_position(1, 2);
        blank_line.resize(corehost::interop::to_cell_extent(8, 4));
        check(blank_line.at(0, 1).is_blank(), "resize preserves blank line");
        check(blank_line.at(0, 2).primary() == u'C', "resize preserves content after blank line");
    }

    {
        screen_buffer wrapped_wide{corehost::interop::cell_extent{6, 2}};
        (void)wrapped_wide.write_scalar(0, 0, u'\u4E2D', style0, cell_width::wide);
        (void)wrapped_wide.write_scalar(0, 1, u'\u6587', style0, cell_width::wide);
        wrapped_wide.add_flags(1, line_flag::wrapped);
        wrapped_wide.resize(corehost::interop::to_cell_extent(10, 2), style0);
        check(wrapped_wide.at(0, 0).primary() == u'\u4E2D', "wide reflow keeps first character");
        check(wrapped_wide.at(1, 0).is_continuation(), "wide reflow keeps first tail");
        check(wrapped_wide.at(2, 0).primary() == u'\u6587', "wide reflow removes source row padding");
    }
    {
        screen_buffer protected_wide{corehost::interop::cell_extent{4, 1}};
        (void)protected_wide.write_scalar(0, 0, u'\u4E2D', style0, cell_width::wide, no_cell_hyperlink,
                                          cell_flags::protected_cell);
        protected_wide.resize(corehost::interop::to_cell_extent(2, 1), style0);
        protected_wide.fill_rect_unprotected(corehost::interop::make_cell_rect(0, 0, 2, 1), cell::blank(style0));
        check(protected_wide.at(0, 0).primary() == u'\u4E2D' && protected_wide.at(0, 0).is_wide(),
              "reflow keeps protected wide head");
        check(protected_wide.at(1, 0).is_continuation() &&
                  cell_flags_ops::is_protected(protected_wide.at(1, 0).flags()),
              "reflow keeps protected wide tail");
    }

    screen.clear(style4);
    check(screen.at(0, 0).style() == style4, "clear style");
    check(screen.at(5, 1).style() == style4, "clear all cells");
}

int main()
{
    test_cell();
    test_grapheme_store();
    test_styles_and_hyperlinks();
    test_line_flags_and_images();
    test_console_state();
    test_reflow_scroll_wrap();
    test_partial_reflow_visible_anchor();
    test_lazy_history_resize();
    test_lazy_history_tail_and_height();
    test_height_shrink_keeps_cursor_row();
    test_lazy_history_cross_boundary();
    test_history_lock_state();
    test_screen_buffer();
    std::cout << "libscreen tests passed\n";
    return 0;
}
