// Reads a window's layout out of a running program, for verify/layout/check.py to prove things of.
//
//     import VerifyLayout
//     LayoutDump {}
//
// It loads $VERIFY_SOURCE, a window of the program, and writes $VERIFY_OUT, JSON with:
//
//   - each item: its type, its place in the source, its parent, and what gives it its geometry: its
//     anchors, its Layout hints, what a positioner or a layout does with it, and the binding of each
//     size and position, as a tree of arithmetic;
//   - the sizes that the window can have, `from` and `to`;
//   - for each size of $VERIFY_SIZES ("1100x820 1400x900"), or else for the corners and the middle of
//     that range, the geometry that Qt gives each item.
//
// $VERIFY_STATES is a file whose root is a LayoutStates, where each function without parameters is a
// state of the window: `states` lists them. With $VERIFY_STATE set to one, the window is put into it
// first.
//
// A binding's leaves are other items' geometry, or values. A part of a binding that has no geometry
// in it, or that this can't read as arithmetic, is a value: Qt evaluates it at each size, and the
// checker takes it for a constant only if it never changes.
//
// A LayoutCase is a counterexample that check.py found and kept: a window, a state and a size. With
// $VERIFY_OUT it writes that one size's layout. Without, it shows the window so, with the items that
// $VERIFY_MARKS numbers ("12 15") outlined.
//
// It uses Qt's private headers, so it is built for the Qt that it runs with.

#include <QtCore/QCoreApplication>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtQml/QQmlComponent>
#include <QtQml/QQmlContext>
#include <QtQml/QQmlEngine>
#include <QtQml/QQmlExpression>
#include <QtQml/QQmlExtensionPlugin>
#include <QtQml/QQmlProperty>
#include <QtQuick/QQuickItem>
#include <QtQuick/QQuickWindow>

#include <QtQml/private/qqmlbinding_p.h>
#include <QtQml/private/qqmldata_p.h>
#include <QtQml/private/qqmljsast_p.h>
#include <QtQml/private/qqmljsengine_p.h>
#include <QtQml/private/qqmljslexer_p.h>
#include <QtQml/private/qqmljsparser_p.h>
#include <QtQml/private/qqmlproperty_p.h>
#include <QtQml/private/qqmlpropertybinding_p.h>
#include <QtQuick/private/qquickanchors_p.h>
#include <QtQuick/private/qquickanchors_p_p.h>
#include <QtQuick/private/qquickitem_p.h>
#include <QtQuickLayouts/private/qquicklayout_p.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <tuple>
#include <vector>

using namespace QQmlJS;

namespace {

// More children than this, or a number of them that changes with the size, and none is read.
constexpr int kMostChildren = 200;

const char *const kGeometry[] = {"x", "y", "width", "height", "implicitWidth", "implicitHeight"};

bool isGeometry(const QObject *object, const QString &name)
{
    if (object->inherits("QQuickImage") && (name == QLatin1String("paintedWidth") || name == QLatin1String("paintedHeight")))
        return true;
    for (const char *known : kGeometry) {
        if (name == QLatin1String(known))
            return true;
    }
    return false;
}

// A parsed QML file, and each of its script bindings by line.
struct Source {
    Engine engine;
    QString text;
    struct Script {
        QString property; // the last name, as `width` of `anchors.width`
        int line;
        int column;
        AST::ExpressionNode *expression;
    };
    std::vector<Script> scripts;
};

class Scripts final : public AST::Visitor {
public:
    explicit Scripts(Source &source) : m_source(source) {}

    bool visit(AST::UiScriptBinding *binding) override
    {
        const auto *name = binding->qualifiedId;
        while (name->next)
            name = name->next;
        add(name->name.toString(), binding->statement);
        return true;
    }
    bool visit(AST::UiPublicMember *member) override
    {
        if (member->statement)
            add(member->name.toString(), member->statement);
        return true;
    }
    void throwRecursionDepthError() override {}

private:
    void add(const QString &property, AST::Statement *statement)
    {
        if (auto *simple = AST::cast<AST::ExpressionStatement *>(statement)) {
            const SourceLocation at = statement->firstSourceLocation();
            m_source.scripts.push_back({property, int(at.startLine), int(at.startColumn), simple->expression});
        }
    }
    Source &m_source;
};

class Dump {
public:
    explicit Dump(QQuickWindow *window) : m_window(window) {}

    QQuickItem *item(int index) const { return index >= 0 && index < int(m_items.size()) ? m_items[index].data() : nullptr; }

    // Only finds the items: enough for `sample`.
    void find() { add(m_window->contentItem(), -1); }

    bool sameItems(const Dump &other) const { return m_items == other.m_items; }

    void items()
    {
        find();
        // Bindings may name any item, so they are read once all have numbers.
        for (int i = 0; i < int(m_items.size()); ++i)
            m_described.append(describe(i));
    }

    // The geometry that Qt gives at the present size.
    QJsonObject sample()
    {
        QJsonArray geometry;
        for (int i = 0; i < int(m_items.size()); ++i) {
            QQuickItem *item = m_items[i];
            if (!item || item->window() != m_window) {
                geometry.append(QJsonValue());
                continue;
            }
            QJsonObject at{{"x", item->x()}, {"y", item->y()}, {"width", item->width()}, {"height", item->height()},
                           {"implicitWidth", item->implicitWidth()}, {"implicitHeight", item->implicitHeight()},
                           {"visible", item->isVisible()}, {"opacity", item->opacity()}, {"children", int(item->childItems().size())}};
            if (qobject_cast<QQuickLayout *>(item->parentItem()))
                at["hints"] = hints(item);
            if (item->inherits("QQuickImage")) {
                at["paintedWidth"] = item->property("paintedWidth").toDouble();
                at["paintedHeight"] = item->property("paintedHeight").toDouble();
            }
            geometry.append(at);
        }
        QJsonArray values;
        for (const auto &value : m_values)
            values.append(evaluate(*value));
        return {{"width", m_window->width()}, {"height", m_window->height()}, {"items", geometry}, {"values", values}};
    }

    // A window with no minimum size is taken from the size it opens with, and one with no maximum
    // up to a 4K screen's.
    static std::pair<QSize, QSize> range(const QQuickWindow *window)
    {
        const QSize least(window->minimumWidth() > 0 ? window->minimumWidth() : window->width(),
                          window->minimumHeight() > 0 ? window->minimumHeight() : window->height());
        return {least, window->maximumSize().boundedTo(QSize(3840, 2160)).expandedTo(least)};
    }

    QJsonObject result(const QJsonArray &samples, const std::pair<QSize, QSize> &range) const
    {
        QJsonArray texts;
        for (const auto &value : m_values)
            texts.append(value->expression());
        return {{"items", m_described}, {"values", texts}, {"samples", samples},
                {"minimumWidth", m_window->minimumWidth()}, {"minimumHeight", m_window->minimumHeight()},
                {"from", QJsonArray{range.first.width(), range.first.height()}},
                {"to", QJsonArray{range.second.width(), range.second.height()}}};
    }

private:
    void add(QQuickItem *item, int parent)
    {
        const int index = int(m_items.size());
        m_items.push_back(item);
        m_parents.push_back(parent);
        m_index.insert(item, index);
        const auto children = item->childItems();
        // What is in a Flickable scrolls, so its place there isn't the window's.
        if (item->inherits("QQuickFlickable"))
            return;
        if (children.size() > kMostChildren) {
            // One cell of a grid stands for all: the checker compares what it makes of it with Qt.
            if (item->inherits("QQuickGrid"))
                add(children.first(), index);
            return;
        }
        for (QQuickItem *child : children)
            add(child, index);
    }

    static QJsonValue evaluate(QQmlExpression &expression)
    {
        bool undefined = false;
        const QVariant value = expression.evaluate(&undefined);
        if (undefined || expression.hasError() || value.metaType() == QMetaType::fromType<QObject *>())
            return QJsonValue();
        if (value.typeId() == QMetaType::Bool)
            return value.toBool();
        if (value.typeId() == QMetaType::QString)
            return value.toString();
        bool isNumber = false;
        const double number = value.toDouble(&isNumber);
        return isNumber && std::isfinite(number) ? QJsonValue(number) : QJsonValue();
    }

    QJsonObject hints(QQuickItem *item) const
    {
        QSizeF sizes[Qt::NSizeHints];
        QQuickLayoutAttached *info = nullptr;
        QQuickLayout::effectiveSizeHints_helper(item, sizes, &info, true);
        const auto grows = [&](Qt::Orientation orientation) {
            return bool(QQuickLayout::effectiveSizePolicy_helper(item, orientation, info) & QLayoutPolicy::GrowFlag);
        };
        const auto size = [&](Qt::SizeHint which) {
            return QJsonArray{sizes[which].width(), sizes[which].height()};
        };
        return {{"min", size(Qt::MinimumSize)}, {"preferred", size(Qt::PreferredSize)}, {"max", size(Qt::MaximumSize)},
                {"fill", QJsonArray{grows(Qt::Horizontal), grows(Qt::Vertical)}}};
    }

    QJsonObject describe(int index)
    {
        QQuickItem *item = m_items[index];
        const auto *extra = QQuickItemPrivate::get(item);
        QJsonObject out{{"parent", m_parents[index]}, {"type", typeName(item)}, {"kind", kind(item)},
                        {"clip", item->clip()},
                        {"widthSet", extra->widthValid()}, {"heightSet", extra->heightValid()},
                        {"read", int(item->childItems().size()) == childrenRead(index)}};
        if (QQmlContext *context = qmlContext(item)) {
            const QString id = context->nameForObject(item);
            if (!id.isEmpty())
                out["id"] = id;
        }
        const auto *data = QQmlData::get(item);
        if (data && data->outerContext && data->lineNumber) {
            out["file"] = data->outerContext->urlString();
            out["line"] = data->lineNumber;
            const QString allowed = allowance(data->outerContext->urlString(), data->lineNumber);
            if (!allowed.isEmpty())
                out["may"] = allowed;
        }
        QJsonObject bindings;
        for (const char *name : kGeometry) {
            const QJsonValue bound = binding(item, QLatin1String(name));
            if (!bound.isNull())
                bindings[QLatin1String(name)] = bound;
        }
        out["bindings"] = bindings;
        if (extra->_anchors)
            out["anchors"] = anchors(extra->_anchors);
        describeContent(item, out);
        if (qobject_cast<QQuickLayout *>(item->parentItem()))
            describeAttached(item, out);
        return out;
    }

    // What a comment `// layout: may ...` lets an item do, on its first line or the one above.
    QString allowance(const QString &url, int line)
    {
        const QStringList lines = parsed(url)->text.split('\n');
        for (int number : {line, line - 1}) {
            const QString text = lines.value(number - 1);
            const qsizetype at = text.indexOf(QLatin1String("// layout: may "));
            // One at the end of a line above is about what is on that line.
            if (at >= 0 && (number == line || text.trimmed().startsWith(QLatin1String("//"))))
                return text.mid(at + 15).trimmed();
        }
        return {};
    }

    int childrenRead(int index) const
    {
        int count = 0;
        for (int i = index + 1; i < int(m_parents.size()); ++i)
            count += m_parents[i] == index;
        return count;
    }

    static QString typeName(const QQuickItem *item)
    {
        QString name = QString::fromLatin1(item->metaObject()->className());
        const qsizetype generated = name.indexOf(QLatin1String("_QML"));
        if (generated > 0)
            name.truncate(generated);
        if (name.startsWith(QLatin1String("QQuick")))
            name = name.mid(6);
        return name;
    }

    static QString kind(const QQuickItem *item)
    {
        static const std::pair<const char *, const char *> kinds[] = {
            {"QQuickRowLayout", "RowLayout"}, {"QQuickColumnLayout", "ColumnLayout"}, {"QQuickGridLayout", "GridLayout"},
            {"QQuickLayout", "Layout"},       {"QQuickRow", "Row"},                   {"QQuickColumn", "Column"},
            {"QQuickFlow", "Flow"},           {"QQuickGrid", "Grid"},
            {"QQuickBasePositioner", "Positioner"}, {"QQuickRepeater", "Repeater"},
            {"QQuickText", "Text"},           {"QQuickControl", "Control"},           {"QQuickFlickable", "Flickable"},
            {"QQuickMouseArea", "MouseArea"}, {"QQuickImageBase", "Image"},           {"QQuickRectangle", "Rectangle"},
            {"QQuickTextInput", "TextInput"}, {"QQuickTextEdit", "TextEdit"},         {"QQuickCanvasItem", "Canvas"},
            {"QQuickLoader", "Loader"}};
        for (const auto &[className, name] : kinds) {
            if (item->inherits(className))
                return QLatin1String(name);
        }
        return QStringLiteral("Item");
    }

    int indexOf(const QObject *object) const { return m_index.value(object, -1); }

    // What sets an item's own content and children apart.
    void describeContent(QQuickItem *item, QJsonObject &out)
    {
        QJsonObject varies;
        for (const char *name : {"spacing", "rowSpacing", "columnSpacing", "columns", "rows", "flow", "layoutDirection",
                                 "padding", "leftPadding", "topPadding", "rightPadding", "bottomPadding", "wrapMode",
                                 "elide", "fontSizeMode", "leftInset", "topInset", "rightInset", "bottomInset",
                                 "fillMode", "uniformCellWidths", "uniformCellHeights", "uniformCellSizes"}) {
            const QVariant value = item->property(name);
            bool isNumber = false;
            const double number = value.toDouble(&isNumber);
            if (isNumber && std::isfinite(number))
                out[QLatin1String(name)] = number;
            const QJsonValue bound = binding(item, QLatin1String(name));
            if (!bound.isNull() && !bound.toObject().contains("value"))
                varies[QLatin1String(name)] = bound;
        }
        out["varies"] = varies;
        int cells = 0;
        for (const QQuickItem *child : item->childItems())
            cells += child->isVisible() && !child->inherits("QQuickRepeater");
        out["cells"] = cells;
        // A TextField and a TextArea are no Controls to C++, but have a background as those do.
        if (item->inherits("QQuickControl") || item->inherits("QQuickTextField") || item->inherits("QQuickTextArea")) {
            out["contentItem"] = indexOf(item->property("contentItem").value<QQuickItem *>());
            out["background"] = indexOf(item->property("background").value<QQuickItem *>());
        }
        if (item->inherits("QQuickText")) {
            out["text"] = item->property("text").toString().left(40);
            if (item->property("wrapMode").toInt() != 0)
                out["heights"] = heights(item);
        }
    }

    // A wrapping Text's height at each width: [the width from which it is so, the height], narrowest first.
    static QJsonArray heights(QQuickItem *text)
    {
        // Anchors would put the width back, so they are off meanwhile. Setting a size ends its
        // binding, so that is put back after.
        const auto *extra = QQuickItemPrivate::get(text);
        if (extra->_anchors)
            extra->_anchors->classBegin();
        const bool widthSet = extra->widthValid(), heightSet = extra->heightValid();
        const double width0 = text->width(), height0 = text->height();
        const QQmlProperty widthOf(text, QStringLiteral("width")), heightOf(text, QStringLiteral("height"));
        const QUntypedPropertyBinding widthBound = widthOf.property().bindable(text).takeBinding();
        const QUntypedPropertyBinding heightBound = heightOf.property().bindable(text).takeBinding();
        text->resetHeight();
        const int widest = qMin(4000, int(std::ceil(text->implicitWidth())) + 1);
        QJsonArray steps;
        double last = -1;
        for (int width = 1; width <= widest; ++width) {
            text->setWidth(width);
            const double height = text->implicitHeight();
            if (height != last)
                steps.append(QJsonArray{width, height});
            last = height;
        }
        widthSet ? text->setWidth(width0) : text->resetWidth();
        heightSet ? text->setHeight(height0) : text->resetHeight();
        if (!widthBound.isNull())
            widthOf.property().bindable(text).setBinding(widthBound);
        if (!heightBound.isNull())
            heightOf.property().bindable(text).setBinding(heightBound);
        if (extra->_anchors)
            extra->_anchors->componentComplete();
        return steps;
    }

    void describeAttached(QQuickItem *item, QJsonObject &out)
    {
        QSizeF sizes[Qt::NSizeHints];
        QQuickLayoutAttached *info = nullptr;
        QQuickLayout::effectiveSizeHints_helper(item, sizes, &info, true);
        QJsonObject layout{{"ignored", static_cast<QQuickLayout *>(item->parentItem())->shouldIgnoreItem(item)}};
        if (info) {
            const QMarginsF margins = info->qMargins();
            layout["margins"] = QJsonArray{margins.left(), margins.top(), margins.right(), margins.bottom()};
            layout["alignment"] = int(info->alignment());
            QJsonArray set; // to a number, or by a binding
            const std::tuple<const char *, Qt::Orientation, Qt::SizeHint> limits[] = {
                {"minimumWidth", Qt::Horizontal, Qt::MinimumSize}, {"minimumHeight", Qt::Vertical, Qt::MinimumSize},
                {"maximumWidth", Qt::Horizontal, Qt::MaximumSize}, {"maximumHeight", Qt::Vertical, Qt::MaximumSize}};
            for (const auto &[name, orientation, which] : limits) {
                if (info->isExtentExplicitlySet(orientation, which))
                    set.append(QLatin1String(name));
            }
            layout["explicit"] = set;
            layout["placed"] = info->isRowSet() || info->isColumnSet() || info->rowSpan() > 1 || info->columnSpan() > 1;
            for (const char *name : {"minimumWidth", "minimumHeight", "preferredWidth", "preferredHeight",
                                     "maximumWidth", "maximumHeight"}) {
                const QJsonValue bound = binding(info, QLatin1String(name));
                if (!bound.isNull())
                    layout[QLatin1String(name)] = bound;
            }
            if (info->isPreferredWidthSet() && !layout.contains("preferredWidth"))
                layout["preferredWidth"] = QJsonObject{{"number", info->preferredWidth()}};
            if (info->isPreferredHeightSet() && !layout.contains("preferredHeight"))
                layout["preferredHeight"] = QJsonObject{{"number", info->preferredHeight()}};
        }
        out["layout"] = layout;
    }

    QJsonObject anchors(QQuickAnchors *anchors)
    {
        QJsonObject out;
        const auto line = [&](const char *name, const QQuickAnchorLine &to) {
            if (to.item)
                out[QLatin1String(name)] = QJsonArray{indexOf(to.item), lineName(to.anchorLine)};
        };
        line("left", anchors->left());
        line("right", anchors->right());
        line("horizontalCenter", anchors->horizontalCenter());
        line("top", anchors->top());
        line("bottom", anchors->bottom());
        line("verticalCenter", anchors->verticalCenter());
        line("baseline", anchors->baseline());
        if (anchors->fill())
            out["fill"] = indexOf(anchors->fill());
        if (anchors->centerIn())
            out["centerIn"] = indexOf(anchors->centerIn());
        for (const char *name : {"leftMargin", "rightMargin", "topMargin", "bottomMargin", "horizontalCenterOffset",
                                 "verticalCenterOffset"}) {
            QJsonValue value = binding(anchors, QLatin1String(name));
            if (value.isNull())
                value = QJsonObject{{"number", anchors->property(name).toDouble()}};
            out[QLatin1String(name)] = value;
        }
        const QJsonValue all = binding(anchors, QStringLiteral("margins"));
        if (!all.isNull())
            out["margins"] = all;
        return out;
    }

    static QString lineName(QQuickAnchors::Anchor line)
    {
        switch (line) {
        case QQuickAnchors::LeftAnchor: return QStringLiteral("left");
        case QQuickAnchors::RightAnchor: return QStringLiteral("right");
        case QQuickAnchors::HCenterAnchor: return QStringLiteral("horizontalCenter");
        case QQuickAnchors::TopAnchor: return QStringLiteral("top");
        case QQuickAnchors::BottomAnchor: return QStringLiteral("bottom");
        case QQuickAnchors::VCenterAnchor: return QStringLiteral("verticalCenter");
        default: return QStringLiteral("baseline");
        }
    }

    // ---- Bindings

    struct Scope {
        QObject *object;
        QQmlContext *context;
        QString text; // of the file
        int depth;
    };

    // Qt keeps the bindings of its bindable properties, such as `width`, apart from the others.
    static const QQmlJavaScriptExpression *expressionOf(const QQmlProperty &property)
    {
        if (!property.isValid())
            return nullptr;
        if (property.property().isBindable()) {
            const QUntypedPropertyBinding untyped = property.property().bindable(property.object()).binding();
            const auto *bound = QPropertyBindingPrivate::get(untyped);
            return bound && bound->isQmlBinding() ? static_cast<const QQmlPropertyBinding *>(bound)->jsExpression() : nullptr;
        }
        auto *bound = QQmlPropertyPrivate::binding(property);
        return bound && bound->kind() == QQmlAbstractBinding::QmlBinding ? static_cast<QQmlBinding *>(bound) : nullptr;
    }

    // The arithmetic of a property's binding. Null if it has none.
    QJsonValue binding(QObject *object, const QString &name, int depth = 0)
    {
        const QQmlProperty property(object, name);
        const QQmlJavaScriptExpression *script = expressionOf(property);
        if (!script)
            return QJsonValue();
        const QQmlSourceLocation at = script->sourceLocation();
        Source *source = parsed(at.sourceFile);
        const auto context = script->context();
        if (source && context && script->scopeObject()) {
            const Source::Script *found = nullptr;
            for (const auto &candidate : source->scripts) {
                if (candidate.property == name && candidate.line == at.line
                    && (!found || std::abs(candidate.column - at.column) < std::abs(found->column - at.column)))
                    found = &candidate;
            }
            if (found)
                return read(found->expression, {script->scopeObject(), context->asQQmlContext(), source->text, depth});
        }
        return QJsonObject{{"unknown", QStringLiteral("%1:%2").arg(at.sourceFile).arg(at.line)}};
    }

    Source *parsed(const QString &url)
    {
        auto &source = m_sources[url];
        if (source)
            return source.get();
        source = std::make_shared<Source>();
        QFile file(url.startsWith(QLatin1String("qrc:")) ? url.mid(3) : QUrl(url).toLocalFile());
        if (!file.open(QIODevice::ReadOnly))
            return source.get();
        source->text = QString::fromUtf8(file.readAll());
        Lexer lexer(&source->engine);
        lexer.setCode(source->text, 1, true);
        Parser parser(&source->engine);
        if (parser.parse()) {
            Scripts scripts(*source);
            AST::Node::accept(parser.ast(), &scripts);
        }
        return source.get();
    }

    static QString textOf(AST::Node *node, const Scope &scope)
    {
        const SourceLocation first = node->firstSourceLocation(), last = node->lastSourceLocation();
        return scope.text.mid(first.offset, last.offset + last.length - first.offset);
    }

    // Whether a tree has geometry in it, and so isn't just a value.
    static bool hasGeometry(const QJsonValue &tree)
    {
        const QJsonObject object = tree.toObject();
        if (object.contains("item") || object.contains("window"))
            return true;
        const QJsonArray parts = object["of"].toArray();
        return std::any_of(parts.begin(), parts.end(), [](const QJsonValue &part) { return hasGeometry(part); });
    }

    QJsonObject read(AST::ExpressionNode *node, const Scope &scope)
    {
        const QJsonObject tree = arithmetic(node, scope);
        if (!tree.isEmpty() && hasGeometry(tree))
            return tree;
        // It is a value, whatever it is made of.
        m_values.push_back(std::make_shared<QQmlExpression>(scope.context, scope.object, textOf(node, scope)));
        return {{"value", int(m_values.size()) - 1}};
    }

    QJsonObject operation(const QString &name, std::initializer_list<AST::ExpressionNode *> parts, const Scope &scope)
    {
        QJsonArray of;
        for (AST::ExpressionNode *part : parts)
            of.append(read(part, scope));
        return {{"op", name}, {"of", of}};
    }

    // Empty if this isn't arithmetic.
    QJsonObject arithmetic(AST::ExpressionNode *node, const Scope &scope)
    {
        if (auto *nested = AST::cast<AST::NestedExpression *>(node))
            return arithmetic(nested->expression, scope);
        if (auto *literal = AST::cast<AST::NumericLiteral *>(node))
            return {{"number", literal->value}};
        if (auto *minus = AST::cast<AST::UnaryMinusExpression *>(node))
            return operation(QStringLiteral("negate"), {minus->expression}, scope);
        if (auto *negation = AST::cast<AST::NotExpression *>(node))
            return operation(QStringLiteral("not"), {negation->expression}, scope);
        if (auto *choice = AST::cast<AST::ConditionalExpression *>(node))
            return operation(QStringLiteral("if"), {choice->expression, choice->ok, choice->ko}, scope);
        if (auto *binary = AST::cast<AST::BinaryExpression *>(node)) {
            static const QHash<int, QString> names{
                {QSOperator::Add, "+"}, {QSOperator::Sub, "-"}, {QSOperator::Mul, "*"}, {QSOperator::Div, "/"},
                {QSOperator::Lt, "<"}, {QSOperator::Le, "<="}, {QSOperator::Gt, ">"}, {QSOperator::Ge, ">="},
                {QSOperator::And, "and"}, {QSOperator::Or, "or"}};
            const QString name = names.value(binary->op);
            return name.isEmpty() ? QJsonObject() : operation(name, {binary->left, binary->right}, scope);
        }
        if (auto *call = AST::cast<AST::CallExpression *>(node)) {
            static const QHash<QString, QString> names{{"Math.max", "max"}, {"Math.min", "min"}, {"Math.abs", "abs"},
                                                       {"Math.floor", "floor"}, {"Math.ceil", "ceil"},
                                                       {"Math.round", "round"}};
            const QString name = names.value(textOf(call->base, scope));
            if (name.isEmpty())
                return {};
            QJsonArray of;
            for (auto *argument = call->arguments; argument; argument = argument->next)
                of.append(read(argument->expression, scope));
            return {{"op", name}, {"of", of}};
        }
        if (auto *member = AST::cast<AST::FieldMemberExpression *>(node)) {
            QQmlExpression base(scope.context, scope.object, textOf(member->base, scope));
            return property(base.evaluate().value<QObject *>(), member->name.toString(), scope);
        }
        if (auto *name = AST::cast<AST::IdentifierExpression *>(node)) {
            const QString wanted = name->name.toString();
            // As QML looks names up: the object's own, then the file's root's.
            for (QObject *object : {scope.object, scope.context->contextObject()}) {
                if (object && object->metaObject()->indexOfProperty(wanted.toUtf8()) >= 0)
                    return property(object, wanted, scope);
            }
        }
        return {};
    }

    QJsonObject property(QObject *object, const QString &name, const Scope &scope)
    {
        if (!object)
            return {};
        if (object == m_window && (name == QLatin1String("width") || name == QLatin1String("height")))
            return {{"window", name}};
        if (isGeometry(object, name) && indexOf(object) >= 0)
            return {{"item", indexOf(object)}, {"property", name}};
        // A property that is itself bound to geometry.
        if (scope.depth < 10) {
            const QJsonValue bound = binding(object, name, scope.depth + 1);
            if (!bound.isNull() && hasGeometry(bound))
                return bound.toObject();
        }
        return {};
    }

    QQuickWindow *m_window;
    std::vector<QPointer<QQuickItem>> m_items;
    std::vector<int> m_parents;
    QHash<const QObject *, int> m_index;
    QHash<QString, std::shared_ptr<Source>> m_sources;
    std::vector<std::shared_ptr<QQmlExpression>> m_values;
    QJsonArray m_described;
};

} // namespace

// The states of a window, for a program's tests/<name>_states.qml.
class LayoutStates : public QObject {
    Q_OBJECT
    // The program's window.
    Q_PROPERTY(QObject *window READ window NOTIFY windowChanged)
    // A state that takes time to reach sets this to false, and to true when it is there.
    Q_PROPERTY(bool ready MEMBER m_ready NOTIFY readyChanged)
    Q_PROPERTY(QQmlListProperty<QObject> data READ data)
    Q_CLASSINFO("DefaultProperty", "data")
public:
    using QObject::QObject;

    QObject *window() const { return m_window; }
    void setWindow(QQuickWindow *window)
    {
        m_window = window;
        emit windowChanged();
    }
    // Whether the state is there, with what it waits for on the screen.
    bool reached() const
    {
        if (!m_ready)
            return false;
        const auto items = shown();
        return std::all_of(m_awaited.begin(), m_awaited.end(), [&items](const QString &text) {
            return std::any_of(items.begin(), items.end(), [&text](const QQuickItem *item) {
                return item->opacity() > 0 && item->property("text").toString().startsWith(text);
            });
        });
    }
    QQmlListProperty<QObject> data() { return {this, &m_data}; }

    QStringList names() const
    {
        QStringList names;
        const QMetaObject *type = metaObject();
        for (int i = staticMetaObject.methodCount(); i < type->methodCount(); ++i) {
            const QMetaMethod method = type->method(i);
            if (method.methodType() != QMetaMethod::Signal && method.parameterCount() == 0)
                names.append(QString::fromUtf8(method.name()));
        }
        return names;
    }

    // Presses the button with this text.
    Q_INVOKABLE void press(const QString &text)
    {
        for (QQuickItem *item : shown()) {
            if (item->inherits("QQuickAbstractButton") && item->property("text").toString() == text) {
                QMetaObject::invokeMethod(item, "click");
                return;
            }
        }
        qmlEngine(this)->throwError(QStringLiteral("no button says '%1'").arg(text));
    }

    // Gives each Text that says `text` another, which stays: such as the longest it can get.
    Q_INVOKABLE void replace(const QString &text, const QString &by)
    {
        int count = 0;
        for (QQuickItem *item : shown()) {
            if (item->inherits("QQuickText") && item->property("text").toString() == text)
                count += item->setProperty("text", by);
        }
        if (!count)
            qmlEngine(this)->throwError(QStringLiteral("no Text says '%1'").arg(text));
    }

    // The state isn't there until something shows a text that starts like this. If nothing ever
    // does, that is a failure: so a state can't pass by not showing what it is about.
    Q_INVOKABLE void waitFor(const QString &text) { m_awaited.append(text); }

    // Gives focus to the first item of a type, such as "Board".
    Q_INVOKABLE void focus(const QString &type)
    {
        for (QQuickItem *item : shown()) {
            if (QString::fromLatin1(item->metaObject()->className()).section("_QML", 0, 0) == type) {
                item->forceActiveFocus(Qt::TabFocusReason);
                return;
            }
        }
        qmlEngine(this)->throwError(QStringLiteral("nothing shown is a '%1'").arg(type));
    }

signals:
    void windowChanged();
    void readyChanged();

private:
    QList<QQuickItem *> shown() const
    {
        QList<QQuickItem *> items{m_window->contentItem()};
        for (qsizetype i = 0; i < items.size(); ++i) {
            for (QQuickItem *child : items[i]->childItems()) {
                if (child->isVisible())
                    items.append(child);
            }
        }
        return items;
    }

    QQuickWindow *m_window = nullptr;
    QList<QObject *> m_data;
    QStringList m_awaited;
    bool m_ready = true;
};

class LayoutDump : public QObject {
    Q_OBJECT
public:
    explicit LayoutDump(QObject *parent = nullptr) : QObject(parent)
    {
        QTimer::singleShot(0, this, [this] {
            const int status = run();
            if (status != kStays)
                QCoreApplication::exit(status);
        });
    }

protected:
    // What to load, and how to look at it.
    struct Task {
        QUrl source;
        QUrl states;
        QString state;
        QList<QSize> sizes;
        bool bounded = false; // the sizes are brought into the window's range
    };

    virtual Task task() const
    {
        Task task;
        task.source = QUrl(qEnvironmentVariable("VERIFY_SOURCE"));
        const QString file = qEnvironmentVariable("VERIFY_STATES");
        if (!file.isEmpty())
            task.states = QUrl::fromLocalFile(file);
        task.state = qEnvironmentVariable("VERIFY_STATE");
        for (const QString &text : qEnvironmentVariable("VERIFY_SIZES").split(' ', Qt::SkipEmptyParts)) {
            const QStringList sides = text.split('x');
            task.sizes.append(QSize(sides.value(0).toInt(), sides.value(1).toInt()));
        }
        return task;
    }

private:
    static constexpr int kStays = -1;

    // Draws a line around items, and keeps it there.
    bool mark(const Dump &dump, QQuickWindow *window)
    {
        QQmlComponent outline(qmlEngine(this));
        outline.setData("import QtQuick; Rectangle { color: 'transparent'; border { color: 'red'; width: 2 } z: 1e6 }", QUrl());
        for (const QString &index : qEnvironmentVariable("VERIFY_MARKS").split(' ', Qt::SkipEmptyParts)) {
            const QPointer<QQuickItem> item = dump.item(index.toInt());
            auto *line = qobject_cast<QQuickItem *>(outline.create());
            if (!item || !line) {
                qWarning("layout: can't outline the item %s", qPrintable(index));
                delete line;
                return false;
            }
            line->setParent(window);
            line->setParentItem(window->contentItem());
            const auto follow = [item, line] {
                if (!item)
                    return;
                const QRectF place = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
                line->setPosition(place.topLeft());
                line->setSize(place.size());
            };
            follow();
            connect(window, &QQuickWindow::afterAnimating, line, follow);
        }
        return true;
    }

    // Runs the event loop until the window has this size and nothing in it has moved for a while,
    // in which it drew some frames: animations go forward with those, however slowly they come.
    static bool settle(QQuickWindow *window, const QSize &size, Dump *dump)
    {
        window->resize(size);
        std::atomic<int> frames = 0;
        QObject scope;
        connect(window, &QQuickWindow::frameSwapped, &scope, [&frames] { ++frames; }, Qt::DirectConnection);
        QElapsedTimer total;
        total.start();
        QElapsedTimer still;
        still.start();
        QByteArray before;
        while (total.elapsed() < 20000) {
            window->update();
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            const QByteArray now = QJsonDocument(dump->sample()).toJson(QJsonDocument::Compact);
            if (now != before || window->size() != size) {
                still.restart();
                frames = 0;
            }
            before = now;
            if (still.elapsed() > 400 && frames > 3)
                return true;
        }
        return false;
    }

    // The same at the window's present size, until its items are the same afterwards: a program may
    // make them anew a while after it starts, as Life does when it fits its board to the window.
    static bool settle(QQuickWindow *window)
    {
        for (int tries = 0; tries < 10; ++tries) {
            Dump before(window), after(window);
            before.find();
            if (!settle(window, window->size(), &before))
                return false;
            after.find();
            if (after.sameItems(before))
                return true;
        }
        return false;
    }

    static bool enter(LayoutStates &states, const QString &name, QQuickWindow *window)
    {
        bool failed = false;
        // The program's own warnings, such as of a picture that isn't there, are no failure of the state.
        const QUrl file = qmlContext(&states)->baseUrl();
        const auto watch = connect(qmlEngine(&states), &QQmlEngine::warnings, &states,
                                   [&failed, file](const QList<QQmlError> &errors) {
            for (const QQmlError &error : errors)
                failed = failed || error.url() == file;
        });
        if (!QMetaObject::invokeMethod(&states, name.toUtf8().constData()))
            failed = true;
        QElapsedTimer total;
        total.start();
        while (!failed && !states.reached() && total.elapsed() < 60000)
            QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 50);
        disconnect(watch);
        if (failed || !states.reached()) {
            qWarning("layout: the state %s %s", qPrintable(name), failed ? "can't be set up" : "isn't ready after a minute");
            return false;
        }
        if (settle(window))
            return true;
        qWarning("layout: the window doesn't come to rest in the state %s", qPrintable(name));
        return false;
    }

    int run()
    {
        const Task task = this->task();
        QQmlComponent component(qmlEngine(this), task.source);
        m_root.reset(component.create());
        auto *window = qobject_cast<QQuickWindow *>(m_root.get());
        if (!window) {
            qWarning("layout: %s is no window: %s", qPrintable(task.source.toString()),
                     qPrintable(component.errorString()));
            return 2;
        }
        if (!settle(window)) {
            qWarning("layout: the window doesn't come to rest as it opens");
            return 2;
        }
        QStringList states;
        if (!task.states.isEmpty()) {
            QQmlComponent source(qmlEngine(this), task.states);
            m_states.reset(source.create());
            auto *all = qobject_cast<LayoutStates *>(m_states.get());
            if (!all) {
                qWarning("layout: %s is no LayoutStates: %s", qPrintable(task.states.toString()), qPrintable(source.errorString()));
                return 2;
            }
            all->setWindow(window);
            states = all->names();
            if (!task.state.isEmpty() && !enter(*all, task.state, window))
                return 2;
        } else if (!task.state.isEmpty()) {
            qWarning("layout: the state %s, but no file of states", qPrintable(task.state));
            return 2;
        }
        const auto range = Dump::range(window);
        QList<QSize> sizes = task.sizes;
        if (task.bounded) {
            for (QSize &size : sizes)
                size = size.expandedTo(range.first).boundedTo(range.second);
        }
        if (sizes.isEmpty()) {
            const auto [least, most] = range;
            sizes = {least, (least + most) / 2, QSize(most.width(), least.height()),
                     QSize(least.width(), most.height()), most};
        }
        Dump dump(window);
        dump.items();
        QJsonArray samples;
        for (const QSize &size : std::as_const(sizes)) {
            if (!settle(window, size, &dump)) {
                qWarning("layout: the window doesn't come to rest at %dx%d", size.width(), size.height());
                return 2;
            }
            samples.append(dump.sample());
        }
        if (qEnvironmentVariableIsEmpty("VERIFY_OUT"))
            return mark(dump, window) ? kStays : 2;
        QFile out(qEnvironmentVariable("VERIFY_OUT"));
        if (!out.open(QIODevice::WriteOnly))
            return 2;
        QJsonObject result = dump.result(samples, range);
        result["states"] = QJsonArray::fromStringList(states);
        out.write(QJsonDocument(result).toJson());
        window->hide();
        return 0;
    }

    std::unique_ptr<QObject> m_root;
    std::unique_ptr<QObject> m_states;
};

// A size of a window, in one of its states, at which its layout was wrong.
class LayoutCase : public LayoutDump {
    Q_OBJECT
    // The window's QML, and the file of its states. Relative to the case's own file.
    Q_PROPERTY(QUrl source MEMBER m_source)
    Q_PROPERTY(QUrl states MEMBER m_file)
    // One of those, or empty for the window as it opens.
    Q_PROPERTY(QString state MEMBER m_state)
    // If the window can no longer have this size, the nearest that it can have is looked at.
    Q_PROPERTY(int width MEMBER m_width)
    Q_PROPERTY(int height MEMBER m_height)
public:
    using LayoutDump::LayoutDump;

protected:
    Task task() const override
    {
        const auto resolved = [this](const QUrl &url) { return url.isEmpty() ? url : qmlContext(this)->resolvedUrl(url); };
        return {resolved(m_source), resolved(m_file), m_state, {QSize(m_width, m_height)}, true};
    }

private:
    QUrl m_source;
    QUrl m_file;
    QString m_state;
    int m_width = 0;
    int m_height = 0;
};

class VerifyLayoutPlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    // QQmlExtensionInterface_iid, which moc could read only with Qt's headers.
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QQmlExtensionInterface")
public:
    void registerTypes(const char *uri) override
    {
        qmlRegisterType<LayoutDump>(uri, 1, 0, "LayoutDump");
        qmlRegisterType<LayoutStates>(uri, 1, 0, "LayoutStates");
        qmlRegisterType<LayoutCase>(uri, 1, 0, "LayoutCase");
    }
};

#include "verify/layout/dump_moc.h"
