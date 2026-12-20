add_executable(test_vtparser
    test_vtparser.cpp
)
target_link_libraries(test_vtparser PRIVATE libvtparser)
add_test(NAME VtParser.Reference COMMAND test_vtparser)
set_tests_properties(VtParser.Reference PROPERTIES LABELS "vtparser" TIMEOUT 30)
add_executable(test_focus_sequences
    test_focus_sequences.cpp
)
target_link_libraries(test_focus_sequences PRIVATE libvtparser)
add_test(NAME VtParser.FocusSequences COMMAND test_focus_sequences)
set_tests_properties(VtParser.FocusSequences PROPERTIES LABELS "vtparser" TIMEOUT 30)

add_executable(test_vt52_parser
    test_vt52_parser.cpp
)
target_link_libraries(test_vt52_parser PRIVATE libvtparser)
add_test(NAME VtParser.VT52 COMMAND test_vt52_parser)
set_tests_properties(VtParser.VT52 PROPERTIES LABELS "vtparser" TIMEOUT 30)

add_executable(test_raw_output
    test_raw_output.cpp
)
target_link_libraries(test_raw_output PRIVATE libvtparser)
add_test(NAME VtParser.RawOutput COMMAND test_raw_output)
set_tests_properties(VtParser.RawOutput PROPERTIES LABELS "vtparser" TIMEOUT 30)