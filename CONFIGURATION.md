# CoreHost Configuration Reference

CoreHost reads its configuration from the current user's registry key:

```
HKEY_CURRENT_USER\Software\CoreHost
```

Each entry below is a **value name** inside that key. Names may contain dots
(for example `console.initial_cols`); dots are part of the value name, not
registry subkeys.

## Value encoding

| Reader | Accepted registry types | Notes |
|---|---|---|
| enumeration | `REG_DWORD` or `REG_SZ` | DWORD holds the numeric enum value, string holds the documented name |
| boolean | `REG_DWORD` or `REG_SZ` | DWORD `0` = false, any non-zero = true; string must be a decimal number |
| dword | `REG_DWORD` or `REG_SZ` | `REG_SZ` must be decimal digits |
| signed | `REG_DWORD` or `REG_SZ` | the DWORD bits are reinterpreted as `int32` |
| float32 | `REG_DWORD` or `REG_SZ` | the DWORD bits are the IEEE-754 binary32 bits; a plain decimal string is **not** a float |
| color | `REG_DWORD` | `0x00RRGGBB` |
| text | `REG_SZ` | UTF-16 string |
| exit policy | `REG_DWORD` or `REG_SZ` | DWORD is a bit mask; string is `\|`-separated names |

Invalid or unreadable values are ignored and the built-in default is kept.
CoreHost never fails to start because of a bad configuration value.

---

# Console

## text_measurement

- **Implemented**: Yes
- **Value name**: `console.text_measurement`
- **Type**: enumeration (string)
- **Allowed values**: `console`, `graphemes`, `wcswidth`
- **Default**: `graphemes`

Chooses how the width of a cell is measured. `console` uses the legacy
console rules, `graphemes` uses the Unicode rules, `wcswidth` uses the
POSIX rules.

## start_acp

- **Implemented**: Yes
- **Value name**: `console.start_acp`
- **Type**: dword
- **Allowed values**: a valid Windows code page number (for example `65001`, `437`, `936`)
- **Default**: `65001`

Initial console code page.

## initial_cols

- **Implemented**: Yes
- **Value name**: `console.initial_cols`
- **Type**: dword
- **Allowed values**: `1` .. `32767`
- **Default**: `120`

Initial number of columns for a window that has no saved size. Values above
`32767` are rejected by an assertion because the size is passed as a `short`.

## initial_rows

- **Implemented**: Yes
- **Value name**: `console.initial_rows`
- **Type**: dword
- **Allowed values**: `1` .. `32767`
- **Default**: `30`

Initial number of rows. Same `short` limit as `console.initial_cols`.

## ambiguous_is_wide

- **Implemented**: Yes
- **Value name**: `console.ambiguous_is_wide`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Treat East Asian Ambiguous characters as two cells wide.

---

# Color

## dark_light

- **Implemented**: Yes
- **Value name**: `color.dark_light`
- **Type**: enumeration (string)
- **Allowed values**: `light`, `dark`, `auto`
- **Default**: `auto`

Theme selection. `auto` follows the Windows theme color.

## light.*

- **Implemented**: Yes (partially; see notes)
- **Value name**: `color.light.foreground`, `color.light.background`,
  `color.light.selection_background`, `color.light.underline`,
  `color.light.cursor`, `color.light.hyperlink`, `color.light.scrollbar`,
  `color.light.scrollbar_background`,
  `color.light.selection_foreground`, `color.light.cursor_text`,
  `color.light.faint_opacity`, `color.light.palette.faint`,
  `color.light.palette.ansi.<name>`
- **Type**: color for `*_background`/`foreground`/`underline`/`cursor`/`hyperlink`/`scrollbar*`;
  enumeration for `selection_foreground` (`background`, `reverse`) and
  `cursor_text` (`background`, `reverse`); float32 for `faint_opacity`;
  enumeration for `palette.faint` (`blend_background`, `alpha`);
  color for `palette.ansi.<name>`
- **Allowed values**: colors are `0x00RRGGBB`; `<name>` is one of
  `black`, `red`, `green`, `yellow`, `blue`, `magenta`, `cyan`, `white`,
  `bright_black`, `bright_red`, `bright_green`, `bright_yellow`,
  `bright_blue`, `bright_magenta`, `bright_cyan`, `bright_white`
- **Default**: the built-in One Half Light scheme

The light palette is read and used when the light scheme is active.
`palette.faint` is parsed but has no rendering effect yet.

## dark.*

- **Implemented**: Yes (partially; see notes)
- **Value name**: same suffix list as `color.light.*`, prefixed with `color.dark.`
- **Type**: same as `color.light.*`
- **Allowed values**: same as `color.light.*`
- **Default**: the built-in Campbell scheme

Same semantics as `color.light.*`, used for the dark scheme.

---

# Background

## image

- **Implemented**: No (read only)
- **Value name**: `background.image`
- **Type**: text
- **Allowed values**: a file path

Parsed but no background image is drawn.

## image_opacity

- **Implemented**: No (read only)
- **Value name**: `background.image_opacity`
- **Type**: float32
- **Allowed values**: `0.0` .. `1.0` (bit-cast from a DWORD)

Parsed but unused.

## scope

- **Implemented**: Yes
- **Value name**: `background.scope`
- **Type**: enumeration (string)
- **Allowed values**: `all`, `title`, `content`
- **Default**: `all`

Where the transparent background applies. The effective scope is the narrower
of `background.scope` and `window.backdrop_scope`.

---

# Cursor

## style

- **Implemented**: No (VS Code style stored, reserved)
- **Value name**: `cursor.style`
- **Type**: enumeration (string)
- **Allowed values**: `automatic`, `beam`, `block`, `underline`, `double_underline`, `hollow_block`, `vintage`
- **Default**: `automatic`

Stored in the configuration; the cursor shape currently comes from the
console state/profile, not from this value.

## blink

- **Implemented**: Yes
- **Value name**: `cursor.blink`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Enable cursor blinking.

## blink_rate

- **Implemented**: Yes
- **Value name**: `cursor.blink_rate`
- **Type**: dword
- **Allowed values**: `0` .. `4294967295` milliseconds; `0` disables blinking
- **Default**: `530`

Blink interval in milliseconds.

---

# Font

## family_fallback_list

- **Implemented**: Yes
- **Value name**: `font.family_fallback_list`
- **Type**: text
- **Allowed values**: `|`-separated font family names, at most 12 entries
- **Default**: `Cascadia Mono`

Family list registered as the DirectWrite fallback chain.

## family_fallback_list.<family>.range_first / range_last

- **Implemented**: Yes
- **Value name**: `<family>.range_first`, `<family>.range_last`
- **Type**: dword
- **Allowed values**: Unicode code points `0` .. `0x10FFFF`
- **Default**: `0` / `0x10FFFF`

Unicode range assigned to that fallback family.

## size

- **Implemented**: Yes
- **Value name**: `font.size`
- **Type**: float32
- **Allowed values**: sensible DIP size (for example `8.0` .. `72.0`)

Font size in DIP, bit-cast from a DWORD.

## lang_id

- **Implemented**: Yes
- **Value name**: `font.lang_id`
- **Type**: string
- **Allowed values**: BCP-47 locale name, for example `en-US`
- **Default**: empty

Locale name passed to `IDWriteFactory6::CreateTextFormat` as `localeName`. Empty keeps the current DirectWrite default behavior.

## variation[.weight | .width | .italic | .slant | .optical_size]

- **Implemented**: Yes
- **Value name**: `font.variation.weight`, `font.variation.width`,
  `font.variation.italic`, `font.variation.slant`, `font.variation.optical_size`
- **Type**: float32
- **Allowed values**: font specific; typical weight `100` .. `900`
- **Default**: weight `400`, width `100`, italic `0`, slant `0`, optical size `16`

Variable-font axis values for the normal style.

## variation_bold.\*, variation_italic.\*, variation_bold_italic.\*

- **Implemented**: Yes
- **Value name**: `font.variation_bold.weight` (and the other four axes),
  `font.variation_italic.*`, `font.variation_bold_italic.*`
- **Type**: float32
- **Allowed values**: same as `font.variation.*`
- **Default**: weight `700` for the bold lists, italic `1` for the italic lists

Axis values for bold, italic and bold-italic.

## color_emoji_enable

- **Implemented**: Yes
- **Value name**: `font.color_emoji_enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Render color emoji glyphs.

---

# Text

## bold_is_bright

- **Implemented**: Yes
- **Value name**: `text.bold_is_bright`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Render bold text with the bright variant of its color.

## underline_style

- **Implemented**: Yes
- **Value name**: `text.underline_style`
- **Type**: enumeration (string)
- **Allowed values**: `none`, `single`, `double`, `curl`, `dotted`, `dashed`
- **Default**: `single`

Underline rendering. `curl` is currently approximated by a solid line.

## strikethrough_style

- **Implemented**: Yes
- **Value name**: `text.strikethrough_style`
- **Type**: enumeration (string)
- **Allowed values**: `none`, `single`, `double`
- **Default**: `single`

Strikethrough rendering.

## blink_enable

- **Implemented**: Yes
- **Value name**: `text.blink_enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Allow blinking text.

---

# Mouse

## hide_while_typing

- **Implemented**: No (read only)
- **Value name**: `mouse.hide_while_typing`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but the mouse pointer is not hidden while typing.

## shift_capture

- **Implemented**: No (read only)
- **Value name**: `mouse.shift_capture`
- **Type**: enumeration (string)
- **Allowed values**: `never` (alias `false`), `always` (alias `true`), `shift`
- **Default**: `shift`

Parsed but not consulted by the input path.

## scroll_multiplier

- **Implemented**: No (read only)
- **Value name**: `mouse.scroll_multiplier`
- **Type**: dword
- **Allowed values**: `1` .. `4294967295` lines per notch
- **Default**: `3`

Parsed but the wheel handler uses a fixed step.

## selection_mode

- **Implemented**: No (read-only)
- **Value name**: `mouse.selection_mode`
- **Type**: enumeration (string)
- **Allowed values**: `line`, `block`, `disable`
- **Default**: `line`

Parsed but selection behavior is currently fixed.

## selection_copy_on_select

- **Implemented**: No (read only)
- **Value name**: `mouse.selection_copy_on_select`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but selection is not copied automatically.

## selection_double_click

- **Implemented**: Yes
- **Value name**: `mouse.selection_double_click`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Enable double-click word selection in QuickEdit. When disabled, the second click starts a normal selection and the click count still advances for triple-click.

## selection_triple_click

- **Implemented**: Yes
- **Value name**: `mouse.selection_triple_click`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Enable triple-click line selection in QuickEdit. Triple-click is evaluated independently of the double-click action. When disabled, the third click starts a normal selection.

## selection_trim_block

- **Implemented**: No (read only)
- **Value name**: `mouse.selection_trim_block`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but not consulted.

## right_click_action

- **Implemented**: Yes
- **Value name**: `mouse.right_click_action`
- **Type**: enumeration (string)
- **Allowed values**: `automatic`, `copy`, `paste`, `none`
- **Default**: `automatic`

- `automatic`: copies and clears the selection when one exists, otherwise pastes.
- `copy`: copies and clears the selection when one exists, otherwise does nothing.
- `paste`: always pastes.
- `none`: does nothing.

Copy actions capture the selection before clearing it, so the copied text remains
the full selected content.

## middle_click_paste

- **Implemented**: Yes
- **Value name**: `mouse.middle_click_paste`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Middle button pastes the clipboard.

## selection_auto_scroll_interval_ms

- **Implemented**: Yes
- **Value name**: `mouse.selection_auto_scroll_interval_ms`
- **Type**: dword
- **Allowed values**: milliseconds, `0` .. `4294967295`
- **Default**: `40`

Repeat interval in milliseconds for automatic scrolling while dragging a QuickEdit text selection. The first step toward the edge is immediate; subsequent steps occur at this interval and move one row each. A value of 0 disables automatic scrolling, including the initial step.

## selection_auto_scroll_edge_rows

- **Implemented**: Yes
- **Value name**: `mouse.selection_auto_scroll_edge_rows`
- **Type**: dword
- **Allowed values**: `0` .. `4294967295` rows
- **Default**: `1`

Number of visible rows at the top and bottom that trigger automatic scrolling while dragging a QuickEdit text selection. The pointer also triggers scrolling when it leaves the client area while the left button is captured. Scrolling moves toward the pointer side, is disabled on the alternate screen, and the effective edge band is capped at half the viewport height. A value of 0 disables automatic scrolling.

---

# Clipboard

## read_policy

- **Implemented**: Yes
- **Value name**: `clipboard.read_policy`
- **Type**: enumeration (string)
- **Allowed values**: `deny`, `allow`
- **Default**: `allow`

Controls pasting from the clipboard.

## write_policy

- **Implemented**: Yes
- **Value name**: `clipboard.write_policy`
- **Type**: enumeration (string)
- **Allowed values**: `deny`, `allow`
- **Default**: `allow`

Controls copying to the clipboard.

## selection_policy

- **Implemented**: No (read only)
- **Value name**: `clipboard.selection_policy`
- **Type**: enumeration (string)
- **Allowed values**: `deny`, `allow`
- **Default**: `deny`

Reserved for PRIMARY-selection style behavior; only parsed today.

## paste_max_size

- **Implemented**: Yes
- **Value name**: `clipboard.paste_max_size`
- **Type**: dword
- **Allowed values**: bytes, `0` means "screen cell capacity"
- **Default**: `0`

Upper bound for a paste; larger pastes are rejected.

## copy_format

- **Implemented**: No (read only)
- **Value name**: `clipboard.copy_format`
- **Type**: enumeration (string)
- **Allowed values**: `text`, `html`, `rtf`
- **Default**: `text`

Parsed but copy always writes plain text.

## copy_line_ending

- **Implemented**: Yes
- **Value name**: `clipboard.copy_line_ending`
- **Type**: enumeration (string)
- **Allowed values**: `crlf`, `lf`
- **Default**: `crlf`

Line ending used when copying.

## large_paste_warning

- **Implemented**: No (read only)
- **Value name**: `clipboard.large_paste_warning`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but no warning dialog is shown.

## multi_line_paste_confirm

- **Implemented**: No (read only)
- **Value name**: `clipboard.multi_line_paste_confirm`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but no confirmation dialog is shown.

## bracketed_paste_enable

- **Implemented**: Yes
- **Value name**: `clipboard.bracketed_paste_enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Use bracketed paste sequences when the application enabled them.

---

# Hyperlink

## enable

- **Implemented**: No (read only)
- **Value name**: `hyperlink.enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Parsed but the hyperlink pipeline does not read it yet.

## underline_style

- **Implemented**: No (read only)
- **Value name**: `hyperlink.underline_style`
- **Type**: enumeration (string)
- **Allowed values**: `none`, `single`, `double`, `dotted`, `dashed`
- **Default**: `single`

Parsed but unused.

## open_policy

- **Implemented**: No (read only)
- **Value name**: `hyperlink.open_policy`
- **Type**: enumeration (string)
- **Allowed values**: `allow`, `deny`
- **Default**: `allow`

Parsed but unused.

## ctrl_click

- **Implemented**: No (read only)
- **Value name**: `hyperlink.ctrl_click`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Parsed but unused.

## modifier

- **Implemented**: No (read only)
- **Value name**: `hyperlink.modifier`
- **Type**: enumeration (string)
- **Allowed values**: `none`, `control`, `alt`, `shift`
- **Default**: `control`

Parsed but unused.

---

# Title

## force_corehost

- **Implemented**: Yes
- **Value name**: `title.force_corehost`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Keep the console title instead of following the client title.

---

# Window

## launch_mode

- **Implemented**: Yes (read; maximized/fullscreen applied at startup)
- **Value name**: `window.launch_mode`
- **Type**: enumeration (string)
- **Allowed values**: `automatic` (alias `default`), `maximized`, `fullscreen`
- **Default**: `automatic`

Initial window state.

## position_x / position_y

- **Implemented**: Yes
- **Value name**: `window.position_x`, `window.position_y`
- **Type**: signed
- **Allowed values**: `-2147483648` .. `2147483647` pixels
- **Default**: `0` / `0` (only used when the launcher supplies a position)

Initial window position.

## shadow

- **Implemented**: Yes
- **Value name**: `window.shadow`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Show the window shadow. When false, DWM non-client rendering is disabled.

## allow_move_resize

- **Implemented**: No (read only)
- **Value name**: `window.allow_move_resize`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Parsed but window sizing constraints are not derived from it.

## backdrop

- **Implemented**: Yes
- **Value name**: `window.backdrop`
- **Type**: enumeration (string)
- **Allowed values**: `none`, `mica`, `mica_alt`, `acrylic`
- **Default**: `none`

DWM system backdrop. Requires Windows 11 22H2 or later; `mica_alt` maps to
`DWMSBT_TABBEDWINDOW`.

## backdrop_scope

- **Implemented**: Yes
- **Value name**: `window.backdrop_scope`
- **Type**: enumeration (string)
- **Allowed values**: `all`, `title`, `content`
- **Default**: `all`

Where the backdrop is allowed to show through.

## opacity

- **Implemented**: Yes
- **Value name**: `window.opacity`
- **Type**: dword
- **Allowed values**: `0` .. `255`; values above `255` are ignored
- **Default**: `255`

Layered-window alpha. `255` means fully opaque.

## opacity_scope

- **Implemented**: Yes (only `all` applies)
- **Value name**: `window.opacity_scope`
- **Type**: enumeration (string)
- **Allowed values**: `all`, `title`, `content`
- **Default**: `all`

Scope of `window.opacity`. Windows only exposes whole-window layered alpha, so
`title` and `content` currently leave the window fully opaque instead of
fading the title bar as well.

## scrollbar

- **Implemented**: Yes
- **Value name**: `window.scrollbar`
- **Type**: enumeration (string)
- **Allowed values**: `auto_hide`, `always`
- **Default**: `auto_hide`

Scrollbar visibility.

## exit_policy

- **Implemented**: Yes
- **Value name**: `window.exit_policy`
- **Type**: exit policy
- **Allowed values**: names `none`, `open_always`, `open_on_error`,
  `open_on_readed_input`, combined with `|` or `,`; or a DWORD bit mask of the
  same flags:
  `none` = `0`, `open_always` = `1`, `open_on_error` = `2`,
  `open_on_readed_input` = `4` (for example `6` = `open_on_error|open_on_readed_input`)
- **Default**: `open_on_error|open_on_readed_input` (DWORD `6`)

When the window stays open after the client exits.

---

# Scrollback

## lines

- **Implemented**: Yes
- **Value name**: `scrollback.lines`
- **Type**: signed
- **Allowed values**: `0` .. `2147483647` lines
- **Default**: `3000`

Scrollback capacity.

## smooth

- **Implemented**: No (read only)
- **Value name**: `scrollback.smooth`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but scrolling is expressed by the animation duration only.

## scroll_on_output

- **Implemented**: No (read only)
- **Value name**: `scrollback.scroll_on_output`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Parsed but unused.

## scroll_to_bottom_on_input

- **Implemented**: No (read only)
- **Value name**: `scrollback.scroll_to_bottom_on_input`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Parsed but unused.

## animation_duration

- **Implemented**: No (read only)
- **Value name**: `scrollback.animation_duration`
- **Type**: dword
- **Allowed values**: milliseconds, `0` .. `4294967295`
- **Default**: `0`

Parsed but no scroll animation runs.

## width

- **Implemented**: No (read only)
- **Value name**: `scrollback.width`
- **Type**: float32
- **Allowed values**: DIP width, bit-cast from a DWORD
- **Default**: `16.0`

Parsed but unused.

---

# Bell

## mode

- **Implemented**: Yes
- **Value name**: `bell.mode`
- **Type**: enumeration (string)
- **Allowed values**: `none`, `auditory`, `visual`, `window`, `taskbar`
- **Default**: `visual`

How the terminal bell is delivered.

---

# Notification

## enable

- **Implemented**: Yes
- **Value name**: `notification.enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Enables OSC 9/777 desktop notifications. Delivery also requires
`notification.policy` to be `allow`.

## policy

- **Implemented**: Yes
- **Value name**: `notification.policy`
- **Type**: enumeration (string)
- **Allowed values**: `deny`, `allow`
- **Default**: `deny`

Controls whether OSC 9/777 notifications may be shown.

## sound

- **Implemented**: Yes
- **Value name**: `notification.sound`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Controls whether the toast notification plays the system sound.

## only_when_unfocused

- **Implemented**: Yes
- **Value name**: `notification.only_when_unfocused`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Suppresses OSC 9/777 notifications while the corehost window is focused.

---

# Progress

## display

- **Implemented**: No (read only)
- **Value name**: `progress.display`
- **Type**: enumeration (string)
- **Allowed values**: `none`, `tab`, `taskbar`
- **Default**: `none`

Parsed but no progress is displayed.

## allow_program

- **Implemented**: No (read only)
- **Value name**: `progress.allow_program`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but unused.

---

# Launch

## default_shell_path

- **Implemented**: Yes
- **Value name**: `launch.default_shell_path`
- **Type**: text
- **Allowed values**: a Windows command line: an executable path, or an executable path with arguments; empty means "not configured"
- **Default**: empty

Command launched when CoreHost opens a new window. The value is passed as the process command line; it is not automatically quoted. If the executable path contains spaces, wrap it in double quotes. For example, `"C:\Program Files\PowerShell\7\pwsh.exe"` or `"C:\Program Files\PowerShell\7\pwsh.exe" -NoLogo`. An unquoted executable path containing spaces is invalid.

When it is empty, corehost looks for whether the pwsh.exe app execution alias exists, which is provided by the PowerShell MSIX package, then looks for Windows PowerShell 5.1's powershell.exe, and finally uses cmd.exe. These shells are launched by absolute path.

## default_shell_title

- **Implemented**: Yes
- **Value name**: `launch.default_shell_title`
- **Type**: text
- **Allowed values**: any string; empty means "not configured"
- **Default**: empty

Initial window title for the default shell.

---

# Term

## term_name

- **Implemented**: Yes
- **Value name**: `term.term_name`
- **Type**: text
- **Allowed values**: any string
- **Default**: `corehost`

Used as the `TN` capability in XTGETTCAP. Not exported as an environment
variable in this batch.

## colorterm

- **Implemented**: No (read only)
- **Value name**: `term.colorterm`
- **Type**: text
- **Allowed values**: any string
- **Default**: `true`

Parsed but not exported yet.

## term_program

- **Implemented**: Yes
- **Value name**: `term.term_program`
- **Type**: text
- **Allowed values**: any string
- **Default**: `corehost`

Used as the program name in the XTVERSION response body. Not exported as an
environment variable in this batch.

## term_program_version

- **Implemented**: Yes
- **Value name**: `term.term_program_version`
- **Type**: text
- **Allowed values**: any string
- **Default**: empty

Used as the optional `(<version>)` suffix in XTVERSION. An empty value omits
the parentheses.

---

# Graphics

## sixel_enable

- **Implemented**: Yes
- **Value name**: `graphics.sixel_enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Enable Sixel image rendering.

## kitty_enable

- **Implemented**: No (read only)
- **Value name**: `graphics.kitty_enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but the kitty graphics protocol is not wired to this flag.

## iterm2_enable

- **Implemented**: No (read only)
- **Value name**: `graphics.iterm2_enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but unused.

## unicode_placeholder

- **Implemented**: No (read only)
- **Value name**: `graphics.unicode_placeholder`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but unused.

## confirm_large_image

- **Implemented**: No (read only)
- **Value name**: `graphics.confirm_large_image`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but unused.

## file_path_policy

- **Implemented**: No (read only)
- **Value name**: `graphics.file_path_policy`
- **Type**: enumeration (string)
- **Allowed values**: `deny`, `allow`
- **Default**: `deny`

Parsed but local image files are not loaded through this policy yet.

---

# Render

## frame_rate_limit

- **Implemented**: No (read only)
- **Value name**: `render.frame_rate_limit`
- **Type**: dword
- **Allowed values**: frames per second, `0` means unlimited
- **Default**: `0`

Parsed but the renderer is driven by the compositor clock.

## colorspace

- **Implemented**: No (read only)
- **Value name**: `render.colorspace`
- **Type**: enumeration (string)
- **Allowed values**: `srgb`, `bt2020`
- **Default**: `srgb`

Parsed but the swap chain always uses the sRGB path.

## retro_effect

- **Implemented**: No (read only)
- **Value name**: `render.retro_effect`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Parsed but no CRT effect is applied.

## use_warp

- **Implemented**: Yes
- **Value name**: `render.use_warp`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

When true, the D3D12 device is created from the WARP (Windows Advanced Rasterization Platform) software adapter. The display adapter used by default is determined by Windows and can be changed in the Settings app / System / Display / Graphics.

## suspend_gpu_on_minimize

- **Implemented**: Yes
- **Value name**: `render.suspend_gpu_on_minimize`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

When true, minimizing the window releases the renderer's GPU resources while keeping the renderer thread and CPU state alive. Restoring recreates the GPU resources from the current window and console state. When false, minimizing leaves the GPU resources allocated.

On some low-performance devices, this may make the window appear transparent for about a second when restored, while on typical devices it is not noticeable.

---

# IME

## tsf_enabled

- **Implemented**: Yes
- **Value name**: `ime.tsf_enabled`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Enable the TSF input pipeline.

## candidate_offset_cells

- **Implemented**: No (read only)
- **Value name**: `ime.candidate_offset_cells`
- **Type**: dword
- **Allowed values**: `0` .. `4294967295` cells
- **Default**: `2`

Parsed but the candidate window offset is not driven by it.

---

# Accessibility

## uia_enable

- **Implemented**: Yes
- **Value name**: `accessibility.uia_enable`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: true

Expose the window through UI Automation.

## high_contrast

- **Implemented**: No (read only)
- **Value name**: `accessibility.high_contrast`
- **Type**: dword
- **Allowed values**: `0` .. `4294967295`
- **Default**: `0`

Parsed but high-contrast colors are not switched by it.

## reduce_motion

- **Implemented**: Yes
- **Value name**: `accessibility.reduce_motion`
- **Type**: boolean
- **Allowed values**: true / false
- **Default**: false

Disable cursor/text blinking deadlines and scrollbar expand animation.
