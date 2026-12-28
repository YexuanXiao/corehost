#pragma once

#include <Windows.h>
#include <unknwn.h>

#include "libinterop/window_geometry.hpp"
#include "utility/raw_buffer.hpp"

#include <winrt/base.h>
#include "winrt/WindowsUdk.UI.Themes.h"

#include <cstddef>
#include <cstdint>

namespace corehost::window
{

struct window_input_event
{
    enum class kind : std::uint8_t
    {
        text,
        key,
        composition,
        commit,
        mouse,
        resize,
        minimize,
        dpi,
        focus,
        timer,
        theme,
        close,
    };

    enum class mouse_button : std::uint8_t
    {
        left,
        right,
        middle,
    };

    utility::raw_u16buffer text;
    interop::window_extent size{};
    std::uint32_t dpi{};
    interop::window_offset mouse_x{};
    interop::window_offset mouse_y{};
    interop::window_offset wheel_delta{};
    bool focused : 1 {};
    bool button_down : 1 {};
    bool moved : 1 {};
    bool control : 1 {};
    bool shift : 1 {};
    bool alt : 1 {};
    bool wheel_horizontal : 1 {};
    bool key_down : 1 {true};
    bool key_repeat : 1 {};
    winrt::WindowsUdk::UI::Themes::VisualTheme visual_theme{};
    char16_t character{};
    std::uint16_t virtual_key{};
    std::uint16_t scan_code{};
    std::uint16_t repeat_count{1};
    kind type{};
    mouse_button button{};
};

// 断言字段顺序与紧凑性，而不是写死字节数：text 缓冲的大小取决于标准库配置
// （Release 24 字节、Debug/ASan 32 字节），写死会在 Debug 构建里失败。
static_assert(offsetof(window_input_event, text) == 0);
static_assert(offsetof(window_input_event, size) == sizeof(utility::raw_u16buffer));
static_assert(sizeof(window_input_event) <= sizeof(utility::raw_u16buffer) + 24 + alignof(window_input_event));

} // namespace corehost::window
