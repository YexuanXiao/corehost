# Prerequisites for Registering as the Default Terminal

## 1. Background and Protocol Model

This document describes the basic concepts of Windows default terminal support and what third-party terminals need to prepare.

The default terminal feature first appeared in Windows 11 and was backported to Windows 10 Build 19045.3031+.

The default terminal protocol is based on out-of-process COM Server:

- The program that calls `CoCreateInstance` is the client.
- The program that calls `CoRegisterClassObject` is the server.

## 2. Proxy/Stub DLL and COM Registration Issues

Any out-of-process COM Server relies on a Proxy/Stub DLL to implement RPC. This DLL is usually named `OpenConsoleProxy.dll`. To avoid naming confusion, corehost follows the filename used by Windows Terminal.

`OpenConsoleProxy.dll` is dynamically loaded by conhost.exe. When it is missing or incorrectly registered, COM activation fails. conhost.exe does not statically link `OpenConsoleProxy.dll`; it only needs the COM interface declarations (including GUIDs).

This DLL is not part of Windows, so any third-party terminal needs to package them to avoid having no available COM RPC for the interfaces when Windows Terminal is not installed.

Because this mechanism is based on COM, there is a serious problem: COM Interfaces and CLSIDs are exclusive in the registry, meaning there can be only one DLL/EXE implementation. However, we cannot guarantee this, and registration and cleanup cannot handle the case where one Interface has multiple DLL implementations.

There is only one solution: use MSIX to provide `OpenConsoleProxy.dll` and register the Interface/CLSID. MSIX (including sparse packages) allows multiple packages to provide the same Interface and correctly maintains them. Although I do not know which package it will ultimately choose (I guess it is the last registered one), as long as all packages that provide `OpenConsoleProxy.dll` implement it correctly, the default terminal feature works for any package.

The source code of `OpenConsoleProxy.dll` can be found in the project's `proxy` directory.

A complete AppxManifest.xml can be found in the project's `msix` directory. Note that corehost only implements `IConsoleHandoff`, so third-party terminals need to be adjusted according to the content below.

## 3. Interface and CLSID Requirements of OpenConsoleProxy.dll

`OpenConsoleProxy.dll` provides three Interfaces:

- `IConsoleHandoff`: `E686C757-9A35-4A1C-B3CE-0BCC8B5C69F4`
- `IDefaultTerminalMarker`: `746E6BC0-AB05-4E38-AB14-71E86763141F`. This Interface does not need to be implemented by terminals other than Windows Terminal, but it must still be retained to avoid breaking the process of activating Windows Terminal.
- `ITerminalHandoff3`: `6F23DA90-15C5-4203-9DB0-64E73F1B1B00`

At the same time, `OpenConsoleProxy.dll` must have its own CLSID. The CLSID provided by each MSIX package must be different; that is, the CLSID of Windows Terminal's `OpenConsoleProxy.dll` must not be reused.

The CLSID of `OpenConsoleProxy.dll` is written into the DLL at build time and must match the registration information.

If there is an inconsistency of the CLSID or the file is unavailable, the default terminal functionality will fail.

## 4. Registering OpenConsoleProxy.dll in the MSIX Package's AppxManifest.xml

Register `OpenConsoleProxy.dll` in the MSIX package's `AppxManifest.xml` as follows:

```xml
<com:Extension Category="windows.comInterface">
  <com:ComInterface>
    <com:ProxyStub Id="@OPENCONSOLE_CLSID_PROXY@"
      DisplayName="OpenConsoleProxy"
      Path="OpenConsoleProxy.dll" />
    <com:Interface Id="E686C757-9A35-4A1C-B3CE-0BCC8B5C69F4"
      ProxyStubClsid="@OPENCONSOLE_CLSID_PROXY@" />
    <com:Interface Id="6F23DA90-15C5-4203-9DB0-64E73F1B1B00"
      ProxyStubClsid="@OPENCONSOLE_CLSID_PROXY@" />
    <com:Interface Id="746E6BC0-AB05-4E38-AB14-71E86763141F"
      ProxyStubClsid="@OPENCONSOLE_CLSID_PROXY@" />
  </com:ComInterface>
</com:Extension>
```

After doing this, conhost can activate the COM server; otherwise, conhost will fail when calling `CoCreateInstance`.

## 5. Declare the default console/terminal as ExeServer

A third-party terminal must at least implement `IConsoleHandoff`, because conhost actually only activates the COM Server for `IConsoleHandoff`, not the one for `ITerminalHandoff3`. However, conhost (and Windows) requires both `IConsoleHandoff` and `ITerminalHandoff3` to be "declared as implemented" before it can be a default terminal candidate.

Currently, the only implementers of `IConsoleHandoff` are OpenConsole and corehost, so third-party terminals need to bundle OpenConsole or corehost. On this basis, third-party terminals need to implement `ITerminalHandoff3`.

Therefore, third-party terminals must make the following declarations in `AppxManifest.xml`:

```xml
<com:Extension Category="windows.comServer">
  <com:ComServer>
    <com:ExeServer DisplayName="ConsoleServer"
      Executable="console.exe"
      Arguments="args">
      <com:Class Id="@CLSID_CONSOLE@" />
    </com:ExeServer>
    <com:ExeServer DisplayName="TerminalServer"
      Executable="terminal.exe"
      Arguments="args">
      <com:Class Id="@CLSID_TERMINAL@" />
    </com:ExeServer>
  </com:ComServer>
</com:Extension>
```

Third-party consoles and third-party terminals must use the correct CLSIDs when calling `CoRegisterClassObject`.

## 6. Declaration Requirements for Third-Party Terminals

```xml
<uap3:Extension Category="windows.appExtension">
  <uap3:AppExtension Name="com.microsoft.windows.console.host"
    Id="ConsoleExtension"
    DisplayName="Console"
    Description="Console">
    <uap3:Properties>
      <Clsid>{@CLSID_CONSOLE@}</Clsid>
    </uap3:Properties>
  </uap3:AppExtension>
</uap3:Extension>
<uap3:Extension Category="windows.appExtension">
  <uap3:AppExtension Name="com.microsoft.windows.terminal.host"
    Id="TerminalExtension"
    DisplayName="Terminal"
    Description="Terminal">
    <uap3:Properties>
      <Clsid>{@CLSID_TERMINAL@}</Clsid>
    </uap3:Properties>
  </uap3:AppExtension>
</uap3:Extension>
```

The purpose of this fragment is to let Windows recognize that the MSIX package provides the default terminal; otherwise, it will not appear in Settings and be available for selection.

## 7. Default Terminal Candidates and Registry Results

After providing the above information, terminal candidates will appear in Settings app > System > Advanced > Default terminal.

After selecting a default terminal:

- `HKCU\Console\%%Startup\DelegationConsole` will be populated with `{@CLSID_CONSOLE@}`;
- `HKCU\Console\%%Startup\DelegationTerminal` will be populated with `{@CLSID_TERMINAL@}`.

If these two values are invalid, conhost will try to launch Windows Terminal. If Windows Terminal also fails, conhost will launch its own GUI.

## 8. Terminal In The Win + X Menu

The menu opened by Win + X will detect whether wt.exe exists and invoke it as the terminal. A third-party console/terminal must register a `"wt.exe"` alias for itself so that the Win+X menu can launch it.

## 9. Known Issues

When a console program runs elevated (as administrator) and requests a new console, that console can only be conhost; conhost cannot delegate it to a third-party console. The reason is that an elevated conhost process cannot activate a default console registered through MSIX. Fixing this requires changes on the Windows side.
