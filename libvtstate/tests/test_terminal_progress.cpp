// 终端的"已告知光标位置"（terminal_progress）属于 VT 载体，不属于控制台状态：
// render_damage 用它省掉冗余 CUP，behavior 必须可预测：
//   - 无进度信息：第一行从 CUP 开始；
//   - 已在 (0,0)：用 CR 回车，不发 CUP；
//   - 在别的列：仍发 CUP。

#include "viewport.hpp"

#include "screen_buffer.hpp"
#include "terminal_progress.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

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

[[nodiscard]] std::string render_scene(const corehost::vtstate::terminal_progress *progress)
{
    corehost::screen::screen_buffer buffer{corehost::interop::cell_extent{10, 2}};
    (void)buffer.write_text_lines(u"AB", corehost::config::default_text_measurement, false,
                                  corehost::screen::default_cell_style, true, corehost::interop::to_row_count(0),
                                  corehost::interop::to_row_count(buffer.height() - 1), true,
                                  corehost::screen::no_cell_hyperlink);

    corehost::vtserializer::byte_buffer output;
    corehost::vtserializer::render_damage(output, buffer, buffer.cursor_position(), nullptr,
                                          static_cast<std::size_t>(-1), true, true, progress);
    return std::string{reinterpret_cast<const char *>(output.bytes().data()), output.bytes().size()};
}
} // namespace

int main()
{
    namespace vtstate = corehost::vtstate;

    const auto no_progress = render_scene(nullptr);
    check(no_progress.find("\x1b[1;1H") != std::string::npos, "unknown progress must emit CUP");

    vtstate::terminal_progress at_origin;
    at_origin.note(0, 0);
    const auto at_origin_output = render_scene(&at_origin);
    check(at_origin_output.find("\x1b[1;1H") == std::string::npos, "known cursor at origin must not repeat CUP");
    check(at_origin_output.find('\r') == std::string::npos, "known cursor at origin must not emit CR");

    vtstate::terminal_progress elsewhere;
    elsewhere.note(0, 1); // 不同行：CR 不够，必须 CUP
    const auto elsewhere_output = render_scene(&elsewhere);
    check(elsewhere_output.find("\x1b[1;1H") != std::string::npos, "cursor elsewhere must emit CUP");

    // invalidate 后回到"未知"路径。
    elsewhere.invalidate();
    check(!elsewhere.valid(), "invalidate must clear validity");
    const auto invalidated = render_scene(&elsewhere);
    check(invalidated.find("\x1b[1;1H") != std::string::npos, "invalidated progress must emit CUP");

    if (failures != 0)
    {
        std::fprintf(stderr, "terminal progress test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("terminal progress test passed\n");
    return EXIT_SUCCESS;
}
