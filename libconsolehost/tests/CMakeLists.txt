add_executable(test_console_connect
    test_console_connect.cpp
)
target_link_libraries(test_console_connect PRIVATE libconsolehost)
add_test(NAME ConsoleConnect.Info COMMAND test_console_connect)
set_tests_properties(ConsoleConnect.Info PROPERTIES LABELS "consoleconnect" TIMEOUT 30)

add_executable(test_console_kernel_ingress
    test_console_kernel_ingress.cpp
)
target_link_libraries(test_console_kernel_ingress PRIVATE libconsolehost)
add_test(NAME ConsoleKernelIngress.Reference COMMAND test_console_kernel_ingress)
set_tests_properties(ConsoleKernelIngress.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_console_connection_ingress
    test_console_connection_ingress.cpp
)
target_link_libraries(test_console_connection_ingress PRIVATE libconsolehost)
add_test(NAME ConsoleConnectionIngress.Reference COMMAND test_console_connection_ingress)
set_tests_properties(ConsoleConnectionIngress.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_console_raw_ingress
    test_console_raw_ingress.cpp
)
target_link_libraries(test_console_raw_ingress PRIVATE libconsolehost)
add_test(NAME ConsoleRawIngress.Reference COMMAND test_console_raw_ingress)
set_tests_properties(ConsoleRawIngress.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_console_server_ingress
    test_console_server_ingress.cpp
)
target_link_libraries(test_console_server_ingress PRIVATE libconsolehost)
add_test(NAME ConsoleServerIngress.Reference COMMAND test_console_server_ingress)
set_tests_properties(ConsoleServerIngress.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_console_server_frame_pump
    test_console_server_frame_pump.cpp
)
target_link_libraries(test_console_server_frame_pump PRIVATE libconsolehost)
add_test(NAME ConsoleServerFramePump.Reference COMMAND test_console_server_frame_pump)
set_tests_properties(ConsoleServerFramePump.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_connect_order
    test_connect_order.cpp
)
target_link_libraries(test_connect_order PRIVATE libconsolehost)
add_test(NAME ConsoleConnectionOrder.Reference COMMAND test_connect_order)
set_tests_properties(ConsoleConnectionOrder.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_first_connect
    test_first_connect.cpp
)
target_link_libraries(test_first_connect PRIVATE libconsolehost)
add_test(NAME ConsoleFirstConnect.Reference COMMAND test_first_connect)
set_tests_properties(ConsoleFirstConnect.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_input_mouse
    test_input_mouse.cpp
)
target_link_libraries(test_input_mouse PRIVATE libconsolehost)
add_test(NAME ConsoleInput.MouseState COMMAND test_input_mouse)
set_tests_properties(ConsoleInput.MouseState PROPERTIES LABELS "consoleinput" TIMEOUT 30)

add_executable(test_connection_objects
    test_connection_objects.cpp
)
target_link_libraries(test_connection_objects PRIVATE libconsolehost)
add_test(NAME ConsoleConnection.Objects COMMAND test_connection_objects)
set_tests_properties(ConsoleConnection.Objects PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_input_focus_alt
    test_input_focus_alt.cpp
)
target_link_libraries(test_input_focus_alt PRIVATE libconsolehost)
add_test(NAME ConsoleInput.FocusAlt COMMAND test_input_focus_alt)
set_tests_properties(ConsoleInput.FocusAlt PROPERTIES LABELS "consolekernel" TIMEOUT 30)

