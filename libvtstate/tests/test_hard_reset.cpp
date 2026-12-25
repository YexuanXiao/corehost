// RIS（ESC c）硬复位必须回到初始状态：
//   清屏并释放历史、光标归位、退出备用屏、私有模式/SGR/制表位/滚动区域/
//   字符集回默认；同时把"历史已清 / 备用屏已切换"通知输出侧。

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
    namespace interop = corehost::interop;

    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    screen::screen_buffer buffer{interop::cell_extent{10, 5}};
    corehost::console::console_state state{10, 5};
    corehost::vtstate::state_applier applier;

    // 造历史、进备用屏、拨乱需要复位的状态。
    (void)buffer.write_text_lines(u"hello", state.measurement, state.ambiguous_is_wide, state.default_style,
                                  state.processed_output(), state.scroll_top(), state.scroll_bottom(), true,
                                  state.default_hyperlink);
    buffer.scroll_up(1);
    check(buffer.history_size() != 0, "history must exist before RIS");

    applier.apply_alternate_buffer(true, buffer, state);
    check(buffer.alternate_active(), "alternate buffer must be active before RIS");

    state.tabs().clear();
    state.tabs().set(interop::to_column_count(3), true);
    buffer.set_cursor_position(std::size_t{4}, std::size_t{2});
    state.insert_mode = true;
    state.set_private_mode(corehost::console::private_mode::origin, true);
    state.default_style = static_cast<screen::cell_style>(1);
    state.default_attributes = 0x0F;
    state.line_drawing_charset = true;
    state.set_keypad_application(true);
    state.set_private_mode(1, true);
    state.set_private_mode(7, false);
    state.set_scroll_region(interop::to_row_count(2), interop::to_row_count(3), buffer.height());
    state.set_private_mode(corehost::console::private_mode::cursor_visible, false);
    state.cursor().default_shape = false;

    const auto result = parser.parse(u"\x1b"
                                     u"c");
    check(result.id == vtparser::vt_message_id::reset &&
              result.message.payload.reset.kind == vtparser::vt_reset_payload::scope::full,
          "ESC c must parse as hard reset");
    check(corehost::vtstate::apply(result.id, result.message, buffer, state, applier), "hard reset must be applied");

    check(!buffer.alternate_active(), "alternate buffer must be left");
    check(buffer.history_size() == 0, "history must be released");
    check(buffer.at(0, 0).text_unit() == u' ', "screen must be cleared");
    check(buffer.cursor_x() == 0 && buffer.cursor_y() == 0, "cursor must be homed");

    check(!state.insert_mode, "insert mode must be reset");
    check(!state.private_mode_enabled(corehost::console::private_mode::origin), "origin mode must be reset");
    check(state.default_style == screen::default_cell_style, "SGR style must be default");
    check(state.default_attributes == 0x07, "SGR attributes must be default");
    check(!state.line_drawing_charset, "charset must be ASCII");
    check(!state.private_mode_enabled(corehost::console::private_mode::keypad_application), "keypad must be numeric");
    check(!state.private_mode_enabled(corehost::console::private_mode::cursor_keys), "cursor keys must be normal");
    check(state.private_mode_enabled(corehost::console::private_mode::auto_wrap), "autowrap must be on");
    check(state.scroll_top() == 0 && state.scroll_bottom() == static_cast<interop::row_count>(buffer.height() - 1),
          "scroll region must cover the screen");
    check(state.cursor().visible, "cursor must be visible");
    check(state.cursor().default_shape, "cursor shape must be the profile default");

    // 制表位回到每 8 列一个的默认值，自定义的第 3 列被清除。
    check(state.tabs()[interop::to_column_count(0)], "default tab stop at column 0");
    check(state.tabs()[interop::to_column_count(8)], "default tab stop at column 8");
    check(!state.tabs()[interop::to_column_count(3)], "custom tab stop must be cleared");

    // 输出侧通知。
    check(state.output.scrollback_cleared, "scrollback_cleared must be set");
    check(state.output.alternate_changed, "alternate_changed must be set");
    check(state.output.viewport_changed, "viewport_changed must be set");

    if (failures != 0)
    {
        std::fprintf(stderr, "hard reset test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("hard reset test passed\n");
    return EXIT_SUCCESS;
}
