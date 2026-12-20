add_executable(test_vtstate
    test_vtstate.cpp
)
target_link_libraries(test_vtstate PRIVATE libvtstate)
add_test(NAME VtState.Reference COMMAND test_vtstate)
set_tests_properties(VtState.Reference PROPERTIES LABELS "vtstate" TIMEOUT 30)

add_executable(test_vtserializer
    test_vtserializer.cpp
)
target_link_libraries(test_vtserializer PRIVATE libvtstate)
add_test(NAME VtSerializer.Reference COMMAND test_vtserializer)
set_tests_properties(VtSerializer.Reference PROPERTIES LABELS "vtserializer" TIMEOUT 30)

add_executable(test_applier_state
    test_applier_state.cpp
)
target_link_libraries(test_applier_state PRIVATE libvtstate)
add_test(NAME VtState.ApplierState COMMAND test_applier_state)
set_tests_properties(VtState.ApplierState PROPERTIES LABELS "vtstate" TIMEOUT 30)
add_executable(test_soft_reset
    test_soft_reset.cpp
)
target_link_libraries(test_soft_reset PRIVATE libvtstate)
add_test(NAME VtState.SoftReset COMMAND test_soft_reset)
set_tests_properties(VtState.SoftReset PROPERTIES LABELS "vtstate" TIMEOUT 30)
add_executable(test_hard_reset
    test_hard_reset.cpp
)
target_link_libraries(test_hard_reset PRIVATE libvtstate)
add_test(NAME VtState.HardReset COMMAND test_hard_reset)
set_tests_properties(VtState.HardReset PROPERTIES LABELS "vtstate" TIMEOUT 30)
add_executable(test_terminal_progress
    test_terminal_progress.cpp
)
target_link_libraries(test_terminal_progress PRIVATE libvtstate)
add_test(NAME VtSerializer.TerminalProgress COMMAND test_terminal_progress)
set_tests_properties(VtSerializer.TerminalProgress PROPERTIES LABELS "vtserializer" TIMEOUT 30)
add_executable(test_tab_focus_output
    test_tab_focus_output.cpp
)
target_link_libraries(test_tab_focus_output PRIVATE libvtstate)
add_test(NAME VtState.TabFocusOutput COMMAND test_tab_focus_output)
set_tests_properties(VtState.TabFocusOutput PROPERTIES LABELS "vtstate" TIMEOUT 30)

add_executable(test_private_mode_query
    test_private_mode_query.cpp
)
target_link_libraries(test_private_mode_query PRIVATE libvtstate)
add_test(NAME VtState.PrivateModeQuery COMMAND test_private_mode_query)
set_tests_properties(VtState.PrivateModeQuery PROPERTIES LABELS "vtstate" TIMEOUT 30)

add_executable(test_alternate_screen_modes
    test_alternate_screen_modes.cpp
)
target_link_libraries(test_alternate_screen_modes PRIVATE libvtstate)
add_test(NAME VtState.AlternateScreenModes COMMAND test_alternate_screen_modes)
set_tests_properties(VtState.AlternateScreenModes PROPERTIES LABELS "vtstate" TIMEOUT 30)

add_executable(test_erase_color
    test_erase_color.cpp
)
target_link_libraries(test_erase_color PRIVATE libvtstate)
add_test(NAME VtState.EraseColor COMMAND test_erase_color)
set_tests_properties(VtState.EraseColor PROPERTIES LABELS "vtstate" TIMEOUT 30)

add_executable(test_sixel_display
    test_sixel_display.cpp
)
target_link_libraries(test_sixel_display PRIVATE libvtstate)
add_test(NAME VtState.SixelDisplay COMMAND test_sixel_display)
set_tests_properties(VtState.SixelDisplay PROPERTIES LABELS "vtstate" TIMEOUT 30)

add_executable(test_horizontal_margins
    test_horizontal_margins.cpp
)
target_link_libraries(test_horizontal_margins PRIVATE libvtstate)
add_test(NAME VtState.HorizontalMargins COMMAND test_horizontal_margins)
set_tests_properties(VtState.HorizontalMargins PROPERTIES LABELS "vtstate" TIMEOUT 30)