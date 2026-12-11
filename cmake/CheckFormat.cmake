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
set(bad_files 0)

foreach(file IN LISTS files)
    execute_process(
        COMMAND "${CLANG_FORMAT_EXECUTABLE}" --dry-run --Werror -- "${file}"
        WORKING_DIRECTORY "${SOURCE_DIR}"
        OUTPUT_VARIABLE format_output
        ERROR_VARIABLE format_error
        RESULT_VARIABLE format_result
    )
    if(NOT format_result EQUAL 0)
        math(EXPR bad_files "${bad_files} + 1")
        message(SEND_ERROR "${file} is not clang-format clean")
        if(format_output)
            message(SEND_ERROR "${format_output}")
        endif()
        if(format_error)
            message(SEND_ERROR "${format_error}")
        endif()
    endif()
endforeach()

if(bad_files GREATER 0)
    message(FATAL_ERROR "${bad_files} C++ file(s) need clang-format")
endif()

list(LENGTH files file_count)
message(STATUS "Checked ${file_count} C++ files for formatting")
