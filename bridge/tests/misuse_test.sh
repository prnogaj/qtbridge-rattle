#!/usr/bin/env bash
# Runs misuse.c once for each rule it can break, and checks that the bridge aborts with the
# message that names the rule. Usage: misuse_test.sh <misuse program> <misuse.qml>
set -u

program="$1"
export QT_QPA_PLATFORM=offscreen
export RB_LOAD_QML="$PWD/$2"
export XDG_RUNTIME_DIR="${TEST_TMPDIR:-/tmp}"

results=$(mktemp -d)
trap 'rm -rf "$results"' EXIT
cases=0

# expect <mode> <status: abort or 0> <text the output must contain>
# Starts the case, with as many at once as there are processors. The end prints them in order.
expect() {
    while [ "$(jobs -rp | wc -l)" -ge "$(nproc)" ]; do wait -n; done
    cases=$((cases + 1))
    run_case "$@" >"$results/$(printf %03d "$cases")" &
}

run_case() {
    local mode="$1" want="$2" text="$3" output status
    output=$(MISUSE="$mode" "$program" 2>&1)
    status=$?
    local ok=1
    if [ "$want" = abort ]; then
        { [ "$status" -ne 0 ] && [ "$status" -ne 2 ] && [ "$status" -ne 3 ]; } || ok=0
    else
        [ "$status" -eq "$want" ] || ok=0
    fi
    grep -qF -- "$text" <<<"$output" || ok=0
    if [ "$ok" = 1 ]; then
        echo "PASS  $mode"
    else
        echo "FAIL  $mode: status $status, output:"
        sed 's/^/      /' <<<"$output"
    fi
}

expect clamp 0 "QML read 2147483647, and 2147483647 from a row"
expect expose-in-callback abort "cannot be called from inside a callback: 'rb_expose'"
expect expose-lowercase abort "exposed name doesn't start with a capital letter: 'probe'"
expect expose-twice abort "name exposed twice: 'Probe'"
expect expose-no-module abort "exposed objects need a module's URL, qrc:/qt/qml/<uri>/<file>: 'misuse.qml'"
expect expose-after-load abort "exposed after rb_app_load: 'Late'"
expect load-in-callback abort "cannot be called from inside a callback: 'rb_app_load'"
expect bad-notify abort "no such property: 'Probe'"
expect bad-signal abort "no such signal: 'Probe'"
expect emit-count abort "wrong number of signal arguments: 'Probe::pinged(int)'"
expect emit-type abort "signal argument of the wrong type: 'Probe::pinged(int) argument 0'"
expect row-range abort "first row is after last row: '5 > 2'"
expect before-init abort "called before rb_app_init: 'rb_object_new'"
expect declare-after-seal abort "class is sealed: 'Probe'"
expect object-off-thread abort "must be called on the GUI thread: 'rb_object_new'"
expect gadget-roundtrip 0 "QML passed Spot(7, seven)"
expect order 0 "QML saw value, ping 1, ping 2"
expect gadget-name abort "bad gadget name: 'two words'"
expect gadget-taken abort "gadget name is taken by another type: 'QString'"
expect gadget-redeclare abort "gadget declared again with other fields: 'Spot'"
expect gadget-field-kind abort "gadget field of type void or object: 'Holder.thing'"
expect gadget-field-twice abort "gadget field declared twice: 'Pair.a'"
expect gadget-unknown abort "no such gadget: 'Nowhere'"
expect gadget-count abort "wrong number of gadget fields: 'Spot'"
expect gadget-field-type abort "gadget field of the wrong type: 'Spot.x'"
expect gadget-arg abort "not a gadget argument: '0'"
expect gadget-result abort "result of the wrong type: 'Probe.spot'"
expect member-twice abort "member declared twice: 'Twice.countChanged'"
expect object-param abort "object parameter: 'sent(object thing)'"
expect served-default 0 "no reply for property 0 of served object 0, so QML gets a default"
expect served-late-init abort "the application was made before: 'rb_served_init'"
expect served-five-arguments abort "served method takes more than four arguments: 'run(int,int,int,int,int)'"
expect served-gadget abort "type that an event can't carry: 'put(Spot)'"
expect served-bad-model abort "bad model declaration: 'rows'"
expect served-void-role abort "bad model declaration: 'rows(void nothing)'"
expect served-bad-model-number abort "event's object has no such model: 'rb_event_model_reset'"
expect served-row-range abort "first row is after last row: '5 > 2'"
expect served-emit 0 "served object 0 has no signal 0 that takes what was pushed, so none is emitted"
expect served-early abort "called before rb_served_start: 'rb_served_next'"
expect served-early-status abort "the application has not finished: 'rb_served_status'"
expect served-start-twice abort "started twice: 'qrc:/qt/qml/misuse/Main.qml'"
expect served-outside abort "served object used outside rb_served_next: 'Probe'"
expect served-unanswered abort "event was not answered: 'rb_served_next'"
expect served-wrong-reply abort "event wants no such reply: 'rb_reply_bool'"
expect served-reply-twice abort "event wants no such reply: 'rb_reply_int'"
expect served-no-argument abort "event has no such argument: 'rb_event_int'"
expect served-bad-notify abort "event's object has no such property: 'rb_event_notify'"
expect served-changed abort "event was changed: 'rb_reply_default'"
expect init-after-exec abort "the application has finished: 'rb_app_init'"

wait
cat "$results"/*
passed=$(cat "$results"/* | grep -c '^PASS  ')
failures=$((cases - passed))
if [ "$failures" -gt 0 ]; then
    echo "$failures failed"
    exit 1
fi
echo "all passed"
