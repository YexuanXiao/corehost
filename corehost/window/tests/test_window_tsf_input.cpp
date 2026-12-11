#include "real_window_source.hpp"
#include "test_noop_receiver.hpp"
#include "window_tsf_input.hpp"

#include <cstdio>
#include <cstdlib>

namespace
{
struct probe
{
    int emitted{};

    void on_tsf_event(corehost::window::window_tsf_input<probe>::event::kind, std::u16string_view)
    {
        emitted += 1;
    }
};
} // namespace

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
        std::fprintf(stderr, "window creation failed\n");
        return EXIT_FAILURE;
    }

    // 禁用的 TSF 不应产生任何回调：sink 只在事件真的到达时才被调用。
    // sink 在构造时给出：start 之后回调随时可能发生。
    probe probe_state;
    corehost::window::window_tsf_input<probe> tsf{probe_state};
    tsf.start(source.handle(), 2, false);

    if (probe_state.emitted != 0)
    {
        std::fprintf(stderr, "disabled TSF emitted %d events\n", probe_state.emitted);
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    std::printf("window tsf disabled smoke passed\n");
    return EXIT_SUCCESS;
}
