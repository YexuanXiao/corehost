// Terminal query parsing and host response construction for DSR, CPR, DA2,
// DA3, and the existing VT52 identify path.
#include "apply.hpp"
#include "terminal_response.hpp"
#include "vtstate.hpp"

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"
#include "utility/raw_buffer.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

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
    namespace vtparser = corehost::vtparser;
    namespace interop = corehost::interop;

    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::screen::screen_buffer buffer{interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    const auto answer = [&](std::u16string_view sequence, vtparser::vt_terminal_query_kind expected_kind,
                            std::u16string_view expected_response, const char *what) {
        parser.reset();
        const auto result = parser.parse(sequence);
        check(result.id == vtparser::vt_message_id::terminal_query &&
                  result.message.payload.terminal_query.kind == expected_kind,
              what);
        corehost::utility::raw_u16string response;
        check(corehost::vtstate::append_terminal_response(result.id, result.message, state, buffer, response), what);
        check(response == expected_response, what);
        parser.reset();
    };

    buffer.set_cursor_position(2, 1);
    answer(u"\x1b[6n", vtparser::vt_terminal_query_kind::cursor_position, u"\x1b[2;3R", "standard CPR response");

    answer(u"\x1b[?6n", vtparser::vt_terminal_query_kind::extended_cursor_position, u"\x1b[?2;3;1R",
           "extended CPR response");

    answer(u"\x1b[5n", vtparser::vt_terminal_query_kind::operating_status, u"\x1b[0n", "operating status response");

    state.set_terminal_metrics({.cell_width_px = 8, .cell_height_px = 16});
    answer(u"\x1b[14t", vtparser::vt_terminal_query_kind::text_area_pixels, u"\x1b[4;80;80t", "XTWINOPS 14 response");
    answer(u"\x1b[16t", vtparser::vt_terminal_query_kind::cell_size_pixels, u"\x1b[6;16;8t", "XTWINOPS 16 response");
    answer(u"\x1b[18t", vtparser::vt_terminal_query_kind::text_area_chars, u"\x1b[8;5;10t", "XTWINOPS 18 response");

    answer(u"\x1b[c", vtparser::vt_terminal_query_kind::device_attributes, u"\x1b[?1;2c", "primary DA response");
    answer(u"\x1b[>c", vtparser::vt_terminal_query_kind::secondary_device_attributes, u"\x1b[>0;10;1c",
           "secondary DA response");
    answer(u"\x1b[=c", vtparser::vt_terminal_query_kind::tertiary_device_attributes, u"\x1bP!|00000000\x1b\\",
           "tertiary DA response");

    state.set_terminal_identity(u"corehost", u"corehost", u"1.2.3");
    answer(u"\x1bP+q544E;436F;524742;636F6C6F7273;666F6F\x1b\\", vtparser::vt_terminal_query_kind::xtgettcap,
           u"\x1bP1+r544E=636F7265686F7374\x1b\\"
           u"\x1bP1+r436F=323536\x1b\\"
           u"\x1bP1+r524742=38\x1b\\"
           u"\x1bP1+r636F6C6F7273=323536\x1b\\"
           u"\x1bP0+r666F6F\x1b\\",
           "XTGETTCAP responses");
    answer(u"\x1bP+q544e\x1b\\", vtparser::vt_terminal_query_kind::xtgettcap, u"\x1bP1+r544E=636F7265686F7374\x1b\\",
           "XTGETTCAP mixed-case key");
    answer(u"\x1b[>q", vtparser::vt_terminal_query_kind::xtversion, u"\x1bP>|corehost(1.2.3)\x1b\\",
           "XTVERSION response");
    answer(u"\x1b[>0q", vtparser::vt_terminal_query_kind::xtversion, u"\x1bP>|corehost(1.2.3)\x1b\\",
           "XTVERSION parameterized query");
    state.set_terminal_identity(u"corehost", u"corehost", u"");
    answer(u"\x1b[>q", vtparser::vt_terminal_query_kind::xtversion, u"\x1bP>|corehost\x1b\\",
           "XTVERSION without version");

    parser.reset();
    const auto unknown_da = parser.parse(u"\x1b[?c");
    check(unknown_da.id == vtparser::vt_message_id::unknown_sequence, "unknown DA marker must not be DA1");
    corehost::utility::raw_u16string unknown_response;
    check(!corehost::vtstate::append_terminal_response(unknown_da.id, unknown_da.message, state, buffer,
                                                       unknown_response),
          "unknown DA marker must not generate a response");
    parser.reset();

    {
        corehost::screen::screen_buffer origin_buffer{interop::cell_extent{10, 5}};
        corehost::console::console_state origin_state{10, 5};
        origin_state.set_private_mode(corehost::console::private_mode::origin, true);
        origin_state.set_scroll_region(1, 3, 5);
        origin_state.set_horizontal_margins(1, 5);
        origin_buffer.set_cursor_position(4, 3);

        parser.reset();
        const auto standard = parser.parse(u"\x1b[6n");
        check(standard.id == vtparser::vt_message_id::terminal_query &&
                  standard.message.payload.terminal_query.kind == vtparser::vt_terminal_query_kind::cursor_position,
              "origin CPR query parses");
        corehost::utility::raw_u16string standard_response;
        check(corehost::vtstate::append_terminal_response(standard.id, standard.message, origin_state, origin_buffer,
                                                          standard_response),
              "origin CPR is answered");
        check(standard_response == u"\x1b[3;4R", "origin CPR reports margin-relative coordinates");
        parser.reset();

        const auto extended = parser.parse(u"\x1b[?6n");
        check(extended.id == vtparser::vt_message_id::terminal_query &&
                  extended.message.payload.terminal_query.kind ==
                      vtparser::vt_terminal_query_kind::extended_cursor_position,
              "origin extended CPR query parses");
        corehost::utility::raw_u16string extended_response;
        check(corehost::vtstate::append_terminal_response(extended.id, extended.message, origin_state, origin_buffer,
                                                          extended_response),
              "origin extended CPR is answered");
        check(extended_response == u"\x1b[?3;4;1R", "origin extended CPR reports margin-relative coordinates");
        parser.reset();
    }

    {
        corehost::screen::screen_buffer margin_buffer{interop::cell_extent{10, 5}};
        corehost::console::console_state margin_state{10, 5};
        margin_state.set_private_mode(corehost::console::private_mode::origin, true);
        margin_state.set_horizontal_margins(1, 5);
        margin_buffer.set_cursor_position(4, 3);

        parser.reset();
        const auto result = parser.parse(u"\x1b[2;3r");
        check(corehost::vtstate::apply(result.id, result.message, margin_buffer, margin_state, applier),
              "DECSTBM applies");
        check(margin_state.scroll_top() == 1 && margin_state.scroll_bottom() == 2,
              "DECSTBM sets the requested margins");
        check(margin_buffer.cursor_x() == 1 && margin_buffer.cursor_y() == 1,
              "DECSTBM homes the cursor to the origin-mode margin origin");
        parser.reset();
    }

    const auto extended_response = parser.parse(u"\x1b[?4;5;1R");
    check(extended_response.id == vtparser::vt_message_id::cpr_response &&
              extended_response.message.payload.cpr.extended,
          "extended CPR response parses");
    check(extended_response.message.payload.cpr.row == 4 && extended_response.message.payload.cpr.col == 5 &&
              extended_response.message.payload.cpr.page == 1,
          "extended CPR response payload");
    check(corehost::vtstate::apply(extended_response.id, extended_response.message, buffer, state, applier),
          "extended CPR response must be applicable");
    check(buffer.cursor_y() == 3 && buffer.cursor_x() == 4, "extended CPR response cursor position");
    parser.reset();

    {
        corehost::screen::screen_buffer dcs_buffer{interop::cell_extent{10, 5}};
        corehost::console::console_state dcs_state{10, 5};
        dcs_state.set_scroll_region(1, 3, 5);
        dcs_state.set_horizontal_margins(2, 6);
        dcs_state.cursor().style = corehost::config::cursor_style::block;
        dcs_state.cursor().blinking = false;
        dcs_state.cursor().default_shape = false;

        const auto decrqss = [&](std::u16string_view setting, vtparser::vt_decrqss_setting expected_setting,
                                 std::u16string_view expected, const char *what) {
            std::u16string sequence = u"\x1bP$q";
            sequence.append(setting);
            sequence.append(u"\x1b\\");
            parser.reset();
            const auto result = parser.parse(sequence);
            check(result.id == vtparser::vt_message_id::terminal_query &&
                      result.message.payload.terminal_query.kind == vtparser::vt_terminal_query_kind::decrqss,
                  what);
            check(result.message.payload.terminal_query.decrqss == expected_setting, what);
            corehost::utility::raw_u16string response;
            check(
                corehost::vtstate::append_terminal_response(result.id, result.message, dcs_state, dcs_buffer, response),
                what);
            check(response == expected, what);
            parser.reset();
        };

        decrqss(u"m", vtparser::vt_decrqss_setting::sgr, u"\x1bP1$r0m\x1b\\", "DECRQSS SGR response");
        decrqss(u"r", vtparser::vt_decrqss_setting::top_bottom_margins, u"\x1bP1$r2;4r\x1b\\",
                "DECRQSS top/bottom margin response");
        decrqss(u"s", vtparser::vt_decrqss_setting::left_right_margins, u"\x1bP1$r3;7s\x1b\\",
                "DECRQSS left/right margin response");
        decrqss(u" q", vtparser::vt_decrqss_setting::cursor_style, u"\x1bP1$r2 q\x1b\\",
                "DECRQSS cursor style response");
        parser.reset();
        auto style_result = parser.parse(u"\x1b[4:3;53;58;5;1m");
        check(corehost::vtstate::apply(style_result.id, style_result.message, dcs_buffer, dcs_state, applier),
              "SGR style setup");
        decrqss(u"m", vtparser::vt_decrqss_setting::sgr, u"\x1bP1$r0;4:3;53;58;5;1m\x1b\\",
                "DECRQSS styled SGR response");
        decrqss(u"Z", vtparser::vt_decrqss_setting::invalid, u"\x1bP0$r\x1b\\", "DECRQSS unsupported setting response");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "terminal query test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("terminal query test passed\n");
    return EXIT_SUCCESS;
}
