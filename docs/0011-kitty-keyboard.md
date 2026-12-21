# Kitty Keyboard Protocol Design

## 1. Context

Corehost has no Kitty keyboard protocol. Applications negotiate input encoding
with CSC sequences:

- set/report/push/pop keyboard flags and mode;
- query the active flags;
- optionally report event types, alternate keys, and associated text.

The input side is shared by:

- host window key events through `libconsole/key_input.hpp`;
- Win32 input mode;
- ConPTY/legacy key encoding;
- parser/input consumers that currently expect one key event per output
  sequence.

This is an input-protocol and state architecture change; it should not be
implemented as a branch inside the existing key switch.

## 2. Proposed State

`console_state` owns a Kitty keyboard state:

```text
flags: u32
stack: bounded list of flags snapshots
mode: set | push | pop | query
```

The stack must be bounded and owned by console state so that alternate-screen
and reset behavior can be defined explicitly. The parser produces structured
messages for set/query/push/pop; no raw `CSI ... u` text is inspected by the
input encoder.

## 3. Protocol Inputs

The parser should recognize the Kitty CSC forms for:

- set flags;
- push flags;
- pop a count;
- query flags.

The query response must be emitted through the existing host/ConPTY query
response path. The response spelling and flag mask are parser/validated data,
not reconstructed by another module.

## 4. Key Encoding

The existing `try_encode_host_key` switch should remain the legacy encoder.
Kitty encoding should be selected before the legacy encoder when the active
Kitty state requires it:

- disambiguate escape codes;
- report event types;
- report alternate keys;
- report all keys as escape codes;
- report associated text.

The encoder needs a structured `key_input_event` plus modifier/text/event-type
fields. It must not parse parser messages or reinterpret raw key bytes.

## 5. Interactions

- Win32 input mode and Kitty keyboard protocol both affect the same input
  stream. Their priority must be explicit.
- Key repeat and key release events need a defined behavior when event types
  are disabled.
- ConPTY forwarding and legacy key encoding must remain available when Kitty
  state is empty.
- Reset behavior (RIS/DECSTR/alternate screen) must be specified for the flags
  stack.

## 6. Resolved Decisions

1. Only flag 1 (`DisambiguateEscapeCodes`) is implemented. Other flags are
   ignored and are outside this batch.
2. Win32 input mode has priority only while the supported Kitty flag set is
   empty. When flag 1 is active, Kitty encoding takes priority, matching the
   Windows Terminal input path.
3. The flags use one bounded stack. RIS and DECSTR reset the stack; alternate
   screen switches do not clear it.
4. Host mode answers Kitty queries locally. ConPTY forwards the negotiation
   sequences and queries to the outer terminal and does not mutate the local
   Kitty state.
