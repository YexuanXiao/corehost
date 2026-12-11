cmake_minimum_required(VERSION 4.3)

if(NOT SOURCE_DIR OR NOT STAGE_DIR OR NOT OUTPUT_FILE OR NOT COREHOSTW_EXE OR NOT SHELL_EXT_DLL)
    message(FATAL_ERROR "SOURCE_DIR, STAGE_DIR, OUTPUT_FILE, COREHOSTW_EXE, and SHELL_EXT_DLL are required")
endif()
if(NOT IDENTITY_NAME OR NOT PUBLISHER OR NOT IDENTITY_VERSION OR NOT PROCESSOR_ARCHITECTURE)
    message(FATAL_ERROR "IDENTITY_NAME, PUBLISHER, IDENTITY_VERSION, and PROCESSOR_ARCHITECTURE are required")
endif()

if(NOT MAKEAPPX_EXECUTABLE OR MAKEAPPX_EXECUTABLE MATCHES "-NOTFOUND$")
    file(GLOB _makeappx_candidates
        "$ENV{ProgramFiles\(x86\)}/Windows Kits/10/bin/*/x64/makeappx.exe"
        "$ENV{ProgramFiles}/Windows Kits/10/bin/*/x64/makeappx.exe"
    )
    if(_makeappx_candidates)
        list(SORT _makeappx_candidates)
        list(GET _makeappx_candidates -1 MAKEAPPX_EXECUTABLE)
    endif()
endif()
if(NOT MAKEAPPX_EXECUTABLE OR NOT EXISTS "${MAKEAPPX_EXECUTABLE}")
    message(FATAL_ERROR "makeappx.exe was not found; pass -DMAKEAPPX_EXECUTABLE=<path>")
endif()

file(REMOVE_RECURSE "${STAGE_DIR}")
file(MAKE_DIRECTORY "${STAGE_DIR}/Assets")
configure_file("${SOURCE_DIR}/msix/Package.appxmanifest.in" "${STAGE_DIR}/AppxManifest.xml" @ONLY)
file(COPY "${SOURCE_DIR}/msix/Assets/" DESTINATION "${STAGE_DIR}/Assets")
file(COPY_FILE "${COREHOSTW_EXE}" "${STAGE_DIR}/corehostw.exe")
file(COPY_FILE "${SHELL_EXT_DLL}" "${STAGE_DIR}/CoreHostShellExt.dll")

get_filename_component(output_directory "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")

message(STATUS "Packing MSIX with ${MAKEAPPX_EXECUTABLE}")
execute_process(
    COMMAND "${MAKEAPPX_EXECUTABLE}" pack /d "${STAGE_DIR}" /p "${OUTPUT_FILE}" /o
    RESULT_VARIABLE pack_result
    OUTPUT_VARIABLE pack_output
    ERROR_VARIABLE pack_error
)
if(NOT pack_result EQUAL 0)
    message(FATAL_ERROR "makeappx failed (${pack_result})\n${pack_output}\n${pack_error}")
endif()
message(STATUS "Created ${OUTPUT_FILE}")
