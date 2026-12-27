#pragma once

#include "terminal_sink.hpp"
#include "testing/console_kernel.hpp"

namespace corehost::conptyio
{
struct test_terminal_sink : public terminal_sink
{
    test_terminal_sink(terminal_writer &writer, console::console_kernel &kernel)
        : terminal_sink{writer, kernel.context(), false}
    {
    }

    void kick()
    {
        flush_pending_output();
    }
};
} // namespace corehost::conptyio
