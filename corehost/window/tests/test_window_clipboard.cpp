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

    const auto pasted = clipboard.read_text(source.handle(), 10000);
    if (pasted != text)
    {
        std::fprintf(stderr, "clipboard paste mismatch\n");
        return EXIT_FAILURE;
    }
    const auto queried = clipboard.read_text_for_clipboard_query(source.handle());
    if (queried != text)
    {
        std::fprintf(stderr, "clipboard query mismatch\n");
        return EXIT_FAILURE;
    }

    if (!clipboard.clear_text(source.handle()))
    {
        std::fprintf(stderr, "clipboard clear failed\n");
        return EXIT_FAILURE;
    }
    if (!clipboard.read_text(source.handle(), 10000).empty() ||
        !clipboard.read_text_for_clipboard_query(source.handle()).empty())
    {
        std::fprintf(stderr, "empty clipboard must report no text\n");
        return EXIT_FAILURE;
    }

    const auto bracketed = clipboard.format_paste(text, true, true);
    if (!bracketed.starts_with(u"\x1b[200~") || !bracketed.ends_with(u"\x1b[201~"))
    {
        std::fprintf(stderr, "clipboard bracketed mismatch\n");
        return EXIT_FAILURE;
    }

    if (clipboard.format_paste(u"a\nb", false, false) != u"a\nb")
    {
        std::fprintf(stderr, "non-VT paste must keep LF\n");
        return EXIT_FAILURE;
    }
    if (clipboard.format_paste(u"a\nb", false, true) != u"a\rb")
    {
        std::fprintf(stderr, "VT paste must convert LF to CR\n");
        return EXIT_FAILURE;
    }
    if (clipboard.format_paste(u"a\r\nb", false, true) != u"a\rb")
    {
        std::fprintf(stderr, "paste must filter LF after CR\n");
        return EXIT_FAILURE;
    }
    if (clipboard.format_paste(u"a\n\nb", false, true) != u"a\r\rb")
    {
        std::fprintf(stderr, "only a raw CR may suppress the following LF\n");
        return EXIT_FAILURE;
    }
    if (clipboard.format_paste(u"a\x1b[201~b", true, true) != u"\x1b[200~a[201~b\x1b[201~")
    {
        std::fprintf(stderr, "bracketed paste must drop ESC from content\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    std::printf("window clipboard test passed\n");
    return EXIT_SUCCESS;
}
