// 窗口选区可以跨滚动历史；取文本必须用「历史行 + 可见行」的虚拟坐标。
// 真实 bug：滚动到历史后选择文本，console_state 只保存可见行选区，
// Ctrl+C 看不到选区，所以什么也没复制。

#include "console_state.hpp"
#include "screen_buffer.hpp"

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

struct fixture
{
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{8, 2}};
    corehost::console::console_state state{8, 2};

    void write_row(std::u16string_view text)
    {
        buffer.set_cursor_position(std::size_t{0}, std::size_t{0});
        (void)buffer.write_text_lines(text, state.measurement, state.ambiguous_is_wide, state.default_style, false,
                                      state.scroll_top(), state.scroll_bottom(), true, state.default_hyperlink);
    }
};
} // namespace

int main()
{
    using corehost::console::selection_mode;
    using corehost::console::selection_range;
    using corehost::console::selection_text_into;

    // 历史两行：HIST / ORY；可见区写 VIS。
    fixture f;
    f.write_row(u"HIST");
    f.buffer.scroll_up(1);
    f.buffer.clear_damage();
    f.write_row(u"ORY");
    f.buffer.scroll_up(1);
    f.buffer.clear_damage();
    f.buffer.set_cursor_position(std::size_t{0}, std::size_t{0});
    (void)f.buffer.write_text_lines(u"VIS", f.state.measurement, f.state.ambiguous_is_wide, f.state.default_style,
                                    false, f.state.scroll_top(), f.state.scroll_bottom(), true,
                                    f.state.default_hyperlink);
    check(f.buffer.history_size() == 2, "test setup must have two history rows");

    // 1) 纯历史选区（文本模式）。
    {
        const selection_range range{
            .active = true, .mode = selection_mode::text, .anchor_x = 0, .anchor_y = 0, .caret_x = 4, .caret_y = 1};
        std::u16string text;
        selection_text_into(f.buffer, range, text);
        check(text == u"HIST\nORY", "history text selection must copy history rows");
    }

    // 2) 跨历史与可见区的选区。
    {
        const selection_range range{
            .active = true, .mode = selection_mode::text, .anchor_x = 0, .anchor_y = 1, .caret_x = 3, .caret_y = 2};
        std::u16string text;
        selection_text_into(f.buffer, range, text);
        check(text == u"ORY\nVIS", "selection may span history and visible rows");
    }

    // 3) 行模式取整行。
    {
        const selection_range range{
            .active = true, .mode = selection_mode::line, .anchor_x = 2, .anchor_y = 0, .caret_x = 2, .caret_y = 0};
        std::u16string text;
        selection_text_into(f.buffer, range, text);
        check(text == u"HIST", "line mode must copy the whole history row");
    }

    // 4) 矩形模式（只取列 0..1）。
    {
        const selection_range range{
            .active = true, .mode = selection_mode::block, .anchor_x = 0, .anchor_y = 0, .caret_x = 1, .caret_y = 1};
        std::u16string text;
        selection_text_into(f.buffer, range, text);
        check(text == u"HI\nOR", "block mode must copy the same columns from history rows");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "selection history test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("selection history test passed\n");
    return EXIT_SUCCESS;
}
