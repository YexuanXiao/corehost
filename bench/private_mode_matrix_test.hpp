#pragma once

// Parent-side runners for private-mode throughput scenarios.

#include "conpty_session.hpp"

#include <string>
#include <string_view>

namespace bench
{

[[nodiscard]] inline scenario_result run_private_mode_scenario(std::string host, std::string name,
                                                               std::u16string_view emit_option, size_t target,
                                                               std::chrono::milliseconds timeout)
{
    constexpr std::string_view marker = "__CONPTY_BENCH_PRIVATE_MODE_DONE__";
    constexpr std::string_view ready = "__CONPTY_BENCH_PRIVATE_MODE_READY__";
    auto trigger_name = unique_event_name();
    win32::event trigger{win32::create_tag, true, false, trigger_name};

    std::u16string command = quote(current_exe_path()) + u" " + std::u16string{emit_option} + u" " +
                             to_u16_string(target) + u" " + quote(widen(marker)) + u" " + quote(widen(ready)) + u" " +
                             quote(trigger_name);

    conpty_session session{std::move(command)};
    if (!session.wait_for(ready, std::chrono::seconds{10}))
    {
        print_and_abort("wait for private mode ready timed out: scenario=%s bytes_read=%zu\n", name.c_str(),
                        session.bytes_read());
    }

    const size_t before = session.bytes_read();
    const int64_t begin = perf_counter();
    trigger.set();
    if (!session.wait_for(marker, timeout))
    {
        print_and_abort("wait for private mode marker timed out: scenario=%s bytes_read=%zu\n", name.c_str(),
                        session.bytes_read());
    }
    const int64_t end = perf_counter();
    const size_t after = session.bytes_read();

    session.stop_and_join();
    return scenario_result{
        .host = std::move(host),
        .name = std::move(name),
        .input_bytes = 0,
        .output_bytes = after - before,
        .elapsed_ms = elapsed_ms(begin, end),
    };
}

[[nodiscard]] inline scenario_result run_private_mode_dense(std::string host, std::string name, size_t target,
                                                            std::chrono::milliseconds timeout)
{
    return run_private_mode_scenario(std::move(host), std::move(name), u"--emit-private-mode-dense", target, timeout);
}

[[nodiscard]] inline scenario_result run_private_mode_api_alternate(std::string host, std::string name, size_t target,
                                                                    std::chrono::milliseconds timeout)
{
    return run_private_mode_scenario(std::move(host), std::move(name), u"--emit-private-mode-api-alternate", target,
                                     timeout);
}

} // namespace bench
