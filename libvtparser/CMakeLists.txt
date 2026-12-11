# libvtparser — platform-neutral VT parser (TARGET: standalone, header-only).
add_library(libvtparser INTERFACE)

target_include_directories(libvtparser INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(libvtparser INTERFACE common unicode::unicode libinterop)

