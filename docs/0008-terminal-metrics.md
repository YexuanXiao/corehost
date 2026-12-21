# Terminal Metrics and XTWINOPS Size Reporting

## 1. Context

XTWINOPS 14/16/18 report:

- `CSI 14 t`: text area size in pixels;
- `CSI 16 t`: character cell size in pixels;
- `CSI 18 t`: text area size in characters.

Corehost already answers terminal queries through
`vtstate::append_terminal_response`, but that response path only receives
`console_state` and `screen_buffer`. It has no access to the renderer's
cell metrics. `console_state.font_size` is the Win32 console font size in
logical pixel units and is explicitly not the cell-grid extent.

The renderer already has the canonical cell metrics:

- cell width: `text_engine::metrics().advance`;
- cell height: `ascent + descent + line_gap`.

Those metrics are in renderer pixels and change with DPI/font configuration.

## 2. Proposed Ownership and Data Flow

`console_state` remains the query-facing owner of the terminal geometry
snapshot:

```text
terminal_metrics
  cell_width_px: interop::window_dimension
  cell_height_px: interop::window_dimension
```

`valid()` is derived from a positive cell extent; there is no redundant valid
bool. Rows and columns come from `screen_buffer`; rows/columns do not need to be
copied into the metrics structure.

The renderer publishes metrics without adding a second owner of the live
renderer state:

1. `renderer_view_worker::update_frame_metrics` computes the current cell
   geometry and caches it locally.
2. When it changes, the renderer calls the host provider's
   `provide_terminal_metrics()`.
3. The host provider takes the existing console lock and stores the snapshot
   in `console_state`.
4. XTWINOPS responses read only `console_state` and `screen_buffer`.

The publication is synchronous with the renderer frame and happens before the
first frame's `grid_event` notification. No atomic, second event, or
per-frame copy into `console_state` is required.

## 3. Responses

Use the xterm/WT response layout:

- 14: `CSI 4 ; height_px ; width_px t`
- 16: `CSI 6 ; cell_height_px ; cell_width_px t`
- 18: `CSI 8 ; rows ; cols t`

14 and 16 require valid cell metrics. 18 can be answered from the screen
dimensions even when metrics are not yet valid.

For 14, the text area is `rows * cell_height_px` by
`columns * cell_width_px`. Use the screen's full text area, not only the
currently visible row range, so Sixel/image applications receive a stable
geometry.
