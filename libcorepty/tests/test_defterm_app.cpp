#include "defterm/defterm_app.hpp"
#include "win32_transport.hpp"

#include "ntapi/condrv.hpp"

#include <cstdio>
#include <cstdlib>
#include <thread>

#include <Windows.h>

int main()
{
    win32::handle server = condrv::create_server_handle();
    if (!server.valid())
    {
        std::fprintf(stderr, "defterm server creation failed\n");
        return EXIT_FAILURE;
    }

    win32::event input_event{win32::create_tag, true, false};
    corehost::coreio::set_server_info(server.view(), input_event.view());
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), server_event.view(), transport_stop.view()};

    corehost::coreio::process_registry processes;
    corehost::defterm::defterm_app<corehost::coreio::win32_transport> app{transport,
                                                                          processes,
                                                                          server.view(),
                                                                          nullptr,
                                                                          corehost::interop::cell_extent{20, 2},
                                                                          corehost::config::text_measurement::graphemes,
                                                                          true,
                                                                          input_event.view()};
    std::thread worker{[&app] { app.run(); }};
    app.request_stop();
    worker.join();

    std::printf("defterm app real server smoke passed\n");
    return EXIT_SUCCESS;
}
