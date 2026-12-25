#include "real_window_source.hpp"
#include "test_noop_receiver.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::window::test::noop_receiver receiver;
    corehost::config::corehost_config config{};
    corehost::window::real_window_source<corehost::window::test::noop_receiver> source{config, {}, receiver};
    source.set_initial_size(SIZE{100, 100});
    source.set_initial_title(u"test");
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "focus window creation failed\n");
        return EXIT_FAILURE;
    }

    (void)::SendMessageW(source.handle(), WM_KILLFOCUS, 0, 0);
    if (source.focused())
    {
        std::fprintf(stderr, "window still focused after WM_KILLFOCUS\n");
        source.stop_and_join();
        return EXIT_FAILURE;
    }
    (void)::SendMessageW(source.handle(), WM_SETFOCUS, 0, 0);
    if (!source.focused())
    {
        std::fprintf(stderr, "window not focused after WM_SETFOCUS\n");
        source.stop_and_join();
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    std::printf("window focus test passed\n");
    return EXIT_SUCCESS;
}
