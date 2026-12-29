# Programs with a verdict

A program made with `rattle_qt_app` is built unproved, because Qt calls its `extern "C" fn`s and Rattle gives no verdict to a program that has one. A program made with `rattle_qt_proved_app` has none. It asks for events in a loop, so C never calls it, and Rattle proves all of its code.

[apps/tally](../apps/tally) is the smallest one. [demos/life](../demos/life/src/main.rt) has signals and a list model, and [demos/tracer](../demos/tracer/src/main.rt) a worker thread and pictures. In tally, QML may pass it any int, at any time, and it is proved that the count stays within its limit, that every read is answered with the right type, and that the event loop never panics.

```rattle
#![total]

use served::Event;

#[derive(Drop)]
struct Tally {
    count: i32,
}

served::object! {
    mod members;
    Tally {
        properties { count: i32 }
        methods { clear() }
    }
}

impl Tally {
    fn count(&self) -> i32 {
        self.count
    }

    fn clear(&mut self, event: &Event) {
        self.count = 0;
        Tally::changed_all(event);
    }
}

#[partial]
fn main() -> u8 {
    served::run(Tally { count: 3 }, b"qrc:/qt/qml/tally/Main.qml")
}
```

## Declaring an object

`served::object!` is `qobject!` for these programs, and [qt/served/src/lib.rt](../qt/served/src/lib.rt) says what each section calls. The sections, all optional and in this order, are `properties`, `writable`, `signals`, `methods`, `models` and `wake`. These differ from `qobject!`:

- Types are `bool`, `i32`, `f64` and `String`. There are no gadgets, and a method takes at most four arguments. A signal may have any number.
- Methods and setters take `event: &Event`, and pass it to what tells QML of a change: `Tally::changed_all(event)`, `Tally::changed(event, members::Property::count)`, or a signal, `Tally::settled(event, 2)`. A misspelt member doesn't compile. `mod members;` names the module that has these.
- A list model is a section of the object, `models { cells { alive: bool, age: i32 } }`. `fn cells(&self) -> usize` gives its number of rows. `fn alive(&self, row: usize) -> bool` gives a role, and may require a row below that number: the macro checks it, and the program's proof sees the check, as Life's does.

The macro writes `impl served::Object`, whose contract is that each event gets its answer. So the proofs need no loop invariant from the program, and `proofs/Lib.antt` is only the default tactic. `#![total]` has Rattle prove that each answer ends and doesn't panic. Rattle lets no macro of another crate write that mark, so the whole crate gets it, and `main` is `#[partial]`, as setting up may abort. Leave both out, as the tracer does, to be held only to answering.

## Threads, pictures and other programs

A worker thread can't have an `Event`. It gets `event.waker()`, sends its result over a channel, and calls `waker.wake()`. The program then gets an event of its own, once Qt is idle, which runs the method that `wake { hear }` names. That method takes the result and tells QML. [demos/tracer](../demos/tracer/src/main.rt) does this.

`served::publish(b"render", width, height, &rgb)` publishes a picture, which QML shows from `image://rattle/render`.

Rattle refuses an `asm fn` in a verdict with foreign code, so a crate with a kernel in assembly, as the ray tracer's fast one is, can't be in a program with Qt. Put it in a program of its own, and start that on a worker thread with `served::Program::start(&["render/render", "room"])`. Its `read(&mut bytes)` waits for the next bytes that the program writes, and dropping it ends the program. `programs = [..]` in the rule builds it too. Each of the two has a verdict, and that of the other program needs no axioms of the bridge. Nothing proves that the two agree on what they pass, so check what comes back.

## Events

This is what is under `object!`. A program with several objects uses it, as [qt/served/tests](../qt/served/tests/src/main.rt) does.

An event is a read, a write or a call that QML is waiting on. `served::next(&mut event)` runs Qt until there is one, and returns false once the application has ended. The `served` crate ([qt/served/src/lib.rt](../qt/served/src/lib.rt)) has the methods that say what the event is and that answer it.

`event.ask()` says what QML does, and to which member. Each kind of member is numbered in the order it is declared:

| Declared as | `ask()` | Answer |
|---|---|---|
| `int count` | `Read(0)` | `reply_int` |
| `writable bool wrap` | `Read` as above, and `Write(1)` | Take `event.bool(0)` |
| `void paint(int index, bool alive)` | `Call(0)` | Take `event.int(0)` and `event.bool(1)`, and reply if it has a result |
| `model cells(bool alive, int age)` | `Rows(0)` | `reply_int`, with how many rows |
| | `Data { model: 0, row, role }` | Reply with the type of that role |
| | `Wake` | None: a `Waker` of the object was used |
| `signal settled(int period)` | | `event.emit(0, &[Arg::Int(2)])`, while answering any event of the object |

Types are `bool`, `int`, `double` and `string`. When a model's rows change, `event.rows_changed(model, first, last)` says so, and `event.reset(model)` when their number does.

Its contracts are the protocol, so a program that breaks it doesn't build:

- `next` needs the last event answered. `served::serve` is a loop with that invariant. A loop of your own needs it in `proofs/Invariants.antt`, as [the test's](../qt/served/tests/proofs/Invariants.antt) has.
- `reply_int` needs an event that wants an int, and leaves one that wants nothing. So a second reply, or one of the wrong type, isn't provable. The other replies are alike.
- `finish` answers whatever is still due with false, 0 or `""`, and the bridge warns when it had to.
- An `Event` can't go to another thread.

`notify` tells QML that a property changed. As in other programs, QML hears of it once the call is answered, before the call returns to QML.

## What the verdict says

`main` keeps its contract if the axioms hold. The axioms are the contracts of the bridge's C functions, and `bazel build` lists them in `NAME.verdict.axioms`. Nobody has proved those of the C++ in [runtime.cpp](../bridge/src/runtime.cpp): [bridge/tests/misuse.c](../bridge/tests/misuse.c) breaks each rule that they rely on, to see that the bridge aborts rather than going on.

What each function promises is proved too. In tally and Life, each answer ends without a panic, whatever QML does, so `served::serve` never panics. Tally's count stays within its limit. In Life, and `World::step` gives the next generation as [specs/Lib.antt](../demos/life/rules/specs/Lib.antt) states Conway's rule. The setup, `init`, `object` and `start`, may abort, as on a member that it can't read. The tracer promises less: its code is safe and answers each event, but may panic. The picture that its renderer draws is one that the ray tracer's spec allows, by the contract of `fast::render`.

The verdict doesn't cover:

- **Proofs that this repo doesn't run again.** `bazel test //...` checks those of the programs, of `served` and of Life's rules. Those of Rattle's own crates, such as std and the ray tracer, take hours, and [.bazelrc](../.bazelrc) skips them. `bazel build --run_validations //demos/tracer/render` asks for them.
- **Running out of memory or stack.** Either ends the program, and no contract here rules it out.
- **A signal's arguments.** If they don't fit its declaration, the bridge warns and emits nothing, and `emit` returns false.
- **The QML.** [Verify](verification.md) checks some of it.
- **That a member's number is the one you meant**, if you declare the members by hand. `object!` counts them itself.
- **Qt, the bridge, the link and the machine.**

## Limits

- There are no gadgets, and methods take at most four arguments. A program can tell QML of a change only while it answers an event, so a worker has to wake it.
- Each read switches stacks twice. A step of Life with 6,000 cells takes 10 to 14 ms, against about 9 ms with callbacks.
- Rattle's arithmetic refuses NaN, and QML may pass it. So check a `double` before computing with it. Comparing is fine.
- Everything runs on one thread, so a long answer stalls the window.
- JavaScript may recurse 1000 deep, unless `QV4_MAX_CALL_DEPTH` says otherwise. Qt runs on a stack of its own, whose bounds its JavaScript engine can't find, so it counts calls instead.
- `scripts/check_with_rustc.sh` leaves these programs out: they are plain Rattle, with contracts that rustc can't read.
