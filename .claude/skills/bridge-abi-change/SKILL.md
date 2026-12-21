---
name: bridge-abi-change
description: Add or change a function or type of the bridge's C ABI (rattlebridge.h) and carry it through the runtime, the qt crate, tests and docs. Use for any change to bridge/include/rattlebridge.h or the runtime's behaviour that programs can see.
---

# Change the bridge's C ABI

The ABI is one contract in several places. Change them together, in this order, and keep them in one commit.

## 1. The header: bridge/include/rattlebridge.h

- Only types Rattle can pass: fixed-width integers, `bool`, `double`, opaque pointers (`rb_object *` etc.), `extern "C"` function pointers, and byte slices as `const uint8_t *data, size_t len` (strings are UTF-8 slices, never NUL-terminated).
- No ownership transfer beyond what is documented: `rb_emit` consumes its `rb_args`. Say so in the comment if a new function consumes or keeps something.
- Say which thread it may be called from. If it runs QML at once, say it can't be called from a callback.
- Document it in the header's style: a short comment above, examples in the top comment if it is a new concept.

## 2. The runtime: bridge/src/runtime.cpp

- Implement it inside `extern "C" { ... }`.
- Guard misuse with `fail("<rule>", detail)`, never by silently returning:
  - makes QObjects or touches the engine: `requireGuiThread("rb_name")`;
  - runs QML synchronously: `requireOutsideCallback("rb_name")`;
  - takes an id: check it against the class or model, as `rb_notify` does.
- Anything that changes what QML sees goes through `enqueue(...)` with a `QPointer`, never directly: that is what keeps QML out of callbacks and makes it safe from other threads.
- Calls into the backend go through a `CallScope` (`Act` for writes and calls, `Read` for reads).

## 3. The qt crate: qt/src/lib.rt

- Declare it in the `unsafe extern "C"` block as a `safe fn`, with slices for strings (`&[u8]`) and `Handle`/`RawArgs`/`RawRet` for pointers.
- Wrap it in a safe API on `App`, `Class`, `Object`, `Model` or a free function. No `unsafe` in what users call. Keep handles private.
- If `qobject!` or `list_model!` should use it, change the macro, and `qt/tests/counter` to exercise it.
- Document it with `///`, and update the crate's top-level rules if it changes one.

## 4. Tests

- New behaviour: extend a QML check (`qt/tests/counter/qml/Main.qml` for crate features) or add one.
- New rule: add a mode to `bridge/tests/misuse.c` and an `expect` line to `bridge/tests/misuse_test.sh` with the exact message.
- `bridge/tests/misuse.c` calls the ABI from C: if a signature it uses changed, update it.

## 5. Docs

- `docs/qt-crate.md` for the crate API, `docs/architecture.md` if the mechanism changed, `docs/troubleshooting.md` for each new `fail()` message, `README.md` if a limit was lifted.

## 6. Check

Run `/run-checks`: `scripts/check_with_rustc.sh`, `bazel test //bridge/...`, and `bazel test //...` if Rattle's compiler is there. A change to `qt/src/lib.rt` is only proven Rattle-clean by Rattle's compiler. If it isn't available, say so in the commit message.
