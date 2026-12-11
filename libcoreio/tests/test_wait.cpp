#include "win32/event.hpp"
#include "win32/overlapped_wait.hpp"
#include "win32/wait.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    win32::event first{win32::create_tag, true, false};
    win32::event second{win32::create_tag, true, false};

    auto result = win32::wait_any(first, second, 0);
    if (!result.timeout())
    {
        std::fprintf(stderr, "empty wait_any must time out\n");
        return EXIT_FAILURE;
    }

    first.set();
    result = win32::wait_any(first, second, 100);
    if (!result.signaled() || result.index != 0)
    {
        std::fprintf(stderr, "wait_any first index failed status=%u index=%zu\n", static_cast<unsigned>(result.status),
                     result.index);
        return EXIT_FAILURE;
    }

    result = win32::wait_all(first, second, 0);
    if (!result.timeout())
    {
        std::fprintf(stderr, "wait_all must time out with one signaled\n");
        return EXIT_FAILURE;
    }

    second.set();
    result = win32::wait_all(first, second, 100);
    if (!result.signaled())
    {
        std::fprintf(stderr, "wait_all must signal with both set\n");
        return EXIT_FAILURE;
    }

    first.reset();
    result = win32::wait_all(first, second, 0);
    if (!result.timeout())
    {
        std::fprintf(stderr, "wait_all must time out after reset\n");
        return EXIT_FAILURE;
    }

    first.set();
    result = win32::wait_any(second, first, 100);
    if (!result.signaled() || result.index != 0)
    {
        std::fprintf(stderr, "wait_any order failed status=%u index=%zu\n", static_cast<unsigned>(result.status),
                     result.index);
        return EXIT_FAILURE;
    }

    // overlapped 取消路径：等待 stop，CancelIoEx 后再等 io_event。
    {
        wchar_t name[128]{};
        std::swprintf(name, std::size(name), L"\\\\.\\pipe\\corehost-wait-%u",
                      static_cast<unsigned>(::GetCurrentProcessId()));
        HANDLE server = ::CreateNamedPipeW(name, PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED, PIPE_TYPE_BYTE | PIPE_WAIT,
                                           1, 4096, 4096, 0, nullptr);
        if (server == INVALID_HANDLE_VALUE)
        {
            std::fprintf(stderr, "CreateNamedPipe failed\n");
            return EXIT_FAILURE;
        }
        HANDLE client = ::CreateFileW(name, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
        if (client == INVALID_HANDLE_VALUE)
        {
            std::fprintf(stderr, "CreateFile failed\n");
            return EXIT_FAILURE;
        }
        if (::ConnectNamedPipe(server, nullptr) == FALSE && ::GetLastError() != ERROR_PIPE_CONNECTED)
        {
            std::fprintf(stderr, "ConnectNamedPipe failed\n");
            return EXIT_FAILURE;
        }

        win32::event io_event{win32::create_tag, true, false};
        win32::event stop{win32::create_tag, true, false};
        OVERLAPPED overlapped{};
        overlapped.hEvent = io_event.get();
        char byte = 0;
        DWORD read = 0;
        if (::ReadFile(server, &byte, 1, &read, &overlapped) != FALSE || ::GetLastError() != ERROR_IO_PENDING)
        {
            std::fprintf(stderr, "overlapped read did not pend\n");
            return EXIT_FAILURE;
        }
        stop.set();
        if (win32::wait_overlapped_or_stop(win32::handle_view{server}, io_event.view(), stop.view(), overlapped) !=
            win32::overlapped_status::stopped)
        {
            std::fprintf(stderr, "overlapped stop path failed\n");
            return EXIT_FAILURE;
        }
        DWORD bytes = 0;
        if (::GetOverlappedResult(server, &overlapped, &bytes, FALSE) != FALSE ||
            ::GetLastError() != ERROR_OPERATION_ABORTED)
        {
            std::fprintf(stderr, "overlapped cancel did not abort\n");
            return EXIT_FAILURE;
        }
        ::CloseHandle(client);
        ::CloseHandle(server);
    }

    {
        win32::event owned{win32::create_tag, true, false};
        {
            win32::event_view view = owned.view();
            view.set();
            view.reset();
        }
        if (!owned.valid())
        {
            std::fprintf(stderr, "event_view must not own the event\n");
            return EXIT_FAILURE;
        }
    }

    std::printf("win32 wait test passed\n");
    return EXIT_SUCCESS;
}
