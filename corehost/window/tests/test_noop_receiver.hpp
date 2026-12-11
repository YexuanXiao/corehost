#pragma once

#include "real_window_source.hpp"

namespace corehost::window::test
{
struct noop_receiver
{
    bool on_window_input(const window_input_event &) noexcept
    {
        return false;
    }
};
} // namespace corehost::window::test
