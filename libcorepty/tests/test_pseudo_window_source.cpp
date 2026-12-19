#include "pseudo_window_source.hpp"
#include "win32/wait.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::conptyio::pseudo_window_source window;
    window.start();
    if (window.handle() == nullptr)
    {
        std::fprintf(stderr, "pseudo window handle is null\n");
        return EXIT_FAILURE;
    }

    window.show(true);
    if (::PostMessageW(window.handle(), WM_SHOWWINDOW, TRUE, 0) == FALSE)
    {
        std::fprintf(stderr, "pseudo window show post failed\n");
        return EXIT_FAILURE;
    }
    if (!win32::wait_one(window.visibility_event(), 2000).signaled() || !window.visible())
    {
        std::fprintf(stderr, "pseudo window show event missing\n");
        return EXIT_FAILURE;
    }
    if (::PostMessageW(window.handle(), WM_SHOWWINDOW, FALSE, 0) == FALSE)
    {
        std::fprintf(stderr, "pseudo window hide post failed\n");
        return EXIT_FAILURE;
    }
    if (!win32::wait_one(window.visibility_event(), 2000).signaled() || window.visible())
    {
        std::fprintf(stderr, "pseudo window hide event missing\n");
        return EXIT_FAILURE;
    }

    window.show(true);
    if (::PostMessageW(window.handle(), WM_CLOSE, 0, 0) == FALSE)
    {
        std::fprintf(stderr, "pseudo window close post failed\n");
        return EXIT_FAILURE;
    }

    if (!win32::wait_one(window.close_requested_event(), 2000).signaled())
    {
        std::fprintf(stderr, "pseudo window close event missing\n");
        return EXIT_FAILURE;
    }

    window.stop_and_join();
    std::printf("pseudo window source test passed\n");
    return EXIT_SUCCESS;
}
