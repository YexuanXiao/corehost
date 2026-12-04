#include "pty_signal_source.hpp"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <Windows.h>

namespace
{
struct probe
{
    std::atomic<std::uint16_t> last_id{0};
    std::atomic<std::size_t> payload_size{0};
    std::atomic<bool> eof{false};
    std::atomic<int> count{0};
    std::array<std::byte, 8> payload{};

    void on_signal(std::uint16_t id, std::span<const std::byte> value)
    {
        last_id.store(id);
        payload_size.store(value.size());
        const auto copied = value.size() < payload.size() ? value.size() : payload.size();
        std::memcpy(payload.data(), value.data(), copied);
        count.fetch_add(1);
    }

    void on_signal_eof()
    {
        eof.store(true);
    }
};

[[nodiscard]] bool write_all(HANDLE pipe, const void *data, DWORD size)
{
    DWORD written = 0;
    return ::WriteFile(pipe, data, size, &written, nullptr) != FALSE && written == size;
}

// 读线程持锁直写：等待 sink 收到第 n 个事件。
[[nodiscard]] bool wait_count(probe &state, int expected)
{
    for (int i = 0; i < 200; ++i)
    {
        if (state.count.load() >= expected)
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
    corehost::conptyio::pty_signal_source<probe> source{win32::handle_view{read_pipe}};
    source.set_sink(state);
    source.start();

    const std::uint16_t show_id = 1;
    const std::uint16_t visible = 1;
    if (!write_all(write_pipe, &show_id, sizeof(show_id)) || !write_all(write_pipe, &visible, sizeof(visible)))
    {
        std::fprintf(stderr, "show signal write failed\n");
        return EXIT_FAILURE;
    }

    if (!wait_count(state, 1) || state.last_id.load() != show_id || state.payload_size.load() != sizeof(visible) ||
        std::memcmp(state.payload.data(), &visible, sizeof(visible)) != 0)
    {
        std::fprintf(stderr, "show signal mismatch\n");
        return EXIT_FAILURE;
    }

    const std::uint16_t resize_id = 8;
    const std::uint32_t packed = (3u << 16) | 10u;
    if (!write_all(write_pipe, &resize_id, sizeof(resize_id)) || !write_all(write_pipe, &packed, sizeof(packed)))
    {
        std::fprintf(stderr, "resize signal write failed\n");
        return EXIT_FAILURE;
    }

    if (!wait_count(state, 2) || state.last_id.load() != resize_id || state.payload_size.load() != sizeof(packed) ||
        std::memcmp(state.payload.data(), &packed, sizeof(packed)) != 0)
    {
        std::fprintf(stderr, "resize signal mismatch\n");
        return EXIT_FAILURE;
    }

    ::CloseHandle(write_pipe);
    write_pipe = nullptr;

    for (int i = 0; i < 200 && !state.eof.load(); ++i)
    {
        ::Sleep(10);
    }
    if (!state.eof.load())
    {
        std::fprintf(stderr, "signal eof mismatch\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    ::CloseHandle(read_pipe);
    std::printf("pty signal source test passed\n");
    return EXIT_SUCCESS;
}
