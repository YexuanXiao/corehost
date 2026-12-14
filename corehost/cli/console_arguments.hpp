#pragma once

#include "win32/command_line.hpp"
#include "win32/string.hpp"
#include "libconfig/text_measurement.hpp"
#include "utility/numeric.hpp"

#include <cstdint>
#include <limits>
#include <string>
#include <algorithm>

namespace corehost::cli
{

enum class parse_error : int
{
    invalid_handle_value = 1,
    duplicate_condrv_handle,
    duplicate_server_handle,
    missing_server_value,
    duplicate_signal_handle,
    missing_signal_value,
    missing_working_directory_value,
    missing_width_value,
    invalid_size_value,
    missing_height_value,
    missing_feature_value,
    unsupported_feature_value,
    invalid_text_measurement_value,
    missing_text_measurement_value,
};

inline constexpr std::u16string_view vt_mode_arg = u"--vtmode";
inline constexpr std::u16string_view headless_arg = u"--headless";
inline constexpr std::u16string_view server_handle_arg = u"--server";
inline constexpr std::u16string_view signal_handle_arg = u"--signal";
inline constexpr std::u16string_view working_directory_arg = u"--workingDirectory";
inline constexpr std::u16string_view handle_prefix = u"0x";
inline constexpr std::u16string_view client_commandline_arg = u"--";
inline constexpr std::u16string_view force_v1_arg = u"-ForceV1";
inline constexpr std::u16string_view force_no_handoff_arg = u"-ForceNoHandoff";
inline constexpr std::u16string_view filepath_leader_prefix = u"\\??\\";
inline constexpr std::u16string_view width_arg = u"--width";
inline constexpr std::u16string_view height_arg = u"--height";
inline constexpr std::u16string_view inherit_cursor_arg = u"--inheritcursor";
inline constexpr std::u16string_view feature_arg = u"--feature";
inline constexpr std::u16string_view feature_pty_arg = u"pty";
inline constexpr std::u16string_view com_server_arg = u"-Embedding";
inline constexpr std::u16string_view window_arg = u"--window";
inline constexpr std::u16string_view register_arg = u"--register";
inline constexpr std::u16string_view unregister_arg = u"--unregister";
inline constexpr std::u16string_view ambiguous_is_wide_arg = u"--ambiguousIsWide";
inline constexpr std::u16string_view text_measurement_arg = u"--textMeasurement";
inline constexpr std::u16string_view text_graphemes = u"graphemes";
inline constexpr std::u16string_view text_wcswidth = u"wcswidth";
inline constexpr std::u16string_view text_console = u"console";

class console_arguments
{
  public:
    console_arguments() noexcept = default;

    explicit console_arguments(win32::u16cstring_view command_line) : _original_command_line(command_line)
    {
        win32::command_line_view parser(command_line);

        // 丢弃第一个参数，即模块名
        parser.next();

        while (!parser.done())
        {
            // 保存当前剩余原始命令行，用于客户命令
            const std::u16string_view remaining = parser.remain();
            const std::u16string_view token = parser.next(); // 解析当前 token

            // 传统句柄值，该值由ConDrv设置
            if (token.starts_with(handle_prefix))
            {
                if (_condrv_handle != 0)
                    throw parse_error::duplicate_condrv_handle;
                _condrv_handle = parse_handle_value(token.substr(2));
                continue;
            }

            // ConPty
            if (token == server_handle_arg)
            {
                if (_server_handle != 0)
                    throw parse_error::duplicate_server_handle;

                std::u16string_view value;
                if (parser.done())
                    throw parse_error::missing_server_value;
                value = parser.next();
                if (!value.starts_with(handle_prefix))
                    throw parse_error::invalid_handle_value;
                _server_handle = parse_handle_value(value.substr(2));
                continue;
            }

            if (token == signal_handle_arg)
            {
                if (_signal_handle != 0)
                    throw parse_error::duplicate_signal_handle;
                if (parser.done())
                    throw parse_error::missing_signal_value;
                auto sigval = parser.next();
                if (!sigval.starts_with(handle_prefix))
                    throw parse_error::invalid_handle_value;
                _signal_handle = parse_handle_value(sigval.substr(2));
                continue;
            }

            if (token == working_directory_arg)
            {
                if (parser.done())
                    throw parse_error::missing_working_directory_value;
                _working_directory = parser.next();
                continue;
            }

            if (token == force_v1_arg)
            {
                _force_v1 = true;
                continue;
            }
            if (token == force_no_handoff_arg)
            {
                _force_no_handoff = true;
                continue;
            }
            if (token == com_server_arg)
            {
                _run_as_com_server = true;
                continue;
            }
            if (token == window_arg)
            {
                _window = true;
                continue;
            }
            if (token == register_arg)
            {
                _register = true;
                continue;
            }
            if (token == unregister_arg)
            {
                _unregister = true;
                continue;
            }
            if (token.starts_with(filepath_leader_prefix))
            {
                continue;
            }

            if (token == width_arg)
            {
                if (parser.done())
                    throw parse_error::missing_width_value;
                _width = parse_size_value(parser.next());
                continue;
            }
            if (token == height_arg)
            {
                if (parser.done())
                    throw parse_error::missing_height_value;
                _height = parse_size_value(parser.next());
                continue;
            }

            if (token == feature_arg)
            {
                if (parser.done())
                    throw parse_error::missing_feature_value;
                if (parser.next() != feature_pty_arg)
                    throw parse_error::unsupported_feature_value;
                continue;
            }

            if (token == headless_arg)
            {
                _headless = true;
                continue;
            }
            if (token == vt_mode_arg)
            {
                _vt_mode = true;
                continue;
            }
            if (token == inherit_cursor_arg)
            {
                _inherit_cursor = true;
                continue;
            }
            if (token == ambiguous_is_wide_arg)
            {
                _ambiguous_is_wide = true;
                continue;
            }

            // 只允许以下三个值：
            //   "graphemes" Unicode 字簇（grapheme cluster）测量宽度
            //   "wcswidth" wcswidth 规则测量宽度
            //   "console" 传统 conhost 规则测量宽度
            if (token == text_measurement_arg)
            {
                using enum corehost::config::text_measurement;
                if (parser.done())
                    throw parse_error::missing_text_measurement_value;
                const auto value = parser.next();
                if (value == text_graphemes)
                    _text_measurement = graphemes;
                else if (value == text_wcswidth)
                    _text_measurement = wcswidth;
                else if (value == text_console)
                    _text_measurement = console;
                else
                    throw parse_error::invalid_text_measurement_value;
                continue;
            }

            // ---- 显式客户端命令行分隔符------------------------------------
            if (token == client_commandline_arg)
            {
                // 跳过 "--"
                const auto remainder = parser.remain();
                if (remainder.empty())
                {
                    _client_command_line = {};
                }
                else
                {
                    _client_command_line = win32::u16cstring_view{remainder.data(), remainder.size()};
                }
                return;
            }

            // ---- 未知 token -> 隐式客户端负载-------------------------------
            if (remaining.empty())
            {
                _client_command_line = {};
            }
            else
            {
                _client_command_line = win32::u16cstring_view{remaining.data(), remaining.size()};
            }
            return;
        }
    }

    // --- 查询接口 -------------------------------------------------------
    [[nodiscard]] bool is_headless() const noexcept
    {
        return _headless;
    }
    [[nodiscard]] std::uintptr_t server_handle() const noexcept
    {
        return _server_handle;
    }
    [[nodiscard]] std::uintptr_t condrv_handle() const noexcept
    {
        return _condrv_handle;
    }
    [[nodiscard]] bool com_server() const noexcept
    {
        return _run_as_com_server;
    }
    [[nodiscard]] bool window() const noexcept
    {
        return _window;
    }
    [[nodiscard]] bool register_default() const noexcept
    {
        return _register;
    }
    [[nodiscard]] bool unregister_default() const noexcept
    {
        return _unregister;
    }
    [[nodiscard]] std::uintptr_t signal_handle() const noexcept
    {
        return _signal_handle;
    }
    [[nodiscard]] win32::u16cstring_view client_command_line() const noexcept
    {
        return _client_command_line;
    }
    [[nodiscard]] win32::u16cstring_view working_directory() const noexcept
    {
        return win32::u16cstring_view{_working_directory.data(), _working_directory.size()};
    }
    [[nodiscard]] const std::u16string_view original_command_line() const noexcept
    {
        return _original_command_line;
    }
    [[nodiscard]] corehost::config::text_measurement text_measurement() const noexcept
    {
        return _text_measurement;
    }
    [[nodiscard]] bool vt_mode() const noexcept
    {
        return _vt_mode;
    }
    [[nodiscard]] bool force_v1() const noexcept
    {
        return _force_v1;
    }
    [[nodiscard]] bool force_no_handoff() const noexcept
    {
        return _force_no_handoff;
    }
    [[nodiscard]] short width() const noexcept
    {
        return _width;
    }
    [[nodiscard]] short height() const noexcept
    {
        return _height;
    }
    [[nodiscard]] bool inherit_cursor() const noexcept
    {
        return _inherit_cursor;
    }
    [[nodiscard]] bool ambiguous_is_wide() const noexcept
    {
        return _ambiguous_is_wide;
    }

  private:
    uintptr_t parse_handle_value(std::u16string_view text)
    {
        if (text.size() > 16)
            throw parse_error::invalid_handle_value;
        const auto value = corehost::utility::parse_integer<uintptr_t>(text, 16);
        if (!value)
            throw parse_error::invalid_handle_value;
        return *value;
    }

    short parse_size_value(std::u16string_view text)
    {
        if (text.size() > 5)
            throw parse_error::invalid_size_value;
        const auto value = corehost::utility::parse_integer<short>(text, 10);
        if (!value || *value < 0)
            throw parse_error::invalid_size_value;
        return *value;
    }

    win32::u16cstring_view _client_command_line;
    std::u16string _working_directory;
    std::u16string_view _original_command_line;

    corehost::config::text_measurement _text_measurement{};

    bool _force_no_handoff = false;
    bool _force_v1 = false;
    bool _vt_mode = false;
    bool _headless = false;
    bool _inherit_cursor = false;
    bool _ambiguous_is_wide = false;
    bool _run_as_com_server = false;
    bool _window = false;
    bool _register = false;
    bool _unregister = false;
    short _width = 0;
    short _height = 0;

    uintptr_t _condrv_handle = 0;
    uintptr_t _server_handle = 0;
    uintptr_t _signal_handle = 0;
};

} // namespace corehost::cli
