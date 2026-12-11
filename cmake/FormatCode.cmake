cmake_minimum_required(VERSION 4.3)

include("${CMAKE_CURRENT_LIST_DIR}/ListCodeFiles.cmake")

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is required")
endif()

if(NOT CLANG_FORMAT_EXECUTABLE)
    find_program(CLANG_FORMAT_EXECUTABLE NAMES clang-format clang-format.exe)
endif()
if(NOT CLANG_FORMAT_EXECUTABLE)
    message(FATAL_ERROR "clang-format was not found in PATH")
endif()

corehost_collect_code_files(files)
list(LENGTH files file_count)
message(STATUS "Formatting ${file_count} C++ files with ${CLANG_FORMAT_EXECUTABLE}")

foreach(file IN LISTS files)
    execute_process(
        COMMAND "${CLANG_FORMAT_EXECUTABLE}" -i -- "${file}"
        WORKING_DIRECTORY "${SOURCE_DIR}"
        RESULT_VARIABLE format_result
    )
    if(NOT format_result EQUAL 0)
        message(FATAL_ERROR "clang-format failed for ${file}")
    endif()
endforeach()

message(STATUS "Formatted ${file_count} C++ files")
