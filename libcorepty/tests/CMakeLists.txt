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
add_executable(test_terminal_sink_overlapped
    test_terminal_sink_overlapped.cpp)
target_link_libraries(test_terminal_sink_overlapped PRIVATE libcorepty)
add_test(NAME TerminalSink.Overlapped COMMAND test_terminal_sink_overlapped)
set_tests_properties(TerminalSink.Overlapped PROPERTIES LABELS "terminalsink" TIMEOUT 30)
set_tests_properties(TerminalSink.Reference PROPERTIES LABELS "terminalsink" TIMEOUT 30)

add_executable(test_terminal_sink_backpressure
    test_terminal_sink_backpressure.cpp)
target_link_libraries(test_terminal_sink_backpressure PRIVATE libcorepty)
add_test(NAME TerminalSink.Backpressure COMMAND test_terminal_sink_backpressure)
set_tests_properties(TerminalSink.Backpressure PROPERTIES LABELS "terminalsink" TIMEOUT 30)

add_executable(test_terminal_sink_teardown
    test_terminal_sink_teardown.cpp
)
target_link_libraries(test_terminal_sink_teardown PRIVATE libcorepty)
add_test(NAME TerminalSink.TeardownOrder COMMAND test_terminal_sink_teardown)
set_tests_properties(TerminalSink.TeardownOrder PROPERTIES LABELS "terminalsink" TIMEOUT 30)

add_executable(test_pipe_carrier
    test_pipe_carrier.cpp
)
target_link_libraries(test_pipe_carrier PRIVATE libcorepty)
add_test(NAME ConptyIO.PipeCarrier COMMAND test_pipe_carrier)
set_tests_properties(ConptyIO.PipeCarrier PROPERTIES LABELS "conptyio" TIMEOUT 30)

add_executable(test_query_surface
    test_query_surface.cpp
)
target_link_libraries(test_query_surface PRIVATE libcorepty)
add_test(NAME ConsoleQuery.Surface COMMAND test_query_surface)
set_tests_properties(ConsoleQuery.Surface PROPERTIES LABELS "consolekernel" TIMEOUT 30)

add_executable(test_conpty_surface
    test_conpty_surface.cpp
)
target_link_libraries(test_conpty_surface PRIVATE libcorepty)
add_test(NAME ConptyIO.Surface COMMAND test_conpty_surface)
set_tests_properties(ConptyIO.Surface PROPERTIES LABELS "conptyio" TIMEOUT 30)

add_executable(test_raw_output_relay
    test_raw_output_relay.cpp
)
target_link_libraries(test_raw_output_relay PRIVATE libcorepty)
add_test(NAME ConptyIO.RawOutputRelay COMMAND test_raw_output_relay)
set_tests_properties(ConptyIO.RawOutputRelay PROPERTIES LABELS "conptyio" TIMEOUT 30)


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
target_link_libraries(test_defterm_app PRIVATE libconsolehost)
target_include_directories(test_defterm_app PRIVATE ${CMAKE_SOURCE_DIR}/corehost)
add_test(NAME DeftermApp.Reference COMMAND test_defterm_app)
set_tests_properties(DeftermApp.Reference PROPERTIES LABELS "defterm" TIMEOUT 30)
add_executable(test_output_title
    test_output_title.cpp
)
target_link_libraries(test_output_title PRIVATE libcorepty)
add_test(NAME ConsoleOutput.Title COMMAND test_output_title)
set_tests_properties(ConsoleOutput.Title PROPERTIES LABELS "consoleoutput" TIMEOUT 30)
add_executable(test_output_window_visibility
    test_output_window_visibility.cpp
)
target_link_libraries(test_output_window_visibility PRIVATE libcorepty)
add_test(NAME ConsoleOutput.WindowVisibility COMMAND test_output_window_visibility)
set_tests_properties(ConsoleOutput.WindowVisibility PROPERTIES LABELS "consoleoutput" TIMEOUT 30)
add_executable(test_output_scrollback
    test_output_scrollback.cpp
)
target_link_libraries(test_output_scrollback PRIVATE libcorepty)
add_test(NAME ConsoleOutput.Scrollback COMMAND test_output_scrollback)
set_tests_properties(ConsoleOutput.Scrollback PROPERTIES LABELS "consoleoutput" TIMEOUT 30)
