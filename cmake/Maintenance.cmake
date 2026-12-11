# Formatting and spelling maintenance targets. These do not build project
# targets and are available independently of BUILD_TESTS.

find_package(Git QUIET)
if(Git_FOUND)
    set(COREHOST_GIT_EXECUTABLE "${GIT_EXECUTABLE}")
else()
    set(COREHOST_GIT_EXECUTABLE "git")
endif()

set(COREHOST_BANNED_WORDS_FILE "${CMAKE_SOURCE_DIR}/banned.txt" CACHE FILEPATH
    "One forbidden word per line; checked by the check-spelling target")

add_custom_target(format-code
    COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DGIT_EXECUTABLE=${COREHOST_GIT_EXECUTABLE}"
            -P "${CMAKE_SOURCE_DIR}/cmake/FormatCode.cmake"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    COMMENT "Formatting C++ sources"
    VERBATIM
    USES_TERMINAL
)

option(COREHOST_ENABLE_CHECK_FORMAT "Enable the CI-only check-format target" OFF)
if(COREHOST_ENABLE_CHECK_FORMAT)
    add_custom_target(check-format
        COMMAND "${CMAKE_COMMAND}"
                "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
                "-DGIT_EXECUTABLE=${COREHOST_GIT_EXECUTABLE}"
                -P "${CMAKE_SOURCE_DIR}/cmake/CheckFormat.cmake"
        WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        COMMENT "Checking C++ formatting"
        VERBATIM
        USES_TERMINAL
    )
endif()

add_custom_target(check-spelling
    COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DGIT_EXECUTABLE=${COREHOST_GIT_EXECUTABLE}"
            "-DBANNED_WORDS_FILE=${COREHOST_BANNED_WORDS_FILE}"
            -P "${CMAKE_SOURCE_DIR}/cmake/CheckSpelling.cmake"
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    COMMENT "Checking C++ sources for forbidden words"
    VERBATIM
    USES_TERMINAL
)
