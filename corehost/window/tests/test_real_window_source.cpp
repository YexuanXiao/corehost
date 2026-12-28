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
    std::size_t resizes{};
    std::size_t minimizes{};
    corehost::interop::window_extent last_resize{};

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
        else if (event.type == corehost::window::window_input_event::kind::resize)
        {
            ++resizes;
            last_resize = event.size;
        }
        else if (event.type == corehost::window::window_input_event::kind::minimize)
        {
            ++minimizes;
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
    corehost::config::corehost_config config{};
    corehost::window::real_window_source<collected> source{config, {}, state};
    source.set_initial_size(SIZE{100, 100});
    source.set_initial_title(u"test");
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

    const auto resizes_before = state.resizes;
    if (::PostMessageW(source.handle(), WM_SIZE, SIZE_RESTORED, MAKELPARAM(200, 150)) == FALSE)
    {
        std::fprintf(stderr, "real window resize post failed\n");
        return EXIT_FAILURE;
    }
    for (int i = 0; i < 200 && state.resizes == resizes_before; ++i)
    {
        ::Sleep(10);
    }
    if (state.resizes == resizes_before || state.last_resize.width != 200 || state.last_resize.height != 150 ||
        source.client_size().cx != 200 || source.client_size().cy != 150)
    {
        std::fprintf(stderr, "real window resize event mismatch\n");
        return EXIT_FAILURE;
    }

    const auto resizes_after_restore = state.resizes;
    if (::PostMessageW(source.handle(), WM_SIZE, SIZE_MINIMIZED, 0) == FALSE)
    {
        std::fprintf(stderr, "real window minimize post failed\n");
        return EXIT_FAILURE;
    }
    for (int i = 0; i < 200 && state.minimizes == 0; ++i)
    {
        ::Sleep(10);
    }
    if (state.minimizes != 1)
    {
        std::fprintf(stderr, "real window minimize event missing\n");
        return EXIT_FAILURE;
    }
    if (state.resizes != resizes_after_restore)
    {
        std::fprintf(stderr, "minimize was delivered as a resize\n");
        return EXIT_FAILURE;
    }
    if (source.client_size().cx != 200 || source.client_size().cy != 150)
    {
        std::fprintf(stderr, "minimize changed the last client size\n");
        return EXIT_FAILURE;
    }

    const auto resizes_after_minimize = state.resizes;
    if (::PostMessageW(source.handle(), WM_SIZE, SIZE_RESTORED, MAKELPARAM(200, 150)) == FALSE)
    {
        std::fprintf(stderr, "real window restore resize post failed\n");
        return EXIT_FAILURE;
    }
    for (int i = 0; i < 200 && state.resizes == resizes_after_minimize; ++i)
    {
        ::Sleep(10);
    }
    if (state.resizes == resizes_after_minimize || source.client_size().cx != 200 || source.client_size().cy != 150)
    {
        std::fprintf(stderr, "real window restore resize event missing\n");
        return EXIT_FAILURE;
    }

    (void)::PostMessageW(source.handle(), WM_CLOSE, 0, 0);
    source.stop_and_join();

    std::printf("real window source test passed\n");
    return EXIT_SUCCESS;
}
