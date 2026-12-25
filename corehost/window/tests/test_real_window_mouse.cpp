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
// UI 线程持锁直写：接收者把鼠标事件收进队列，供下面的匹配使用。测试主线程
// 读取队列时必须走同一把锁。
struct mouse_probe
{
    win32::srwlock lock;
    std::vector<corehost::window::window_input_event> events;

    bool on_window_input(const corehost::window::window_input_event &event)
    {
        if (event.type == corehost::window::window_input_event::kind::mouse)
        {
            std::unique_lock<win32::srwlock> guard{lock};
            events.push_back(event);
        }
        return false;
    }
};

// 等到一个"指定"的鼠标事件。窗口会自动产生 WM_MOUSELEAVE 之类的附加事件，
// 因此这里按坐标与按键状态匹配，而不是假定"下一个鼠标事件就是我刚投递的那个"。
bool wait_mouse(mouse_probe &probe, corehost::window::window_input_event &event, std::int16_t x, std::int16_t y,
                bool button_down)
{
    std::size_t scanned = 0;
    for (int i = 0; i < 100; ++i)
    {
        {
            std::shared_lock<win32::srwlock> guard{probe.lock};
            while (scanned < probe.events.size())
            {
                event = probe.events[scanned++];
                if (event.mouse_x == x && event.mouse_y == y && event.button_down == button_down)
                {
                    return true;
                }
            }
        }
        ::Sleep(5);
    }
    return false;
}

bool wait_horizontal_wheel(mouse_probe &probe, corehost::window::window_input_event &event)
{
    std::size_t scanned = 0;
    for (int i = 0; i < 100; ++i)
    {
        {
            std::shared_lock<win32::srwlock> guard{probe.lock};
            while (scanned < probe.events.size())
            {
                event = probe.events[scanned++];
                if (event.wheel_horizontal && event.wheel_delta != 0)
                {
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
    mouse_probe probe;
    corehost::config::corehost_config config{};
    corehost::window::real_window_source<mouse_probe> source{config, {}, probe};
    source.set_initial_size(SIZE{200, 100});
    source.set_initial_title(u"test");
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return EXIT_FAILURE;
    }

    corehost::window::window_input_event event;

    (void)::PostMessageW(source.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 20));
    const bool down = wait_mouse(probe, event, 10, 20, true);

    (void)::PostMessageW(source.handle(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(30, 40));
    const bool move = wait_mouse(probe, event, 30, 40, true);

    (void)::PostMessageW(source.handle(), WM_LBUTTONUP, 0, MAKELPARAM(50, 60));
    const bool up = wait_mouse(probe, event, 50, 60, false);

    (void)::PostMessageW(source.handle(), WM_MOUSEHWHEEL, MAKEWPARAM(0, WHEEL_DELTA), MAKELPARAM(10, 20));
    const bool horizontal_wheel = wait_horizontal_wheel(probe, event);

    source.stop_and_join();
    if (!down || !move || !up || !horizontal_wheel)
    {
        std::fprintf(stderr, "mouse events missing (down=%d move=%d up=%d hwheel=%d)\n", down ? 1 : 0, move ? 1 : 0,
                     up ? 1 : 0, horizontal_wheel ? 1 : 0);
        return EXIT_FAILURE;
    }

    std::printf("real window mouse passed\n");
    return EXIT_SUCCESS;
}
