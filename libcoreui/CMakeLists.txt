add_library(libcoreui INTERFACE)

target_include_directories(libcoreui INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/common
)

target_link_libraries(libcoreui INTERFACE
    libconsole
    # renderer_config.hpp and several renderer headers include config.hpp, so
    # this belongs in the link graph rather than as a raw include path: a bare
    # path bypasses the target's own dependencies and definitions.
    libconfig
    libd3d12ui
    libscreen
    libscrollbar
    libuitext
    unicode::unicode
    common
)

target_compile_features(libcoreui INTERFACE cxx_std_23)
