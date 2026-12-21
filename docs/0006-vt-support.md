# VT Protocol Formats and Support: Windows Terminal, Ghostty, and corehost

## 1. Scope and Reading Conventions

This document lists VT wire formats, their protocol functions, and how three
terminals recognize them. It is a protocol reference, not an implementation
status report.

- For Windows Terminal (WT) and Ghostty, the support columns describe only their
  output parsers: whether a sequence form is recognized and mapped to a
  dedicated command or action. Adapter, renderer, input-encoder, and handler
  behavior is not assessed.
- For corehost, the support column includes parsing and the local state,
  query, or input-protocol behavior that consumes the parsed form.

| Mark | Meaning in Windows Terminal / Ghostty columns | Meaning in corehost column |
|---|---|---|
| Yes | The parser recognizes the form and maps it to a dedicated action. | The form is parsed and locally implemented. |
| Yes (generic) | The parser recognizes the form as a generic command; its parameters are interpreted later. | Not used. |
| Partial | The parser recognizes only some forms or parameter shapes; the cell says which. | Only the listed subset is implemented. |
| No | The parser has no case for this form; it may be ignored or passed through. | The form is not supported. |

A dash (`—`) means that the form is not applicable to that terminal.

DEC private modes are a separate state domain. Their complete corehost catalog
is documented in [0005-dec-private-mode-state.md](0005-dec-private-mode-state.md).

## 2. Wire Forms

VT output uses these sequence envelopes. The parameter bytes `P` are
`0x30`–`0x3F`, intermediate bytes `I` are `0x20`–`0x2F`, and final bytes `F`
are `0x40`–`0x7E`. `;` separates parameters and `:` separates subparameters.

| Form | 7-bit introducer | 8-bit introducer | Structure | Terminator |
|---|---|---|---|---|
| C0 | Single byte `0x00`–`0x1F` | — | No parameters | None |
| ESC | `ESC` | — | `ESC I* F` or an ESC-specific form | Final byte |
| SS3 | `ESC O` | `0x8F` | `F` | Final byte |
| CSI | `ESC [` | `0x9B` | `P* I* F` | Final byte |
| OSC | `ESC ]` | `0x9D` | `Ps ; Pt` | `BEL` or ST |
| DCS | `ESC P` | `0x90` | `P* I* F Pt` | ST |
| APC | `ESC _` | `0x9F` | `Pt` | ST |
| SOS / PM | `ESC X` / `ESC ^` | `0x98` / `0x9E` | `Pt` | ST |

`ST` is the two-byte terminator `ESC \`. OSC may also be terminated by `BEL`.
An ESC, CSI, SS3, or VT52 parameter sequence is a single protocol operation;
C0 controls found inside such an open sequence execute immediately without
ending it, `DEL` is ignored, `CAN` and `SUB` cancel it, and `ESC` starts a new
sequence.

## 3. C0 and C1 Controls

### 3.1 C0 Controls

| Code and name | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `0x05 ENQ` | Enquiry/answerback | Yes: enquiry action | Yes: enquiry command | No: intentionally no answerback |
| `0x07 BEL` | Bell | Yes | Yes | Yes |
| `0x08 BS` | Move cursor one column left | Yes | Yes | Yes |
| `0x09 HT` | Move to the next tab stop | Yes | Yes | Yes |
| `0x0A LF`, `0x0B VT`, `0x0C FF` | Line feed | Yes: one line-feed action | Yes: one line-feed command | Yes: all three are line feeds |
| `0x0D CR` | Move cursor to column 1 | Yes | Yes | Yes |
| `0x0E SO`, `0x0F SI` | Select GL charset G1/G0 | Yes: locking-shift actions | Yes: charset invocation | Yes: output GL shift |
| `0x18 CAN`, `0x1A SUB` | Cancel an open ESC/CSI/SS3/VT52 sequence; ground behavior is terminal-specific | Yes: parser cancellation; SUB is also printable in ground state | Yes: parser cancellation; ground execution is ignored | Yes: cancellation in open sequences; ground no-op |
| `0x00 NUL`, `0x01 SOH`, `0x02 STX`, and other C0 values not listed above | No terminal action | Yes: parser accepts and filters them | Yes: parser accepts and filters them | Yes: no-op |
| `0x7F DEL` | No C0 action | Yes: print action in ground; handler may filter | Yes: print action in ground; handler may filter | Yes: ignored |

`DEL` is terminal-specific because a 96-character graphic set can make `0x7F`
a printable character. WT and Ghostty pass `DEL` to the print path in ground
state; corehost supports only 94-character sets and treats it as a no-op. All
three ignore `DEL` inside an open sequence.

C0 controls in an open ESC, CSI, SS3, or VT52 parameter sequence are handled
as follows:

| Context | WT parser | Ghostty parser | corehost |
|---|---|---|---|
| C0 executes without ending the sequence | Yes | Yes | Yes: BEL/BS/HT/LF/CR/SO/SI execute |
| `DEL` is ignored | Yes | Yes | Yes |
| `CAN`/`SUB` cancel the sequence | Yes | Yes | Yes |
| `ESC` cancels and starts a new sequence | Yes | Yes | Yes |

### 3.2 C1 Controls

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `0x80`–`0x9F` single-byte controls | 8-bit equivalents of the C0/ESC/CSI/OSC/DCS/APC controls; for example `0x9B` is CSI, `0x9D` is OSC, and `0x9C` is ST | Yes: C1 acceptance is selectable | Yes: C1 bytes are parsed directly | No: intentionally unsupported; UTF-8 C1 bytes remain text |

The corehost C1 decision is separate from UTF-8 decoding. A byte in the C1
range is not treated as a control character, so a UTF-8 sequence that contains
such a byte is not split into an 8-bit control sequence.

## 4. ESC Sequences

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `ESC D` / `ESC E` / `ESC M` | Index, next line, reverse index | Yes | Yes | Yes |
| `ESC 6` / `ESC 9` | Back index / forward index | Yes | Yes | No |
| `ESC 7` / `ESC 8` | Save cursor / restore cursor | Yes | Yes | Yes |
| `ESC H` | Set a horizontal tab stop | Yes | Yes | Yes |
| `ESC c` | Reset to initial state | Yes | Yes | Yes |
| `ESC =` / `ESC >` | Application / numeric keypad mode | Yes | Yes | Yes |
| `ESC SP L` / `ESC SP M` / `ESC SP N` | ANSI conformance level 1/2/3 | Yes | No | No |
| `ESC SP 7` / `ESC SP F` / `ESC SP G` | Select C1 acceptance / send 7-bit C1 / send 8-bit C1 | Yes | No | No |
| `ESC % G` | Designate the coding system (UTF-8) | Yes | No | No |
| `ESC ( ) * +` / `ESC - . /` followed by a designator | Designate G0–G3 94-character sets / 96-character sets | Yes: both forms | Partial: G0–G3, ASCII/British/DEC line drawing | Partial: G0–G3, ASCII and DEC line drawing |
| `ESC # 3` / `# 4` / `# 5` / `# 6` | Double-height top, double-height bottom, single-width, double-width line | Yes | No | Yes |
| `ESC # 8` | Screen alignment pattern (DECALN) | Yes | Yes | Yes |
| `ESC N` / `ESC O` | Single shift G2 / G3 | Yes | Yes | Partial: `ESC N` parsed with no effect; `ESC O` is an input SS3 prefix |
| `ESC n` / `ESC o` | GL locking shift to G2 / G3 | Yes | Yes | Yes: GL shifts |
| `ESC ~` / `ESC }` / `ESC \|` | GR locking shift to G1 / G2 / G3 | Yes | Yes | No |
| `ESC V` / `ESC W` | Start / end guarded area | No | Yes | No |
| `ESC Z` | Identify device | Yes: primary device-attributes request | Yes: primary device-attributes request | Partial: VT52 identification only |
| VT52 forms: `ESC A/B/C/D/F/G/H/I/J/K/Y/Z` and `ESC <` | VT52 cursor, erase, keypad, identify, and exit forms | Yes: VT52 mode | No | Yes: VT52 mode subset |

The `ESC # 3/4/5/6` forms are line-rendition attributes, while `ESC # 8` fills
the screen with `E` and resets the cursor and margins. Corehost models the
line-rendition flags but does not render the double-width/double-height rows
locally.

## 5. CSI Sequences

### 5.1 Cursor Movement and Cursor State

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `CSI Ps A` / `B` / `C` / `D` | Cursor up / down / right / left | Yes | Yes | Yes |
| `CSI Ps E` / `F` | Cursor next line / previous line | Yes | Yes | Yes |
| `CSI Ps G` / `CSI Ps \`` | Cursor horizontal absolute / horizontal position absolute | Yes | Yes | Partial: `CSI Ps G` only |
| `CSI Ps d` | Vertical position absolute | Yes | Yes | Yes |
| `CSI Ps a` / `e` | Horizontal / vertical position relative | Yes | Yes | No |
| `CSI Pl ; Pc H` / `f` | Cursor position / horizontal vertical position | Yes | Yes | Yes |
| `CSI [Pl ; Pr] s` / `CSI u` | DECSLRM or ANSI save cursor / ANSI restore cursor | Yes: `s` is DECSLRM and `u` restores | Yes: `s` is ambiguous DECSLRM/save; `u` restores | Yes: `s` is DECSLRM when mode 69 is on and save when off; `u` restores |
| `CSI Ps SP q` | Cursor style (DECSCUSR) | Yes | Yes | Yes |

The `CSI Ps SP q` sequence carries a space intermediate byte before its final
`q`. Cursor save/restore also exists as `ESC 7` and `ESC 8`; that form is
listed with the ESC sequences. Private mode 1048 saves and restores the cursor
as a mode operation and is not repeated here.

### 5.2 Editing, Erasing, Scrolling, Tabs, and Margins

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `CSI Ps @` / `P` / `X` | Insert character / delete character / erase character | Yes | Yes | Yes |
| `CSI Ps L` / `M` | Insert line / delete line | Yes | Yes | Yes |
| `CSI Ps S` / `T` | Scroll up / scroll down | Yes | Yes | Yes |
| `CSI Ps J` / `CSI ? Ps J` | Erase display / selective erase display | Yes | Yes | Yes: ED modes 0–3; DECSED selectively erases unprotected cells |
| `CSI Ps K` / `CSI ? Ps K` | Erase line / selective erase line | Yes | Yes | Yes: EL modes 0–2; DECSEL selectively erases unprotected cells |
| `CSI Ps b` | Repeat the preceding character (REP) | Yes | Yes | Yes |
| `CSI Ps r` | Set top and bottom scrolling margins (DECSTBM) | Yes | Yes | Yes |
| `CSI Pl ; Pr s` | Set left and right margins (DECSLRM) | Yes | Yes | Partial: requires mode 69; otherwise interpreted as cursor save |
| `CSI Ps I` / `Z` / `g` | Forward tab / backward tab / tab clear | Yes | Yes | Yes |
| `CSI ? 5 W` | Set tab stops every eight columns (DECST8C) | Yes | Yes | No |
| `CSI Ps ' }` / `' ~` | Insert columns / delete columns | Yes | Yes | Yes |
| `CSI Ps U` / `V` and `CSI Ps SP P/Q/R` | Next/preceding page and page position/relative/back | Yes | No | No |
| `CSI Ps " q` | Set character protection (DECSCA) | Yes | Yes | Yes |
| Rectangular area: `CSI ... $ r/$t/$v/$x/$z/${`, `CSI ... * x/* y` | Change/reverse/copy/fill/erase/select attributes, checksum and report rectangular areas | Yes | No | No |

The parameterless `CSI s` case is inherently ambiguous in VT: it is either a
left/right margin operation or the ANSI save-cursor operation, depending on the
mode-69 state. The table records the parser action where the parser makes a
choice; a row labeled `Partial` identifies a state-dependent or subset
implementation.

### 5.3 SGR

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `CSI Ps;... m` with basic SGR parameters | Reset, bold/dim, italic, underline, blink, inverse, conceal, strike | Yes (generic SGR) | Yes | Yes |
| `SGR 30–37`, `40–47`, `90–97`, `100–107` | 16-color foreground/background | Yes (generic SGR) | Yes | Yes |
| `SGR 38;5;n` / `48;5;n` | 256-color foreground/background | Yes (generic SGR) | Yes | Yes |
| `SGR 38;2;r;g;b` / `48;2;r;g;b` | 24-bit foreground/background | Yes (generic SGR) | Yes | Yes |
| `SGR 39` / `49` | Default foreground/background | Yes (generic SGR) | Yes | Yes |
| `SGR 4:x`, `58`, `59`, `53`, `55` | Underline style, underline color, overline | Yes (generic SGR) | Yes | Yes |
| `SGR 10–19` | Font selection | Yes (generic SGR) | Yes | No |
| `SGR 38:2:...` / `48:2:...` | Colon-form extended color | Yes (generic SGR) | Yes | No |
| `CSI # p` / `# q` / `# {` / `# }` | XT push/pop SGR aliases | Yes | No | No |

The WT parser treats all accepted SGR parameters as one SGR command; the
distinction between generic acceptance and actual attribute rendering is
outside the parser-only scope of this document.

### 5.4 Modes, Queries, and Reports

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `CSI Ps h` / `CSI Ps l` | ANSI set/reset mode (SM/RM) | Yes | Yes | Partial: ANSI modes 4 and 20 |
| `CSI ? Ps h` / `CSI ? Ps l` | DEC private set/reset mode (DECSET/DECRST) | Yes | Yes | Yes: per the private-mode catalog in the 0005 document |
| `CSI Ps $ p` | ANSI mode request (DECRQM) | Yes | Yes | Partial: ANSI modes 4 and 20 |
| `CSI ! p` | Soft terminal reset (DECSTR) | Yes | Yes | Yes |
| `CSI ? Ps $ p` | DEC private mode request | Yes | Yes | Yes: per the private-mode catalog |
| `CSI 5 n` / `CSI 6 n` | Operating status / cursor position report | Yes | Yes | Yes |
| `CSI ? 6 n` | Extended cursor position report | Yes | Yes | Yes |
| `CSI Ps c` / `CSI > c` / `CSI = c` | Primary / secondary / tertiary device attributes | Yes | Yes | Yes |
| `CSI Ps x` | Request terminal parameters (DECREQTPARM) | Yes | No | No |
| `CSI $ u`, `CSI $ w`, `CSI & u`, `CSI * x`, `CSI * y` | Terminal state/presentation reports, user-preference query, attribute-change extent, and checksum request | Yes | No | No |
| `CSI > [Ps] q` | Report terminal version (XTVERSION) | No | Yes | Yes |

The corehost private-mode catalog, including its set/reset/query semantics and
host-versus-ConPTY behavior, is documented separately; it is not duplicated in
this table.

### 5.5 Window Operations (XTWINOPS)

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `CSI 1 t` / `CSI 2 t` | De-iconify / iconify window | Yes (generic) | No | Yes |
| `CSI 7 t` | Refresh window | Yes (generic) | No | No |
| `CSI 8 ; rows ; cols t` | Resize text area in characters | Yes (generic) | Yes | Yes |
| `CSI 14 t` | Report text area size in pixels | Yes (generic) | Yes | Yes |
| `CSI 16 t` | Report character cell size in pixels | Yes (generic) | Yes | Yes |
| `CSI 18 t` | Report text area size in characters | Yes (generic) | Yes | Yes |
| `CSI 19 t` | Report screen size in characters | Yes (generic) | Yes | No |
| `CSI 21 t` | Report window title | Yes (generic) | Yes | No |
| `CSI 22 t` / `CSI 23 t` | Push / pop window title | Yes (generic) | Yes | No |

The WT parser recognizes `CSI ... t` as a generic window-manipulation command
and does not classify each operation. The per-operation cells in this table
therefore distinguish Ghostty and corehost; the WT cell is `Yes (generic)`
wherever the window-manipulation parser accepts the operation form.

### 5.6 Keyboard Protocol Control

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `CSI = flags ; mode u` | Kitty keyboard set/replace protocol flags | Yes | Yes | Partial: only flag 1 (`disambiguate`) is supported; other flags are ignored |
| `CSI ? u` | Kitty keyboard query | Yes | Yes | Yes: reports the active flag-1 state |
| `CSI > flags u` | Kitty keyboard push flags | Yes | Yes | Yes: flag-1 stack |
| `CSI < count u` | Kitty keyboard pop flags | Yes | Yes | Yes: flag-1 stack |
| `CSI > Ps [; mode] m` | ModifyOtherKeys mode | No | Yes | No |

The Kitty keyboard commands configure the input encoder; they are parsed on the
output side. Input key encodings and event-report sequences are not separate
output-parser commands and are not included in these tables.

## 6. OSC Sequences

OSC uses `ESC ]` or `0x9D`, followed by a decimal command number, an optional
`;` and payload, and either `BEL` or ST. The command number selects the
function; the payload syntax is command-specific.

### 6.1 Titles, Paths, and Hyperlinks

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `OSC 0 ; text` / `OSC 2 ; text` | Set icon/window title / set window title | Yes | Yes | Yes |
| `OSC 1 ; text` | Set icon title | Yes | Yes | No |
| `OSC 7 ; file:///...` | Set current working directory URI | Yes | Yes | Yes: local `file:///` path decoding |
| `OSC 8 ; params ; URI` | Open hyperlink; `OSC 8 ; ;` closes it | Yes | Yes | Yes |
| `OSC 3 ; ...` | Window property | Yes: parser action | No | No |

OSC 7 in corehost is a local notification operation, not a remote-host fetch:
non-local URLs are rejected, and a valid local URI updates the working
directory state.

### 6.2 Colors

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `OSC 4 ; index ; spec` | Set/query indexed palette colors | Yes | Yes | Partial: 16 indexed colors; set and query |
| `OSC 5 ; spec` | Set/query special color | No | Yes | No |
| `OSC 10 ; spec` | Set/query foreground color | Yes | Yes | Yes |
| `OSC 11 ; spec` | Set/query background color | Yes | Yes | Yes |
| `OSC 12 ; spec` | Set/query cursor color | Yes | Yes | Yes |
| `OSC 13`–`19` | Set/query dynamic colors | Partial: WT parser accepts 17 only | Yes | No |
| `OSC 104` / `OSC 105` | Reset palette color(s) / reset special color | Partial: WT parser accepts 104 | Yes | Partial: 104 only |
| `OSC 110`–`119` | Reset dynamic colors | Partial: WT parser accepts 110–112 and 117 | Yes | Partial: 110–112 |
| `OSC 21 ; ...` | Kitty color stack protocol | No | Yes | No |

### 6.3 Clipboard, Notifications, Prompt Markers, and Application Extensions

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `OSC 52 ; selection ; base64` | Clipboard read/write | Yes | Yes | Partial: `c`/default selection only; read query and write |
| `OSC 9 ; text` | Desktop notification / ConEmu extension | Yes | Yes | Partial: desktop notification |
| `OSC 777 ; notify ; title ; body` | rxvt desktop notification | Yes | Yes | Partial: the `notify` action only |
| `OSC 99 ; ...` | Kitty desktop notification | No | Yes | No |
| `OSC 133 ; ...` | Semantic prompt markers | Yes | Yes | Partial: A/B/C/D markers |
| `OSC 633 ; ...` | VS Code shell integration | Yes | No | No |
| `OSC 1337 ; ...` | iTerm2 application extensions | Yes | Yes | No |
| `OSC 7501 ; ...` | Program status | No | Yes | No |
| `OSC 3008 ; ...` | Hierarchical context | No | Yes | No |
| `OSC 9001 ; ...` | Windows Terminal application action | Yes: WTAction | No | No: unknown; corehost's mode 9001 is the separate Win32 input mode |
| `OSC 22 ; ...` | Mouse shape | No | Yes | No |
| `OSC 66 ; ...` | Kitty text sizing | No | Yes | No |
| `OSC 72 ; ...` | Kitty drag and drop | No | Yes | No |

`OSC 9001` is a Windows Terminal-specific action extension, not a VT standard.
The WT parser emits a WTAction; the corehost parser has no case for this OSC.
Corehost's `9001` support is private mode 9001 (Win32 input mode), which is a
different protocol from `OSC 9001`.

## 7. DCS and Other String Envelopes

DCS carries a parameter/intermediate/final command followed by a string body.
The final command selects the decoder; the body ends at ST.

### 7.1 DCS Commands

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `DCS P... q ... ST` | Sixel graphics | Yes | No | Yes: decode, placement, and local image storage |
| `DCS { ... ST` | DECDLD downloadable character set | Yes | No | No |
| `DCS ! z ... ST` | DECDMAC macro definition | Yes | No | No |
| `DCS ! u ... ST` | DECAUPSS user-preferred supplemental set | Yes | No | No |
| `DCS $ q Pt ST` | DECRQSS setting query | Yes: generic DCS query | Yes | Yes: SGR, top/bottom margins, left/right margins, cursor style |
| `DCS + q Pt ST` | XTGETTCAP capability query | No | Yes | Yes: `TN`, `Co`, `colors`, and `RGB`; per-key success/failure replies |
| `DCS $ p ... ST` / `DCS $ t ... ST` | DECRSTS / DECRSPS state restore | Yes | No | No |
| `DCS 1000 p ... ST` | tmux control mode | No | Yes | No |

### 7.2 APC, SOS, and PM String Envelopes

| Format | Function | WT parser | Ghostty parser | corehost |
|---|---|---|---|---|
| `APC G ... ST` | Kitty graphics protocol | No: string pass-through only | Yes | Partial: image-id/placement/size metadata; no pixel decoding |
| `APC ... ST` | Glyph protocol | No | Yes | No |
| `SOS` (`ESC X`), `PM` (`ESC ^`), `APC` (`ESC _`) strings | Application-specific string envelopes | Yes: pass-through string | Yes | Partial: SOS and APC envelopes accepted; PM not recognized |

An APC string can carry an application protocol selected by its leading byte.
The envelope itself is not a graphics implementation; Kitty graphics requires
the `G` protocol and its payload structure.

Only OSC accepts `BEL` as an alternative terminator. DCS, APC, SOS, and PM
strings terminate with ST; a `BEL` byte inside one of these envelopes is not a
terminator.

## 8. Input-Side Protocols

Focus reports, mouse reports, Win32 input-mode events, application cursor and
keypad key sequences, and Kitty key encodings are terminal-generated input
events, not output-parser commands. Their encoder behavior is outside the
parser-only comparison in this document. The output-side commands that select
these modes are covered by the private-mode catalog in
[0005-dec-private-mode-state.md](0005-dec-private-mode-state.md); the output-side
Kitty and ModifyOtherKeys controls are listed in Section 5.6.
