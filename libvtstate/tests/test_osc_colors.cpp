// OSC 4/10/11/12 color queries and OSC 104/110/111/112 resets.
#include "apply.hpp"
#include "terminal_response.hpp"
#include "vtstate.hpp"

#include "libconsolestate/console_state.hpp"
#include "libscreen/screen_buffer.hpp"
#include "libvtparser/vt_parser.hpp"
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
    namespace interop = corehost::interop;

    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::screen::screen_buffer buffer{interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    corehost::console::terminal_colors defaults{};
    for (std::size_t index = 0; index < defaults.indexed.size(); ++index)
    {
        defaults.indexed[index] = 0x100000u + static_cast<std::uint32_t>(index);
    }
    defaults.foreground = 0x112233;
    defaults.background = 0x445566;
    defaults.cursor = 0x778899;
    state.initialize_terminal_colors(defaults);

    const auto apply = [&](std::u16string_view sequence, vtparser::vt_message_id expected) {
        parser.reset();
        const auto result = parser.parse(sequence);
        check(result.id == expected, "OSC color sequence id");
        check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier),
              "OSC color sequence applies");
        parser.reset();
    };

    parser.reset();
    auto result = parser.parse(u"\x1b]4;1;rgb:12/34/56\x07");
    check(result.id == vtparser::vt_message_id::terminal_color, "OSC 4 set id");
    check(result.message.payload.color.index == 1, "OSC 4 set index");
    check(result.message.payload.color.color.value == 0x12 && result.message.payload.color.color.g == 0x34 &&
              result.message.payload.color.color.b == 0x56,
          "OSC 4 set color");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "OSC 4 set applies");
    check(state.colors.indexed[1] == 0x123456, "OSC 4 set updates terminal palette");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]4;1;?\x07");
    check(result.id == vtparser::vt_message_id::terminal_color, "OSC 4 query id");
    check(result.message.payload.color.index == 1, "OSC 4 query index");
    corehost::utility::raw_u16string response;
    check(corehost::vtstate::append_terminal_response(result.id, result.message, state, buffer, response),
          "OSC 4 query answered");
    check(response == u"\x1b]4;1;rgb:1212/3434/5656\x1b\\", "OSC 4 query response");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]10;rgb:aa/bb/cc\x07");
    check(result.id == vtparser::vt_message_id::terminal_color, "OSC 10 set id");
    check(result.message.payload.color.target == vtparser::vt_color_target::foreground, "OSC 10 kind");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "OSC 10 set applies");
    check(state.colors.foreground == 0xAABBCC, "OSC 10 updates foreground");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]10;?\x07");
    check(result.id == vtparser::vt_message_id::terminal_color, "OSC 10 query id");
    response.clear();
    check(corehost::vtstate::append_terminal_response(result.id, result.message, state, buffer, response),
          "OSC 10 query answered");
    check(response == u"\x1b]10;rgb:aaaa/bbbb/cccc\x1b\\", "OSC 10 query response");
    parser.reset();

    apply(u"\x1b]11;rgb:00/11/22\x07", vtparser::vt_message_id::terminal_color);
    check(state.colors.background == 0x001122, "OSC 11 updates background");
    apply(u"\x1b]12;rgb:33/44/55\x07", vtparser::vt_message_id::terminal_color);
    check(state.colors.cursor == 0x334455, "OSC 12 updates cursor");

    apply(u"\x1b]110\x07", vtparser::vt_message_id::terminal_color);
    check(state.colors.foreground == defaults.foreground, "OSC 110 resets foreground");
    apply(u"\x1b]111\x07", vtparser::vt_message_id::terminal_color);
    check(state.colors.background == defaults.background, "OSC 111 resets background");
    apply(u"\x1b]112\x07", vtparser::vt_message_id::terminal_color);
    check(state.colors.cursor == defaults.cursor, "OSC 112 resets cursor");

    parser.reset();
    result = parser.parse(u"\x1b]4;2;rgb:ffff/0000/0000\x07");
    check(result.id == vtparser::vt_message_id::terminal_color, "OSC 4 four-digit id");
    check(result.message.payload.color.color.value == 0xFF && result.message.payload.color.color.g == 0 &&
              result.message.payload.color.color.b == 0,
          "OSC 4 four-digit color");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "OSC 4 four-digit applies");
    parser.reset();

    apply(u"\x1b]104\x07", vtparser::vt_message_id::terminal_color);
    check(state.colors.indexed[1] == defaults.indexed[1] && state.colors.indexed[2] == defaults.indexed[2],
          "OSC 104 resets the indexed palette");

    parser.reset();
    result = parser.parse(u"\x1b]7;file:///C:/Users/me%20x\x07");
    check(result.id == vtparser::vt_message_id::set_working_directory, "OSC 7 id");
    check(result.message.payload.cwd == u"C:/Users/me x", "OSC 7 percent decoding");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "OSC 7 applies");
    check(std::u16string_view{state.cwd.data(), state.cwd.size()} == u"C:/Users/me x", "OSC 7 stores cwd");
    check(state.output.cwd_changed, "OSC 7 publishes host notification");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]7;file:///C:/%E4%B8%AD\x07");
    check(result.id == vtparser::vt_message_id::set_working_directory, "OSC 7 UTF-8 path id");
    check(result.message.payload.cwd == u"C:/\u4E2D", "OSC 7 UTF-8 percent decoding");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]7;file://host/path\x07");
    check(result.id == vtparser::vt_message_id::unknown_sequence, "OSC 7 rejects remote host");

    parser.reset();
    result = parser.parse(u"\x1b]9;Build finished\x07");
    check(result.id == vtparser::vt_message_id::show_desktop_notification, "OSC 9 notification id");
    check(result.message.payload.notification.title.empty() &&
              result.message.payload.notification.body == u"Build finished",
          "OSC 9 notification payload");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "OSC 9 notification applies");
    check(std::u16string_view{state.notification_body.data(), state.notification_body.size()} == u"Build finished",
          "OSC 9 notification stored");
    check(state.output.notification_changed, "OSC 9 notification flag");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]777;notify;Build;Finished\x07");
    check(result.id == vtparser::vt_message_id::show_desktop_notification, "OSC 777 notification id");
    check(result.message.payload.notification.title == u"Build" &&
              result.message.payload.notification.body == u"Finished",
          "OSC 777 notification payload");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]52;c;SGVsbG8=\x07");
    check(result.id == vtparser::vt_message_id::clipboard, "OSC 52 write id");
    check(result.message.payload.clipboard.text == u"Hello", "OSC 52 base64 decode");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "OSC 52 write applies");
    check(std::u16string_view{state.clipboard_text.data(), state.clipboard_text.size()} == u"Hello",
          "OSC 52 stores write text");
    check(state.output.clipboard_write, "OSC 52 publishes write notification");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]52;c;?\x07");
    check(result.id == vtparser::vt_message_id::clipboard, "OSC 52 read query id");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]52;c;\x07");
    check(result.id == vtparser::vt_message_id::clipboard, "OSC 52 empty write id");
    check(result.message.payload.clipboard.text.empty(), "OSC 52 empty write text");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "OSC 52 empty write applies");
    check(state.clipboard_text.empty(), "OSC 52 empty write stores empty text");
    parser.reset();

    parser.reset();
    result = parser.parse(u"\x1b]52;p;SGVsbG8=\x07");
    check(result.id == vtparser::vt_message_id::unknown_sequence, "OSC 52 rejects primary selection");

    response.clear();
    corehost::vtserializer::append_osc52_clipboard_response(response, u"Hello");
    check(response == u"\x1b]52;c;SGVsbG8=\x1b\\", "OSC 52 response encoding");
    response.clear();
    corehost::vtserializer::append_osc52_clipboard_response(response, u"");
    check(response == u"\x1b]52;c;\x1b\\", "OSC 52 empty response encoding");

    if (failures != 0)
    {
        std::fprintf(stderr, "OSC color test failed: %d\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("OSC color test passed\n");
    return EXIT_SUCCESS;
}
