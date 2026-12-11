# Collect the C++ sources that the repository owns: tracked files plus
# untracked files that are not ignored. The caller supplies SOURCE_DIR and
# GIT_EXECUTABLE.
function(corehost_collect_code_files output)
    if(NOT GIT_EXECUTABLE)
        find_program(GIT_EXECUTABLE NAMES git git.exe)
    endif()
    if(NOT GIT_EXECUTABLE)
        message(FATAL_ERROR "git was not found; cannot enumerate code files")
    endif()

    execute_process(
        COMMAND "${GIT_EXECUTABLE}" -c core.quotepath=false ls-files --cached --others --exclude-standard --
                "*.cpp" "*.hpp"
        WORKING_DIRECTORY "${SOURCE_DIR}"
        OUTPUT_VARIABLE files
        ERROR_VARIABLE git_error
        RESULT_VARIABLE git_result
    )
    if(NOT git_result EQUAL 0)
        message(FATAL_ERROR "git ls-files failed: ${git_error}")
    endif()

    string(REPLACE "\r\n" "\n" files "${files}")
    string(STRIP "${files}" files)
    string(REPLACE "\n" ";" files "${files}")
    list(FILTER files EXCLUDE REGEX "^$")
    set("${output}" "${files}" PARENT_SCOPE)
endfunction()
