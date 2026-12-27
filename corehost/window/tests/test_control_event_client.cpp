#include <Windows.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

namespace
{
HANDLE handler_event{};
std::atomic<DWORD> control_count{};

BOOL WINAPI control_handler(DWORD event)
{
    if (event == CTRL_C_EVENT || event == CTRL_BREAK_EVENT)
    {
        control_count.fetch_add(1, std::memory_order_relaxed);
        if (handler_event != nullptr)
        {
            (void)::SetEvent(handler_event);
        }
        return TRUE;
    }
    return FALSE;
}
} // namespace

int wmain(int argc, wchar_t **argv)
{
    handler_event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (handler_event == nullptr)
    {
        std::fprintf(stderr, "control client: event creation failed\n");
        return 10;
    }
    if (::SetConsoleCtrlHandler(control_handler, TRUE) == FALSE)
    {
        std::fprintf(stderr, "control client: handler registration failed\n");
        return 11;
    }
    const bool wait_for_external = argc > 1 && std::wcscmp(argv[1], L"--wait") == 0;
    if (!wait_for_external && ::GenerateConsoleCtrlEvent(CTRL_C_EVENT, 0) == FALSE)
    {
        std::fprintf(stderr, "control client: GenerateConsoleCtrlEvent failed error=%lu\n", ::GetLastError());
        return 12;
    }
    if (::WaitForSingleObject(handler_event, 5000) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "control client: control handler did not run\n");
        return 13;
    }
    if (control_count.load(std::memory_order_relaxed) != 1)
    {
        std::fprintf(stderr, "control client: expected one control event, got %lu\n",
                     control_count.load(std::memory_order_relaxed));
        return 14;
    }
    return 0;
}
