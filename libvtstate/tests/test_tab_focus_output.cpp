// 输出方向的制表符语义：
//   - 普通 TAB（HT）与 `CSI I`（无参数）都前进到下一个制表位；
//   - `CSI n I` 前进 n 个制表位，`CSI n Z` 后退 n 个；
//   - `CSI O`（焦点离开）在输出方向没有动作。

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

struct fixture
{
    corehost::utility::raw_u16buffer raw;
    corehost::vtparser::vt_parser<corehost::vtparser::vt_direction::output> parser{raw};
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{40, 2}};
    corehost::console::console_state state{40, 2};
    corehost::vtstate::state_applier applier;

    void feed(std::u16string_view text)
    {
        auto remaining = text;
        while (!remaining.empty())
        {
            const auto result = parser.parse(remaining);
            remaining.remove_prefix(result.consumed);
            if (result.id == corehost::vtparser::vt_message_id::continue_)
            {
                break;
            }
            const auto applied = corehost::vtstate::apply(result.id, result.message, buffer, state, applier);
            check(applied, "sequence must be handled by the output direction");
            parser.reset();
        }
    }
};
} // namespace

int main()
{
    // 1) CSI I 无参数：前进一个制表位，与 HT 一致。
    {
        fixture f;
        f.feed(u"\x1b[I");
        check(f.buffer.cursor_x() == 8, "CSI I must advance to the next tab stop");

        f.feed(u"\t");
        check(f.buffer.cursor_x() == 16, "HT must keep advancing to the next tab stop");
    }

    // 2) CSI 2 I：前进两个制表位。
    {
        fixture f;
        f.feed(u"\x1b[2I");
        check(f.buffer.cursor_x() == 16, "CSI 2 I must advance two tab stops");
    }

    // 3) CSI 2 Z：后退两个制表位。
    {
        fixture f;
        f.feed(u"\x1b[5I");
        check(f.buffer.cursor_x() == 32, "CSI 5 I clamps at the last tab stop");
        f.feed(u"\x1b[2Z");
        check(f.buffer.cursor_x() == 16, "CSI 2 Z must go back two tab stops");
    }

    // 4) CSI O：输出方向不动光标。
    {
        fixture f;
        f.feed(u"\x1b[I");
        f.feed(u"\x1b[O");
        check(f.buffer.cursor_x() == 8, "CSI O must not move the cursor");
    }

    if (failures != 0)
    {
        std::fprintf(stderr, "tab focus output test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("tab focus output test passed\n");
    return EXIT_SUCCESS;
}
