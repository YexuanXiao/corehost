#include "real_window_source.hpp"
#include "win32/srwlock.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <shared_mutex>
#include <vector>

namespace
{

struct key_probe
{
    win32::srwlock lock;
    std::vector<corehost::window::window_input_event> events;

    bool on_window_input(const corehost::window::window_input_event &event)
    {
        if (event.type == corehost::window::window_input_event::kind::key ||
            event.type == corehost::window::window_input_event::kind::text)
        {
            std::unique_lock<win32::srwlock> guard{lock};
            events.push_back(event);
        }
        return false;
    }
};

// The window can deliver unrelated events, so match by the fields under test.
bool wait_key_event(key_probe &probe, corehost::window::window_input_event &event, std::size_t &scanned, bool text,
                    bool key_down, std::uint16_t repeat_count, bool key_repeat)
{
    for (int i = 0; i < 100; ++i)
    {
        {
            std::shared_lock<win32::srwlock> guard{probe.lock};
            while (scanned < probe.events.size())
            {
                const auto &candidate = probe.events[scanned++];
                if ((candidate.type == corehost::window::window_input_event::kind::text) == text &&
                    candidate.key_down == key_down && candidate.repeat_count == repeat_count &&
                    candidate.key_repeat == key_repeat)
                {
                    event = candidate;
                    return true;
                }
            }
        }
        ::Sleep(5);
    }
    return false;
}

} // namespace

int main()
{
    key_probe probe;
    corehost::config::corehost_config config{};
    corehost::window::real_window_source<key_probe> source{config, {}, probe};
    source.set_initial_size(SIZE{200, 100});
    source.set_initial_title(u"test");
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return EXIT_FAILURE;
    }

    // WM_KEYDOWN carries repeat count and the previous-key-state bit.
    const LPARAM down_lparam = static_cast<LPARAM>(2u | (0x48u << 16) | (1u << 30));
    if (::PostMessageW(source.handle(), WM_KEYDOWN, VK_UP, down_lparam) == FALSE)
    {
        std::fprintf(stderr, "key down post failed\n");
        source.stop_and_join();
        return EXIT_FAILURE;
    }
    std::size_t scanned = 0;
    corehost::window::window_input_event event;
    const bool down = wait_key_event(probe, event, scanned, false, true, 2, true);

    // WM_KEYUP is now forwarded for Win32 Input Mode.
    const LPARAM up_lparam = static_cast<LPARAM>(1u | (0x48u << 16) | (1u << 30) | (1u << 31));
    if (::PostMessageW(source.handle(), WM_KEYUP, VK_UP, up_lparam) == FALSE)
    {
        std::fprintf(stderr, "key up post failed\n");
        source.stop_and_join();
        return EXIT_FAILURE;
    }
    const bool up = wait_key_event(probe, event, scanned, false, false, 1, false);

    // WM_CHAR carries the translated character and repeat information too.
    const LPARAM char_lparam = static_cast<LPARAM>(3u | (0x1Eu << 16) | (1u << 30));
    if (::PostMessageW(source.handle(), WM_CHAR, u'a', char_lparam) == FALSE)
    {
        std::fprintf(stderr, "char post failed\n");
        source.stop_and_join();
        return EXIT_FAILURE;
    }
    const bool text = wait_key_event(probe, event, scanned, true, true, 3, true);

    source.stop_and_join();
    if (!down || !up || !text)
    {
        std::fprintf(stderr, "key events missing (down=%d up=%d text=%d)\n", down ? 1 : 0, up ? 1 : 0, text ? 1 : 0);
        return EXIT_FAILURE;
    }

    std::printf("real window key passed\n");
    return EXIT_SUCCESS;
}
