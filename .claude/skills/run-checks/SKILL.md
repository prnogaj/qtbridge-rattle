---
name: run-checks
description: Run and interpret this repo's checks - rustc check of the qt crate and programs, Bazel tests of the bridge runtime, and the full bazel test with Rattle's compiler. Use before committing, after any change, or when asked to test, verify or debug a failing check.
---

# Run the checks

Everything runs in Linux. On Windows, write the commands into a script and run it with `wsl -- bash /mnt/c/<path>/script.sh` (from Git Bash: `MSYS_NO_PATHCONV=1 wsl -- bash ...`). Put `$HOME/.local/bin` and `$HOME/.cargo/bin` on `PATH` in the script.

## Which

| Changed | Run |
|---|---|
| `qt/src/lib.rt`, a program's `src/` or QML | `scripts/check_with_rustc.sh`, then `bazel test //...` if Rattle's compiler is there |
| any `.qml` | `scripts/lint_qml.sh`, `bazel test //<package>:verify` if Rattle's compiler is there, and look at the window (below): the checks replace `Main.qml` |
| `verify/` | `bazel test //verify/...`, then `scripts/lint_qml.sh` |
| `bridge/` | `bazel test //bridge/...`, `scripts/check_with_rustc.sh`, then `bazel test //...` if Rattle's compiler is there |
| `bazel/` | `bazel build --nobuild //...` (analysis), then the tests above |
| docs with code | compile the example (see below) |

Is Rattle's compiler there? `test -x third_party/rattle/build/rattle`. Without it, `bazel test //...` fails on every Rattle program. That is not a regression: run the other two.

## Reading results

- **check_with_rustc.sh** prints each QML check's lines (`ok`/`FAIL`), then `All checks passed.` or `A check failed.` A rustc error means the Rattle code is wrong as Rust too. Fix it, and remember Rattle may still reject what rustc accepts.
- **bazel test** prints `PASSED`/`FAILED` per target. For a failure, read `bazel-testlogs/<package>/<target>/test.log`: QML checks print `ok`/`FAIL` lines and `ALL PASSED`/`FAILED`.
- **`rattlebridge: <rule>: '<detail>'`** then abort: the program broke a bridge rule. [docs/troubleshooting.md](../../../docs/troubleshooting.md) has the table.
- **SIGILL**: a Rattle panic (in the rustc build, a Rust panic with a message).
- **SIGSEGV in Qt at start of a Rattle build**: stack too small; see `foreign_stack` in [docs/bazel.md](../../../docs/bazel.md).
- **A check times out**: an awaited signal never came. Check that the code emits it, and that a worker thread's notify isn't stuck behind a lock the GUI thread holds.
- **lint_qml.sh** prints `file:line:column: message [kind]` per qmllint warning, or `no warnings`. It knows each program's singletons and gadgets from `scripts/qmltypes.py`, so `Member "x" not found on type "Life"` is a real misspelling or a missing `qobject!` member, and a failure of `qmltypes.py` names the declaration it can't read. Fix the rest: qualify through an id (`root.x`), give delegates `required property`s, and keep `pragma ComponentBehavior: Bound` where delegates reach outer ids. If only a newer Qt can type a line, a `// qmllint disable <kind>` comment with the reason is the way out, as `demos/life/qml/Board.qml` has.
- **`Binding loop: a -> b -> a [Plugin.Verify.binding-loop]`** from lint_qml.sh: each property follows the next, through bindings and what Qt Quick adds (in brackets), back to the first ([docs/verification.md](../../../docs/verification.md)). Break the loop: give the item a size of its own, or read a property that isn't in it. A loop that a condition keeps from running gets `// qmllint disable Plugin.Verify.binding-loop` on the reported line, with the reason.
- **`[Plugin.Verify.unreachable]`, `[Plugin.Verify.focus-trap]`**: Tab can't reach, or can't leave, something that takes input. Add `activeFocusOnTab: true` and the keys that do what a click does, as `demos/life/qml/Board.qml` has; for a TextArea, set `KeyNavigation.tab` and its priority.
- **qt_test** runs the same files in Qt and prints what Qt reported against each file's `// qt:` lines. A new Qt may report other properties of the same loop: check that it is the same loop, then change the line.
- **verify_test** prints `PASS`/`FAIL` per file of `verify/tests`, with the warnings it wanted and got, and all of qmllint's output.
- **verify_lint** (and **lint_test**) prints what lint_qml.sh does, for one program. An import it can't resolve is missing from the rule's `modules`.
- **verify_layout** prints a line per state of the window, then `wrong:` (`wrong in <state>:`, a function of `tests/<name>_states.qml`) for a fault that Qt shows at the size given (fix the QML, raise the window's minimum size, or allow an overlay with `// layout: may overlap <why>`), `not proved:` for what the equations are too weak for (`no equation for` says why: write the size as a binding), and `Qt differs from the equations:` for a mistake in `verify/layout/check.py`. `bazel run //demos/life:verify_layout -- --keep` keeps what is wrong in `tests/layout/`; do that before fixing it. `wrong in case <name>:` is such a file, and `-- --show <name>` shows it on the screen.
- **misuse_test** prints `PASS`/`FAIL` per rule. A FAIL with `the bridge let '<mode>' through` means a guard is missing in `runtime.cpp`.

## Looking at the UI

`RB_SCREENSHOT=/tmp/shot.png RB_SCREENSHOT_DELAY=3000 <program> [--autoplay]` saves the first window and quits. Run it with `QT_QPA_PLATFORM=offscreen` when there is no display. Then read the PNG and look at it. With Bazel, pass the variables to `bazel run //<package>:<name> -- --autoplay`, and give `RB_SCREENSHOT` an absolute path: `bazel run` runs the program in its runfiles folder.

## Compiling a docs example

Extract the code block, strip `#![dialect(Rust)]`, rename `fn main() -> u8` to `fn rattle_main() -> u8`, append `fn main() { std::process::exit(rattle_main() as i32) }`, and compile it the way `scripts/check_with_rustc.sh` compiles hello (it leaves `libqt.rlib` in `~/rb-build/rustc-<qt version>/`). Run it with `RB_LOAD_QML` set to its check.

## When done

`bazel shutdown` if memory matters, and `git status` to make sure no build output was left in the tree.
