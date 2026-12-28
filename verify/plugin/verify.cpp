// A qmllint plugin that checks what a QML file's properties depend on, before anything runs.
//
// Plugin.Verify.binding-loop: properties that depend on each other in a loop. Qt reports a binding
// loop only when one runs; this finds the loop in the source, including the parts that Qt Quick
// adds itself. Each property of an object of the file is a node, and so is each of its JS
// functions. An edge says that one node's value follows another's:
//
//   - a binding follows each property that its expression reads and each function it calls;
//   - a function follows each property that its body reads and each function it calls;
//   - a Text's implicit and content sizes follow its text and font, and with a wrap mode, its width;
//   - a Row, Column, Grid or Flow's implicit size follows its children's sizes, and it places
//     them: in a Row each child's x follows the widths of the children before it, in a Column
//     each one's y their heights, and in a Grid or Flow both follow its implicit size;
//   - a layout's implicit size follows its children's size hints: each one's Layout.preferredWidth,
//     or by default its implicit width, and its Layout.minimumWidth and Layout.maximumWidth;
//   - a layout places and sizes its children from its own size and, along a RowLayout's or a
//     ColumnLayout's direction and both ways in a GridLayout, from all their hints, which its
//     implicit size follows; across it, from the child's own hints, unless the child fills;
//   - anchors place an item where its targets' lines are, and size it when they set both its
//     edges (fill, or two of left, right and horizontalCenter): its x follows a sibling target's x,
//     and its width when the line is right or horizontalCenter, and the parent's width likewise;
//     anchored by its right or centre alone, its x follows its own width; its margins count too;
//   - an item whose width isn't set, by a binding, its anchors or a layout, follows its implicit
//     width, and so for height;
//   - childrenRect follows each child's x, y, width and height;
//   - a Repeater's delegate is a child of the Repeater's parent, and `parent` in it is that item;
//     a ListView's contentHeight follows its delegate's height (contentWidth when horizontal);
//   - a Loader with a size of its own sizes its item, and any other takes its implicit size from it;
//   - an object of another file's component follows what the component's summary says (below);
//   - a group property, as `font`, follows each of its parts that is bound, as `font.pixelSize`.
//
// qmllint reports bindings, reads and calls in its own order, so each edge is checked as it is
// added: the edge that closes a loop finds the rest of it already there. The loop is reported at a
// binding in it; a loop of functions alone is recursion, not a binding loop. A loop that only a
// condition keeps from running is reported, as the source allows it:
// `// qmllint disable Plugin.Verify.binding-loop` on the reported line silences it.
//
// Plugin.Verify.unreachable: what a user can click or type in, but not reach with Tab.
// Plugin.Verify.focus-trap: what Tab reaches and can't leave. The class Focus has their rules.
//
// qmllint shows a plugin one file at a time. So with $VERIFY_SUMMARIES set to a folder, the plugin
// writes there what each property of a file's root follows among the root's others, and reads it
// where another file uses the component. verify/summarize.sh runs qmllint until they settle.

#include <QtCore/QCryptographicHash>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QSet>
#include <QtCore/QStringList>
#include <QtCore/QtPlugin>
#include <QtQmlCompiler/qqmlsa.h>

#include <algorithm>
#include <array>
#include <memory>
#include <utility>

namespace {

// qmllint names the categories of a plugin that isn't Qt's "Plugin.<name>.<category>".
constexpr QQmlSA::LoggerWarningId bindingLoop{"Plugin.Verify.binding-loop"};
constexpr QQmlSA::LoggerWarningId unreachable{"Plugin.Verify.unreachable"};
constexpr QQmlSA::LoggerWarningId focusTrap{"Plugin.Verify.focus-trap"};

// A property of an object of the file.
struct Node {
    QQmlSA::Element element;
    QString property;

    friend bool operator==(const Node &a, const Node &b)
    {
        return a.element == b.element && a.property == b.property;
    }
    friend size_t qHash(const Node &node, size_t seed = 0) noexcept
    {
        return qHashMulti(seed, node.element, node.property);
    }
};

// Why one property follows another. Each but Binding is named in a report.
enum class Why {
    Binding,
    Group,
    ImplicitSize,
    TextContent,
    Wrap,
    Children,
    Places,
    LayoutHints,
    LayoutSizes,
    LayoutPlaces,
    ChildrenRect,
    Content,
    LoaderItem,
    LoaderSizes,
    Component, // the edge names the component
    Anchors    // the edge names its anchor
};

const char *reason(Why why)
{
    switch (why) {
    case Why::Binding:
    case Why::Group:
        return nullptr;
    case Why::ImplicitSize:
        return "its implicit size, as its size isn't set";
    case Why::TextContent:
        return "a Text's size follows its text and font";
    case Why::Wrap:
        return "a wrapping Text's height follows its width";
    case Why::Children:
        return "a positioner's size follows its children";
    case Why::Places:
        return "a positioner places its children by their sizes";
    case Why::LayoutHints:
        return "a layout's implicit size follows its children's size hints";
    case Why::LayoutSizes:
        return "a layout sizes its children from its size and their hints";
    case Why::LayoutPlaces:
        return "a layout places its children by its size and their hints";
    case Why::ChildrenRect:
        return "childrenRect follows its children's geometry";
    case Why::Content:
        return "a view's content size follows its delegates";
    case Why::LoaderItem:
        return "a Loader's implicit size follows its item";
    case Why::LoaderSizes:
        return "a Loader with a size of its own sizes its item";
    case Why::Component:
    case Why::Anchors:
        return nullptr;
    }
    return nullptr;
}

struct Edge {
    Node to;
    Why why;
    QQmlSA::SourceLocation location; // of the binding, when one made the edge
    QString note;                    // the reason to show, if not the one of `why`
};

// The properties of an axis: x or y, and what places and sizes an item along it.
struct Axis {
    QString position, size, implicit;
    QString start, end, center; // anchor lines
    QString preferred, minimum, maximum; // Layout's hints
    bool vertical;
};

const std::array<Axis, 2> &axes()
{
    static const std::array<Axis, 2> all = {{
        {QStringLiteral("x"), QStringLiteral("width"), QStringLiteral("implicitWidth"),
         QStringLiteral("left"), QStringLiteral("right"), QStringLiteral("horizontalCenter"),
         QStringLiteral("preferredWidth"), QStringLiteral("minimumWidth"), QStringLiteral("maximumWidth"),
         false},
        {QStringLiteral("y"), QStringLiteral("height"), QStringLiteral("implicitHeight"),
         QStringLiteral("top"), QStringLiteral("bottom"), QStringLiteral("verticalCenter"),
         QStringLiteral("preferredHeight"), QStringLiteral("minimumHeight"), QStringLiteral("maximumHeight"),
         true},
    }};
    return all;
}

const QStringList &anchorLineNames()
{
    static const QStringList all = {QStringLiteral("fill"), QStringLiteral("centerIn"),
                                    QStringLiteral("left"), QStringLiteral("right"),
                                    QStringLiteral("horizontalCenter"), QStringLiteral("top"),
                                    QStringLiteral("bottom"), QStringLiteral("verticalCenter"),
                                    QStringLiteral("baseline")};
    return all;
}

// Whether anchors place an item along the axis.
bool placedByAnchors(const QSet<QString> &lines, const Axis &axis)
{
    return lines.contains(QStringLiteral("fill")) || lines.contains(QStringLiteral("centerIn"))
           || lines.contains(axis.start) || lines.contains(axis.end) || lines.contains(axis.center)
           || (axis.vertical && lines.contains(QStringLiteral("baseline")));
}

// Whether anchors set both of an item's edges along the axis, and so its size.
bool sizedByAnchors(const QSet<QString> &lines, const Axis &axis)
{
    const int set = int(lines.contains(axis.start)) + int(lines.contains(axis.end))
                    + int(lines.contains(axis.center));
    return lines.contains(QStringLiteral("fill")) || set >= 2;
}

// A read of a property, or a call of a function, at its place in the source.
struct Read {
    quint32 offset;
    Node node;
};

// A binding's expression or a function's body, which follows what is read inside it.
struct Span {
    quint32 offset;
    quint32 end;
    Node target;
    QQmlSA::SourceLocation location; // of the binding; none for a function
};

class Loops final : public QQmlSA::PropertyPass {
public:
    Loops(QQmlSA::PassManager *manager, const QQmlSA::Element &root)
        : PropertyPass(manager), m_root(root), m_file(root.filePath())
    {
        m_item = resolveType("QtQuick", "Item");
        m_text = resolveType("QtQuick", "Text");
        m_row = resolveType("QtQuick", "Row");
        m_column = resolveType("QtQuick", "Column");
        m_flow = resolveType("QtQuick", "Flow");
        m_positioners = {m_row, m_column, resolveType("QtQuick", "Grid"), m_flow};
        for (const char *name : {"RowLayout", "ColumnLayout", "GridLayout", "StackLayout"})
            m_layouts.append(resolveType("QtQuick.Layouts", name));
        m_repeater = resolveType("QtQuick", "Repeater");
        m_listView = resolveType("QtQuick", "ListView");
        m_loader = resolveType("QtQuick", "Loader");
        m_component = resolveType("QtQml", "Component");
        m_summaries = qEnvironmentVariable("VERIFY_SUMMARIES");
    }

    ~Loops() override { writeSummary(); }

    void onRead(const QQmlSA::Element &owner, const QString &property,
                const QQmlSA::Element &readScope, QQmlSA::SourceLocation location) override
    {
        const QQmlSA::Element element = reached(owner, location);
        // A capital starts a type's name, as in `KeyNavigation.BeforeItem`.
        if (!isInstance(element) || property.isEmpty() || property.front().isUpper())
            return;
        const QQmlSA::Element next = navigation({location.offset(), Node{element, property}});
        if (!next.isNull())
            m_reached = {location.offset() + location.length() + 1, next};
        learn(element);
        if (isInstance(readScope))
            learn(readScope);
        route({location.offset(), Node{element, property}});
    }

    // A call of a function of the file is a read of it, as the function follows what it reads.
    void onCall(const QQmlSA::Element &owner, const QString &method,
                const QQmlSA::Element &readScope, QQmlSA::SourceLocation location) override
    {
        const QQmlSA::Element element = reached(owner, location);
        if (!isInstance(element))
            return;
        learn(element);
        if (isInstance(readScope))
            learn(readScope);
        const Node function{element, method + QStringLiteral("()")};
        if (m_functions.contains(function))
            route({location.offset(), function});
    }

    void onBinding(const QQmlSA::Element &element, const QString &property,
                   const QQmlSA::Binding &binding, const QQmlSA::Element &,
                   const QQmlSA::Element &) override
    {
        if (!isInstance(element))
            return;
        learn(element);
        if (binding.bindingType() == QQmlSA::BindingType::Object) {
            // What goes into an item's default property is its child. A delegate, a Component
            // or another object property isn't.
            const QQmlSA::Element child = binding.objectType();
            if (!isInstance(child))
                return;
            if (makesContent(property)) {
                if (is(child, m_component))
                    m_users[child].append(element);
                else
                    learnContent(element, child);
            } else if (property == element.defaultPropertyName()) {
                learnChild(element, child);
            }
            return;
        }
        if (binding.bindingType() != QQmlSA::BindingType::Script
            || binding.scriptKind() != QQmlSA::ScriptBindingKind::PropertyBinding)
            return;

        const QQmlSA::SourceLocation location = binding.sourceLocation();
        const Span span{location.offset(), location.offset() + location.length(),
                        Node{element, property}, location};
        const QList<Read> reads = takePending(span);

        // `delegate: row`, where `row` is the id of a Component.
        if (makesContent(property)) {
            for (const Read &read : reads) {
                const QQmlSA::Element component = navigation(read);
                if (!is(component, m_component))
                    continue;
                m_users[component].append(element);
                if (m_contents.contains(component))
                    learnContent(element, m_contents.value(component));
            }
        }
        const QString anchors = QStringLiteral("anchors.");
        if (property.startsWith(anchors) && anchorLineNames().contains(property.mid(anchors.size()))) {
            anchor(element, property.mid(anchors.size()), reads, location);
            return;
        }

        const qsizetype dot = property.indexOf(QLatin1Char('.'));
        if (dot > 0)
            addEdge({element, property.left(dot)}, span.target, Why::Group, location);
        addSpan(span, reads);
    }

private:
    bool isInstance(const QQmlSA::Element &element) const
    {
        return !element.isNull() && element.filePath() == m_file
               && element.scopeType() == QQmlSA::ScopeType::QMLScope;
    }

    static bool is(const QQmlSA::Element &element, const QQmlSA::Element &type)
    {
        return !type.isNull() && !element.isNull() && element.inherits(type);
    }

    static bool makesContent(const QString &property)
    {
        return property == QLatin1String("delegate") || property == QLatin1String("sourceComponent");
    }

    // The object that a member read or a call at `location` is on. qmllint gives the type that it
    // knows, which for `parent` in a delegate or a function of another file's component isn't
    // the object; the `parent` or id right before the dot is.
    QQmlSA::Element reached(const QQmlSA::Element &owner, const QQmlSA::SourceLocation &location) const
    {
        return m_reached.first == location.offset() ? m_reached.second : owner;
    }

    // The item that `parent` is in the object: for a Repeater's delegate the Repeater's own parent,
    // for a Loader's item the Loader, and for a view's delegate none of the file's.
    QQmlSA::Element visualParent(const QQmlSA::Element &element) const
    {
        QQmlSA::Element parent = element.parentScope();
        if (is(parent, m_component)) {
            const QList<QQmlSA::Element> users = m_users.value(parent);
            parent = users.isEmpty() ? parent.parentScope() : users.first();
            if (!is(parent, m_repeater) && !is(parent, m_loader))
                return QQmlSA::Element();
        }
        if (is(parent, m_repeater))
            return visualParent(parent);
        return is(parent, m_listView) ? QQmlSA::Element() : parent;
    }

    // Whether something other than the item's implicit size sets its size along the axis.
    bool sized(const QQmlSA::Element &element, const Axis &axis) const
    {
        const QQmlSA::Element parent = visualParent(element);
        return element == m_root || (!parent.isNull() && inheritsAny(parent, m_layouts))
               || sizedByAnchors(anchorLines(element), axis) || element.hasPropertyBindings(axis.size)
               || (is(parent, m_loader) && sized(parent, axis));
    }

    bool inheritsAny(const QQmlSA::Element &element, const QList<QQmlSA::Element> &types) const
    {
        return std::any_of(types.begin(), types.end(), [&](const QQmlSA::Element &type) {
            return !type.isNull() && element.inherits(type);
        });
    }

    // Whether the object binds a property of an attached object, as Layout.preferredWidth.
    static bool bindsAttached(const QQmlSA::Element &element, const QString &attached,
                              const QString &property)
    {
        const QList<QQmlSA::Binding> bindings = element.propertyBindings(attached);
        for (const QQmlSA::Binding &binding : bindings) {
            if (binding.bindingType() == QQmlSA::BindingType::AttachedProperty
                && binding.attachedType().hasOwnPropertyBindings(property))
                return true;
        }
        return false;
    }

    // The anchor lines that the object binds, as left and fill.
    static QSet<QString> anchorLines(const QQmlSA::Element &element)
    {
        QSet<QString> lines;
        const QList<QQmlSA::Binding> bindings = element.propertyBindings(QStringLiteral("anchors"));
        for (const QQmlSA::Binding &binding : bindings) {
            if (binding.bindingType() != QQmlSA::BindingType::GroupProperty)
                continue;
            const QQmlSA::Element group = binding.groupType();
            for (const QString &line : anchorLineNames()) {
                if (group.hasOwnPropertyBindings(line))
                    lines.insert(line);
            }
        }
        return lines;
    }

    // Makes what the anchor `line` sets of the object follow its target: for fill and centerIn
    // the object that the binding reads, and for a line the object whose line it reads.
    void anchor(const QQmlSA::Element &element, const QString &line, const QList<Read> &reads,
                const QQmlSA::SourceLocation &location)
    {
        const QString note = QStringLiteral("anchors.") + line;
        const QSet<QString> lines = anchorLines(element);
        const QQmlSA::Element parent = visualParent(element);
        const bool fill = line == QLatin1String("fill");
        const bool whole = fill || line == QLatin1String("centerIn");
        const QString baseline = QStringLiteral("baseline");
        const QString baselineOffset = QStringLiteral("baselineOffset");
        const auto follows = [&](const QString &property, const QQmlSA::Element &object, const QString &of) {
            addEdge({element, property}, {object, of}, Why::Anchors, location, note);
        };
        for (const Axis &axis : axes()) {
            const bool own = whole || line == axis.start || line == axis.end || line == axis.center
                             || (axis.vertical && line == baseline);
            if (!own)
                continue;
            for (const Read &read : reads) {
                const QQmlSA::Element navigated = navigation(read);
                QQmlSA::Element target;
                QString targetLine;
                if (whole) {
                    target = navigated;
                } else if (navigated.isNull() && anchorLineNames().contains(read.node.property)) {
                    target = read.node.element;
                    targetLine = read.node.property;
                }
                if (target.isNull())
                    continue;
                // Where the target is, in the coordinates of the object's parent: a sibling's
                // place counts, the parent's doesn't.
                const bool sibling = target != parent;
                if (whole) {
                    if (sibling)
                        follows(axis.position, target, axis.position);
                    follows(fill ? axis.size : axis.position, target, axis.size);
                    continue;
                }
                QStringList at;
                if (sibling)
                    at.append(axis.position);
                if (targetLine == axis.end || targetLine == axis.center)
                    at.append(axis.size);
                else if (targetLine == baseline)
                    at.append(baselineOffset);
                for (const QString &property : std::as_const(at)) {
                    follows(axis.position, target, property);
                    if (line != baseline && sizedByAnchors(lines, axis))
                        follows(axis.size, target, property);
                }
            }
            // Anchored by its centre, right or baseline alone, it is placed by its own size.
            if (line == QLatin1String("centerIn") || (!whole && line != axis.start && !lines.contains(axis.start)
                                                      && !sizedByAnchors(lines, axis)))
                follows(axis.position, element, line == baseline ? baselineOffset : axis.size);
        }
    }

    // Gives the read to the binding or function it is in, or keeps it for one still to come.
    void route(const Read &read)
    {
        for (const Span &span : std::as_const(m_spans)) {
            if (read.offset >= span.offset && read.offset < span.end) {
                follow(span, read);
                return;
            }
        }
        m_pending.append(read);
    }

    QList<Read> takePending(const Span &span)
    {
        QList<Read> reads;
        for (qsizetype i = m_pending.size() - 1; i >= 0; --i) {
            if (m_pending[i].offset >= span.offset && m_pending[i].offset < span.end)
                reads.append(m_pending.takeAt(i));
        }
        std::reverse(reads.begin(), reads.end());
        return reads;
    }

    void addSpan(const Span &span, const QList<Read> &reads)
    {
        m_spans.append(span);
        for (const Read &read : reads)
            follow(span, read);
    }

    // The object that a read reaches, if it reads `parent` or an id rather than a value.
    QQmlSA::Element navigation(const Read &read)
    {
        if (m_functions.contains(read.node))
            return QQmlSA::Element();
        if (read.node.property == QLatin1String("parent"))
            return visualParent(read.node.element);
        const QQmlSA::Element byId = resolveIdToElement(read.node.property, read.node.element);
        return isInstance(byId) ? byId : QQmlSA::Element();
    }

    void follow(const Span &span, const Read &read)
    {
        if (!navigation(read).isNull())
            return;
        addEdge(span.target, read.node, Why::Binding, span.location);
    }

    // What Qt Quick makes an object's properties follow, by its type.
    void learn(const QQmlSA::Element &element)
    {
        if (m_learnt.contains(element))
            return;
        m_learnt.insert(element);
        // Each of its functions follows what its body reads and calls.
        const QQmlSA::Method::Methods methods = element.ownMethods();
        for (auto it = methods.begin(); it != methods.end(); ++it) {
            const QQmlSA::SourceLocation body = it.value().sourceLocation();
            if (it.value().methodType() != QQmlSA::MethodType::Method || !body.isValid())
                continue;
            const Node function{element, it.key() + QStringLiteral("()")};
            m_functions.insert(function);
            const Span span{body.offset(), body.offset() + body.length(), function,
                            QQmlSA::SourceLocation()};
            addSpan(span, takePending(span));
        }
        learnComponent(element);
        const QQmlSA::Element scope = element.parentScope();
        if (is(scope, m_component)) {
            m_contents.insert(scope, element);
            const QList<QQmlSA::Element> users = m_users.value(scope);
            for (const QQmlSA::Element &user : users)
                learnContent(user, element);
        }
        if (m_item.isNull() || !element.inherits(m_item))
            return;
        const QSet<QString> lines = anchorLines(element);
        const QString anchors = QStringLiteral("anchors");
        const QString margins = QStringLiteral("anchor margins");
        for (const Axis &axis : axes()) {
            // The file's root is sized by whoever uses the file.
            if (!sized(element, axis))
                addEdge({element, axis.size}, {element, axis.implicit}, Why::ImplicitSize);
            // What its anchors set follows their margins, which the group `anchors` follows.
            if (placedByAnchors(lines, axis))
                addEdge({element, axis.position}, {element, anchors}, Why::Anchors, QQmlSA::SourceLocation(), margins);
            if (sizedByAnchors(lines, axis))
                addEdge({element, axis.size}, {element, anchors}, Why::Anchors, QQmlSA::SourceLocation(), margins);
        }
        if (!m_text.isNull() && element.inherits(m_text)) {
            const QStringList sizes = {QStringLiteral("implicitWidth"), QStringLiteral("implicitHeight"),
                                       QStringLiteral("contentWidth"), QStringLiteral("contentHeight"),
                                       QStringLiteral("paintedWidth"), QStringLiteral("paintedHeight"),
                                       QStringLiteral("lineCount"), QStringLiteral("truncated")};
            const bool wraps = element.hasPropertyBindings(QStringLiteral("wrapMode"));
            for (const QString &size : sizes) {
                addEdge({element, size}, {element, QStringLiteral("text")}, Why::TextContent);
                addEdge({element, size}, {element, QStringLiteral("font")}, Why::TextContent);
                if (wraps && size != QLatin1String("implicitWidth") && size != QLatin1String("contentWidth")
                    && size != QLatin1String("paintedWidth"))
                    addEdge({element, size}, {element, QStringLiteral("width")}, Why::Wrap);
            }
        }
    }

    // What a Repeater, a view or a Loader makes of its delegate or component.
    void learnContent(const QQmlSA::Element &owner, const QQmlSA::Element &content)
    {
        learn(content);
        if (is(owner, m_repeater)) {
            const QQmlSA::Element parent = visualParent(owner);
            if (isInstance(parent))
                learnChild(parent, content);
        } else if (is(owner, m_listView)) {
            // A view that sets its orientation may lay out either way.
            addEdge({owner, QStringLiteral("contentHeight")}, {content, QStringLiteral("height")}, Why::Content);
            if (owner.hasPropertyBindings(QStringLiteral("orientation")))
                addEdge({owner, QStringLiteral("contentWidth")}, {content, QStringLiteral("width")}, Why::Content);
        } else if (is(owner, m_loader)) {
            for (const Axis &axis : axes()) {
                const bool sizes = sized(owner, axis);
                addEdge({owner, axis.implicit}, {content, sizes ? axis.implicit : axis.size}, Why::LoaderItem);
                if (sizes)
                    addEdge({content, axis.size}, {owner, axis.size}, Why::LoaderSizes);
            }
        }
    }

    // What an object of another file's component follows inside it.
    void learnComponent(const QQmlSA::Element &element)
    {
        const QQmlSA::Element base = element.baseType();
        if (m_summaries.isEmpty() || base.isNull() || !base.isComposite() || base.filePath() == m_file)
            return;
        QFile file(summaryPath(base.filePath()));
        if (!file.open(QIODevice::ReadOnly))
            return;
        const QString note = QStringLiteral("inside ") + QFileInfo(base.filePath()).completeBaseName();
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
        for (const QString &line : lines) {
            const QStringList names = line.split(QLatin1Char(' '));
            if (names.size() != 2)
                continue;
            const QString &from = names[0];
            if (from.endsWith(QLatin1String("()")))
                m_functions.insert({element, from});
            // What this object sets, by a binding, its anchors or a layout, replaces the component's.
            bool replaced = element.hasOwnPropertyBindings(from);
            for (const Axis &axis : axes()) {
                const QQmlSA::Element parent = visualParent(element);
                replaced = replaced || (from == axis.size
                                        && (sizedByAnchors(anchorLines(element), axis)
                                            || (!parent.isNull() && inheritsAny(parent, m_layouts))));
            }
            if (!replaced)
                addEdge({element, from}, {element, names[1]}, Why::Component, QQmlSA::SourceLocation(), note);
        }
    }

    QString summaryPath(const QString &file) const
    {
        const QByteArray name = QCryptographicHash::hash(QFileInfo(file).canonicalFilePath().toUtf8(),
                                                         QCryptographicHash::Sha1).toHex();
        return QDir(m_summaries).filePath(QString::fromLatin1(name));
    }

    // Writes, for each property of the root, the root's other properties that it follows with none
    // of the root's between them: where the component is used, one between may be set anew.
    void writeSummary() const
    {
        if (m_summaries.isEmpty())
            return;
        QStringList lines;
        for (auto it = m_follows.begin(); it != m_follows.end(); ++it) {
            if (it.key().element != m_root)
                continue;
            QList<Node> next{it.key()};
            QSet<Node> seen{it.key()};
            while (!next.isEmpty()) {
                const QList<Edge> edges = m_follows.value(next.takeLast());
                for (const Edge &edge : edges) {
                    if (seen.contains(edge.to))
                        continue;
                    seen.insert(edge.to);
                    if (edge.to.element == m_root)
                        lines.append(it.key().property + QLatin1Char(' ') + edge.to.property + QLatin1Char('\n'));
                    else
                        next.append(edge.to);
                }
            }
        }
        lines.sort();
        QFile file(summaryPath(m_file));
        if (file.open(QIODevice::WriteOnly))
            file.write(lines.join(QString()).toUtf8());
    }

    // A property that an alias of the root names is one node with the alias. The API doesn't say
    // what an alias names, so this reads `property alias name: id.property` in the source.
    Node canonical(const Node &node)
    {
        if (!m_aliasesRead) {
            m_aliasesRead = true;
            QFile file(m_file);
            const QString source = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
            static const QRegularExpression alias(
                    QStringLiteral("^\\s*property alias (\\w+): *(\\w+)\\.([\\w.]+)"),
                    QRegularExpression::MultilineOption);
            for (auto it = alias.globalMatch(source); it.hasNext();) {
                const QRegularExpressionMatch match = it.next();
                const QQmlSA::Element target = resolveIdToElement(match.captured(2), m_root);
                if (isInstance(target) && m_root.hasOwnProperty(match.captured(1)))
                    m_aliases.insert({target, match.captured(3)}, {m_root, match.captured(1)});
            }
        }
        return m_aliases.value(node, node);
    }

    void learnChild(const QQmlSA::Element &parent, const QQmlSA::Element &child)
    {
        learn(child);
        if (m_item.isNull() || !child.inherits(m_item) || !parent.inherits(m_item))
            return;
        for (const Axis &axis : axes()) {
            addEdge({parent, QStringLiteral("childrenRect")}, {child, axis.position}, Why::ChildrenRect);
            addEdge({parent, QStringLiteral("childrenRect")}, {child, axis.size}, Why::ChildrenRect);
        }
        if (inheritsAny(parent, m_positioners)) {
            for (const Axis &axis : axes())
                addEdge({parent, axis.implicit}, {child, axis.size}, Why::Children);
            // A Row places each child after the ones before it in the source, a Column below them.
            const bool row = !m_row.isNull() && parent.inherits(m_row);
            const bool column = !m_column.isNull() && parent.inherits(m_column);
            if (row || column) {
                const Axis &axis = axes()[row ? 0 : 1];
                const quint32 offset = child.sourceLocation().offset();
                QList<QQmlSA::Element> &siblings = m_positioned[parent];
                for (const QQmlSA::Element &sibling : std::as_const(siblings)) {
                    if (sibling.sourceLocation().offset() < offset)
                        addEdge({child, axis.position}, {sibling, axis.size}, Why::Places);
                    else
                        addEdge({sibling, axis.position}, {child, axis.size}, Why::Places);
                }
                siblings.append(child);
                return;
            }
            // A Grid or a Flow places each child by all their sizes, and a Flow by its width too.
            const bool flow = !m_flow.isNull() && parent.inherits(m_flow);
            for (const Axis &axis : axes()) {
                addEdge({child, axis.position}, {parent, axis.implicit}, Why::Places);
                if (flow)
                    addEdge({child, axis.position}, {parent, QStringLiteral("width")}, Why::Places);
            }
            return;
        }
        if (!inheritsAny(parent, m_layouts))
            return;
        const QString layout = QStringLiteral("Layout");
        for (const Axis &axis : axes()) {
            // A child's preferred size is its Layout.preferredWidth, or by default its implicit width.
            if (!bindsAttached(child, layout, axis.preferred))
                addEdge({parent, axis.implicit}, {child, axis.implicit}, Why::LayoutHints);
            for (const QString &hint : {axis.preferred, axis.minimum, axis.maximum})
                addEdge({parent, axis.implicit}, {child, layout + QLatin1Char('.') + hint}, Why::LayoutHints);
            addEdge({child, axis.size}, {parent, axis.size}, Why::LayoutSizes);
            addEdge({child, axis.position}, {parent, axis.size}, Why::LayoutPlaces);
            // Across a row or a column, and in a stack, the siblings don't matter: a child that
            // fills has the layout's size, and any other its own preferred size, within it. A
            // layout in a layout fills unless told not to, and a stack's children always do.
            const bool across = is(parent, m_layouts[axis.vertical ? 0 : 1]);
            const bool stack = is(parent, m_layouts[3]);
            if (!across && !stack) {
                addEdge({child, axis.size}, {parent, axis.implicit}, Why::LayoutSizes);
                addEdge({child, axis.position}, {parent, axis.implicit}, Why::LayoutPlaces);
                continue;
            }
            addEdge({child, axis.position}, {child, axis.size}, Why::LayoutPlaces);
            const QString preferred = layout + QLatin1Char('.') + axis.preferred;
            const QString fill = axis.vertical ? QStringLiteral("fillHeight") : QStringLiteral("fillWidth");
            if (!stack && !bindsAttached(child, layout, fill) && !inheritsAny(child, m_layouts)) {
                const bool prefers = bindsAttached(child, layout, axis.preferred);
                addEdge({child, axis.size}, {child, prefers ? preferred : axis.implicit}, Why::LayoutSizes);
            }
            for (const QString &hint : {axis.minimum, axis.maximum})
                addEdge({child, axis.size}, {child, layout + QLatin1Char('.') + hint}, Why::LayoutSizes);
        }
    }

    // Adds the edge from `from`, which follows `to`, and reports the loop that it closes.
    void addEdge(const Node &follower, const Node &followed, Why why,
                 QQmlSA::SourceLocation location = QQmlSA::SourceLocation(), const QString &note = QString())
    {
        const Node from = canonical(follower);
        const Node to = canonical(followed);
        QList<Edge> &edges = m_follows[from];
        for (const Edge &edge : std::as_const(edges)) {
            if (edge.to == to)
                return;
        }
        const Edge added{to, why, location, note};
        edges.append(added);
        QList<Edge> path{added};
        QSet<Node> seen;
        if (pathTo(to, from, path, seen))
            report(from, path);
    }

    // Appends to `path` the edges that lead from `node` to `goal`, if any do.
    bool pathTo(const Node &node, const Node &goal, QList<Edge> &path, QSet<Node> &seen) const
    {
        if (node == goal)
            return true;
        if (seen.contains(node))
            return false;
        seen.insert(node);
        for (const Edge &edge : m_follows.value(node)) {
            path.append(edge);
            if (pathTo(edge.to, goal, path, seen))
                return true;
            path.removeLast();
        }
        return false;
    }

    QString name(const Node &node)
    {
        QString object = resolveElementToId(node.element, m_root);
        if (object.isEmpty()) // an id inside a delegate
            object = resolveElementToId(node.element, node.element);
        if (object.isEmpty()) {
            object = QStringLiteral("%1@%2").arg(node.element.baseTypeName())
                                             .arg(node.element.sourceLocation().startLine());
        }
        return object + QLatin1Char('.') + node.property;
    }

    // Reports the loop that leaves `start` by the edges of `cycle`, from the node whose name sorts
    // first and at the first binding in it, so that the report doesn't depend on qmllint's order.
    void report(const Node &start, const QList<Edge> &cycle)
    {
        struct Step {
            QString name;
            QString reason; // of the edge that reaches this node
        };
        const auto reasonOf = [](const Edge &edge) {
            if (!edge.note.isEmpty())
                return edge.note;
            const char *text = reason(edge.why);
            return text ? QString::fromLatin1(text) : QString();
        };
        QList<Step> steps{{name(start), reasonOf(cycle.last())}};
        QQmlSA::SourceLocation location;
        for (qsizetype i = 0; i < cycle.size(); ++i) {
            if (i + 1 < cycle.size())
                steps.append({name(cycle[i].to), reasonOf(cycle[i])});
            const QQmlSA::SourceLocation at = cycle[i].location;
            if (at.isValid() && (!location.isValid() || at.offset() < location.offset()))
                location = at;
        }
        // Functions that call each other alone are recursion: a loop needs a property.
        const bool hasProperty = !m_functions.contains(start)
                                 || std::any_of(cycle.begin(), cycle.end(), [&](const Edge &edge) {
                                        return !m_functions.contains(edge.to);
                                    });
        // A loop inside another file's component is reported there.
        const bool inside = std::all_of(cycle.begin(), cycle.end(), [](const Edge &edge) {
            return edge.why == Why::Component;
        });
        if (!hasProperty || inside)
            return;
        QStringList names;
        for (const Step &step : std::as_const(steps))
            names.append(step.name);
        const QStringList sorted = [&] { QStringList copy = names; copy.sort(); return copy; }();
        const QString key = sorted.join(QLatin1Char(' '));
        if (m_reported.contains(key))
            return;
        m_reported.insert(key);

        const qsizetype first = names.indexOf(sorted.first());
        std::rotate(steps.begin(), steps.begin() + first, steps.end());
        steps.append(steps.first());
        QString text = steps.first().name;
        for (qsizetype i = 1; i < steps.size(); ++i) {
            text += QStringLiteral(" -> ") + steps[i].name;
            if (!steps[i].reason.isEmpty())
                text += QStringLiteral(" (%1)").arg(steps[i].reason);
        }
        if (!location.isValid())
            location = start.element.sourceLocation();
        emitWarning(QStringLiteral("Binding loop: %1").arg(text), bindingLoop, location);
    }

    QQmlSA::Element m_root;
    QString m_file;
    QQmlSA::Element m_item;
    QQmlSA::Element m_text;
    QQmlSA::Element m_row;
    QQmlSA::Element m_column;
    QQmlSA::Element m_flow;
    QList<QQmlSA::Element> m_positioners;
    QHash<QQmlSA::Element, QList<QQmlSA::Element>> m_positioned; // a Row's or Column's children
    QList<QQmlSA::Element> m_layouts;
    QQmlSA::Element m_repeater;
    QQmlSA::Element m_listView;
    QQmlSA::Element m_loader;
    QQmlSA::Element m_component;
    QHash<QQmlSA::Element, QList<QQmlSA::Element>> m_users; // of each Component
    QHash<QQmlSA::Element, QQmlSA::Element> m_contents;     // of each Component
    QString m_summaries; // the folder of the components' summaries
    QHash<Node, Node> m_aliases;
    bool m_aliasesRead = false;
    std::pair<quint32, QQmlSA::Element> m_reached{0, {}}; // an object, and where its member is read
    QHash<Node, QList<Edge>> m_follows;
    QSet<QQmlSA::Element> m_learnt;
    QSet<Node> m_functions;
    QList<Read> m_pending;
    QList<Span> m_spans;
    QSet<QString> m_reported;
};

// Checks that Tab reaches each thing that takes input, and gets out of it again. The rules are what
// Qt does, which verify/tests/qt_test.py checks by pressing Tab:
//
//   - a control takes Tab unless its focusPolicy or activeFocusOnTab says no; a TextInput, a TextEdit
//     and any other item only with activeFocusOnTab;
//   - a TextArea or a TextEdit keeps Tab for its text, unless Keys handles it, or KeyNavigation.tab
//     does with the priority BeforeItem;
//   - KeyNavigation.tab goes where it says, so a ring of them shuts out everything else.
class Focus final : public QQmlSA::ElementPass {
public:
    explicit Focus(QQmlSA::PassManager *manager, const QQmlSA::Element &root)
        : ElementPass(manager), m_file(root.filePath())
    {
        m_item = resolveType("QtQuick", "Item");
        m_mouseArea = resolveType("QtQuick", "MouseArea");
        m_tapHandler = resolveType("QtQuick", "TapHandler");
        m_textInput = resolveType("QtQuick", "TextInput");
        m_textEdit = resolveType("QtQuick", "TextEdit");
        m_textField = resolveType("QtQuick.Templates", "TextField");
        m_textArea = resolveType("QtQuick.Templates", "TextArea");
        for (const char *name : {"AbstractButton", "ComboBox", "Dial", "RangeSlider", "Slider", "SpinBox", "Tumbler"})
            m_controls.append(resolveType("QtQuick.Templates", name));
    }

    bool shouldRun(const QQmlSA::Element &element) override
    {
        return !element.isNull() && element.filePath() == m_file
               && element.scopeType() == QQmlSA::ScopeType::QMLScope;
    }

    void run(const QQmlSA::Element &element) override
    {
        const QString what = element.baseTypeName();
        const bool pointer = (is(element, m_mouseArea) && handles(element, {"onClicked", "onPressed", "onDoubleClicked"}))
                             || (is(element, m_tapHandler) && handles(element, {"onTapped", "onDoubleTapped"}));
        if (pointer) {
            bool reached = false;
            for (QQmlSA::Element at = element; !at.isNull() && !reached; at = at.parentScope())
                reached = takesTab(at);
            if (!reached)
                emitWarning(QStringLiteral("Only a pointer can use this %1: Tab reaches neither it nor what it is in")
                                    .arg(what), unreachable, element.sourceLocation());
            return;
        }
        if (is(element, m_item) && takesInput(element) && !takesTab(element)) {
            // A component that says no to Tab is reported in its own file.
            const bool own = element.hasOwnPropertyBindings(QStringLiteral("focusPolicy"))
                             || element.hasOwnPropertyBindings(QStringLiteral("activeFocusOnTab"))
                             || !element.baseType().isComposite() || !ownFile(element.baseType());
            if (own)
                emitWarning(QStringLiteral("Tab doesn't reach this %1").arg(what), unreachable, element.sourceLocation());
            return;
        }
        if (!takesTab(element))
            return;
        m_takers.insert(element);
        const QQmlSA::Element navigation = attached(element, QStringLiteral("KeyNavigation"));
        const bool navigates = !navigation.isNull() && navigation.hasOwnPropertyBindings(QStringLiteral("tab"));
        const bool text = (is(element, m_textArea) || is(element, m_textEdit))
                          && !element.hasPropertyBindings(QStringLiteral("readOnly"));
        if (text && !handlesTab(element)
            && !(navigates && source(navigation, QStringLiteral("priority")).contains(QLatin1String("BeforeItem")))) {
            if (!element.baseType().isComposite() || !ownFile(element.baseType()))
                emitWarning(QStringLiteral("Tab can't leave this %1, which types it: set KeyNavigation.tab, with "
                                           "KeyNavigation.priority: KeyNavigation.BeforeItem").arg(what),
                            focusTrap, element.sourceLocation());
        } else if (navigates) {
            const QQmlSA::Element next = resolveIdToElement(source(navigation, QStringLiteral("tab")).trimmed(), element);
            if (!next.isNull())
                m_next.insert(element, next);
        }
        reportRings();
    }

private:
    static bool is(const QQmlSA::Element &element, const QQmlSA::Element &type)
    {
        return !type.isNull() && !element.isNull() && element.inherits(type);
    }

    // Whether a component's file is one of the program's, and not Qt's, whose controls are QML too.
    static bool ownFile(const QQmlSA::Element &type)
    {
        return !type.filePath().contains(QLatin1String("/QtQuick/"));
    }

    static bool handles(const QQmlSA::Element &element, std::initializer_list<const char *> handlers)
    {
        return std::any_of(handlers.begin(), handlers.end(), [&](const char *handler) {
            return element.hasOwnPropertyBindings(QString::fromLatin1(handler));
        });
    }

    bool isControl(const QQmlSA::Element &element) const
    {
        return is(element, m_textField) || is(element, m_textArea)
               || std::any_of(m_controls.begin(), m_controls.end(), [&](const QQmlSA::Element &type) {
                      return is(element, type);
                  });
    }

    bool takesInput(const QQmlSA::Element &element) const
    {
        return isControl(element) || is(element, m_textInput)
               || (is(element, m_textEdit) && !element.hasPropertyBindings(QStringLiteral("readOnly")));
    }

    bool takesTab(const QQmlSA::Element &element)
    {
        if (!is(element, m_item))
            return false;
        const QString onTab = source(element, QStringLiteral("activeFocusOnTab")).trimmed();
        if (!onTab.isEmpty())
            return onTab != QLatin1String("false");
        if (!isControl(element))
            return false;
        const QString policy = source(element, QStringLiteral("focusPolicy"));
        return policy.isEmpty()
               || !(policy.contains(QLatin1String("NoFocus")) || policy.contains(QLatin1String("ClickFocus")));
    }

    static QQmlSA::Element attached(const QQmlSA::Element &element, const QString &name)
    {
        const QList<QQmlSA::Binding> bindings = element.propertyBindings(name);
        for (const QQmlSA::Binding &binding : bindings) {
            if (binding.bindingType() == QQmlSA::BindingType::AttachedProperty)
                return binding.attachedType();
        }
        return QQmlSA::Element();
    }

    static bool handlesTab(const QQmlSA::Element &element)
    {
        const QQmlSA::Element keys = attached(element, QStringLiteral("Keys"));
        return !keys.isNull() && handles(keys, {"onTabPressed", "onPressed"});
    }

    // The source of what the object, or else its component, binds the property to: the API gives
    // the value of neither an enum nor an id.
    QString source(const QQmlSA::Element &element, const QString &property)
    {
        for (QQmlSA::Element at = element; !at.isNull(); at = at.baseType()) {
            const QQmlSA::Binding::Bindings bindings = at.ownPropertyBindings(property);
            for (auto it = bindings.begin(); it != bindings.end(); ++it) {
                const QQmlSA::SourceLocation location = it.value().sourceLocation();
                QString &text = m_sources[at.filePath()];
                if (text.isNull()) {
                    QFile file(at.filePath());
                    text = file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QStringLiteral(" ");
                }
                return text.mid(location.offset(), location.length());
            }
        }
        return QString();
    }

    // Reports each ring of KeyNavigation.tab that leaves out something else that takes Tab. The
    // elements come one by one, so this looks again after each.
    void reportRings()
    {
        for (auto it = m_next.cbegin(); it != m_next.cend(); ++it) {
            QList<QQmlSA::Element> ring;
            QQmlSA::Element at = it.key();
            while (!at.isNull() && !ring.contains(at)) {
                ring.append(at);
                at = m_next.value(at);
            }
            if (at != it.key() || m_takers.size() <= ring.size())
                continue;
            const auto first = std::min_element(ring.begin(), ring.end(), [](const auto &a, const auto &b) {
                return a.sourceLocation().offset() < b.sourceLocation().offset();
            });
            if (m_rings.contains(*first))
                continue;
            m_rings.insert(*first);
            std::rotate(ring.begin(), first, ring.end());
            QStringList names;
            for (const QQmlSA::Element &element : std::as_const(ring))
                names.append(resolveElementToId(element, element));
            names.append(names.first());
            emitWarning(QStringLiteral("KeyNavigation.tab goes round %1, so Tab never gets to anything else")
                                .arg(names.join(QStringLiteral(" -> "))),
                        focusTrap, ring.first().sourceLocation());
        }
    }

    QString m_file;
    QQmlSA::Element m_item, m_mouseArea, m_tapHandler, m_textInput, m_textEdit, m_textField, m_textArea;
    QList<QQmlSA::Element> m_controls;
    QHash<QString, QString> m_sources; // of each file read
    QSet<QQmlSA::Element> m_takers;    // what takes Tab
    QHash<QQmlSA::Element, QQmlSA::Element> m_next; // by KeyNavigation.tab
    QSet<QQmlSA::Element> m_rings;     // reported, by their first element
};

} // namespace

#ifdef Q_MOC_RUN
// moc runs without Qt's headers, so it learns the interface from this line of qqmlsa.h.
Q_DECLARE_INTERFACE(QQmlSA::LintPlugin, "org.qt-project.Qt.Qml.SA.LintPlugin/1.0")
#endif

class VerifyPlugin final : public QObject, public QQmlSA::LintPlugin {
    Q_OBJECT
    // The IID is QmlLintPluginInterface_iid, spelt out for moc.
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.Qml.SA.LintPlugin/1.0" FILE "verify.json")
    Q_INTERFACES(QQmlSA::LintPlugin)

public:
    void registerPasses(QQmlSA::PassManager *manager, const QQmlSA::Element &root) override
    {
        // Every object derives from QtObject, so the pass hears of every binding and read.
        manager->registerPropertyPass(std::make_shared<Loops>(manager, root), "QtQml", "QtObject");
        manager->registerElementPass(std::make_unique<Focus>(manager, root));
    }
};

#include "verify/plugin/verify_moc.h"
