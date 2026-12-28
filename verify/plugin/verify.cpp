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
//   - a layout places and sizes its children from its own size and from all their hints, which
//     its implicit size follows, so a child's x and width follow the layout's width and implicit
//     width;
//   - anchors place an item where its targets' lines are, and size it when they set both its
//     edges (fill, or two of left, right and horizontalCenter): its x follows a sibling target's x,
//     and its width when the line is right or horizontalCenter, and the parent's width likewise;
//     anchored by its right or centre alone, its x follows its own width; its margins count too;
//   - an item whose width isn't set, by a binding, its anchors or a layout, follows its implicit
//     width, and so for height;
//   - childrenRect follows each child's x, y, width and height;
//   - a group property, as `font`, follows each of its parts that is bound, as `font.pixelSize`.
//
// qmllint reports bindings, reads and calls in its own order, so each edge is checked as it is
// added: the edge that closes a loop finds the rest of it already there. The loop is reported at a
// binding in it; a loop of functions alone is recursion, not a binding loop. Delegates and other
// files' components aren't followed yet, so a loop through them goes unreported; a loop that only
// a condition keeps from running is reported, as the source allows it:
// `// qmllint disable Plugin.Verify.binding-loop` on the reported line silences it.

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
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
    Anchors // the edge names its anchor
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
    }

    void onRead(const QQmlSA::Element &element, const QString &property,
                const QQmlSA::Element &readScope, QQmlSA::SourceLocation location) override
    {
        if (!isInstance(element))
            return;
        learn(element);
        if (isInstance(readScope))
            learn(readScope);
        route({location.offset(), Node{element, property}});
    }

    // A call of a function of the file is a read of it, as the function follows what it reads.
    void onCall(const QQmlSA::Element &element, const QString &method,
                const QQmlSA::Element &readScope, QQmlSA::SourceLocation location) override
    {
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
            if (property == element.defaultPropertyName() && isInstance(child))
                learnChild(element, child);
            return;
        }
        if (binding.bindingType() != QQmlSA::BindingType::Script
            || binding.scriptKind() != QQmlSA::ScriptBindingKind::PropertyBinding)
            return;

        const QQmlSA::SourceLocation location = binding.sourceLocation();
        const Span span{location.offset(), location.offset() + location.length(),
                        Node{element, property}, location};
        const QList<Read> reads = takePending(span);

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
        const QQmlSA::Binding::Bindings bindings = element.ownPropertyBindings(attached);
        for (auto it = bindings.begin(); it != bindings.end(); ++it) {
            if (it.value().bindingType() == QQmlSA::BindingType::AttachedProperty
                && it.value().attachedType().hasOwnPropertyBindings(property))
                return true;
        }
        return false;
    }

    // The anchor lines that the object binds, as left and fill.
    static QSet<QString> anchorLines(const QQmlSA::Element &element)
    {
        QSet<QString> lines;
        const QQmlSA::Binding::Bindings bindings = element.ownPropertyBindings(QStringLiteral("anchors"));
        for (auto it = bindings.begin(); it != bindings.end(); ++it) {
            if (it.value().bindingType() != QQmlSA::BindingType::GroupProperty)
                continue;
            const QQmlSA::Element group = it.value().groupType();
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
        const QQmlSA::Element parent = element.parentScope();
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
            return read.node.element.parentScope();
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
        if (m_item.isNull() || !element.inherits(m_item))
            return;
        const QQmlSA::Element parent = element.parentScope();
        const bool sizedByLayout = !parent.isNull() && inheritsAny(parent, m_layouts);
        const QSet<QString> lines = anchorLines(element);
        const QString anchors = QStringLiteral("anchors");
        const QString margins = QStringLiteral("anchor margins");
        for (const Axis &axis : axes()) {
            // The file's root is sized by whoever uses the file.
            if (element != m_root && !sizedByLayout && !sizedByAnchors(lines, axis)
                && !element.hasOwnPropertyBindings(axis.size))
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
            const bool wraps = element.hasOwnPropertyBindings(QStringLiteral("wrapMode"));
            for (const QString &size : sizes) {
                addEdge({element, size}, {element, QStringLiteral("text")}, Why::TextContent);
                addEdge({element, size}, {element, QStringLiteral("font")}, Why::TextContent);
                if (wraps && size != QLatin1String("implicitWidth") && size != QLatin1String("contentWidth")
                    && size != QLatin1String("paintedWidth"))
                    addEdge({element, size}, {element, QStringLiteral("width")}, Why::Wrap);
            }
        }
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
            addEdge({child, axis.size}, {parent, axis.implicit}, Why::LayoutSizes);
            addEdge({child, axis.position}, {parent, axis.size}, Why::LayoutPlaces);
            addEdge({child, axis.position}, {parent, axis.implicit}, Why::LayoutPlaces);
        }
    }

    // Adds the edge from `from`, which follows `to`, and reports the loop that it closes.
    void addEdge(const Node &from, const Node &to, Why why,
                 QQmlSA::SourceLocation location = QQmlSA::SourceLocation(), const QString &note = QString())
    {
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
        if (!hasProperty)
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
    QHash<Node, QList<Edge>> m_follows;
    QSet<QQmlSA::Element> m_learnt;
    QSet<Node> m_functions;
    QList<Read> m_pending;
    QList<Span> m_spans;
    QSet<QString> m_reported;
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
    }
};

#include "verify/plugin/verify_moc.h"
