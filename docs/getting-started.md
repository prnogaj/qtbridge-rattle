# Getting started

## What you need

Rattle targets x86-64 Linux only, so the bridge does too. WSL 2 on Windows works, and WSLg shows the windows.

**Packages** (Ubuntu 24.04):

```bash
sudo apt install build-essential libgl-dev python3-venv unzip
```

**Bazel.** Install [Bazelisk](https://github.com/bazelbuild/bazelisk) as `bazel`. It picks the version in `.bazelversion` (9.3.1).

**Qt 6.12 or newer.** Qt 6.12.1 is what the bridge is tested with. Install it under `~/Qt` with the official installer, or with aqtinstall:

```bash
python3 -m venv ~/.venvs/aqt && ~/.venvs/aqt/bin/pip install aqtinstall
~/.venvs/aqt/bin/aqt install-qt linux desktop 6.12.1 linux_gcc_64 -O ~/Qt
```

If the default mirror fails its checksums, add `--base https://mirrors.dotsrc.org/qtproject/`. A distribution's Qt works if it is 6.12 or newer and has its private headers; Ubuntu 24.04's is 6.4, which is too old.

**Rattle's compiler.** It has no release, so you build it: clone [anthropics/rattle](https://github.com/anthropics/rattle) and run `./bootstrap.sh` in its `rattle/` folder, as its README says. It takes about three hours on 22 cores and wants about 32 GiB of memory. It ends with `rattle/build/rattle`.

While it builds, you can already work: `scripts/check_with_rustc.sh` builds the `qt` crate and the programs with rustc and runs their checks, and `bazel test //bridge/...` checks the runtime. Neither needs Rattle's compiler.

**rustc** (optional), from [rustup](https://rustup.rs), for `scripts/check_with_rustc.sh`.

## Set up the build

```bash
scripts/setup_bazel.sh
scripts/doctor.sh
```

It writes `user.bazelrc`, which tells Bazel which Qt to use: `$QT6_DIR` if set, otherwise the newest `~/Qt/6.*/gcc_64`, otherwise the system's. It also links `third_party/rattle` to your Rattle checkout: `$RATTLE` if set, otherwise `~/rattle-src/rattle`. Run it again after installing another Qt. `scripts/doctor.sh` then says what is still missing, and changes nothing.

## Run the demos

```bash
bazel run //demos/life            # Game of Life
bazel run //demos/tracer          # the ray tracer viewer
bazel run //apps/hello            # the smallest program
```

`--autoplay` starts Life and the tracer on their own: `bazel run //demos/life -- --autoplay`.

## Your first program

A program is a Bazel package with its Rattle code in `src/` and its QML in `qml/`:

```
apps/greeter/
  BUILD.bazel
  src/main.rt
  qml/Main.qml
  tests/greeter_check.qml
```

**BUILD.bazel**

```python
load("//bazel:defs.bzl", "qml_test", "qml_verify", "rattle_qt_app")

rattle_qt_app(name = "greeter")

qml_test(
    name = "greeter_test",
    size = "small",
    check = "tests/greeter_check.qml",
    program = ":greeter",
)

qml_verify(
    name = "verify",
    program = ":greeter",
)
```

`rattle_qt_app` builds `src/main.rt` with the `qt` crate, and builds `qml/` into the program as the QML module `greeter`, at `qrc:/qt/qml/greeter/`.

**src/main.rt**

```rust
#![dialect(Rust)]

use qt::{App, Object};

struct Greeter {
    name: String,
    greetings: i64,
}

qt::qobject! {
    singleton Greeter {
        properties { greetings: i64 }
        writable { name: String => set_name }
        signals { greeted(text: String) }
        methods { greet() -> String }
    }
}

impl Greeter {
    fn greetings(&self) -> i64 {
        self.greetings
    }

    fn name(&self) -> String {
        self.name.clone()
    }

    fn set_name(&mut self, this: &Object, name: String) {
        if name != self.name {
            self.name = name;
            Greeter::changed(this, "name");
        }
    }

    fn greet(&mut self, this: &Object) -> String {
        self.greetings += 1;
        Greeter::changed(this, "greetings");
        let text = format!("Hello, {}!", self.name);
        Greeter::greeted(this, text.clone());
        text
    }
}

fn main() -> u8 {
    let app = App::new();
    Greeter { name: String::from("world"), greetings: 0 }.expose();
    if !app.load_module("greeter") {
        return 1;
    }
    app.run()
}
```

`singleton` makes the object a singleton of the program's QML module, named after the type, and `expose()` hands it to QML. QML that imports the module sees it as `Greeter`.

**qml/Main.qml**

```qml
import QtQuick
import QtQuick.Controls
import greeter

ApplicationWindow {
    width: 400
    height: 200
    minimumWidth: 300
    minimumHeight: 150
    visible: true

    Column {
        anchors.centerIn: parent
        spacing: 12

        TextField {
            text: Greeter.name
            onTextEdited: Greeter.name = text
        }
        Button {
            text: "Greet (" + Greeter.greetings + ")"
            onClicked: answer.text = Greeter.greet()
        }
        Label { id: answer }
    }
}
```

Run it with `bazel run //apps/greeter`.

### Edit QML without rebuilding

`RB_QML_SOURCE` loads a module's QML from its source folder in place of the copy built into the program, so a QML edit shows on the next start:

```bash
RB_QML_SOURCE=greeter=$PWD/apps/greeter/qml bazel run //apps/greeter
```

Separate several modules with `:`, as `greeter=apps/greeter/qml:common=demos/common/qml`.

## Test it

A check is QML that drives the program's objects in place of its own `Main.qml`, then exits with `Qt.exit(0)` to pass or `Qt.exit(1)` to fail. `qml_test` runs the program offscreen with `RB_LOAD_QML` set to the check.

**tests/greeter_check.qml**

```qml
import QtQuick
import greeter

Item {
    Component.onCompleted: {
        let fails = 0
        function check(ok, what) {
            console.log((ok ? "ok   " : "FAIL ") + what)
            if (!ok) fails++
        }
        Greeter.name = "Rattle"
        check(Greeter.greet() === "Hello, Rattle!", "greet() uses the name")
        check(Greeter.greetings === 1, "greetings counts")
        Qt.exit(fails ? 1 : 0)
    }
}
```

```bash
bazel test //apps/greeter:greeter_test
```

A check that waits for something, such as a render on another thread, uses a `Connections` and a `Timer`, as [demos/tracer/tests/tracer_check.qml](../demos/tracer/tests/tracer_check.qml) does.

The check replaces `Main.qml`, so it never loads it. `qml_verify` looks at `Main.qml` itself:

```bash
bazel test //apps/greeter:verify
```

It knows the program's singletons from their `qobject!` declarations, so a misspelt `Greeter.nmae` fails it. So do properties that depend on each other in a loop, input that Tab can't reach, and a window size at which something doesn't fit: [Verifying QML](verification.md). `scripts/lint_qml.sh` does all but the last for every QML file of the repo, in seconds.

Logic that needs no QML belongs in a crate of its own, tested with Rattle's own `#[test]` functions and `rattle_test`. Life's rules are one: [demos/life/rules](../demos/life/rules/BUILD.bazel), whose tests run with `bazel test //demos/life/rules:life_rules_test`. Such a crate can also be proved, as Life's is: [lib.rt](../demos/life/rules/src/lib.rt) never panics, and gives each cell what [specs/Lib.antt](../demos/life/rules/specs/Lib.antt) says. That test checks the proofs too. For a program that is proved as a whole, see [Programs with a verdict](proved-programs.md).

### Without Rattle's compiler

`scripts/check_with_rustc.sh` compiles the `qt` crate, hello, the `qobject!` test and Life's rules with rustc, which reads Rattle's Rust dialect closely enough. It links them with the real bridge and runs their QML checks and the unit tests of Life's rules, in seconds. A pass shows that they work with the bridge; only Rattle's compiler shows that Rattle accepts them. To add your program, follow how it handles `life`.

## Next

- [The qt crate](qt-crate.md), for models, threads and pictures.
- [Bazel rules](bazel.md), for what `rattle_qt_app` and `qml_module` take.
- [Troubleshooting](troubleshooting.md), when something aborts or doesn't show.
