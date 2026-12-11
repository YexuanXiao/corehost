add_library(libuisixel INTERFACE)
target_include_directories(libuisixel INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(libuisixel INTERFACE libvtparser libinterop)
