#include "console_state.hpp"
#include "geometry.hpp"
#include "legacy_projection.hpp"
#include "screen_buffer.hpp"
#include "text_writer.hpp"
#include "win32_types.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

constexpr corehost::screen::cell_style style0{0};
constexpr corehost::screen::cell_style style1{1};

int failures = 0;

void check(bool value, const char *message)
{
    if (!value)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

void test_interop_abi()
{
    using namespace corehost::interop::win32;
    static_assert(sizeof(coord) == 4);
    static_assert(sizeof(small_rect) == 8);
    static_assert(sizeof(char_info) == 4);
    static_assert(sizeof(console_screen_buffer_info) == 22);
    static_assert(sizeof(console_cursor_info) == 8);
    static_assert(sizeof(console_selection_info) == 12);
    static_assert(sizeof(console_font_infoex) == 84);

    const char_info value{u'A', default_attributes};
    check(value.char_data.unicode_char == u'A', "char_info unicode");
    check(value.attributes == 0x07, "char_info attributes");
}

void test_geometry()
{
    using namespace corehost::screen;
    using namespace corehost;

    viewport view(interop::cell_extent{20, 10});
    check(view.size() == interop::cell_extent{20, 10}, "initial viewport size");
    check(view.set_rect(corehost::interop::cell_rect{2, 1, 8, 5}, interop::cell_extent{20, 10}), "set viewport");
    check(view.origin() == coord{2, 1}, "viewport origin");
    check(view.size() == interop::cell_extent{8, 5}, "viewport size");
    check(view.contains(coord{2, 1}) && view.contains(coord{9, 5}), "viewport contains");
    check(!view.contains(coord{10, 5}), "viewport excludes");
    check(view.relative(coord{3, 2}) == coord{1, 1}, "viewport relative");
    check(view.absolute(coord{1, 1}) == coord{3, 2}, "viewport absolute");

    check(view.snap_to_cursor(coord{19, 9}, interop::cell_extent{20, 10}), "snap viewport");
    check(view.bounds().x == 12 && view.bounds().y == 5 && view.bounds().width == 8 && view.bounds().height == 5,
          "snap bounds");

    const auto win32_value = to_win32(coord{4, 5});
    check(win32_value.x == 4 && win32_value.y == 5, "to win32 coord");
    check(from_win32(win32_value) == coord{4, 5}, "from win32 coord");

    corehost::interop::win32::small_rect abi_rect{1, 2, 3, 4};
    const auto generic = from_win32(abi_rect);
    check(generic.x == 1 && generic.height == 3, "from win32 rect");
    check(to_win32(generic).right == 3, "to win32 rect");
}

void test_screen_viewport()
{
    using namespace corehost::screen;

    screen_buffer buffer{corehost::interop::cell_extent{10, 5}};
    check(buffer.buffer_size() == corehost::interop::cell_extent{10, 5}, "buffer size");
    check(buffer.viewport_size() == corehost::interop::cell_extent{10, 5}, "default viewport");
    buffer.set_viewport(corehost::interop::cell_rect{2, 1, 6, 3});
    check(buffer.viewport_origin() == coord{2, 1}, "screen viewport origin");
    check(buffer.viewport_size() == corehost::interop::cell_extent{6, 3}, "screen viewport size");
    check(buffer.snap_viewport_to_cursor(coord{9, 4}), "screen snap");

    buffer.resize(corehost::interop::to_cell_extent(8, 4));
    const auto bounds = buffer.view().bounds();
    check(bounds.x < 8 && bounds.y < 4, "resize viewport origin");
    check(bounds.x + bounds.width <= 8 && bounds.y + bounds.height <= 4, "resize viewport bounds");
}

void test_char_info_and_attrs()
{
    using namespace corehost::screen;

    screen_buffer buffer{corehost::interop::cell_extent{8, 3}};
    const std::vector<char_info> input{
        char_info{u'A', 0x1F},
        char_info{u'B', 0x2A},
        char_info{u'C', 0x07},
    };
    check(buffer.write_char_info(corehost::interop::cell_rect{0, 0, 3, 1}, input) == 3, "write char_info count");
    check(buffer.at(0, 0).primary() == u'A', "write char_info char");
    check(buffer.has_damage(), "write marks damage");
    buffer.clear_damage();
    check(!buffer.has_damage(), "clear damage flag");
    check(buffer.attr_at(coord{0, 0}) == 0x1F, "attr_at");
    check(buffer.char_info_at(coord{1, 0}).character == u'B', "char_info_at");

    std::vector<char_info> output(3);
    check(buffer.read_char_info(corehost::interop::cell_rect{0, 0, 3, 1}, output) == 3, "read char_info count");
    check(output[1].character == u'B', "read char_info data");
    check(output[1].attributes == 0x2A, "read char_info attr");

    buffer.fill_attrs(corehost::interop::cell_rect{1, 0, 2, 1}, 0x5A);
    check(buffer.attr_at(coord{1, 0}) == 0x5A, "fill_attrs first");
    check(buffer.attr_at(coord{2, 0}) == 0x5A, "fill_attrs second");
    check(buffer.at(1, 0).primary() == u'B', "fill attrs preserves chars");

    buffer.fill_chars(corehost::interop::cell_rect{1, 0, 2, 1}, u'X');
    check(buffer.at(1, 0).primary() == u'X', "fill chars");
    check(buffer.attr_at(coord{1, 0}) == 0x5A, "fill chars preserves attrs");

    buffer.scroll_region_down(corehost::interop::make_cell_rect(0, 0, 10, 2), 1, cell_style{});
    check(buffer.at(0, 0).text_unit() == u' ', "scroll down blank top");

    const std::vector<std::uint16_t> attrs{0x11, 0x22};
    check(buffer.write_attrs(coord{0, 1}, attrs) == 2, "write attrs");
    check(buffer.attr_at(coord{0, 1}) == 0x11, "write attrs first");
    check(buffer.attr_at(coord{1, 1}) == 0x22, "write attrs second");

    (void)buffer.write_scalar(0, 2, u'Q', style0, cell_width::narrow);
    check(buffer.write_chars(coord{0, 2}, u"RS") == 2, "write chars");
    check(buffer.at(0, 2).primary() == u'R' && buffer.at(1, 2).primary() == u'S', "write chars data");
    check(buffer.write_chars(coord{2, 2}, u"\U0001F600") == 2, "write surrogate chars");
    check(buffer.at(2, 2).is_wide() && buffer.at(3, 2).is_continuation(), "write surrogate cells");

    const std::vector<char_info> wide{
        char_info{u'\u4E2D', corehost::interop::win32::lvb_leading_byte},
        char_info{u' ', corehost::interop::win32::lvb_trailing_byte},
    };
    check(buffer.write_char_info(corehost::interop::cell_rect{4, 0, 2, 1}, wide) == 2, "write wide char_info");
    check(buffer.at(4, 0).is_wide(), "wide head");
    check(buffer.at(5, 0).is_continuation(), "wide tail");

    std::vector<char16_t> chars(4);
    check(buffer.read_chars(coord{0, 2}, chars) >= 2, "read chars");
    check(chars[0] == u'R' && chars[1] == u'S', "read chars data");

    std::vector<corehost::interop::win32::char_info> abi_in(2);
    abi_in[0].char_data.unicode_char = u'K';
    abi_in[0].attributes = 0x3B;
    abi_in[1].char_data.unicode_char = u'L';
    abi_in[1].attributes = 0x3C;
    check(buffer.write_char_info_abi(corehost::interop::cell_rect{6, 1, 2, 1}, abi_in) == 2, "write ABI char_info");
    std::vector<corehost::interop::win32::char_info> abi_out(2);
    check(buffer.read_char_info_abi(corehost::interop::cell_rect{6, 1, 2, 1}, abi_out) == 2, "read ABI char_info");
    check(abi_out[0].char_data.unicode_char == u'K' && abi_out[1].attributes == 0x3C, "ABI char_info data");
}

void test_text_writer()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::cell_extent{10, 3}};
    std::u16string read_text;
    buffer.set_cursor_position(0, 0);
    const auto result = buffer.write_text_row_for(config::text_measurement::console, false, u"AB", {}, style1);
    check(result.consumed == 2 && !result.row_end, "text writer ascii");
    check(buffer.cursor_position() == coord{2, 0}, "text writer cursor");
    buffer.line_text_into(0, read_text);
    check(read_text.starts_with(u"AB"), "text writer text");
    check(read_text.size() == 10 && read_text.find(u'\0') == std::u16string::npos,
          "text writer blank cells use display spaces");
    buffer.glyph_at_into(4, 0, read_text);
    check(read_text == u" ", "blank glyph reads as space");
    check(buffer.codepoint_at(4, 0) == u' ', "blank codepoint reads as space");

    buffer.set_cursor_position(0, 1);
    const auto wide_result = buffer.write_text_row_for(config::text_measurement::console, false, u"\u4E2D", {}, style1);
    check(wide_result.consumed == 1, "text writer wide consumed");
    check(buffer.cursor_position() == coord{2, 1}, "text writer wide cursor");
    check(buffer.at(0, 1).is_wide() && buffer.at(1, 1).is_continuation(), "text writer wide cells");

    screen_buffer bottom_fill{corehost::interop::cell_extent{4, 2}};
    bottom_fill.set_cursor_position(0, 1);
    const auto fill_result =
        bottom_fill.write_text_row_for(config::text_measurement::console, false, u"ABCD", {}, style1);
    check(fill_result.consumed == 4 && fill_result.row_end && !fill_result.needs_scroll, "bottom fill result");
    check(bottom_fill.cursor_position() == coord{3, 1}, "bottom fill keeps cursor valid");

    screen_buffer bottom_overflow{corehost::interop::cell_extent{4, 2}};
    bottom_overflow.set_cursor_position(0, 1);
    const auto overflow_result =
        bottom_overflow.write_text_row_for(config::text_measurement::console, false, u"ABCDE", {}, style1);
    check(overflow_result.consumed == 4 && overflow_result.row_end && overflow_result.needs_scroll,
          "bottom overflow asks for scroll");
    check(bottom_overflow.cursor_position() == coord{0, 1}, "bottom overflow keeps cursor valid");

    screen_buffer bottom_lines{corehost::interop::cell_extent{4, 2}};
    bottom_lines.set_cursor_position(0, 1);
    const auto lines_written =
        bottom_lines.write_text_lines(u"ABCDE", config::text_measurement::console, false, style1, true, 0, 1, true);
    check(lines_written == 5 && bottom_lines.cursor_position() == coord{1, 1},
          "bottom line write scrolls and advances");

    coord glyph_cursor{0, 2};
    check(buffer.write_glyph(glyph_cursor, u"e\u0301", 1, style1), "write glyph cluster");
    buffer.glyph_at_into(0, 2, read_text);
    check(read_text == u"e\u0301", "glyph cluster data");
    check(glyph_width<config::text_measurement::console>(u"e\u0301") == 1, "cluster width");

    screen_buffer glyph_buffer{corehost::interop::cell_extent{4, 2}};
    check(glyph_buffer.write_glyph(coord{0, 0}, u'X', 1, style1), "write scalar glyph");
    check(glyph_buffer.at(0, 0).is_scalar() && glyph_buffer.at(0, 0).primary() == u'X',
          "scalar glyph writes a scalar cell");
    check(glyph_buffer.write_glyph(coord{1, 0}, u"A", 1, style1), "write single-unit cluster");
    check(glyph_buffer.at(1, 0).has_cluster() && glyph_buffer.at(1, 0).primary() == u'\uFFFD',
          "text overload always writes a cluster");

    screen_buffer grapheme_buffer{corehost::interop::cell_extent{10, 2}};
    grapheme_buffer.set_cursor_position(0, 0);
    const auto grapheme_result =
        grapheme_buffer.write_text_row_for(config::text_measurement::graphemes, false, u"e\u0301", {}, style1, true);
    check(grapheme_result.consumed == 2, "grapheme writer consumed");
    check(grapheme_buffer.cursor_x() == 1, "grapheme writer cursor");
    grapheme_buffer.glyph_at_into(0, 0, read_text);
    check(read_text == u"e\u0301", "grapheme writer cluster");

    check(codepoint_width<config::text_measurement::console>(U'\u0301') == 0, "combining width");
    check(codepoint_width<config::text_measurement::console>(U'\u4E2D') == 2, "wide width");
    check(codepoint_width<config::text_measurement::console>(U'A') == 1, "ascii width");

    static_assert(static_cast<int>(config::text_measurement::console) == 0);
    static_assert(static_cast<int>(config::text_measurement::graphemes) == 1);
    static_assert(static_cast<int>(config::text_measurement::wcswidth) == 2);
    check(codepoint_width<config::text_measurement::wcswidth>(U'\u4E2D') == 2, "wcswidth wide");
    check(char_width_for_mode<config::text_measurement::console>(U'\u4E2D') == 2, "console char width");
    check(text_width<config::text_measurement::console>(u"\u4E2D"
                                                        "A") == 3,
          "console text width");
    check(text_width<config::text_measurement::wcswidth>(u"\u4E2D"
                                                         "A") == 3,
          "wcswidth text width");
    int clusters = 0;
    int cluster_widths = 0;
    for (const auto cluster : grapheme_range<config::text_measurement::graphemes>{u"e\u0301"
                                                                                  u"A"})
    {
        ++clusters;
        cluster_widths += cluster.width;
        check(!cluster.text.empty(), "grapheme iterator span");
        if (cluster.text.size() == 1)
        {
            check(cluster.has_primary() && cluster.primary() == cluster.text[0], "grapheme scalar primary");
        }
        else
        {
            check(!cluster.has_primary(), "grapheme cluster has no primary");
        }
    }
    check(clusters == 2 && cluster_widths == 2, "grapheme iterator output");

    int console_cluster_width = 0;
    for (const auto cluster : grapheme_range<config::text_measurement::console>{u"A\u4E2D"})
    {
        console_cluster_width += cluster.width;
    }
    check(console_cluster_width == 3, "console grapheme width mode");

    check(text_width<config::text_measurement::graphemes>(u"A\u0301") == 1, "grapheme combining width");
    check(text_width<config::text_measurement::graphemes>(u"\u2764\uFE0F") == 2, "grapheme emoji width");
    check(grapheme_glyph_width(u"\u0915\u093E", false) == 2, "grapheme indic spacing mark width");
    check(grapheme_glyph_width(u"e\u0301", true) == 2, "grapheme ambiguous combining width");
    check(grapheme_glyph_width(u"\u03B1", true) == 2, "grapheme ambiguous base width");

    const std::u16string tamil_text = u"\u0BAE\u0BC6\u0BA9\u0BC1 Cor";
    int tamil_cluster_widths = 0;
    int tamil_clusters = 0;
    for (const auto cluster : grapheme_range<config::text_measurement::graphemes>{std::u16string_view{tamil_text}})
    {
        ++tamil_clusters;
        tamil_cluster_widths += cluster.width;
    }
    check(tamil_clusters == 6 && tamil_cluster_widths == 8, "tamil grapheme cluster widths");
    check(grapheme_glyph_width(tamil_text, false) == 8, "tamil grapheme glyph width");
    check(grapheme_glyph_width(tamil_text, true) == 8, "tamil grapheme ambiguous glyph width");
    check(grapheme_text_width(tamil_text, false) == 8, "tamil grapheme text width");
    check(text_width_for(config::text_measurement::graphemes, tamil_text, true) == 8, "tamil runtime grapheme width");

    screen_buffer tamil_buffer{corehost::interop::cell_extent{12, 2}};
    tamil_buffer.set_cursor_position(0, 0);
    const auto tamil_result =
        tamil_buffer.write_text_row_for(config::text_measurement::graphemes, false, tamil_text, {}, style1, true);
    check(tamil_result.consumed == tamil_text.size() && tamil_buffer.cursor_x() == 8,
          "tamil grapheme writer reserves two cells per cluster");
    tamil_buffer.glyph_at_into(0, 0, read_text);
    check(read_text == u"\u0BAE\u0BC6", "tamil first grapheme cell content");
    check(tamil_buffer.at(0, 0).is_wide() && tamil_buffer.at(1, 0).is_continuation(),
          "tamil wide grapheme cell geometry");
    tamil_buffer.glyph_at_into(2, 0, read_text);
    check(read_text == u"\u0BA9\u0BC1", "tamil second grapheme cell content");

    check(console_text_width(u"\u4E2D"
                             "A") == 3,
          "console concrete width");
    const std::u16string console_string = u"\u4E2D"
                                          "A";
    check(console_text_width(console_string) == 3, "console string width");
    check(grapheme_text_width(u"e\u0301"
                              "A",
                              false) == 2,
          "grapheme concrete width");
    check(wcswidth_text_width(u"e\u0301"
                              "A",
                              false) == 2,
          "wcswidth concrete width");
    check(console_glyph_width(u"e\u0301") == 1, "console concrete glyph");
    check(grapheme_glyph_width(u"e\u0301", false) == 1, "grapheme concrete glyph");
    check(wcswidth_glyph_width(u"e\u0301", false) == 1, "wcswidth concrete glyph");
    check(text_width_for(config::text_measurement::graphemes, u"e\u0301", false) == 1, "runtime grapheme measurement");
    check(text_width_for(config::text_measurement::wcswidth, u"\u4E2D", false) == 2, "runtime wcswidth measurement");
    check(codepoint_width_for(config::text_measurement::console, U'\u0301') == 0, "runtime console codepoint width");

    constexpr char16_t family_emoji[] = u"\U0001F468\u200D\U0001F469\u200D\U0001F467";
    screen_buffer console_cluster_buffer{corehost::interop::cell_extent{10, 1}};
    console_cluster_buffer.set_cursor_position(0, 0);
    const auto console_cluster_result = console_cluster_buffer.write_console_text_row(family_emoji, {}, style1, true);
    check(console_cluster_result.consumed == std::size(family_emoji) - 1, "console cluster consumed");
    check(console_cluster_buffer.cursor_x() ==
              console_text_width(std::u16string_view{family_emoji, std::size(family_emoji) - 1}),
          "console cluster width consistency");

    screen_buffer runtime_buffer{corehost::interop::cell_extent{8, 2}};
    runtime_buffer.set_cursor_position(0, 0);
    const auto runtime_result =
        runtime_buffer.write_text_row_for(config::text_measurement::graphemes, false, u"e\u0301", {}, style1, true);
    check(runtime_result.consumed == 2 && runtime_buffer.cursor_x() == 1, "runtime grapheme writer");
    runtime_buffer.glyph_at_into(0, 0, read_text);
    check(read_text == u"e\u0301", "runtime grapheme cluster");

    runtime_buffer.set_cursor_position(0, 0);
    const auto wide_runtime_result =
        runtime_buffer.write_text_row_for(config::text_measurement::wcswidth, false, u"\u4E2D", {}, style1, true);
    check(wide_runtime_result.consumed == 1 && runtime_buffer.cursor_x() == 2, "runtime wcswidth writer");
}

void test_copy_scroll()
{
    using namespace corehost::screen;

    screen_buffer buffer{corehost::interop::cell_extent{6, 4}};
    (void)buffer.write_scalar(0, 0, u'A', style0);
    (void)buffer.write_scalar(1, 0, u'B', style0);
    buffer.copy_rect(corehost::interop::make_cell_rect(0, 0, 2, 1), corehost::interop::make_cell_rect(0, 0, 6, 4), true,
                     coord{0, 1});
    check(buffer.at(0, 1).primary() == u'A' && buffer.at(1, 1).primary() == u'B', "copy rect");

    buffer.scroll_rect(corehost::interop::make_cell_rect(0, 1, 2, 1), corehost::interop::make_cell_rect(0, 1, 2, 2),
                       true, coord{0, 2}, u'.', 0x07);
    check(buffer.at(0, 2).primary() == u'A' && buffer.at(1, 2).primary() == u'B', "scroll destination");
    check(buffer.at(0, 1).primary() == u'.', "scroll fill source");
}

void test_console_selection()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::cell_extent{8, 3}};
    (void)buffer.write_scalar(0, 0, u'A', style0);
    (void)buffer.write_scalar(1, 0, u'B', style0);
    (void)buffer.write_scalar(0, 1, u'C', style0);
    (void)buffer.write_scalar(1, 1, u'D', style0);

    corehost::console::console_state state(8, 3);
    std::u16string selected;
    state.set_selection(0, 0, 1, 1, buffer.width(), buffer.height());
    state.selected_text_into(buffer, selected);
    check(selected == u"AB\nCD", "block selection copy");
    state.set_selection(1, 1, 0, 1, buffer.width(), buffer.height(), corehost::console::selection_mode::line);
    state.selected_text_into(buffer, selected);
    check(selected == u"CD", "line selection copy");
    check(state.is_selected(7, 1), "line selection contains full row");

    state.input_mode = (corehost::interop::win32::enable_processed_input | corehost::interop::win32::enable_line_input |
                        corehost::interop::win32::enable_echo_input);
    state.output_mode =
        corehost::interop::win32::enable_processed_output | corehost::interop::win32::enable_wrap_at_eol_output;
    state.title = u"corehost";
    state.colors.indexed[1] = 0x123456;
    check(state.input_mode ==
                  (corehost::interop::win32::enable_processed_input | corehost::interop::win32::enable_line_input |
                   corehost::interop::win32::enable_echo_input) &&
              state.title == u"corehost",
          "console state fields");

    buffer.set_cursor_position(std::size_t{2}, std::size_t{1});
    state.save_cursor(buffer);
    buffer.set_cursor_position(std::size_t{0}, std::size_t{0});
    check(state.restore_cursor(buffer), "restore cursor");
    check(buffer.cursor_x() == 2 && buffer.cursor_y() == 1, "restored cursor position");
    buffer.set_cursor_position(std::size_t{3}, std::size_t{2});
    state.save_alt_cursor(buffer);
    buffer.set_cursor_position(std::size_t{0}, std::size_t{0});
    check(state.restore_alt_cursor(buffer), "restore alt cursor");
    check(buffer.cursor_x() == 3 && buffer.cursor_y() == 2, "restored alt cursor position");
}

void test_alt_history()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::cell_extent{4, 2}, 2};
    (void)buffer.write_scalar(0, 0, u'M', style0);
    buffer.set_alternate(true);
    check(buffer.alternate_active(), "alternate active");
    check(buffer.at(0, 0).is_blank(), "alternate starts blank");
    (void)buffer.write_scalar(0, 0, u'A', style0);
    buffer.set_alternate(false);
    check(buffer.at(0, 0).primary() == u'M', "main preserved");

    buffer.set_flags(0, line_flag_ops::raw(line_flag::prompt_end));
    buffer.scroll_up(1);
    check(buffer.history_size() == 1, "history size");
    check(buffer.history_flags(0) == line_flag_ops::raw(line_flag::prompt_end), "history flags");
}

void test_alt_resize_crops()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::cell_extent{4, 2}};
    buffer.set_alternate(true);
    (void)buffer.write_scalar(0, 0, u'A', style0);
    (void)buffer.write_scalar(1, 0, u'B', style0);
    (void)buffer.write_scalar(0, 1, u'C', style0);
    (void)buffer.write_scalar(1, 1, u'D', style0);
    buffer.set_cursor_position(1, 1);
    buffer.resize(corehost::interop::to_cell_extent(6, 4));
    check(buffer.alternate_active(), "resize keeps alternate active");
    check(buffer.width() == 6 && buffer.height() == 4, "resize alt dimensions");
    check(buffer.at(0, 2).primary() == u'A' && buffer.at(1, 2).primary() == u'B',
          "alt height growth adds blank rows at top");
    check(buffer.at(0, 3).primary() == u'C' && buffer.at(1, 3).primary() == u'D',
          "alt height growth keeps content bottom-anchored");
    check(buffer.at(0, 0).is_blank() && buffer.at(2, 2).is_blank(), "alt width growth adds blank columns at right");
    check(buffer.cursor_x() == 1 && buffer.cursor_y() == 3, "alt cursor follows bottom-left resize");

    buffer.resize(corehost::interop::to_cell_extent(2, 2));
    check(buffer.at(0, 0).primary() == u'A' && buffer.at(1, 0).primary() == u'B',
          "alt height shrink keeps bottom rows");
    check(buffer.at(0, 1).primary() == u'C' && buffer.at(1, 1).primary() == u'D',
          "alt width shrink keeps left columns");
    check(buffer.width() == 2 && buffer.height() == 2, "alt shrink dimensions");
    check(buffer.cursor_x() == 1 && buffer.cursor_y() == 1, "alt cursor follows bottom-left shrink");
    buffer.resize(corehost::interop::to_cell_extent(4, 3));
    check(buffer.at(0, 1).primary() == u'A' && buffer.at(1, 1).primary() == u'B',
          "alt re-growth shifts content down again");
    check(buffer.at(0, 2).primary() == u'C' && buffer.at(1, 2).primary() == u'D', "alt re-growth keeps bottom rows");
    check(buffer.at(0, 0).is_blank() && buffer.at(2, 1).is_blank(), "alt re-growth pads top and right");

    buffer.set_alternate(false);
    check(buffer.width() == 4 && buffer.height() == 3, "deferred main resize applies on switch-back");
    buffer.set_alternate(true);
    check(buffer.at(0, 0).is_blank(), "re-enter starts blank");

    buffer.set_alternate(false);
    check(buffer.history_lock_top() == 0, "switch to main resets F");
    buffer.set_history_lock_top(1);
    buffer.set_alternate(true);
    buffer.set_alternate(false);
    check(buffer.history_lock_top() == 0, "every switch to main resets F");
}

void test_alt_resize_defers_main()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::to_cell_extent(4, 4), 10};
    for (std::size_t y = 0; y < 4; ++y)
    {
        (void)buffer.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }
    buffer.resize(corehost::interop::to_cell_extent(4, 2), style0);
    check(buffer.history_size() == 2, "deferred setup has history");
    buffer.set_history_lock_top(1);
    buffer.set_alternate(true);
    buffer.resize_with_visible_history(corehost::interop::to_cell_extent(6, 2), style0,
                                       corehost::interop::row_window{0, 2});
    check(buffer.alternate_active() && buffer.width() == 6 && buffer.height() == 2,
          "alternate resize applies immediately");
    check(buffer.history_size() == 2, "alternate resize defers main history");
    buffer.set_alternate(false);
    check(buffer.history_size() == 2 && buffer.history_row_stale(0) && buffer.history_row_stale(1),
          "switch-back keeps hidden history stale");
    check(buffer.history_lock_top() == 0, "switch-back resets F");
    check(buffer.at(0, 0).primary() == u'C' && buffer.at(0, 1).primary() == u'D', "switch-back shows resized M");
}

void test_alt_history_repair_preserves_alt()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::to_cell_extent(4, 4), 10};
    for (std::size_t y = 0; y < 4; ++y)
    {
        (void)buffer.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style0);
    }
    buffer.resize(corehost::interop::to_cell_extent(4, 2), style0);
    buffer.resize_with_visible_history(corehost::interop::to_cell_extent(6, 2), style0,
                                       corehost::interop::row_window{2, 2});
    check(buffer.history_row_stale(0) && buffer.history_row_stale(1), "main setup leaves hidden history stale");
    buffer.set_history_lock_top(1);
    buffer.set_alternate(true);
    buffer.set_cursor_position(1, 1);
    buffer.resize(corehost::interop::to_cell_extent(8, 2), style0);
    buffer.ensure_history_layout();
    check(buffer.alternate_active() && buffer.width() == 8 && buffer.height() == 2,
          "history repair does not replace the visible alternate page");
    check(!buffer.history_row_stale(0) && !buffer.history_row_stale(1),
          "history repair uses main geometry while alternate is visible");
    check(buffer.cursor_x() == 1 && buffer.cursor_y() == 1, "history repair preserves the alternate cursor");
    check(buffer.history_lock_top() == 1, "history repair preserves F when H count is unchanged");
    buffer.set_alternate(false);
    check(buffer.history_lock_top() == 0, "switch-back resets F after deferred resize");
    check(buffer.history_row_stale(0) && buffer.history_row_stale(1),
          "pending main resize remains observable on switch-back");
}

void test_scroll_region_preserves_cell_style()
{
    using namespace corehost::screen;
    using namespace corehost;
    screen_buffer buffer{corehost::interop::cell_extent{8, 4}};
    for (std::size_t y = 0; y < 4; ++y)
    {
        (void)buffer.write_scalar(0, y, static_cast<char16_t>(u'A' + y), style1);
    }
    buffer.scroll_region_up(corehost::interop::make_cell_rect(0, 1, 8, 2), 1, style0);
    check(buffer.at(0, 1).primary() == u'C', "scroll region moves row");
    check(buffer.at(0, 1).style() == style1, "scroll region preserves style");
}

void test_resize_preserves_trailing_spaces()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::cell_extent{4, 1}};
    (void)buffer.write_scalar(0, 0, u'A', style0);
    for (std::size_t x = 1; x < 4; ++x)
    {
        (void)buffer.write_scalar(x, 0, u' ', style0);
    }

    buffer.resize(corehost::interop::to_cell_extent(2, 1));
    check(buffer.history_size() == 1, "resize preserves trailing scalar spaces");
    const auto history = buffer.history_line(0);
    check(history[0].primary() == u'A' && history[1].primary() == u' ', "history row keeps explicit trailing spaces");
    check(buffer.at(0, 0).primary() == u' ' && buffer.at(1, 0).primary() == u' ',
          "wrapped trailing spaces remain visible");
}

void test_wrap_flags()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::cell_extent{4, 2}};
    buffer.set_cursor_position(0, 0);
    (void)buffer.write_text_row_for(config::text_measurement::console, false, u"ABCDE", {}, style0, true);
    check(buffer.has_flag(0, line_flag::wrap), "writer marks wrapped row");
    check(buffer.has_flag(1, line_flag::wrapped), "writer marks continuation row");
}

void test_wide_pair_repair_ranges()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::cell_extent{4, 1}};
    (void)buffer.write_scalar(0, 0, u'\u4E2D', style0, cell_width::wide);
    buffer.fill_rect(corehost::interop::make_cell_rect(1, 0, 1, 1), cell::blank(style0));
    check(buffer.at(0, 0).is_blank(), "fill_rect clears wide head when tail is erased");
    check(buffer.at(1, 0).is_blank(), "fill_rect erases wide tail");

    (void)buffer.write_scalar(0, 0, u'\u4E2D', style0, cell_width::wide);
    buffer.fill_chars(corehost::interop::make_cell_rect(1, 0, 1, 1), u'X');
    check(buffer.at(0, 0).is_blank(), "fill_chars clears wide head when tail is replaced");
    check(buffer.at(1, 0).primary() == u'X', "fill_chars replaces wide tail");

    (void)buffer.write_scalar(0, 0, u'\u4E2D', style0, cell_width::wide);
    check(buffer.write_ascii(0, 0, u"AB", style0, no_cell_hyperlink) == 2, "write_ascii accepts a clipped run");
    check(buffer.at(0, 0).primary() == u'A' && buffer.at(1, 0).primary() == u'B', "write_ascii overwrites a wide pair");
}

void test_clear_resets_row_storage()
{
    using namespace corehost::screen;
    using namespace corehost;

    screen_buffer buffer{corehost::interop::cell_extent{4, 1}};
    const std::vector<char16_t> cluster{0xD83D, 0xDE00};
    check(buffer.write_cluster(0, 0, cluster, style0), "clear setup cluster");
    check(buffer.used_columns(0) != 0, "clear setup marks used columns");
    check(buffer.row_graphemes(0).size() != 0, "clear setup stores grapheme");
    buffer.clear(style0);
    check(buffer.at(0, 0).is_blank(), "clear leaves blank cells");
    check(buffer.used_columns(0) == 0, "clear resets used columns");
    check(buffer.row_graphemes(0).size() == 0, "clear drops row graphemes");
}

int main()
{
    test_interop_abi();
    test_geometry();
    test_screen_viewport();
    test_char_info_and_attrs();
    test_text_writer();
    test_copy_scroll();
    test_console_selection();
    test_alt_history();
    test_alt_resize_crops();
    test_alt_resize_defers_main();
    test_alt_history_repair_preserves_alt();
    test_scroll_region_preserves_cell_style();
    test_resize_preserves_trailing_spaces();
    test_wrap_flags();
    test_wide_pair_repair_ranges();
    test_clear_resets_row_storage();

    if (failures != 0)
    {
        std::fprintf(stderr, "%d failures\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("libscreen feature tests passed\n");
    return EXIT_SUCCESS;
}
