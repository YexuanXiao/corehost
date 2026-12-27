# WindowsUdk.UI.Themes projection（真窗口自动主题）。
# 系统只在 UndockedDevKit 包里提供 windowsudk.winmd；这里用 IDL 重新声明本功能
# 用到的部分（SystemVisualTheme / AppVisualTheme 的 Current/Changed），再由
# midlrt 生成 winmd、cppwinrt 生成投影头。工具与元数据直接取自 VS 开发环境的
# Windows SDK 变量，不再做路径探测。
set(udk_theme_dir "${CMAKE_CURRENT_BINARY_DIR}/windowsudk_theme")
set(udk_theme_idl "${CMAKE_CURRENT_SOURCE_DIR}/themes/windowsudk.ui.themes.idl")
file(TO_NATIVE_PATH "${udk_theme_dir}" udk_theme_dir_native)
file(TO_NATIVE_PATH "${udk_theme_idl}" udk_theme_idl_native)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${udk_theme_idl}")

set(udk_theme_header "${udk_theme_dir}/winrt/WindowsUdk.UI.Themes.h")
set(udk_theme_head "${udk_theme_dir_native}\\themes.h")
set(udk_theme_winmd "${udk_theme_dir_native}\\windowsudk.ui.themes.winmd")

set(udk_union_metadata "$ENV{WindowsSdkDir}UnionMetadata/$ENV{WindowsSDKVersion}")
string(REGEX REPLACE "[/\\\\]+$" "" udk_union_metadata "${udk_union_metadata}")
file(TO_NATIVE_PATH "${udk_union_metadata}" udk_union_metadata_native)

# 配置阶段直接生成：生成头会被 real_window_source.hpp 直接包含，而 CMake 的
# 自定义命令只能通过 target_sources/add_dependencies 逐个目标挂依赖，无法沿
# INTERFACE 头自动传播（新 build 目录实测会先编译再生成）。在 configure 阶段
# 生成一次，保证任何目标开始编译前头文件已存在。
execute_process(COMMAND "${CMAKE_COMMAND}" -E make_directory "${udk_theme_dir}")
execute_process(
    COMMAND "$ENV{WindowsSdkVerBinPath}x64/midlrt.exe" /winrt /nologo /nomidl /h "${udk_theme_head}"
            /winmd "${udk_theme_winmd}" /metadata_dir "${udk_union_metadata_native}" "${udk_theme_idl_native}"
    RESULT_VARIABLE udk_midl_result
    OUTPUT_VARIABLE udk_midl_output
    ERROR_VARIABLE udk_midl_error
)
if(NOT udk_midl_result EQUAL 0)
    message(FATAL_ERROR "midlrt failed (${udk_midl_result}): ${udk_midl_output}${udk_midl_error}")
endif()
execute_process(
    COMMAND "$ENV{WindowsSdkVerBinPath}x64/cppwinrt.exe" -input "${udk_theme_winmd}" -reference sdk
            -output "${udk_theme_dir_native}"
    RESULT_VARIABLE udk_cppwinrt_result
    OUTPUT_VARIABLE udk_cppwinrt_output
    ERROR_VARIABLE udk_cppwinrt_error
)
if(NOT udk_cppwinrt_result EQUAL 0)
    message(FATAL_ERROR "cppwinrt failed (${udk_cppwinrt_result}): ${udk_cppwinrt_output}${udk_cppwinrt_error}")
endif()

add_library(libcorewindow INTERFACE)

target_include_directories(libcorewindow INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_SOURCE_DIR}/common
    "${udk_theme_dir}"
)


target_link_libraries(libcorewindow INTERFACE
    libconfig
    libconsolehost
    libcoreio
    libcoreui
    libd3d12ui
    libinterop
    libscreen
    libuitext
    libscrollbar
    libime
    unicode::unicode
    common
    user32
    dwmapi
    shell32
    ole32
    oleaut32
    uiautomationcore
    windowsapp
)
