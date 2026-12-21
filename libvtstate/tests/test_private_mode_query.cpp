// DECRQM private-mode query behavior. The parser produces one generic
// private-mode command; vtstate builds the host's DECRPM response from the
// canonical mode state and the session configuration.

#include "apply.hpp"
#include "terminal_response.hpp"
#include "vtstate.hpp"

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
    namespace screen = corehost::screen;
    namespace interop = corehost::interop;

    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    screen::screen_buffer buffer{interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    parser.reset();
    const auto multi_set = parser.parse(u"\x1b[?1;1000;9001h");
    check(corehost::vtstate::apply(multi_set.id, multi_set.message, buffer, state, applier),
          "multi-parameter mode set must be applied");
    check(state.private_mode_enabled(corehost::console::private_mode::cursor_keys) &&
              state.private_mode_enabled(corehost::console::private_mode::mouse_tracking_button) &&
              state.private_mode_enabled(corehost::console::private_mode::win32_input),
          "multi-parameter mode set must apply every parameter");
    (void)state.set_private_mode(corehost::console::private_mode::cursor_keys, false);
    (void)state.set_private_mode(corehost::console::private_mode::mouse_tracking_button, false);
    (void)state.set_private_mode(corehost::console::private_mode::win32_input, false);
    parser.reset();

    {
        // 32 stored parameters must all execute in order; a 33rd parameter is
        // consumed but ignored. Alternating mouse-tracking modes make the final
        // state depend on the last stored parameter.
        std::u16string sequence = u"\x1b[?";
        constexpr std::u16string_view modes[]{u"1000", u"1002", u"1003"};
        for (std::size_t i = 0; i < 32; ++i)
        {
            if (i != 0)
            {
                sequence.push_back(u';');
            }
            sequence.append(modes[i % 3]);
        }
        sequence.push_back(u'h');
        parser.reset();
        const auto many = parser.parse(sequence);
        check(many.id == vtparser::vt_message_id::private_mode, "32-parameter mode set parses");
        check(corehost::vtstate::apply(many.id, many.message, buffer, state, applier), "32-parameter mode set applies");
        check(state.private_mode_enabled(corehost::console::private_mode::mouse_tracking_button_event),
              "all 32 stored parameters execute in order");
        check(!state.private_mode_enabled(corehost::console::private_mode::mouse_tracking_any),
              "the last stored parameter selects the final tracking mode");

        sequence.pop_back();
        sequence.append(u";1000h");
        parser.reset();
        const auto too_many = parser.parse(sequence);
        check(too_many.id == vtparser::vt_message_id::private_mode, "33-parameter mode set parses");
        check(corehost::vtstate::apply(too_many.id, too_many.message, buffer, state, applier),
              "33-parameter mode set applies");
        check(state.private_mode_enabled(corehost::console::private_mode::mouse_tracking_button_event),
              "the 33rd parameter is consumed without execution");
        check(!state.private_mode_enabled(corehost::console::private_mode::mouse_tracking_button),
              "the ignored 33rd parameter does not change tracking mode");
        parser.reset();
    }
    (void)state.set_private_mode(corehost::console::private_mode::mouse_tracking_button, false);
    (void)state.set_private_mode(corehost::console::private_mode::mouse_tracking_button_event, false);
    (void)state.set_private_mode(corehost::console::private_mode::mouse_tracking_any, false);

    const auto query = [&](std::u16string_view sequence) {
        parser.reset();
        const auto result = parser.parse(sequence);
        check(result.id == vtparser::vt_message_id::private_mode, "query must parse as a private-mode command");
        check(result.message.payload.private_mode.query, "DECRQM must be marked as a query");
        corehost::utility::raw_u16string response;
        check(corehost::vtstate::append_terminal_response(result.id, result.message, state, buffer, response),
              "host must answer a DECRQM query");
        parser.reset();
        return response;
    };

    check(query(u"\x1b[?1000$p") == u"\x1b[?1000;2$y", "disabled tracking mode reports 2");
    (void)state.set_private_mode(corehost::console::private_mode::mouse_tracking_button, true);
    check(query(u"\x1b[?1000$p") == u"\x1b[?1000;1$y", "enabled tracking mode reports 1");

    check(query(u"\x1b[?47$p") == u"\x1b[?47;2$y", "mode 47 reports the main screen");
    check(query(u"\x1b[?1047$p") == u"\x1b[?1047;2$y", "mode 1047 reports the main screen");
    check(query(u"\x1b[?1048$p") == u"\x1b[?1048;0$y", "mode 1048 action query reports 0");
    check(query(u"\x1b[?9999$p") == u"\x1b[?9999;0$y", "unregistered mode reports 0");
    check(query(u"\x1b[?9001$p") == u"\x1b[?9001;2$y", "disabled Win32 input mode reports 2");
    (void)state.set_private_mode(corehost::console::private_mode::win32_input, true);
    check(query(u"\x1b[?9001$p") == u"\x1b[?9001;1$y", "enabled Win32 input mode reports 1");

    check(query(u"\x1b[?1;1000$p") == u"\x1b[?1;2$y", "DECRQM uses the first parameter");

    state.measurement = corehost::config::text_measurement::graphemes;
    check(query(u"\x1b[?2027$p") == u"\x1b[?2027;3$y", "grapheme text measurement reports permanent 3");
    state.measurement = corehost::config::text_measurement::console;
    check(query(u"\x1b[?2027$p") == u"\x1b[?2027;4$y", "other text measurement reports permanent 4");

    state.output_mode |= corehost::interop::win32::enable_wrap_at_eol_output;
    check(state.private_mode_enabled(corehost::console::private_mode::auto_wrap),
          "output mode and mode 7 must share one state");
    (void)state.set_private_mode(corehost::console::private_mode::auto_wrap, false);
    check(!state.auto_wrap(), "resetting mode 7 must clear the output wrap bit");
    check(query(u"\x1b[?7$p") == u"\x1b[?7;2$y", "mode 7 query must reflect the output mode");

    buffer.set_alternate(true);
    check(query(u"\x1b[?47$p") == u"\x1b[?47;1$y", "mode 47 reports the alternate screen");
    check(query(u"\x1b[?1047$p") == u"\x1b[?1047;1$y", "mode 1047 reports the alternate screen");
    check(query(u"\x1b[?1048$p") == u"\x1b[?1048;0$y", "mode 1048 remains an action query");
    check(query(u"\x1b[?1049$p") == u"\x1b[?1049;1$y", "alternate buffer query reports 1");
    buffer.set_alternate(false);
    check(query(u"\x1b[?47$p") == u"\x1b[?47;2$y", "mode 47 returns to main screen");
    check(query(u"\x1b[?1047$p") == u"\x1b[?1047;2$y", "mode 1047 returns to main screen");
    check(query(u"\x1b[?1049$p") == u"\x1b[?1049;2$y", "main buffer query reports 2");

    corehost::screen::screen_buffer reset_buffer{interop::cell_extent{10, 5}};
    corehost::console::console_state reset_state{10, 5};
    parser.reset();
    const auto allow_columns = parser.parse(u"\x1b[?40h");
    check(corehost::vtstate::apply(allow_columns.id, allow_columns.message, reset_buffer, reset_state, applier),
          "mode 40 must apply");
    parser.reset();
    const auto columns_132 = parser.parse(u"\x1b[?3h");
    check(corehost::vtstate::apply(columns_132.id, columns_132.message, reset_buffer, reset_state, applier),
          "mode 3 must apply");
    check(reset_buffer.width() == 132, "mode 3 must resize to 132 columns");
    parser.reset();
    const auto hard_reset = parser.parse(u"\x1b"
                                         "c");
    check(corehost::vtstate::apply(hard_reset.id, hard_reset.message, reset_buffer, reset_state, applier),
          "RIS must apply");
    check(reset_buffer.width() == 80, "RIS must restore the 80-column default");
    check(!reset_state.private_mode_enabled(corehost::console::private_mode::column_mode),
          "RIS must clear the column mode");
    parser.reset();

    parser.reset();
    const auto set_result = parser.parse(u"\x1b[?1000h");
    check(set_result.id == vtparser::vt_message_id::private_mode, "mode set parses");
    check(!set_result.message.payload.private_mode.query, "mode set is not a query");
    corehost::utility::raw_u16string response;
    check(!corehost::vtstate::append_terminal_response(set_result.id, set_result.message, state, buffer, response),
          "mode set must not generate a query response");
    check(response.empty(), "mode set response must be empty");
    parser.reset();

    parser.set_ansi_mode(false);
    parser.reset();
    const auto identify = parser.parse(u"\x1b"
                                       "Z");
    check(identify.id == vtparser::vt_message_id::terminal_query &&
              identify.message.payload.terminal_query.kind == vtparser::vt_terminal_query_kind::vt52_identify,
          "VT52 identify parses");
    corehost::utility::raw_u16string identify_response;
    check(corehost::vtstate::append_terminal_response(identify.id, identify.message, state, buffer, identify_response),
          "host must answer VT52 identify");
    check(identify_response == u"\x1b/Z", "VT52 identify response");
    parser.set_ansi_mode(true);
    parser.reset();

    // DECANM soft-resets the G0 charset even when ANSI mode does not change.
    state.line_drawing_charset = true;
    (void)state.set_private_mode(corehost::console::private_mode::ansi, true);
    check(!state.line_drawing_charset, "DECANM must soft-reset the charset");

    if (failures != 0)
    {
        std::fprintf(stderr, "private mode query test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("private mode query test passed\n");
    return EXIT_SUCCESS;
}
