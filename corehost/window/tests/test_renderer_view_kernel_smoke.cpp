#include "config.hpp"
#include "console_kernel.hpp"
#include "real_window_source.hpp"
#include "test_noop_receiver.hpp"
#include "renderer_view.hpp"
#include "renderer_view_worker.hpp"

#include "win32/event.hpp"

#include <Windows.h>

#include <cstdio>

struct kernel_view_provider
{
    explicit kernel_view_provider(corehost::console::console_kernel *value) : kernel{value}
    {
    }

    corehost::console::console_kernel *kernel;

    bool provide(corehost::window::renderer_view &view)
    {
        corehost::window::renderer_sync_input input;
        input.screen = &kernel->screen();
        input.state = &kernel->state();
        input.force_full = true;
        input.focused = true;
        input.client_width = 320;
        input.client_height = 200;
        const bool changed = view.sync_from(input);
        kernel->screen().clear_damage();
        return changed;
    }
};

int main()
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::console::console_kernel kernel{40, 10, payload, input_event.view()};
    (void)kernel.api().write_text(u"kernel view");

    corehost::window::test::noop_receiver receiver;
    corehost::window::real_window_source<corehost::window::test::noop_receiver> source{
        SIZE{320, 200}, false, {}, u"test", receiver};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }

    corehost::config::corehost_config config{};
    win32::event damage{win32::create_tag, true, false};
    kernel_view_provider provider{&kernel};
    corehost::window::renderer_view_worker<kernel_view_provider> worker{config, provider, damage.view()};
    worker.start(source.handle());
    ::Sleep(200);
    worker.stop();
    source.stop_and_join();
    std::printf("kernel renderer smoke passed\n");
    return 0;
}
