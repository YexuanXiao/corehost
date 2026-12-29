add_executable(chconfig main.cpp messages.cpp)

target_sources(chconfig
    PRIVATE
        FILE_SET HEADERS
            FILES
                console_arguments.hpp
                default_registration.hpp
                messages.hpp
)

target_link_libraries(chconfig PRIVATE common)

target_include_directories(chconfig PRIVATE "${CMAKE_BINARY_DIR}/corehost")
