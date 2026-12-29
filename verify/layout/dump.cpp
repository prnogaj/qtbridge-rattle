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
// A binding's leaves are other items' geometry, or values. A part of a binding that has no geometry
// in it, or that this can't read as arithmetic, is a value: Qt evaluates it at each size, and the
// checker takes it for a constant only if it never changes.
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

#include <cmath>
#include <memory>
#include <tuple>
#include <vector>

using namespace QQmlJS;

namespace {

// More children than this, or a number of them that changes with the size, and none is read.
constexpr int kMostChildren = 200;

const char *const kGeometry[] = {"x", "y", "width", "height", "implicitWidth", "implicitHeight"};

bool isGeometry(const QString &name)
{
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

    void items()
    {
        add(m_window->contentItem(), -1);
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
            if (!item) {
                geometry.append(QJsonValue());
                continue;
            }
            QJsonObject at{{"x", item->x()}, {"y", item->y()}, {"width", item->width()}, {"height", item->height()},
                           {"implicitWidth", item->implicitWidth()}, {"implicitHeight", item->implicitHeight()},
                           {"visible", item->isVisible()}, {"children", int(item->childItems().size())}};
            if (qobject_cast<QQuickLayout *>(item->parentItem()))
                at["hints"] = hints(item);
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
                        {"opacity", item->opacity()}, {"clip", item->clip()},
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
                                 "elide", "leftInset", "topInset", "rightInset", "bottomInset",
                                 "uniformCellWidths", "uniformCellHeights", "uniformCellSizes"}) {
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
        if (item->inherits("QQuickControl")) {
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
        if (isGeometry(name) && indexOf(object) >= 0)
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

class LayoutDump : public QObject {
    Q_OBJECT
public:
    explicit LayoutDump(QObject *parent = nullptr) : QObject(parent)
    {
        QTimer::singleShot(0, this, [this] { QCoreApplication::exit(run()); });
    }

private:
    // Runs the event loop until the window has this size and nothing in it has moved for a while.
    static bool settle(QQuickWindow *window, const QSize &size, Dump *dump)
    {
        window->resize(size);
        QElapsedTimer total;
        total.start();
        QElapsedTimer still;
        still.start();
        QByteArray before;
        while (total.elapsed() < 10000) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
            const QByteArray now = dump ? QJsonDocument(dump->sample()).toJson(QJsonDocument::Compact) : QByteArray();
            if (now != before || window->size() != size)
                still.restart();
            before = now;
            if (still.elapsed() > 400)
                return true;
        }
        return false;
    }

    int run()
    {
        QQmlComponent component(qmlEngine(this), QUrl(qEnvironmentVariable("VERIFY_SOURCE")));
        std::unique_ptr<QObject> root(component.create());
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        if (!window) {
            qWarning("layout: %s is no window: %s", qPrintable(qEnvironmentVariable("VERIFY_SOURCE")),
                     qPrintable(component.errorString()));
            return 2;
        }
        settle(window, window->size(), nullptr);
        const auto range = Dump::range(window);
        QList<QSize> sizes;
        for (const QString &text : qEnvironmentVariable("VERIFY_SIZES").split(' ', Qt::SkipEmptyParts)) {
            const QStringList sides = text.split('x');
            sizes.append(QSize(sides.value(0).toInt(), sides.value(1).toInt()));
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
        QFile out(qEnvironmentVariable("VERIFY_OUT"));
        if (!out.open(QIODevice::WriteOnly))
            return 2;
        out.write(QJsonDocument(dump.result(samples, range)).toJson());
        window->hide();
        return 0;
    }
};

class VerifyLayoutPlugin : public QQmlExtensionPlugin {
    Q_OBJECT
    // QQmlExtensionInterface_iid, which moc could read only with Qt's headers.
    Q_PLUGIN_METADATA(IID "org.qt-project.Qt.QQmlExtensionInterface")
public:
    void registerTypes(const char *uri) override { qmlRegisterType<LayoutDump>(uri, 1, 0, "LayoutDump"); }
};

#include "verify/layout/dump_moc.h"
