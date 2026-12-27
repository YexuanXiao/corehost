// console_context 是纯状态对象：屏幕、终端状态、输入缓冲区/通道。
// 它没有锁、事件与 api；输入通道必须绑定到 context 自己的输入缓冲区。

#include "console_context.hpp"
#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>
#include <span>

int main()
{
    namespace console = corehost::console;
    namespace consoleinput = corehost::consoleinput;

    win32::event input_event{win32::create_tag, true, false};
    console::console_context context{corehost::interop::cell_extent{20, 5},
                                     input_event.view(),
                                     {},
                                     corehost::config::default_text_measurement,
                                     false,
                                     console::console_state::default_output_mode,
                                     corehost::config::default_scrollback_lines};
    console::console_context terminal_context{corehost::interop::cell_extent{20, 5},
                                              input_event.view(),
                                              {},
                                              corehost::config::default_text_measurement,
                                              false,
                                              console::console_state::terminal_output_mode,
                                              corehost::config::default_scrollback_lines};
    if ((terminal_context.state().output_mode & console::console_state::terminal_output_mode) !=
        console::console_state::terminal_output_mode)
    {
        std::fprintf(stderr, "context must initialize the requested output mode\n");
        return EXIT_FAILURE;
    }

    if (context.screen().width() != 20 || context.screen().height() != 5)
    {
        std::fprintf(stderr, "context must expose the initial size\n");
        return EXIT_FAILURE;
    }

    // 输入通道写的是 context 自己的缓冲区。
    context.input().push(consoleinput::input_event{consoleinput::key_event{u'A'}});
    if (context.input().record_count() != 1)
    {
        std::fprintf(stderr, "input channel must be bound to the context buffer\n");
        return EXIT_FAILURE;
    }

    // take_output 消费 context 的输出增量。
    context.state().output.cursor_changed = true;
    const auto output = context.take_output();
    if (!output.cursor_changed || context.state().output.cursor_changed)
    {
        std::fprintf(stderr, "take_output must consume the cursor delta\n");
        return EXIT_FAILURE;
    }

    // resize / clear_screen 只动 context 自己的状态。
    context.resize(10, 3);
    if (context.screen().width() != 10 || context.screen().height() != 3)
    {
        std::fprintf(stderr, "context resize failed\n");
        return EXIT_FAILURE;
    }

    context.screen().set_cursor_position(2, 1);
    (void)context.screen().write_text_lines(u"KEEP", context.state().measurement, context.state().ambiguous_is_wide,
                                            context.state().default_style, false, 0, 2, true);
    context.screen().set_cursor_position(2, 1);
    context.clear_screen(true);
    if (context.screen().cursor_x() != 2 || context.screen().cursor_y() != 0 ||
        context.screen().at(2, 0).primary() != u'K' || context.screen().at(5, 0).primary() != u'P' ||
        !context.screen().at(0, 1).is_blank())
    {
        std::fprintf(stderr, "context keep-cursor clear failed\n");
        return EXIT_FAILURE;
    }

    context.clear_screen();
    if (context.screen().cursor_x() != 0 || context.screen().cursor_y() != 0 || !context.screen().at(2, 0).is_blank())
    {
        std::fprintf(stderr, "context clear failed\n");
        return EXIT_FAILURE;
    }

    std::printf("console context test passed\n");
    return EXIT_SUCCESS;
}
