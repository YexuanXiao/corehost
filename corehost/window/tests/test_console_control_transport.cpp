#include "console_control_transport.hpp"

#include "console_ctrl.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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
    control.deliver(processes, CTRL_C_EVENT, nullptr);

    const auto expected = corehost::coreio::make_end_task_packet(42, CTRL_C_EVENT);
    std::array<std::byte, 1 + sizeof(CONSOLEENDTASKDATA)> actual{};
    DWORD read = 0;
    if (::ReadFile(pipe.read.get(), actual.data(), static_cast<DWORD>(actual.size()), &read, nullptr) == FALSE ||
        read != expected.size() || std::memcmp(actual.data(), expected.data(), expected.size()) != 0)
    {
        std::fprintf(stderr, "control packet write failed read=%u expected=%zu\n", read, expected.size());
        return EXIT_FAILURE;
    }

    std::printf("console control transport test passed\n");
    return EXIT_SUCCESS;
}
