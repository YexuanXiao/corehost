#include "pty_input_source.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>

#include <Windows.h>

namespace
{
struct probe
{
    std::atomic<bool> got_text{false};
    std::atomic<bool> got_eof{false};
    std::u16string text;

    void on_input_bytes(std::span<const char16_t> value)
    {
        text.assign(value.begin(), value.end());
        got_text.store(true);
    }

    void on_input_eof()
    {
        got_eof.store(true);
    }
};

[[nodiscard]] bool wait_flag(const std::atomic<bool> &flag)
{
    for (int i = 0; i < 200; ++i)
    {
        if (flag.load())
        {
            return true;
        }
        ::Sleep(10);
    }
    return false;
}
} // namespace

int main()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    probe state;
    corehost::conptyio::pty_input_source<probe> source{win32::handle_view{read_pipe}};
    source.set_sink(state);
    source.start();

    const char input[] = "abc";
    DWORD written = 0;
    if (::WriteFile(write_pipe, input, sizeof(input) - 1, &written, nullptr) == FALSE || written != sizeof(input) - 1)
    {
        std::fprintf(stderr, "WriteFile failed\n");
        return EXIT_FAILURE;
    }

    if (!wait_flag(state.got_text) || state.text != u"abc")
    {
        std::fprintf(stderr, "input batch mismatch\n");
        return EXIT_FAILURE;
    }

    ::CloseHandle(write_pipe);
    write_pipe = nullptr;

    if (!wait_flag(state.got_eof))
    {
        std::fprintf(stderr, "input eof mismatch\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    ::CloseHandle(read_pipe);
    std::printf("pty input source test passed\n");
    return EXIT_SUCCESS;
}
