// DECSTR（CSI ! p）软复位必须复原终端语义状态：
//   SGR、插入/原点模式、自动换行、光标键、光标可见性与形状、数字键盘、
//   滚动区域、字符集；同时不动屏幕内容、历史、光标位置与制表位。

#include "apply.hpp"
#include "vtstate.hpp"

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
    namespace screen = corehost::screen;

    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    screen::screen_buffer buffer{corehost::interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    // 先把状态拨离默认值。
    (void)buffer.write_text_lines(u"hello", state.measurement, state.ambiguous_is_wide, state.default_style,
                                  state.processed_output(), state.scroll_top(), state.scroll_bottom(), true,
                                  state.default_hyperlink);
    state.insert_mode = true;
    state.set_private_mode(corehost::console::private_mode::origin, true);
    state.default_style = static_cast<screen::cell_style>(1);
    state.default_attributes = 0x0F;
    state.line_drawing_charset = true;
    state.set_keypad_application(true);
    state.set_private_mode(1, true);
    state.set_private_mode(7, false);
    state.set_scroll_region(corehost::interop::to_row_count(2), corehost::interop::to_row_count(3), buffer.height());
    state.set_private_mode(corehost::console::private_mode::cursor_visible, false);
    state.cursor().default_shape = false;

    const auto result = parser.parse(u"\x1b[!p");
    check(result.id == vtparser::vt_message_id::reset &&
              result.message.payload.reset.kind == vtparser::vt_reset_payload::scope::soft,
          "CSI ! p must parse as soft reset");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "soft reset must be applied");

    check(state.insert_mode == false, "insert mode must be reset");
    check(!state.private_mode_enabled(corehost::console::private_mode::origin), "origin mode must be reset");
    check(state.default_style == screen::default_cell_style, "SGR style must be default");
    check(state.default_attributes == 0x07, "SGR attributes must be default");
    check(state.line_drawing_charset == false, "charset must be ASCII");
    check(!state.private_mode_enabled(corehost::console::private_mode::keypad_application), "keypad must be numeric");
    check(!state.private_mode_enabled(corehost::console::private_mode::cursor_keys), "cursor keys must be normal");
    check(state.private_mode_enabled(corehost::console::private_mode::auto_wrap), "autowrap must be on");
    check(state.scroll_top() == 0 &&
              state.scroll_bottom() == static_cast<corehost::interop::row_count>(buffer.height() - 1),
          "scroll region must cover the screen");
    check(state.cursor().visible, "cursor must be visible");
    check(state.cursor().default_shape, "cursor shape must be the profile default");

    // 屏幕与光标位置不受软复位影响。
    check(buffer.at(0, 0).primary() == u'h' && buffer.at(4, 0).primary() == u'o', "screen content must survive");
    check(buffer.cursor_x() == 5 && buffer.cursor_y() == 0, "cursor position must survive");

    if (failures != 0)
    {
        std::fprintf(stderr, "soft reset test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("soft reset test passed\n");
    return EXIT_SUCCESS;
}
