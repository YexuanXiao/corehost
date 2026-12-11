#include "real_window_source.hpp"
#include "test_noop_receiver.hpp"
#include "window_clipboard.hpp"

#include "config.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

int main()
{
    corehost::window::test::noop_receiver receiver;
    corehost::config::corehost_config config{};
    corehost::window::real_window_source<corehost::window::test::noop_receiver> source{config, {}, receiver};
    source.set_initial_title(u"test");
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return EXIT_FAILURE;
    }

    config.clipboard.bracketed_paste = true;
    corehost::window::window_clipboard clipboard{config};
    const std::u16string text = u"corehost-clipboard-test";
    if (!clipboard.copy_text(source.handle(), text))
    {
        std::fprintf(stderr, "clipboard copy failed\n");
        return EXIT_FAILURE;
    }

    auto pasted = clipboard.read_text(source.handle(), 10000, false);
    if (!pasted || *pasted != text)
    {
        std::fprintf(stderr, "clipboard paste mismatch\n");
        return EXIT_FAILURE;
    }

    auto bracketed = clipboard.read_text(source.handle(), 10000, true);
    if (!bracketed || !bracketed->starts_with(u"\x1b[200~") || !bracketed->ends_with(u"\x1b[201~"))
    {
        std::fprintf(stderr, "clipboard bracketed mismatch\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    std::printf("window clipboard test passed\n");
    return EXIT_SUCCESS;
}
