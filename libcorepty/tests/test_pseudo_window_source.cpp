#include "pseudo_window_source.hpp"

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
    if (::PostMessageW(window.handle(), WM_CLOSE, 0, 0) == FALSE)
    {
        std::fprintf(stderr, "pseudo window close post failed\n");
        return EXIT_FAILURE;
    }

    if (::WaitForSingleObject(window.close_requested().get(), 2000) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "pseudo window close event missing\n");
        return EXIT_FAILURE;
    }

    window.stop_and_join();
    std::printf("pseudo window source test passed\n");
    return EXIT_SUCCESS;
}