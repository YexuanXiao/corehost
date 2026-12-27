// 窗口输入路径的 Ctrl+C 验证：TranslateMessageEx 会把 Ctrl+C 主要投递成 WM_CHAR；
// 它必须经过共享控制键分类，而不能作为普通字符 3 进入输入队列。
#include "real_window_app.hpp"
#include "win32_transport.hpp"

#include "ntapi/condrv.hpp"
#include "win32/event.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <span>
#include <thread>
#include <utility>
#include <vector>

namespace
{
struct control_state
{
    std::mutex mutex;
    std::vector<std::pair<DWORD, DWORD>> events;
};

class recording_control
{
  public:
    explicit recording_control(std::shared_ptr<control_state> state) noexcept : state_{std::move(state)}
    {
    }

    void deliver(std::span<const std::int32_t> processes, DWORD event, HWND) const noexcept
    {
        std::unique_lock lock{state_->mutex};
        for (const auto process : processes)
        {
            state_->events.emplace_back(event, static_cast<DWORD>(process));
        }
    }

    void deliver(DWORD process, DWORD event, HWND) const noexcept
    {
        std::unique_lock lock{state_->mutex};
        state_->events.emplace_back(event, process);
    }

  private:
    std::shared_ptr<control_state> state_;
};
} // namespace

int main()
{
    win32::handle server = condrv::create_server_handle();
    if (!server.valid())
    {
        std::fprintf(stderr, "server creation failed\n");
        return EXIT_FAILURE;
    }

    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::set_server_info(server.view(), input_event.view());
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), input_event.view(), transport_stop.view()};
    corehost::config::corehost_config config{};
    // 直接调用 on_window_input 的测试主线程不是窗口线程；关闭 UIA，避免
    // submit_view() 触发要求窗口线程的文本变更通知。
    config.accessibility.uia_enable = false;
    corehost::coreio::process_registry processes;
    processes.add(42, 7);
    auto state = std::make_shared<control_state>();
    corehost::window::real_window_app<corehost::coreio::win32_transport, recording_control,
                                      corehost::window::no_connect_initializer>
        app{transport,
            processes,
            server.view(),
            corehost::window::no_connect_initializer{u"test"},
            200,
            100,
            config,
            {},
            u"test",
            input_event.view(),
            recording_control{state}};
    std::thread worker{[&app] { app.run(); }};
    ::Sleep(200);

    corehost::window::window_input_event event;
    event.type = corehost::window::window_input_event::kind::text;
    event.character = u'\x03';
    event.virtual_key = u'C';
    event.scan_code = 0x2E;
    event.control = true;
    event.key_down = true;
    app.on_window_input(event);

    std::vector<std::pair<DWORD, DWORD>> events;
    {
        std::unique_lock lock{state->mutex};
        events = state->events;
    }

    // Ctrl+Break 不经过 WM_CHAR；它走 key 消息路径，也必须进入同一分类入口。
    event = {};
    event.type = corehost::window::window_input_event::kind::key;
    event.virtual_key = VK_CANCEL;
    event.control = true;
    event.key_down = true;
    app.on_window_input(event);
    {
        std::unique_lock lock{state->mutex};
        events = state->events;
    }
    app.request_stop();
    worker.join();

    if (events.size() != 2 || events[0].first != CTRL_C_EVENT || events[0].second != 42 ||
        events[1].first != CTRL_BREAK_EVENT || events[1].second != 42)
    {
        std::fprintf(stderr, "window control event mismatch count=%zu\n", events.size());
        return EXIT_FAILURE;
    }

    std::printf("window Ctrl+C input passed\n");
    return EXIT_SUCCESS;
}
