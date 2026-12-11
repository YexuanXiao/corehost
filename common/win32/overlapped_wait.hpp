#pragma once

#include "win32/handle.hpp"
#include "win32/wait.hpp"

#include <Windows.h>

#include <cassert>

namespace win32
{

enum class overlapped_status
{
    completed,
    stopped,
};

// 等待一个已经返回 ERROR_IO_PENDING 的 overlapped 操作。
// stop 先于完成时取消该操作并等待它的完成事件，保证调用方可以安全销毁 OVERLAPPED。
[[nodiscard]] inline overlapped_status wait_overlapped_or_stop(handle_view io, handle_view io_event, handle_view stop,
                                                               OVERLAPPED &overlapped)
{
    const auto result = win32::wait_any(io_event, stop, INFINITE);
    assert(result.signaled());

    if (result.index == 1)
    {
        if (::CancelIoEx(io.get(), &overlapped) == FALSE)
        {
            // 操作可能恰好已经完成；只有这种情况允许 CancelIoEx 失败。
            assert(::GetLastError() == ERROR_NOT_FOUND);
        }
        const auto cancelled = win32::wait_one(io_event, INFINITE);
        assert(cancelled.signaled());
        return overlapped_status::stopped;
    }

    assert(result.index == 0);
    return overlapped_status::completed;
}

} // namespace win32
