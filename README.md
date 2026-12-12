# corehost

**corehost** is a reimplementation of Windows conhost.

<p align="center">
  <img src="corehost/corehost.png" alt="corehost logo" width="200">
</p>

## News

corehost now has a GUI. It correctly supports Unicode, and it's small and fast. It exists because I needed to use it to verify whether my console implementation is correct. corehost's mission remains unchanged: a new foundation for the Windows console. corehost still has a large number of potential bugs, because the console is very complex, but corehost's code quality is quite good, so any issues can be resolved quickly. If you're interested in corehost, be sure to give it a try, share any bugs, and contribute.

![screenshot light](https://storage.nykz.org/pics/corehost/light.png)

![screenshot dark](https://storage.nykz.org/pics/corehost/dark.png)

corehost currently ships an unsigned MSIX to provide the binary, the app execution alias, and the right-click menu extension. To install it, open the Settings app / System / Advanced / Developer Mode, then extract it to a directory that won't be deleted, then use `Add-AppxPackage -Register C:\Downloads\Corehost\AppxManifest.xml`. See the "corehost as default terminal" section below for how to set corehost as the default terminal. If you don't need the right-click menu extension/default console, extract the MSIX as a zip and run corehostw.exe.

corehost currently uses the registry for configuration, and [CONFIGURATION.md](CONFIGURATION.md) documents all available configurations. Currently, all configurations are loaded at startup and are not updated dynamically.

## Table of Contents

<ul>
  <li><a href="#background">Background</a></li>
  <li><a href="#positioning">Positioning</a></li>
  <li><a href="#development">Development</a></li>
  <li><a href="#console-vs-terminal">Console vs terminal</a></li>
  <li><a href="#how-to-use-it">How to use it</a>
    <ul>
      <li><a href="#corehost-as-windows-conhost">corehost as Windows conhost</a></li>
      <li><a href="#corehost-as-default-terminal">corehost as default terminal</a></li>
      <li><a href="#corehost-as-pseudo-console">corehost as pseudo console</a></li>
      <li><a href="#corehost-as-default-console">corehost as default console</a></li>
    </ul>
  </li>
  <li><a href="#compatibility">Compatibility</a></li>
  <li><a href="#how-to-build">How to build</a>
    <ul>
      <li><a href="#build-targets">Build targets</a></li>
      <li><a href="#cmake-options">CMake options</a></li>
    </ul>
  </li>
  <li><a href="#architecture-and-startup-flow">Architecture and startup flow</a>
    <ul>
      <li><a href="#os-side">OS side</a></li>
      <li><a href="#the-default-console-protocol-on-the-conhost-side">The default console protocol on the conhost side</a></li>
      <li><a href="#the-default-console-protocol-on-the-default-console-side">The default console protocol on the default console side</a></li>
      <li><a href="#pseudo-console">Pseudo console</a></li>
      <li><a href="#mode-4-real-terminal-window">Mode 4: Real terminal window</a>
        <ul>
          <li><a href="#startup">Startup</a></li>
          <li><a href="#thread-and-window-model">Thread and window model</a></li>
          <li><a href="#directcomposition--dx12">DirectComposition + DX12</a></li>
          <li><a href="#dwrite-and-the-glyph-atlas">DWrite and the glyph atlas</a></li>
          <li><a href="#uia">UIA</a></li>
          <li><a href="#tsf">TSF</a></li>
          <li><a href="#clipboard">Clipboard</a></li>
        </ul>
      </li>
      <li><a href="#console-runtime">Console runtime</a></li>
    </ul>
  </li>
  <li><a href="#roadmap">Roadmap</a></li>
  <li><a href="#the-future-of-the-windows-console-and-corehost">The Future of the Windows Console and corehost</a></li>
  <li><a href="#acknowledgement">Acknowledgement</a></li>
</ul>

## Background

The original Windows console, after 37 years (1990 - 2027) and more than four generations of development, has poor code quality and is fragile.

Moreover, almost all console state and a mutex protecting it are globally shared and mutable, which makes it impossible to use as an in-process library.

Actually, the Windows Console team also agrees that it is far from ideal; see https://github.com/microsoft/terminal/blob/main/doc/specs/%2313000%20-%20In-process%20ConPTY.md and other comments you can find in the repo's issue tracker.

## Positioning

The design goal of corehost is a **complete** replacement for conhost. corehost supports the default terminal protocol, COM Server, ConPty, and a real terminal window.

Relying on the high-quality ConPTY implementation, third-party terminals can use corehost as an **in-process library** to provide console functionality.

corehost's window mode is dedicated to using modern Windows technologies to provide efficient and **correct Unicode and font** support.

## Development

corehost is based on in-depth research of microsoft/terminal, but its codebase is not derived from microsoft/terminal; it was written entirely from scratch.

corehost **does not use any mutable global variables**, and **no singletons, including magic statics**, are used. All state is **passed through function parameters** and is modularized as much as possible.

This allows corehost to be used as a in-progress library, and no matter how many times it is loaded in the same process or what operations it performs, each instance will always remain isolated from the others because they share nothing. corehost also provides high-quality code that helps anyone who wants to improve the Windows console or develop their own Windows terminal understand how the Windows console works.

Although corehost is written using platform-neutral code and relies only on features provided by Windows 8, corehost still deliberately restricts the minimum requirements via CMake to x86_64 v2, ARM v8.2A, and Windows 10. For window mode, the minimum requirement is Windows 11, because Windows 10 lacks the necessary modern DirectComposition technologies.

## Console vs terminal

You may be wondering: what is the difference between a console and a terminal? In Windows, "console" almost always specifically refers to conhost.exe (or csrss.exe before Windows 7), because only it implements the console API. The Windows console was invented alongside Windows NT in 1990, and it is based on the console API rather than VT sequences, which causes it to exhibit some behaviors that are not desirable today. The Windows console team refactored conhost.exe a decade ago so that it can act as a translator between the console API and VT sequences, allowing third-party terminals to continue using the more flexible VT sequences that are also more familiar to Unix users. Before that, third-party terminals had to manipulate conhost's window in some quirky ways and read its contents. When conhost is used standalone, it is both a console and a terminal; when conhost acts as a translator for the console API, it is only a console.

## How to use it

### corehost as Windows conhost

corehost implements all the functionality of conhost. conhost.exe can be directly replaced with corehostw.exe, and everything works as usual, while providing a better console.

corehost solves the problem that the original version of conhost does not support opening the default terminal (e.g., Windows Terminal) when calling `AllocConsole`.

The current default console protocol requires COM activation. Therefore, when a CLI program attached to a new console is launched as administrator, conhost can only use itself as the console. After replacing conhost with corehost, corehost will be launched instead.

Warning: Using corehost to replace the system conhost.exe is a dangerous operation that may cause some programs to fail silently. Currently known issues include that VSInstaller will fail when installing components. corehost does not guarantee that it is reliable.

### corehost as default terminal

Due to OS limitations, MSIX must be installed in order to set corehost as the default console. After installing MSIX, corehost can be set as the default terminal by using `corehostw.exe --register` or by going to Settings/System/Advanced/Terminal.

The menu opened by Win + X will detect whether wt.exe exists and invoke it as the terminal. corehost already provides this alias; the Windows Terminal alias can be disabled and the corehost's wt.exe alias enabled so that the system launches corehost instead of Windows Terminal.

### corehost as pseudo console

corehost implements pseudo console functionality. Third-party terminals can use functions such as CreatePseudoConsole to create a pseudo console powered by corehost, which acts as a translator between the Windows console API and VT sequences.

### corehost as default console

Using `scripts/Set-CoreHostDefault.ps1 -Install` registers corehost as the default console, and the third-party terminal must implement `ITerminalHandoff3` and register itself as the default terminal. When a console program is launched from the Run dialog, conhost.exe starts corehost first, and then corehost starts the third-party terminal. Due to OS limitations, MSIX must be installed in order to set corehost as the default console.

## Compatibility

During development, corehost was tested using cmd, powershell, pwsh, vim and edit. If you encounter any compatibility issues, including when using other programs, please submit an bug report.

Although corehost cares about compatibility, full compatibility with conhost is impossible, because corehost does not intend to be compatible with buggy programs, and some console API behaviors are difficult to implement in corehost. Even conhost's ConPTY mode cannot implement these APIs.

## How to build

1. MSVC 14.52+ or Clang 22+.
2. CMake 4.3 or later
3. `git clone --recurse-submodules --shallow-submodules https://github.com/YexuanXiao/corehost`
4. `cmake -B build`
5. `cmake --build build --config Release`

Refer to CI for cross compilation and building with Clang.

### Build targets

- `corehostw`: The full-functionality version; only this version can replace conhost.exe and provides a terminal window.
- `corehost`: A simplified version that implements the pseudo console and default console protocols, containing only the code used to drive third-party terminals, which can save around 400 KB of binary size.
- `libcorepty`: The entry point of ConPTY, which assembles the console runtime and the VT input/output from the terminal GUI. Third-party terminals can link libcorepty into their programs without needing to use an external conhost process.
- `conpty`: the shared library form of libconpty for third-party terminals that export the symbols declared by winconpty.h (e.g. CreatePseudoConsole).
- `conpty_static`: the static library form of libconpty.
- `conhost_proxy`: the COM proxy/stub DLL used by default-terminal handoff and COM embedding.
- `msix`: Generate the MSIX package.

### CMake options

| Option | Default | Description |
| --- | --- | --- |
| `COREHOST_DISABLE_LOG` | `ON` | Disables corehost logging. Set it to `OFF` when diagnosing behavior with log files. When corehost.exe is in the system32 directory, logs are written to `GetTempPath`/logs; otherwise, they are written to the directory part of `GetModuleFileName`/logs. |
| `COREHOST_LOG_LEVEL` | `1` | Compile-time log frequency level. `1` records low-frequency events, `2` also records medium-frequency events, and `3` also records high-frequency events. This only matters when `COREHOST_DISABLE_LOG=OFF`. |
| `COREHOST_PERF_DIAG` | `OFF` | Enables aggregated performance diagnostics inside corehost. This is for profiling and should stay disabled for normal performance comparisons. |
| `COREHOST_ANSI_OPT` | `OFF` | Enables optional table-driven ANSI code page fast paths. For users who have enabled UTF-8, this is unnecessary and will increase the binary size. |
| `COREHOST_DEFAULT_UTF8` | `ON` | Make UTF-8 the default console code page and make UTF-8 as corehost's active code page. |
| `COREHOST_RUN_AS_UTF8` | `ON` | Make UTF-8 as corehost's active code page. |
| `COREHOST_VERSION` | `0.0.0.0` | Sets the version baked into `corehost.exe` and `corehost/version.h`. Accepts dot-separated numbers such as `1.2.3.4`; missing segments default to `0` and extra segments are ignored. |
| `COREHOST_ENABLE_ASAN` | `ON` | Enable AddressSanitizer in MSVC Debug builds. |
| `USE_INBOX_CONHOST` | `OFF` | Make libconpty only use the system's conhost.exe. |

## Architecture and startup flow

corehost is built around one common runtime. The different startup modes mainly decide where the ConDrv handle comes from, whether a terminal GUI must be created, and which handoff protocol is used before the console runtime session starts. All code of the console runtime are headers and can be used independently; code exclusive to ConPTY accounts for only 20% of the console runtime.

### OS side

Windows starts conhost.exe for classic console allocation paths, such as launching a console process with `CreateProcess` and `CREATE_NEW_CONSOLE`, using Run to start a console program, or calling `AllocConsole` from a GUI process. In this path ConDrv.sys launches conhost with a command-line handle value such as `0x4`. This value is the process-local numeric value of an already-open ConDrv `\Server` handle. The `\Server` object is the user-mode conhost's control endpoint for one console session: ConDrv produces console requests on it, and corehost consumes those requests and returns completion results. During `CONNECT`, corehost opens the session's `\Input` and `\Output` objects relative to that `\Server` handle. Those two client handles are handed back to ConDrv and become the console input and console output handles observed by the attached program. When the program later calls console APIs or reads/writes those handles, ConDrv turns that client-side activity into requests that corehost receives through `\Server`.

The first important ConDrv message is the `CONNECT` request. Its payload is a `CONSOLE_SERVER_MSG`. This structure contains startup information that originally came from the client process and the Windows console subsystem, including the requested title, show-window flag, initial buffer/window size, process group id, whether the client is a console progeam, and whether a visible window is expected.

### The default console protocol on the conhost side

If `CONSOLE_SERVER_MSG` says that the client needs a visible console UI, corehost looks up the configured default console COM class under `HKCU\Console\%%Startup`. The relevant registry values are `DelegationConsole` for the first handoff step and `DelegationTerminal` for the second terminal handoff step. In this direct conhost path, corehost creates the configured terminal's `IConsoleHandoff` object and passes the ConDrv server handle, the ConDrv input-available event, a portable description of the pending `CONNECT` request, a signal pipe, and a corehost process handle. A successful `IConsoleHandoff` call transfers the visible session to that default-terminal implementation.

If the request does not require a visible GUI, corehost accepts the ConDrv connection itself and enters the most simplified mode, which only provides a headless virtual console environment sufficient for what a console program to run. There is no terminal window and user input, but console APIs still need coherent behavior.

### The default console protocol on the default console side

conhost.exe activates corehost as a COM server, using `-Embedding` as the command-line argument. In this mode corehost is not launched directly with the initial ConDrv handle. Instead, COM activates corehost and invokes the default-terminal handoff entry point.

The incoming `IConsoleHandoff` call provides the ConDrv server handle, the input-available event, a portable attach message that identifies the pending `CONNECT` request, a signal pipe, and process handles used to coordinate lifetimes. The portable attach message intentionally contains only the stable descriptor fields needed to find the original request. It does not contain the full `CONSOLE_SERVER_MSG`, so corehost reads the original `CONNECT` payload back from ConDrv when it needs the startup title, `ShowWindow`, and related startup data.

During the handoff call, corehost duplicates the ConDrv server handle and input event supplied by the inbox conhost, creates a ConDrv `\Reference` handle, opens the client process, reads the original `CONSOLE_SERVER_MSG`, and then looks up the configured terminal-side CLSID. It creates an `ITerminalHandoff3` object, currently implemented by Windows Terminal, passes terminal startup information and process handles, and receives a pair of VT pipes from the terminal. Once that succeeds, corehost accepts the original ConDrv `CONNECT` request and starts its console runtime using the resulting handles. From that point on, the terminal owns the GUI side of the session, while this corehost process remains the console server that consumes the ConDrv messages and completes the corresponding console requests.

After the handoff, corehost enters pseudo console mode.

### Pseudo console

`ConptyCreatePseudoConsole` or `CreatePseudoConsole` starts corehost with `--headless`. They creates the ConDrv server handle, a signal handle, and the VT input/output pipes, then launches corehost with arguments such as `--server`, `--signal`, and others.

corehost parses those arguments, adopts the inherited handles, initializes the session configuration, and enters ConPTY mode immediately.  The task of corehost is to convert messages from the console program into VT output, and to receive messages from the terminal GUI via VT input, update the console state, and then send them back to the console program. This is the path used by applications that explicitly use the ConPTY API and provide their own terminal frontend, and it is also where the default-console COM handoff path above ends up.

The terminal and corehost keep separate state for the same session. The terminal owns the visible UI and terminal-facing state, such as windows, tabs, rendering, selection, scrollback, and its VT screen model. corehost owns the Windows console-server state, including process membership, console modes, input records, code pages, API-visible cursor/attribute state, the API-readable screen buffer, pending ConDrv requests, and control-event routing. The terminal does not implement Windows Console APIs, and corehost does not own the visible UI.

### CoreHost window

corehost creates a ConDrv `\Server` handle and a transport event exactly as the headless path does. The client is started with `CreateProcessW` after the app is already listening, so the very first `CONNECT` is served in-process. Then, corehost creates its own window class, window, and message loop, with the UI thread, renderer thread, and other I/O threads each independent. The renderer thread waits on the compositor clock and a wake event using `DCompositionWaitForCompositorClock`, only wakes when the console has output or the UI thread has input. This makes corehost consume zero CPU and GPU when idle. corehost uses a flip-model swap chain; when woken by the compositor clock, it pulls the dirty region and then does a partial redraw at the next vertical blank. corehost uniformly uses the variable-font path of DWrite to generate bitmaps for different font families and styles, and supports Unicode, RTL, and color Emoji in the most natural way, caching the bitmaps of characters within the BMP. corehost uses TSF to support input methods and performs composition itself.

### Console runtime

The Console runtime is the shared implementation used by all three startup modes. It is intentionally split into a few functional areas:

- ConDrv I/O reads requests from the ConDrv, completes previous requests, accepts `CONNECT`, and keeps the client `\Input` and `\Output` handles alive for as long as the session exists.
- The message router decodes console API messages and dispatches them to focused handlers. These handlers implement the observable Windows console API behavior that programs expect.
- The console state stores process membership, modes, code pages, cursor state, attributes, title, tab stops, scrolling region, and other state that must be visible through console APIs.
- The screen buffer models the visible console buffer needed by APIs such as cursor positioning, text writes, erase operations, scrolling, and screen reads. It is not a renderer; it is the state model that lets corehost answer console API requests correctly.
- The input buffer stores keyboard and control input in console-event form. VT keyboard sequences from the terminal are decoded into console input records when the client reads from the console input handle.
- The VT parser converts terminal-side VT input into structured messages. It recognizes text, cursor movement, erase operations, SGR, OSC title and hyperlink sequences, terminal replies, and keyboard sequences. Unknown or unsupported sequences are preserved in a form that allows the caller to either pass them through or expose printable text when appropriate.
- The VT output path serializes console output and console-state changes back to VT for the terminal frontend. It buffers output so that large console writes do not become one small `WriteFile` call per character or per escape sequence.
- The signal path handles terminal-side control notifications, such as close, resize, and control events, and maps them into the Windows console behavior expected by attached processes.

Data mostly flows in two directions. Output from a console application arrives as ConDrv API messages, is applied to the local console and screen state, and is serialized as VT to the terminal. Input from the terminal arrives as VT bytes, is parsed into keyboard, text, control, or terminal-response messages, and is then exposed to the console application through the input APIs. This is the core bridge that lets Windows console programs run behind a modern terminal frontend while still observing Windows console semantics.

## Roadmap

1. More tests
2. Code cleanups
3. Unfinished configurable feature
4. Dynamic updating of the configuration
5. Use XAML Islands to provide tabs and settings pages

## Known issues

- Emoji Keycap does not display correctly. An Emoji Keycap consists of 3 code points: U+0031, which is ASCII 1, U+FE0F Unicode Variation Selector-16, and U+20E3 Combining Enclosing Keycap. When Cascadia Mono is used as the first font, DWrite will use its glyph because Cascadia Mono already provides U+0031. Resolving this issue requires a full-width Emoji font.

## The Future of the Windows Console and corehost

corehost currently has two issues:

1. corehost's compatibility is not yet good enough; it requires a large amount of user feedback to improve compatibility. If you care about the future of the Windows Console, please follow this project and actively try it out. All your compatibility feedback will be recorded and documented.
2. corehost's code is not yet good enough. AI was used during the development of corehost, but it was designed by me and manually reviewed. Although I have reviewed it again and again to ensure that the AI wrote meaningful code, my energy is limited and I cannot guarantee that it is optimal. Even so, corehost currently has good code quality.

## Acknowledgement

The implementation of corehost is built on the following three codebases:

I thank the Windows Console team for open-sourcing [conhost](https://github.com/microsoft/terminal) and for their patient, professional responses to several questions. It was a pleasure to communicate with you. Windows Terminal's GUI code also helped corehost. I also thank [Ghostty](https://github.com/ghostty-org/ghostty), from which corehost learned how to correctly represent the console’s internal structures. Finally, I thank Contour for providing a high-quality [C++ Unicode library](https://github.com/contour-terminal/libunicode).
