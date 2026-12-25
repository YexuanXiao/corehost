#include "buffer.hpp"
#include "control.hpp"
#include "attributes.hpp"
#include "text.hpp"
#include "viewport.hpp"

#include <algorithm>
#include <string>
#include <cstdio>
#include <cstdlib>

int main()
{
    using namespace corehost::vtserializer;

    byte_buffer buffer;
    buffer.reserve(4);
    buffer.append_text(u8"AB");
    buffer.push_back(static_cast<char8_t>(u8'C'));
    if (buffer.size() != 3 || buffer.bytes().size() != 3 || buffer.bytes()[2] != u8'C')
    {
        std::fprintf(stderr, "append failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    if (!buffer.empty())
    {
        std::fprintf(stderr, "clear failed\n");
        return EXIT_FAILURE;
    }
    buffer.append_text(u8"xy");
    if (buffer.bytes().size() != 2 || buffer.bytes()[0] != u8'x')
    {
        std::fprintf(stderr, "reuse failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_hyperlink_open(buffer, u8"id=x", u8"https://e");
    append_hyperlink_close(buffer);
    constexpr std::u8string_view expected = u8"\x1b]8;id=x;https://e\x07\x1b]8;;\x07";
    if (buffer.bytes().size() != expected.size() ||
        !std::equal(buffer.bytes().begin(), buffer.bytes().end(), expected.begin()))
    {
        std::fprintf(stderr, "hyperlink serialization failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_line_rendition(buffer, 3);
    constexpr std::u8string_view rendition = u8"\x1b#3";
    if (buffer.bytes().size() != rendition.size() ||
        !std::equal(buffer.bytes().begin(), buffer.bytes().end(), rendition.begin()))
    {
        std::fprintf(stderr, "line rendition serialization failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_utf16(buffer, u"A\u4E2D\U0001F600");
    constexpr std::u8string_view utf8 = u8"A\u4E2D\U0001F600";
    if (buffer.bytes().size() != utf8.size() || !std::equal(buffer.bytes().begin(), buffer.bytes().end(), utf8.begin()))
    {
        std::fprintf(stderr, "utf16 serialization failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_utf16(buffer, u"A\u4E2D\U0001F600");
    if (buffer.bytes().size() != utf8.size() || !std::equal(buffer.bytes().begin(), buffer.bytes().end(), utf8.begin()))
    {
        std::fprintf(stderr, "utf16 serialization failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_cup(buffer, 0, 0);
    constexpr std::u8string_view cup = u8"\x1b[1;1H";
    if (buffer.bytes().size() != cup.size() || !std::equal(buffer.bytes().begin(), buffer.bytes().end(), cup.begin()))
    {
        std::fprintf(stderr, "cup serialization failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_sgr_legacy(buffer, 0x1F);
    constexpr std::u8string_view sgr = u8"\x1b[0;97;44m";
    if (buffer.bytes().size() != sgr.size() || !std::equal(buffer.bytes().begin(), buffer.bytes().end(), sgr.begin()))
    {
        std::fprintf(stderr, "sgr serialization failed\n");
        return EXIT_FAILURE;
    }

    corehost::screen::screen_buffer screen{corehost::interop::cell_extent{10, 2}};
    screen.set_cursor_position(0, 0);
    (void)screen.write_text_row_for(corehost::config::text_measurement::console, false, u"AB", {},
                                    corehost::screen::cell_style{}, true);
    std::fprintf(stderr, "before render\n");
    std::fflush(stderr);
    buffer.clear();
    render_damage(buffer, screen, corehost::screen::coord{2, 0});
    std::fprintf(stderr, "after render\n");
    std::fflush(stderr);
    bool found_ab = false;
    const auto bytes = buffer.bytes();
    const auto bytes_size = bytes.size();
    for (std::size_t i = 0; i + 1 < bytes_size; ++i)
    {
        if (bytes[i] == u8'A' && bytes[i + 1] == u8'B')
        {
            found_ab = true;
            break;
        }
    }
    if (!found_ab)
    {
        std::fprintf(stderr, "viewport text missing\n");
        return EXIT_FAILURE;
    }

    screen.set_flags(0, corehost::screen::line_flag_ops::raw(corehost::screen::line_flag::double_width));
    buffer.clear();
    render_damage(buffer, screen, corehost::screen::coord{2, 0});
    const std::u8string rendition_output{buffer.bytes().begin(), buffer.bytes().end()};
    if (rendition_output.find(u8"\x1b#6") == std::u8string::npos)
    {
        std::fprintf(stderr, "line rendition output missing\n");
        return EXIT_FAILURE;
    }
    screen.set_flags(0, 0);

    const auto link = screen.hyperlinks().intern(u"https://e", u"id");
    (void)screen.write_glyph(corehost::screen::coord{0, 1}, u'L', 1, corehost::screen::cell_style{}, link);
    buffer.clear();
    render_damage(buffer, screen, corehost::screen::coord{1, 1});
    const std::u8string rendered{buffer.bytes().begin(), buffer.bytes().end()};
    if (rendered.find(u8"\x1b]8;id=id;https://e") == std::u8string::npos)
    {
        std::fprintf(stderr, "hyperlink serialization missing\n");
        return EXIT_FAILURE;
    }

    corehost::screen::text_style color_style;
    color_style.foreground = corehost::screen::color{corehost::screen::color_kind::rgb, 0x112233};
    const auto color_id = screen.styles().intern(color_style);
    (void)screen.write_glyph(corehost::screen::coord{1, 0}, u'C', 1, color_id);
    buffer.clear();
    render_damage(buffer, screen, corehost::screen::coord{2, 0});
    const std::u8string color_output{buffer.bytes().begin(), buffer.bytes().end()};
    if (color_output.find(u8"\x1b[0;38;2;17;34;51m") == std::u8string::npos)
    {
        std::fprintf(stderr, "truecolor serialization missing\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_cursor_visibility(buffer, false);
    append_cursor_shape(buffer, corehost::config::cursor_style::beam, true);
    const std::u8string cursor_output{buffer.bytes().begin(), buffer.bytes().end()};
    if (cursor_output != u8"\x1b[?25l\x1b[5 q")
    {
        std::fprintf(stderr, "cursor serialization failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_cursor_shape(buffer, corehost::config::cursor_style::block, true, true);
    const std::u8string default_cursor_output{buffer.bytes().begin(), buffer.bytes().end()};
    if (default_cursor_output != u8"\x1b[0 q")
    {
        std::fprintf(stderr, "default cursor serialization failed\n");
        return EXIT_FAILURE;
    }

    corehost::console::console_state cursor_state{10, 2};
    cursor_state.cursor().visible = false;
    cursor_state.cursor().style = corehost::config::cursor_style::beam;
    buffer.clear();
    render_damage(buffer, screen, corehost::screen::coord{2, 0}, &cursor_state);
    const std::u8string cursor_state_output{buffer.bytes().begin(), buffer.bytes().end()};
    if (cursor_state_output.find(u8"\x1b[?25l") == std::u8string::npos ||
        cursor_state_output.find(u8" q") != std::u8string::npos)
    {
        std::fprintf(stderr, "cursor state render changed terminal profile shape\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_clear_screen(buffer);
    if (buffer.bytes().size() != 4 || buffer.bytes()[0] != 0x1B || buffer.bytes()[1] != u'[')
    {
        std::fprintf(stderr, "clear screen failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_erase_line(buffer, 2);
    if (buffer.bytes().size() != 4 || buffer.bytes()[2] != u'2' || buffer.bytes()[3] != u'K')
    {
        std::fprintf(stderr, "erase line failed\n");
        return EXIT_FAILURE;
    }
    buffer.clear();
    append_erase_display(buffer, 1);
    if (buffer.bytes().size() != 4 || buffer.bytes()[3] != u'J')
    {
        std::fprintf(stderr, "erase display failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_private_mode(buffer, corehost::console::private_mode::mouse_tracking_button, true);
    if (buffer.bytes().size() != 8 || buffer.bytes()[2] != u'?' || buffer.bytes()[7] != u'h')
    {
        std::fprintf(stderr, "private mode sequence failed\n");
        return EXIT_FAILURE;
    }

    buffer.clear();
    append_window_visibility(buffer, true);
    if (buffer.bytes().size() != 4 || buffer.bytes()[0] != 0x1B || buffer.bytes()[1] != u'[' ||
        buffer.bytes()[2] != u'1' || buffer.bytes()[3] != u't')
    {
        std::fprintf(stderr, "window show sequence failed\n");
        return EXIT_FAILURE;
    }
    buffer.clear();
    append_window_visibility(buffer, false);
    if (buffer.bytes().size() != 4 || buffer.bytes()[2] != u'2' || buffer.bytes()[3] != u't')
    {
        std::fprintf(stderr, "window hide sequence failed\n");
        return EXIT_FAILURE;
    }

    std::printf("libvtstate serializer tests passed\n");
    return EXIT_SUCCESS;
}
