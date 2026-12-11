// input_channel 的 ready 事件表达"队列非空"这个电平：
//   - push 后置位；
//   - 只有把队列读空时才允许复位（还有记录时必须保持置位，否则等待方丢失唤醒）；
//   - clear() 清空后必须复位。
// 这里直接验证这三个不变量。

#include "input.hpp"

#include "win32/event.hpp"
#include "win32/wait.hpp"
#include <cstdio>
#include <cstdlib>
#include <span>

#include <Windows.h>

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

[[nodiscard]] bool signaled(HANDLE event) noexcept
{
    return win32::wait_one(win32::handle_view{event}, 0).signaled();
}

[[nodiscard]] corehost::consoleinput::input_event make_key() noexcept
{
    corehost::consoleinput::input_event event{};
    event.reset(corehost::consoleinput::input_event_type::key);
    event.key().key_down = true;
    return event;
}
} // namespace

int main()
{
    win32::event ready{win32::create_tag, true, false};
    win32::event space{win32::create_tag, true, false};
    corehost::consoleinput::input_state state;
    corehost::consoleinput::input_channel queue{state, ready.view(), space.view()};

    check(!signaled(ready.get()), "ready must start reset");

    queue.push(make_key());
    queue.push(make_key());
    check(signaled(ready.get()), "push must signal ready");

    corehost::consoleinput::input_event event{};
    check(queue.read(std::span{&event, 1}) == 1, "first read must return one event");
    check(signaled(ready.get()), "ready must stay set while records remain");

    check(queue.read(std::span{&event, 1}) == 1, "second read must return one event");
    check(!signaled(ready.get()), "ready must reset after the queue drains");

    queue.push(make_key());
    check(signaled(ready.get()), "push after drain must signal ready");
    queue.clear();
    check(!signaled(ready.get()), "clear must reset ready");

    if (failures != 0)
    {
        std::fprintf(stderr, "input ready test failed: %d\n", failures);
        return EXIT_FAILURE;
    }

    std::printf("input ready test passed\n");
    return EXIT_SUCCESS;
}
