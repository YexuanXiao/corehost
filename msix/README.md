# CoreHost MSIX

This directory contains all MSIX-specific sources and payload files:

- `Package.appxmanifest.in` — package identity template, app execution alias, default terminal (defterm) app extensions and handoff COM registrations, COM surrogate, and Windows 11 Explorer context menu.
- `ShellExtension/` — C++/WinRT `IExplorerCommand` implementation.
- `Assets/` — package logos generated from `corehost/corehost.svg` with winappcli.
- `CMakeLists.txt` — builds `CoreHostShellExt.dll` and the `msix` package target.
- `Package.cmake` — stages the payload, generates `resources.pri` with `makepri.exe`, and invokes `makeappx.exe`.
- `priconfig.xml` — `makepri` configuration for package image qualifiers.

## Build

Build from a Visual Studio developer PowerShell; `makeappx.exe` and
`makepri.exe` are taken from that environment:

```powershell
cmake --build build --target msix
```

The package is written to:

```text
build\Release\msix\CoreHost.msix
```

Create a multi-architecture bundle from the two packages in a Visual Studio
developer PowerShell:

```powershell
.\tools\make-msix-bundle.ps1 `
  -Arm64 CoreHost_arm64.msix `
  -X64 CoreHost_x64.msix `
  -Version 1.2.3.0 `
  -OutputPath CoreHost.msixbundle
```

The script uses the `makeappx.exe` from that developer environment. `-Version`
is the CMake-provided package version (`COREHOST_VERSION`, normalized to four
parts) and is passed directly to the bundle.

## Assets

See [docs/0023-msix-visual-assets.md](../docs/0023-msix-visual-assets.md) for
why the qualified PNG set and `resources.pri` are required, and how to
regenerate them from `corehost/corehost.svg`.

`msix/Assets` contains these 14 PNG files, generated from
`corehost/corehost.svg` with winappcli:

```text
Square44x44Logo.png
Square44x44Logo.targetsize-16_altform-unplated.png
Square44x44Logo.targetsize-24_altform-unplated.png
Square44x44Logo.targetsize-32_altform-unplated.png
Square44x44Logo.targetsize-48_altform-unplated.png
Square44x44Logo.targetsize-256_altform-unplated.png
Square44x44Logo.targetsize-16_altform-lightunplated.png
Square44x44Logo.targetsize-24_altform-lightunplated.png
Square44x44Logo.targetsize-32_altform-lightunplated.png
Square44x44Logo.targetsize-48_altform-lightunplated.png
Square44x44Logo.targetsize-256_altform-lightunplated.png
Square150x150Logo.png
Wide310x150Logo.png
StoreLogo.png
```

`Square44x44Logo.png` must remain present. Replacing it with only a
scale-qualified variant makes the Settings app show no icon for the
application. The current asset set contains no scale-qualified base logo
files; the unqualified files provide the default images.

`resources.pri` is generated during packaging with `makepri.exe` and `priconfig.xml`.

## Identity and signing

Package identity values are fixed in `Package.appxmanifest.in`:

- `Identity/Name`: `28C03A8D.CoreHost`
- `Identity/Publisher`: `CN=1D7DB8CD-6540-4566-8DF2-56233EA5BE22`
- `Properties/PublisherDisplayName`: `萧叶轩`
- Derived package family name: `28C03A8D.CoreHost_h7gr8rnkkbnfc`
- Derived package SID:
  `S-1-15-2-1069338847-344399435-3819581188-983324978-183368963-761094707-506558786`

The following values remain CMake-derived:

- `COREHOST_MSIX_IDENTITY_VERSION` follows `COREHOST_VERSION`, normalized to
  four numeric parts, for example `1.2.3.0`.
- `ProcessorArchitecture` follows the build target (`x64` or `arm64`).

`Publisher` must match the signing certificate subject exactly.
The package family name and package SID are derived by Windows from the fixed
identity values; they are not manifest fields.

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
artifact. The release workflow builds both architectures, creates a multi-architecture
bundle with `tools/make-msix-bundle.ps1`, and attaches:

```text
CoreHost_x64.msix
CoreHost_arm64.msix
CoreHost.msixbundle
```

Both MSIX files and the bundle are unsigned; sign them with a certificate matching
the configured `Publisher` before distribution.
