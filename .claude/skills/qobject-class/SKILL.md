---
name: qobject-class
description: Expose a Rattle type to QML with qt::qobject!, qt::list_model! or qt::gadget! in this repo - properties, writable properties, signals, methods, list models, structs as values (gadgets), background threads and pictures. Use when adding or changing what QML sees of a Rattle object.
---

# Expose a Rattle type to QML

The reference is [docs/qt-crate.md](../../../docs/qt-crate.md), and the macros are at the end of [qt/src/lib.rt](../../../qt/src/lib.rt). [qt/tests/counter/src/main.rt](../../../qt/tests/counter/src/main.rt) uses every section.

## qobject!

```rust
qt::qobject! {
    singleton Tracer {
        properties { busy: bool, image_width as imageWidth: i64 }
        writable { wrap: bool => set_wrap }
        signals { finished(scene: String, seconds: f64) }
        methods { render(scene: String, width: i64), cancel(), area(w: i64, h: i64) -> i64 }
    }
}
```

Sections are optional, but present ones come in this order: properties, writable, signals, methods. Then write, in `impl Tracer`:

| Declared | Write |
|---|---|
| `busy: bool` in properties | `fn busy(&self) -> bool` |
| `wrap: bool => set_wrap` in writable | `fn wrap(&self) -> bool` and `fn set_wrap(&mut self, this: &Object, wrap: bool)` |
| a signal | nothing: call `Tracer::finished(this, scene, seconds)` to emit |
| `area(w: i64, h: i64) -> i64` in methods | `fn area(&mut self, this: &Object, w: i64, h: i64) -> i64` |

- Types: `bool`, `i64`/`i32` (QML int, 32 bits, clamped), `f64`, `String`, structs made gadgets with `gadget!` (below), and, for properties and results only, `Object` and `Model`.
- `rust_name as qmlName` for camelCase in QML.
- After changing state that a getter reads, call `Tracer::changed(this, "rust_name")` (Rattle's name, not QML's) or `Tracer::changed_all(this)`. A setter notifies only if the value really changed.
- One object: declare `qt::qobject! { singleton Tracer { .. } }`, then `Tracer { .. }.expose()` in `main`, before `load_module`. QML imports the module (`import tracer`) and uses `Tracer.busy`; qmllint knows its type from the declaration. Several of one class: `let class = Tracer::class();` then `class.create(value)` for each, and give them to QML through `Object` properties or method results.

## gadget!

For a struct that QML should hold by value and change field by field (a Q_GADGET), rather than a list of loose properties or a whole object:

```rust
#[derive(Clone)]
struct Size { width: i64, height: i64 }

qt::gadget! {
    Size { width: i64, height: i64 }
}
```

- List every field of the struct with its type: `bool`, `i64`/`i32`, `f64`, `String`, or another gadget. `name as qmlName` renames one for QML.
- Then use `Size` anywhere `qobject!` or `list_model!` takes a type. A writable property of it gets the whole new value in its setter when QML writes one field (`window.size.width = 640`), even one of a gadget inside it (`window.frame.size.width = 640`).
- QML can't make one from `{width: .., height: ..}`: give it values from a property or a method, which it may change and pass back.
- The name must be free: not a Qt type's (`QSize`), and not another struct's of the same name with other fields.

## list_model!

For rows that a `Repeater`/`ListView`/`GridView` shows:

```rust
struct Rows { data: Rc<RefCell<Vec<Item>>> }

qt::list_model! {
    Rows {
        roles { title: String, done: bool }
    }
}

impl Rows {
    fn row_count(&self) -> usize { self.data.borrow().len() }
    fn title(&self, row: usize) -> String { self.data.borrow()[row].title.clone() }
    fn done(&self, row: usize) -> bool { self.data.borrow()[row].done }
}
```

- `Rows { data: shared.clone() }.into_model()` gives a `Model` (Copy). Keep it in the owning object and expose it as a property of type `Model`.
- Share the state between the owner and the model with `Rc<RefCell<..>>` (GUI thread only) or `Arc<Mutex<..>>` (if a thread writes it).
- After values change: `model.changed(first, last)`. After the number of rows changes: `model.reset()`.
- In QML, delegates read roles as `required property string title`.

## Work on another thread

QML calls on the GUI thread, and a long call freezes the UI. Move the work to a thread:

```rust
fn render(&mut self, this: &Object, scene: String, width: i64) {
    let state = self.state.clone();   // Arc<Mutex<State>>, which the getters also lock
    let object = *this;               // Object is Copy + Send
    thread::spawn(move || {
        let result = work(&scene, width);
        state.lock().unwrap().result = result;
        Tracer::changed_all(&object);
        Tracer::finished(&object, scene, 0.0);
    });
}
```

- Workers may notify, emit, `publish_image` and change models. QML hears it on the GUI thread, on the next event-loop turn.
- Workers must not make objects or models, or call `expose` or `App::load`: the bridge aborts.
- Supersede old jobs with a ticket number in the shared state, as [demos/tracer/src/main.rt](../../../demos/tracer/src/main.rt) does.

## Pictures

`qt::publish_image("name", width, height, &rgb)` with 3 bytes a pixel. QML: `Image { source: "image://rattle/name?" + counter; cache: false }`, bumping `counter` (a property) after each publish.

## Don't

- Don't call `expose` or `App::load` inside a method: the bridge aborts. Return objects from methods or properties instead.
- Don't keep `&mut` borrows of shared state across a call to code that might call back. The bridge never calls back during a method, but your own `RefCell`s still panic if borrowed twice.
- Don't panic on QML's input. A panic aborts the whole program. Validate arguments and ignore or report bad ones (see `render`'s size check in the tracer).

## Then

Extend the program's QML check to cover the new API (every property, signal, method), and run `/run-checks`.
