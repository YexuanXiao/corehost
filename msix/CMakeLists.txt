add_library(shell_ext SHARED
    ShellExtension/dllmain.cpp
    ShellExtension/CoreHostShellExt.def
)

target_link_libraries(shell_ext PRIVATE
    common
    shell32
    shlwapi
    ole32
    windowsapp
)

# Shell 扩展自己实现的 IExplorerCommand CLSID，与清单里的 Verb 同源；
# 值见顶层 CMakeLists.txt 的 COREHOST_CLSID_SHELL_COMMAND。
target_compile_definitions(shell_ext PRIVATE
    "COREHOST_CLSID_SHELL_COMMAND_STR=\"${COREHOST_CLSID_SHELL_COMMAND}\""
)

set_target_properties(shell_ext PROPERTIES
    OUTPUT_NAME CoreHostShellExt
    PREFIX ""
    SUFFIX ".dll"
)

set(COREHOST_MSIX_IDENTITY_NAME "CoreHost.CoreHost" CACHE STRING "MSIX Identity Name")
set(COREHOST_MSIX_PUBLISHER "CN=CoreHost" CACHE STRING
    "MSIX Identity Publisher; must match the signing certificate subject")
set(COREHOST_MSIX_IDENTITY_VERSION
    "${COREHOST_VERSION_MAJOR}.${COREHOST_VERSION_MINOR}.${COREHOST_VERSION_PATCH}.${COREHOST_VERSION_BUILD}")

if(COREHOST_TARGET_ARCH STREQUAL "x86_64")
    set(COREHOST_MSIX_PROCESSOR_ARCHITECTURE "x64")
elseif(COREHOST_TARGET_ARCH STREQUAL "aarch64")
    set(COREHOST_MSIX_PROCESSOR_ARCHITECTURE "arm64")
else()
    message(FATAL_ERROR "Unsupported MSIX architecture: ${COREHOST_TARGET_ARCH}")
endif()

set(COREHOST_MSIX_PACKAGE_PATH "${CMAKE_BINARY_DIR}/$<CONFIG>/msix/CoreHost.msix" CACHE FILEPATH
    "Output path for the packaged CoreHost MSIX")
set(COREHOST_MSIX_STAGE "${CMAKE_BINARY_DIR}/$<CONFIG>/msix/stage")

find_program(MAKEAPPX_EXECUTABLE NAMES makeappx.exe makeappx REQUIRED)

add_custom_target(msix
    COMMAND "${CMAKE_COMMAND}"
            "-DSOURCE_DIR=${CMAKE_SOURCE_DIR}"
            "-DSTAGE_DIR=${COREHOST_MSIX_STAGE}"
            "-DOUTPUT_FILE=${COREHOST_MSIX_PACKAGE_PATH}"
            "-DIDENTITY_NAME=${COREHOST_MSIX_IDENTITY_NAME}"
            "-DPUBLISHER=${COREHOST_MSIX_PUBLISHER}"
            "-DIDENTITY_VERSION=${COREHOST_MSIX_IDENTITY_VERSION}"
            "-DPROCESSOR_ARCHITECTURE=${COREHOST_MSIX_PROCESSOR_ARCHITECTURE}"
            "-DCOREHOST_CLSID_CONSOLE=${COREHOST_CLSID_CONSOLE}"
            "-DCOREHOST_CLSID_PROXY=${COREHOST_CLSID_PROXY}"
            "-DCOREHOST_CLSID_SHELL_COMMAND=${COREHOST_CLSID_SHELL_COMMAND}"
            "-DCOREHOSTW_EXE=$<TARGET_FILE:corehostw>"
            "-DSHELL_EXT_DLL=$<TARGET_FILE:shell_ext>"
            "-DOPENCONSOLE_PROXY_DLL=$<TARGET_FILE:conhost_proxy>"
            "-DMAKEAPPX_EXECUTABLE=${MAKEAPPX_EXECUTABLE}"
            -P "${CMAKE_SOURCE_DIR}/msix/Package.cmake"
    DEPENDS corehostw shell_ext conhost_proxy
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    COMMENT "Packaging CoreHost.msix"
    BYPRODUCTS "${COREHOST_MSIX_PACKAGE_PATH}"
    VERBATIM
    USES_TERMINAL
)
