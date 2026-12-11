# libconsole — input queues, API-facing screen operations, console kernel.
add_library(libconsole INTERFACE)

target_include_directories(libconsole INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/third_parties/deque
)

target_link_libraries(libconsole INTERFACE
    # console_state.hpp lives in libconsolestate, which brings libscreen,
    # libconfig and common along with it.
    libconsolestate
    libinterop
    libcoreio
    libvtparser
    # console_api owns an output-direction VT parser (iomodel.md §12), so the
    # console module itself now depends on libvtstate. libvtstate depends on
    # libconsolestate, not on libconsole, so this edge is acyclic.
    libvtstate
    common
)


if(COREHOST_DEFAULT_UTF8)
    target_compile_definitions(libconsole INTERFACE COREHOST_DEFAULT_UTF8)
endif()

if(COREHOST_RUN_AS_UTF8)
    target_compile_definitions(libconsole INTERFACE COREHOST_RUN_AS_UTF8)
endif()
