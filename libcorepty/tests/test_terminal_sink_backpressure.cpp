// Slow-terminal backpressure: a raw VT write blocks on the output pipe while
// holding the single in-flight output frame; a second output waits instead of
// being queued, and both eventually arrive in order.

#include "terminal_sink.hpp"
#include "test_sink_fixture.hpp"

#include "testing/console_kernel.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>

#include <Windows.h>

namespace
{

bool wait_for_pipe_data(HANDLE pipe, DWORD timeout_ms)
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
    corehost::conptyio::test_terminal_sink sink{writer, kernel};
    {
        std::unique_lock<win32::srwlock> console_lock{kernel.shared_state().lock()};
        (void)kernel.context().take_output();
        kernel.screen().clear_damage();
    }

    const std::u16string first(1024 * 1024, u'A');
    const std::u16string second(u"BBBB", 4);
    win32::event first_done{win32::create_tag, true, false};
    win32::event second_done{win32::create_tag, true, false};

    std::thread writer1{[&] {
        std::unique_lock<win32::srwlock> console_lock{kernel.shared_state().lock()};
        sink.begin_application_vt();
        sink.append_application_vt(first, true, false);
        sink.end_application_vt();
        first_done.set();
    }};

    bool ok = wait_for_pipe_data(read_pipe, 2000);
    if (!ok)
    {
        std::fprintf(stderr, "first raw write did not reach the pipe\n");
    }

    std::thread writer2{[&] {
        std::unique_lock<win32::srwlock> console_lock{kernel.shared_state().lock()};
        sink.begin_application_vt();
        sink.append_application_vt(second, true, false);
        sink.end_application_vt();
        second_done.set();
    }};

    if (ok && ::WaitForSingleObject(first_done.get(), 50) != WAIT_TIMEOUT)
    {
        std::fprintf(stderr, "first raw write completed without a slow reader\n");
        ok = false;
    }
    if (ok && ::WaitForSingleObject(second_done.get(), 50) != WAIT_TIMEOUT)
    {
        std::fprintf(stderr, "second raw write was queued instead of waiting\n");
        ok = false;
    }

    const std::size_t total = first.size() + second.size();
    std::string received;
    received.reserve(total);
    char buffer[4096];
    while (received.size() < total)
    {
        DWORD read = 0;
        const DWORD wanted = static_cast<DWORD>(std::min<std::size_t>(sizeof(buffer), total - received.size()));
        if (::ReadFile(read_pipe, buffer, wanted, &read, nullptr) == FALSE || read == 0)
        {
            std::fprintf(stderr, "pipe read failed\n");
            ok = false;
            break;
        }
        received.append(buffer, read);
    }

    writer1.join();
    writer2.join();

    if (ok)
    {
        const std::string expected_first(first.size(), 'A');
        const std::string expected_second(second.size(), 'B');
        if (received != expected_first + expected_second)
        {
            std::fprintf(stderr, "backpressure output order or contents are wrong\n");
            ok = false;
        }
    }

    ::CloseHandle(write_pipe);
    ::CloseHandle(read_pipe);

    if (!ok)
    {
        return EXIT_FAILURE;
    }
    std::printf("terminal sink backpressure test passed\n");
    return EXIT_SUCCESS;
}
