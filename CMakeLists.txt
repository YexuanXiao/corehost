cmake_minimum_required(VERSION 4.3)

project(CoreHost)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED True)
set(CMAKE_CXX_EXTENSIONS OFF)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CoreHostCompiler)
include(CoreHostTargetArch)
normzalied_target_arch(COREHOST_TARGET_ARCH)

if(COREHOST_TARGET_ARCH STREQUAL "x86_64")
    set(CONHOST_PROXY_ARCH_DIR "x64")
elseif(COREHOST_TARGET_ARCH STREQUAL "aarch64")
    set(CONHOST_PROXY_ARCH_DIR "arm64")
else()
    message(FATAL_ERROR "Unsupported architecture: ${COREHOST_TARGET_ARCH}")
endif()

corehost_configure_compiler()

option(BUILD_TESTS "Build test targets" ON)

add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)

option(COREHOST_DISABLE_LOG "Disable CoreHost logging" ON)
add_compile_definitions($<$<BOOL:${COREHOST_DISABLE_LOG}>:COREHOST_DISABLE_LOG>)

set(COREHOST_LOG_LEVEL "1" CACHE STRING "CoreHost log level by frequency: 1=low, 2=medium, 3=high")
add_compile_definitions(COREHOST_LOG_LEVEL=${COREHOST_LOG_LEVEL})

option(COREHOST_PERF_DIAG "Enable aggregated CoreHost performance diagnostics" OFF)
add_compile_definitions($<$<BOOL:${COREHOST_PERF_DIAG}>:COREHOST_PERF_DIAG>)

option(COREHOST_ANSI_OPT "Enable table-driven ANSI code page fast paths" OFF)
add_compile_definitions($<$<BOOL:${COREHOST_ANSI_OPT}>:COREHOST_ANSI_OPT>)

option(COREHOST_DEFAULT_UTF8 "Make UTF-8 the default console code page and make UTF-8 as corehost's active code page" ON)
option(COREHOST_RUN_AS_UTF8 "Make UTF-8 as corehost's active code page" ON)

# COREHOST_VERSION 决定 corehost/version.h 中的宏，version.h 又决定
# corehost.rc 的资源版本。格式为点分隔的数字（如 1.2.3.4）；不足四段
# 时缺失段按 0 处理。
set(COREHOST_VERSION "0.0.0.0" CACHE STRING "CoreHost version (dot-separated numbers, e.g. 1.2.3.4)")

string(REPLACE "." ";" _version_parts "${COREHOST_VERSION}")
list(APPEND _version_parts 0 0 0 0)          # 补足 4 段
list(SUBLIST _version_parts 0 4 _version_parts) # 截取前 4 段
list(GET _version_parts 0 COREHOST_VERSION_MAJOR)
list(GET _version_parts 1 COREHOST_VERSION_MINOR)
list(GET _version_parts 2 COREHOST_VERSION_PATCH)
list(GET _version_parts 3 COREHOST_VERSION_BUILD)
unset(_version_parts)

# ── 本项目自己的 COM CLSID ────────────────────────────────────────────────
# 唯一来源：C++ 常量（common/com/clsid.hpp、chconfig/default_registration.hpp、shell
# 扩展）、proxy/stub 的 PROXY_CLSID_IS 与 MSIX 清单都从这三个值展开，避免同一
# CLSID 在多处以手写字面量出现。
set(COREHOST_CLSID_CONSOLE "47A3A1A0-2D3C-4F5E-8B1A-9C3D4E5F6A7B")
set(COREHOST_CLSID_PROXY "C0E0A1B2-5D6E-4F7A-9321-8B4C2F6D51E7")
set(COREHOST_CLSID_SHELL_COMMAND "2E957831-B4D2-4B78-99D5-66A77C9DA5BE")
# GUID 的 C 结构初始化形式，供 constexpr CLSID 常量与 PROXY_CLSID_IS 使用。
set(COREHOST_CLSID_CONSOLE_IS "0x47A3A1A0,0x2D3C,0x4F5E,{0x8B,0x1A,0x9C,0x3D,0x4E,0x5F,0x6A,0x7B}")
set(COREHOST_CLSID_PROXY_IS "0xC0E0A1B2,0x5D6E,0x4F7A,{0x93,0x21,0x8B,0x4C,0x2F,0x6D,0x51,0xE7}")

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/$<CONFIG>)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY  ${CMAKE_BINARY_DIR}/$<CONFIG>)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY  ${CMAKE_BINARY_DIR}/$<CONFIG>)

include(Maintenance)

# Project-local cross-directory includes are written with their source-tree
# prefix (for example "libconfig/config.hpp"), never as an ambiguous basename.
include_directories(${CMAKE_SOURCE_DIR})

add_subdirectory(third_parties/libunicode)
add_subdirectory(proxy)
add_subdirectory(common)
add_subdirectory(libinterop)
add_subdirectory(libcoreio)
add_subdirectory(libvtparser)
add_subdirectory(libscreen)
add_subdirectory(libscreen/bench)
add_subdirectory(libconfig)
add_subdirectory(libconsolestate)
add_subdirectory(libuisixel)
add_subdirectory(libvtstate)
add_subdirectory(libconsole)
add_subdirectory(libconsolehost)
add_subdirectory(libpseudowindow)
add_subdirectory(libd3d12ui)
add_subdirectory(libcoreui)
add_subdirectory(libime)
add_subdirectory(libscrollbar)
add_subdirectory(libcorewindow)
add_subdirectory(libuitext)
add_subdirectory(libcorepty)
add_subdirectory(corehost)
add_subdirectory(chconfig)
add_subdirectory(msix)
add_subdirectory(libconpty)
add_subdirectory(bench)

if(BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()
