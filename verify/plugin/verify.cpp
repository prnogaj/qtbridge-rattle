// A qmllint plugin that checks what a QML file's properties depend on, before anything runs.
//
// Plugin.Verify.binding-loop: properties that depend on each other in a loop. Qt reports a binding
// loop only when one runs; this finds the loop in the source, including the parts that Qt Quick
// adds itself. Each property of an object of the file is a node, and an edge says that one
// property's value follows another's:
//
//   - a binding follows each property that its expression reads;
//   - an item whose width isn't set follows its implicit width, and so for height;
//   - a Text's implicit and content sizes follow its text and font, and with a wrap mode, its width;
//   - a Row, Column, Grid or Flow's implicit size follows its children's sizes;
//   - anchors.fill makes an item's size follow its target's;
//   - a group property, as `font`, follows each of its parts that is bound, as `font.pixelSize`.
//
// qmllint reports bindings and reads in its own order, so each edge is checked as it is added:
// the edge that closes a loop finds the rest of it already there. The loop is reported at a
// binding in it. Calls of JS functions, layouts (QtQuick.Layouts) and delegates aren't followed
// yet, so a loop through them goes unreported; a loop that only a condition keeps from running
// is reported, as the source allows it: `// qmllint disable Plugin.Verify.binding-loop` on the
// reported line silences it.

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QObject>
#include <QtCore/QSet>
#include <QtCore/QStringList>
#include <QtCore/QtPlugin>
#include <QtQmlCompiler/qqmlsa.h>

#include <algorithm>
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
enum class Why { Binding, Group, ImplicitSize, TextContent, Wrap, Children, Anchors };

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
    case Why::Anchors:
        return "anchors.fill";
    }
    return nullptr;
}

struct Edge {
    Node to;
    Why why;
    QQmlSA::SourceLocation location; // of the binding, when one made the edge
};

// A read of a property, at its place in the source.
struct Read {
    quint32 offset;
    Node node;
};

// A binding's expression, once its edges have been added.
struct Span {
    quint32 offset;
    quint32 end;
    Node target;
    QQmlSA::SourceLocation location;
};

class Loops final : public QQmlSA::PropertyPass {
public:
    Loops(QQmlSA::PassManager *manager, const QQmlSA::Element &root)
        : PropertyPass(manager), m_root(root), m_file(root.filePath())
    {
        m_item = resolveType("QtQuick", "Item");
        m_text = resolveType("QtQuick", "Text");
        for (const char *name : {"Row", "Column", "Grid", "Flow"})
            m_positioners.append(resolveType("QtQuick", name));
        for (const char *name : {"RowLayout", "ColumnLayout", "GridLayout", "StackLayout"})
            m_layouts.append(resolveType("QtQuick.Layouts", name));
    }

    void onRead(const QQmlSA::Element &element, const QString &property, const QQmlSA::Element &,
                QQmlSA::SourceLocation location) override
    {
        if (!isInstance(element))
            return;
        learn(element);
        const Read read{location.offset(), Node{element, property}};
        // A read that comes after its binding was handled joins it at once.
        for (const Span &span : std::as_const(m_spans)) {
            if (read.offset >= span.offset && read.offset < span.end) {
                follow(span, read);
                return;
            }
        }
        m_pending.append(read);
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
        QList<Read> reads;
        for (qsizetype i = m_pending.size() - 1; i >= 0; --i) {
            if (m_pending[i].offset >= span.offset && m_pending[i].offset < span.end)
                reads.append(m_pending.takeAt(i));
        }
        std::reverse(reads.begin(), reads.end());

        if (property == QLatin1String("anchors.fill")) {
            for (const Read &read : std::as_const(reads)) {
                const QQmlSA::Element target = navigation(read);
                if (target.isNull())
                    continue;
                addEdge({element, QStringLiteral("width")}, {target, QStringLiteral("width")}, Why::Anchors, location);
                addEdge({element, QStringLiteral("height")}, {target, QStringLiteral("height")}, Why::Anchors, location);
            }
            return;
        }

        const qsizetype dot = property.indexOf(QLatin1Char('.'));
        if (dot > 0)
            addEdge({element, property.left(dot)}, span.target, Why::Group, location);
        m_spans.append(span);
        for (const Read &read : std::as_const(reads))
            follow(span, read);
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

    // The object that a read reaches, if it reads `parent` or an id rather than a value.
    QQmlSA::Element navigation(const Read &read)
    {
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
        if (m_item.isNull() || !element.inherits(m_item))
            return;
        const QQmlSA::Element parent = element.parentScope();
        const bool sizedByLayout = !parent.isNull() && inheritsAny(parent, m_layouts);
        // The file's root is sized by whoever uses the file.
        if (element != m_root && !sizedByLayout && !element.hasOwnPropertyBindings(QStringLiteral("anchors"))) {
            if (!element.hasOwnPropertyBindings(QStringLiteral("width")))
                addEdge({element, QStringLiteral("width")}, {element, QStringLiteral("implicitWidth")}, Why::ImplicitSize);
            if (!element.hasOwnPropertyBindings(QStringLiteral("height")))
                addEdge({element, QStringLiteral("height")}, {element, QStringLiteral("implicitHeight")}, Why::ImplicitSize);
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
        if (!inheritsAny(parent, m_positioners))
            return;
        addEdge({parent, QStringLiteral("implicitWidth")}, {child, QStringLiteral("width")}, Why::Children);
        addEdge({parent, QStringLiteral("implicitHeight")}, {child, QStringLiteral("height")}, Why::Children);
    }

    // Adds the edge from `from`, which follows `to`, and reports the loop that it closes.
    void addEdge(const Node &from, const Node &to, Why why, QQmlSA::SourceLocation location = QQmlSA::SourceLocation())
    {
        QList<Edge> &edges = m_follows[from];
        for (const Edge &edge : std::as_const(edges)) {
            if (edge.to == to)
                return;
        }
        const Edge added{to, why, location};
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
            Why why; // of the edge that reaches this node
        };
        QList<Step> steps{{name(start), cycle.last().why}};
        QQmlSA::SourceLocation location;
        for (qsizetype i = 0; i < cycle.size(); ++i) {
            if (i + 1 < cycle.size())
                steps.append({name(cycle[i].to), cycle[i].why});
            const QQmlSA::SourceLocation at = cycle[i].location;
            if (at.isValid() && (!location.isValid() || at.offset() < location.offset()))
                location = at;
        }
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
            if (const char *why = reason(steps[i].why))
                text += QStringLiteral(" (%1)").arg(QLatin1String(why));
        }
        if (!location.isValid())
            location = start.element.sourceLocation();
        emitWarning(QStringLiteral("Binding loop: %1").arg(text), bindingLoop, location);
    }

    QQmlSA::Element m_root;
    QString m_file;
    QQmlSA::Element m_item;
    QQmlSA::Element m_text;
    QList<QQmlSA::Element> m_positioners;
    QList<QQmlSA::Element> m_layouts;
    QHash<Node, QList<Edge>> m_follows;
    QSet<QQmlSA::Element> m_learnt;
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
