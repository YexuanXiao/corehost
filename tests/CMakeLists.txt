# Test-only targets live under this directory. The root CMakeLists only enters
# it when BUILD_TESTS is enabled.

set(COREHOST_TEST_DIRECTORIES
    libcorepty/tests
    libconsolehost/tests
    libconsole/tests
    libcoreio/tests
    libscreen/tests
    libvtparser/tests
    libvtstate/tests
    corehost/window/tests
    corehost/cli/tests
    libconfig/tests
    libuitext/tests
)

foreach(test_directory IN LISTS COREHOST_TEST_DIRECTORIES)
    add_subdirectory("${CMAKE_SOURCE_DIR}/${test_directory}" "${CMAKE_BINARY_DIR}/${test_directory}")
endforeach()