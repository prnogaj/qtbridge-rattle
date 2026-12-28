/* Breaks one of the bridge's rules, which $MISUSE names, from inside a call from QML where the
 * rule is about calls. The bridge must abort with a message, and misuse_test.sh checks that it
 * does. "clamp", "gadget-roundtrip" and "order" break nothing: they check that a wide int reaches
 * QML clamped, from a property and from a model's role, that a gadget's value goes to QML and
 * comes back, and that what a handler's call queues comes after what was queued before it. */
#include "rattlebridge.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define S(x) (const uint8_t *)(x), strlen(x)

static const char *mode = "";
static rb_class *probe_class;
static rb_object *probe;
static rb_object *rows;

/* Ends the program at once, without running Qt's teardown from inside a call. */
static void finish(int status)
{
    fflush(NULL);
    _exit(status);
}

static void *make_object(void *unused)
{
    (void)unused;
    rb_object_new(probe_class, NULL);
    return NULL;
}

/* A Spot: "int x, string tag". */
static rb_args *spot(int64_t x, const char *tag)
{
    rb_args *fields = rb_args_new();
    rb_push_int(fields, x);
    rb_push_string(fields, S(tag));
    return fields;
}

/* value: a wide int. spot: a Spot, or in "gadget-result" an int, which isn't one. */
static void read_probe(void *ctx, uint32_t property, rb_ret *out)
{
    (void)ctx;
    if (property == 0 || !strcmp(mode, "gadget-result"))
        rb_ret_int(out, (int64_t)1 << 40);
    else
        rb_ret_gadget(out, S("Spot"), spot(7, "seven"));
}

static uint64_t count_rows(void *ctx)
{
    (void)ctx;
    return 10;
}

/* A wide int in every row. */
static void read_row(void *ctx, uint64_t row, uint32_t role, rb_ret *out)
{
    (void)ctx;
    (void)role;
    rb_ret_int(out, ((int64_t)1 << 40) + (int64_t)row);
}

/* run(int seen, Spot spot, int row): QML passes back what it read of `value`, `spot`, and row 0
 * of `rows`. poke(): emits pinged(2). report(string order): what misuse.qml saw, in "order". */
static void invoke_probe(void *ctx, uint32_t method, const rb_args *args, rb_ret *out)
{
    (void)ctx;
    if (method == 1) {
        rb_args *pushed = rb_args_new();
        rb_push_int(pushed, 2);
        rb_emit(probe, 0, pushed);
        return;
    }
    if (method == 2) {
        if (strcmp(mode, "order"))
            return;
        uint8_t order[64] = {0};
        rb_arg_string(args, 0, order, sizeof order - 1);
        printf("QML saw %s\n", (const char *)order);
        finish(!strcmp((const char *)order, "value, ping 1, ping 2") ? 0 : 5);
    }
    if (!strcmp(mode, "order")) {
        /* valueChanged's handler pokes, which queues pinged(2) while pinged(1) still waits. */
        rb_notify(probe, 0);
        rb_args *pushed = rb_args_new();
        rb_push_int(pushed, 1);
        rb_emit(probe, 0, pushed);
        return;
    }
    if (!strcmp(mode, "init-after-exec") || !strcmp(mode, "expose-after-load"))
        return; /* misuse.qml quits next, and main() goes on */
    if (!strcmp(mode, "clamp")) {
        const int64_t seen = rb_arg_int(args, 0), row = rb_arg_int(args, 2);
        printf("QML read %lld, and %lld from a row\n", (long long)seen, (long long)row);
        finish(seen == INT32_MAX && row == INT32_MAX ? 0 : 5);
    } else if (!strcmp(mode, "gadget-roundtrip")) {
        const rb_args *fields = rb_arg_gadget(args, 1);
        uint8_t tag[16] = {0};
        rb_arg_string(fields, 1, tag, sizeof tag - 1);
        printf("QML passed Spot(%lld, %s)\n", (long long)rb_arg_int(fields, 0), (const char *)tag);
        finish(rb_arg_int(fields, 0) == 7 && !strcmp((const char *)tag, "seven") ? 0 : 5);
    } else if (!strcmp(mode, "gadget-name")) {
        rb_gadget_declare(S("two words"), S("int x"));
    } else if (!strcmp(mode, "gadget-taken")) {
        rb_gadget_declare(S("QString"), S("int x"));
    } else if (!strcmp(mode, "gadget-redeclare")) {
        rb_gadget_declare(S("Spot"), S("int x"));
    } else if (!strcmp(mode, "gadget-field-kind")) {
        rb_gadget_declare(S("Holder"), S("object thing"));
    } else if (!strcmp(mode, "gadget-field-twice")) {
        rb_gadget_declare(S("Pair"), S("int a, int a"));
    } else if (!strcmp(mode, "gadget-unknown")) {
        rb_ret_gadget(out, S("Nowhere"), rb_args_new());
    } else if (!strcmp(mode, "gadget-count")) {
        rb_args *fields = rb_args_new();
        rb_push_int(fields, 7);
        rb_ret_gadget(out, S("Spot"), fields);
    } else if (!strcmp(mode, "gadget-field-type")) {
        rb_args *fields = rb_args_new();
        rb_push_string(fields, S("seven"));
        rb_push_string(fields, S("seven"));
        rb_ret_gadget(out, S("Spot"), fields);
    } else if (!strcmp(mode, "gadget-arg")) {
        rb_arg_gadget(args, 0);
    } else if (!strcmp(mode, "expose-in-callback")) {
        rb_expose(S("Again"), probe);
    } else if (!strcmp(mode, "load-in-callback")) {
        rb_app_load(S("qrc:/nothing.qml"));
    } else if (!strcmp(mode, "bad-notify")) {
        rb_notify(probe, 7);
    } else if (!strcmp(mode, "bad-signal")) {
        rb_emit(probe, 3, NULL);
    } else if (!strcmp(mode, "emit-count")) {
        rb_emit(probe, 0, NULL);
    } else if (!strcmp(mode, "emit-type")) {
        rb_args *pushed = rb_args_new();
        rb_push_string(pushed, S("seven"));
        rb_emit(probe, 0, pushed);
    } else if (!strcmp(mode, "row-range")) {
        rb_model_changed(rows, 5, 2);
    } else if (!strcmp(mode, "declare-after-seal")) {
        rb_class_property(probe_class, S("int late"), false);
    } else if (!strcmp(mode, "object-off-thread")) {
        pthread_t thread;
        pthread_create(&thread, NULL, make_object, NULL);
        pthread_join(thread, NULL);
    }
    printf("the bridge let '%s' through\n", mode);
    finish(3);
}

/* The modes "served-*": a program that asks for events. The first is misuse.qml's read of
 * Probe.value. "served-default" and "served-emit" break nothing: they check
 * the warnings. */
static int serve(void)
{
    const char *members = "int value; signal pinged(int count); model rows(int number); void run(int seen)";
    rb_event event = {0};
    if (!strcmp(mode, "served-late-init"))
        rb_app_init();
    rb_served_init();
    if (!strcmp(mode, "served-five-arguments"))
        members = "void run(int a, int b, int c, int d, int e)";
    else if (!strcmp(mode, "served-gadget")) {
        rb_gadget_declare(S("Spot"), S("int x"));
        members = "void put(Spot spot)";
    } else if (!strcmp(mode, "served-bad-model"))
        members = "int value; model rows";
    else if (!strcmp(mode, "served-void-role"))
        members = "int value; model rows(void nothing)";
    rb_served_object(S("Probe"), S(members));
    if (!strcmp(mode, "served-early"))
        rb_served_next(&event);
    if (!strcmp(mode, "served-early-status"))
        rb_served_status();
    if (!strcmp(mode, "served-outside"))
        rb_app_load(S("qrc:/qt/qml/misuse/Main.qml"));
    rb_served_start(S("qrc:/qt/qml/misuse/Main.qml"));
    if (!strcmp(mode, "served-start-twice"))
        rb_served_start(S("qrc:/qt/qml/misuse/Main.qml"));
    if (!rb_served_next(&event) || event.kind != RB_READ || event.wants != RB_INT)
        return 2;
    if (!strcmp(mode, "served-unanswered")) {
        rb_served_next(&event);
    } else if (!strcmp(mode, "served-wrong-reply")) {
        rb_reply_bool(&event, true);
    } else if (!strcmp(mode, "served-reply-twice")) {
        rb_reply_int(&event, 1);
        rb_reply_int(&event, 2);
    } else if (!strcmp(mode, "served-no-argument")) {
        rb_event_int(&event, 0);
    } else if (!strcmp(mode, "served-bad-notify")) {
        rb_event_notify(&event, 1);
    } else if (!strcmp(mode, "served-bad-model-number")) {
        rb_event_model_reset(&event, 1);
    } else if (!strcmp(mode, "served-row-range")) {
        rb_event_model_changed(&event, 0, 5, 2);
    } else if (!strcmp(mode, "served-emit")) {
        rb_event_push_string(&event, S("seven"));
        const bool wrong_type = rb_event_emit(&event, 0);
        rb_event_push_int(&event, 7);
        const bool right = rb_event_emit(&event, 0);
        finish(!wrong_type && right && !rb_event_emit(&event, 0) && !rb_event_emit(&event, 9) ? 0 : 5);
    } else if (!strcmp(mode, "served-changed")) {
        event.wants = RB_NOTHING;
        rb_reply_default(&event);
    } else if (!strcmp(mode, "served-default")) {
        rb_reply_default(&event);
        finish(0);
    }
    printf("the bridge let '%s' through\n", mode);
    return 3;
}

int main(void)
{
    if (getenv("MISUSE"))
        mode = getenv("MISUSE");
    if (!strncmp(mode, "served-", 7))
        return serve();
    rb_gadget_declare(S("Spot"), S("int x, string tag"));
    probe_class = rb_class_new(S("Probe"));
    rb_class_property(probe_class, S("int value"), false);
    rb_class_property(probe_class, S("Spot spot"), false);
    rb_class_signal(probe_class, S("pinged(int count)"));
    rb_class_method(probe_class, S("void run(int seen, Spot spot, int row)"));
    rb_class_method(probe_class, S("void poke()"));
    rb_class_method(probe_class, S("void report(string order)"));
    rb_class_handlers(probe_class, read_probe, NULL, invoke_probe, NULL);
    if (!strcmp(mode, "object-param"))
        rb_class_signal(probe_class, S("sent(object thing)"));
    if (!strcmp(mode, "before-init")) {
        rb_object_new(probe_class, NULL);
        printf("the bridge let '%s' through\n", mode);
        return 3;
    }
    rb_app_init();
    if (!strcmp(mode, "member-twice")) {
        /* The property's notifier is countChanged() already. */
        rb_class *twice = rb_class_new(S("Twice"));
        rb_class_property(twice, S("int count"), false);
        rb_class_signal(twice, S("countChanged()"));
        rb_class_handlers(twice, read_probe, NULL, invoke_probe, NULL);
        rb_object_new(twice, NULL);
        printf("the bridge let '%s' through\n", mode);
        return 3;
    }
    probe = rb_object_new(probe_class, NULL);
    rows = rb_model_new(NULL, count_rows, read_row, NULL);
    rb_model_role(rows, S("number"));
    if (!strcmp(mode, "expose-lowercase"))
        rb_expose(S("probe"), probe);
    rb_expose(S("Probe"), probe);
    if (!strcmp(mode, "expose-twice"))
        rb_expose(S("Probe"), rows);
    rb_expose(S("Rows"), rows);
    if (!strcmp(mode, "expose-no-module")) {
        rb_app_load(S("misuse.qml"));
        printf("the bridge let '%s' through\n", mode);
        return 3;
    }
    /* The singletons join the module "misuse". misuse_test.sh sets RB_LOAD_QML to misuse.qml,
     * which imports it and calls Probe.run(). */
    if (!rb_app_load(S("qrc:/qt/qml/misuse/Main.qml")))
        return 2;
    if (!strcmp(mode, "expose-after-load")) {
        rb_expose(S("Late"), probe);
        printf("the bridge let '%s' through\n", mode);
        return 3;
    }
    const int status = rb_app_exec();
    if (!strcmp(mode, "init-after-exec")) {
        rb_app_init();
        printf("the bridge let '%s' through\n", mode);
        return 3;
    }
    return status;
}
