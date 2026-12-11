add_executable(test_config
    test_config.cpp
)
target_link_libraries(test_config PRIVATE libconfig)
add_test(NAME Config.Defaults COMMAND test_config)
set_tests_properties(Config.Defaults PROPERTIES LABELS "config" TIMEOUT 30)

add_executable(test_decimal_text
    test_decimal_text.cpp
)
target_link_libraries(test_decimal_text PRIVATE libconfig common)
add_test(NAME Config.DecimalText COMMAND test_decimal_text)
set_tests_properties(Config.DecimalText PROPERTIES LABELS "config" TIMEOUT 30)
