#include "terminal_sink.hpp"

#include "testing/console_kernel.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>

namespace
{
[[nodiscard]] bool wait_for_event(HANDLE event, DWORD timeout_ms)
{
    return ::WaitForSingleObject(event, timeout_ms) == WAIT_OBJECT_0;
}

[[nodiscard]] bool wait_for_pipe_data(HANDLE pipe, DWORD timeout_ms)
{
    const DWORD start = ::GetTickCount();
    for (;;)
    {
        DWORD available = 0;
        if (::PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr) == FALSE)
        {
            return false;
        }
        if (available != 0)
        {
            return true;
        }
        if (::GetTickCount() - start >= timeout_ms)
        {
            return false;
        }
        ::Sleep(1);
    }
}

} // namespace

int main()
{
    // 1) A synchronous output pipe that is not drained must not block the
    //    thread that composes under the console lock.
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 4096) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{20, 2}, processes, objects, window, payload, input_event.view()};
    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::conptyio::terminal_sink sink{writer, kernel.context(), true};
    win32::event producer_done{win32::create_tag, true, false};
    std::thread producer{[&] {
        {
            std::unique_lock lock{kernel.shared_state().lock()};
            const std::u16string text(1024 * 1024, u'A');
            sink.begin_application_vt();
            sink.append_application_vt(text, true, false);
            sink.end_application_vt();
        }
        producer_done.set();
    }};
    const bool composed = wait_for_event(producer_done.get(), 1000);
    sink.stop_and_join();
    producer.join();
    if (!composed)
    {
        std::fprintf(stderr, "blocked output pipe blocked console-lock composition\n");
        ::CloseHandle(write_pipe);
        ::CloseHandle(read_pipe);
        return EXIT_FAILURE;
    }
    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);

    // 2) A final overlapped write that remains pending must be observed when
    //    the terminal reader closes, without another flush.
    wchar_t name[128]{};
    std::swprintf(name, sizeof(name) / sizeof(name[0]), L"\\\\.\\pipe\\corehost-sink-async-%u",
                  static_cast<unsigned>(::GetCurrentProcessId()));
    HANDLE server = ::CreateNamedPipeW(name, PIPE_ACCESS_OUTBOUND | FILE_FLAG_OVERLAPPED,
                                       PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 4096, 4096, 0, nullptr);
    if (server == INVALID_HANDLE_VALUE)
    {
        std::fprintf(stderr, "CreateNamedPipe failed: %lu\n", ::GetLastError());
        return EXIT_FAILURE;
    }
    HANDLE client = ::CreateFileW(name, GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (client == INVALID_HANDLE_VALUE ||
        (::ConnectNamedPipe(server, nullptr) == FALSE && ::GetLastError() != ERROR_PIPE_CONNECTED))
    {
        std::fprintf(stderr, "ConnectNamedPipe failed: %lu\n", ::GetLastError());
        ::CloseHandle(client);
        ::CloseHandle(server);
        return EXIT_FAILURE;
    }

    corehost::conptyio::terminal_writer overlapped_writer{win32::handle_view{server}};
    corehost::conptyio::terminal_sink overlapped_sink{overlapped_writer, kernel.context(), true};
    {
        std::unique_lock lock{kernel.shared_state().lock()};
        const std::u16string text(1024 * 1024, u'A');
        overlapped_sink.begin_application_vt();
        overlapped_sink.append_application_vt(text, true, false);
        overlapped_sink.end_application_vt();
    }
    if (!wait_for_pipe_data(client, 2000))
    {
        std::fprintf(stderr, "overlapped output did not become pending\n");
        overlapped_sink.stop_and_join();
        ::CloseHandle(client);
        ::CloseHandle(server);
        return EXIT_FAILURE;
    }
    ::CloseHandle(client);
    const bool closed = win32::wait_one(overlapped_sink.closed_event(), 2000).signaled();
    overlapped_sink.stop_and_join();
    ::CloseHandle(server);
    if (!closed)
    {
        std::fprintf(stderr, "pending output failure was not observed\n");
        return EXIT_FAILURE;
    }

    std::printf("async terminal sink test passed\n");
    return EXIT_SUCCESS;
}
