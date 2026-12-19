# Window show hide policy

When a console program is launched using the Run dialog, or using `CreateProcess` with the `CREATE_NEW_CONSOLE` flag, Windows starts `conhost.exe`; or, after a terminal launches a console by calling `CreatePseudoConsole` or `ConptyCreatePseudoConsole`, the console makes the following determination:

If the process was created with the `CREATE_NO_WINDOW` flag, or if `STARTUPINFO` contains one of `SW_HIDE`, `SW_SHOWMINIMIZED`, `SW_MINIMIZE`, `SW_SHOWMINNOACTIVE`, and `SW_FORCEMINIMIZE`, then `conhost` does not initiate the handoff and enters a no-visible-window mode, silently interacting with the console program.

When the console operates in ConPty mode, upon receiving a `WM_SHOWWINDOW` message, the console sends the `CSI 1 t` sequence to the terminal if `wParam` is `TRUE`, and sends `CSI 2 t` to the terminal if `wParam` is `FALSE`. These two sequences belong to XTWINOPS in https://invisible-island.net/xterm/ctlseqs/ctlseqs.html.

Note: Note: showing the window means `SW_SHOWNOACTIVATE`, and hiding the window means `SW_MINIMIZE`.