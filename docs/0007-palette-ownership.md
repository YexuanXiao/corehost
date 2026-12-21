# Palette Ownership and Terminal Color Protocol Design

## 1. Context

The current color path has two unrelated owners:

- `libconsolestate/console_state.hpp` has `std::array<std::uint32_t, 16> color_table`.
  It is written by Console API (`SetConsoleScreenBufferInfoEx`) and by OSC 4, and
  read by Console API (`GetConsoleScreenBufferInfoEx`). Its default value is all
  zero.
- `libconfig/color_types.hpp` / `libcoreui/console_theme.hpp` own the renderer
  palette (`config::console_palette`), default foreground/background, cursor
  color, and the rest of the color scheme. The renderer selects it from
  `config::corehost_config` and applies it through `renderer_view_worker::scheme_`
  and `renderer_presenter::set_palette()`.
- OSC 4 currently updates `console_state.color_table` only. That value is not
  visible to the renderer.
- OSC 10/11/12 and their reset/query forms are not implemented.

This split prevents correct OSC 4 query/response and terminal default-color
semantics, and it makes Console API palette changes invisible until some other
path happens to rebuild the renderer configuration.

## 2. Ownership Decision

`console_state` is the single owner of terminal color state:

```text
terminal palette (16 indexed colors)
terminal default foreground
terminal default background
terminal cursor color
```

The configuration/renderer remains the owner of non-terminal UI colors
(selection, underline default, hyperlink, scrollbar, composition highlight, and
the `faint` rendering mode). Those colors are configuration policy, not terminal
state.

The terminal color state has two snapshots:

- **current**: what OSC and Console API read/write now;
- **default**: the baseline currently provided by the host profile/theme.

The default snapshot is needed so OSC 104/110/111/112 can implement reset
without depending on renderer configuration.

## 3. Proposed Data Flow

### 3.1 State model

`console_state` stores one owned structure, for example:

```text
terminal_color_state
  palette[16]
  foreground
  background
  cursor
```

It removes `color_table` as a second representation. Console API maps its
16-entry `ColorTable` directly to `palette[16]`; it does not maintain a copy.

`console_state` also stores a default snapshot of the same structure. The
default snapshot is initialized by the host from the selected color scheme.
Headless/ConPTY construction uses the configured default palette (Campbell in
the current defaults); ConPTY query responses remain owned by the outer
terminal.

### 3.2 Host initialization and theme changes

`real_window_app` initializes both current and default snapshots from the
selected `config::color_scheme` before the first renderer frame. Theme/DPI
changes update the default snapshot and notify the renderer.

In the current source, a host theme change is possible only when
`config.color.mode == auto_mode`:

- `real_window_source` starts the `WindowsUdk.UI.Themes.AppVisualTheme`
  watcher only for auto mode.
- The watcher posts `wm_app_theme_changed`; the source turns it into a
  `window_input_event::kind::theme` event.
- `real_window_app::apply_app_theme` updates `render_model_.dark()`, wakes the
  renderer, and reapplies the window appearance.

There is no configuration-file reload path in the current source. A fixed
`light` or `dark` color mode does not subscribe to host theme changes.

The policy decision is to preserve OSC overrides across an auto-mode theme
change:

- theme change updates the default snapshot;
- OSC 4/10/11/12 overrides remain effective until an explicit reset;
- OSC 104/110/111/112 reset to the current default snapshot;
- non-overridden entries follow the new theme.

This requires per-entry override tracking in `console_state` (a 16-bit indexed
mask plus foreground/background/cursor bits). Comparing custom values with the
old default is not sufficient because an OSC value can equal the old default
and still be an explicit override.

### 3.3 Parser

`vtparser` remains the only place that parses color parameters. It must produce
structured messages, not raw text for another module to interpret:

- OSC 4: index, operation (set/query), color and color format;
- OSC 10/11/12: which terminal color, operation (set/query), color and color
  format;
- OSC 104/110/111/112: reset scope;
- invalid/unsupported forms: an explicit invalid payload or parser-level
  rejection, never a raw string checked by `terminal_response`.

The apply side switches on parser-produced IDs and payload fields only.

### 3.4 Application and renderer propagation

OSC/Console API updates `console_state` under the existing console lock. The
renderer snapshot (`renderer_view`) copies the current terminal palette and
cursor color from `console_state`. The renderer worker compares the snapshot
with its cached scheme; when it changes it:

- replaces `scheme_.palette`;
- replaces the cursor color;
- updates the presenter clear color;
- forces a full redraw.

The renderer does not read configuration for terminal-owned colors. It still
reads configuration for the non-terminal UI colors and `faint` mode.

### 3.5 Queries

Queries are answered from the state snapshot, not from configuration:

- OSC 4 query returns the indexed color;
- OSC 10/11/12 query returns foreground/background/cursor;
- standard xterm `rgb:RRRR/GGGG/BBBB` formatting should be used;
- query/reset behavior for unsupported or out-of-range indices must be defined
  explicitly.

## 4. Compatibility and Performance

- The default palette must be initialized before any query can be answered.
- Updating a palette entry should not require rebuilding the text engine or
  renderer device.
- The per-frame snapshot is small (16 indexed colors plus three colors); the
  renderer can compare it before doing any upload or redraw work.
- A changed palette must invalidate cached glyph/color runs that depend on the
  palette, and must preserve the existing full-redraw path.
- No new parser-visible parsing is added to `terminal_response` or `libconsole`.

## 5. Resolved Decisions

1. An auto-mode Windows `AppVisualTheme` change updates the default snapshot but
   preserves OSC 4/10/11/12 overrides until explicit reset.
2. OSC 4 covers the 16 indexed colors. OSC 104 resets the 16 indexed colors;
   OSC 110/111/112 reset default foreground/background/cursor.
3. OSC 4/10/11/12 queries use the standard xterm four-hex-digit
   `rgb:RRRR/GGGG/BBBB` response format.
4. OSC 117/highlight color is outside this palette ownership change; it remains
   renderer/config UI color unless a later item explicitly adds it.
