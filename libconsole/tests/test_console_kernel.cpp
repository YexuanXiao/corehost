#include "console_kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <type_traits>

int main()
{
    static_assert(!std::is_polymorphic_v<corehost::console::console_kernel>);

    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::console::console_kernel kernel{10, 2, payload, input_event.view(), {}, 16};
    if (!kernel.api().write_text(u"AB"))
    {
        std::fprintf(stderr, "kernel write failed\n");
        return EXIT_FAILURE;
    }

    if (kernel.screen().at(0, 0).primary() != u'A' || kernel.screen().at(1, 0).primary() != u'B' ||
        kernel.screen().cursor_x() != 2)
    {
        std::fprintf(stderr, "kernel state mismatch\n");
        return EXIT_FAILURE;
    }

    if (!kernel.input().empty() || kernel.processes().size() != 0)
    {
        std::fprintf(stderr, "kernel must start with empty input/process state\n");
        return EXIT_FAILURE;
    }

    std::printf("console kernel test passed\n");
    return EXIT_SUCCESS;
}
