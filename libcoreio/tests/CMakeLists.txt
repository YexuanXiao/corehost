add_executable(test_coreio
    test_coreio.cpp
)
target_link_libraries(test_coreio PRIVATE libcoreio)
add_test(NAME CoreIO.Reference COMMAND test_coreio)
set_tests_properties(CoreIO.Reference PROPERTIES LABELS "coreio" TIMEOUT 30)
add_executable(test_condrv_server_stop
    test_condrv_server_stop.cpp
)
target_link_libraries(test_condrv_server_stop PRIVATE libcoreio libcorepty)
add_test(NAME CoreIo.CondrvServerStop COMMAND test_condrv_server_stop)
set_tests_properties(CoreIo.CondrvServerStop PROPERTIES LABELS "io" TIMEOUT 30)

add_executable(test_wait
    test_wait.cpp)
target_link_libraries(test_wait PRIVATE common)
add_test(NAME Win32.Wait COMMAND test_wait)
set_tests_properties(Win32.Wait PROPERTIES LABELS "wait" TIMEOUT 30)
