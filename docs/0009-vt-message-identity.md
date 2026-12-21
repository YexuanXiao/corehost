# VT Message Identity and Direction Design

## 1. Invariant

A `vt_message_id` identifies one class of operation on one target. Parameters
are carried in the payload. A new id is added only when the consumer must act
on a different target or perform a different operation class; ids are not used
as a substitute for parameter values.

The parser remains the only source of parameter interpretation. Consumers must
not inspect raw text or re-parse parameters from `raw_sequence`.

## 2. Direction

Input and output are different semantics even when the bytes are identical.
`vt_parser` is therefore a template:

```cpp
template <vt_direction Direction>
class vt_parser;
```

The direction is fixed when the parser is created. `parse()` has no direction
parameter, and handlers do not receive a direction argument. Input and output
handlers only accept ids produced by their own parser type.

The output parser and input parser each normalize their result before returning
it. Consumers never see an output-only id in input, or an input-only id in
output. Unknown or output-only sequences on the input side are returned as
`unknown_sequence` so the existing raw pass-through path remains the fallback.

## 3. Direction-Specific Message Families

Input-only messages:

- `input_text` - ground text for the input queue.
- `input_control` - C0/DEL input characters.
- `key` - structured key event, including Win32 input-mode events.
- `focus` - focus gained/lost.
- `terminal_response` - terminal-originated query/response data.
- `mouse_sgr` and `esc_character` - input-only keyboard/mouse forms.

Output operations include:

- cursor movement, editing, erase, scroll, modes, colors, queries, clipboard,
  Kitty keyboard, reset, CPR responses, and window visibility.

The following operations are intentionally kept separate because they target
different state domains rather than different parameter values:

- private modes and ANSI output modes;
- output C0 control actions and input control characters;
- APC and DCS passthrough protocols;
- window title, working directory, clipboard, hyperlink, and notification
  state;
- insert/delete/erase operations, which have different operation classes.

## 6. Payload Rules

- Payloads carry actions, kinds, coordinates, counts, and values, not directives
  for selecting a different consumer.
- `vt_position_payload` uses zero for an omitted coordinate axis; valid VT
  coordinates are 1-based.
- `vt_key_payload` carries either a normalized key code/modifier pair or the raw
  Win32 key-event fields; `win32` selects the field set.
- `vt_terminal_query_payload` carries the query kind and the DECRQSS setting.
- `vt_color_payload` carries action, target, palette index, and optional RGB.
- `vt_message_payload` remains a union, with the message id selecting its
  active member.

## 7. Review Invariants

- A consumer switch case must name one operation class and one state target.
- A query answer must be produced from structured query payloads; callers must
  not compare raw strings.
- Input/parser code must not interpret an id as a different operation based on
  who called it. Direction is selected by the parser type.
- New ids require a distinct target or operation class; new parameter variants
  belong in the payload.
