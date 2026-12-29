#pragma once

#include "win32/command_line.hpp"
#include "win32/string.hpp"

namespace chconfig
{

class console_arguments
{
  public:
    console_arguments() noexcept = default;

    explicit console_arguments(win32::u16cstring_view command_line)
    {
        win32::command_line_view parser(command_line);

        // 丢弃第一个参数，即模块名。
        parser.next();

        while (!parser.done())
        {
            const auto token = parser.next();
            if (token == u"--help")
            {
                _help = true;
            }
            else if (token == u"--welcome")
            {
                _welcome = true;
            }
            else if (token == u"--register")
            {
                _register = true;
            }
            else if (token == u"--unregister")
            {
                _unregister = true;
            }
        }
    }

    [[nodiscard]] bool help() const noexcept
    {
        return _help;
    }

    [[nodiscard]] bool welcome() const noexcept
    {
        return _welcome;
    }

    [[nodiscard]] bool register_default() const noexcept
    {
        return _register;
    }

    [[nodiscard]] bool unregister_default() const noexcept
    {
        return _unregister;
    }

  private:
    bool _help = false;
    bool _welcome = false;
    bool _register = false;
    bool _unregister = false;
};

} // namespace chconfig
