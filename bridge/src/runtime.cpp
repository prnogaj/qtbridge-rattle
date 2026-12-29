// The Qt side of the Rattle bridge.
//
// There is no moc here. Each class a backend declares gets a QMetaObject built at
// runtime with QMetaObjectBuilder, and its objects override metaObject() and
// qt_metacall() to route QML's property reads, writes and calls to the backend.
//
// Method ids in a class's QMetaObject are laid out as:
//   [declared signals][one <name>Changed() per property][declared methods]
//
// Gadgets, the structs QML holds by value, get a QMetaObject the same way, and a QMetaType made
// from a QMetaTypeInterface of their own: see "Gadgets" below.

#include "rattlebridge.h"

#include <QAbstractListModel>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHash>
#include <QSet>
#include <QImage>
#include <QMetaObject>
#include <QMetaType>
#include <QPointer>
#include <QQmlAbstractUrlInterceptor>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlEngine>
#include <QtQml/qqml.h>
#include <QQuickImageProvider>
#include <QQuickWindow>
#include <QThread>
#include <QTimer>
#include <QVariant>
#include <private/qmetaobject_p.h>
#include <private/qmetaobjectbuilder_p.h>

#if QT_VERSION < QT_VERSION_CHECK(6, 12, 0)
#error "The bridge needs Qt 6.12 or newer"
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

// ---- Values -----------------------------------------------------------------

struct rb_args {
    std::vector<QVariant> values;
};

struct rb_ret {
    QVariant value;
};

namespace {

enum class Type : uint8_t { Void, Bool, Int, Double, String, Object, Gadget };

struct Gadget;

// A type in a signature: one of the kinds above, and for Type::Gadget, which gadget.
struct ValueType {
    Type type = Type::Void;
    const Gadget *gadget = nullptr;

    bool is(Type kind) const { return type == kind; }
};

// A parameter, a property or a gadget's field.
struct Param {
    ValueType type;
    QByteArray name;
};

[[noreturn]] void fail(const char *what, const QByteArray &detail)
{
    qFatal("rattlebridge: %s: '%s'", what, detail.constData());
    std::abort();
}

QByteArray bytes(const uint8_t *data, size_t len)
{
    return len ? QByteArray(reinterpret_cast<const char *>(data), qsizetype(len)) : QByteArray();
}

// ---- Gadgets ------------------------------------------------------------------------
//
// A gadget is a struct that QML holds by value, as it holds a C++ Q_GADGET. Each declared one
// gets a QMetaObject whose properties are its fields, and a QMetaType made from a
// QMetaTypeInterface of its own, flagged IsGadget. QML reads and writes the fields through the
// QMetaObject's static metacall. A value is a GadgetValue: its gadget, and its fields in the
// forms rb_push_* gives them (an int as a qlonglong).

struct GadgetInterface : QtPrivate::QMetaTypeInterface {
    const Gadget *gadget;
};

struct Gadget {
    QByteArray name;
    QByteArray fieldList; // as declared, normalized: a second declaration must say the same
    std::vector<Param> fields;
    QMetaObject *meta = nullptr;
    GadgetInterface *iface = nullptr;
    QMetaType metaType;
};

struct GadgetValue {
    const Gadget *gadget;
    rb_args fields;
};

// Declared gadgets, by name. Values are made on any thread, so they are looked up under a lock.
// Never freed: QMetaTypes point into them for the life of the process.
struct Gadgets {
    std::mutex mutex;
    QHash<QByteArray, Gadget *> byName;
};

Gadgets &gadgets()
{
    static Gadgets *const instance = new Gadgets;
    return *instance;
}

const Gadget *findGadget(const QByteArray &name)
{
    Gadgets &all = gadgets();
    std::lock_guard<std::mutex> lock(all.mutex);
    return all.byName.value(name);
}

void gadgetDefault(const QtPrivate::QMetaTypeInterface *iface, void *where);

// The gadget that a value holds, or null when it holds something else.
const Gadget *gadgetIn(const QVariant &value)
{
    const QtPrivate::QMetaTypeInterface *iface = value.metaType().iface();
    if (!iface || iface->defaultCtr != gadgetDefault)
        return nullptr;
    return static_cast<const GadgetInterface *>(iface)->gadget;
}

// ---- Values ---------------------------------------------------------------------------

bool isBuiltinType(const QByteArray &word)
{
    static const char *const words[] = {"void", "bool", "int", "double", "real", "string", "QString", "object"};
    for (const char *builtin : words)
        if (word == builtin)
            return true;
    return false;
}

ValueType parseType(const QByteArray &word)
{
    if (word == "void") return {Type::Void};
    if (word == "bool") return {Type::Bool};
    if (word == "int") return {Type::Int};
    if (word == "double" || word == "real") return {Type::Double};
    if (word == "string" || word == "QString") return {Type::String};
    if (word == "object" || word == "QObject*") return {Type::Object};
    if (const Gadget *gadget = findGadget(word))
        return {Type::Gadget, gadget};
    fail("unknown type", word);
}

QByteArray qtName(const ValueType &type)
{
    switch (type.type) {
    case Type::Void: return "void";
    case Type::Bool: return "bool";
    case Type::Int: return "int";
    case Type::Double: return "double";
    case Type::String: return "QString";
    case Type::Object: return "QObject*";
    case Type::Gadget: return type.gadget->name;
    }
    return "void";
}

QMetaType metaTypeOf(const ValueType &type)
{
    switch (type.type) {
    case Type::Bool: return QMetaType::fromType<bool>();
    case Type::Int: return QMetaType::fromType<int>();
    case Type::Double: return QMetaType::fromType<double>();
    case Type::String: return QMetaType::fromType<QString>();
    case Type::Object: return QMetaType::fromType<QObject *>();
    case Type::Gadget: return type.gadget->metaType;
    case Type::Void: break;
    }
    return QMetaType();
}

// Reads a value of `type` that Qt passes by pointer.
QVariant load(const ValueType &type, const void *from)
{
    switch (type.type) {
    case Type::Bool: return *static_cast<const bool *>(from);
    case Type::Int: return *static_cast<const int *>(from);
    case Type::Double: return *static_cast<const double *>(from);
    case Type::String: return *static_cast<const QString *>(from);
    case Type::Object: return QVariant::fromValue(*static_cast<QObject *const *>(from));
    case Type::Gadget: return QVariant(type.gadget->metaType, from);
    case Type::Void: break;
    }
    return {};
}

// Whether a value that a backend pushed can stand for a parameter or field of `type`: an int may
// stand for a double, and otherwise only the same kind fits, the same gadget for a gadget.
bool fits(const ValueType &type, const QVariant &value)
{
    const int id = value.typeId();
    switch (type.type) {
    case Type::Bool: return id == QMetaType::Bool;
    case Type::Int: return id == QMetaType::LongLong;
    case Type::Double: return id == QMetaType::Double || id == QMetaType::LongLong;
    case Type::String: return id == QMetaType::QString;
    case Type::Object: return id == QMetaType::QObjectStar;
    case Type::Gadget: return gadgetIn(value) == type.gadget;
    case Type::Void: break;
    }
    return false;
}

// A gadget's field in the form rb_push_* gives it, which rb_arg_* reads.
QVariant canonical(const ValueType &type, const QVariant &value)
{
    switch (type.type) {
    case Type::Bool: return value.toBool();
    case Type::Int: return value.toLongLong();
    case Type::Double: return value.toDouble();
    case Type::String: return value.toString();
    default: return value;
    }
}

QVariant defaultOf(const ValueType &type)
{
    switch (type.type) {
    case Type::Bool: return false;
    case Type::Int: return qlonglong(0);
    case Type::Double: return 0.0;
    case Type::String: return QString();
    case Type::Gadget: return QVariant(type.gadget->metaType); // made by gadgetDefault
    default: return {};
    }
}

// QML's int has 32 bits. A wider value is clamped to its range, never wrapped.
int toInt(const QVariant &value)
{
    return int(std::clamp<qlonglong>(value.toLongLong(), INT_MIN, INT_MAX));
}

// Writes a value into storage of `type` that Qt owns. Returns false, and writes nothing, when the
// value is a gadget and `type` isn't that gadget, or the other way round: the backend's mistake,
// which the caller reports. A gadget given no value at all keeps the default Qt made.
bool store(const ValueType &type, const QVariant &value, void *to)
{
    const Gadget *held = gadgetIn(value);
    if (type.is(Type::Gadget)) {
        if (!value.isValid())
            return true;
        if (held != type.gadget)
            return false;
        *static_cast<GadgetValue *>(to) = *static_cast<const GadgetValue *>(value.constData());
        return true;
    }
    if (held)
        return false;
    switch (type.type) {
    case Type::Bool: *static_cast<bool *>(to) = value.toBool(); break;
    case Type::Int: *static_cast<int *>(to) = toInt(value); break;
    case Type::Double: *static_cast<double *>(to) = value.toDouble(); break;
    case Type::String: *static_cast<QString *>(to) = value.toString(); break;
    case Type::Object: *static_cast<QObject **>(to) = value.value<QObject *>(); break;
    default: break;
    }
    return true;
}

// ---- A gadget's QMetaType and QMetaObject ---------------------------------------------

const Gadget *gadgetOf(const QtPrivate::QMetaTypeInterface *iface)
{
    return static_cast<const GadgetInterface *>(iface)->gadget;
}

void gadgetDefault(const QtPrivate::QMetaTypeInterface *iface, void *where)
{
    const Gadget *gadget = gadgetOf(iface);
    auto *value = new (where) GadgetValue{gadget, {}};
    for (const Param &field : gadget->fields)
        value->fields.values.push_back(defaultOf(field.type));
}

void gadgetCopy(const QtPrivate::QMetaTypeInterface *, void *where, const void *from)
{
    new (where) GadgetValue(*static_cast<const GadgetValue *>(from));
}

void gadgetMove(const QtPrivate::QMetaTypeInterface *, void *where, void *from)
{
    new (where) GadgetValue(std::move(*static_cast<GadgetValue *>(from)));
}

void gadgetDestroy(const QtPrivate::QMetaTypeInterface *, void *where)
{
    static_cast<GadgetValue *>(where)->~GadgetValue();
}

bool gadgetEquals(const QtPrivate::QMetaTypeInterface *, const void *a, const void *b)
{
    const auto *left = static_cast<const GadgetValue *>(a);
    const auto *right = static_cast<const GadgetValue *>(b);
    return left->gadget == right->gadget && left->fields.values == right->fields.values;
}

const QMetaObject *gadgetMetaObject(const QtPrivate::QMetaTypeInterface *iface)
{
    return gadgetOf(iface)->meta;
}

// QML reads and writes a field. `object` is the value: for a gadget, Qt passes it in its place.
// Only property reads and writes come here (PropertyAccessInStaticMetaCall); anything else is left
// alone. A value that was moved from has no fields, and is left alone too.
void gadgetMetacall(QObject *object, QMetaObject::Call call, int index, void **argv)
{
    if ((call != QMetaObject::ReadProperty && call != QMetaObject::WriteProperty) || !object || index < 0)
        return;
    auto *value = reinterpret_cast<GadgetValue *>(object);
    if (size_t(index) >= value->fields.values.size())
        return;
    const ValueType &type = value->gadget->fields[size_t(index)].type;
    QVariant &field = value->fields.values[size_t(index)];
    if (call == QMetaObject::ReadProperty)
        store(type, field, argv[0]);
    else
        field = canonical(type, load(type, argv[0]));
}

bool isIdentifier(const QByteArray &word)
{
    if (word.isEmpty() || !(std::isalpha(uchar(word[0])) || word[0] == '_'))
        return false;
    return std::all_of(word.begin(), word.end(), [](char c) { return std::isalnum(uchar(c)) || c == '_'; });
}

Param parseTyped(const QByteArray &text, size_t position);

// rb_gadget_declare: "Size", "int width, int height".
void declareGadget(const QByteArray &name, const QByteArray &fieldText)
{
    if (!isIdentifier(name))
        fail("bad gadget name", name);

    // The fields' types are looked up before the lock is taken: a field may be a gadget.
    std::vector<Param> fields;
    QByteArray fieldList;
    const QByteArray text = fieldText.simplified();
    if (!text.isEmpty()) {
        for (const QByteArray &part : text.split(',')) {
            const Param field = parseTyped(part, fields.size());
            const QByteArray where = name + "." + field.name;
            if (field.type.is(Type::Void) || field.type.is(Type::Object))
                fail("gadget field of type void or object", where);
            for (const Param &other : fields)
                if (other.name == field.name)
                    fail("gadget field declared twice", where);
            fieldList += (fieldList.isEmpty() ? "" : ", ") + qtName(field.type) + ' ' + field.name;
            fields.push_back(field);
        }
    }

    Gadgets &all = gadgets();
    std::lock_guard<std::mutex> lock(all.mutex);
    if (const Gadget *existing = all.byName.value(name)) {
        if (existing->fieldList != fieldList)
            fail("gadget declared again with other fields", name);
        return;
    }
    if (isBuiltinType(name) || QMetaType::fromName(name).isValid())
        fail("gadget name is taken by another type", name);

    auto *gadget = new Gadget{name, fieldList, std::move(fields)};
    QMetaObjectBuilder builder;
    builder.setClassName(name);
    builder.setSuperClass(nullptr);
    builder.setFlags(MetaObjectFlags(PropertyAccessInStaticMetaCall));
    builder.setStaticMetacallFunction(gadgetMetacall);
    for (const Param &field : gadget->fields) {
        QMetaPropertyBuilder property = builder.addProperty(field.name, qtName(field.type));
        property.setReadable(true);
        property.setWritable(true);
        property.setScriptable(true);
        property.setStored(true);
        property.setDesignable(true); // QML prints a gadget's designable fields: "Size(4, 2)"
    }
    gadget->meta = builder.toMetaObject();

    const uint flags = uint(QMetaType::IsGadget) | uint(QMetaType::NeedsConstruction)
                       | uint(QMetaType::NeedsDestruction) | uint(QMetaType::NeedsCopyConstruction)
                       | uint(QMetaType::NeedsMoveConstruction);
    gadget->iface = new GadgetInterface{
        {
            /*.revision=*/QtPrivate::QMetaTypeInterface::CurrentRevision,
            /*.alignment=*/ushort(alignof(GadgetValue)),
            /*.size=*/uint(sizeof(GadgetValue)),
            /*.flags=*/flags,
            /*.typeId=*/0,
            /*.metaObjectFn=*/gadgetMetaObject,
            /*.name=*/gadget->name.constData(),
            /*.defaultCtr=*/gadgetDefault,
            /*.copyCtr=*/gadgetCopy,
            /*.moveCtr=*/gadgetMove,
            /*.dtor=*/gadgetDestroy,
            /*.equals=*/gadgetEquals,
            /*.lessThan=*/nullptr,
            /*.debugStream=*/nullptr,
            /*.dataStreamOut=*/nullptr,
            /*.dataStreamIn=*/nullptr,
            /*.legacyRegisterOp=*/nullptr,
        },
        gadget,
    };
    gadget->metaType = QMetaType(gadget->iface);
    gadget->metaType.id(); // Registers it by name, for the QMetaObjects of classes that name it.
    all.byName.insert(name, gadget);
}

// A gadget's value, from the fields a backend pushed, checked against its declaration.
QVariant gadgetValue(const QByteArray &name, rb_args *fields)
{
    std::unique_ptr<rb_args> owned(fields ? fields : new rb_args);
    const Gadget *gadget = findGadget(name);
    if (!gadget)
        fail("no such gadget", name);
    if (owned->values.size() != gadget->fields.size())
        fail("wrong number of gadget fields", name);
    GadgetValue value{gadget, {}};
    for (size_t i = 0; i < gadget->fields.size(); ++i) {
        const Param &field = gadget->fields[i];
        if (!fits(field.type, owned->values[i]))
            fail("gadget field of the wrong type", name + "." + field.name);
        value.fields.values.push_back(canonical(field.type, owned->values[i]));
    }
    return QVariant(gadget->metaType, &value);
}

// ---- Declarations ---------------------------------------------------------------

struct Decl {
    ValueType result;
    QByteArray name;
    std::vector<Param> params;

    QByteArray signature() const
    {
        QByteArray out = name + '(';
        for (size_t i = 0; i < params.size(); ++i)
            out += (i ? "," : "") + QByteArray(qtName(params[i].type));
        return out + ')';
    }

    QList<QByteArray> paramNames() const
    {
        QList<QByteArray> names;
        for (const Param &param : params)
            names << param.name;
        return names;
    }
};

// "int generation" -> {Int, "generation"}
Param parseTyped(const QByteArray &text, size_t position)
{
    const QByteArray part = text.simplified();
    const int space = part.lastIndexOf(' ');
    if (space < 0)
        return {parseType(part), "arg" + QByteArray::number(qulonglong(position))};
    return {parseType(part.left(space).trimmed()), part.mid(space + 1).trimmed()};
}

// "void place(string pattern)" with a result, or "settled(int period)" without.
Decl parseCall(const QByteArray &input, bool withResult)
{
    const QByteArray text = input.simplified();
    const int open = text.indexOf('('), close = text.lastIndexOf(')');
    if (open < 0 || close < open)
        fail("bad declaration", input);

    Decl decl;
    const QByteArray head = text.left(open).trimmed();
    if (withResult) {
        const Param named = parseTyped(head, 0);
        decl.result = named.type;
        decl.name = named.name;
    } else {
        decl.name = head;
    }
    const QByteArray inner = text.mid(open + 1, close - open - 1).trimmed();
    if (!inner.isEmpty()) {
        for (const QByteArray &part : inner.split(',')) {
            Param param = parseTyped(part, decl.params.size());
            if (param.type.is(Type::Void))
                fail("void parameter", input);
            // There is no rb_push_object or rb_arg_object: an object can be a property or a
            // result, but not a signal's or a method's argument.
            if (param.type.is(Type::Object))
                fail("object parameter", input);
            decl.params.push_back(param);
        }
    }
    return decl;
}

// ---- Deferred delivery ----------------------------------------------------------
//
// Notifications are queued, and run on the GUI thread once no backend call is on
// the stack. That keeps QML from running on a stack the backend lent to C.

// The application is made once, and once rb_app_exec has returned, it is over.
enum class AppState { None, Running, Finished };
AppState g_appState = AppState::None;

void requireNotFinished(const char *what)
{
    if (g_appState == AppState::Finished)
        fail("the application has finished", what);
}

thread_local int t_depth = 0;
// How many notifications and signals the GUI thread's outermost call in progress has queued.
thread_local int t_queued = 0;
QQmlEngine *g_engine = nullptr;

// What rb_expose names, until the first rb_app_load makes each a singleton of the module that it
// loads. GUI thread only. The names stay, since Qt's registry may keep pointers to them.
struct Exposure {
    QByteArray name;
    QObject *object;
};
std::vector<Exposure> &exposed()
{
    static auto *const instance = new std::vector<Exposure>;
    return *instance;
}
bool g_loaded = false; // rb_app_load has run, so it is too late to expose

// What waits for the GUI thread. Worker threads may still notify while the process exits, so it
// is never freed: no static destructor takes it from under them.
struct Queue {
    std::mutex mutex;
    std::vector<std::function<void()>> pending;
    bool flushPosted = false;
};

Queue &queue()
{
    static Queue *const instance = new Queue;
    return *instance;
}

bool onGuiThread()
{
    const QCoreApplication *app = QCoreApplication::instance();
    return app && QThread::currentThread() == app->thread();
}

// A QObject lives on the thread that made it, so objects are made, and QML is run, on the GUI
// thread only.
void requireGuiThread(const char *what)
{
    if (!QCoreApplication::instance())
        fail("called before rb_app_init", what);
    if (!onGuiThread())
        fail("must be called on the GUI thread", what);
}

// What runs QML at once can't be called from inside a callback: QML would call the backend
// back while the backend is still busy with the call it is in.
void requireOutsideCallback(const char *what)
{
    if (t_depth > 0)
        fail("cannot be called from inside a callback", what);
}

// Delivers what is queued, in order. A flush asked for while one runs, by a call that QML made
// from a handler, doesn't start a second: the running one takes what was queued after it once it
// is done, so nothing overtakes what was queued first.
void flush()
{
    static bool flushing = false; // GUI thread only
    static bool again = false;
    if (flushing) {
        again = true;
        return;
    }
    flushing = true;
    do {
        again = false;
        std::vector<std::function<void()>> work;
        {
            Queue &q = queue();
            std::lock_guard<std::mutex> lock(q.mutex);
            work.swap(q.pending);
            q.flushPosted = false;
        }
        for (auto &job : work)
            job();
    } while (again);
    flushing = false;
}

// Asks the GUI thread's event loop to flush, unless it has been asked already.
void postFlush()
{
    QCoreApplication *app = QCoreApplication::instance();
    if (!app)
        return; // Nothing can be queued before the application: objects need it.
    {
        Queue &q = queue();
        std::lock_guard<std::mutex> lock(q.mutex);
        if (q.flushPosted)
            return;
        q.flushPosted = true;
    }
    QMetaObject::invokeMethod(app, [] { flush(); }, Qt::QueuedConnection);
}

void enqueue(std::function<void()> job)
{
    {
        Queue &q = queue();
        std::lock_guard<std::mutex> lock(q.mutex);
        q.pending.push_back(std::move(job));
    }
    // Inside a call on the GUI thread, the call's end delivers.
    if (t_depth > 0 && onGuiThread())
        ++t_queued;
    else
        postFlush();
}

// Marks a call into the backend. When the outermost one on the GUI thread ends, what it
// queued is delivered: at once after a method or a write that queued something, so QML sees the
// change before the call returns, and on the next turn of the event loop after a read, which runs
// inside a binding that must not see its inputs change as it evaluates. A method that queued
// nothing, such as one a binding calls to compute a value, delivers nothing: what other threads
// queued waits for the event loop.
struct CallScope {
    enum Kind { Read, Act };
    explicit CallScope(Kind kind) : m_kind(kind)
    {
        if (t_depth++ == 0)
            t_queued = 0;
    }
    ~CallScope()
    {
        if (--t_depth != 0 || !onGuiThread())
            return;
        const bool queuedHere = t_queued > 0;
        t_queued = 0;
        if (!queuedHere)
            return;
        m_kind == Act ? flush() : postFlush();
    }
    Kind m_kind;
};

} // namespace

// ---- Classes --------------------------------------------------------------------

struct rb_class {
    struct Property {
        ValueType type;
        QByteArray name;
        bool writable;
    };

    QByteArray name;
    std::vector<Property> properties;
    std::vector<Decl> declaredSignals;
    std::vector<Decl> methods;
    rb_read_fn read = nullptr;
    rb_write_fn write = nullptr;
    rb_invoke_fn invoke = nullptr;
    rb_drop_fn drop = nullptr;
    QMetaObject *meta = nullptr;

    int signalCount() const { return int(declaredSignals.size() + properties.size()); }
    int methodCount() const { return signalCount() + int(methods.size()); }
    int notifierOf(uint32_t property) const { return int(declaredSignals.size() + property); }

    void seal()
    {
        if (meta)
            return;
        if (!read || !invoke)
            fail("class has no read or invoke handler", name);

        // QML finds members by name, so each name is one member: a property's notifier
        // ("countChanged") counts as a signal.
        QSet<QByteArray> names;
        const auto claim = [&](const QByteArray &member) {
            if (names.contains(member))
                fail("member declared twice", name + "." + member);
            names.insert(member);
        };
        for (const Property &property : properties) {
            claim(property.name);
            claim(property.name + "Changed");
        }
        for (const Decl &signal : declaredSignals)
            claim(signal.name);
        for (const Decl &method : methods)
            claim(method.name);

        QMetaObjectBuilder builder;
        builder.setClassName(name);
        builder.setSuperClass(&QObject::staticMetaObject);

        // Signals come first: Qt numbers signals before other methods.
        for (const Decl &signal : declaredSignals)
            builder.addSignal(signal.signature()).setParameterNames(signal.paramNames());
        std::vector<int> notifiers;
        for (const Property &property : properties)
            notifiers.push_back(builder.addSignal(property.name + "Changed()").index());
        for (const Decl &method : methods)
            builder.addMethod(method.signature(), qtName(method.result)).setParameterNames(method.paramNames());

        for (size_t i = 0; i < properties.size(); ++i) {
            const Property &property = properties[i];
            QMetaPropertyBuilder built = builder.addProperty(property.name, qtName(property.type), notifiers[i]);
            built.setReadable(true);
            built.setWritable(property.writable);
            built.setScriptable(true);
            built.setStored(true);
        }
        meta = builder.toMetaObject();
    }
};

namespace {

class RbObject final : public QObject {
public:
    RbObject(rb_class *cls, void *ctx) : m_class(cls), m_ctx(ctx) {}

    ~RbObject() override
    {
        if (m_class->drop) {
            CallScope scope(CallScope::Act);
            m_class->drop(m_ctx);
        }
    }

    const QMetaObject *metaObject() const override { return m_class->meta; }

    void *qt_metacast(const char *name) override
    {
        if (name && m_class->name == name)
            return this;
        return QObject::qt_metacast(name);
    }

    int qt_metacall(QMetaObject::Call call, int id, void **argv) override
    {
        id = QObject::qt_metacall(call, id, argv);
        if (id < 0)
            return id;

        const int methods = m_class->methodCount();
        const int properties = int(m_class->properties.size());
        switch (call) {
        case QMetaObject::InvokeMetaMethod:
            if (id < methods) {
                if (id < m_class->signalCount())
                    QMetaObject::activate(this, m_class->meta, id, argv);
                else
                    invoke(id - m_class->signalCount(), argv);
            }
            id -= methods;
            break;
        case QMetaObject::RegisterMethodArgumentMetaType:
            if (id < methods)
                *static_cast<QMetaType *>(argv[0]) = QMetaType();
            id -= methods;
            break;
        case QMetaObject::ReadProperty:
            if (id < properties)
                readProperty(id, argv[0]);
            id -= properties;
            break;
        case QMetaObject::WriteProperty:
            if (id < properties)
                writeProperty(id, argv[0]);
            id -= properties;
            break;
        case QMetaObject::ResetProperty:
        case QMetaObject::RegisterPropertyMetaType:
        case QMetaObject::BindableProperty:
            id -= properties;
            break;
        default:
            break;
        }
        return id;
    }

    rb_class *cls() const { return m_class; }

private:
    void readProperty(int index, void *to)
    {
        rb_ret result;
        {
            CallScope scope(CallScope::Read);
            m_class->read(m_ctx, uint32_t(index), &result);
        }
        const auto &property = m_class->properties[size_t(index)];
        if (!store(property.type, result.value, to))
            fail("result of the wrong type", m_class->name + "." + property.name);
    }

    void writeProperty(int index, const void *from)
    {
        const auto &property = m_class->properties[size_t(index)];
        if (!m_class->write || !property.writable)
            return;
        rb_args value;
        value.values.push_back(load(property.type, from));
        CallScope scope(CallScope::Act);
        m_class->write(m_ctx, uint32_t(index), &value);
    }

    void invoke(int index, void **argv)
    {
        const Decl &method = m_class->methods[size_t(index)];
        rb_args args;
        for (size_t i = 0; i < method.params.size(); ++i)
            args.values.push_back(load(method.params[i].type, argv[i + 1]));
        rb_ret result;
        {
            CallScope scope(CallScope::Act);
            m_class->invoke(m_ctx, uint32_t(index), &args, &result);
        }
        if (argv[0] && !method.result.is(Type::Void) && !store(method.result, result.value, argv[0]))
            fail("result of the wrong type", m_class->name + "::" + method.signature());
    }

    rb_class *m_class;
    void *m_ctx;
};

class RbListModel final : public QAbstractListModel {
public:
    RbListModel(void *ctx, rb_rows_fn rows, rb_data_fn data, rb_drop_fn drop)
        : m_ctx(ctx), m_rows(rows), m_data(data), m_drop(drop)
    {
    }

    ~RbListModel() override
    {
        if (m_drop) {
            CallScope scope(CallScope::Act);
            m_drop(m_ctx);
        }
    }

    int rowCount(const QModelIndex &parent = QModelIndex()) const override
    {
        if (parent.isValid())
            return 0;
        uint64_t rows;
        {
            CallScope scope(CallScope::Read);
            rows = m_rows(m_ctx);
        }
        return int(qMin<uint64_t>(rows, INT_MAX));
    }

    QVariant data(const QModelIndex &index, int role) const override
    {
        const int roleId = role - Qt::UserRole;
        if (!index.isValid() || roleId < 0 || roleId >= m_roles.size())
            return {};
        rb_ret result;
        {
            CallScope scope(CallScope::Read);
            m_data(m_ctx, uint64_t(index.row()), uint32_t(roleId), &result);
        }
        // Roles have no declared type: an integer is QML's int, clamped like any other.
        if (result.value.typeId() == QMetaType::LongLong)
            return toInt(result.value);
        return result.value;
    }

    QHash<int, QByteArray> roleNames() const override
    {
        m_rolesFixed = true;
        QHash<int, QByteArray> names;
        for (int i = 0; i < m_roles.size(); ++i)
            names.insert(Qt::UserRole + i, m_roles[i]);
        return names;
    }

    uint32_t addRole(const QByteArray &name)
    {
        if (m_rolesFixed)
            fail("roles are fixed once QML has used the model", name);
        m_roles << name;
        return uint32_t(m_roles.size() - 1);
    }

    void reset()
    {
        beginResetModel();
        endResetModel();
    }

    // The rows may have changed in number since the change was queued, so the range is cut to
    // the rows there are now.
    void changed(uint64_t first, uint64_t last)
    {
        const int rows = rowCount();
        if (first >= uint64_t(rows))
            return;
        const int to = int(qMin<uint64_t>(last, uint64_t(rows - 1)));
        Q_EMIT dataChanged(index(int(first)), index(to));
    }

private:
    void *m_ctx;
    rb_rows_fn m_rows;
    rb_data_fn m_data;
    rb_drop_fn m_drop;
    QList<QByteArray> m_roles;
    mutable bool m_rolesFixed = false;
};

QObject *asQObject(rb_object *obj) { return reinterpret_cast<QObject *>(obj); }
rb_object *asHandle(QObject *obj) { return reinterpret_cast<rb_object *>(obj); }

RbObject *asObject(rb_object *obj)
{
    auto *object = dynamic_cast<RbObject *>(asQObject(obj));
    if (!object)
        fail("not a bridge object", "rb_object");
    return object;
}

RbListModel *asModel(rb_object *obj)
{
    auto *model = dynamic_cast<RbListModel *>(asQObject(obj));
    if (!model)
        fail("not a bridge model", "rb_object");
    return model;
}

// The objects belong to the backend for the life of the program, never to QML's collector.
void keepFromCollector(QObject *object)
{
    QQmlEngine::setObjectOwnership(object, QQmlEngine::CppOwnership);
}

// Pictures that backends publish, by name. QML loads them on its own threads.
// Never freed, like the queue: a worker may publish while the process exits.
struct Images {
    std::mutex mutex;
    QHash<QString, QImage> byName;
};

Images &images()
{
    static Images *const instance = new Images;
    return *instance;
}

class RbImageProvider final : public QQuickImageProvider {
public:
    RbImageProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}

    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override
    {
        QImage image;
        {
            Images &all = images();
            std::lock_guard<std::mutex> lock(all.mutex);
            image = all.byName.value(id.section(QLatin1Char('?'), 0, 0));
        }
        if (size)
            *size = image.size();
        if (image.isNull() || (requested.width() <= 0 && requested.height() <= 0))
            return image;
        // QML may give one side of sourceSize only: the other follows the picture's proportions.
        QSize wanted = requested;
        if (wanted.width() <= 0)
            wanted.setWidth(qMax(1, int(qint64(image.width()) * wanted.height() / image.height())));
        if (wanted.height() <= 0)
            wanted.setHeight(qMax(1, int(qint64(image.height()) * wanted.width() / image.width())));
        if (wanted != image.size())
            image = image.scaled(wanted, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        return image;
    }
};

} // namespace

// ---- The C ABI ------------------------------------------------------------------

extern "C" {

rb_class *rb_class_new(const uint8_t *name, size_t name_len)
{
    auto *cls = new rb_class;
    cls->name = bytes(name, name_len);
    return cls;
}

uint32_t rb_class_property(rb_class *cls, const uint8_t *decl, size_t decl_len, bool writable)
{
    if (cls->meta)
        fail("class is sealed", cls->name);
    const Param typed = parseTyped(bytes(decl, decl_len), 0);
    if (typed.type.is(Type::Void))
        fail("void property", typed.name);
    cls->properties.push_back({typed.type, typed.name, writable});
    return uint32_t(cls->properties.size() - 1);
}

uint32_t rb_class_signal(rb_class *cls, const uint8_t *decl, size_t decl_len)
{
    if (cls->meta)
        fail("class is sealed", cls->name);
    cls->declaredSignals.push_back(parseCall(bytes(decl, decl_len), false));
    return uint32_t(cls->declaredSignals.size() - 1);
}

uint32_t rb_class_method(rb_class *cls, const uint8_t *decl, size_t decl_len)
{
    if (cls->meta)
        fail("class is sealed", cls->name);
    cls->methods.push_back(parseCall(bytes(decl, decl_len), true));
    return uint32_t(cls->methods.size() - 1);
}

void rb_class_handlers(rb_class *cls, rb_read_fn read, rb_write_fn write, rb_invoke_fn invoke,
                       rb_drop_fn drop)
{
    if (cls->meta)
        fail("class is sealed", cls->name);
    cls->read = read;
    cls->write = write;
    cls->invoke = invoke;
    cls->drop = drop;
}

rb_object *rb_object_new(rb_class *cls, void *ctx)
{
    requireGuiThread("rb_object_new");
    cls->seal();
    auto *object = new RbObject(cls, ctx);
    keepFromCollector(object);
    return asHandle(object);
}

void rb_expose(const uint8_t *name, size_t name_len, rb_object *obj)
{
    requireNotFinished("rb_expose");
    requireGuiThread("rb_expose");
    requireOutsideCallback("rb_expose");
    const QByteArray text = bytes(name, name_len);
    if (g_loaded)
        fail("exposed after rb_app_load", text);
    // QML's singletons are types, whose names start with a capital letter.
    if (!isIdentifier(text) || text.front() < 'A' || text.front() > 'Z')
        fail("exposed name doesn't start with a capital letter", text);
    for (const Exposure &exposure : exposed()) {
        if (exposure.name == text)
            fail("name exposed twice", text);
    }
    exposed().push_back({text, asQObject(obj)});
}

void rb_notify(rb_object *obj, uint32_t property)
{
    RbObject *object = asObject(obj);
    if (property >= object->cls()->properties.size())
        fail("no such property", object->cls()->name);
    QPointer<RbObject> target(object);
    enqueue([target, property] {
        if (!target)
            return;
        void *argv[] = {nullptr};
        QMetaObject::activate(target.data(), target->cls()->meta, target->cls()->notifierOf(property), argv);
    });
}

void rb_emit(rb_object *obj, uint32_t signal, rb_args *args)
{
    std::shared_ptr<rb_args> owned(args ? args : new rb_args);
    RbObject *object = asObject(obj);
    if (signal >= object->cls()->declaredSignals.size())
        fail("no such signal", object->cls()->name);
    // Checked here, on the caller's thread, so the message points at the wrong emit.
    const Decl &declared = object->cls()->declaredSignals[signal];
    const QByteArray where = object->cls()->name + "::" + declared.signature();
    if (owned->values.size() != declared.params.size())
        fail("wrong number of signal arguments", where);
    for (size_t i = 0; i < declared.params.size(); ++i)
        if (!fits(declared.params[i].type, owned->values[i]))
            fail("signal argument of the wrong type", where + " argument " + QByteArray::number(qulonglong(i)));
    QPointer<RbObject> target(object);
    enqueue([target, signal, owned] {
        if (!target)
            return;
        const Decl &decl = target->cls()->declaredSignals[signal];
        std::vector<QVariant> values(decl.params.size());
        std::vector<void *> argv(decl.params.size() + 1, nullptr);
        for (size_t i = 0; i < decl.params.size(); ++i) {
            const QMetaType type = metaTypeOf(decl.params[i].type);
            QVariant value = i < owned->values.size() ? owned->values[i] : QVariant();
            if (decl.params[i].type.is(Type::Int))
                value = toInt(value);
            else if (!value.convert(type))
                value = QVariant(type);
            values[i] = value;
            argv[i + 1] = values[i].data();
        }
        QMetaObject::activate(target.data(), target->cls()->meta, int(signal), argv.data());
    });
}

rb_object *rb_model_new(void *ctx, rb_rows_fn rows, rb_data_fn data, rb_drop_fn drop)
{
    requireGuiThread("rb_model_new");
    auto *model = new RbListModel(ctx, rows, data, drop);
    keepFromCollector(model);
    return asHandle(model);
}

uint32_t rb_model_role(rb_object *model, const uint8_t *name, size_t name_len)
{
    requireGuiThread("rb_model_role");
    return asModel(model)->addRole(bytes(name, name_len));
}

void rb_model_reset(rb_object *model)
{
    QPointer<RbListModel> target(asModel(model));
    enqueue([target] {
        if (target)
            target->reset();
    });
}

void rb_model_changed(rb_object *model, uint64_t first_row, uint64_t last_row)
{
    if (first_row > last_row)
        fail("first row is after last row", QByteArray::number(qulonglong(first_row)) + " > " + QByteArray::number(qulonglong(last_row)));
    QPointer<RbListModel> target(asModel(model));
    enqueue([target, first_row, last_row] {
        if (target)
            target->changed(first_row, last_row);
    });
}

size_t rb_arg_count(const rb_args *args) { return args ? args->values.size() : 0; }

static const QVariant &argAt(const rb_args *args, size_t index)
{
    static const QVariant none;
    return args && index < args->values.size() ? args->values[index] : none;
}

bool rb_arg_bool(const rb_args *args, size_t index) { return argAt(args, index).toBool(); }
int64_t rb_arg_int(const rb_args *args, size_t index) { return argAt(args, index).toLongLong(); }
double rb_arg_double(const rb_args *args, size_t index) { return argAt(args, index).toDouble(); }

size_t rb_arg_string_len(const rb_args *args, size_t index)
{
    return size_t(argAt(args, index).toString().toUtf8().size());
}

size_t rb_arg_string(const rb_args *args, size_t index, uint8_t *buf, size_t buf_len)
{
    const QByteArray utf8 = argAt(args, index).toString().toUtf8();
    const size_t n = qMin(size_t(utf8.size()), buf_len);
    if (n)
        memcpy(buf, utf8.constData(), n);
    return n;
}

void rb_ret_bool(rb_ret *out, bool value) { out->value = value; }
void rb_ret_int(rb_ret *out, int64_t value) { out->value = qlonglong(value); }
void rb_ret_double(rb_ret *out, double value) { out->value = value; }
void rb_ret_string(rb_ret *out, const uint8_t *utf8, size_t len) { out->value = QString::fromUtf8(bytes(utf8, len)); }
void rb_ret_object(rb_ret *out, rb_object *obj) { out->value = QVariant::fromValue(asQObject(obj)); }

rb_args *rb_args_new(void) { return new rb_args; }
void rb_push_bool(rb_args *args, bool value) { args->values.emplace_back(value); }
void rb_push_int(rb_args *args, int64_t value) { args->values.emplace_back(qlonglong(value)); }
void rb_push_double(rb_args *args, double value) { args->values.emplace_back(value); }
void rb_push_string(rb_args *args, const uint8_t *utf8, size_t len)
{
    args->values.emplace_back(QString::fromUtf8(bytes(utf8, len)));
}

void rb_gadget_declare(const uint8_t *name, size_t name_len, const uint8_t *fields, size_t fields_len)
{
    declareGadget(bytes(name, name_len), bytes(fields, fields_len));
}

void rb_ret_gadget(rb_ret *out, const uint8_t *name, size_t name_len, rb_args *fields)
{
    out->value = gadgetValue(bytes(name, name_len), fields);
}

void rb_push_gadget(rb_args *args, const uint8_t *name, size_t name_len, rb_args *fields)
{
    args->values.push_back(gadgetValue(bytes(name, name_len), fields));
}

const rb_args *rb_arg_gadget(const rb_args *args, size_t index)
{
    const QVariant &value = argAt(args, index);
    if (!gadgetIn(value))
        fail("not a gadget argument", QByteArray::number(qulonglong(index)));
    return &static_cast<const GadgetValue *>(value.constData())->fields;
}

void rb_image_publish(const uint8_t *name, size_t name_len, uint32_t width, uint32_t height,
                      const uint8_t *rgb, size_t rgb_len)
{
    if (width > 32768 || height > 32768)
        fail("image is larger than 32768 pixels a side", bytes(name, name_len));
    if (rgb_len < size_t(width) * height * 3)
        fail("image data is too short", bytes(name, name_len));
    const QImage view(rgb, int(width), int(height), int(width * 3), QImage::Format_RGB888);
    const QImage image = view.copy();
    Images &all = images();
    std::lock_guard<std::mutex> lock(all.mutex);
    all.byName.insert(QString::fromUtf8(bytes(name, name_len)), image);
}

double rb_now(void)
{
    using namespace std::chrono;
    return duration<double>(steady_clock::now().time_since_epoch()).count();
}

} // extern "C"

// ---- Applications -------------------------------------------------------------------
//
// The program's main() runs the application with rb_app_*.

namespace {

std::vector<QByteArray> g_arguments;
std::vector<char *> g_argv;
int g_argc = 0;
QQmlApplicationEngine *g_appEngine = nullptr;

// The process's arguments. A backend's main() has them in its own form, so the runtime reads them itself.
void readArguments()
{
    QFile file(QStringLiteral("/proc/self/cmdline"));
    if (file.open(QIODevice::ReadOnly)) {
        for (const QByteArray &argument : file.readAll().split('\0'))
            if (!argument.isEmpty())
                g_arguments.push_back(argument);
    }
    if (g_arguments.empty())
        g_arguments.push_back("app");
    for (QByteArray &argument : g_arguments)
        g_argv.push_back(argument.data());
    g_argv.push_back(nullptr);
    g_argc = int(g_arguments.size());
}

bool underWsl()
{
    QFile release(QStringLiteral("/proc/sys/kernel/osrelease"));
    return release.open(QIODevice::ReadOnly) && release.readAll().toLower().contains("microsoft");
}

// WSL's Linux has few fonts, so under WSL the app uses Segoe UI from the Windows side.
// $RB_FONT_DIR names another folder to take Segoe UI from, anywhere.
void useNiceFont()
{
    QStringList dirs;
    if (qEnvironmentVariableIsSet("RB_FONT_DIR"))
        dirs << qEnvironmentVariable("RB_FONT_DIR");
    if (underWsl())
        dirs << QStringLiteral("/mnt/c/Windows/Fonts");

    const QStringList files = {QStringLiteral("segoeui.ttf"), QStringLiteral("seguisb.ttf"),
                               QStringLiteral("segoeuib.ttf"), QStringLiteral("segoeuil.ttf")};
    QString family;
    for (const QString &dir : dirs) {
        for (const QString &file : files) {
            const QString path = QDir(dir).filePath(file);
            if (!QFileInfo::exists(path))
                continue;
            const int id = QFontDatabase::addApplicationFont(path);
            if (id >= 0 && family.isEmpty())
                family = QFontDatabase::applicationFontFamilies(id).value(0);
        }
    }
    if (!family.isEmpty())
        QGuiApplication::setFont(QFont(family, 10));
}

// RB_QML_SOURCE=<uri>=<dir>[:<uri>=<dir>...] loads a QML module's files from its source folder
// rather than from the program, so QML edits show on the next start without a rebuild.
class SourceInterceptor final : public QQmlAbstractUrlInterceptor {
public:
    SourceInterceptor()
    {
        const QStringList pairs = qEnvironmentVariable("RB_QML_SOURCE").split(QLatin1Char(':'), Qt::SkipEmptyParts);
        for (const QString &pair : pairs) {
            QString uri = pair.section(QLatin1Char('='), 0, 0);
            const QString dir = pair.section(QLatin1Char('='), 1);
            m_roots.append({QStringLiteral("/qt/qml/") + uri.replace(QLatin1Char('.'), QLatin1Char('/')) + QLatin1Char('/'), dir});
        }
    }

    bool active() const { return !m_roots.isEmpty(); }

    QUrl intercept(const QUrl &url, DataType) override
    {
        if (url.scheme() != QLatin1String("qrc"))
            return url;
        for (const auto &[prefix, dir] : m_roots) {
            if (!url.path().startsWith(prefix))
                continue;
            const QString local = QDir(dir).filePath(url.path().mid(prefix.size()));
            if (QFileInfo::exists(local))
                return QUrl::fromLocalFile(local);
        }
        return url;
    }

private:
    QList<QPair<QString, QString>> m_roots;
};

// Makes each exposed object a singleton of the module whose file `url` is, as
// qrc:/qt/qml/<uri, dots as slashes>/Main.qml, so QML that imports the module sees it by its name.
// The URL is the program's own even when RB_LOAD_QML loads a check in its place.
void registerExposed(const QByteArray &url)
{
    if (exposed().empty())
        return;
    static const QByteArray prefix = "qrc:/qt/qml/";
    const qsizetype slash = url.lastIndexOf('/');
    if (!url.startsWith(prefix) || slash <= prefix.size())
        fail("exposed objects need a module's URL, qrc:/qt/qml/<uri>/<file>", url);
    static QByteArray uri; // kept for Qt's registry
    uri = url.mid(prefix.size(), slash - prefix.size()).replace('/', '.');
    for (const Exposure &exposure : exposed())
        qmlRegisterSingletonInstance(uri.constData(), 1, 0, exposure.name.constData(), exposure.object);
}

void configureEngine(QQmlEngine *engine)
{
    g_engine = engine;
    engine->addImageProvider(QStringLiteral("rattle"), new RbImageProvider);
    auto *interceptor = new SourceInterceptor;
    if (interceptor->active())
        engine->addUrlInterceptor(interceptor);
    else
        delete interceptor;
}

} // namespace

extern "C" {

void rb_app_init(void)
{
    requireNotFinished("rb_app_init");
    if (g_appState == AppState::Running)
        return;
    g_appState = AppState::Running;
    readArguments();
    new QGuiApplication(g_argc, g_argv.data());
    useNiceFont();
    g_appEngine = new QQmlApplicationEngine;
    configureEngine(g_appEngine);
}

bool rb_app_load(const uint8_t *url, size_t url_len)
{
    requireNotFinished("rb_app_load");
    requireGuiThread("rb_app_load");
    requireOutsideCallback("rb_app_load");
    if (!g_appEngine)
        fail("rb_app_load before rb_app_init", bytes(url, url_len));
    if (!g_loaded) {
        g_loaded = true;
        registerExposed(bytes(url, url_len));
    }
    // RB_LOAD_QML runs other QML in the program's place, such as a test's.
    const QByteArray replacement = qgetenv("RB_LOAD_QML");
    const QString text = replacement.isEmpty() ? QString::fromUtf8(bytes(url, url_len)) : QString::fromLocal8Bit(replacement);
    const QUrl target = text.startsWith(QLatin1String("qrc:")) || text.contains(QLatin1String("://"))
                            ? QUrl(text)
                            : QUrl::fromLocalFile(QFileInfo(text).absoluteFilePath());
    const qsizetype before = g_appEngine->rootObjects().size();
    g_appEngine->load(target);
    return g_appEngine->rootObjects().size() > before;
}

int32_t rb_app_exec(void)
{
    requireNotFinished("rb_app_exec");
    requireGuiThread("rb_app_exec");
    requireOutsideCallback("rb_app_exec");
    if (!g_appEngine)
        fail("rb_app_exec before rb_app_init", "");

    // RB_SCREENSHOT=file.png saves the window after RB_SCREENSHOT_DELAY ms (default 3000), then quits.
    if (qEnvironmentVariableIsSet("RB_SCREENSHOT")) {
        const int delay = qEnvironmentVariableIsSet("RB_SCREENSHOT_DELAY")
                              ? qEnvironmentVariableIntValue("RB_SCREENSHOT_DELAY")
                              : 3000;
        QTimer::singleShot(delay, g_appEngine, [] {
            if (auto *window = qobject_cast<QQuickWindow *>(g_appEngine->rootObjects().value(0)))
                window->grabWindow().save(qEnvironmentVariable("RB_SCREENSHOT"));
            QGuiApplication::quit();
        });
    }

    const int status = QGuiApplication::exec();
    delete g_appEngine; // The backend's objects live until the process ends.
    g_appEngine = nullptr;
    g_engine = nullptr;
    g_appState = AppState::Finished;
    return status;
}

} // extern "C"

// ---- Served programs -------------------------------------------------------------
//
// The program asks for events, so C never calls it. Qt runs on a stack of its own: rb_served_next
// switches to it, and it switches back when QML needs the program, in the middle of the read,
// write or call. All of it is one thread.

#if !defined(__x86_64__)
#error "Served programs need x86-64, as Rattle does"
#endif

// Saves this stack's registers on it and its pointer in *from, and goes on where `to` was saved.
// It keeps what a call has to: rbx, rbp, r12 to r15, and the two floating-point control words.
// swapcontext would also save the signal mask, by a system call that costs more than the rest of a
// read from QML.
extern "C" void rb_switch_stack(void **from, void *to);
asm(R"(
    .text
    .p2align 4
    .local rb_switch_stack
    .type rb_switch_stack, @function
rb_switch_stack:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    subq $8, %rsp
    stmxcsr (%rsp)
    fnstcw 4(%rsp)
    movq %rsp, (%rdi)
    movq %rsi, %rsp
    ldmxcsr (%rsp)
    fldcw 4(%rsp)
    addq $8, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    ret
    .size rb_switch_stack, . - rb_switch_stack
)");

namespace {

constexpr size_t kServedStack = 8 * 1024 * 1024;

struct ServedModel {
    const struct Served *owner;
    uint32_t number;
    std::vector<uint32_t> roles; // their types
    rb_object *model = nullptr;
};

struct Served {
    rb_class *cls;
    uint32_t id;
    rb_object *object = nullptr;
    // The class's last properties are the models, which the runtime reads without asking.
    uint32_t properties = 0;
    std::vector<ServedModel *> models;
};

using Takes = std::array<uint32_t, 4>;

struct Serving {
    void *program = nullptr; // each stack's pointer, while the other runs
    void *qt = nullptr;
    QByteArray url;
    bool started = false; // rb_served_start has run
    bool running = false; // Qt's stack exists
    bool onQtStack = false;
    bool ended = false;
    int status = 1;

    // The event that waits. The program may move its rb_event, so what it passes is checked
    // against these and not by its address. `event` is where the next one goes.
    rb_event *event = nullptr;
    uint32_t wants = RB_NOTHING;
    Takes takes = {};
    const rb_args *args = nullptr;
    rb_ret *out = nullptr;
    const Served *served = nullptr;
    std::unique_ptr<rb_args> pushed; // for the next signal
    std::vector<const Served *> objects; // by id
};

Serving &serving()
{
    static auto *const instance = new Serving;
    return *instance;
}

uint32_t servedType(const ValueType &type, const QByteArray &where)
{
    if (type.is(Type::Void))
        return RB_NOTHING;
    if (type.is(Type::Bool))
        return RB_BOOL;
    if (type.is(Type::Int))
        return RB_INT;
    if (type.is(Type::Double))
        return RB_DOUBLE;
    if (type.is(Type::String))
        return RB_STRING;
    fail("type that an event can't carry", where);
}

// Hands the program an event, and returns once it asks for the next one. The event says what kind
// it is, which member it is about, what it wants and what it takes.
void ask(const Served &served, rb_event event, const rb_args *args, rb_ret *out)
{
    Serving &s = serving();
    if (!s.onQtStack)
        fail("served object used outside rb_served_next", served.cls->name);
    event.object = served.id;
    event.properties = served.properties;
    event.models = uint32_t(served.models.size());
    *s.event = event;
    s.wants = event.wants;
    std::copy(std::begin(event.takes), std::end(event.takes), s.takes.begin());
    s.args = args;
    s.out = out;
    s.served = &served;
    s.onQtStack = false;
    rb_switch_stack(&s.qt, s.program);
}

void servedRead(void *ctx, uint32_t property, rb_ret *out)
{
    const auto &served = *static_cast<Served *>(ctx);
    if (property >= served.properties)
        return rb_ret_object(out, served.models[property - served.properties]->model);
    const auto &declared = served.cls->properties[property];
    rb_event event = {};
    event.kind = RB_READ;
    event.member = property;
    event.wants = servedType(declared.type, declared.name);
    ask(served, event, nullptr, out);
}

void servedWrite(void *ctx, uint32_t property, const rb_args *value)
{
    const auto &served = *static_cast<Served *>(ctx);
    const auto &declared = served.cls->properties[property];
    rb_event event = {};
    event.kind = RB_WRITE;
    event.member = property;
    event.takes[0] = servedType(declared.type, declared.name);
    ask(served, event, value, nullptr);
}

void servedInvoke(void *ctx, uint32_t method, const rb_args *args, rb_ret *out)
{
    const auto &served = *static_cast<Served *>(ctx);
    const Decl &declared = served.cls->methods[method];
    rb_event event = {};
    event.kind = RB_INVOKE;
    event.member = method;
    event.wants = servedType(declared.result, declared.name);
    for (size_t i = 0; i < declared.params.size(); ++i)
        event.takes[i] = servedType(declared.params[i].type, declared.name);
    ask(served, event, args, out);
}

uint64_t servedRows(void *ctx)
{
    const auto &model = *static_cast<ServedModel *>(ctx);
    rb_event event = {};
    event.kind = RB_ROWS;
    event.member = model.number;
    event.wants = RB_INT;
    rb_ret rows;
    ask(*model.owner, event, nullptr, &rows);
    const qlonglong count = rows.value.toLongLong();
    if (count < 0)
        qWarning("rattlebridge: model %u of served object %u has %lld rows, so QML gets none", model.number,
                 model.owner->id, count);
    return uint64_t(qMax(count, 0LL));
}

void servedData(void *ctx, uint64_t row, uint32_t role, rb_ret *out)
{
    const auto &model = *static_cast<ServedModel *>(ctx);
    rb_event event = {};
    event.kind = RB_DATA;
    event.member = model.number;
    event.wants = model.roles[role];
    event.role = role;
    event.row = row;
    ask(*model.owner, event, nullptr, out);
}

// "cells(bool alive, int age)"
ServedModel *makeServedModel(const Served *owner, uint32_t number, const QByteArray &text, QByteArray &name)
{
    const qsizetype open = text.indexOf('(');
    name = text.left(open).trimmed();
    if (open < 0 || !text.endsWith(')') || !isIdentifier(name))
        fail("bad model declaration", text);
    auto *model = new ServedModel{owner, number, {}};
    model->model = rb_model_new(model, servedRows, servedData, nullptr);
    for (const QByteArray &part : text.mid(open + 1, text.size() - open - 2).split(',')) {
        const Param role = parseTyped(part.trimmed(), model->roles.size());
        const uint32_t type = servedType(role.type, text);
        if (type == RB_NOTHING)
            fail("bad model declaration", text);
        model->roles.push_back(type);
        rb_model_role(model->model, reinterpret_cast<const uint8_t *>(role.name.constData()), size_t(role.name.size()));
    }
    return model;
}

void serveQt()
{
    Serving &s = serving();
    if (rb_app_load(reinterpret_cast<const uint8_t *>(s.url.constData()), size_t(s.url.size())))
        s.status = rb_app_exec();
    else
        g_appState = AppState::Finished;
    s.ended = true;
    s.onQtStack = false;
    rb_switch_stack(&s.qt, s.program);
    std::abort(); // Nothing comes back here: rb_served_next sees that it ended.
}

// Makes the stack for Qt, as if serveQt's caller had just switched away from it.
void *makeQtStack()
{
    const size_t guard = size_t(sysconf(_SC_PAGESIZE));
    void *memory = mmap(nullptr, kServedStack + guard, PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_STACK, -1, 0);
    if (memory == MAP_FAILED || mprotect(memory, guard, PROT_NONE) != 0)
        fail("no memory for Qt's stack", "rb_served_next");
    // From the lowest: the control words, six registers, serveQt's address for `ret`, and a null
    // return address, which puts the stack where a function expects it, 8 past a multiple of 16.
    auto *top = reinterpret_cast<uint64_t *>(static_cast<char *>(memory) + guard + kServedStack) - 1;
    uint64_t *at = top - 8;
    std::fill(at, top + 1, 0);
    auto *control = reinterpret_cast<uint32_t *>(at);
    asm volatile("stmxcsr %0" : "=m"(control[0]));
    asm volatile("fnstcw %0" : "=m"(*reinterpret_cast<uint16_t *>(&control[1])));
    at[7] = reinterpret_cast<uint64_t>(&serveQt);
    return at;
}

const rb_args *requireTakes(const rb_event *event, uint32_t index, uint32_t type, const char *what)
{
    const Serving &s = serving();
    if (index >= s.takes.size() || event->takes[index] != s.takes[index] || s.takes[index] != type)
        fail("event has no such argument", what);
    return s.args;
}

// The object that the event is about, for what a program tells QML of it.
const Served &servedBy(const char *what)
{
    const Served *served = serving().served;
    if (!served)
        fail("no event has come yet", what);
    return *served;
}

rb_object *servedModel(const rb_event *event, uint32_t model, const char *what)
{
    const Served &served = servedBy(what);
    if (model >= event->models || model >= served.models.size())
        fail("event's object has no such model", what);
    return served.models[model]->model;
}

rb_args &pushed()
{
    Serving &s = serving();
    if (!s.pushed)
        s.pushed = std::make_unique<rb_args>();
    return *s.pushed;
}

// The programs that rb_program_start started, by number.
struct RunningProgram {
    pid_t pid = -1;
    int output = -1;
};

struct Programs {
    std::mutex mutex;
    QHash<uint32_t, RunningProgram> running;
    uint32_t last = 0;
};

Programs &programs()
{
    static auto *const instance = new Programs;
    return *instance;
}

void reap(pid_t child)
{
    while (waitpid(child, nullptr, 0) < 0 && errno == EINTR) {
    }
}

rb_ret *requireWants(rb_event *event, uint32_t type, const char *what)
{
    Serving &s = serving();
    if (event->wants != s.wants || s.wants != type)
        fail("event wants no such reply", what);
    s.wants = RB_NOTHING;
    event->wants = RB_NOTHING;
    return s.out;
}

} // namespace

extern "C" {

void rb_served_init(void)
{
    // By default, Qt's JavaScript engine takes any stack but the thread's own for an overflow.
    // It reads this once, as the first engine is made.
    if (g_appState != AppState::None)
        fail("the application was made before", "rb_served_init");
    if (!qEnvironmentVariableIsSet("QV4_MAX_CALL_DEPTH"))
        qputenv("QV4_MAX_CALL_DEPTH", "1000");
    rb_app_init();
}

uint32_t rb_served_object(const uint8_t *name, size_t name_len, const uint8_t *members, size_t members_len)
{
    requireGuiThread("rb_served_object");
    rb_class *cls = rb_class_new(name, name_len);
    auto *served = new Served{cls, uint32_t(serving().objects.size())}; // Lives until the exit, as the object does.
    serving().objects.push_back(served);
    const auto declare = [cls](const QByteArray &text, auto function, auto... more) {
        function(cls, reinterpret_cast<const uint8_t *>(text.constData()), size_t(text.size()), more...);
    };
    std::vector<QByteArray> modelNames;
    for (const QByteArray &part : bytes(members, members_len).split(';')) {
        QByteArray member = part.trimmed();
        const auto starts = [&member](const char *word) {
            if (!member.startsWith(word))
                return false;
            member = member.mid(qsizetype(strlen(word))).trimmed();
            return true;
        };
        if (starts("signal ")) {
            declare(member, rb_class_signal);
            const Decl &signal = cls->declaredSignals.back();
            for (const Param &param : signal.params)
                servedType(param.type, signal.signature());
        } else if (starts("model ")) {
            modelNames.emplace_back();
            served->models.push_back(
                makeServedModel(served, uint32_t(served->models.size()), member, modelNames.back()));
        } else if (member.contains('(')) {
            declare(member, rb_class_method);
            const Decl &method = cls->methods.back();
            if (method.params.size() > Takes().size())
                fail("served method takes more than four arguments", method.signature());
            servedType(method.result, method.signature());
            for (const Param &param : method.params)
                servedType(param.type, method.signature());
        } else {
            const bool writable = starts("writable ");
            declare(member, rb_class_property, writable);
            servedType(cls->properties.back().type, member);
        }
    }
    served->properties = uint32_t(cls->properties.size());
    for (const QByteArray &model : modelNames)
        declare("object " + model, rb_class_property, false);
    rb_class_handlers(cls, servedRead, servedWrite, servedInvoke, nullptr);
    served->object = rb_object_new(cls, served);
    rb_expose(name, name_len, served->object);
    return served->id;
}

// The id is checked on the GUI thread, where objects are made. A verdict assumes that this
// returns, so misuse is a warning and not an abort.
void rb_served_wake(uint32_t object)
{
    // Not `enqueue`: what a call queues is delivered as it ends, so an object that wakes itself for
    // each step of some work would keep Qt from anything else.
    QCoreApplication *app = QCoreApplication::instance();
    if (!app) {
        qWarning("rattlebridge: rb_served_wake before rb_served_init wakes nothing");
        return;
    }
    const auto wake = [object] {
        const auto &objects = serving().objects;
        if (object >= objects.size()) {
            qWarning("rattlebridge: there is no served object %u to wake", object);
            return;
        }
        const CallScope scope(CallScope::Act);
        rb_event event = {};
        event.kind = RB_WAKE;
        ask(*objects[object], event, nullptr, nullptr);
    };
    QMetaObject::invokeMethod(app, wake, Qt::QueuedConnection);
}

uint32_t rb_program_start(const uint8_t *command, size_t command_len)
{
    QList<QByteArray> words = bytes(command, command_len).split('\0');
    const auto refuse = [&words](const char *why) {
        qWarning("rattlebridge: can't run %s: %s", words[0].constData(), why);
        return uint32_t(0);
    };
    if (words[0].isEmpty())
        return refuse("it has no path");
    if (!words[0].startsWith('/')) {
        const QByteArray self = QFile::encodeName(QFileInfo(QStringLiteral("/proc/self/exe")).canonicalPath());
        words[0].prepend(self + '/');
    }
    std::vector<char *> argv;
    for (QByteArray &word : words)
        argv.push_back(word.data());
    argv.push_back(nullptr);

    // The second pipe carries the error of an exec that fails, and closes with one that works.
    int out[2], failure[2];
    if (pipe2(out, O_CLOEXEC) != 0)
        return refuse(strerror(errno));
    if (pipe2(failure, O_CLOEXEC) != 0) {
        const int error = errno;
        close(out[0]);
        close(out[1]);
        return refuse(strerror(error));
    }
    const pid_t parent = getpid();
    const pid_t child = fork();
    if (child == 0) {
        // Other threads may have held locks as it forked, so only system calls until the exec.
        prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (getppid() == parent && dup2(out[1], STDOUT_FILENO) >= 0)
            execv(argv[0], argv.data());
        const int error = errno;
        const ssize_t told = write(failure[1], &error, sizeof error);
        _exit(told == sizeof error ? 127 : 126);
    }
    int error = child < 0 ? errno : 0;
    close(out[1]);
    close(failure[1]);
    if (child > 0) {
        ssize_t n;
        while ((n = read(failure[0], &error, sizeof error)) < 0 && errno == EINTR) {
        }
        if (n != sizeof error)
            error = 0;
    }
    close(failure[0]);
    if (error != 0) {
        close(out[0]);
        if (child > 0)
            reap(child);
        return refuse(strerror(error));
    }
    Programs &all = programs();
    const std::lock_guard<std::mutex> lock(all.mutex);
    all.running.insert(++all.last, {child, out[0]});
    return all.last;
}

size_t rb_program_read(uint32_t program, uint8_t *output, size_t output_len)
{
    int from = -1;
    {
        Programs &all = programs();
        const std::lock_guard<std::mutex> lock(all.mutex);
        from = all.running.value(program).output;
    }
    size_t got = 0;
    while (from >= 0 && got < output_len) {
        const ssize_t n = read(from, output + got, output_len - got);
        if (n > 0)
            got += size_t(n);
        else if (n == 0 || errno != EINTR)
            break;
    }
    return got;
}

void rb_program_end(uint32_t program)
{
    RunningProgram ended;
    {
        Programs &all = programs();
        const std::lock_guard<std::mutex> lock(all.mutex);
        ended = all.running.take(program);
    }
    if (ended.pid <= 0)
        return;
    close(ended.output);
    kill(ended.pid, SIGKILL);
    reap(ended.pid);
}

void rb_served_start(const uint8_t *url, size_t url_len)
{
    requireNotFinished("rb_served_start");
    requireGuiThread("rb_served_start");
    Serving &s = serving();
    if (s.started)
        fail("started twice", bytes(url, url_len));
    s.started = true;
    s.url = bytes(url, url_len);
}

bool rb_served_next(rb_event *event)
{
    Serving &s = serving();
    if (s.ended)
        return false;
    requireGuiThread("rb_served_next");
    if (!s.started)
        fail("called before rb_served_start", "rb_served_next");
    if (s.wants != RB_NOTHING)
        fail("event was not answered", "rb_served_next");
    s.event = event;
    s.takes = {};
    s.pushed.reset();
    s.onQtStack = true;
    if (!s.running) {
        s.running = true;
        s.qt = makeQtStack();
    }
    rb_switch_stack(&s.program, s.qt);
    if (s.ended)
        *event = {};
    return !s.ended;
}

uint8_t rb_served_status(void)
{
    if (!serving().ended)
        fail("the application has not finished", "rb_served_status");
    return uint8_t(serving().status);
}

bool rb_event_bool(const rb_event *event, uint32_t index)
{
    return rb_arg_bool(requireTakes(event, index, RB_BOOL, "rb_event_bool"), index);
}

int32_t rb_event_int(const rb_event *event, uint32_t index)
{
    return int32_t(rb_arg_int(requireTakes(event, index, RB_INT, "rb_event_int"), index)); // QML's int has 32 bits.
}

double rb_event_double(const rb_event *event, uint32_t index)
{
    return rb_arg_double(requireTakes(event, index, RB_DOUBLE, "rb_event_double"), index);
}

size_t rb_event_string_len(const rb_event *event, uint32_t index)
{
    return rb_arg_string_len(requireTakes(event, index, RB_STRING, "rb_event_string_len"), index);
}

size_t rb_event_string(const rb_event *event, uint32_t index, uint8_t *buf, size_t buf_len)
{
    return rb_arg_string(requireTakes(event, index, RB_STRING, "rb_event_string"), index, buf, buf_len);
}

void rb_reply_bool(rb_event *event, bool value) { rb_ret_bool(requireWants(event, RB_BOOL, "rb_reply_bool"), value); }
void rb_reply_int(rb_event *event, int32_t value) { rb_ret_int(requireWants(event, RB_INT, "rb_reply_int"), value); }

void rb_reply_double(rb_event *event, double value)
{
    rb_ret_double(requireWants(event, RB_DOUBLE, "rb_reply_double"), value);
}

void rb_reply_string(rb_event *event, const uint8_t *utf8, size_t len)
{
    rb_ret_string(requireWants(event, RB_STRING, "rb_reply_string"), utf8, len);
}

void rb_reply_default(rb_event *event)
{
    const Serving &s = serving();
    if (event->wants != s.wants)
        fail("event was changed", "rb_reply_default");
    if (s.wants == RB_NOTHING)
        return;
    static const char *const kinds[] = {"property", "property", "method", "the rows of model", "a role of model"};
    qWarning("rattlebridge: no reply for %s %u of served object %u, so QML gets a default",
             kinds[qMin<uint32_t>(event->kind, RB_DATA)], event->member, event->object);
    switch (s.wants) {
    case RB_BOOL:
        return rb_reply_bool(event, false);
    case RB_INT:
        return rb_reply_int(event, 0);
    case RB_DOUBLE:
        return rb_reply_double(event, 0);
    default:
        return rb_reply_string(event, nullptr, 0);
    }
}

void rb_event_notify(const rb_event *event, uint32_t property)
{
    const Served &served = servedBy("rb_event_notify");
    if (property >= event->properties || property >= served.properties)
        fail("event's object has no such property", "rb_event_notify");
    rb_notify(served.object, property);
}

void rb_event_model_reset(const rb_event *event, uint32_t model)
{
    rb_model_reset(servedModel(event, model, "rb_event_model_reset"));
}

void rb_event_model_changed(const rb_event *event, uint32_t model, uint64_t first_row, uint64_t last_row)
{
    rb_model_changed(servedModel(event, model, "rb_event_model_changed"), first_row, last_row);
}

void rb_event_push_bool(const rb_event *, bool value) { rb_push_bool(&pushed(), value); }
void rb_event_push_int(const rb_event *, int32_t value) { rb_push_int(&pushed(), value); }
void rb_event_push_double(const rb_event *, double value) { rb_push_double(&pushed(), value); }

void rb_event_push_string(const rb_event *, const uint8_t *utf8, size_t len)
{
    rb_push_string(&pushed(), utf8, len);
}

// A verdict assumes that this returns, so a signal that doesn't fit is a warning and not an abort.
bool rb_event_emit(const rb_event *event, uint32_t signal)
{
    pushed();
    const std::unique_ptr<rb_args> args = std::move(serving().pushed);
    const Served *served = serving().served;
    const auto fitsSignal = [&] {
        if (!served || signal >= served->cls->declaredSignals.size())
            return false;
        const auto &params = served->cls->declaredSignals[signal].params;
        if (params.size() != args->values.size())
            return false;
        for (size_t i = 0; i < params.size(); ++i) {
            if (!fits(params[i].type, args->values[i]))
                return false;
        }
        return true;
    };
    if (!fitsSignal()) {
        qWarning("rattlebridge: served object %u has no signal %u that takes what was pushed, so none is emitted",
                 event->object, signal);
        return false;
    }
    rb_emit(served->object, signal, new rb_args(*args));
    return true;
}

} // extern "C"
