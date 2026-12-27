#pragma once

#include "terminal_sink.hpp"
#include "testing/console_kernel.hpp"

#include <atomic>

namespace corehost::conptyio
{
struct test_event_holder
{
    win32::event event{win32::create_tag, false, false};
    win32::event visibility_event{win32::create_tag, false, false};
    std::atomic<bool> visible{};
};

// 测试用：writer 线程承担 renderer 后，sink 需要真实的 context/shared/event。
// event 必须先于 base 构造，故用私有基类持有。
struct test_terminal_sink : private test_event_holder, public terminal_sink
{
    test_terminal_sink(terminal_writer &writer, console::console_kernel &kernel)
        : test_event_holder{}, terminal_sink{writer,
                                             kernel.context(),
                                             kernel.shared_state(),
                                             test_event_holder::event.view(),
                                             test_event_holder::visibility_event.view(),
                                             visible}
    {
    }

    void kick() noexcept
    {
        event.set();
    }
};
} // namespace corehost::conptyio
