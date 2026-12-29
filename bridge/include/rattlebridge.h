/*
 * rattlebridge.h — the C ABI between a Rattle backend and a Qt Quick front end.
 *
 * Only types that Rattle can pass to C are used: integers, bool, double, opaque
 * pointers, `extern "C" fn` pointers, and byte slices (a pointer and a length).
 *
 * A backend describes a class with signature strings, gives it four callbacks,
 * creates objects with a context pointer of its own, and exposes them to QML:
 *
 *     rb_class *c = rb_class_new(S("Life"));
 *     uint32_t gen  = rb_class_property(c, S("int generation"), false);
 *     uint32_t step = rb_class_method(c, S("void step()"));
 *     rb_class_handlers(c, read, write, invoke, drop);
 *     rb_expose(S("Life"), rb_object_new(c, state));
 *
 * QML that imports the program's module, as `import life`, then sees the object
 * as the singleton `Life`.
 *
 * Types in signatures: void bool int double string object, and the names of
 * gadgets, the structs QML holds by value (see "Gadgets" below). An object can be
 * a property or a result, but not a signal's or a method's parameter. QML's int
 * has 32 bits: a wider int64_t, from a property, a result, a signal or a model's
 * role, is clamped to its range. A class's members have names of their own: a
 * property `count` takes `countChanged` too, for its notifier.
 *
 * Ids are dense and start at 0 per kind: properties, signals and methods are
 * each numbered in the order they were declared.
 *
 * Threads. Notifications (rb_notify, rb_emit, rb_model_reset, rb_model_changed)
 * and rb_image_publish may be called from any thread. They are delivered on the
 * GUI thread, in the order they were made: right after the current method or
 * write returns when made inside one, otherwise on the next turn of the event
 * loop. Everything else belongs to the
 * GUI thread, the one that called rb_app_init, and callbacks run there, one at a
 * time.
 *
 * Re-entrancy. QML never calls a backend while one of its callbacks runs. To keep
 * it so, the calls that run QML at once (rb_app_load, rb_app_exec) abort when
 * made from inside a callback, and so does rb_expose, which comes before them.
 *
 * Lifetime. Objects and models live until the process exits. Their `drop`
 * callbacks run only if Qt deletes them, which an application made with
 * rb_app_* never does.
 *
 * Errors. Misuse, such as an unknown type, a declaration after the class is
 * sealed, an unknown id, signal arguments that don't match the declaration, or a
 * call on the wrong thread or before rb_app_init, prints a message and
 * aborts the process. Nothing fails silently.
 */
#ifndef RATTLEBRIDGE_H
#define RATTLEBRIDGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct rb_class rb_class;   /* a class description */
typedef struct rb_object rb_object; /* a live QObject: a plain object or a list model */
typedef struct rb_args rb_args;     /* the arguments of a call, or the value of a write */
typedef struct rb_ret rb_ret;       /* where a callback puts its result */

/* Callbacks that a backend implements. `ctx` is the pointer given at creation. */
typedef void (*rb_read_fn)(void *ctx, uint32_t property, rb_ret *out);
typedef void (*rb_write_fn)(void *ctx, uint32_t property, const rb_args *value);
typedef void (*rb_invoke_fn)(void *ctx, uint32_t method, const rb_args *args, rb_ret *out);
typedef void (*rb_drop_fn)(void *ctx);
typedef uint64_t (*rb_rows_fn)(void *ctx);
typedef void (*rb_data_fn)(void *ctx, uint64_t row, uint32_t role, rb_ret *out);

/* ---- Classes ------------------------------------------------------------ */

rb_class *rb_class_new(const uint8_t *name, size_t name_len);

/* "int generation". Each property gets a `<name>Changed()` notify signal. */
uint32_t rb_class_property(rb_class *cls, const uint8_t *decl, size_t decl_len, bool writable);

/* "settled(int period)" */
uint32_t rb_class_signal(rb_class *cls, const uint8_t *decl, size_t decl_len);

/* "void place(string pattern)" */
uint32_t rb_class_method(rb_class *cls, const uint8_t *decl, size_t decl_len);

/* `write` and `drop` may be null. */
void rb_class_handlers(rb_class *cls, rb_read_fn read, rb_write_fn write, rb_invoke_fn invoke,
                       rb_drop_fn drop);

/* ---- Objects ------------------------------------------------------------ */

/* The class is sealed by its first object. Qt owns the object; `drop(ctx)` runs when it dies. */
rb_object *rb_object_new(rb_class *cls, void *ctx);

/* Makes the object a singleton of the QML module that the first rb_app_load loads, under `name`:
 * a URL qrc:/qt/qml/<uri, dots as slashes>/<file> names the module <uri>. The name starts with a
 * capital letter, as QML's types do, and is exposed once. Call it before rb_app_load. */
void rb_expose(const uint8_t *name, size_t name_len, rb_object *obj);

void rb_notify(rb_object *obj, uint32_t property);

/* Emits a declared signal. `args` is consumed, and may be null for a signal with no arguments. */
void rb_emit(rb_object *obj, uint32_t signal, rb_args *args);

/* ---- List models -------------------------------------------------------- */

rb_object *rb_model_new(void *ctx, rb_rows_fn rows, rb_data_fn data, rb_drop_fn drop);

/* Declares a role, for QML delegates to read by name. Ids start at 0. Declare
 * every role before QML first uses the model. Role i is Qt::UserRole + i. */
uint32_t rb_model_role(rb_object *model, const uint8_t *name, size_t name_len);

void rb_model_reset(rb_object *model);
void rb_model_changed(rb_object *model, uint64_t first_row, uint64_t last_row);

/* ---- Values ------------------------------------------------------------- */

size_t rb_arg_count(const rb_args *args);
bool rb_arg_bool(const rb_args *args, size_t index);
int64_t rb_arg_int(const rb_args *args, size_t index);
double rb_arg_double(const rb_args *args, size_t index);
/* The length of a string argument in UTF-8 bytes. */
size_t rb_arg_string_len(const rb_args *args, size_t index);
/* Copies a string argument as UTF-8 into `buf`, and returns how many bytes it copied. */
size_t rb_arg_string(const rb_args *args, size_t index, uint8_t *buf, size_t buf_len);

void rb_ret_bool(rb_ret *out, bool value);
void rb_ret_int(rb_ret *out, int64_t value);
void rb_ret_double(rb_ret *out, double value);
void rb_ret_string(rb_ret *out, const uint8_t *utf8, size_t len);
void rb_ret_object(rb_ret *out, rb_object *obj);

/* Arguments for rb_emit. */
rb_args *rb_args_new(void);
void rb_push_bool(rb_args *args, bool value);
void rb_push_int(rb_args *args, int64_t value);
void rb_push_double(rb_args *args, double value);
void rb_push_string(rb_args *args, const uint8_t *utf8, size_t len);

/* ---- Gadgets ------------------------------------------------------------
 *
 * A gadget is a struct that QML holds by value, as it holds a C++ Q_GADGET: it
 * reads and writes the fields by name. A field written through a writable
 * property, as `counter.size.width = 3`, writes the whole value back through the
 * property. Declare a gadget by its fields, and signatures may then name it:
 *
 *     rb_gadget_declare(S("Size"), S("int width, int height"));
 *     rb_class_property(c, S("Size size"), true);
 *     rb_class_method(c, S("int area(Size of)"));
 *
 * A value crosses as an rb_args of its fields, in their order:
 *
 *     rb_args *size = rb_args_new();
 *     rb_push_int(size, 4);
 *     rb_push_int(size, 2);
 *     rb_ret_gadget(out, S("Size"), size);
 *
 * and one that QML passes is read with rb_arg_gadget, then rb_arg_int and the like.
 * The fields must match the declaration in number and type. QML itself can't make
 * a gadget's value: it changes one it was given.
 */

/* Declares a gadget, by its name and fields: bool, int, double, string, or a gadget
 * declared before. Declaring it again with the same fields does nothing. May be
 * called from any thread. */
void rb_gadget_declare(const uint8_t *name, size_t name_len, const uint8_t *fields, size_t fields_len);

/* A gadget's value, as a result, a signal's argument or another gadget's field.
 * `fields` is consumed. May be called from any thread. */
void rb_ret_gadget(rb_ret *out, const uint8_t *name, size_t name_len, rb_args *fields);
void rb_push_gadget(rb_args *args, const uint8_t *name, size_t name_len, rb_args *fields);

/* The fields of a gadget argument or field. They live as long as `args`. */
const rb_args *rb_arg_gadget(const rb_args *args, size_t index);

/* ---- Images and time ---------------------------------------------------- */

/* Publishes an RGB picture (3 bytes a pixel, rows packed) under `name`. QML shows it with
 *     Image { source: "image://rattle/<name>?" + n; cache: false }
 * changing n to reload. May be called from any thread. */
void rb_image_publish(const uint8_t *name, size_t name_len, uint32_t width, uint32_t height,
                      const uint8_t *rgb, size_t rgb_len);

/* Seconds on a monotonic clock. */
double rb_now(void);

/* ---- Applications -------------------------------------------------------
 *
 * The program's main() runs the application:
 *
 *     rb_app_init();
 *     rb_expose(S("Life"), ...);        // classes, objects, models
 *     if (!rb_app_load(S("qrc:/qt/qml/life/Main.qml"))) return 1;
 *     return rb_app_exec();
 *
 * Make objects and models on the main thread, after rb_app_init.
 *
 * Environment variables, for development and tests:
 *   RB_LOAD_QML=file.qml        rb_app_load loads this in place of its URL, such as a test's QML.
 *   RB_QML_SOURCE=uri=dir[:..]  loads a built-in QML module's files from its source folder, so
 *                               QML edits show on the next start without a rebuild.
 *   RB_SCREENSHOT=file.png      saves the first window after RB_SCREENSHOT_DELAY ms (3000) and quits.
 *   RB_FONT_DIR=dir             uses Segoe UI from there (under WSL, Windows' own by default).
 */

/* Creates the application and its QML engine, with the process's arguments. Call it first.
 * Once rb_app_exec has returned, the application is over: rb_app_init, rb_app_load, rb_app_exec
 * and rb_expose abort. */
void rb_app_init(void);

/* Loads QML from a URL, such as "qrc:/qt/qml/<module>/Main.qml" for a qml_module built into the
 * program, or from a file path. Returns whether it made a window or other root object. The first
 * call makes the exposed objects singletons of the URL's module, which it needs to be a module's
 * if anything was exposed. */
bool rb_app_load(const uint8_t *url, size_t url_len);

/* Runs the event loop until the last window closes, and returns the exit status. */
int32_t rb_app_exec(void);

/* ---- Served programs -----------------------------------------------------
 *
 * A program that C never calls. Rather than give a class callbacks, it makes served objects and
 * asks for events in a loop, and each event is a read, a write or a call that QML is waiting on:
 *
 *     rb_served_init();
 *     rb_served_object(S("Tally"), S("int count; writable int step; void add(int by)"));
 *     rb_served_start(S("qrc:/qt/qml/tally/Main.qml"));
 *     rb_event event = {0};
 *     while (rb_served_next(&event)) {
 *         if (event.wants == RB_INT) rb_reply_int(&event, count);
 *         else ...
 *     }
 *     return rb_served_status();
 *
 * This is for programs with a verdict, which can't have an `extern "C" fn` for C to call.
 *
 * Qt runs on a stack of its own (8 MiB), on the thread that calls rb_served_next, and only while
 * that call lasts. An event's `wants` says what to reply, once, before the next rb_served_next.
 * An event that wants RB_NOTHING takes no reply. Keep one rb_event, and change none of its fields.
 * No call takes a pointer that the bridge made, so a contract can say all that a call needs.
 *
 * JavaScript's recursion is limited to 1000 calls,
 * unless QV4_MAX_CALL_DEPTH says otherwise. While an event waits, the program is inside a callback,
 * as the rules above have it: notifications are delivered by the next rb_served_next.
 */
/* rb_event's `wants` and `takes`. */
enum { RB_NOTHING = 0, RB_BOOL = 1, RB_INT = 2, RB_STRING = 3, RB_DOUBLE = 4 };
/* rb_event's `kind`. RB_ROWS wants how many rows a model has, and RB_DATA one role of a row.
 * RB_WAKE comes from rb_served_wake, and not from QML. */
enum { RB_READ = 0, RB_WRITE = 1, RB_INVOKE = 2, RB_ROWS = 3, RB_DATA = 4, RB_WAKE = 5 };

typedef struct rb_event {
    uint32_t kind;
    uint32_t object;     /* what rb_served_object returned */
    uint32_t member;     /* the number of the property, method or model */
    uint32_t wants;      /* the type of the reply that is still due */
    uint32_t takes[4];   /* the types of the method's arguments, or first that of the value written */
    uint32_t properties; /* how many properties the object has, besides its models */
    uint32_t models;     /* how many models it has */
    uint32_t role;       /* for RB_DATA */
    uint64_t row;        /* for RB_DATA */
} rb_event;

/* rb_app_init for a served program. Call it first, in place of rb_app_init. */
void rb_served_init(void);

/* Makes an object and exposes it as `name`, as rb_expose does. `members` declares its members, with
 * `;` between them, and each kind is numbered in order:
 *     int count                              a property
 *     writable bool wrap                     a property that QML can write
 *     void paint(int index, bool alive)      a method, with up to four arguments
 *     signal settled(int period)             a signal
 *     model cells(bool alive, int age)       a list model, with its roles, which QML reads as `cells`
 * Types are bool, int, double and string. Returns the object's id: 0, 1, .. in order. */
uint32_t rb_served_object(const uint8_t *name, size_t name_len, const uint8_t *members, size_t members_len);

/* Says what the first rb_served_next loads, as rb_app_load would. */
void rb_served_start(const uint8_t *url, size_t url_len);

/* Runs Qt until QML needs the program, and fills in `event`. Returns false once the application
 * has ended. */
bool rb_served_next(rb_event *event);

/* Asks for an RB_WAKE event about this object, which rb_served_next gives once Qt is idle: one for
 * each call, in order. May be called from any thread, so a worker can say that it has something to
 * show. The event tells QML of it, as others do. An object that doesn't exist gives a warning. */
void rb_served_wake(uint32_t object);

/* Starts another program, and returns a number for it, or 0 with a warning if it can't be run.
 * `command` is its path and its arguments, with a zero byte between them, and a path that doesn't
 * start with '/' is relative to this program's folder. It is killed when the thread that started it
 * ends, so read it from that thread, best a worker, since QML waits while a read does.
 *
 * This is how a program with a verdict uses another whose verdict can't be joined to it: one with an
 * `asm fn`, which a verdict refuses beside foreign code. */
uint32_t rb_program_start(const uint8_t *command, size_t command_len);

/* Waits until the program has written output_len bytes to its standard output, or closed it, and
 * returns how many went to `output`. It is 0 for a number that isn't a running program's. */
size_t rb_program_read(uint32_t program, uint8_t *output, size_t output_len);

/* Ends the program, if it still runs, and frees its number. */
void rb_program_end(uint32_t program);

/* The exit status, once rb_served_next has returned false. It is 1 if the QML didn't load. */
uint8_t rb_served_status(void);

/* The argument at `index`, or at 0 the value written. Its type is `takes[index]`. */
bool rb_event_bool(const rb_event *event, uint32_t index);
int32_t rb_event_int(const rb_event *event, uint32_t index);
double rb_event_double(const rb_event *event, uint32_t index);
size_t rb_event_string_len(const rb_event *event, uint32_t index);
size_t rb_event_string(const rb_event *event, uint32_t index, uint8_t *buf, size_t buf_len);

void rb_reply_bool(rb_event *event, bool value);
void rb_reply_int(rb_event *event, int32_t value);
void rb_reply_double(rb_event *event, double value);
void rb_reply_string(rb_event *event, const uint8_t *utf8, size_t len);

/* Replies false, 0 or "" to an event that still wants a reply, and warns that it did. */
void rb_reply_default(rb_event *event);

/* rb_notify for a property of the event's object. */
void rb_event_notify(const rb_event *event, uint32_t property);

/* rb_model_reset and rb_model_changed for a model of the event's object. */
void rb_event_model_reset(const rb_event *event, uint32_t model);
void rb_event_model_changed(const rb_event *event, uint32_t model, uint64_t first_row, uint64_t last_row);

/* Emits a signal of the event's object, with the arguments that were pushed since the last emit.
 * If there is no such signal, or it takes others, this warns, emits nothing and returns false. */
void rb_event_push_bool(const rb_event *event, bool value);
void rb_event_push_int(const rb_event *event, int32_t value);
void rb_event_push_double(const rb_event *event, double value);
void rb_event_push_string(const rb_event *event, const uint8_t *utf8, size_t len);
bool rb_event_emit(const rb_event *event, uint32_t signal);

#ifdef __cplusplus
}
#endif

#endif /* RATTLEBRIDGE_H */
