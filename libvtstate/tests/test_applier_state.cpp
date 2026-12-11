// state_applier 只应通过 console_state 读取文本测量配置，并且两个 applier
// （输出方向 console_api 与输入方向 console_kernel_ingress）共享同一个
// sixel 图像 id 计数器。这里直接验证这两个"单一来源"约束。

#include "apply.hpp"
#include "vtstate.hpp"

#include <cstdio>
#include <cstdlib>

namespace
{
namespace vtparser = corehost::vtparser;
namespace screen = corehost::screen;

bool feed_text(corehost::vtstate::state_applier &applier, screen::screen_buffer &buffer,
               corehost::console::console_state &state, std::u16string_view text)
{
    corehost::utility::raw_u16buffer raw;
    vtparser::vt_parser parser{raw};
    std::size_t offset = 0;
    bool saw_text = false;
    while (offset < text.size())
    {
        const auto result = parser.parse(text.substr(offset));
        offset += result.consumed;
        if (result.id != vtparser::vt_message_id::continue_text && result.id != vtparser::vt_message_id::text_ascii)
        {
            break;
        }
        saw_text = true;
        applier.apply_text(result.message, buffer, state, result.id);
        parser.reset();
    }
    return saw_text;
}
} // namespace

int main()
{
    corehost::vtstate::state_applier applier;

    // 1) 同一个 applier 跟随 state.ambiguous_is_wide 的变化。
    corehost::console::console_state state{20, 5};
    state.measurement = corehost::config::text_measurement::wcswidth;
    state.ambiguous_is_wide = false;

    screen::screen_buffer narrow_buffer{corehost::interop::cell_extent{20, 5}};
    if (!feed_text(applier, narrow_buffer, state, u"\u00B1"))
    {
        std::fprintf(stderr, "ambiguous text not parsed\n");
        return EXIT_FAILURE;
    }
    const auto narrow_cursor = narrow_buffer.cursor_x();

    state.ambiguous_is_wide = true;
    screen::screen_buffer wide_buffer{corehost::interop::cell_extent{20, 5}};
    if (!feed_text(applier, wide_buffer, state, u"\u00B1"))
    {
        std::fprintf(stderr, "ambiguous text not parsed (wide)\n");
        return EXIT_FAILURE;
    }
    const auto wide_cursor = wide_buffer.cursor_x();

    if (narrow_cursor != 1 || wide_cursor != 2)
    {
        std::fprintf(stderr, "measurement did not follow state: narrow=%zu wide=%zu\n", narrow_cursor, wide_cursor);
        return EXIT_FAILURE;
    }
    if (!wide_buffer.at(0, 0).is_wide() || !wide_buffer.at(1, 0).is_continuation())
    {
        std::fprintf(stderr, "ambiguous cell is not wide\n");
        return EXIT_FAILURE;
    }

    // 2) 两个 applier 共用 state 里的 sixel id 计数器。
    state.next_sixel_image_id = 1;
    corehost::vtstate::state_applier first;
    corehost::vtstate::state_applier second;
    screen::screen_buffer image_buffer{corehost::interop::cell_extent{20, 5}};
    const std::u16string_view sixel = u"\x1bPq#0;2;100;100;100#0!8~\x1b\\";
    if (!first.apply_image(sixel, image_buffer, state))
    {
        std::fprintf(stderr, "first sixel not applied\n");
        return EXIT_FAILURE;
    }
    if (!second.apply_image(sixel, image_buffer, state))
    {
        std::fprintf(stderr, "second sixel not applied\n");
        return EXIT_FAILURE;
    }
    if (state.next_sixel_image_id != 3)
    {
        std::fprintf(stderr, "sixel ids not shared: next=%u\n", state.next_sixel_image_id);
        return EXIT_FAILURE;
    }

    std::printf("applier state test passed\n");
    return EXIT_SUCCESS;
}
