# libvtstate — parser messages to libscreen state, including VT serialization
# and Sixel image decoding.
add_library(libvtstate INTERFACE)

target_include_directories(libvtstate INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

target_link_libraries(libvtstate INTERFACE
    libvtparser
    libinterop
    libscreen
    libconsolestate
    unicode::unicode
)
