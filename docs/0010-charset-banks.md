# Charset Banks and Shift State Design

## 1. Context

Corehost currently models only G0 and only two character sets:

- ASCII (`ESC ( B`)
- DEC Special Graphics / line drawing (`ESC ( 0`)

`console_state.line_drawing_charset` is a single bool used by the hot text
path.

## 2. Proposed State Model

The state owns four charset banks and the active GL bank:

```text
charset_kind: ascii | dec_line_drawing
charset[4]                    // G0..G3, default ascii
gl_bank: 0..3                 // active GL bank, default G0
```

`line_drawing_charset` becomes a derived hot-path value rather than an
independent owner. The text path must not re-query a four-element array for
every ordinary ASCII character when no shift is active.

## 3. Parser Inputs

- `ESC ( X`, `ESC ) X`, `ESC * X`, `ESC + X`: designate G0..G3.
- `SO` / `SI`: locking shift to G1 / G0.
- `SS2` (ESC N) is parsed as a compatibility no-op. `SS3` (ESC O) remains the
  existing SS3 key-sequence path and also has no charset effect.
- `LS2` (ESC n) / `LS3` (ESC o): locking shift GL to G2 / G3.
- `LS1R`/`LS2R`/`LS3R` affect GR. Since C1 and 8-bit control input are
  intentionally unsupported, GR shifts are outside the initial scope.

Parser payloads must carry a structured charset slot and charset kind. No
consumer may inspect raw ESC bytes.

## 4. Text-Path Semantics

- Ordinary text uses the active GL bank.
- Single shifts are parsed but do not change the active bank.
- A line-drawing bank translates only mapped code points; unmapped bytes are
  left unchanged.
- When the active bank is ASCII, the existing ASCII fast path must remain
  available.
- When the active bank is line drawing, the current single-bank translation
  path can be retained for the whole run.

## 5. Reset Behavior

DECSTR and RIS should restore:

```text
charset[G0..G3] = ascii
gl_bank = G0
```

## 6. Resolved Decisions

1. Unsupported charset designators are ignored; the previous bank stays in
   place. Only `B` (ASCII) and `0` (DEC line drawing) are implemented.
2. Only GL locking shifts are implemented:
   - `SO` selects G1;
   - `SI` selects G0;
   - `LS2` selects G2;
   - `LS3` selects G3.
   GR shifts (`LS1R`/`LS2R`/`LS3R`) remain unsupported.
3. Single shifts are parsed for protocol compatibility but have no state
   effect. `SS3` continues to use the existing SS3 key-sequence path and also
   has no charset effect. The implementation therefore avoids introducing a
   per-character single-shift state in the hot text path.
