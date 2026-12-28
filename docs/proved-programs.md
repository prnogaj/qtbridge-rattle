# Programs with a verdict

A program made with `rattle_qt_app` is built unproved, because Qt calls its `extern "C" fn`s and Rattle gives no verdict to a program that has one. A program made with `rattle_qt_proved_app` has none. It asks for events in a loop, so C never calls it, and Rattle proves all of its code.

[apps/tally](../apps/tally) is one. QML may pass it any int, at any time, and it is proved that the count stays within its limit, that every read is answered with the right type, and that the event loop never panics.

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

Its contracts are the protocol, so a program that breaks it doesn't build:

- `next` needs the last event answered. The loop's invariant says so, in [proofs/Invariants.antt](../apps/tally/proofs/Invariants.antt).
- `reply_int` needs an event that wants an int, and leaves one that wants nothing. So a second reply, or one of the wrong type, isn't provable. `reply_bool` and `reply_string` are alike.
- `finish` answers whatever is still due with false, 0 or `""`, and the bridge warns when it had to.
- An `Event` can't go to another thread.

`notify` tells QML that a property changed. As in other programs, QML hears of it once the call is answered, before the call returns to QML.

## What the verdict says

`main` keeps its contract if the axioms hold. The axioms are the contracts of the bridge's C functions, and `bazel build` lists them in `NAME.verdict.axioms`. Nobody has proved those of the C++ in [runtime.cpp](../bridge/src/runtime.cpp): [bridge/tests/misuse.c](../bridge/tests/misuse.c) breaks each rule that they rely on, to see that the bridge aborts rather than going on.

What each function promises is proved too, such as `Tally`'s invariant and that `serve` never panics. The setup, `init`, `object` and `start`, may abort, as on a member that it can't read.

The verdict doesn't cover:

- **The QML.** [Verify](verification.md) checks some of it.
- **That a member's number is the one you meant.** `COUNT` is 0 because `count` is declared first. The program's QML check tests that.
- **Qt, the bridge, the link and the machine.**

## Limits

- Properties are `bool`, `int` and `string`, and a string can't be written. A method takes at most one `bool` or `int`. There are no signals, models, gadgets or pictures yet.
- Everything runs on one thread, so a long answer stalls the window.
- JavaScript may recurse 1000 deep, unless `QV4_MAX_CALL_DEPTH` says otherwise. Qt runs on a stack of its own, whose bounds its JavaScript engine can't find, so it counts calls instead.
- `scripts/check_with_rustc.sh` leaves these programs out: they are plain Rattle, with contracts that rustc can't read.
