# CoreHost MSIX

This directory contains all MSIX-specific sources and payload files:

- `Package.appxmanifest.in` — package identity template, app execution alias, COM surrogate, and Windows 11 Explorer context menu.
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


## CI and releases

The Release build in the normal CI workflow uploads the x64 MSIX as a workflow
artifact. The release workflow builds both architectures and attaches:

```text
CoreHost_x64.msix
CoreHost_arm64.msix
```

Both files are unsigned; sign them with a certificate matching the configured
`Publisher` before distribution.
