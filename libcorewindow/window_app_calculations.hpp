#pragma once

#include "common/utility/log.hpp"
#include "libconfig/config.hpp"
#include "libcoreui/cell_grid_layout.hpp"
#include "libinterop/cell_geometry.hpp"
#include "libinterop/dpi.hpp"
#include "libscrollbar/scrollbar.hpp"
#include "libuitext/text_engine.hpp"
#include "real_window_source.hpp"
#include "utility/numeric.hpp"
#include "utility/raw_buffer.hpp"

#include <Windows.h>
#include <dwmapi.h>
#include <winrt/WindowsUdk.UI.Themes.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace corehost::window
{
struct window_dip_point
{
    interop::dip x{};
    interop::dip y{};
};

namespace window_app_calculations
{
[[nodiscard]] inline window_dip_point mouse_position_dip(const window_input_event &event, UINT dpi) noexcept
{
    return {interop::pixels_to_dip(static_cast<float>(event.mouse_x), dpi),
            interop::pixels_to_dip(static_cast<float>(event.mouse_y), dpi)};
}

[[nodiscard]] inline SIZE initial_window_size(const uitext::cell_metrics &metrics, short columns, short rows,
                                              UINT dpi) noexcept
{
    const auto client_width = static_cast<float>(columns) * metrics.advance + scrollbar::default_width;
    const auto client_height = static_cast<float>(rows) * (metrics.ascent + metrics.descent + metrics.line_gap);
    const auto scale = interop::dpi_scale(dpi);
    RECT frame{0, 0, static_cast<LONG>(std::ceil(client_width * scale)),
               static_cast<LONG>(std::ceil(client_height * scale))};
    (void)::AdjustWindowRectExForDpi(&frame, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_NOREDIRECTIONBITMAP, dpi);
    return SIZE{frame.right - frame.left, frame.bottom - frame.top};
}

[[nodiscard]] inline std::optional<SIZE> minimum_track_size(RECT client, interop::column_count columns,
                                                            interop::row_count rows, DWORD style, DWORD ex_style,
                                                            UINT dpi, int minimum_columns, int minimum_rows) noexcept
{
    const auto client_width = client.right - client.left;
    const auto client_height = client.bottom - client.top;
    if (columns < 2 || rows < 2 || client_width <= 0 || client_height <= 0)
    {
        return std::nullopt;
    }
    const auto cell_width = static_cast<double>(client_width) / static_cast<double>(columns);
    const auto cell_height = static_cast<double>(client_height) / static_cast<double>(rows);
    const auto minimum_client_width = static_cast<int>(std::ceil(static_cast<float>(minimum_columns) * cell_width));
    const auto minimum_client_height = static_cast<int>(std::ceil(static_cast<float>(minimum_rows) * cell_height));
    RECT frame{0, 0, minimum_client_width, minimum_client_height};
    (void)::AdjustWindowRectExForDpi(&frame, style, FALSE, ex_style, dpi);
    return SIZE{frame.right - frame.left, frame.bottom - frame.top};
}

[[nodiscard]] inline std::optional<SIZE> minimum_window_size(HWND window, interop::cell_extent grid, UINT dpi,
                                                             int minimum_columns, int minimum_rows) noexcept
{
    RECT client{};
    if (::GetClientRect(window, &client) == FALSE)
    {
        return std::nullopt;
    }
    const auto style = ::GetWindowLongPtrW(window, GWL_STYLE);
    const auto ex_style = ::GetWindowLongPtrW(window, GWL_EXSTYLE);
    return minimum_track_size(client, grid.columns, grid.rows, static_cast<DWORD>(style), static_cast<DWORD>(ex_style),
                              dpi, minimum_columns, minimum_rows);
}

[[nodiscard]] inline interop::cell_position cell_at_mouse(window_dip_point mouse, const cell_grid_layout &layout,
                                                          interop::column_count columns,
                                                          interop::row_count rows) noexcept
{
    assert(columns != 0 && rows != 0);
    const auto cell = layout.cell_at(std::max(0.0f, mouse.x), std::max(0.0f, mouse.y));
    return {std::min<std::int32_t>(static_cast<std::int32_t>(columns) - 1, cell.x),
            std::min<std::int32_t>(static_cast<std::int32_t>(rows) - 1, cell.y)};
}

[[nodiscard]] inline bool resolved_dark(const config::corehost_config &config,
                                        winrt::WindowsUdk::UI::Themes::VisualTheme app_theme) noexcept
{
    return config.color.mode == config::theme_mode::auto_mode
               ? app_theme == winrt::WindowsUdk::UI::Themes::VisualTheme::Dark
               : config.color.mode == config::theme_mode::dark;
}

[[nodiscard]] inline int surface_scope_rank(config::surface_scope value) noexcept
{
    switch (value)
    {
    case config::surface_scope::content:
        return 0;
    case config::surface_scope::title:
        return 1;
    case config::surface_scope::all:
        return 2;
    }
    return 2;
}

// 窗口范围取两者中更受限的一个：范围越小越可见。
[[nodiscard]] inline config::surface_scope transparency_scope(const config::corehost_config &config) noexcept
{
    const auto a = config.window_behavior.backdrop_scope;
    const auto b = config.background.scope;
    return surface_scope_rank(a) <= surface_scope_rank(b) ? a : b;
}

[[nodiscard]] inline bool window_content_transparent(bool backdrop_applied,
                                                     const config::corehost_config &config) noexcept
{
    return backdrop_applied && transparency_scope(config) != config::surface_scope::title;
}

// DWMWA_SYSTEMBACKDROP_TYPE 的取值；none 返回 0 表示不设置。
[[nodiscard]] inline int backdrop_type(const config::corehost_config &config) noexcept
{
    switch (config.window_behavior.backdrop)
    {
    case config::backdrop_mode::none:
        return 0;
    case config::backdrop_mode::mica:
        return 2; // DWMSBT_MAINWINDOW
    case config::backdrop_mode::mica_alt:
        return 4; // DWMSBT_TABBEDWINDOW
    case config::backdrop_mode::acrylic:
        return 3; // DWMSBT_TRANSIENTWINDOW
    }
    return 0;
}

inline bool apply_backdrop(HWND hwnd, const config::corehost_config &config) noexcept
{
    const int type = backdrop_type(config);
    if (type == 0)
    {
        return false;
    }
    const auto result = ::DwmSetWindowAttribute(hwnd, 38, &type, sizeof(type));
    LOG2("window backdrop mode=%d hr=%08x", type, static_cast<unsigned>(result));
    return SUCCEEDED(result);
}

inline void apply_window_frame(HWND hwnd, const config::corehost_config &config) noexcept
{
    if (config.window_behavior.shadow)
    {
        return;
    }
    const int policy = 1;                                            // DWMNCRP_DISABLED
    (void)::DwmSetWindowAttribute(hwnd, 2, &policy, sizeof(policy)); // DWMWA_NCRENDERING_POLICY
}

inline void apply_window_opacity(HWND hwnd, const config::corehost_config &config) noexcept
{
    const auto opacity = config.window_behavior.opacity;
    const auto scope = config.window_behavior.opacity_scope;
    // 窗口创建时已带 WS_EX_LAYERED（基于 window.opacity，见 real_window_source）。
    const bool layered = (::GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_LAYERED) != 0;
    if (scope != config::surface_scope::all)
    {
        // 系统没有“只对标题栏/只对内容区”的窗口透明度属性；保持整窗
        // 不透明，避免把标题栏一起淡化。
        if (layered)
        {
            (void)::SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
        }
        LOG2("window opacity scope=%d not applied", static_cast<int>(scope));
        return;
    }
    if (!layered)
    {
        LOG2("window opacity disabled (255)");
        return;
    }
    const auto result = ::SetLayeredWindowAttributes(hwnd, 0, opacity, LWA_ALPHA);
    LOG2("window opacity=%u layered=%d error=%u", static_cast<unsigned>(opacity), result ? 1 : 0, ::GetLastError());
}

[[nodiscard]] inline bool apply_window_appearance(HWND hwnd, bool dark, const config::corehost_config &config) noexcept
{
    BOOL dark_flag = dark ? TRUE : FALSE;
    (void)::DwmSetWindowAttribute(hwnd, 20, &dark_flag, sizeof(dark_flag));
    const bool backdrop_applied = apply_backdrop(hwnd, config);
    apply_window_frame(hwnd, config);
    apply_window_opacity(hwnd, config);
    return backdrop_applied;
}

[[nodiscard]] inline utility::raw_u16string vt_key_with_parameters(int code, char16_t final, bool tilde, int modifiers)
{
    utility::raw_u16string text;
    text.push_back(u'\x1b');
    text.push_back(u'[');
    utility::append_integer(text, code);
    if (modifiers != 1)
    {
        text.push_back(u';');
        utility::append_integer(text, modifiers);
    }
    text.push_back(final);
    if (tilde)
    {
        text.push_back(u'~');
    }
    return text;
}

[[nodiscard]] inline utility::raw_u16string vt_cursor_key(char16_t final, int modifiers)
{
    if (modifiers == 1)
    {
        return utility::raw_u16string{u'\x1b', u'[', final};
    }
    return vt_key_with_parameters(1, final, false, modifiers);
}

[[nodiscard]] inline utility::raw_u16string vt_key_sequence(std::uint16_t key, char16_t character, bool control,
                                                            bool shift, bool alt)
{
    if (alt && !control)
    {
        if (character >= u' ' && character <= u'~')
        {
            return utility::raw_u16string{u'\x1b', character};
        }
        if (key >= u'A' && key <= u'Z')
        {
            return utility::raw_u16string{u'\x1b', static_cast<char16_t>(shift ? key : key - u'A' + u'a')};
        }
    }
    const auto modifiers = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (control ? 4 : 0);

    switch (key)
    {
    case VK_UP:
        return vt_cursor_key(u'A', modifiers);
    case VK_DOWN:
        return vt_cursor_key(u'B', modifiers);
    case VK_RIGHT:
        return vt_cursor_key(u'C', modifiers);
    case VK_LEFT:
        return vt_cursor_key(u'D', modifiers);
    case VK_HOME:
        return vt_cursor_key(u'H', modifiers);
    case VK_END:
        return vt_cursor_key(u'F', modifiers);
    case VK_INSERT:
        return vt_key_with_parameters(2, u'~', false, modifiers);
    case VK_DELETE:
        return vt_key_with_parameters(3, u'~', false, modifiers);
    case VK_PRIOR:
        return vt_key_with_parameters(5, u'~', false, modifiers);
    case VK_NEXT:
        return vt_key_with_parameters(6, u'~', false, modifiers);
    case VK_F1:
        return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'P'}
                              : vt_key_with_parameters(1, u'P', false, modifiers);
    case VK_F2:
        return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'Q'}
                              : vt_key_with_parameters(1, u'Q', false, modifiers);
    case VK_F3:
        return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'R'}
                              : vt_key_with_parameters(1, u'R', false, modifiers);
    case VK_F4:
        return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'S'}
                              : vt_key_with_parameters(1, u'S', false, modifiers);
    case VK_F5:
        return vt_key_with_parameters(15, u'~', false, modifiers);
    case VK_F6:
        return vt_key_with_parameters(17, u'~', false, modifiers);
    case VK_F7:
        return vt_key_with_parameters(18, u'~', false, modifiers);
    case VK_F8:
        return vt_key_with_parameters(19, u'~', false, modifiers);
    case VK_F9:
        return vt_key_with_parameters(20, u'~', false, modifiers);
    case VK_F10:
        return vt_key_with_parameters(21, u'~', false, modifiers);
    case VK_F11:
        return vt_key_with_parameters(23, u'~', false, modifiers);
    case VK_F12:
        return vt_key_with_parameters(24, u'~', false, modifiers);
    default:
        return {};
    }
}

[[nodiscard]] inline utility::raw_u16string vt_mouse_sequence(int x, int y, std::uint32_t buttons, bool moved,
                                                              bool wheel_event, int wheel_delta, bool shift, bool alt,
                                                              bool control)
{
    int code = 3;
    bool release = false;
    if (wheel_event)
    {
        code = wheel_delta > 0 ? 64 : 65;
    }
    else if (moved)
    {
        code = 32;
        if ((buttons & 0x0001u) != 0)
            code += 0;
        else if ((buttons & 0x0004u) != 0)
            code += 1;
        else if ((buttons & 0x0002u) != 0)
            code += 2;
        else
            code += 3;
    }
    else if ((buttons & 0x0001u) != 0)
    {
        code = 0;
    }
    else if ((buttons & 0x0004u) != 0)
    {
        code = 1;
    }
    else if ((buttons & 0x0002u) != 0)
    {
        code = 2;
    }
    else
    {
        release = true;
    }
    if (shift)
        code += 4;
    if (alt)
        code += 8;
    if (control)
        code += 16;

    utility::raw_u16string sequence;
    sequence.push_back(u'\x1b');
    sequence.push_back(u'[');
    sequence.push_back(u'<');
    utility::append_integer(sequence, code);
    sequence.push_back(u';');
    utility::append_integer(sequence, x + 1);
    sequence.push_back(u';');
    utility::append_integer(sequence, y + 1);
    sequence.push_back(release ? u'm' : u'M');
    return sequence;
}

inline void append_exit_code_hex(std::u16string &out, DWORD exit_code)
{
    out.append(u"0x");
    const auto digits_begin = out.size();
    utility::append_integer(out, exit_code, 16);
    const auto digits = out.size() - digits_begin;
    assert(digits <= 8);
    out.insert(digits_begin, 8 - digits, u'0');
    for (auto index = digits_begin; index < out.size(); ++index)
    {
        auto &ch = out[index];
        if (ch >= u'a' && ch <= u'f')
        {
            ch = static_cast<char16_t>(ch - u'a' + u'A');
        }
    }
}

inline void append_command_line(std::u16string &out, std::u16string_view command_line)
{
    if (command_line.empty())
    {
        out.append(u"<unknown>");
        return;
    }
    for (const auto ch : command_line)
    {
        out.push_back(ch == u'\r' || ch == u'\n' ? u' ' : ch);
    }
}

[[nodiscard]] inline std::u16string client_exit_notice_title(std::u16string_view title, DWORD exit_code,
                                                             DWORD unavailable_exit_code)
{
    std::u16string line{title};
    line.append(u" (client exited: ");
    if (exit_code != unavailable_exit_code)
    {
        append_exit_code_hex(line, exit_code);
    }
    else
    {
        line.append(u"unavailable");
    }
    line.push_back(u')');
    return line;
}
} // namespace window_app_calculations
} // namespace corehost::window
