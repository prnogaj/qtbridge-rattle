# Troubleshooting

## The bridge's messages

The bridge aborts with `rattlebridge: <what>: '<detail>'` when a program breaks one of its rules. The process ends with SIGABRT.

| Message | Cause | Fix |
|---|---|---|
| `unknown type: 'X'` | A signature uses a type the bridge doesn't know. | Use `void bool int double string object`, or `real`, `QString`, `QObject*`, or a gadget declared before. With `qobject!`, use the Rattle types that `QmlType` names. |
| `bad declaration`, `void parameter`, `void property` | A signature that isn't `type name` or `[type] name(type arg, ...)`. | Fix the signature. |
| `object parameter` | A signal or a method takes an object. The bridge can pass objects to QML as properties and results only. | Make it a property, or a method's result. |
| `member declared twice: 'Class.name'` | Two members of one class share a name, or a signal is named like a property's notifier (`countChanged` for `count`). | Rename one. With `qobject!`, a name in both `properties` and `writable` does this. |
| `class is sealed: 'Name'` | A property, signal, method or callback was declared after the class's first object. | Declare everything first. With `qobject!` this can't happen. |
| `no such property`, `no such signal` | An id beyond what the class declared. | Count ids from 0 for each kind, in the order declared. With `qobject!` this can't happen. |
| `wrong number of signal arguments`, `signal argument of the wrong type` | `Object::emit` (or `rb_emit`) with arguments that don't match the signal's declaration. An int may stand for a double; nothing else converts. | Match the declaration. With `qobject!`'s emitters this can't happen. |
| `first row is after last row` | `model.changed(first, last)` with `first > last`. | Give the range in order. A range past the last row is fine: it is cut to the rows there are. |
| `called before rb_app_init: 'rb_object_new'` | An object or model was made before the `App`. | Make the `App` first in `main`. |
| `must be called on the GUI thread: 'rb_object_new'` | An object, a model, `expose` or `App::load` was made or called on another thread. | Make objects on the GUI thread. Send `Object` to workers, and notify from there. |
| `cannot be called from inside a callback: 'rb_expose'` | `expose` or `App::load` was called from inside a method that QML called. | Expose objects in `main`, before loading the QML. To hand QML a new object later, return it from a method or a property. |
| `exposed name doesn't start with a capital letter: 'hello'` | `expose` with a name that can't be a QML singleton's. Singletons are types, whose names start with a capital letter. | Name it as a type, `Hello`. `qobject!`'s `singleton` form names it after the struct. |
| `name exposed twice: 'Hello'` | Two objects exposed under one name. | Give each its own name, or expose one and hand QML the other through a property. |
| `exposed after rb_app_load: 'Hello'` | `expose` after `App::load` or `load_module`. The QML that would use the object is already loaded. | Expose every object in `main`, before loading. To hand QML a new object later, return it from a method or a property. |
| `exposed objects need a module's URL, qrc:/qt/qml/<uri>/<file>: 'main.qml'` | The first `App::load` loaded a file outside a QML module while objects were exposed, so they have no module to join. | Load with `load_module`, or a `qrc:/qt/qml/<uri>/..` URL. |
| `the application has finished: 'rb_app_init'` | `App::new`, `load`, `run` or `expose` after `run()` returned. | Make one `App`, and end `main` after `run()`. |
| `roles are fixed once QML has used the model` | A role was added after QML read the model. | Declare roles when making the model, as `list_model!` does. |
| `image data is too short`, `image is larger than 32768 pixels a side` | `publish_image` with fewer than `width * height * 3` bytes, or a huge picture. | Check the sizes. |
| `bad gadget name`, `gadget name is taken by another type` | A gadget declared with a name that isn't an identifier, or that is a type already: one of the bridge's (`int`, `string`...) or Qt's (`QSize`, `QColor`...). | Rename the struct. |
| `gadget declared again with other fields` | Two gadgets of one name with different fields, such as two structs of one name in two crates. | Rename one. |
| `gadget field of type void or object`, `gadget field declared twice` | A field that QML can't hold by value, or two fields of one name. | Fields are `bool int double string`, or gadgets declared before. |
| `no such gadget` | A gadget's value, by a name that was never declared. | `gadget!` declares its struct when a signature first names it. A value put by hand before that needs `qt::declare_gadget` first. |
| `wrong number of gadget fields`, `gadget field of the wrong type` | A gadget's value whose fields don't match its declaration. An int may stand for a double; nothing else converts. | Push the fields in order. With `gadget!` this can't happen. |
| `not a gadget argument` | `rb_arg_gadget` on an argument that isn't a gadget. | Read each argument by its declared type. With `gadget!` this can't happen. |
| `result of the wrong type` | A read or a method gave a gadget where its declaration says another type, or something else where it says a gadget. | Give the declared type. With `qobject!` this can't happen. |
| `the application was made before: 'rb_served_init'` | `rb_app_init` ran first. | Begin with `served::init`, and don't use the `qt` crate in the same program. |
| `served method takes more than four arguments`, `type that an event can't carry`, `bad model declaration` | A member of `served::object` that events can't carry. | See [Events](proved-programs.md#events). |
| `called before rb_served_start`, `started twice` | `served::start` left out, or called again. | Call it once. With the `served` crate the first can't happen. |
| `served object used outside rb_served_next` | QML was loaded with `rb_app_load`, so nothing answers it. | Load with `served::start`. |
| `the application has not finished: 'rb_served_status'` | `served::status` before `served::next` returned false. | Call it after the loop. |
| `event was not answered`, `event wants no such reply`, `event has no such argument`, `event was changed`, `event's object has no such property`, `event's object has no such model`, `no event has come yet` | A reply or a read that the event has no place for. | Follow its `wants` and `takes`. In a program with a verdict this can't happen. |
| `no reply for property 0 of served object 0, so QML gets a default` (a warning) | `finish` found a reply still due. | Answer that property or method. |
| `served object 0 has no signal 0 that takes what was pushed, so none is emitted` (a warning) | `emit` with a wrong number, or arguments that don't fit the signal. | Match its declaration. An int may stand for a double. |
| `can't run ...` (a warning) | The program that `served::program_output` names isn't there, or can't be executed. | Give its path from this program's folder, and list it in the rule's `programs`. |
| `there is no served object 3 to wake`, `rb_served_wake before rb_served_init wakes nothing` (warnings) | `rb_served_wake` with a wrong id, or too early. | Use the `Waker` that `event.waker()` gives. |
| `model 0 of served object 0 has -1 rows, so QML gets none` (a warning) | A negative reply to `Ask::Rows`. | Reply with the number of rows. |

A program's own panics end with SIGILL, as every Rattle panic does. `Counter::changed(this, "cuont")`, a misspelt property, panics with `Counter has no property cuont`.

## The program starts, but no window shows

- `app.load_module(..)` returned `false` and `main` returned 1. Qt printed why just before. The usual causes:
  - `module "common" is not installed`: the QML imports a module that isn't linked in. Add its `qml_module` to `cc_deps`.
  - `No such file or directory` for `qrc:/qt/qml/<uri>/Main.qml`: `load_module` was given another URI than the module's. The default URI is the package's last folder.
  - A QML error in `Main.qml`, with its line.
- `ReferenceError: Hello is not defined`: the QML file doesn't `import` the program's module, as `import hello`, or no object was exposed under that name. Checks that `RB_LOAD_QML` loads import it too.
- Under WSL, `Could not load the Qt platform plugin "xcb"`: install `libxcb-cursor0`, or use WSLg's Wayland with `QT_QPA_PLATFORM=wayland`.

## The program crashes

- **SIGSEGV deep in Qt, at start or when a window opens:** the stack is too small. Qt runs on `main`'s stack, with `foreign_stack` bytes (4 MiB). Raise it in `rattle_qt_app`, and check `ulimit -s`, which it comes out of.
- **SIGILL:** a Rattle panic, such as an index out of range or an `unwrap()` of `None`. The message is printed above.
- **SIGABRT with `rattlebridge:`:** see the table above.

## QML doesn't update

- A property's getter changed its answer, but nothing told QML: call `Type::changed(this, "name")` after the change, or `changed_all(this)`.
- A model's rows changed: call `model.changed(first, last)`, or `model.reset()` when their number changed.
- An `Image` keeps the old picture: give it `cache: false`, and change its URL after `?` each time, as `"image://rattle/render?" + frame`.
- A notification from a worker thread shows on the next turn of the event loop, not at once. A check that reads right after starting work has to wait for it, with a `Connections` or a `Timer`.

## Slower than Rattle's own programs

A program made with `rattle_qt_app` is an unproved build, since C calls into it. An unproved build runs the reference code of an `asm fn`, written in Rattle, and not its machine code. So a crate with a kernel in assembly, as the ray tracer's fast renderer has, is much slower there.

A [program with a verdict](proved-programs.md) can't have an `asm fn` beside Qt either. Put the work in a program of its own with no Qt, and run it with `served::program_output`, as the tracer does. On a 22-thread laptop, for the room at 960 × 540:

| | `fast::render` | the whole run |
|---|---|---|
| The renderer, built unproved | 42 s | |
| The renderer with its verdict | 21 s | 29 s |
| Rattle's own demo | | 28 s |
| The viewer's last pass | 19 s | 27 s |

The rest of a run, about 8 s for the room, builds the scene and checks it. The viewer runs the renderer once for each of its four passes, so it takes about 60 s in all for this picture.

## Building

- **`No Qt 6 found`**: run `scripts/setup_bazel.sh`, or set `QT6_DIR`.
- **`Qt 6.4.2 found, and Qt 6.12 or newer is needed`**, or the runtime's `#error "The bridge needs Qt 6.12 or newer"`: the Qt found is too old, often a distribution's. Install Qt 6.12 under `~/Qt` ([getting-started.md](getting-started.md)) and run `scripts/setup_bazel.sh` again.
- **`private/qmetaobjectbuilder_p.h: No such file`**: the system's Qt lacks its private headers. Install its private-headers package (`qt6-base-private-dev` on Debian and Ubuntu), or Qt under `~/Qt`, which has them.
- **Bazel uses an old Qt after installing a new one**: run `scripts/setup_bazel.sh` again. It rewrites `user.bazelrc`, and Bazel finds Qt again.
- **`third_party/rattle` is missing**: run `scripts/setup_bazel.sh`, with `RATTLE=path/to/rattle` if your checkout isn't at `~/rattle-src/rattle`.
- **The Rattle programs don't build, and `third_party/rattle/build/rattle` is missing**: the Rattle compiler isn't bootstrapped yet. Until it is, `scripts/check_with_rustc.sh` checks the Rattle code with rustc, and `bazel test //bridge/...` checks the runtime.

## Environment variables

| Variable | |
|---|---|
| `RB_LOAD_QML=file.qml` | Loads this file in place of the program's QML, such as a check. `qml_test` sets it. |
| `RB_QML_SOURCE=uri=dir[:uri=dir...]` | Loads a built-in module's QML from its source folder, so QML edits show on the next start without a rebuild. |
| `RB_SCREENSHOT=file.png` | Saves the first window after `RB_SCREENSHOT_DELAY` ms (default 3000), then quits. |
| `RB_FONT_DIR=dir` | Uses Segoe UI from this folder. Under WSL, Windows' own is used by default. |
| `RB_RATTLE_DIR=dir` | The tracer's Rattle checkout, for the example's reference pictures. Default `~/rattle-src/rattle`. |
| `QT_QPA_PLATFORM=offscreen` | Runs without a display, as the tests do. |
| `QT6_DIR`, `RATTLE` | For `scripts/setup_bazel.sh`: which Qt, and which Rattle checkout. |
