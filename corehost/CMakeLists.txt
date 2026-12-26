# ═══════════════════════════════════════════════════════════════
# corehost — CoreHost executable
# ═══════════════════════════════════════════════════════════════

configure_file(version.h.in ${CMAKE_CURRENT_BINARY_DIR}/version.h @ONLY)

add_executable(corehost WIN32
    corehost.rc
    $<IF:$<OR:$<BOOL:${COREHOST_DEFAULT_UTF8}>,$<BOOL:${COREHOST_RUN_AS_UTF8}>>,corehost.utf8.manifest,corehost.manifest>
    cli/corehost.cpp
    defterm/defterm.cpp
    comserver/comserver.cpp
)

target_sources(corehost
    PRIVATE
        FILE_SET HEADERS
            FILES
                cli/console_arguments.hpp
                cli/startup_debug_delay.hpp
                defterm/connect_policy.hpp
                defterm/defterm.hpp
                defterm/defterm_app.hpp
                defterm/handoff_session.hpp
                defterm/null_carrier.hpp
                defterm/signal.hpp
                defterm/terminal_handoff.hpp
                client/client.hpp
                comserver/comserver.hpp
                comserver/comserver_handoff.hpp
)

target_include_directories(corehost PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/cli
    ${CMAKE_CURRENT_SOURCE_DIR}/defterm
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(corehost PRIVATE
    libconsole
    libcoreio
    libcorepty
    libinterop
    libpseudowindow
    libscreen
    libvtparser
    libvtstate
    shell32
    conhost_proxy_headers
    ole32
    user32
)

corehost_target_msvc_linker_options(corehost PRIVATE "/OPT:REF" "/OPT:ICF")
corehost_target_msvc_linker_option(corehost PRIVATE "/SUBSYSTEM:WINDOWS,10.0")

add_executable(corehostw WIN32
    corehostw.rc
    $<IF:$<OR:$<BOOL:${COREHOST_DEFAULT_UTF8}>,$<BOOL:${COREHOST_RUN_AS_UTF8}>>,corehost.utf8.manifest,corehost.manifest>
    cli/corehostw.cpp
    defterm/defterm.cpp
    comserver/comserver.cpp
    comserver/window_comserver.cpp
    window/window.cpp
    window/window_connected.cpp
)

target_compile_definitions(corehostw PRIVATE COREHOST_WINDOW=1)
add_dependencies(corehostw libd3d12ui_shaders)
add_dependencies(corehostw check-spelling)

target_sources(corehostw
    PRIVATE
        FILE_SET HEADERS
            FILES
                cli/console_arguments.hpp
                cli/startup_debug_delay.hpp
                window/window_client_process.hpp
                window/window.hpp
                window/window_connected.hpp
                comserver/window_comserver.hpp
                comserver/comserver_handoff.hpp
)

target_include_directories(corehostw PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/cli
    ${CMAKE_CURRENT_SOURCE_DIR}/window
    ${CMAKE_SOURCE_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(corehostw PRIVATE
    libconsole
    libcoreio
    libcorepty
    libcorewindow
    libinterop
    libpseudowindow
    libscreen
    libvtparser
    libvtstate
    conhost_proxy_headers
    common
    ole32
    shell32
    user32
)

corehost_target_msvc_linker_options(corehostw PRIVATE "/OPT:REF" "/OPT:ICF")
corehost_target_msvc_linker_option(corehostw PRIVATE "/SUBSYSTEM:WINDOWS,10.0")

