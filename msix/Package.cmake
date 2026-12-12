cmake_minimum_required(VERSION 4.3)

if(NOT SOURCE_DIR OR NOT STAGE_DIR OR NOT OUTPUT_FILE OR NOT COREHOSTW_EXE OR NOT SHELL_EXT_DLL)
    message(FATAL_ERROR "SOURCE_DIR, STAGE_DIR, OUTPUT_FILE, COREHOSTW_EXE, and SHELL_EXT_DLL are required")
endif()
if(NOT IDENTITY_NAME OR NOT PUBLISHER OR NOT IDENTITY_VERSION OR NOT PROCESSOR_ARCHITECTURE
   OR NOT COREHOST_CLSID_CONSOLE OR NOT COREHOST_CLSID_PROXY OR NOT COREHOST_CLSID_SHELL_COMMAND)
    message(FATAL_ERROR
        "IDENTITY_NAME, PUBLISHER, IDENTITY_VERSION, PROCESSOR_ARCHITECTURE, and the COREHOST_CLSID_* values are required")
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

# Packing requires the manifest template, the app payload, and the project's own
# conhost_proxy output. Everything is supplied by the msix CMake target; nothing
# here is optional.
if(NOT OPENCONSOLE_PROXY_DLL)
    message(FATAL_ERROR "OPENCONSOLE_PROXY_DLL is required for the manifest")
endif()
if(NOT EXISTS "${OPENCONSOLE_PROXY_DLL}")
    message(FATAL_ERROR "OPENCONSOLE_PROXY_DLL does not exist: ${OPENCONSOLE_PROXY_DLL}")
endif()

file(REMOVE_RECURSE "${STAGE_DIR}")
file(MAKE_DIRECTORY "${STAGE_DIR}/Assets")
configure_file("${SOURCE_DIR}/msix/Package.appxmanifest.in" "${STAGE_DIR}/AppxManifest.xml" @ONLY)
file(COPY "${SOURCE_DIR}/msix/Assets/" DESTINATION "${STAGE_DIR}/Assets")
file(COPY_FILE "${COREHOSTW_EXE}" "${STAGE_DIR}/corehostw.exe")
file(COPY_FILE "${SHELL_EXT_DLL}" "${STAGE_DIR}/CoreHostShellExt.dll")

# Proxy/stub for the default terminal handoff interfaces. It is the project's
# own conhost_proxy target and reads the same COREHOST_CLSID_PROXY value, so the
# manifest CLSID and the DLL cannot drift apart.
file(COPY_FILE "${OPENCONSOLE_PROXY_DLL}" "${STAGE_DIR}/OpenConsoleProxy.dll")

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
