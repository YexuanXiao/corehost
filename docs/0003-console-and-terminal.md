# Console and terminal

You may be wondering: what is the difference between a console and a terminal? In Windows, "console" almost always specifically refers to conhost.exe (or csrss.exe before Windows 7), because only it implements the console API.

The Windows console was invented alongside Windows NT in 1990, and it is based on the console API rather than VT sequences, which causes it to exhibit some behaviors that are not desirable today.

The Windows console team refactored conhost.exe a decade ago so that it can act as a translator between the console API and VT sequences, allowing third-party terminals to continue using the more flexible VT sequences that are also more familiar to Unix users. Before that, third-party terminals had to manipulate conhost's window in some quirky ways and read its contents.

A terminal reads bytes from the VT input pipe and writes to the VT output pipe.

The VT input pipe and VT output pipe generally have two sources:

1. A pipe created by the program itself, used for `CreatePseudoConsole` or `ConptyCreatePseudoConsole`.
2. A pipe obtained through the default terminal protocol's `ITerminalHandoff3`.

Strictly speaking, conhost, openconsole, and corehost are always consoles, not terminals.

When a console program is launched from the Run dialog, or via `CreateProcess` with the `CREATE_NEW_CONSOLE` flag, Windows first starts conhost.exe. conhost.exe then examines the startup information and, if the requirements are met (see window-show-hide-policy), uses `IConsoleHandoff` to launch the default console, which in turn uses `ITerminalHandoff` to launch the default terminal.

Since corehost already has all console functionality, when `corehost` acts as the default console it can directly use `corehost`'s windowed mode without needing to launch a default terminal.
