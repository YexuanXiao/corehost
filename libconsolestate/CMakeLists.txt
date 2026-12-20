# libconsolestate — console state types that lower layers may depend on.
#
# console_state.hpp is self-contained: it needs libscreen (cell, screen_buffer),
# libconfig and common, but nothing from libconsole proper - no console_api, no
# input queues, no kernel.
#
# Keeping it in its own module lets libvtstate depend on the state types
# without depending on the whole console module. That matters because VT output
# parsing has to run inside the console kernel (window mode needs it but has no
# vt_in/vt_out handles), and libconsole cannot link libvtstate while libvtstate
# links libconsole.
add_library(libconsolestate INTERFACE)

target_sources(libconsolestate
    INTERFACE
        FILE_SET HEADERS
            FILES
                console_state.hpp
                dec_private_mode.hpp
                private_mode.hpp
)

target_include_directories(libconsolestate INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/third_parties/deque
)

target_link_libraries(libconsolestate INTERFACE
    libscreen
    libconfig
    common
    libinterop
)

if(COREHOST_DEFAULT_UTF8)
    target_compile_definitions(libconsolestate INTERFACE COREHOST_DEFAULT_UTF8)
endif()

if(COREHOST_RUN_AS_UTF8)
    target_compile_definitions(libconsolestate INTERFACE COREHOST_RUN_AS_UTF8)
endif()
