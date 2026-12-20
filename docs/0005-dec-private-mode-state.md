# DEC Private Mode: corehost Implementation Status and Supported Capabilities

## 1. Overview

This document describes corehost's implementation status for DEC private modes.

### 1.1 Two Execution Paths

| Path | Behavior |
|---|---|
| Host mode | corehost interprets modes locally, maintains state, and generates DECRPM responses locally |
| ConPTY mode | corehost updates mode state locally and forwards raw `CSI ? Pm h/l` and queries verbatim to the terminal; queries are answered by the terminal, and corehost does not generate DECRPM |

For unregistered or not-locally-implemented modes: host mode produces no local effect and queries return `0`; ConPTY still forwards sequences and queries verbatim.

### 1.2 Status Categories

| Status | Meaning |
|---|---|
| Complete | Local semantics, state, query, defaults, and reset are all implemented |
| State/query retained | State and DECRQM are implemented, but additional local effects are explicitly not implemented |
| Treated as unsupported by conhost | Not supported by conhost and not extended by corehost; host mode ignores it and returns `0`, while ConPTY still forwards verbatim |

---

## 2. Global Capabilities

### 2.1 Commands and Queries

- DECSET/DECRST: `CSI ? Pm h` / `CSI ? Pm l`
- DECRQM: `CSI ? Pm $ p`, response `CSI ? Pm ; Ps $ y`
- Multi-parameter commands process at most the first 32 parameters

- Query response values:
  - `0`: not supported;
  - `1`: enabled;
  - `2`: disabled;
  - `3`: permanently enabled;
  - `4`: permanently disabled.

Query return value rules:

| Mode category | Return value |
|---|---|
| Temporary modes | 1 (Set) / 2 (Reset) |
| Derived modes 47/1047/1049 | Return 1/2 according to the current alternate-screen state |
| Action mode 1048 | 0 |
| Mode 2027 | 3/4 (derived from session text measurement configuration) |
| Out-of-catalog modes | 0 |

### 2.2 Reset Rules

- **DECSTR**: resets only modes marked for DECSTR reset; does not exit the alternate screen and does not change 1004/9001.
- **RIS**: restores initial mode state; 47/1047/1049 switch back to the main screen, and 1049 also handles save slots; 1004/9001 are redeclared per 2.3.
- Derived/action modes 47/1047/1048 are not written by the generic reset loop; 1048 save-slot semantics remain independent.
- Cursor visibility, autowrap, mouse tracking/encoding, margins, origin, and other canonical states reset per the catalog.
- Cross-resource resets are performed through canonical owner operations; no duplicate mode bits are maintained.
- Mode 2027 is a permanent state and has no independent mode bit; set/reset does not change the measurement configuration.

### 2.3 Console API and Lifecycle Synchronization

API changes are synchronized to the terminal through the same ordered output path as raw VT:

| API | Generated sequence | Notes |
|---|---|---|
| `ENABLE_WRAP_AT_EOL_OUTPUT` | `CSI ? 7 h/l` | Same state as mode 7 |
| Cursor visibility API | `CSI ? 25 h/l` | Same state as mode 25 |
| `ENABLE_MOUSE_INPUT` | `CSI ? 1003;1006 h/l` | Per conhost behavior; does not change private mouse mode state |
| Main/alternate screen switch | `CSI ? 1049 h/l` | Synchronized when mode 1049 switches screens |

1004 / 9001 lifecycle:

- ConPTY startup: send `CSI ? 1004 h`, `CSI ? 9001 h`
- ConPTY exit: send `CSI ? 1004 l`, `CSI ? 9001 l`
- After the application resets 1004, resend `CSI ? 1004 h`; after resetting 9001, resend `CSI ? 9001 h`
- After RIS, resend `CSI ? 1004 h`, `CSI ? 9001 h`
- 1004 is not bound to `ENABLE_WINDOW_INPUT`: under non-VT input, window focus changes produce `FOCUS_EVENT`; under VT input, 1004 controls `CSI I/O`
- 9001 application-visible input state and ConPTY transport state are maintained separately; Surface is responsible for transport state

### 2.4 Input Capabilities

Host mode:

- Mode 1: DECCKM cursor-key encoding
- Mode 2: ANSI/VT52 keyboard mapping
- Mode 8: repeat-key filtering
- Mode 67: backspace BS/DEL, Ctrl inversion, Alt prefix
- Mode 9001: complete Win32 input sequence encoding (press/release, repeat, VK, scan code, Unicode, control state)
- Modes 1000/1002/1003: mutually exclusive mouse tracking filtering; supports press/release/wheel, 1002/1003 motion filtering, and 1002/1003 deduplication
- Mode 1006: host window VT mouse output encoding (SGR); 1005 and default X10 mouse encoding are not implemented
- Mode 1007: alternate-screen wheel converted to cursor keys, subject to mode priority and DECCKM/VT52
- Mode 1004: focus events and VT focus sequences are distinguished by input mode
- Mode 2004: bracketed wrapping for window paste; enabled only when VT input, mode 2004, and configuration all satisfy; ESC is skipped; under VT input, LF→CR and CRLF filtering are handled
- Mode 66: state and query retained; application keyboard encoding is not implemented

ConPTY input:

- Under VT input, ordinary terminal key sequences are passed through verbatim
- Win32 input sequences are re-encoded according to local modes: when 9001 is on, generate canonical Win32 sequences; when off, generate ordinary VT input text, applying modes 1/2/8/67
- Non-VT input is still converted to Win32 `KEY_EVENT`
- Terminal mouse input currently parses only SGR; default X10 and UTF-8 are not parsed locally (a limitation determined by conhost's current input transport behavior)
- Mouse input adaptation does not depend on private mouse tracking state and does not change delivery method due to the alternate screen

### 2.5 Output and Terminal Capabilities

- Mode 5: the renderer resolves colors by XORing global reverse video with the cell SGR reverse-video bit; mode changes trigger a full-screen redraw and do not modify screen cell data
- Modes 6/69: origin mode, left/right scrolling margins, DECSLRM, margin-aware ICH/DCH/IL/DL/SU/SD, line wrap, index, and text wrapping
- Mode 117: erase/blank fill uses the attribute/color rules selected by DECECM
- Mode 80: two Sixel placement/scrolling rules; retains Sixel parsing, decoding, storage, and window rendering capabilities
- Modes 3/40: DECCOLM permission, 80/132-column switching, clear screen, cursor home, and origin/margin reset
- ConPTY forwards all application VT verbatim (text, control sequences, modes, queries, images, unknown sequences), without using a fixed mode whitelist
- ConPTY terminal shadow absorbs fully modeled local output deltas; unmodeled or unknown sequences are marked unknown, forcing the next API screen output to perform an explicit full-screen redraw
- LF performs conhost's CRLF conversion according to `DISABLE_NEWLINE_AUTO_RETURN`; NEL uses carriage-return handling
- All terminal writes share one ordered path

### 2.6 Mode-bit ownership and access

- Win32 console input/output mode bit values are defined in `libinterop/win32_types.hpp`; implementation code does not use raw mode-bit literals.
- `console_state::output_mode` is the canonical owner of mode 7 and `ENABLE_WRAP_AT_EOL_OUTPUT`. They are the same bit, not duplicate state.
- Callers read that state through semantic accessors: `auto_wrap()` for mode 7, and `processed_output()`, `virtual_terminal_processing()`, and `disable_newline_auto_return()` for the other output bits.
- Input mode checks use the corresponding accessors, including `window_input()`, `line_input()`, `echo_input()`, `mouse_input()`, and `virtual_terminal_input()`.
- The `SetConsoleMode` boundary still validates the raw Win32 mode word, using the named constants in `interop::win32`.
- `GetConsoleMode` still returns the Win32 mode word; the mode engine synchronizes mode 7 with the wrap bit when that word changes.

---

## 3. Per-Mode Status

### 3.1 Fully Supported Modes

ConPTY behavior follows the general conventions in 1.1; the table below lists only host-mode local implementation. Section references in Notes point to API synchronization or lifecycle descriptions.

| Mode | Name | Set (h) | Reset (l) | Query | Host-mode local implementation / Notes |
|---:|---|---|---|---|---|
| 1 | DECCKM | Cursor keys use application-mode encoding | Cursor keys use normal-mode encoding | 1/2 | Shared keyboard codec; ANSI/VT52 rules apply |
| 2 | DECANM | ANSI mode | VT52 mode | 1/2 | ANSI/VT52 output parser; VT52 cursor/erase/charset/identification actions; charset soft reset; keyboard mapping |
| 3 | DECCOLM | Switch to 132 columns and clear screen | Switch to 80 columns and clear screen | 1/2 | Gated by mode 40; clear screen, cursor home, origin and margin reset; mode 3 in a multi-parameter command is executed item by item |
| 5 | DECSCNM | Global reverse video | Normal display | 1/2 | Renderer resolves colors by XORing global reverse video and cell SGR reverse-video bit; change triggers full-screen redraw; does not modify screen cell data |
| 6 | DECOM | Origin-relative cursor positioning | Absolute positioning | 1/2 | Origin-relative positioning and margin constraints; performs required homing on set/reset; coordinates with mode 69 |
| 7 | DECAWM | Autowrap at right margin | Truncate at right margin | 1/2 | Shares state with `ENABLE_WRAP_AT_EOL_OUTPUT`; API sync see 2.3 |
| 8 | DECARM | Key repeat enabled | Repeat events filtered | 1/2 | Host keyboard filters repeat events per mode |
| 12 | ATT610 | Cursor blinking | Cursor not blinking | 1/2 | Writes `cursor_state.blinking`; rendering timing reads this state |
| 25 | DECTCEM | Cursor visible | Cursor hidden | 1/2 | Shares canonical state with cursor visibility API; API sync see 2.3 |
| 40 | XTERM allow DECCOLM | Allow mode 3 to switch column mode | Disallow mode 3 column switching | 1/2 | Default off; reset by DECSTR/RIS |
| 47 | Switch to alternate screen (no cursor save) | Switch to alternate screen | Switch back to main screen | Current alternate-screen state | corehost extension; does not save/restore cursor; neither entering nor exiting clears the alternate screen |
| 67 | DECBKM | Backspace sends BS | Backspace sends DEL | 1/2 | Keyboard codec handles BS/DEL, Ctrl inversion, and Alt prefix |
| 69 | DECLRMM | Enable left/right margins | Disable left/right margins | 1/2 | Margin permission, margin clearing, DECSLRM and margin-aware operations; setting resets line display direction; DECSTR/RIS clears margins |
| 80 | DECSDM | Sixel display mode (rule A) | Sixel display mode (rule B) | 1/2 | Two placement/scrolling rules; retains Sixel parsing, decoding, storage, and window rendering |
| 117 | DECECM | Erase/blank fill uses default attributes/colors | Erase/blank fill preserves current colors and clears style/hyperlink | 1/2 | Unified erase path |
| 1000 | VT200 mouse tracking | Enabled (press/release/wheel only) | Disabled | 1/2 | Mutually exclusive with 1002/1003; host VT mouse output supports only SGR (1006) |
| 1002 | Button-event mouse tracking | Enabled (reports motion while button held) | Disabled | 1/2 | Mutually exclusive with 1000/1003; supports deduplication and encoding selection |
| 1003 | Any-event mouse tracking | Enabled (reports all coordinate changes) | Disabled | 1/2 | Mutually exclusive with 1000/1002; supports deduplication and encoding selection |
| 1004 | Focus event mode | Enable focus events | Disable | 1/2 | Non-VT input produces `FOCUS_EVENT`; VT input controlled by this mode for `CSI I/O`; not bound to `ENABLE_WINDOW_INPUT`; lifecycle see 2.3 |
| 1006 | SGR extended mouse encoding | Enable SGR mouse encoding | Disable | 1/2 | Host VT mouse output and terminal SGR mouse input support SGR |
| 1007 | Alternate Scroll | Alternate-screen wheel converted to cursor keys | Disable | 1/2 | Follows mode priority and DECCKM/VT52; independent of input modes such as 2004/1004 |
| 1047 | Switch to alternate screen (clear on exit) | Switch to alternate screen | Switch back to main screen and clear the alternate screen | Current alternate-screen state | corehost extension; does not save/restore cursor; not cleared on entry, cleared on exit |
| 1048 | Save/restore cursor | Execute DECSC | Execute DECRC | 0 | corehost extension; action mode; no persistent mode bit |
| 1049 | Alternate screen (save cursor) | Save cursor and switch to alternate screen | Switch back to main screen and restore cursor | Current alternate-screen state | Handles main/alternate save slots; query derived from current screen state; API screen-switch sync see 2.3 |
| 2004 | Bracketed Paste | Enable bracketed paste | Disable | 1/2 | Window paste is wrapped per VT input, mode, and configuration; ESC is skipped; under VT input, LF→CR and CRLF filtering are handled |
| 2027 | Grapheme Cluster Mode | Does not change configuration | Does not change configuration | 3/4 (derived from session text measurement configuration) | Permanent state; no independent mode bit; query derived from session configuration |
| 9001 | Win32 Input Mode | Enable Win32 input sequence encoding | Disable | 1/2 | Host keyboard generates complete Win32 input sequences; lifecycle see 2.3; application state and transport state are separated |

### 3.2 Modes with Deliberately Limited Support

| Mode | Name | Implemented | Explicit limitation |
|---:|---|---|---|
| 64 | DECPCCM | State and DECRQM query | Does not implement additional pages, active/visible page separation, or multi-page switching; retains one active page and one visible page |
| 66 | DECNKM | State and DECRQM query | Does not implement application-keypad numeric keypad encoding |
| 1005 | UTF-8 mouse encoding | State and DECRQM query | Does not implement UTF-8 mouse |
| 2026 | Synchronized Output | State and DECRQM query | Does not implement local synchronized waiting, deferred commit, or timeout clearing; host rendering does not merge frames per this mode |

### 3.3 Modes Not Locally Implemented by corehost

| Mode | Name | Host mode | ConPTY mode |
|---:|---|---|---|
| Other unregistered numbers | Unrecognized mode | No local effect; query returns 0 | Forwards raw VT and queries verbatim; terminal handles/answers |

### 3.4 Differences from conhost

| Category | Modes |
|---|---|
| Not implemented | 1005, 64, 66, 2026 |
| Implemented | 47, 1047, 1048 |