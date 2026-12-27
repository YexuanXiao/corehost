#include "condrv_io.hpp"
#include "console_ctrl.hpp"
#include "win32_transport.hpp"
#include "utility/numeric.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>

int main()
{
    if (corehost::coreio::IOCTL_READ_IO == 0 || corehost::coreio::IOCTL_COMPLETE_IO == 0 ||
        sizeof(corehost::coreio::io_msg) < 4096)
    {
        std::fprintf(stderr, "coreio ABI failed\n");
        return EXIT_FAILURE;
    }

    char number[32]{};
    if (corehost::utility::format_integer(number, number + sizeof(number), 42) != 2 ||
        std::string_view{number, 2} != "42")
    {
        std::fprintf(stderr, "integer formatting failed\n");
        return EXIT_FAILURE;
    }
    if (corehost::utility::parse_integer<int>("-42") != -42 ||
        corehost::utility::parse_integer<unsigned>("42x").has_value())
    {
        std::fprintf(stderr, "integer parsing failed\n");
        return EXIT_FAILURE;
    }
    std::size_t prefix_position = 0;
    const auto prefix = corehost::utility::parse_integer_prefix<std::uint8_t>(u"1A;", prefix_position, 16, 2);
    if (prefix != 0x1A || prefix_position != 2)
    {
        std::fprintf(stderr, "integer prefix parsing failed\n");
        return EXIT_FAILURE;
    }
    if (corehost::utility::parse_floating<double>("1.5") != 1.5)
    {
        std::fprintf(stderr, "floating parsing failed\n");
        return EXIT_FAILURE;
    }
    const auto ctrl_packet = corehost::coreio::make_end_task_packet(0x1234, CTRL_C_EVENT);
    CONSOLEENDTASKDATA ctrl_data{};
    std::memcpy(&ctrl_data, ctrl_packet.data() + 1, sizeof(ctrl_data));
    if (ctrl_packet.size() != 1 + sizeof(CONSOLEENDTASKDATA) ||
        ctrl_packet[0] != static_cast<std::byte>(ConsoleEndTask) || ctrl_data.dwSize != sizeof(ctrl_data) ||
        ctrl_data.ProcessId != 0x1234 || ctrl_data.ConsoleEventCode != CTRL_C_EVENT ||
        ctrl_data.ConsoleFlags != corehost::coreio::console_ctrl_c_flag)
    {
        std::fprintf(stderr, "console control packet layout failed\n");
        return EXIT_FAILURE;
    }

    std::printf("libcoreio tests passed\n");
    return EXIT_SUCCESS;
}