# Programs with a verdict

A program made with `rattle_qt_app` is built unproved, because Qt calls its `extern "C" fn`s and Rattle gives no verdict to a program that has one. A program made with `rattle_qt_proved_app` has none. It asks for events in a loop, so C never calls it, and Rattle proves all of its code.

[apps/tally](../apps/tally) is the smallest one, and [demos/life](../demos/life/src/main.rt) has signals and a list model. In tally, QML may pass it any int, at any time, and it is proved that the count stays within its limit, that every read is answered with the right type, and that the event loop never panics.

```rattle
fn main() -> u8 {
    served::init();
    served::object(b"Tally", b"int count; bool full; void add(int by); void clear()");
    let mut event = served::start(b"qrc:/qt/qml/tally/Main.qml");
    let mut tally = Tally { count: 0 };
    serve(&mut tally, &mut event);
    served::status()
}
```

## Events

An event is a read, a write or a call that QML is waiting on. `served::next(&mut event)` runs Qt until there is one, and returns false once the application has ended. The `served` crate ([qt/served/src/lib.rt](../qt/served/src/lib.rt)) has the methods that say what the event is and that answer it.

`event.ask()` says what QML does, and to which member. Each kind of member is numbered in the order it is declared:

| Declared as | `ask()` | Answer |
|---|---|---|
| `int count` | `Read(0)` | `reply_int` |
| `writable bool wrap` | `Read` as above, and `Write(1)` | Take `event.bool(0)` |
| `void paint(int index, bool alive)` | `Call(0)` | Take `event.int(0)` and `event.bool(1)`, and reply if it has a result |
| `model cells(bool alive, int age)` | `Rows(0)` | `reply_int`, with how many rows |
| | `Data { model: 0, row, role }` | Reply with the type of that role |
| `signal settled(int period)` | | `event.emit(0, &[Arg::Int(2)])`, while answering any event of the object |

Types are `bool`, `int`, `double` and `string`. When a model's rows change, `event.rows_changed(model, first, last)` says so, and `event.reset(model)` when their number does.

Its contracts are the protocol, so a program that breaks it doesn't build:

- `next` needs the last event answered. The loop's invariant says so, in [proofs/Invariants.antt](../apps/tally/proofs/Invariants.antt).
- `reply_int` needs an event that wants an int, and leaves one that wants nothing. So a second reply, or one of the wrong type, isn't provable. The other replies are alike.
- `finish` answers whatever is still due with false, 0 or `""`, and the bridge warns when it had to.
- An `Event` can't go to another thread.

`notify` tells QML that a property changed. As in other programs, QML hears of it once the call is answered, before the call returns to QML.

## What the verdict says

`main` keeps its contract if the axioms hold. The axioms are the contracts of the bridge's C functions, and `bazel build` lists them in `NAME.verdict.axioms`. Nobody has proved those of the C++ in [runtime.cpp](../bridge/src/runtime.cpp): [bridge/tests/misuse.c](../bridge/tests/misuse.c) breaks each rule that they rely on, to see that the bridge aborts rather than going on.

What each function promises is proved too. In both programs, `serve` never panics, whatever QML does. Tally's count stays within its limit. In Life, each answer ends, and `World::step` gives the next generation as [specs/Lib.antt](../demos/life/rules/specs/Lib.antt) states Conway's rule. The setup, `init`, `object` and `start`, may abort, as on a member that it can't read.

The verdict doesn't cover:

- **Running out of memory or stack.** Either ends the program, and no contract here rules it out.
- **A signal's arguments.** If they don't fit its declaration, the bridge warns and emits nothing, and `emit` returns false.
- **The QML.** [Verify](verification.md) checks some of it.
- **That a member's number is the one you meant.** `COUNT` is 0 because `count` is declared first. The program's QML check tests that.
- **Qt, the bridge, the link and the machine.**

## Limits

- There are no gadgets or pictures yet, methods take at most four arguments, and a program can tell QML of a change only while it answers an event. So a worker thread can't.
- Each read switches stacks twice. A step of Life with 6,000 cells takes 10 to 14 ms, against about 9 ms with callbacks.
- Rattle's arithmetic refuses NaN, and QML may pass it. So check a `double` before computing with it. Comparing is fine.
- Everything runs on one thread, so a long answer stalls the window.
- JavaScript may recurse 1000 deep, unless `QV4_MAX_CALL_DEPTH` says otherwise. Qt runs on a stack of its own, whose bounds its JavaScript engine can't find, so it counts calls instead.
- `scripts/check_with_rustc.sh` leaves these programs out: they are plain Rattle, with contracts that rustc can't read.
