add_executable(test_launch_target
    test_launch_target.cpp
    )
target_include_directories(test_launch_target PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/..)
# launch_target.hpp includes shell/shell.hpp, so common must be linked explicitly.
target_link_libraries(test_launch_target PRIVATE libconfig common)
add_test(NAME Cli.LaunchTarget COMMAND test_launch_target)
set_tests_properties(Cli.LaunchTarget PROPERTIES LABELS "cli" TIMEOUT 30)
