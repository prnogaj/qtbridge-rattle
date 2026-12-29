# Rattle ⇄ Qt Quick bridge

Qt Quick applications whose logic is in Rattle, a verified Rust-like language, and whose UI is in QML. Read [README.md](README.md) first, and [docs/](docs) for depth.

## Layout

- `bridge/include/rattlebridge.h`: the C ABI. `bridge/src/runtime.cpp`: its Qt runtime (QMetaObjectBuilder, no moc). `bridge/tests/`: misuse tests.
- `qt/src/lib.rt`: the `qt` crate (`App`, `qobject!`, `list_model!`, `gadget!`, `Class`, `Model`, `publish_image`). `qt/tests/counter`: every `qobject!` section, gadgets in each, and a worker thread that notifies, emits and publishes a picture, checked through QML.
- `qt/served`: the `served` crate, for programs with a verdict, which ask for events and have no callbacks. `served::object!` declares an object and `served::run` serves it. `apps/tally`, `demos/life` and `demos/tracer` are such programs, and `qt/served/tests` has every kind of member. See `docs/proved-programs.md`.
- `bazel/defs.bzl`: `rattle_qt_app`, `rattle_qt_proved_app`, `qml_module`, `qml_test`, and `qml_verify`, which makes a `qml_lint_test` and a `qml_layout_test`. `bazel/qt.bzl`: finds Qt as `@qt6`. `bazel/z3.bzl`: fetches Z3 as `@z3`.
- `apps/hello`, `demos/life`, `demos/tracer`: programs. `demos/life/rules`: Life's rules as a crate with no Qt, and its `rattle_test`; it is plain Rattle, proved never to panic and to follow `specs/Lib.antt`, and keeps each clause and mark on a line of its own for the rustc check. Each is `src/main.rt` + `qml/` + `tests/<name>_check.qml`. `demos/tracer/render` is the tracer's renderer, a program with no Qt that the viewer runs: Rattle refuses an `asm fn` in a verdict with foreign code.
- `demos/common`: shared QML components (`import common`). `Theme` is a singleton; the buttons and sliders take Tab focus and keys.
- `verify/`: Verify, a qmllint plugin (`plugin/verify.cpp`, on Qt's QQmlSA API) that finds binding loops, and input that Tab can't reach or leave. `tests/`: a QML file per case, whose `// expect:` lines are its warnings and `// qt:` lines what Qt reports itself. `lint.py`: runs qmllint with it and the modules that the files import; `scripts/lint_qml.sh` and `qml_lint_test` both call it. `summarize.sh`: what components pass on to the files that use them. See `docs/verification.md`.
- `verify/layout/`: proofs that a window's layout holds at every size. `dump.cpp` reads the layout out of the running program, and `check.py` makes equations of it for Z3, checks them against Qt, and tries what Z3 finds in Qt. `tests/`: a window per case, with `// expect:` lines. A program's `tests/<name>_states.qml` puts its window into the other states to prove: when the QML gets a new one, add it there. Its `tests/layout/` has counterexamples that were kept (`bazel run //demos/life:verify_layout -- --keep`), which `verify_layout` tries again.
- `third_party/rattle`: a symlink to the Rattle checkout (made by `scripts/setup_bazel.sh`; ignored by Bazel and Git).

## Environment

- Everything builds and runs in Linux (x86-64). On Windows this means WSL: write a script and run `wsl -- bash /mnt/c/...script.sh`. From Git Bash, prefix with `MSYS_NO_PATHCONV=1`, and never pass backticks or `$` through `wsl -- ... -c "..."`: WSL's bash expands them.
- Keep LF line endings (`.gitattributes` says so). Windows tools may write CRLF: edit files with tools that keep LF, or with Python run inside WSL.
- Bazel uses lots of memory. Run `bazel shutdown` when done if something else heavy runs.

## Checks

`scripts/doctor.sh` says what the machine lacks. Run what covers your change, and all of it before committing:

| Command | Needs | Covers |
|---|---|---|
| `scripts/check_with_rustc.sh` | rustc | the qt crate, hello and counter compiled by rustc, their QML checks, the unit tests of Life's rules. Seconds. |
| `bazel test //bridge/...` | Qt | the runtime's rules, broken on purpose from C. |
| `bazel test //verify/...` | Qt | the Verify plugin, against the files in `verify/tests`, and the same files run in Qt; the layout checker, against the windows in `verify/layout/tests`; `lint.py`, on small programs with a fault each. |
| `scripts/lint_qml.sh` | Qt, Bazel | qmllint over all QML, with the Verify plugin: no warnings, so no binding loops and nothing out of the keyboard's reach. It knows each program's singletons from `scripts/qmltypes.py`, which reads the `qobject!`, `gadget!` and `served::object!` declarations. |
| `bazel test //...` | Rattle's compiler (`third_party/rattle/build/rattle`) | everything, built by Rattle. |

The `/run-checks` skill says how to read failures.

## Rattle

Rattle files are `.rt` and start with `#![dialect(Rust)]`. The dialect is close to Rust, with differences that matter here:

- A panic aborts the process (SIGILL). There is no unwinding and no `catch_unwind`.
- `extern "C"` items can't be generic. Callbacks are concrete `extern "C" fn`s that reach generic code through `Box<dyn Trait>`.
- `macro_rules!` works across crates with `#[macro_export]` and `$crate::`. Keep macros out of type position. A macro of another crate can't write clauses or marks such as `#[total]` (Rattle's `docs/MACROS.md`).
- Code that C calls (any `extern "C" fn` passed to the bridge) must be built unproved: `rattle_qt_app` sets `proved = False`. Crates it uses keep their proofs, but an unproved build runs the reference code of an `asm fn`, not its machine code (the ray tracer: 2× slower).
- `fn main() -> u8`. Threads, `Arc`, `Mutex` (`lock().unwrap()`), `Rc`, `RefCell` and `format!` are in std.
- rustc compiles the dialect after `#![dialect(Rust)]` is removed, which `check_with_rustc.sh` relies on. Passing rustc doesn't prove Rattle accepts it: only `bazel build` with Rattle's compiler does.

## Rules for changes

- **The C ABI is one contract in four places.** A change to `rattlebridge.h` also changes `runtime.cpp`, the `unsafe extern "C"` block in `qt/src/lib.rt` (or `qt/served/src/lib.rt` for `rb_served_*`, `rb_event_*`, `rb_reply_*` and `rb_program_*`, whose contracts are axioms and have to be true of every call), and the docs; `bridge/tests/misuse.c` too if it calls what changed. Use the `/bridge-abi-change` skill.
- **The bridge never fails silently.** Misuse aborts through `fail()` with a message naming the rule, and `bridge/tests/misuse_test.sh` checks each message. A new rule gets a new case there and a row in `docs/troubleshooting.md`.
- **QML never runs inside a callback.** Notifications are queued (`enqueue`). Anything that would run QML at once calls `requireOutsideCallback`. Anything that makes QObjects calls `requireGuiThread`.
- **A program's QML check covers its whole QML API.** When the API changes, change `tests/<name>_check.qml` with it.
- **Docs follow the code.** The qt crate's API is documented in `qt/src/lib.rt` and `docs/qt-crate.md`; the ABI in `rattlebridge.h`; rules in `docs/bazel.md`; Verify's checks in `verify/plugin/verify.cpp` and `docs/verification.md`. Examples in docs must compile.
- Don't commit `user.bazelrc`, `third_party/rattle`, `bazel-*` or `MODULE.bazel.lock`.

## Skills

- `/new-qt-app`: make a new program (BUILD, Rattle, QML, check).
- `/qobject-class`: expose a Rattle type to QML with `qobject!`, `list_model!` or `gadget!`, including threads.
- `/run-checks`: run and read the checks.
- `/bridge-abi-change`: add or change a function of the C ABI everywhere it has to change.
