# The qt crate

`qt` ([qt/src/lib.rt](../qt/src/lib.rt)) is how a Rattle program uses Qt Quick. `rattle_qt_app` adds it to every program. Its macros (`qobject!`, `list_model!` and `gadget!`) sit on a small run-time layer, and you can use that layer directly too.

## The application

```rust
fn main() -> u8 {
    let app = qt::App::new();          // first, on the main thread
    // make objects and expose them
    if !app.load_module("hello") {     // qrc:/qt/qml/hello/Main.qml
        return 1;
    }
    app.run()                          // the event loop, until the last window closes
}
```

- `App::new()` makes the `QGuiApplication` and the QML engine, with the process's arguments. Its thread becomes the GUI thread.
- `app.load_module(uri)` loads the `Main.qml` of a QML module built into the program. `rattle_qt_app` builds `qml/` as the module named after the package, so `load_module("hello")` in `apps/hello`. Dots in a URI are folders: `"demos.life"` loads `qrc:/qt/qml/demos/life/Main.qml`.
- `app.load(url)` loads any URL or file path.
- Both return `false` when the QML made no window or other root object. QML's errors have been printed by then.
- `app.run()` gives the exit status for `main`.

## qobject!

```rust
qt::qobject! {
    Counter {
        properties { count: i64, is_even as isEven: bool }
        writable { step: i64 => set_step }
        signals { wrapped(count: i64) }
        methods { bump(), add(amount: i64) -> i64 }
    }
}
```

`qobject!` says what QML sees of a type. Every section may be left out, and those present come in this order. QML's reads, writes and calls run the type's own methods of the same names:

| Section | QML sees | You write |
|---|---|---|
| `properties { count: i64 }` | a read-only property `count`, and its signal `countChanged()` | `fn count(&self) -> i64` |
| `writable { step: i64 => set_step }` | a property that QML can also write | `fn step(&self) -> i64` and `fn set_step(&mut self, this: &Object, step: i64)` |
| `signals { wrapped(count: i64) }` | a signal, with `onWrapped` handlers | nothing |
| `methods { add(amount: i64) -> i64 }` | a method that QML can call | `fn add(&mut self, this: &Object, amount: i64) -> i64` |

A method with no `->` returns nothing. `this` is the object that QML sees, for notifying and emitting.

What a method notifies and emits reaches QML before the method returns to it. So a binding should only call methods that notify nothing, such as one that computes a value: a method that changes what the binding reads makes QML evaluate it again while it evaluates, and report a binding loop.

Each member's name is its own: a name in both `properties` and `writable`, or a signal named like a property's notifier (`countChanged`), aborts with `member declared twice`.

`name as qmlName` gives QML another name, usually a camelCase one, while Rattle keeps its own: `image_width as imageWidth: i64` reads `fn image_width(&self)`, and QML sees `imageWidth`.

`qobject!` also writes these, on the type:

| | |
|---|---|
| `Counter::class()` | The `Class` that QML sees. Make it once, then make each object with its `create(value)`. |
| `counter.into_object()` | One object of a class of its own: `Counter { .. }.into_object()`. |
| `counter.expose()` | With `singleton Counter { .. }` only: makes the one object and exposes it to QML as the singleton `Counter`, as below. It gives the `Object`. |
| `Counter::changed(this, "count")` | Tells QML that a property changed, by its name in Rattle, so bindings that use it read it again. A name that isn't a property's panics. |
| `Counter::changed_all(this)` | Tells QML that every property changed. |
| `Counter::wrapped(this, count)` | Emits a signal. There is one of these for each signal. |

### Singletons

A program hands QML its objects as singletons of its QML module. `singleton` before the type's name declares one, named after the type, and `counter.expose()` makes it. Call that in `main`, before `load_module`:

```rust
qt::qobject! {
    singleton Counter {
        properties { count: i64 }
    }
}

fn main() -> u8 {
    let app = qt::App::new();
    Counter { count: 0 }.expose();
    if !app.load_module("counter") {
        return 1;
    }
    app.run()
}
```

QML that imports the module sees the object by its type's name. A check that `RB_LOAD_QML` loads imports the module too:

```qml
import QtQuick
import counter

Text { text: "Counted " + Counter.count }
```

[scripts/lint_qml.sh](../scripts/lint_qml.sh) gives qmllint the types of each program's singletons and gadgets, which [scripts/qmltypes.py](../scripts/qmltypes.py) reads from the `qobject!` and `gadget!` declarations in its `src/`. So qmllint checks each use of them, such as a misspelt property. A name is exposed once, before the first load, and starts with a capital letter, as types do. Other objects reach QML through properties and results of type `Object`.

A setter decides whether to notify, as `set_name` in [getting started](getting-started.md#your-first-program) does: notify only when the value really changed, or QML's bindings run in a loop.

### Types

| Rattle | QML |
|---|---|
| `bool` | `bool` |
| `i64`, `i32` | `int`, which has 32 bits: an `i64` outside its range reaches QML clamped |
| `f64` | `double` (`real`) |
| `String` | `string` |
| `Object`, `Model` | an object: another bridge object, or a list model. QML gets these from properties and results; it can't pass them to methods yet. |
| a struct that `gadget!` declares | a gadget: a value with fields, as below |

A type of your own can take part by implementing `QmlType` and `ToQml`, `FromQml` or `ToArg`, as long as it is one of these to QML.

## gadget!

A gadget is a struct that QML holds by value, as it holds a C++ `Q_GADGET` such as `point` or `font`, and whose fields it reads and writes by name.

```rust
#[derive(Clone)]
struct Size {
    width: i64,
    height: i64,
}

qt::gadget! {
    Size { width: i64, height: i64 }
}
```

`gadget!` lists every field of the struct, with its type: `bool`, `i64` or `i32`, `f64`, `String`, or another gadget. `name as qmlName` gives a field another name in QML. The struct may then be the type of a property, an argument, a result, a signal's argument, or a list model's role:

```rust
qt::qobject! {
    Window {
        writable { size: Size => set_size }
        signals { resized(size: Size) }
        methods { area(of: Size) -> i64 }
    }
}
```

```qml
Text { text: window.size.width + " × " + window.size.height }
Button { onClicked: window.size.width = 640 }
```

- A value is a copy. QML gets one from a property, a result or a signal, and Rattle gets one from an argument or a write.
- A field that QML writes through a writable property, as `window.size.width = 640`, calls the setter with the whole new value. The setter notifies, as any setter does. A field of a gadget inside a gadget is written the same way: `window.frame.size.width = 640` calls the setter with the whole new frame.
- QML can change a value that a method gave it, and pass it back to another. It can't make one from a JS object: `window.size = {width: 640, height: 480}` throws `Cannot assign QJSValue to Size`.
- `===` compares two values field by field, and `JSON.stringify` writes them out.
- A worker thread may emit a signal that carries one.
- The gadget's name is the struct's. It is declared to the bridge when a signature first names it, so two structs of one name, in two crates, abort with `gadget declared again with other fields`. A name that is already a type, such as `QSize`, aborts too.

## list_model!

A list model gives QML rows, which a `Repeater`, `ListView` or `GridView` shows with a delegate. The delegate reads each row's values by role name.

```rust
struct Cells {
    world: Rc<RefCell<World>>,
}

qt::list_model! {
    Cells {
        roles { alive: bool, age: i64 }
    }
}

impl Cells {
    fn row_count(&self) -> usize { self.world.borrow().len() }
    fn alive(&self, row: usize) -> bool { self.world.borrow().alive[row] }
    fn age(&self, row: usize) -> i64 { self.world.borrow().age[row] as i64 }
}
```

`Cells { .. }.into_model()` makes the `Model`. A property gives it to QML:

```rust
qt::qobject! { Life { properties { cells: Model } /* .. */ } }

impl Life {
    fn cells(&self) -> Model { self.cells }
}
```

```qml
Repeater {
    model: life.cells
    Rectangle { required property bool alive; color: alive ? "white" : "black" }
}
```

After the rows change, tell QML:

- `model.changed(first, last)` when rows from `first` to `last` (both included) changed their values;
- `model.reset()` when the number of rows changed, or everything did.

The model and the object that owns it usually share their state, as `Rc<RefCell<..>>` above. [qt/tests/counter](../qt/tests/counter/src/main.rt) is a program with one. Roles are fixed once QML has used the model.

## Threads

QML calls objects on the GUI thread, one call at a time. Long work belongs on a thread of its own, which reports back through the object:

```rust
fn render(&mut self, this: &Object, width: i64, height: i64) {
    let state = self.state.clone();     // Arc<Mutex<State>>, shared with the getters
    let object = *this;                 // Object is Copy and Send
    thread::spawn(move || {
        let picture = trace(width, height);
        state.lock().unwrap().frame += 1;
        qt::publish_image("render", width as u32, height as u32, &picture);
        Tracer::changed(&object, "frame");
        Tracer::finished(&object, width, height);
    });
}
```

- `Object` and `Model` may be sent to other threads, which may notify, emit, `reset` and `changed` from there. QML hears of it on the GUI thread, on the next turn of its event loop.
- State that both threads use goes behind a `Mutex` or atomics, as Rattle requires anyway.
- Objects, models and `expose` belong to the GUI thread. Making one elsewhere aborts.
- A newer job usually supersedes an older one. Give each job a ticket, a number that each new one raises, and drop the results of stale ones under the lock that has it.

[qt/tests/counter](../qt/tests/counter/src/main.rt) has the smallest complete example: `count_up` notifies and publishes a picture from a thread, then emits, and its check waits for the signal and loads the picture.

## Pictures

`qt::publish_image(name, width, height, rgb)` publishes an RGB picture: 3 bytes a pixel, rows packed, at most 32768 pixels a side. It may be called from any thread. QML shows it with:

```qml
Image {
    source: "image://rattle/render?" + Tracer.frame
    cache: false
}
```

The part after `?` is ignored by the bridge. Changing it makes QML load the picture again.

## The rules

The bridge keeps these rules, and aborts with a message when a program breaks one. [Troubleshooting](troubleshooting.md) lists the messages.

- **Threads.** As above.
- **Re-entrancy.** QML never calls an object while one of its methods runs, so `&mut self` in a method is never aliased. What a method notifies or emits reaches QML right after the method returns. `App::load` runs QML at once, so calling it from inside a method aborts, and so does `expose`, which comes before loading.
- **Lifetime.** Objects and models live until the process exits. QML's collector never takes them, so QML can't hold a dangling one.
- **Panics.** A panic aborts the process, as every Rattle panic does, also inside a method that QML called.

## Under the macros

`qobject!`, `list_model!` and `gadget!` write code against a small layer that you can use directly, for classes known only at run time:

```rust
struct Hello { clicks: i64 }

const CLICKS: u32 = 0;   // ids count from 0 for each kind, in the order they're declared
const CLICK: u32 = 0;

impl qt::QObject for Hello {
    fn read(&self, _this: &Object, property: u32, out: &mut qt::Ret) {
        if property == CLICKS {
            out.int(self.clicks);
        }
    }

    fn invoke(&mut self, this: &Object, method: u32, _args: &qt::Args, _out: &mut qt::Ret) {
        if method == CLICK {
            self.clicks += 1;
            this.notify(CLICKS);
        }
    }
}

let class = qt::Class::new("Hello");
class.property("int clicks");
class.method("void click()");
class.create(Hello { clicks: 0 }).expose("Hello");
```

An object exposed by hand like this is the singleton `Hello` at run time, but has no declaration, so qmllint doesn't know its type.

- `Class::new(name)`, then `property("int count")`, `writable("bool wrap")`, `signal("settled(int generation, int period)")` and `method("void place(string pattern)")`. Each gives its id. The first `create` seals the class.
- `QObject`: `read`, `write` (optional) and `invoke`. `Args` reads arguments by position (`int(0)`, `string(1)`), and `Ret` takes a result.
- `Object`: `expose`, `notify(property)` and `emit(signal, &[Arg::Int(..), Arg::Str(..)])`.
- `ListModel` (`rows`, `data`) and `qt::model(value, &["alive", "age"])` do the same for models.
- Gadgets: `qt::declare_gadget("Size", "int width, int height")` declares one, before a signature names it. A type implementing `Gadget` (`gadget_name`, and `gadget_fields`, which pushes the fields in order) goes to QML with `out.gadget(&value)` and `Arg::Gadget(&value)`.

The C ABI under this layer is [bridge/include/rattlebridge.h](../bridge/include/rattlebridge.h). [How it works](architecture.md) explains it.
