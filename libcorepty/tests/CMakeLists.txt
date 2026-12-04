add_executable(test_defterm_connect
    test_defterm_connect.cpp
)
target_link_libraries(test_defterm_connect PRIVATE libcorepty)
add_test(NAME DeftermApp.ConnectInfo COMMAND test_defterm_connect)
set_tests_properties(DeftermApp.ConnectInfo PROPERTIES LABELS "defterm" TIMEOUT 30)
add_executable(test_conptyio
    test_conptyio.cpp
)
target_link_libraries(test_conptyio PRIVATE libcorepty)
add_test(NAME ConptyIO.Reference COMMAND test_conptyio)
set_tests_properties(ConptyIO.Reference PROPERTIES LABELS "conptyio" TIMEOUT 30)
add_executable(test_pseudo_window_source
    test_pseudo_window_source.cpp
)
target_link_libraries(test_pseudo_window_source PRIVATE libcorepty)
add_test(NAME PseudoWindow.Reference COMMAND test_pseudo_window_source)
set_tests_properties(PseudoWindow.Reference PROPERTIES LABELS "pseudowindow" TIMEOUT 30)
add_executable(test_pty_input_source
    test_pty_input_source.cpp
)
target_link_libraries(test_pty_input_source PRIVATE libcorepty)
add_test(NAME PtyInputSource.Reference COMMAND test_pty_input_source)
set_tests_properties(PtyInputSource.Reference PROPERTIES LABELS "ptyinput" TIMEOUT 30)
add_executable(test_pty_signal_source
    test_pty_signal_source.cpp
)
target_link_libraries(test_pty_signal_source PRIVATE libcorepty)
add_test(NAME PtySignalSource.Reference COMMAND test_pty_signal_source)
set_tests_properties(PtySignalSource.Reference PROPERTIES LABELS "ptysignal" TIMEOUT 30)
add_executable(test_terminal_sink
    test_terminal_sink.cpp
)
target_link_libraries(test_terminal_sink PRIVATE libcorepty)
add_test(NAME TerminalSink.Reference COMMAND test_terminal_sink)
set_tests_properties(TerminalSink.Reference PROPERTIES LABELS "terminalsink" TIMEOUT 30)
add_executable(test_console_kernel_ingress
    test_console_kernel_ingress.cpp
)
target_link_libraries(test_console_kernel_ingress PRIVATE libcorepty)
add_test(NAME ConsoleKernelIngress.Reference COMMAND test_console_kernel_ingress)
set_tests_properties(ConsoleKernelIngress.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)
add_executable(test_console_connection_ingress
    test_console_connection_ingress.cpp
)
target_link_libraries(test_console_connection_ingress PRIVATE libcorepty)
add_test(NAME ConsoleConnectionIngress.Reference COMMAND test_console_connection_ingress)
set_tests_properties(ConsoleConnectionIngress.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)
add_executable(test_console_raw_ingress
    test_console_raw_ingress.cpp
)
target_link_libraries(test_console_raw_ingress PRIVATE libcorepty)
add_test(NAME ConsoleRawIngress.Reference COMMAND test_console_raw_ingress)
set_tests_properties(ConsoleRawIngress.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)
add_executable(test_console_server_ingress
    test_console_server_ingress.cpp
)
target_link_libraries(test_console_server_ingress PRIVATE libcorepty)
add_test(NAME ConsoleServerIngress.Reference COMMAND test_console_server_ingress)
set_tests_properties(ConsoleServerIngress.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)
add_executable(test_console_server_frame_pump
    test_console_server_frame_pump.cpp
)
target_link_libraries(test_console_server_frame_pump PRIVATE libcorepty)
add_test(NAME ConsoleServerFramePump.Reference COMMAND test_console_server_frame_pump)
set_tests_properties(ConsoleServerFramePump.Reference PROPERTIES LABELS "consolekernel" TIMEOUT 30)
add_executable(test_console_output_equivalence
    test_console_output_equivalence.cpp
)
target_link_libraries(test_console_output_equivalence PRIVATE libcorepty)
add_test(NAME ConsoleOutputEquivalence.Reference COMMAND test_console_output_equivalence)
set_tests_properties(ConsoleOutputEquivalence.Reference PROPERTIES LABELS "consoleoutput" TIMEOUT 30)
add_executable(test_console_output_cursor
    test_console_output_cursor.cpp
)
target_link_libraries(test_console_output_cursor PRIVATE libcorepty)
add_test(NAME ConsoleOutputCursor.Reference COMMAND test_console_output_cursor)
set_tests_properties(ConsoleOutputCursor.Reference PROPERTIES LABELS "consoleoutput" TIMEOUT 30)
add_executable(test_console_output_scroll
    test_console_output_scroll.cpp
)
target_link_libraries(test_console_output_scroll PRIVATE libcorepty)
add_test(NAME ConsoleOutputScroll.Reference COMMAND test_console_output_scroll)
set_tests_properties(ConsoleOutputScroll.Reference PROPERTIES LABELS "consoleoutput" TIMEOUT 30)
add_executable(test_conpty_real_server
    test_conpty_real_server.cpp
)
target_link_libraries(test_conpty_real_server PRIVATE libcorepty)
add_test(NAME ConptyRealServer.Reference COMMAND test_conpty_real_server)
set_tests_properties(ConptyRealServer.Reference PROPERTIES LABELS "conptyapp" TIMEOUT 30)
add_executable(test_defterm_app
    test_defterm_app.cpp
)
target_link_libraries(test_defterm_app PRIVATE libcorepty)
add_test(NAME DeftermApp.Reference COMMAND test_defterm_app)
set_tests_properties(DeftermApp.Reference PROPERTIES LABELS "defterm" TIMEOUT 30)
