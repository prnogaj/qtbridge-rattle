# Verifying QML

A program's QML is checked in three layers, the first two before it runs:

1. **Types.** A program's backend objects are singletons of its QML module, and [scripts/qmltypes.py](../scripts/qmltypes.py) writes their types from the `qobject!` and `gadget!` declarations ([Singletons](qt-crate.md#singletons)). qmllint then checks each use of the backend, such as a misspelt property or a gadget's field.
2. **Dependencies.** Verify, a qmllint plugin in [verify/](../verify), checks what the properties of a file depend on. It finds binding loops, and input that Tab can't reach or can't leave.
3. **Layout.** The checker in [verify/layout/](../verify/layout) proves, with the solver Z3, that a program's window holds its layout at every size it can have ([Layout](#layout)).

A program declares all three with one rule, and `bazel test //demos/life:verify` runs them:

```python
qml_verify(
    name = "verify",
    modules = {"common": "//demos/common:qml"},
    program = ":life",
    states = "tests/life_states.qml",
)
```

It makes `verify_lint`, for types and dependencies, and `verify_layout`. [bazel.md](bazel.md#qml_verify) has its arguments.

[scripts/lint_qml.sh](../scripts/lint_qml.sh) does what the lint tests do for all of the repo's QML at once, without Rattle's compiler: both run [verify/lint.py](../verify/lint.py). `bazel test //verify/...` checks the plugin against the files in [verify/tests](../verify/tests).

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
| a layout's child's `width` and `x`, along a RowLayout and in a GridLayout; `height` and `y` along a ColumnLayout | the layout's `width`, and its implicit width, which follows all the children's hints: a filling child gets the room its siblings leave, and in a layout too small for them all, each child shrinks | a layout sizes (places) its children from (by) its size and their hints |
| the same across the layout's direction, and in a StackLayout | the layout's `width`, and unless the child fills, its own hints | the same |
| an item's `x`, with a horizontal anchor (`anchors.left: other.right`) | where the target's line is: a sibling's `x`, and its `width` for `right` and `horizontalCenter`; the parent's `width` for those | the anchor, as `anchors.left` |
| an item's `width`, when anchors set both its edges (`fill`, or two of `left`, `right` and `horizontalCenter`) | where those lines are, as for `x`; with `fill`, the target's `width` | the anchor |
| an item's `x`, anchored by `right`, `horizontalCenter` or `centerIn` alone | its own `width` | the anchor |
| an item's `x` and `width`, when anchors set them | its margins, through the group `anchors` | anchor margins |
| an item's `y` and `height` | likewise, with `top`, `bottom`, `verticalCenter`, and `baseline`, which follows `baselineOffset` | the anchor |
| an item's `childrenRect` | each child's `x`, `y`, `width` and `height` | childrenRect follows its children's geometry |
| a ListView's `contentHeight` (and `contentWidth`, when it sets its orientation) | its delegate's size | a view's content size follows its delegates |
| a Loader's implicit size | its item's size, for an item in the same file | a Loader's implicit size follows its item |
| the size of an item in a Loader with a size of its own | the Loader's size | a Loader with a size of its own sizes its item |
| an object of another file's component, as `Card` | what the component's root follows inside its file, unless the object sets it anew | inside Card |
| a group, as `font` | each part bound in the file, as `font.pixelSize` | none |

The loop is reported once, starting at the node whose name sorts first, at its first binding. Nodes are named by id, or as `Type@line`. Functions that only call each other are recursion, not a binding loop, and aren't reported.

A loop that only a condition keeps from running is still reported, as the source allows it. When it is meant, put `// qmllint disable Plugin.Verify.binding-loop` on the reported line, with the reason.

A Repeater's delegates count as children of the Repeater's parent, which is what `parent` is in them.

### Components in other files

qmllint shows a plugin one file at a time. So with `VERIFY_SUMMARIES` set to a folder, Verify writes there what each property of a file's root follows among the root's others, and reads it where another file uses the component. [verify/summarize.sh](../verify/summarize.sh) runs qmllint until the summaries settle, and a last run gives the warnings. `lint.py` does both. A loop inside a component is reported in its own file only. Without `VERIFY_SUMMARIES`, other files' components aren't followed.

### Not followed yet

These parts of the graph are missing, so a loop through them goes unreported:

- functions that aren't an object's own, as those of JS imports or held in `var` properties;
- a Loader's `source`, inline components (`component Name: ...`), GridView and TableView contents, and objects reached through an alias of a whole object;
- ids of an outer component, in a file without `pragma ComponentBehavior: Bound`: qmllint doesn't resolve them, and warns;
- a Row or Column's spacing, padding and layout direction: right to left, a child's place follows the children after it.

### Compared with Qt

`bazel test //verify:qt_test` runs the same test files in Qt and checks which loops Qt itself reports. Qt says so only when a binding runs again while it runs, and most loops rest at a value where nothing does. So the test adds a nudge to each binding that reads something, and changes it a few times. Each file's `// qt:` lines say what Qt reports then.

Verify and Qt agree on every loop made of bindings and anchors, and Qt reports nothing in `clean.qml`. They differ on loops through a Row, a Column or a layout. Those take their new sizes when they are next laid out, so no binding runs inside itself and Qt mostly stays silent. The values still feed back: `width: row.width / 2 + 64` in a Row settles at 128, not 64. One report isn't a loop in Qt: a Column refuses a child with `anchors.fill` ("Column will not function"), which is a fault of its own.

## Focus

Two checks look at the keyboard. Their rules are what Qt does when Tab is pressed, which `qt_test` checks: a file's `// tab:` line gives the ids that Tab gets to.

`Plugin.Verify.unreachable` reports what a user can click or type in, but not reach with Tab:

- a control whose `focusPolicy` is `Qt.NoFocus` or `Qt.ClickFocus`, or with `activeFocusOnTab: false`;
- a TextInput or TextEdit without `activeFocusOnTab: true`, which they need and a TextField doesn't;
- a MouseArea or TapHandler that handles clicks, when neither it nor anything it is in takes Tab.

`Plugin.Verify.focus-trap` reports what Tab gets to and can't leave:

- a TextArea, or a TextEdit that takes Tab: it types the Tab. `KeyNavigation.tab` lets it out only with `KeyNavigation.priority: KeyNavigation.BeforeItem`;
- a ring of `KeyNavigation.tab` that leaves out something else that takes Tab.

They look at the source only. They don't know what is visible or enabled, whether a key handler does what a click does, or whether a `Shortcut` makes up for a control that refuses focus. When it does, disable the warning on that line, with the reason.

## Layout

`qml_verify`'s layout test, a `qml_layout_test`, proves three things of what a window shows, for each of its sizes, from `minimumWidth` x `minimumHeight` to its maximum, or 3840 x 2160 if it has none:

- no item sticks out of its parent;
- no text or control in it is smaller than what is in it (a text that wraps or elides may be narrower);
- no two siblings partly overlap. One may lie wholly on the other, as a label does on a card.

A pixel either way is let through, since layouts round to whole pixels. A window with no minimum size fails, because it can be too small for anything. A failure gives a size at which Qt shows the fault, and the minimum size that would rule it out, if one would:

```
wrong: Main.qml:180 ColumnLayout sticks out of Main.qml:120 RowLayout up or down at 1100x820; a minimum height of 914 would do
```

Some items overlap others by design, such as a label over a picture's edge. A comment on the item's first line, or alone on the line above, allows that, and should say why: `// layout: may overlap the picture's edge: it has a background of its own`. There are `may overlap`, `may stick out` and `may be smaller`. An item in a parent with `clip: true` may stick out of it without one.

### States

A window is proved as it opens, and in each state that `states` names: a QML file whose root is a `LayoutStates`, where each function without parameters puts the window into one.

```qml
import VerifyLayout
import life

LayoutStates {
    // The longest note over the board.
    function toast() {
        waitFor("Settled");
        window.toast = "Settled into a period-60 oscillation at generation 2147483647";
    }

    function walls() {
        Life.wrap = !Life.wrap;
        replace("Play", "Pause");
    }
}
```

Each state gets a program of its own, so they don't affect one another. A state can use the backend's objects, and has:

| | |
|---|---|
| `window` | The program's window, with its properties and functions. |
| `press(text)` | Presses the button that says this. |
| `replace(text, by)` | Changes each Text that says `text`, for good. Use it for the longest text that a place can get. |
| `focus(type)` | Gives focus to the first item of a type, such as `"Board"`. |
| `waitFor(text)` | The state isn't there until something shows a text that starts like this. |
| `ready` | Set it to `false`, and to `true` later, in a state that takes time, as a render does. |

A state fails if it can't be set up, isn't there after a minute, doesn't come to rest, or looks just as the window opens. Use `waitFor` for what the state is about, so that it can't pass by not showing it. A state has to keep still for a few seconds, while the checker looks at it at each size: set what a timer would take back, as `toast` does above.

### Keeping a counterexample

A size at which the window was wrong can be kept as a QML test. This runs the layout test and writes what it finds wrong into `tests/layout/` of the program's package:

```bash
bazel run //demos/life:verify_layout -- --keep
```

Each file is a state and a size, such as [opens_1100x820.qml](../demos/life/tests/layout/opens_1100x820.qml), and a fault that several states show is kept for the first of them:

```qml
import VerifyLayout

// Kept by verify/layout/check.py. At this size this was wrong:
//   Main.qml:128 Rectangle sticks out of Main.qml:120 RowLayout up or down
//   Main.qml:180 ColumnLayout sticks out of Main.qml:120 RowLayout up or down
LayoutCase {
    source: "qrc:/qt/qml/life/Main.qml"
    width: 1100
    height: 820
}
```

From then on `verify_layout` opens the window like that on each run, and fails if anything in it is wrong. That looks at Qt's own geometry only, without Z3 or the equations, so it holds even where those are mistaken. It checks every item, not just those in the comment, which only says why the file is there: their names and lines may change.

If the window can't have that size any more, because its minimum was raised, the nearest size that it can have is tried, and the report says which. A case whose state was renamed or removed fails: change its `state`, or delete the file.

To see one on the screen, with what is wrong outlined in red:

```bash
bazel run //demos/life:verify_layout -- --show opens_1100x820
```

### How it works

[verify/layout/dump.cpp](../verify/layout/dump.cpp) loads the window inside the program, offscreen, and writes down what gives each item its geometry: bindings as arithmetic, anchors, Layout hints, positioners, and the height of each wrapping text at each width. [verify/layout/check.py](../verify/layout/check.py) turns that into equations in the window's width and height, with the rules by which Qt Quick Layouts share out room, and has Z3 look for a size with a fault. If none exists, that is the proof.

The equations are this repo's account of Qt, so the test checks them too, and fails if they are wrong:

- Qt's own geometry at the corners and the middle of the range has to satisfy them (`Qt differs from the equations`);
- they need a solution at sizes all over the range, since without one they would prove anything;
- a size that Z3 finds is tried in Qt. If the fault doesn't show there, the property is `not proved`, and `no equation for` lists what the checker couldn't read. Usually that is a size that a JS function works out: write it as a binding. An item that shows at some sizes and not at others isn't proved either.

### What it doesn't cover

- **States that nobody listed.** Each proof is about the texts, the models, the fonts and the items of one state. The checker doesn't know which states a program has.
- **Text with `fontSizeMode`** may be narrower than what is in it, since it shrinks to fit.
- **What scrolls.** Items in a Flickable, a ListView among them, aren't looked at.
- **Values that seem constant.** What the checker has no equation for, but is the same at the corners and the middle of the range, is taken to be so at every size.
- `scale`, `rotation` and what a Canvas or a Shape draws.

`bazel test //verify/layout:cases_test` runs the checker on the windows in [verify/layout/tests](../verify/layout/tests). Each `// expect:` line there is how a line of the report starts, and `NAME_states.qml` has the states of `NAME.qml`. A new kind of item, or a new rule of Qt's, gets its equations in `check.py` and a place in `holds.qml`. `bazel test //verify/layout:keep_test` keeps the counterexamples of a small window and tries them again as it changes.

## Using it elsewhere

Verify needs only qmllint, not the bridge. Build it against the same Qt as the qmllint that will load it, then give qmllint its folder by an absolute path:

```bash
bazel build //verify:qmllint_plugins
plugins="$(bazel info bazel-bin)/verify/qmllint"
verify/summarize.sh /tmp/summaries qmllint -P "$plugins" *.qml
VERIFY_SUMMARIES=/tmp/summaries qmllint -P "$plugins" *.qml
```

## Adding a check

A check is a logging category and a pass:

1. Add the category to [verify/plugin/verify.json](../verify/plugin/verify.json), with `"defaultSeverity": "warning"`: without it, qmllint shows the warning as info and `lint.py` lets it through.
2. Give its warnings the id `Plugin.Verify.<category>`, the name qmllint registers for a category of a plugin that isn't Qt's. A different id matches no category, and its warnings are info too.
3. Register a pass in `VerifyPlugin::registerPasses`. qmllint calls a pass's `onBinding` and `onRead` in its own order, not the source's. A check that needs the whole file, as `Loops` does, must give the same result in any order.
4. Add a file to `verify/tests` for each case. Its `// expect: <message>` lines are the warnings it must get, in any order, and a file without them must get none. Its `// qt:` lines are what Qt reports, or `silent` and why. A file whose name starts with a capital is a component for the others to use. Add a file of near misses, as [clean.qml](../verify/tests/clean.qml) is for loops.
