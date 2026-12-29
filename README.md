# Rattle ⇄ Qt Quick bridge

Write the logic of a Qt Quick application in [Rattle](https://github.com/anthropics/rattle) and its UI in QML, in the spirit of Qt's bridges for Rust, C# and Java.

```rust
struct Hello { clicks: i64 }

qt::qobject! {
    singleton Hello {
        properties { clicks: i64 }
        signals { milestone(clicks: i64) }
        methods { click() }
    }
}

impl Hello {
    fn clicks(&self) -> i64 { self.clicks }

    fn click(&mut self, this: &qt::Object) {
        self.clicks += 1;
        if self.clicks % 10 == 0 {
            Hello::milestone(this, self.clicks);
        }
        Hello::changed(this, "clicks");
    }
}

fn main() -> u8 {
    let app = qt::App::new();
    Hello { clicks: 0 }.expose();
    if !app.load_module("hello") {
        return 1;
    }
    app.run()
}
```

```qml
import hello

Button {
    text: "Clicked " + Hello.clicks + " times"
    onClicked: Hello.click()
}
```

```python
rattle_qt_app(name = "hello")   # src/main.rt, with qml/ built into the program
```

![Game of Life: the rules and the model in Rattle, the UI in QML](docs/images/life.png)

![The ray tracer viewer: Rattle's verified ray tracer renders on its own threads, and QML shows each pass](docs/images/tracer.png)

## What's here

| | |
|---|---|
| [qt/](qt) | The `qt` crate: `App`, the `qobject!`, `list_model!` and `gadget!` macros, models, images, and the classes under them. |
| [bridge/](bridge) | The C ABI ([rattlebridge.h](bridge/include/rattlebridge.h)) and its Qt runtime, which builds each class's and each gadget's `QMetaObject` at run time. No moc and no code generation. |
| [bazel/](bazel) | `rattle_qt_app`, `qml_module`, `qml_test` and `qml_verify`, and the repository rules that find Qt and Z3. |
| [apps/hello](apps/hello) | The smallest program. |
| [apps/tally](apps/tally) | The smallest program with a verdict: C never calls it, and all of its Rattle code is proved. Life and the tracer have one too. |
| [demos/life](demos/life) | Conway's Game of Life: properties, a writable property, signals, methods with arguments, and a list model with a row per cell. It is proved never to panic, and to follow Conway's rule: [demos/life/rules](demos/life/rules). |
| [demos/tracer](demos/tracer) | A viewer for the verified ray tracer in Rattle's examples: rendering on a thread of its own, which wakes the program for each pass, and pictures served to QML. The viewer and the renderer are two programs, each with a verdict. |
| [qt/tests/counter](qt/tests/counter) | Every section of `qobject!`, gadgets in each, and a worker thread that notifies, emits and publishes a picture, checked through QML. |
| [verify](verify) | Verify, a qmllint plugin that finds binding loops in QML before it runs, including those through implicit sizes, text, anchors, positioners, layouts, `childrenRect`, JS functions and other files' components. It also finds input that Tab can't reach or leave. [verify/layout](verify/layout) proves with Z3 that a window's layout holds at every size it can have. |

## Quick start

Everything runs on x86-64 Linux, because that is all Rattle targets. WSL 2 with WSLg works.

```bash
scripts/doctor.sh                      # what this machine has and lacks
scripts/setup_bazel.sh                 # once: picks Qt, links third_party/rattle to your Rattle checkout
bazel run //demos/life                 # Game of Life, in Rattle
bazel run //demos/tracer               # the ray tracer viewer, in Rattle
bazel test //...                       # every check, with the programs built by Rattle's compiler
scripts/check_with_rustc.sh            # the qt crate and the programs, compiled by rustc: seconds, not hours
bazel test //bridge/...                # the runtime's own checks, which need no Rattle compiler
bazel test //demos/life:verify         # one program's QML: types, binding loops, focus, layout
scripts/lint_qml.sh                    # qmllint over the QML, with Verify: no binding loops
```

[docs/getting-started.md](docs/getting-started.md) covers installing Qt, Bazel and Rattle, and writing your first program.

## Documentation

- [Getting started](docs/getting-started.md): setup, a first program, running and testing it.
- [The qt crate](docs/qt-crate.md): `qobject!`, `list_model!`, `gadget!`, threads, pictures, and the classes under the macros.
- [Programs with a verdict](docs/proved-programs.md): `apps/tally`, Life and the tracer, whose Rattle code is all proved, and what that covers.
- [Bazel rules](docs/bazel.md): `rattle_qt_app`, `qml_module`, `qml_test`, `qml_verify`, and how Qt is found.
- [How it works](docs/architecture.md): the C ABI, the runtime, and why it is built this way.
- [Verifying QML](docs/verification.md): what qmllint and the Verify plugin check, the proofs about layouts, and how to add a check.
- [Troubleshooting](docs/troubleshooting.md): what the bridge's messages mean, and common problems.

## Safety

The bridge keeps a few rules, and aborts with a message when a program breaks one, rather than misbehaving later:

- QML calls Rattle objects on the GUI thread, one call at a time. `Object` and `Model` may be sent to other threads, to notify and emit from there; QML hears of it on the GUI thread.
- QML never calls an object while one of its methods runs, so a method has its `&mut self` to itself. What it notifies or emits reaches QML after it returns.
- Signatures are checked when a class is made, and ids when they are used.
- Objects live until the process exits, so QML never holds a dangling one.

[bridge/tests/misuse_test](bridge/tests) breaks each rule on purpose and checks the message.

## Limits

- Code that C calls must be built unproved in Rattle, so a program with callbacks is unproved. The crates it uses keep their proofs, but an unproved build runs an `asm fn`'s reference code in place of its machine code, so the ray tracer took twice as long in one ([troubleshooting](docs/troubleshooting.md#slower-than-rattles-own-programs)). [Programs with a verdict](docs/proved-programs.md) have no callbacks.
- Types are `bool`, `int` (32 bits in QML), `double`, `string`, objects, and gadgets: structs that QML holds by value and changes field by field. QML can't make a gadget's value from a JS object yet, only change one it was given. Lists go through list models; there are no maps or arrays as values yet.
- A list model tells QML that rows changed or that everything did (`changed`, `reset`), not that rows were inserted, removed or moved, so a `ListView` can't animate those.
- QML can't pass objects to Rattle methods yet, only get them from properties and results.
- Objects are made in Rattle and exposed as singletons of the program's QML module: QML can't create them (no `QML_ELEMENT`). qmllint knows the singletons' types from their `qobject!` declarations; qmlcachegen doesn't compile the QML yet.
- The runtime uses Qt's private `QMetaObjectBuilder`, and for gadgets `QMetaTypeInterface` from Qt's `QtPrivate` namespace, so it is built against a given Qt. It needs Qt 6.12 or newer, and is tested with 6.12.1.
- Rattle is a research preview.

## Working on it with Claude Code

[CLAUDE.md](CLAUDE.md) and the skills in [.claude/skills](.claude/skills) teach a coding agent to make a program, add a class, run the checks, and change the C ABI everywhere it has to change.

## License

This repository is licensed under the GNU Lesser General Public License, version 3 only ([COPYING.LESSER](COPYING.LESSER)), which adds to the GNU General Public License, version 3 ([COPYING](COPYING)). Rattle and its ray tracer, which the tracer demo uses, are under the Apache License 2.0, and Qt is under its own licenses.
