cmake_minimum_required(VERSION 4.3)

include("${CMAKE_CURRENT_LIST_DIR}/ListCodeFiles.cmake")

if(NOT SOURCE_DIR)
    message(FATAL_ERROR "SOURCE_DIR is required")
endif()
if(NOT BANNED_WORDS_FILE)
    message(FATAL_ERROR "BANNED_WORDS_FILE is required")
endif()
if(NOT EXISTS "${BANNED_WORDS_FILE}")
    message(FATAL_ERROR "banned words file does not exist: ${BANNED_WORDS_FILE}")
endif()

file(STRINGS "${BANNED_WORDS_FILE}" banned_lines)
set(banned_words)
foreach(line IN LISTS banned_lines)
    string(STRIP "${line}" word)
    if(NOT word STREQUAL "")
        list(APPEND banned_words "${word}")
    endif()
endforeach()

if(NOT banned_words)
    message(STATUS "banned words file is empty; nothing to check")
    return()
endif()

corehost_collect_code_files(files)
set(violations 0)
set(checked_files 0)

foreach(file IN LISTS files)
    # banned.txt is a product-code policy; tests may contain words that are
    # intentionally used to exercise those paths.
    if(file MATCHES "(^|/)tests?/" OR file MATCHES "(^|/)bench/" OR file MATCHES "(^|/)test_[^/]*$" OR
       file MATCHES "_test\\.(cpp|hpp)$")
        continue()
    endif()
    math(EXPR checked_files "${checked_files} + 1")

    file(STRINGS "${SOURCE_DIR}/${file}" lines)
    set(line_number 0)
    foreach(line IN LISTS lines)
        math(EXPR line_number "${line_number} + 1")
        foreach(word IN LISTS banned_words)
            set(search 0)
            while(TRUE)
                string(SUBSTRING "${line}" ${search} -1 remaining)
                string(FIND "${remaining}" "${word}" position)
                if(position EQUAL -1)
                    break()
                endif()

                math(EXPR found "${search} + ${position}")
                message(SEND_ERROR "${file}:${line_number}: forbidden word '${word}'")
                math(EXPR violations "${violations} + 1")
                math(EXPR search "${found} + 1")
            endwhile()
        endforeach()
    endforeach()
endforeach()

if(violations GREATER 0)
    message(FATAL_ERROR "${violations} forbidden word occurrence(s) found")
endif()

message(STATUS "Checked ${checked_files} non-test C++ files for forbidden words")
