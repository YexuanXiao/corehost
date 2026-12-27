add_executable(test_consoleapi
    test_consoleapi.cpp
)
target_link_libraries(test_consoleapi PRIVATE libconsole)
target_compile_definitions(test_consoleapi PRIVATE COREPTY_TESTING)
add_test(NAME ConsoleAPI.Reference COMMAND test_consoleapi)
set_tests_properties(ConsoleAPI.Reference PROPERTIES LABELS "consoleapi" TIMEOUT 30)

add_executable(test_console_payloads
    test_console_payloads.cpp
)
target_link_libraries(test_console_payloads PRIVATE libconsole)
add_test(NAME ConsoleAPI.Payloads COMMAND test_console_payloads)
set_tests_properties(ConsoleAPI.Payloads PROPERTIES LABELS "consoleapi" TIMEOUT 30)

add_executable(test_consoleinput
    test_consoleinput.cpp
)
target_link_libraries(test_consoleinput PRIVATE libconsole)
add_test(NAME ConsoleInput.Reference COMMAND test_consoleinput)
set_tests_properties(ConsoleInput.Reference PROPERTIES LABELS "consoleinput" TIMEOUT 30)
add_executable(test_input_ready
    test_input_ready.cpp
)
target_link_libraries(test_input_ready PRIVATE libconsole)
add_test(NAME ConsoleInput.Ready COMMAND test_input_ready)
set_tests_properties(ConsoleInput.Ready PROPERTIES LABELS "consoleinput" TIMEOUT 30)

add_executable(test_mouse_input
    test_mouse_input.cpp
)
target_link_libraries(test_mouse_input PRIVATE libconsole)
add_test(NAME ConsoleInput.MouseCodec COMMAND test_mouse_input)
set_tests_properties(ConsoleInput.MouseCodec PROPERTIES LABELS "consoleinput" TIMEOUT 30)

add_executable(test_key_input
    test_key_input.cpp
)
target_link_libraries(test_key_input PRIVATE libconsole)
add_test(NAME ConsoleInput.KeyCodec COMMAND test_key_input)
set_tests_properties(ConsoleInput.KeyCodec PROPERTIES LABELS "consoleinput" TIMEOUT 30)
add_executable(test_console_kernel
    test_console_kernel.cpp
)
target_link_libraries(test_console_kernel PRIVATE libconsole)
add_test(NAME ConsoleKernel.Reference COMMAND test_console_kernel)
set_tests_properties(ConsoleKernel.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)
add_executable(test_console_context
    test_console_context.cpp
)
target_link_libraries(test_console_context PRIVATE libconsole)
add_test(NAME ConsoleContext.Basic COMMAND test_console_context)
set_tests_properties(ConsoleContext.Basic PROPERTIES LABELS "console" TIMEOUT 30)
add_executable(test_console_resize_rules
    test_console_resize_rules.cpp
)
target_link_libraries(test_console_resize_rules PRIVATE libconsole)
add_test(NAME ConsoleApi.ResizeRules COMMAND test_console_resize_rules)
set_tests_properties(ConsoleApi.ResizeRules PROPERTIES LABELS "consoleapi" TIMEOUT 30)
add_executable(test_console_read_unbuffered
    test_console_read_unbuffered.cpp
)
target_link_libraries(test_console_read_unbuffered PRIVATE libconsole)
add_test(NAME ConsoleApi.ReadUnbuffered COMMAND test_console_read_unbuffered)
set_tests_properties(ConsoleApi.ReadUnbuffered PROPERTIES LABELS "consoleapi" TIMEOUT 30)
add_executable(test_console_write_output_clip
    test_console_write_output_clip.cpp
)
target_link_libraries(test_console_write_output_clip PRIVATE libconsole)
add_test(NAME ConsoleApi.WriteOutputClip COMMAND test_console_write_output_clip)
set_tests_properties(ConsoleApi.WriteOutputClip PROPERTIES LABELS "consoleapi" TIMEOUT 30)
add_executable(test_console_read_output_clip
    test_console_read_output_clip.cpp
)
target_link_libraries(test_console_read_output_clip PRIVATE libconsole)
add_test(NAME ConsoleApi.ReadOutputClip COMMAND test_console_read_output_clip)
set_tests_properties(ConsoleApi.ReadOutputClip PROPERTIES LABELS "consoleapi" TIMEOUT 30)
add_executable(test_console_read_input_capacity
    test_console_read_input_capacity.cpp
)
target_link_libraries(test_console_read_input_capacity PRIVATE libconsole)
add_test(NAME ConsoleApi.ReadInputCapacity COMMAND test_console_read_input_capacity)
set_tests_properties(ConsoleApi.ReadInputCapacity PROPERTIES LABELS "consoleapi" TIMEOUT 30)
add_executable(test_selection_history
    test_selection_history.cpp
)
target_link_libraries(test_selection_history PRIVATE libconsole)
add_test(NAME ConsoleSelection.History COMMAND test_selection_history)
set_tests_properties(ConsoleSelection.History PROPERTIES LABELS "libscreen;console" TIMEOUT 30)