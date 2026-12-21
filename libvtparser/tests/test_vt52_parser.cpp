// VT52 parser syntax: DECANM (mode 2) selects ESC + single-character
// sequences, with ESC Y carrying two direct cursor address characters.

#include "vt_parser.hpp"
#include "utility/raw_buffer.hpp"

#include <cstdio>
#include <cstdlib>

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
    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};

    auto ansi = parser.parse(u"\x1b"
                             "A");
    check(ansi.id == vtparser::vt_message_id::unknown_sequence && !ansi.vt52, "ANSI ESC A is raw output");
    parser.reset();

    parser.set_ansi_mode(false);
    const auto parse = [&](std::u16string_view sequence) {
        parser.reset();
        return parser.parse(sequence);
    };

    const auto up = parse(u"\x1b"
                          "A");
    check(up.id == vtparser::vt_message_id::cursor_relative && up.vt52, "VT52 ESC A is cursor up");
    check(up.raw_sequence == u"\x1b"
                             u"A",
          "VT52 raw sequence must be preserved");
    check(up.message.payload.cursor_relative.row_delta == -1 && up.message.payload.cursor_relative.count == 1,
          "VT52 cursor move is one row");

    check(parse(u"\x1b"
                "F")
                  .id == vtparser::vt_message_id::designate_charset,
          "VT52 ESC F");
    check(parse(u"\x1b"
                "G")
                  .id == vtparser::vt_message_id::designate_charset,
          "VT52 ESC G");
    check(parse(u"\x1b"
                "I")
                  .id == vtparser::vt_message_id::reverse_index,
          "VT52 ESC I");

    const auto home = parse(u"\x1b"
                            "H");
    check(home.id == vtparser::vt_message_id::cursor_position && home.message.payload.position.row == 1 &&
              home.message.payload.position.col == 1,
          "VT52 ESC H is home");

    const auto erase_display = parse(u"\x1b"
                                     "J");
    check(erase_display.id == vtparser::vt_message_id::erase_in_display &&
              erase_display.message.payload.erase.mode == 0 && !erase_display.message.payload.erase.selective,
          "VT52 ESC J erases to end of screen");
    const auto erase_line = parse(u"\x1b"
                                  "K");
    check(erase_line.id == vtparser::vt_message_id::erase_in_line && erase_line.message.payload.erase.mode == 0 &&
              !erase_line.message.payload.erase.selective,
          "VT52 ESC K erases to end of line");

    check(parse(u"\x1b"
                "=")
                  .id == vtparser::vt_message_id::keypad_mode,
          "VT52 ESC =");
    check(parse(u"\x1b"
                "=")
              .message.payload.keypad.application,
          "VT52 ESC = is application keypad");
    check(parse(u"\x1b"
                ">")
                  .id == vtparser::vt_message_id::keypad_mode,
          "VT52 ESC >");
    check(!parse(u"\x1b"
                 ">")
               .message.payload.keypad.application,
          "VT52 ESC > is numeric keypad");
    check(parse(u"\x1b"
                "Z")
                      .id == vtparser::vt_message_id::terminal_query &&
              parse(u"\x1b"
                    "Z")
                      .message.payload.terminal_query.kind == vtparser::vt_terminal_query_kind::vt52_identify,
          "VT52 ESC Z identify");

    const auto address = parse(u"\x1bY #");
    check(address.id == vtparser::vt_message_id::cursor_position && address.vt52, "VT52 direct cursor address");
    check(address.message.payload.position.row == 1 && address.message.payload.position.col == 4,
          "VT52 direct cursor address values");

    parser.reset();
    const auto partial_address = parser.parse(u"\x1bY ");
    check(partial_address.id == vtparser::vt_message_id::continue_, "VT52 address params may span reads");
    const auto completed_address = parser.parse(u"#");
    check(completed_address.id == vtparser::vt_message_id::cursor_position &&
              completed_address.message.payload.position.col == 4,
          "VT52 address completes across reads");
    parser.reset();

    const auto exit = parse(u"\x1b"
                            "<");
    check(exit.id == vtparser::vt_message_id::private_mode && exit.message.payload.private_mode.enabled &&
              exit.message.payload.private_mode.modes.size() == 1 && exit.message.payload.private_mode.modes[0] == 2 &&
              exit.vt52,
          "VT52 ESC < exits to ANSI mode");
    parser.reset();
    const auto back_to_ansi = parser.parse(u"\x1b"
                                           "A");
    check(back_to_ansi.id == vtparser::vt_message_id::unknown_sequence, "ESC < switches the parser back to ANSI");

    parser.set_ansi_mode(false);
    const auto unknown = parse(u"\x1b"
                               "M");
    check(unknown.id == vtparser::vt_message_id::unknown_sequence && unknown.vt52,
          "undefined VT52 sequence is forwarded as unknown");
    check(unknown.raw_sequence == u"\x1b"
                                  "M",
          "undefined VT52 sequence raw text");

    parser.set_ansi_mode(true);
    const auto csi = parse(u"\x1b[A");
    check(csi.id == vtparser::vt_message_id::cursor_relative && !csi.vt52,
          "CSI sequence inside ANSI keeps ANSI syntax");

    if (failures != 0)
    {
        std::fprintf(stderr, "VT52 parser test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("VT52 parser test passed\n");
    return EXIT_SUCCESS;
}
