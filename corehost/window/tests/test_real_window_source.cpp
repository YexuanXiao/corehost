#include "real_window_source.hpp"
#include "test_noop_receiver.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

#include <Windows.h>

namespace
{
struct collected
{
    std::vector<char16_t> characters;
    std::vector<char16_t> keys;

    // UI 线程持锁直写：测试接收者直接收下文本事件。
    bool on_window_input(const corehost::window::window_input_event &event)
    {
        if (event.type == corehost::window::window_input_event::kind::text)
        {
            characters.push_back(event.character);
        }
        else if (event.type == corehost::window::window_input_event::kind::key)
        {
            keys.push_back(event.virtual_key != 0 ? event.virtual_key : event.character);
        }
        return false;
    }
};

[[nodiscard]] bool wait_for(const collected &state, std::size_t expected)
{
    for (int i = 0; i < 200; ++i)
    {
        if (state.characters.size() >= expected)
        {
            return true;
        }
        ::Sleep(10);
    }
    return false;
}
} // namespace

int main()
{
    collected state;
    std::size_t index = 0;
    corehost::window::real_window_source<collected> source{SIZE{100, 100}, false, {}, u"test", state};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "real window source create failed\n");
        return EXIT_FAILURE;
    }

    for (const auto character : {u'A', u'B', u'C'})
    {
        if (::PostMessageW(source.handle(), WM_CHAR, character, 0) == FALSE)
        {
            std::fprintf(stderr, "real window post failed\n");
            return EXIT_FAILURE;
        }
    }

    for (const auto character : {u'A', u'B', u'C'})
    {
        if (!wait_for(state, ++index))
        {
            std::fprintf(stderr, "real window event missing char=%c\n", static_cast<char>(character));
            return EXIT_FAILURE;
        }

        if (state.characters[index - 1] != character)
        {
            std::fprintf(stderr, "real window text event mismatch\n");
            return EXIT_FAILURE;
        }
    }

    if (::PostMessageW(source.handle(), WM_SYSCHAR, u'f', 0x00210001) == FALSE)
    {
        std::fprintf(stderr, "real window syschar post failed\n");
        return EXIT_FAILURE;
    }
    for (int i = 0; i < 200 && state.keys.empty(); ++i)
    {
        ::Sleep(10);
    }
    if (state.keys.empty() || state.keys.front() != 0x46)
    {
        std::fprintf(stderr, "syschar was not delivered as Alt+F key\n");
        return EXIT_FAILURE;
    }

    (void)::PostMessageW(source.handle(), WM_CLOSE, 0, 0);
    source.stop_and_join();

    corehost::window::window_launch_options launch;
    launch.use_position = true;
    launch.x = 123;
    launch.y = 77;
    corehost::window::test::noop_receiver positioned_receiver;
    corehost::window::real_window_source<corehost::window::test::noop_receiver> positioned{
        SIZE{100, 100}, false, launch, u"test", positioned_receiver};
    positioned.start();
    RECT positioned_rect{};
    if (::GetWindowRect(positioned.handle(), &positioned_rect) == FALSE || positioned_rect.left != 123 ||
        positioned_rect.top != 77)
    {
        std::fprintf(stderr, "real window startup position mismatch\n");
        return EXIT_FAILURE;
    }
    positioned.stop_and_join();

    std::printf("real window source test passed\n");
    return EXIT_SUCCESS;
}
