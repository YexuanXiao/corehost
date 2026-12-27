add_library(libconsolehost INTERFACE)

target_include_directories(libconsolehost INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/third_parties/deque
)

target_link_libraries(libconsolehost INTERFACE
    libconsole
    libcoreio
    libvtparser
    libvtstate
    common
)
