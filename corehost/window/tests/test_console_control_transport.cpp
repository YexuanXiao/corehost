#include "console_control_transport.hpp"

#include "console_ctrl.hpp"
#include "libcoreio/process_registry.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <span>

int main()
{
    auto pipe = win32::create_pipe();
    if (!pipe.read.valid() || !pipe.write.valid())
    {
        std::fprintf(stderr, "control pipe creation failed\n");
        return EXIT_FAILURE;
    }

    corehost::window::handoff_console_control control{std::move(pipe.write)};
    corehost::coreio::process_registry processes;
    processes.add(42);
    control.deliver(processes.processes(), CTRL_C_EVENT, nullptr);

    const auto expected = corehost::coreio::make_end_task_packet(42, CTRL_C_EVENT);
    std::array<std::byte, 1 + sizeof(CONSOLEENDTASKDATA)> actual{};
    DWORD read = 0;
    if (::ReadFile(pipe.read.get(), actual.data(), static_cast<DWORD>(actual.size()), &read, nullptr) == FALSE ||
        read != expected.size() || std::memcmp(actual.data(), expected.data(), expected.size()) != 0)
    {
        std::fprintf(stderr, "control packet write failed read=%u expected=%zu\n", read, expected.size());
        return EXIT_FAILURE;
    }

    {
        const std::array<std::int32_t, 1> snapshot{43};
        control.deliver(std::span<const std::int32_t>{snapshot}, CTRL_BREAK_EVENT, nullptr);
        const auto expected_snapshot = corehost::coreio::make_end_task_packet(43, CTRL_BREAK_EVENT);
        std::array<std::byte, 1 + sizeof(CONSOLEENDTASKDATA)> actual_snapshot{};
        DWORD snapshot_read = 0;
        if (::ReadFile(pipe.read.get(), actual_snapshot.data(), static_cast<DWORD>(actual_snapshot.size()),
                       &snapshot_read, nullptr) == FALSE ||
            snapshot_read != expected_snapshot.size() ||
            std::memcmp(actual_snapshot.data(), expected_snapshot.data(), expected_snapshot.size()) != 0)
        {
            std::fprintf(stderr, "control snapshot packet write failed read=%u expected=%zu\n", snapshot_read,
                         expected_snapshot.size());
            return EXIT_FAILURE;
        }
    }

    std::printf("console control transport test passed\n");
    return EXIT_SUCCESS;
}
