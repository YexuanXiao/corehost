#include "real_window_source.hpp"
#include "test_noop_receiver.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

int main()
{
    corehost::config::corehost_config config{};
    corehost::window::window_launch_options launch;
    launch.use_position = true;
    launch.x = 123;
    launch.y = 77;
    corehost::window::test::noop_receiver receiver;
    corehost::window::real_window_source<corehost::window::test::noop_receiver> source{config, launch, receiver};
    source.set_initial_size(SIZE{100, 100});
    source.set_initial_title(u"test");
    source.start();

    RECT rect{};
    if (::GetWindowRect(source.handle(), &rect) == FALSE || rect.left != 123 || rect.top != 77)
    {
        std::fprintf(stderr, "real window startup position mismatch\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    std::printf("real window positioned test passed\n");
    return EXIT_SUCCESS;
}
