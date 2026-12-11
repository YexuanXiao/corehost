#include "config.hpp"
#include "testing/console_kernel.hpp"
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
        input.client_size = {320, 200};
        const bool changed = view.sync_from(input);
        kernel->screen().clear_damage();
        return changed;
    }
};

int main()
{
    corehost::coreio::input_payload_reader payload{win32::handle_view{}};
    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::process_registry processes;
    corehost::coreio::condrv_objects objects;
    corehost::coreio::window_endpoint window;
    corehost::console::console_kernel kernel{
        corehost::interop::cell_extent{40, 10}, processes, objects, window, payload, input_event.view()};
    auto &state = kernel.state();
    (void)kernel.screen().write_text_lines(u"kernel view", state.measurement, state.ambiguous_is_wide,
                                           state.default_style, (state.output_mode & 0x0001) != 0, state.scroll_top(),
                                           state.scroll_bottom(), true, state.default_hyperlink);

    corehost::window::test::noop_receiver receiver;
    corehost::config::corehost_config config{};
    corehost::window::real_window_source<corehost::window::test::noop_receiver> source{config, {}, receiver};
    source.set_initial_size(SIZE{320, 200});
    source.set_initial_title(u"test");
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }

    win32::event damage{win32::create_tag, true, false};
    kernel_view_provider provider{&kernel};
    corehost::window::renderer_view_worker<kernel_view_provider> worker{config, provider, damage.view()};
    worker.start(source.handle());
    ::Sleep(200);
    worker.stop_and_join();
    source.stop_and_join();
    std::printf("kernel renderer smoke passed\n");
    return 0;
}
