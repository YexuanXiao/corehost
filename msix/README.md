# CoreHost MSIX

This directory contains all MSIX-specific sources and payload files:

- `Package.appxmanifest.in` — package identity template, app execution alias, default terminal (defterm) app extensions and handoff COM registrations, COM surrogate, and Windows 11 Explorer context menu.
- `ShellExtension/` — C++/WinRT `IExplorerCommand` implementation.
- `Assets/` — placeholder package logos.
- `CMakeLists.txt` — builds `CoreHostShellExt.dll`.
- `Package.cmake` — stages the payload and invokes `makeappx.exe`.

## Build

```powershell
cmake --build build --target msix
```

The package is written to:

```text
build\Release\msix\CoreHost.msix
```

`makeappx.exe` is found automatically from the installed Windows 10/11 SDK.
Override it when necessary:

```powershell
cmake -S . -B build -DMAKEAPPX_EXECUTABLE="C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\makeappx.exe"
```

## Identity and signing

Identity values come from the root CMake configuration:

- `COREHOST_MSIX_IDENTITY_NAME` defaults to `CoreHost.CoreHost`.
- `COREHOST_MSIX_PUBLISHER` defaults to `CN=CoreHost` and must match the
  signing certificate subject exactly.
- `COREHOST_MSIX_IDENTITY_VERSION` follows `COREHOST_VERSION`, normalized to
  four numeric parts, for example `1.2.3.0`.
- `ProcessorArchitecture` follows the build target (`x64` or `arm64`).

Override the name or publisher at configure time:

```powershell
cmake -S . -B build `
  -DCOREHOST_MSIX_IDENTITY_NAME="CoreHost.CoreHost" `
  -DCOREHOST_MSIX_PUBLISHER="CN=CoreHost"
```

`makeappx` creates an unsigned package. Sign it before installing:

```powershell
signtool sign /fd SHA256 /f key.pfx /p <password> build\Release\msix\CoreHost.msix
```

Then install with:

```powershell
Add-AppxPackage build\Release\msix\CoreHost.msix
```

The package also works with a trusted self-signed certificate for local
testing. The certificate must be trusted by the machine and its subject must
match `Identity/Publisher`.


## Default terminal

The manifest declares CoreHost as a default terminal candidate:

- `com.microsoft.windows.console.host` and `com.microsoft.windows.terminal.host`
  app extensions, both pointing at the same class
  `{47A3A1A0-2D3C-4F5E-8B1A-9C3D4E5F6A7B}`. Both halves must be present in one
  package; with only one, the entry never appears in the Windows Terminal
  default terminal list.
- That class is registered as an `ExeServer` on `corehostw.exe`, which must
  expose `IConsoleHandoff`, `IDefaultTerminalMarker`, and `ITerminalHandoff3`.
  `ITerminalHandoff3` and `IDefaultTerminalMarker` is what lets the handoff
  happen, so it cannot be dropped.
- The three interfaces are registered under a single `ProxyStub` entry whose
  CLSID is CoreHost's own proxy CLSID
  `C0E0A1B2-5D6E-4F7A-9321-8B4C2F6D51E7` and whose payload is
  `OpenConsoleProxy.dll`. That DLL is built by the project itself: the
  `conhost_proxy` target in `proxy/CMakeLists.txt` produces it from the
  MIDL-generated sources, using the same `PROXY_CLSID_IS` value, so the manifest
  CLSID and the DLL cannot drift apart.

All three of CoreHost's own CLSIDs — the console class, the proxy/stub, and the
shell context-menu verb — are defined once in the top-level `CMakeLists.txt`
(`COREHOST_CLSID_CONSOLE`, `COREHOST_CLSID_PROXY`,
`COREHOST_CLSID_SHELL_COMMAND`). The manifest substitutes them, the C++
constants are compiled from them, and `PROXY_CLSID_IS` is derived from them, so
there is no literal to keep in sync by hand. The `msix` target depends on the
proxy and copies `$<TARGET_FILE:conhost_proxy>` into the package, so no
externally supplied DLL is needed.

## CI and releases

The Release build in the normal CI workflow uploads the x64 MSIX as a workflow
artifact. The release workflow builds both architectures and attaches:

```text
CoreHost_x64.msix
CoreHost_arm64.msix
```

Both files are unsigned; sign them with a certificate matching the configured
`Publisher` before distribution.
