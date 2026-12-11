#pragma once

// 无可见载体（L4）：只有消息窗口（GetConsoleWindow 需要），输出增量丢弃。
// 与 pipe/window 载体提供同一组具名操作，defterm_app 只按契约调用：
//   start() / publish() / closed_event() / handle() / stop_and_join()

#include "libconsole/console_output.hpp"
#include "libpseudowindow/pseudo_window_source.hpp"
#include "win32/handle.hpp"

namespace corehost::defterm
{

class null_carrier
{
  public:
    explicit null_carrier(win32::handle_view server = {}) : window_{server}
    {
    }

    null_carrier(const null_carrier &) = delete;
    null_carrier &operator=(const null_carrier &) = delete;

    void start()
    {
        window_.start();
    }

    // 静默模式没有可见输出，载体直接丢弃这一帧。
    void publish(const console::console_output &) noexcept
    {
    }

    [[nodiscard]] win32::event_view closed_event() const noexcept
    {
        return window_.close_requested_event();
    }

    [[nodiscard]] HWND handle() const noexcept
    {
        return window_.handle();
    }

    void stop_and_join()
    {
        window_.stop_and_join();
    }

  private:
    conptyio::pseudo_window_source window_;
};

} // namespace corehost::defterm
