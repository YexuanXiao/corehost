# Avoid Shell Integration Holding the Current Directory

When using `CreateProcess` to launch a program, the `lpCurrentDirectory` parameter specifies the working directory of the launched program. Windows process startup code opens this directory using a non-shared open mode, so the directory cannot be deleted until the process exits.

This handle is actually stored in the PEB (`peb->ProcessParameters->CurrentDirectory.Handle`), and there is no public way to access the handle itself. The only way to release it is for the launched program itself to call `SetCurrentDirectory` and switch the working directory to another directory.

Fortunately, PowerShell has built-in ways to access Win32 APIs, so this problem can be solved fairly simply: add the following line to the end of `Microsoft.PowerShell_profile.ps1`:

```powershell
[Environment]::CurrentDirectory=$env:USERPROFILE
```

After PowerShell starts, it executes this after initialization, switching the working directory to the user directory and thereby releasing the handle to the current directory. It executes after PowerShell obtains the working directory, so it does not affect normal use.

For PowerShell, because it maintains its own working-directory mechanism, the process-level working directory itself is meaningless and can cause errors. This is already documented: [Get-Location - Notes](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.management/get-location?view=powershell-7.6#notes). As a shell, PowerShell already sets the correct working directory for any child process. Only code in other languages loaded within the PowerShell process risks depending on the process working directory, so there is no need to worry too much about breaking existing workflows.

In fact, PowerShell 7.0 happened to add a `-WorkingDirectory` parameter to explicitly specify PowerShell's working directory regardless of the value of `lpCurrentDirectory`. However, making the terminal support this parameter is cumbersome (the terminal would need to stop using `lpCurrentDirectory`, construct the command line itself, and then pass it to PowerShell), so it is more practical to let PowerShell itself call `SetCurrentDirectory`.

For other shells, the solution is either for the shell itself to provide a similar feature, or for the terminal to inject into the shell process and then call `SetCurrentDirectory` at an appropriate time to release the handle.

In addition, not only shells hold the handle; the terminal process itself may also hold the handle. When a terminal's context-menu extension wants to pass the current directory to the terminal, the common approach is likewise to use the `lpCurrentDirectory` parameter with `CreateProcess` to launch the terminal. But this causes the terminal process to hold the handle.

There are two solutions. The first is for the terminal to also call `SetCurrentDirectory` to release the handle. The second is to make `lpCurrentDirectory` not point to the current directory, but instead be a null pointer (inheriting the context menu's working directory) or another safe directory, and then pass the current directory to the terminal via a command-line argument.

corehost's shell extension adopted the latter approach, passing the current directory to the new process via the command-line argument `--startingDirectory`, so that corehost itself does not hold the current directory.

For other reasons, Windows Terminal has also long supported the `--startingDirectory` parameter, achieving non-occupancy.
