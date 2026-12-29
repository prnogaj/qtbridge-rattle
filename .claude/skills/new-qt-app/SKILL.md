---
name: new-qt-app
description: Create a new Qt Quick program with a Rattle backend in this repo (rattle_qt_app with src/main.rt, qml/Main.qml and a QML check). Use when asked to make a new app, demo, example or program on the bridge.
---

# Make a new Qt Quick program with a Rattle backend

A program is a Bazel package. Put apps under `apps/<name>` and showcase demos under `demos/<name>`. The package's last folder is the QML module's URI, so use a lowercase identifier such as `greeter`.

## 1. Files

```
apps/<name>/
  BUILD.bazel
  src/main.rt
  qml/Main.qml
  tests/<name>_check.qml
```

**BUILD.bazel**

```python
"""<name>: <one line on what it shows>. bazel run //apps/<name>"""

load("//bazel:defs.bzl", "qml_test", "qml_verify", "rattle_qt_app")

# src/main.rt, with qml/ built in as qrc:/qt/qml/<name>/.
rattle_qt_app(name = "<name>")

qml_test(
    name = "<name>_test",
    size = "small",
    check = "tests/<name>_check.qml",
    program = ":<name>",
)

# The QML's types, binding loops and focus, and the window's layout at every size it can have, so it
# needs a minimumWidth and minimumHeight. For other states than the one it opens in, add
# states = "tests/<name>_states.qml" (docs/verification.md).
qml_verify(
    name = "verify",
    program = ":<name>",
)
```

Add `cc_deps = ["//demos/common:qml"]` to the app and `modules = {"common": "//demos/common:qml"}` to `qml_verify` to use the shared components (`import common`): `Theme`, a singleton (`Theme.mint`), and `Backdrop`, `Masthead`, `Card`, `StatCard`, `SectionLabel`, `PillButton`, `Segmented`, `ValueSlider`, `Sparkline`. The buttons and sliders take Tab focus and keys. Add Rattle crates with `deps`.

**src/main.rt**: start from [apps/hello/src/main.rt](../../../apps/hello/src/main.rt). The shape:

```rust
#![dialect(Rust)]

use qt::{App, Object};

struct Thing { /* state */ }

qt::qobject! {
    singleton Thing {
        properties { /* read-only */ }
        writable { /* name: Ty => setter */ }
        signals { /* name(arg: Ty) */ }
        methods { /* name(arg: Ty) -> Ty */ }
    }
}

impl Thing { /* a getter per property, a setter per writable, a fn per method */ }

fn main() -> u8 {
    let app = App::new();
    Thing { /* .. */ }.expose();
    if !app.load_module("<name>") {
        return 1;
    }
    app.run()
}
```

Use the `/qobject-class` skill for the class itself.

**qml/Main.qml**: a `Window` or `ApplicationWindow` with `id: root` and `visible: true` that imports its own module (`import <name>`) and uses the exposed singleton by its type's name (`Thing.count`, `Thing.doIt()`, `Connections { target: Thing; function onSomething(..) {} }`). The check imports the module too. Refer to its own items through ids (`root.playing`), and put `pragma ComponentBehavior: Bound` at the top of a file whose delegates reach outer ids. Interactive items need keyboard focus and an accessible name: use Qt Quick Controls, or the `common` ones. Look at [apps/hello/qml/Main.qml](../../../apps/hello/qml/Main.qml) for a small one and [demos/life/qml/Main.qml](../../../demos/life/qml/Main.qml) for a full one.

**tests/<name>_check.qml**: QML that drives the object in place of `Main.qml`, and ends with `Qt.exit(0)` to pass or `Qt.exit(1)` to fail. Copy the `check()` helper from [apps/hello/tests/hello_check.qml](../../../apps/hello/tests/hello_check.qml). Check every property, writable, signal and method. For asynchronous work, wait with `Connections` and a `Timer` as [demos/tracer/tests/tracer_check.qml](../../../demos/tracer/tests/tracer_check.qml) does, with a timeout that fails.

## 2. Logic tests

Keep the logic in a crate of its own with no Qt in it, and test it with `#[cfg(test)] mod tests` and `#[test]` functions, as Life does: [demos/life/rules](../../../demos/life/rules/BUILD.bazel) is a `rattle_library` with a `rattle_test`, and the program adds it to `deps`. The `qobject!` type stays a thin layer that calls it and notifies. Add the crate to the `crates` list in `scripts/check_with_rustc.sh` too, and its tests as `life_rules` has them. To prove its logic, follow `demos/life/rules`: plain Rattle with contracts, one clause a line, which the rustc check strips.

## 3. Check it

1. If the program uses only std, qt and crates of this repo (not Rattle's examples), add it to `scripts/check_with_rustc.sh`: append its folder to the `for program in ...` loop, and add a `check "<name>" <check qml> "$out/<name>"` line. Run the script.
2. `bazel test //apps/<name>:<name>_test` when Rattle's compiler is there.
3. `scripts/lint_qml.sh`: qmllint over the QML, which must have no warnings. The checks replace `Main.qml`, so this and the next step are what look at it.
4. Look at it: `RB_SCREENSHOT=/tmp/<name>.png bazel run //apps/<name>` saves the window after 3 s and quits. Read the PNG, and the program's output for QML warnings.

## 4. Finish

- Mention the program in README.md's table if it is a demo.
- Run `/run-checks`.
