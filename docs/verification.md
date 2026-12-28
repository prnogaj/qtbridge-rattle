# Verifying QML

A program's QML is checked before it runs, in two layers:

1. **Types.** A program's backend objects are singletons of its QML module, and [scripts/qmltypes.py](../scripts/qmltypes.py) writes their types from the `qobject!` and `gadget!` declarations ([Singletons](qt-crate.md#singletons)). qmllint then checks each use of the backend, such as a misspelt property or a gadget's field.
2. **Dependencies.** Verify, a qmllint plugin in [verify/](../verify), checks what the properties of a file depend on. Its first check finds binding loops.

[scripts/lint_qml.sh](../scripts/lint_qml.sh) builds Verify with Bazel and runs qmllint with it over the repo's QML; any warning fails it. `bazel test //verify/...` checks the plugin against the files in [verify/tests](../verify/tests).

## Binding loops

Qt reports a binding loop when one runs (`Binding loop detected for property "width"`), and only if it runs. Verify finds the loop in the source, including the parts that Qt Quick adds itself:

```qml
import QtQuick

Item {
    id: root
    property int pad: 4
    width: label.implicitWidth + 2 * root.pad
    Rectangle { id: box; width: root.width }
    Text { id: label; text: "w " + box.width }
}
```

```
Binding loop: box.width -> root.width -> label.implicitWidth -> label.text (a Text's size follows its text and font) -> box.width [Plugin.Verify.binding-loop]
```

Read each arrow as "follows". An arrow without a reason is a binding or a function that reads the next property or calls the next function; a reason in brackets names what Qt Quick does. Each property of an object in the file is a node, and so is each of its JS functions, named with brackets as `root.total()`. A node follows:

| Of | It follows | Reason shown |
|---|---|---|
| a binding | each property its expression reads, through ids and `parent`, and each function of the file it calls | none |
| a function | each property its body reads, and each function it calls | none |
| an item's `width`, when nothing sets it (no binding, no anchors that set both its edges, no layout; not the file's root) | its `implicitWidth`; `height` likewise | its implicit size, as its size isn't set |
| a Text's implicit, content and painted sizes, `lineCount`, `truncated` | its `text` and `font` | a Text's size follows its text and font |
| a Text's implicit, content and painted heights, `lineCount`, `truncated`, when it has a `wrapMode` | its `width` | a wrapping Text's height follows its width |
| a Row, Column, Grid or Flow's implicit size | its children's sizes | a positioner's size follows its children |
| a positioner's child's `x` in a Row, `y` in a Column | the widths (heights) of the children before it in the source | a positioner places its children by their sizes |
| a positioner's child's `x` and `y` in a Grid or Flow | the positioner's implicit size, and a Flow's width | a positioner places its children by their sizes |
| a layout's implicit width (RowLayout, ColumnLayout, GridLayout, StackLayout) | each child's `Layout.preferredWidth`, or without one its `implicitWidth`, and its `Layout.minimumWidth` and `Layout.maximumWidth`; heights likewise | a layout's implicit size follows its children's size hints |
| a layout's child's `width` | the layout's `width`, and its implicit width, which follows all the children's hints: a filling child gets the room its siblings leave, and in a layout too small for them all, each child shrinks | a layout sizes its children from its size and their hints |
| a layout's child's `x` | the same as its width | a layout places its children by its size and their hints |
| an item's `x`, with a horizontal anchor (`anchors.left: other.right`) | where the target's line is: a sibling's `x`, and its `width` for `right` and `horizontalCenter`; the parent's `width` for those | the anchor, as `anchors.left` |
| an item's `width`, when anchors set both its edges (`fill`, or two of `left`, `right` and `horizontalCenter`) | where those lines are, as for `x`; with `fill`, the target's `width` | the anchor |
| an item's `x`, anchored by `right`, `horizontalCenter` or `centerIn` alone | its own `width` | the anchor |
| an item's `x` and `width`, when anchors set them | its margins, through the group `anchors` | anchor margins |
| an item's `y` and `height` | likewise, with `top`, `bottom`, `verticalCenter`, and `baseline`, which follows `baselineOffset` | the anchor |
| an item's `childrenRect` | each child's `x`, `y`, `width` and `height` | childrenRect follows its children's geometry |
| a group, as `font` | each part bound in the file, as `font.pixelSize` | none |

The loop is reported once, starting at the node whose name sorts first, at its first binding. Nodes are named by id, or as `Type@line`. Functions that only call each other are recursion, not a binding loop, and aren't reported.

A loop that only a condition keeps from running is still reported, as the source allows it. When it is meant, put `// qmllint disable Plugin.Verify.binding-loop` on the reported line, with the reason.

### Not followed yet

These parts of the graph are missing, so a loop through them goes unreported:

- functions that aren't an object's own, as those of JS imports or held in `var` properties;
- delegates and their views, `Loader`s, and other files' components;
- a Row or Column's spacing, padding and layout direction: right to left, a child's place follows the children after it.

## Using it elsewhere

Verify needs only qmllint, not the bridge. Build it against the same Qt as the qmllint that will load it, then give qmllint its folder by an absolute path:

```bash
bazel build //verify:qmllint_plugins
qmllint -P "$(bazel info bazel-bin)/verify/qmllint" Main.qml
```

## Adding a check

A check is a logging category and a pass:

1. Add the category to [verify/plugin/verify.json](../verify/plugin/verify.json), with `"defaultSeverity": "warning"`: without it, qmllint shows the warning as info and `lint_qml.sh` lets it through.
2. Give its warnings the id `Plugin.Verify.<category>`, the name qmllint registers for a category of a plugin that isn't Qt's. A different id matches no category, and its warnings are info too.
3. Register a pass in `VerifyPlugin::registerPasses`. qmllint calls a pass's `onBinding` and `onRead` in its own order, not the source's. A check that needs the whole file, as `Loops` does, must give the same result in any order.
4. Add a file to `verify/tests` for each case. Its `// expect: <message>` lines are the warnings it must get, in any order, and a file without them must get none. Add a file of near misses, as [clean.qml](../verify/tests/clean.qml) is for loops.
