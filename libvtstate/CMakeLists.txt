# libvtstate — parser messages to libscreen state, including VT serialization.
add_library(libvtstate INTERFACE)

target_include_directories(libvtstate INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

# vtstate only needs console::console_state from the console module, not the
# API, the input queues or the kernel. Depending on libconsolestate instead of
# libconsole keeps this edge one-way, so libconsole can link libvtstate once
# VT output parsing moves into console_api (iomodel.md section 12).
target_link_libraries(libvtstate INTERFACE
    libvtparser
    libuisixel
    libinterop
    libscreen
    libconsolestate
    unicode::unicode
)
