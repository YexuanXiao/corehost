add_executable(test_box_drawing_glyphs
    test_box_drawing_glyphs.cpp
)
target_link_libraries(test_box_drawing_glyphs PRIVATE libuitext)
add_test(NAME UiText.BoxDrawingGlyphs COMMAND test_box_drawing_glyphs)
set_tests_properties(UiText.BoxDrawingGlyphs PROPERTIES LABELS "uitext" TIMEOUT 30)
add_executable(test_text_metrics
    test_text_metrics.cpp
)
target_link_libraries(test_text_metrics PRIVATE libuitext)
add_test(NAME UiText.Metrics COMMAND test_text_metrics)
set_tests_properties(UiText.Metrics PROPERTIES LABELS "uitext" TIMEOUT 30)

add_executable(test_window_render_model
    test_window_render_model.cpp
)
target_link_libraries(test_window_render_model PRIVATE libcorewindow)
add_test(NAME Window.RenderModel COMMAND test_window_render_model)
set_tests_properties(Window.RenderModel PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_uia
    test_uia.cpp
)
target_link_libraries(test_uia PRIVATE uiautomationcore ole32 oleaut32 user32)
add_dependencies(test_uia corehostw)
add_test(NAME Window.UIA COMMAND test_uia $<TARGET_FILE:corehostw>)
set_tests_properties(Window.UIA PROPERTIES LABELS "window;uia" TIMEOUT 30)
add_executable(test_real_window_source
    test_real_window_source.cpp
)
target_link_libraries(test_real_window_source PRIVATE libcorewindow)
add_test(NAME Window.RealSource COMMAND test_real_window_source)

add_executable(test_real_window_positioned
    test_real_window_positioned.cpp)
target_link_libraries(test_real_window_positioned PRIVATE libcorewindow)
add_test(NAME Window.RealSourcePositioned COMMAND test_real_window_positioned)
set_tests_properties(Window.RealSource PROPERTIES LABELS "window" TIMEOUT 30)
set_tests_properties(Window.RealSourcePositioned PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_theme_contrast
    test_theme_contrast.cpp)
target_link_libraries(test_theme_contrast PRIVATE libcorewindow)
add_test(NAME Window.ThemeContrast COMMAND test_theme_contrast)
set_tests_properties(Window.ThemeContrast PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_window_tsf_input
    test_window_tsf_input.cpp
)
target_link_libraries(test_window_tsf_input PRIVATE libcorewindow)
add_test(NAME Window.TsfDisabled COMMAND test_window_tsf_input)
set_tests_properties(Window.TsfDisabled PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_window_scrollbar_input
    test_window_scrollbar_input.cpp
)
target_link_libraries(test_window_scrollbar_input PRIVATE libcorewindow)
add_test(NAME Window.ScrollbarInput COMMAND test_window_scrollbar_input)
set_tests_properties(Window.ScrollbarInput PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_window_focus
    test_window_focus.cpp
)
target_link_libraries(test_window_focus PRIVATE libcorewindow)
add_test(NAME Window.FocusState COMMAND test_window_focus)
set_tests_properties(Window.FocusState PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_window_tsf_enabled
    test_window_tsf_enabled.cpp
)
target_link_libraries(test_window_tsf_enabled PRIVATE libcorewindow)
add_test(NAME Window.TsfEnabled COMMAND test_window_tsf_enabled)
set_tests_properties(Window.TsfEnabled PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_window_clipboard
    test_window_clipboard.cpp
)
target_link_libraries(test_window_clipboard PRIVATE libcorewindow)
add_test(NAME Window.Clipboard COMMAND test_window_clipboard)
set_tests_properties(Window.Clipboard PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view_sync
    test_renderer_view_sync.cpp
)
target_link_libraries(test_renderer_view_sync PRIVATE libcoreui)
add_test(NAME Window.RendererViewSync COMMAND test_renderer_view_sync)
set_tests_properties(Window.RendererViewSync PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_blink_timeout
    test_renderer_blink_timeout.cpp
)
target_link_libraries(test_renderer_blink_timeout PRIVATE libcoreui)
add_test(NAME Window.RendererBlinkTimeout COMMAND test_renderer_blink_timeout)
set_tests_properties(Window.RendererBlinkTimeout PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_scroll_state_snap
    test_scroll_state_snap.cpp
)
target_link_libraries(test_scroll_state_snap PRIVATE libcorewindow)
add_test(NAME Window.ScrollStateSnap COMMAND test_scroll_state_snap)
set_tests_properties(Window.ScrollStateSnap PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_window_geometry_calculations
    test_window_geometry_calculations.cpp
)
target_link_libraries(test_window_geometry_calculations PRIVATE libinterop)
add_test(NAME Interop.WindowGeometryCalculations COMMAND test_window_geometry_calculations)
set_tests_properties(Interop.WindowGeometryCalculations PROPERTIES LABELS "interop" TIMEOUT 30)

add_executable(test_log_no_side_effects
    test_log_no_side_effects.cpp
)
target_link_libraries(test_log_no_side_effects PRIVATE libcoreui)
target_compile_definitions(test_log_no_side_effects PRIVATE COREHOST_DISABLE_LOG)
add_test(NAME Window.DisabledLogNoSideEffects COMMAND test_log_no_side_effects)
set_tests_properties(Window.DisabledLogNoSideEffects PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view_kernel
    test_renderer_view_kernel.cpp
)
target_link_libraries(test_renderer_view_kernel PRIVATE libcoreui)
add_test(NAME Window.RendererViewKernel COMMAND test_renderer_view_kernel)
set_tests_properties(Window.RendererViewKernel PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_renderer_view_kernel_smoke
    test_renderer_view_kernel_smoke.cpp
)
target_link_libraries(test_renderer_view_kernel_smoke PRIVATE libcoreui libcorewindow libconsole)
add_test(NAME Window.RendererViewKernelSmoke COMMAND test_renderer_view_kernel_smoke)
set_tests_properties(Window.RendererViewKernelSmoke PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_real_window_app
    test_real_window_app.cpp
)
target_link_libraries(test_real_window_app PRIVATE libcorewindow libconsolehost)
target_include_directories(test_real_window_app PRIVATE ${CMAKE_SOURCE_DIR}/corehost/window)
add_test(NAME Window.RealWindowApp COMMAND test_real_window_app)
set_tests_properties(Window.RealWindowApp PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_window_ctrl_c
    test_window_ctrl_c.cpp
)
target_link_libraries(test_window_ctrl_c PRIVATE libcorewindow libconsolehost)
target_include_directories(test_window_ctrl_c PRIVATE ${CMAKE_SOURCE_DIR}/corehost/window)
add_test(NAME Window.CtrlCInput COMMAND test_window_ctrl_c)
set_tests_properties(Window.CtrlCInput PROPERTIES LABELS "window;controlevent" TIMEOUT 30)
add_executable(test_console_control_transport
    test_console_control_transport.cpp
)
target_link_libraries(test_console_control_transport PRIVATE libcorewindow)
add_test(NAME Window.ConsoleControlTransport COMMAND test_console_control_transport)
set_tests_properties(Window.ConsoleControlTransport PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_defterm_app_client
    test_defterm_app_client.cpp
    )
target_link_libraries(test_defterm_app_client PRIVATE libcorewindow libconsolehost)
target_include_directories(test_defterm_app_client PRIVATE ${CMAKE_SOURCE_DIR}/corehost/window ${CMAKE_SOURCE_DIR}/corehost)
add_test(NAME Window.DeftermAppClient COMMAND test_defterm_app_client)
set_tests_properties(Window.DeftermAppClient PROPERTIES LABELS "window;defterm" TIMEOUT 30)
add_executable(test_control_event_client
    test_control_event_client.cpp
)
add_dependencies(test_real_window_app test_control_event_client)
add_executable(test_defterm_control_event
    test_defterm_control_event.cpp
)
target_link_libraries(test_defterm_control_event PRIVATE libcorewindow libconsolehost)
target_include_directories(test_defterm_control_event PRIVATE ${CMAKE_SOURCE_DIR}/corehost/window ${CMAKE_SOURCE_DIR}/corehost)
add_dependencies(test_defterm_control_event test_control_event_client)
add_test(NAME Window.DeftermControlEvent COMMAND test_defterm_control_event)
set_tests_properties(Window.DeftermControlEvent PROPERTIES LABELS "window;defterm;controlevent" TIMEOUT 30)
add_executable(test_conpty_control_event
    test_conpty_control_event.cpp
)
target_link_libraries(test_conpty_control_event PRIVATE libcorepty libcorewindow libconsolehost)
target_include_directories(test_conpty_control_event PRIVATE ${CMAKE_SOURCE_DIR}/corehost/window ${CMAKE_SOURCE_DIR}/corehost)
add_dependencies(test_conpty_control_event test_control_event_client)
add_test(NAME Window.ConptyControlEvent COMMAND test_conpty_control_event)
set_tests_properties(Window.ConptyControlEvent PROPERTIES LABELS "window;conpty;controlevent" TIMEOUT 30)
add_executable(test_window_app_calculations
    test_window_app_calculations.cpp
)
target_link_libraries(test_window_app_calculations PRIVATE libcorewindow)
add_test(NAME Window.AppCalculations COMMAND test_window_app_calculations)
set_tests_properties(Window.AppCalculations PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_window_input_translation
    test_window_input_translation.cpp
)
target_link_libraries(test_window_input_translation PRIVATE libcorewindow)
add_test(NAME Window.InputTranslation COMMAND test_window_input_translation)
set_tests_properties(Window.InputTranslation PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_window_mouse_filter
    test_window_mouse_filter.cpp
)
target_link_libraries(test_window_mouse_filter PRIVATE libcorewindow)
add_test(NAME Window.MouseFilter COMMAND test_window_mouse_filter)
set_tests_properties(Window.MouseFilter PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_real_window_mouse
    test_real_window_mouse.cpp
)
target_link_libraries(test_real_window_mouse PRIVATE libcorewindow)
add_test(NAME Window.RealWindowMouse COMMAND test_real_window_mouse)
set_tests_properties(Window.RealWindowMouse PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_real_window_key
    test_real_window_key.cpp
)
target_link_libraries(test_real_window_key PRIVATE libcorewindow)
add_test(NAME Window.RealWindowKey COMMAND test_real_window_key)
set_tests_properties(Window.RealWindowKey PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_window_initial_state
    test_window_initial_state.cpp
)
target_link_libraries(test_window_initial_state PRIVATE libcorewindow)
add_test(NAME Window.InitialState COMMAND test_window_initial_state)
set_tests_properties(Window.InitialState PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_connected_window_title
    test_connected_window_title.cpp
)
target_link_libraries(test_connected_window_title PRIVATE libcorewindow libconsolehost)
add_test(NAME Window.ConnectedTitle COMMAND test_connected_window_title)
set_tests_properties(Window.ConnectedTitle PROPERTIES LABELS "window" TIMEOUT 30)
add_executable(test_selection_auto_scroll
    test_selection_auto_scroll.cpp
)
target_link_libraries(test_selection_auto_scroll PRIVATE libcorewindow)
add_test(NAME Window.SelectionAutoScroll COMMAND test_selection_auto_scroll)
set_tests_properties(Window.SelectionAutoScroll PROPERTIES LABELS "window" TIMEOUT 30)

add_executable(test_window_selection
    test_window_selection.cpp
)
target_link_libraries(test_window_selection PRIVATE libcorewindow libconsole)
add_test(NAME Window.Selection COMMAND test_window_selection)
set_tests_properties(Window.Selection PROPERTIES LABELS "window" TIMEOUT 30)
