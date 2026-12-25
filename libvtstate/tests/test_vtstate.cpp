#include "apply.hpp"
#include "vtstate.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    namespace vtparser = corehost::vtparser;
    namespace screen = corehost::screen;

    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    screen::screen_buffer buffer{corehost::interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    // The parser returns the ASCII part and the non-ASCII part separately, so
    // feed every message of the run before checking the cells it produced.
    const std::u16string_view text = u"AB\u4E2D";
    std::size_t offset = 0;
    bool saw_text = false;
    while (offset < text.size())
    {
        const auto result = parser.parse(text.substr(offset));
        offset += result.consumed;
        if (result.id != vtparser::vt_message_id::text)
        {
            break;
        }
        saw_text = true;
        applier.apply_text(result.message, buffer, state);
        parser.reset();
    }
    if (!saw_text)
    {
        std::fprintf(stderr, "unexpected parse result\n");
        return EXIT_FAILURE;
    }
    if (buffer.at(0, 0).primary() != u'A' || buffer.at(1, 0).primary() != u'B')
    {
        std::fprintf(stderr, "text cells wrong\n");
        return EXIT_FAILURE;
    }
    if (!buffer.at(2, 0).is_wide() || !buffer.at(3, 0).is_continuation())
    {
        std::fprintf(stderr, "wide cells wrong\n");
        return EXIT_FAILURE;
    }
    if (buffer.cursor_x() != 4 || buffer.cursor_y() != 0)
    {
        std::fprintf(stderr, "cursor wrong\n");
        return EXIT_FAILURE;
    }
    // The ASCII prefix and the CJK tail arrive as two messages; the applier
    // reports the last one, which is the single wide tail unit.
    if (applier.last_consumed() != 1)
    {
        std::fprintf(stderr, "consumed wrong\n");
        return EXIT_FAILURE;
    }
    // DEC special graphics are single-cell even when ambiguous-width
    // characters are configured as wide.
    buffer.clear();
    buffer.set_cursor_position(0, 0);
    state.ambiguous_is_wide = true;
    applier.apply_charset(true, state);
    parser.reset();
    auto result = parser.parse(u"lqkx");
    applier.apply_text(result.message, buffer, state);
    if (buffer.at(0, 0).primary() != u'\u250C' || buffer.at(1, 0).primary() != u'\u2500' ||
        buffer.at(2, 0).primary() != u'\u2510' || buffer.at(3, 0).primary() != u'\u2502')
    {
        std::fprintf(stderr, "line drawing glyphs wrong: %04x %04x %04x %04x\n",
                     static_cast<unsigned>(buffer.at(0, 0).primary()), static_cast<unsigned>(buffer.at(1, 0).primary()),
                     static_cast<unsigned>(buffer.at(2, 0).primary()),
                     static_cast<unsigned>(buffer.at(3, 0).primary()));
        return EXIT_FAILURE;
    }
    if (buffer.at(1, 0).is_continuation() || buffer.at(3, 0).is_continuation() || buffer.cursor_x() != 4)
    {
        std::fprintf(stderr, "line drawing width wrong\n");
        return EXIT_FAILURE;
    }
    applier.apply_charset(false, state);

    parser.reset();
    const auto rendition = parser.parse(u"\x1b#6");
    if (rendition.id != vtparser::vt_message_id::set_line_rendition)
    {
        std::fprintf(stderr, "rendition parse failed\n");
        return EXIT_FAILURE;
    }
    applier.apply_line_rendition(rendition.message, buffer, state);
    if (!buffer.is_double_width(0))
    {
        std::fprintf(stderr, "double width flag missing\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b#5");
    applier.apply_line_rendition(result.message, buffer, state);
    if (buffer.is_double_width(0))
    {
        std::fprintf(stderr, "double width flag not cleared\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[3;5H");
    applier.apply_cursor_position(result.message, buffer, state);
    if (buffer.cursor_x() != 4 || buffer.cursor_y() != 2)
    {
        std::fprintf(stderr, "cursor position failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b]8;id=doc;https://example.test/\x07");
    applier.apply_hyperlink(result.message, buffer, state);
    parser.reset();
    result = parser.parse(u"L");
    applier.apply_text(result.message, buffer, state);
    if (buffer.at(4, 2).hyperlink() == screen::no_cell_hyperlink)
    {
        std::fprintf(stderr, "hyperlink cell missing\n");
        return EXIT_FAILURE;
    }
    if (buffer.hyperlinks().at(buffer.at(4, 2).hyperlink()).uri != u"https://example.test/")
    {
        std::fprintf(stderr, "hyperlink uri wrong\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b]8;;\x07");
    applier.apply_hyperlink(result.message, buffer, state);
    if (state.default_hyperlink != screen::no_cell_hyperlink)
    {
        std::fprintf(stderr, "hyperlink close failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[2K");
    applier.apply_erase_in_line(result.message, buffer, state);
    if (buffer.at(4, 2).text_unit() != u' ')
    {
        std::fprintf(stderr, "erase line failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[2J");
    applier.apply_erase_in_display(result.message, buffer, state);
    if (buffer.at(0, 0).text_unit() != u' ' || buffer.at(4, 2).text_unit() != u' ')
    {
        std::fprintf(stderr, "erase display failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b]133;A\x07");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (!buffer.has_flag(buffer.cursor_y(), screen::line_flag::prompt_end))
    {
        std::fprintf(stderr, "prompt mark failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b]133;B\x07");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (!buffer.has_flag(buffer.cursor_y(), screen::line_flag::command_start))
    {
        std::fprintf(stderr, "command start mark failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b]133;C\x07");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (!buffer.has_flag(buffer.cursor_y(), screen::line_flag::command_executed))
    {
        std::fprintf(stderr, "command executed mark failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b]133;D;7\x07");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (!buffer.has_flag(buffer.cursor_y(), screen::line_flag::command_end) ||
        buffer.command_exit_code(buffer.cursor_y()) != 7)
    {
        std::fprintf(stderr, "command mark failed\n");
        return EXIT_FAILURE;
    }

    corehost::vtstate::state_applier line_applier;
    parser.reset();
    result = parser.parse(u"\n");
    if (result.id != vtparser::vt_message_id::line_feed)
    {
        std::fprintf(stderr, "line feed parse failed\n");
        return EXIT_FAILURE;
    }
    line_applier.apply_line_feed(buffer, state);
    if (buffer.cursor_y() != 3)
    {
        std::fprintf(stderr, "line feed cursor failed\n");
        return EXIT_FAILURE;
    }

    buffer.set_cursor_position(0, 4);
    line_applier.apply_line_feed(buffer, state);
    if (buffer.cursor_y() != 4)
    {
        std::fprintf(stderr, "line feed scroll failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"Z");
    if (!corehost::vtstate::apply(result.id, result.message, buffer, state, applier))
    {
        std::fprintf(stderr, "dispatcher rejected text\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer alt_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state alt_state{4, 2};
    corehost::vtstate::state_applier alt_applier;
    parser.reset();
    result = parser.parse(u"M");
    alt_applier.apply_text(result.message, alt_buffer, alt_state);

    parser.reset();
    result = parser.parse(u"\x1b[?1049h");
    (void)corehost::vtstate::apply(result.id, result.message, alt_buffer, alt_state, alt_applier);
    if (!alt_buffer.alternate_active() || alt_buffer.at(0, 0).text_unit() != u' ')
    {
        std::fprintf(stderr, "alternate buffer enter failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"A");
    alt_applier.apply_text(result.message, alt_buffer, alt_state);

    parser.reset();
    result = parser.parse(u"\x1b[?1049l");
    (void)corehost::vtstate::apply(result.id, result.message, alt_buffer, alt_state, alt_applier);
    if (alt_buffer.alternate_active() || alt_buffer.at(0, 0).primary() != u'M')
    {
        std::fprintf(stderr, "alternate buffer exit failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[31m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if ((state.default_attributes & 0x0F) != 0x04)
    {
        std::fprintf(stderr, "sgr red failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[1;44m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if ((state.default_attributes & 0x08) == 0 || ((state.default_attributes >> 4) & 0x0F) != 0x01)
    {
        std::fprintf(stderr, "sgr bold/blue failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[0m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    parser.reset();
    result = parser.parse(u"\x1b[31m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    const auto cached_style = buffer.styles().at(state.default_style);
    const auto cached_attributes = state.default_attributes;
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.styles().at(state.default_style) != cached_style || state.default_attributes != cached_attributes)
    {
        std::fprintf(stderr, "sgr cache failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[53;58;5;3m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    const auto decorated_style = buffer.styles().at(state.default_style);
    if ((decorated_style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::overline)) == 0 ||
        decorated_style.underline.kind != screen::color_kind::indexed || decorated_style.underline.value != 3)
    {
        std::fprintf(stderr, "sgr overline/underline color failed\n");
        return EXIT_FAILURE;
    }
    parser.reset();
    result = parser.parse(u"\x1b[55;59m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    const auto cleared_style = buffer.styles().at(state.default_style);
    if ((cleared_style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::overline)) != 0 ||
        cleared_style.underline.kind != screen::color_kind::default_color)
    {
        std::fprintf(stderr, "sgr overline/underline color clear failed\n");
        return EXIT_FAILURE;
    }
    parser.reset();
    result = parser.parse(u"\x1b[4:3m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    const auto curl_style = buffer.styles().at(state.default_style);
    if ((curl_style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::underline)) == 0 ||
        curl_style.underline_style != screen::underline_style::curl)
    {
        std::fprintf(stderr, "sgr underline style failed\n");
        return EXIT_FAILURE;
    }
    parser.reset();
    result = parser.parse(u"\x1b[4:0m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    const auto no_underline_style = buffer.styles().at(state.default_style);
    if ((no_underline_style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::underline)) !=
            0 ||
        no_underline_style.underline_style != screen::underline_style::none)
    {
        std::fprintf(stderr, "sgr underline style clear failed\n");
        return EXIT_FAILURE;
    }
    parser.reset();
    result = parser.parse(u"\x1b[4m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    const auto config_underline_style = buffer.styles().at(state.default_style);
    if ((config_underline_style.attributes &
         screen::text_style_attribute_bit(screen::text_style_attribute::underline)) == 0 ||
        config_underline_style.underline_style != screen::underline_style::default_style)
    {
        std::fprintf(stderr, "sgr plain underline style failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[4:3;53;58;5;3;0m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    const auto reset_style = buffer.styles().at(state.default_style);
    if ((reset_style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::overline)) != 0 ||
        (reset_style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::underline)) != 0 ||
        reset_style.underline_style != screen::underline_style::default_style ||
        reset_style.underline.kind != screen::color_kind::default_color)
    {
        std::fprintf(stderr, "sgr reset after accumulated attributes failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[0;53;4:3;58;5;3m");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    const auto after_reset_style = buffer.styles().at(state.default_style);
    if ((after_reset_style.attributes & screen::text_style_attribute_bit(screen::text_style_attribute::overline)) ==
            0 ||
        after_reset_style.underline_style != screen::underline_style::curl ||
        after_reset_style.underline.kind != screen::color_kind::indexed || after_reset_style.underline.value != 3)
    {
        std::fprintf(stderr, "sgr attributes after reset failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer wrap_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state wrap_state{4, 2};
    parser.reset();
    result = parser.parse(u"ABCDE");
    corehost::vtstate::state_applier wrap_applier;
    wrap_applier.apply_text(result.message, wrap_buffer, wrap_state);
    if (wrap_buffer.at(0, 0).primary() != u'A' || wrap_buffer.at(3, 0).primary() != u'D' ||
        wrap_buffer.at(0, 1).primary() != u'E' || !wrap_buffer.has_flag(1, screen::line_flag::wrapped) ||
        !wrap_buffer.has_flag(0, screen::line_flag::wrap))
    {
        std::fprintf(stderr, "text wrap failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer edit_buffer{corehost::interop::cell_extent{4, 1}};
    corehost::console::console_state edit_state{4, 1};
    edit_buffer.set_cursor_position(0, 0);
    (void)edit_buffer.write_text_row_for(corehost::config::text_measurement::console, false, u"ABCD", {},
                                         corehost::screen::cell_style{}, false);
    edit_buffer.set_cursor_position(0, 0);
    parser.reset();
    result = parser.parse(u"\x1b[2@");
    (void)corehost::vtstate::apply(result.id, result.message, edit_buffer, edit_state, applier);
    if (edit_buffer.at(0, 0).text_unit() != u' ' || edit_buffer.at(2, 0).primary() != u'A' ||
        edit_buffer.at(3, 0).primary() != u'B')
    {
        std::fprintf(stderr, "insert characters failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[2P");
    (void)corehost::vtstate::apply(result.id, result.message, edit_buffer, edit_state, applier);
    if (edit_buffer.at(0, 0).primary() != u'A' || edit_buffer.at(1, 0).primary() != u'B')
    {
        std::fprintf(stderr, "delete characters failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b]4;1;rgb:ff/00/00\x07");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (state.colors.indexed[1] != 0xFF0000)
    {
        std::fprintf(stderr, "palette color failed\n");
        return EXIT_FAILURE;
    }

    buffer.set_cursor_position(2, 1);
    parser.reset();
    result = parser.parse(u"\x1b"
                          "7");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    buffer.set_cursor_position(0, 0);
    parser.reset();
    result = parser.parse(u"\x1b"
                          "8");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 2 || buffer.cursor_y() != 1)
    {
        std::fprintf(stderr, "save/restore cursor failed x=%zu y=%zu valid=%d\n", buffer.cursor_x(), buffer.cursor_y(),
                     state.saved_cursor.valid);
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[?25l");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (state.cursor().visible)
    {
        std::fprintf(stderr, "cursor hide failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer line_buffer{corehost::interop::cell_extent{4, 3}};
    corehost::console::console_state line_state{4, 3};
    (void)line_buffer.write_scalar(0, 0, u'A', corehost::screen::cell_style{});
    parser.reset();
    result = parser.parse(u"\x1b[L");
    (void)corehost::vtstate::apply(result.id, result.message, line_buffer, line_state, applier);
    if (line_buffer.at(0, 0).text_unit() != u' ' || line_buffer.at(0, 1).primary() != u'A')
    {
        std::fprintf(stderr, "insert line failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[M");
    (void)corehost::vtstate::apply(result.id, result.message, line_buffer, line_state, applier);
    if (line_buffer.at(0, 0).primary() != u'A')
    {
        std::fprintf(stderr, "delete line failed\n");
        return EXIT_FAILURE;
    }

    buffer.set_cursor_position(2, 1);
    parser.reset();
    result = parser.parse(u"\x1b[2A");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_y() != 0)
    {
        std::fprintf(stderr, "cursor up failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[C");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 3)
    {
        std::fprintf(stderr, "cursor forward failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[3G");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 2)
    {
        std::fprintf(stderr, "cursor horizontal absolute failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[4d");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_y() != 3)
    {
        std::fprintf(stderr, "cursor vertical absolute failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer erase_buffer{corehost::interop::cell_extent{4, 1}};
    corehost::console::console_state erase_state{4, 1};
    erase_buffer.set_cursor_position(0, 0);
    (void)erase_buffer.write_text_row_for(corehost::config::text_measurement::console, false, u"ABCD", {},
                                          corehost::screen::cell_style{}, false);
    erase_buffer.set_cursor_position(1, 0);
    parser.reset();
    result = parser.parse(u"\x1b[2X");
    (void)corehost::vtstate::apply(result.id, result.message, erase_buffer, erase_state, applier);
    if (erase_buffer.at(1, 0).text_unit() != u' ' || erase_buffer.at(2, 0).text_unit() != u' ' ||
        erase_buffer.at(3, 0).primary() != u'D')
    {
        std::fprintf(stderr, "erase characters failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[1;2r");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (state.scroll_top() != 0 || state.scroll_bottom() != 1)
    {
        std::fprintf(stderr, "scroll region failed\n");
        return EXIT_FAILURE;
    }

    {
        screen::screen_buffer region_buffer{corehost::interop::cell_extent{4, 5}};
        corehost::console::console_state region_state{4, 5};
        for (std::size_t y = 0; y < 5; ++y)
        {
            if (!region_buffer.write_scalar(0, y, static_cast<char16_t>(u'A' + y)))
            {
                std::fprintf(stderr, "scroll region setup failed\n");
                return EXIT_FAILURE;
            }
        }
        region_state.set_scroll_region(1, 3, buffer.height());
        region_buffer.set_cursor_position(0, 3);
        line_applier.apply_line_feed(region_buffer, region_state);
        if (region_buffer.cursor_y() != 3 || region_buffer.at(0, 0).primary() != u'A' ||
            region_buffer.at(0, 1).primary() != u'C' || region_buffer.at(0, 2).primary() != u'D' ||
            region_buffer.at(0, 3).text_unit() != u' ' || region_buffer.at(0, 4).primary() != u'E')
        {
            std::fprintf(stderr, "scroll region line feed failed\n");
            return EXIT_FAILURE;
        }

        region_buffer.set_cursor_position(2, 3);
        line_applier.apply_index(region_buffer, region_state);
        if (region_buffer.cursor_x() != 2 || region_buffer.cursor_y() != 3 ||
            region_buffer.at(0, 1).primary() != u'D' || region_buffer.at(0, 2).text_unit() != u' ' ||
            region_buffer.at(0, 3).text_unit() != u' ')
        {
            std::fprintf(stderr, "scroll region index failed\n");
            return EXIT_FAILURE;
        }
    }

    parser.reset();
    result = parser.parse(u"\x1b[5;3R");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 2 || buffer.cursor_y() != 4)
    {
        std::fprintf(stderr, "cpr response failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer resize_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state resize_state{4, 2};
    parser.reset();
    result = parser.parse(u"\x1b[8;3;5t");
    (void)corehost::vtstate::apply(result.id, result.message, resize_buffer, resize_state, applier);
    if (resize_buffer.buffer_size() != corehost::interop::cell_extent{5, 3} || resize_buffer.height() != 3)
    {
        std::fprintf(stderr, "resize window failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[4 q");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (state.cursor().style != corehost::config::cursor_style::underline)
    {
        std::fprintf(stderr, "cursor shape failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b]0;Hello\x07");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (state.title != u"Hello" || !state.output.title_changed)
    {
        std::fprintf(stderr, "window title failed\n");
        return EXIT_FAILURE;
    }
    state.output.title_changed = false;

    parser.reset();
    result = parser.parse(u"\x1b[?40h");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    parser.reset();
    result = parser.parse(u"\x1b[?3h");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.width() != 132)
    {
        std::fprintf(stderr, "set columns 132 failed\n");
        return EXIT_FAILURE;
    }
    parser.reset();
    result = parser.parse(u"\x1b[?3l");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.width() != 80)
    {
        std::fprintf(stderr, "set columns 80 failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[?1000h");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (!state.private_mode_enabled(1000) || !state.mouse_tracking())
    {
        std::fprintf(stderr, "private mode enable failed\n");
        return EXIT_FAILURE;
    }
    parser.reset();
    result = parser.parse(u"\x1b[?1000l");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (state.private_mode_enabled(1000) || state.mouse_tracking())
    {
        std::fprintf(stderr, "private mode disable failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer reverse_buffer{corehost::interop::cell_extent{4, 3}};
    corehost::console::console_state reverse_state{4, 3};
    (void)reverse_buffer.write_scalar(0, 0, u'A', corehost::screen::cell_style{});
    parser.reset();
    result = parser.parse(u"\x1bM");
    (void)corehost::vtstate::apply(result.id, result.message, reverse_buffer, reverse_state, applier);
    if (reverse_buffer.at(0, 0).text_unit() != u' ' || reverse_buffer.at(0, 1).primary() != u'A')
    {
        std::fprintf(stderr, "reverse index failed\n");
        return EXIT_FAILURE;
    }

    buffer.set_cursor_position(4, 0);
    parser.reset();
    result = parser.parse(u"\x1bH");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    buffer.set_cursor_position(0, 0);
    parser.reset();
    result = parser.parse(u"\x1b[I");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 4)
    {
        std::fprintf(stderr, "tab stop set failed\n");
        return EXIT_FAILURE;
    }
    parser.reset();
    result = parser.parse(u"\x1b[3g");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    buffer.set_cursor_position(0, 0);
    parser.reset();
    result = parser.parse(u"\x1b[I");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 0)
    {
        std::fprintf(stderr, "tab stop clear failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b[?1h");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (!state.private_mode_enabled(1))
    {
        std::fprintf(stderr, "cursor key mode failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer charset_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state charset_state{4, 2};
    parser.reset();
    result = parser.parse(u"\x1b(0");
    (void)corehost::vtstate::apply(result.id, result.message, charset_buffer, charset_state, applier);
    parser.reset();
    result = parser.parse(u"q");
    (void)corehost::vtstate::apply(result.id, result.message, charset_buffer, charset_state, applier);
    if (charset_buffer.at(0, 0).primary() != u'\u2500')
    {
        std::fprintf(stderr, "line drawing charset failed\n");
        return EXIT_FAILURE;
    }

    parser.reset();
    result = parser.parse(u"\x1b=");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (!state.private_mode_enabled(corehost::console::private_mode::keypad_application))
    {
        std::fprintf(stderr, "keypad application mode failed\n");
        return EXIT_FAILURE;
    }

    buffer.set_cursor_position(1, 0);
    parser.reset();
    result = parser.parse(u"\b");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 0)
    {
        std::fprintf(stderr, "backspace failed\n");
        return EXIT_FAILURE;
    }

    buffer.set_cursor_position(1, 0);
    parser.reset();
    result = parser.parse(u"\b");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 0)
    {
        std::fprintf(stderr, "backspace failed\n");
        return EXIT_FAILURE;
    }

    buffer.set_cursor_position(4, 0);
    parser.reset();
    result = parser.parse(u"\x1bH");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    buffer.set_cursor_position(5, 0);
    parser.reset();
    result = parser.parse(u"\x1b[Z");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 4)
    {
        std::fprintf(stderr, "backward tab failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer history_buffer{corehost::interop::cell_extent{4, 2}};
    corehost::console::console_state history_state{4, 2};
    (void)history_buffer.write_scalar(0, 0, u'A', corehost::screen::cell_style{});
    history_buffer.set_cursor_position(0, 1);
    applier.apply_line_feed(history_buffer, history_state);
    if (history_buffer.history_size() != 1 || history_buffer.history_line(0)[0].primary() != u'A')
    {
        std::fprintf(stderr, "line feed history failed\n");
        return EXIT_FAILURE;
    }

    buffer.set_cursor_position(2, 0);
    parser.reset();
    result = parser.parse(u"\x1b"
                          "D");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 2 || buffer.cursor_y() != 1)
    {
        std::fprintf(stderr, "index failed\n");
        return EXIT_FAILURE;
    }
    parser.reset();
    result = parser.parse(u"\x1b"
                          "E");
    (void)corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
    if (buffer.cursor_x() != 0 || buffer.cursor_y() != 2)
    {
        std::fprintf(stderr, "next line failed\n");
        return EXIT_FAILURE;
    }

    std::printf("libvtstate tests passed\n");
    return EXIT_SUCCESS;
}
