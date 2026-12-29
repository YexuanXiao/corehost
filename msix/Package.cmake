cmake_minimum_required(VERSION 4.3)

if(NOT SOURCE_DIR OR NOT STAGE_DIR OR NOT OUTPUT_FILE OR NOT COREHOSTW_EXE OR NOT SHELL_EXT_DLL)
    message(FATAL_ERROR "SOURCE_DIR, STAGE_DIR, OUTPUT_FILE, COREHOSTW_EXE, and SHELL_EXT_DLL are required")
endif()
if(NOT IDENTITY_VERSION OR NOT TARGET_ARCHITECTURE
   OR NOT COREHOST_CLSID_CONSOLE OR NOT COREHOST_CLSID_PROXY OR NOT COREHOST_CLSID_SHELL_COMMAND)
    message(FATAL_ERROR
        "IDENTITY_VERSION, TARGET_ARCHITECTURE, and the COREHOST_CLSID_* values are required")
endif()

# Packing requires the manifest template, the app payload, and the project's own
# conhost_proxy output. Everything is supplied by the msix CMake target; nothing
# here is optional.
if(NOT PROXY_DLL)
    message(FATAL_ERROR "PROXY_DLL is required for the manifest")
endif()
if(NOT EXISTS "${PROXY_DLL}")
    message(FATAL_ERROR "PROXY_DLL does not exist: ${PROXY_DLL}")
endif()

file(REMOVE_RECURSE "${STAGE_DIR}")
file(MAKE_DIRECTORY "${STAGE_DIR}/Assets")
configure_file("${SOURCE_DIR}/msix/Package.appxmanifest.in" "${STAGE_DIR}/AppxManifest.xml" @ONLY)
file(COPY "${SOURCE_DIR}/msix/Assets/" DESTINATION "${STAGE_DIR}/Assets")
file(COPY_FILE "${COREHOSTW_EXE}" "${STAGE_DIR}/corehostw.exe")
file(COPY_FILE "${CHCONFIG_EXE}" "${STAGE_DIR}/chconfig.exe")
file(COPY_FILE "${SHELL_EXT_DLL}" "${STAGE_DIR}/CoreHostShellExt.dll")

# Proxy/stub for the default terminal handoff interfaces. It is the project's
# own conhost_proxy target and reads the same COREHOST_CLSID_PROXY value, so the
# manifest CLSID and the DLL cannot drift apart.
file(COPY_FILE "${PROXY_DLL}" "${STAGE_DIR}/OpenConsoleProxy.dll")

set(priconfig_path "${SOURCE_DIR}/msix/priconfig.xml")
message(STATUS "Generating resources.pri")
execute_process(
    COMMAND makepri new /pr "${STAGE_DIR}" /cf "${priconfig_path}"
            /of "${STAGE_DIR}/resources.pri" /in "${STAGE_DIR}/AppxManifest.xml" /o
    RESULT_VARIABLE makepri_result
    OUTPUT_VARIABLE makepri_output
    ERROR_VARIABLE makepri_error
)
if(NOT makepri_result EQUAL 0)
    message(FATAL_ERROR "makepri new failed (${makepri_result})\n${makepri_output}\n${makepri_error}")
endif()

get_filename_component(output_directory "${OUTPUT_FILE}" DIRECTORY)
file(MAKE_DIRECTORY "${output_directory}")

message(STATUS "Packing MSIX")
execute_process(
    COMMAND makeappx pack /d "${STAGE_DIR}" /p "${OUTPUT_FILE}" /o
    RESULT_VARIABLE pack_result
    OUTPUT_VARIABLE pack_output
    ERROR_VARIABLE pack_error
)
if(NOT pack_result EQUAL 0)
    message(FATAL_ERROR "makeappx failed (${pack_result})\n${pack_output}\n${pack_error}")
endif()
message(STATUS "Created ${OUTPUT_FILE}")
