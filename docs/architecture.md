# How it works

```
 QML ──reads, writes, calls──▶ RbObject (a QObject with a QMetaObject built at run time)
                                   │
                                   ▼  read / write / invoke callbacks, through the C ABI
                              Rattle: the qt crate's trampolines ──▶ your type's methods
                                   │
 QML ◀──notify, emit, model changes, queued to the GUI thread──┘
```

## Layers

1. **The C ABI**, [bridge/include/rattlebridge.h](../bridge/include/rattlebridge.h). It uses only what Rattle's FFI can pass: integers, `bool`, `double`, opaque pointers, `extern "C" fn` pointers, and byte slices as a pointer and a length. Any language with a C FFI could use it, and the runtime's tests call it from C.
2. **The runtime**, [bridge/src/runtime.cpp](../bridge/src/runtime.cpp), about 1,400 lines of C++ against Qt 6.12 or newer.
3. **The qt crate**, [qt/src/lib.rt](../qt/src/lib.rt): safe Rattle types over the ABI, and the `qobject!`, `list_model!` and `gadget!` macros.
4. **The Bazel rules**, [bazel/defs.bzl](../bazel/defs.bzl): a program with its QML built in.

## Classes without moc

A C++ class gets its meta-object from moc, at build time. Rattle has no procedural macros and no build scripts to drive a generator, so this bridge describes a class at run time, with signature strings:

```c
rb_class *c = rb_class_new(S("Life"));
rb_class_property(c, S("int generation"), false);       // property 0
rb_class_signal(c, S("settled(int generation, int period)"));  // signal 0
rb_class_method(c, S("void place(string pattern)"));    // method 0
```

`qobject!` writes these strings from its sections, with `QmlType` naming each Rattle type. When the first object of a class is made, the runtime parses them and builds a `QMetaObject` with Qt's `QMetaObjectBuilder`. Signals come first, then one `<name>Changed()` signal for each property, then methods. Each `RbObject` returns that meta-object, and its `qt_metacall` sends QML's reads, writes and calls to the class's callbacks, with the ids that the program declared.

`QMetaObjectBuilder` is private Qt API. That is the price of not generating code. The bridge uses a small part of it, which has been stable through Qt 6. The bridge needs 6.12 or newer, and is tested with 6.12.1.

## Gadgets without moc

A C++ `Q_GADGET` gets a meta-object from moc and a meta-type from `Q_DECLARE_METATYPE`. A gadget here gets both at run time, when it is declared:

```c
rb_gadget_declare(S("Size"), S("int width, int height"));
```

- Its `QMetaObject`, built with `QMetaObjectBuilder`, has a property for each field, and the flag that sends property access to its static metacall. That reads and writes a field of the value that Qt hands it.
- Its `QMetaType` is made from a `QMetaTypeInterface` of the bridge's own, with the `IsGadget` flag and functions that make, copy, move, compare and destroy a value. It is registered under the gadget's name, so the meta-objects of classes that name it find it.

QML then treats the type as it treats a gadget from C++: it makes values with it, reads and writes their fields, and writes a changed value back through the property it came from.

A value is its gadget and its fields, as `QVariant`s. It crosses the C ABI as an `rb_args` of its fields, so the calls that push and read arguments push and read fields too. `rb_ret_gadget` and `rb_push_gadget` check the fields against the declaration.

`QMetaTypeInterface` is in Qt's `QtPrivate` namespace. Every program built against Qt 6 has instances of it compiled in, so Qt keeps its layout through Qt 6, and gives it a revision number for what it adds.

## Callbacks

A class has four callbacks, each given the context pointer that its object was made with:

| Callback | When |
|---|---|
| `read(ctx, property, out)` | QML reads a property. |
| `write(ctx, property, value)` | QML writes a writable property. |
| `invoke(ctx, method, args, out)` | QML calls a method. |
| `drop(ctx)` | The object dies, which in an application made with `rb_app_*` is never. |

The qt crate's context is a `Slot`, holding the `Object` handle and a `Box<dyn QObject>`. Its trampolines turn the call into `read(&self, ..)`, `write(&mut self, ..)` and `invoke(&mut self, ..)`, and `qobject!`'s `impl QObject` turns the ids into calls of your methods.

## Notifications are queued

`rb_notify`, `rb_emit`, `rb_model_reset` and `rb_model_changed` don't call QML. They queue the work, and the GUI thread runs it:

- **after a method call or a write that queued something**, as the outermost callback returns, so QML sees the change before the call returns to it. Everything queued so far goes with it, in order;
- **after a read**, on the next turn of the event loop, because a read happens inside a binding that must not see its inputs change while it evaluates;
- **from other threads**, on the next turn of the event loop.

A method that queues nothing, such as one a binding calls to compute a value, delivers nothing, so what other threads queued doesn't land in the middle of a binding. A method that does queue changes them at once, so bindings should call only methods that don't. When a handler that runs during delivery calls a method that queues more, the new work goes after what was queued before it.

This keeps three promises:

1. QML never runs inside a callback, so QML never calls an object while one of its methods runs, and `&mut self` is never aliased.
2. A thread can notify without touching Qt objects that belong to the GUI thread.
3. QML runs on Qt's stack, never on the small stack that Rattle lends to the C code it calls.

The calls that would run QML at once, `rb_app_load` and `rb_app_exec`, abort when made from inside a callback, so the first promise can't be broken by accident. So does `rb_expose`, which has to come before them.

## Models

`rb_model_new` makes a `QAbstractListModel` with two callbacks, `rows(ctx)` and `data(ctx, row, role, out)`. Role `i` is `Qt::UserRole + i`, named by `rb_model_role`. `rb_model_changed` emits `dataChanged` for a range of rows, clamped to the rows there are, and `rb_model_reset` resets the model.

## Pictures

`rb_image_publish` copies an RGB picture into a table, under its name, behind a mutex. The image provider `image://rattle/` reads from that table on QML's loader threads. So a worker thread can publish while QML shows the previous picture.

## The application

`rb_app_init` makes the `QGuiApplication` and a `QQmlApplicationEngine`. It reads the process's arguments from `/proc/self/cmdline`, because a Rattle `main` has no `argc` and `argv` to give it. `rb_app_load` loads a URL, and `rb_app_exec` runs the event loop.

Under Rattle, C code runs on the stack of the Rattle function that calls it, with the room that `foreign_stack` sets. Qt's event loop, the QML engine and the scene graph run under `main`, so `rattle_qt_app` sets 4 MiB.

## Served programs

A [program with a verdict](proved-programs.md) can't have an `extern "C" fn`, so the runtime turns the calls around. `rb_served_next` switches to a second stack, on the same thread, where Qt runs. The switch is a few lines of assembly, since `swapcontext` makes a system call each time, which made a step of Life half as slow again. When QML reads, writes or calls, the runtime fills in the `rb_event` and switches back, so `rb_served_next` returns in the middle of QML's call. The next `rb_served_next` ends that call. The rest of the runtime doesn't differ: the switch sits behind the same callbacks that other classes and models have, and notifications wait for the end of the call as usual.

A worker thread has no event to answer, so `rb_served_wake` posts one to Qt's event loop. It isn't queued with the notifications, which are delivered as a call ends: an object that wakes itself for each step of some work would then keep Qt from anything else.

Qt's JavaScript engine takes any stack but the thread's own for an overflow, so `rb_served_init` has it count calls instead, with `QV4_MAX_CALL_DEPTH`, before it makes the engine.

## Lifetime

Objects and models are made with `QQmlEngine::CppOwnership` and never deleted, so QML's collector can't take them, and a handle in Rattle never dangles. `Object` is `Copy`: a handle, not an owner. This suits applications, whose objects live as long as their window. Objects that come and go are a gap, listed under [Limits](../README.md#limits).

## Checks

A program's QML check runs it with the check in place of its window (`RB_LOAD_QML`), so it drives the same objects the UI does. Rattle's compiler takes hours to bootstrap, so two kinds of check work without it:
- `scripts/check_with_rustc.sh` compiles the `qt` crate and the programs with rustc, which reads Rattle's Rust dialect, and runs the same QML checks.
- `bridge/tests/misuse.c` calls the C ABI from C to break each of the bridge's rules.

Only `bazel test //...`, with Rattle's compiler, shows that Rattle accepts the code.

## Why not...

- **...events for every program?** Callbacks are faster, take gadgets, and let a worker thread notify QML itself. A served program gives those up for a verdict.
- **...a C++ host that calls into Rattle?** The first version had one. With Rattle owning `main`, a program is one Rattle binary, and is built and run like any other.
- **...generating C++ with moc?** Rattle has no build scripts or procedural macros to drive it. Signature strings need nothing but `macro_rules!`.
- **...singletons, and not context properties or required properties?** `rb_expose` records each object, and the first `rb_app_load` registers it with `qmlRegisterSingletonInstance` in the module whose URL it loads. Unlike a context property, a singleton has a type that qmllint can know: [scripts/qmltypes.py](../scripts/qmltypes.py) writes it from the `qobject!` declarations, as Qt's `qmltyperegistrar` does from moc's output. Unlike required properties, a singleton needs nothing in the QML's root item, so a check can replace a program's QML and use the same objects, and every file of the module reaches it without passing it down.
