#!/usr/bin/env python3
"""Proves, with Z3, that a window's layout holds at every size the window can have.

    check.py --z3 Z3 --plugin PLUGIN --dump Dump.qml --source URL PROGRAM

PROGRAM runs with Dump.qml in place of its own QML, and that writes down what gives each item of the
window at URL its geometry (dump.cpp says what). With --qml, PROGRAM is Qt's `qml` tool. From it this
makes equations in the window's width and height, and has Z3 look for a size, from the window's
minimum size to its maximum (or 3840 x 2160), at which

  - an item sticks out of its parent;
  - a control or a text is smaller than what is in it;
  - two siblings partly overlap.

If there is none, that is a proof, as far as the equations are what Qt does. So they are checked:

  - Qt's own geometry, at the corners and the middle of the range, has to satisfy them;
  - they need a solution at sizes all over the range, since without one they would prove anything;
  - a size that Z3 finds is tried in Qt. If the fault doesn't show there, the equations were too weak
    to prove the property, and that is reported as "not proved".

Each of these fails the check, as a fault does.

The proof is about the window as it opens: its texts, its models and what is visible then. --states
names a QML file with other states of it, and each is proved like that too, in a program of its own.

--cases names a folder of counterexamples that were kept: QML files whose root is a LayoutCase, a size
and a state at which the window was wrong. Each is tried again in Qt, without Z3 or any equation, and
nothing in the window may be wrong there now. With --keep, what is found wrong is kept there, and with
--show CASE that case is shown on the screen, with what is wrong outlined.
"""

import argparse
import concurrent.futures
import json
import math
import os
import pathlib
import subprocess
import sys
import tempfile
import urllib.request
from decimal import Decimal

TOLERANCE = 1.0  # px: layouts put items on whole pixels
SIDES = {"x": ("width", "left", "right", "horizontalCenter"), "y": ("height", "top", "bottom", "verticalCenter")}
POSITIONERS = ("Row", "Column", "Flow", "Grid")
LAYOUTS = ("RowLayout", "ColumnLayout", "GridLayout")


# ---- Terms: a float, or the text of an SMT-LIB term. Constants are folded.

def text(term):
    if isinstance(term, str):
        return term
    digits = format(abs(Decimal(repr(float(term)))), "f")
    digits += "" if "." in digits else ".0"
    return "(- %s)" % digits if term < 0 else digits


def is_number(*terms):
    return all(not isinstance(term, str) for term in terms)


def add(*terms):
    constant = sum(term for term in terms if is_number(term))
    rest = [term for term in terms if not is_number(term)]
    if not rest:
        return float(constant)
    if constant:
        rest.append(text(constant))
    return rest[0] if len(rest) == 1 else "(+ %s)" % " ".join(rest)


def scale(term, by):
    if is_number(term):
        return term * by
    return term if by == 1 else "(* %s %s)" % (text(by), term)


def subtract(a, b):
    return add(a, scale(b, -1.0))


def compare(op, a, b):
    if is_number(a, b):
        return {"<=": a <= b, "<": a < b, "=": a == b}[op]
    return "(%s %s %s)" % (op, text(a), text(b))


def both(*conditions):
    rest = [condition for condition in conditions if condition is not True]
    if False in rest:
        return False
    return True if not rest else rest[0] if len(rest) == 1 else "(and %s)" % " ".join(rest)


def negated(condition):
    return not condition if isinstance(condition, bool) else "(not %s)" % condition


def either(*conditions):
    return negated(both(*[negated(condition) for condition in conditions]))


def choose(condition, a, b):
    if isinstance(condition, bool):
        return a if condition else b
    return a if a == b else "(ite %s %s %s)" % (condition, text(a), text(b))


def largest(a, *others):
    for b in others:
        a = max(a, b) if is_number(a, b) else choose(compare("<=", b, a), a, b)
    return a


def smallest(a, *others):
    for b in others:
        a = min(a, b) if is_number(a, b) else choose(compare("<=", a, b), a, b)
    return a


class Model:
    """The equations of a window's layout. `at` gives a geometry's term."""

    def __init__(self, dump):
        self.items = dump["items"]
        self.samples = dump["samples"]
        self.lines = []       # declarations and assertions
        self.known = {}       # (item, property) -> term
        self.defining = []    # the keys of `known` being worked out
        self.free = []        # the geometry that there are no equations for
        self.cells = {}       # (item, "x" or "y") -> (position, size) that its layout gives it
        self.solved = {}
        self.values = {}
        self.count = 0
        self.children = [[] for _ in self.items]
        for index, item in enumerate(self.items):
            if item["parent"] >= 0:
                self.children[item["parent"]].append(index)
        self.lines += ["(declare-const W Int)", "(declare-const H Int)"]

    def variable(self, name="v"):
        self.count += 1
        name = "%s_%d" % (name, self.count)
        self.lines.append("(declare-const %s Real)" % name)
        return name

    def require(self, condition):
        if condition is not True:
            self.lines.append("(assert %s)" % ("false" if condition is False else condition))

    def seen(self, index, name):
        return [sample["items"][index][name] for sample in self.samples if sample["items"][index]]

    def shown_at(self, index):
        """For each sample, whether the item can be seen."""
        shown = [bool(sample["items"][index]) and sample["items"][index]["visible"] for sample in self.samples]
        while index >= 0:
            shown = [so and bool(sample["items"][index]) and sample["items"][index]["opacity"] > 0
                     for so, sample in zip(shown, self.samples)]
            index = self.items[index]["parent"]
        return shown

    def shown(self, index):
        """Whether an item can be seen, in every sample."""
        return all(self.shown_at(index))

    def setting(self, index, name):
        """A spacing or a padding of an item."""
        item = self.items[index]
        return self.expression(item["varies"][name]) if name in item["varies"] else item.get(name, 0.0)

    # ---- An item's geometry

    def at(self, index, name):
        key = (index, name)
        if key not in self.known:
            # Its own name for now, in case what defines it depends on it.
            variable = self.known[key] = self.variable("%s_%d" % (name, index))
            self.defining.append(key)
            term = self.define(index, name)
            self.defining.pop()
            if term is None:
                self.unread(key)
            else:
                self.require(compare("=", variable, term))
                if is_number(term):
                    self.known[key] = term
        return self.known[key]

    def unread(self, key):
        if key not in self.free:
            self.free.append(key)

    def constant(self, index, name):
        """What it is in every sample, if it is always the same."""
        seen = self.seen(index, name)
        return seen[0] if seen and max(seen) == min(seen) else None

    def define(self, index, name):
        item = self.items[index]
        parent = item["parent"]
        if parent < 0:
            return {"x": 0.0, "y": 0.0, "width": "(to_real W)", "height": "(to_real H)"}.get(name, 0.0)
        if name.startswith("implicit"):
            return self.implicit(index, name)
        if name.startswith("painted"):
            return self.painted(index, name)
        axis = "x" if name in ("x", "width") else "y"
        size = SIDES[axis][0]
        above = self.items[parent]
        anchored = self.anchored(index, axis, name == size)
        if anchored is not None:
            return anchored if anchored != "unknown" else self.constant(index, name)

        if above["kind"] in LAYOUTS + ("Layout",) and not item["layout"]["ignored"]:
            if not self.shown(index):
                return self.constant(index, name)
            self.solve(parent, axis)
            cell = self.cells.get((index, axis))
            return cell[name == size] if cell else self.constant(index, name)
        if above["kind"] in POSITIONERS and name == axis and index in self.positioned(parent) and self.gridded(parent):
            return self.place(parent)[index][axis == "y"]
        if name in item["bindings"]:
            return self.expression(item["bindings"][name])
        for part, extent in (("contentItem", "Padding"), ("background", "Inset")):
            if above.get(part) == index:
                before, after = (self.setting(parent, side + extent) for side in SIDES[axis][1:3])
                if part == "background" and name == size and is_number(before, after) and any(
                        abs(full - before - after - own) > TOLERANCE
                        for full, own in zip(self.seen(parent, size), self.seen(index, size))):
                    break  # it has a size of its own, which the control leaves alone
                return before if name == axis else largest(0.0, subtract(self.at(parent, size), add(before, after)))
        if above["type"] == "IconLabel" and len(self.children[parent]) == 1 and "line" not in item:
            # A button's text, which it centres itself.
            before, after = (self.setting(parent, side + "Padding") for side in SIDES[axis][1:3])
            room = subtract(self.at(parent, size), add(before, after))
            own = smallest(room, self.at(index, "implicit" + size.capitalize()))
            return own if name == size else add(before, scale(subtract(room, self.at(index, size)), 0.5))
        if above["parent"] < 0 and "line" not in item:
            # What ApplicationWindow makes itself: it fills the window but for a header or a footer.
            less = {full - own for full, own in zip(self.seen(parent, size), self.seen(index, size))}
            if name == size and len(less) == 1:
                return subtract(self.at(parent, size), less.pop())
        if name == size and not item[size + "Set"]:
            return self.at(index, "implicit" + size.capitalize())
        return self.constant(index, name)

    def anchored(self, index, axis, wants_size):
        """What its anchors make of its position or size: None if they don't set it."""
        anchors = self.items[index].get("anchors")
        if not anchors:
            return None
        size, first, last, middle = SIDES[axis]
        parent = self.items[index]["parent"]

        def edge(name):
            target, line = anchors.get(name, (None, name))
            if name == middle and "centerIn" in anchors:
                target = anchors["centerIn"]
            elif name in (first, last) and "fill" in anchors:
                target = anchors["fill"]
            if target is None:
                return None
            if target < 0 or line not in (first, last, middle):
                return "unknown"
            start = 0.0 if target == parent else self.at(target, axis)
            extent = 0.0 if line == first else self.at(target, size)
            return add(start, scale(extent, 0.5 if line == middle else 1.0))

        if axis == "y" and "baseline" in anchors:
            return None if wants_size else "unknown"
        start, end, center = edge(first), edge(last), edge(middle)
        if start is None and end is None and center is None:
            return None
        if "unknown" in (start, end, center) or ("margins" in anchors and "op" in anchors["margins"]):
            return "unknown"
        if start is not None:
            start = add(start, self.expression(anchors[first + "Margin"]))
        if end is not None:
            end = subtract(end, self.expression(anchors[last + "Margin"]))
        if wants_size:
            return subtract(end, start) if start is not None and end is not None else None
        if start is not None:
            return start
        if end is not None:
            return subtract(end, self.at(index, size))
        return add(center, self.expression(anchors[middle + "Offset"]), scale(self.at(index, size), -0.5))

    def implicit(self, index, name):
        item = self.items[index]
        kind, axis = item["kind"], "x" if name == "implicitWidth" else "y"
        if name in item["bindings"]:
            return self.expression(item["bindings"][name])
        if kind in LAYOUTS and self.tracks(index, axis) is not None:
            return self.total(index, axis)[1]
        if kind in POSITIONERS and not (kind == "Flow" and axis == "x") and self.gridded(index):
            return self.extent(index, axis)
        if "heights" in item and axis == "y":
            return self.text_height(index)
        return self.constant(index, name)

    def painted(self, index, name):
        """The size of the picture in an Image, which its fillMode may keep in proportion."""
        width, height = self.at(index, "width"), self.at(index, "height")
        mode = self.items[index].get("fillMode")
        if mode == 0:
            return width if name == "paintedWidth" else height
        wide, high = self.constant(index, "implicitWidth"), self.constant(index, "implicitHeight")
        if mode != 1 or not wide or not high:
            return self.constant(index, name)
        if name == "paintedWidth":
            return smallest(width, scale(height, wide / high))
        return smallest(height, scale(width, high / wide))

    def text_height(self, index):
        """A wrapping text's, from the widths at which it was measured."""
        steps = self.items[index]["heights"]
        if len(steps) == 1:
            return steps[0][1]
        width, height = self.at(index, "width"), self.variable("text")
        for number, (since, high) in enumerate(steps):
            low = compare("<=", since, width) if number else True
            if number + 1 == len(steps):
                self.require(either(negated(low), compare("=", height, high)))
                break
            until, after = steps[number + 1]
            # It was measured at whole widths, and changes somewhere between two of them.
            self.require(either(negated(both(low, compare("<=", width, until - 1))), compare("=", height, high)))
            self.require(either(negated(both(compare("<", until - 1, width), compare("<", width, until))),
                                compare("=", height, high), compare("=", height, after)))
        return height

    # ---- Bindings

    def expression(self, tree):
        if tree.get("op") in ("and", "or"):
            # In JS these give one of the two values: `a || b` is a, unless that is 0.
            first, second = tree["of"]
            a, b = self.expression(first), self.expression(second)
            return choose(self.condition(first), a, b) if tree["op"] == "or" else choose(self.condition(first), b, a)
        term = self.read(tree)
        if term is None or isinstance(term, (bool, tuple)):
            if self.defining:
                self.unread(self.defining[-1])
            return self.variable()
        return term

    def condition(self, tree):
        term = self.read(tree)
        if isinstance(term, tuple):
            return term[0]
        if isinstance(term, bool):
            return term
        if term is None:
            unknown = self.variable()
            return compare("<", 0.0, unknown)
        return negated(compare("=", term, 0.0))

    def read(self, tree):
        """A term; or a bool, or (the text of a condition,); or None for what it can't tell."""
        if "number" in tree:
            return float(tree["number"])
        if "item" in tree:
            return self.at(tree["item"], tree["property"])
        if "window" in tree:
            return "(to_real %s)" % ("W" if tree["window"] == "width" else "H")
        if "value" in tree:
            seen = [sample["values"][tree["value"]] for sample in self.samples]
            if any(value != seen[0] for value in seen):
                return None
            if isinstance(seen[0], str):
                return seen[0] != ""
            return seen[0] if isinstance(seen[0], bool) or seen[0] is None else float(seen[0])
        if "op" not in tree:
            return None
        op, of = tree["op"], tree["of"]
        if op == "if":
            return choose(self.condition(of[0]), self.expression(of[1]), self.expression(of[2]))
        if op in ("and", "or", "not", "<", "<=", ">", ">="):
            if op in ("and", "or", "not"):
                parts = [self.condition(part) for part in of]
                result = negated(parts[0]) if op == "not" else (both if op == "and" else either)(*parts)
            else:
                a, b = (self.expression(part) for part in of)
                result = compare(op[0].replace(">", "<") + op[1:], *((a, b) if op[0] == "<" else (b, a)))
            return result if isinstance(result, bool) else (result,)
        terms = [self.expression(part) for part in of]
        if op == "+":
            return add(*terms)
        if op == "-":
            return subtract(*terms)
        if op == "negate":
            return scale(terms[0], -1.0)
        if op == "*":
            a, b = terms if is_number(terms[1]) else terms[::-1]
            return scale(a, b) if is_number(b) else None
        if op == "/":
            if not is_number(terms[1]) or not terms[1]:
                return None
            # Exact: a rounded 1 / 55 would make 605 / 55 a little less than 11, which floor sees.
            return terms[0] / terms[1] if is_number(terms[0]) else "(/ %s %s)" % (terms[0], text(terms[1]))
        if op in ("max", "min"):
            return (largest if op == "max" else smallest)(*terms) if terms else None
        if op == "abs":
            return largest(terms[0], scale(terms[0], -1.0))
        shifted = {"floor": terms[0], "round": add(terms[0], 0.5), "ceil": scale(terms[0], -1.0)}[op]
        whole = float(math.floor(shifted)) if is_number(shifted) else "(to_real (to_int %s))" % shifted
        return scale(whole, -1.0) if op == "ceil" else whole

    # ---- Row, Column and Flow

    def positioned(self, index):
        """The children that a positioner places: those that are visible and have a size."""
        return [child for child in self.children[index] if self.items[child]["kind"] != "Repeater"
                and all(self.seen(child, "visible")) and all(self.seen(child, "width")) and all(self.seen(child, "height"))]

    def gridded(self, index):
        """Whether this knows the columns, if it is a Grid."""
        item = self.items[index]
        return item["kind"] != "Grid" or (item.get("columns", 0) >= 1 and not item.get("flow")
                                          and not item.get("layoutDirection") and "columns" not in item["varies"])

    def gap(self, index, axis):
        """The space between a positioner's children."""
        name = "columnSpacing" if axis == "x" else "rowSpacing"
        item = self.items[index]
        own = item["kind"] == "Grid" and (name in item["varies"] or item.get(name, -1.0) >= 0)
        return self.setting(index, name if own else "spacing")

    def grid(self, index, axis):
        """The size of each of a Grid's columns or rows."""
        item, size = self.items[index], SIDES[axis][0]
        columns, children = int(item["columns"]), self.positioned(index)
        if not children:
            return []
        if not item["read"]:
            count = columns if axis == "x" else math.ceil(item["cells"] / columns)
            return [self.at(children[0], size)] * count
        lines = [children[start::columns] for start in range(columns)] if axis == "x" else \
            [children[start:start + columns] for start in range(0, len(children), columns)]
        return [largest(*[self.at(child, size) for child in line]) for line in lines if line]

    def place(self, index):
        """Each child's (x, y)."""
        if index in self.solved:
            return self.solved[index]
        item = self.items[index]
        self.solved[index] = places = {}
        x, y = self.setting(index, "leftPadding"), self.setting(index, "topPadding")
        across, down = self.gap(index, "x"), self.gap(index, "y")
        children = self.positioned(index)
        if item["kind"] == "Grid":
            wide, high = self.grid(index, "x"), self.grid(index, "y")
            for number, child in enumerate(children):
                row, column = divmod(number, int(item["columns"]))
                places[child] = (add(x, *wide[:column], *[across] * column), add(y, *high[:row], *[down] * row))
            return places
        left, line = x, 0.0  # of the present line of a Flow: its height so far
        for number, child in enumerate(children):
            if item["kind"] == "Flow":
                width, height = self.at(child, "width"), self.at(child, "height")
                if number:
                    room = subtract(self.at(index, "width"), self.setting(index, "rightPadding"))
                    wraps = compare("<", room, add(x, width))
                    # Names, so that the terms don't double with each child.
                    x, y, line = (self.named("flow", term) for term in (
                        choose(wraps, left, x), choose(wraps, add(y, line, down), y),
                        choose(wraps, height, largest(line, height))))
                else:
                    line = height
                self.solved[(index, "bottom")] = add(y, line)
            places[child] = (x, y)
            if item["kind"] == "Column":
                y = add(y, self.at(child, "height"), down)
            else:
                x = add(x, self.at(child, "width"), across)
        return places

    def extent(self, index, axis):
        kind, size = self.items[index]["kind"], SIDES[axis][0]
        before, after = (self.setting(index, side + "Padding") for side in SIDES[axis][1:3])
        children = self.positioned(index)
        if not children:
            return add(before, after)
        if kind == "Flow":
            self.place(index)
            return add(self.solved[(index, "bottom")], after)
        sizes = self.grid(index, axis) if kind == "Grid" else [self.at(child, size) for child in children]
        if kind != "Grid" and (kind == "Row") != (axis == "x"):
            return add(before, after, largest(*sizes))
        if len(set(sizes)) == 1:
            inside = scale(sizes[0], float(len(sizes)))
        else:
            inside = add(*sizes)
        return add(before, after, scale(self.gap(index, axis), len(sizes) - 1.0), inside)

    # ---- Qt Quick Layouts

    def tracks(self, index, axis):
        """The children of each row (y) or column (x), or None if this doesn't know them."""
        item = self.items[index]
        inside = [child for child in self.children[index] if self.shown(child) and not self.items[child]["layout"]["ignored"]]
        if (set(item["varies"]) & {"columns", "rows", "flow", "layoutDirection"} or item.get("layoutDirection") or item.get("uniformCellSizes")
                or item.get("uniformCellWidths") or item.get("uniformCellHeights")
                or any(self.items[child]["layout"].get("placed") for child in inside)):
            return None
        if item["kind"] == "GridLayout":
            if item.get("flow") or item.get("columns", 0) < 1:
                return None
            columns = int(item["columns"])
            if axis == "x":
                return [track for track in (inside[start::columns] for start in range(columns)) if track]
            return [inside[start:start + columns] for start in range(0, len(inside), columns)]
        if (item["kind"] == "RowLayout") == (axis == "x"):
            return [[child] for child in inside]
        return [inside] if inside else []

    def spacing(self, index, axis):
        item = self.items[index]
        if item["kind"] == "GridLayout":
            return self.setting(index, "columnSpacing" if axis == "x" else "rowSpacing")
        return self.setting(index, "spacing")

    def margins(self, child, axis):
        margins = self.items[child]["layout"].get("margins", [0.0] * 4)
        return (margins[0], margins[2]) if axis == "x" else (margins[1], margins[3])

    def hints(self, child, axis):
        """A layout child's least, preferred and greatest size, without its margins. None is any size."""
        key = ("hints", child, axis)
        if key in self.solved:
            return self.solved[key]
        side = 0 if axis == "x" else 1
        size = SIDES[axis][0].capitalize()
        attached, seen = self.items[child]["layout"], self.seen(child, "hints")
        around = sum(self.margins(child, axis))

        def sizes(which):
            # Qt's have the margins in them.
            return [None if hint[which][side] is None else hint[which][side] - around for hint in seen]

        def sampled(which):
            values = [hint["fill"][side] for hint in seen] if which == "fill" else sizes(which)
            return values[0] if all(value == values[0] for value in values) else "varies"

        own = self.total(child, axis) if self.items[child]["kind"] in LAYOUTS and self.tracks(child, axis) is not None else None
        limits = []
        for which, name in ((0, "minimum"), (2, "maximum")):
            value = sampled(("min", None, "max")[which])
            if name + size in attached:
                limits.append(self.expression(attached[name + size]))
            elif own and name + size not in attached.get("explicit", []):
                limits.append(own[which])
            elif value == "varies":
                limits.append(self.variable("hint"))
            else:
                limits.append(None if value is None or value > 1e6 else value)
        least, greatest = limits

        implicit = self.seen(child, "implicit" + size)
        wanted = sizes("preferred")
        if "preferred" + size in attached:
            preferred = self.expression(attached["preferred" + size])
        elif sampled("preferred") != "varies" and wanted != implicit and wanted != [math.ceil(value) for value in implicit]:
            preferred = wanted[0]
        else:
            preferred = self.at(child, "implicit" + size)
            if is_number(preferred):
                preferred = float(math.ceil(preferred)) if wanted != implicit else preferred
            else:
                exact, preferred = preferred, self.variable("whole")
                self.require(both(compare("<=", exact, preferred), compare("<", preferred, add(exact, 1.0))))
        preferred = largest(preferred, 0.0 if least is None else least)
        if greatest is not None:
            preferred = smallest(preferred, greatest)
        if not sampled("fill"):
            least = greatest = preferred
        self.solved[key] = (0.0 if least is None else least, preferred, greatest)
        return self.solved[key]

    def boxes(self, index, axis):
        """Each track's least, preferred and greatest size, with its children's margins."""
        boxes = []
        for track in self.tracks(index, axis):
            hints = []
            for child in track:
                around = sum(self.margins(child, axis))
                hints.append([None if hint is None else add(hint, around) for hint in self.hints(child, axis)])
            least = largest(*[hint[0] for hint in hints])
            ends = [hint[2] for hint in hints if hint[2] is not None]
            greatest = largest(least, *ends) if ends else None
            preferred = largest(least, *[hint[1] for hint in hints])
            boxes.append((least, preferred if greatest is None else smallest(preferred, greatest), greatest))
        return boxes

    def total(self, index, axis):
        boxes = self.boxes(index, axis)
        gaps = scale(self.spacing(index, axis), max(0.0, len(boxes) - 1.0))
        return [None if any(box[which] is None for box in boxes) else add(gaps, *[box[which] for box in boxes])
                for which in range(3)]

    def solve(self, index, axis):
        """Shares out a layout's size among its tracks, as QGridLayoutRowData::calculateGeometries does."""
        if (index, axis) in self.solved:
            return
        self.solved[(index, axis)] = True
        tracks = self.tracks(index, axis)
        if not tracks:
            return
        boxes, spacing = self.boxes(index, axis), self.spacing(index, axis)
        room = subtract(self.at(index, SIDES[axis][0]), scale(spacing, len(tracks) - 1.0))
        room = self.named("room", room)
        least, preferred, greatest = (None if any(box[which] is None for box in boxes) else add(*[box[which] for box in boxes])
                                      for which in range(3))
        sizes = [self.variable("track") for _ in tracks]
        filled = compare("=", add(*sizes), room)
        if len(tracks) == 1:
            self.require(compare("=", sizes[0], largest(room, least)))
        else:
            grown, spread = self.variable("grown"), self.variable("spread")
            self.require(both(compare("<=", 0.0, grown), compare("<=", 0.0, spread)))
            small, between, large, more = [], [filled], [filled], [filled]
            for size, (low, wanted, high) in zip(sizes, boxes):
                small.append(compare("=", size, low))
                between += [compare("<=", low, size), compare("<=", size, wanted)]
                # Each grows in proportion to its preferred size, up to its greatest.
                if is_number(wanted):
                    size_now = add(wanted, scale(grown, wanted or 1.0))
                    large.append(compare("=", size, size_now if high is None else smallest(size_now, high)))
                else:
                    large += [compare("<=", wanted, size)] + ([] if high is None else [compare("<=", size, high)])
                if high is not None:
                    more.append(compare("=", size, add(high, scale(spread, high or 1.0))) if is_number(high)
                                else compare("<=", high, size))
            self.when(compare("<=", room, least), small)
            self.when(both(compare("<", least, room), compare("<=", room, preferred)), between)
            enough = compare("<", preferred, room)
            self.when(enough if greatest is None else both(enough, compare("<=", room, greatest)), large)
            if greatest is not None:
                self.when(both(enough, compare("<", greatest, room)), more)
        start = 0.0
        for track, size in zip(tracks, sizes):
            for child in track:
                self.fit(child, axis, start, size)
            start = self.named("start", add(start, size, spacing))

    def named(self, name, term):
        if is_number(term):
            return term
        variable = self.variable(name)
        self.require(compare("=", variable, term))
        return variable

    def when(self, condition, facts):
        for fact in facts:
            self.require(either(negated(condition), fact))

    def fit(self, child, axis, start, track):
        """A child's place in its track."""
        before, after = self.margins(child, axis)
        least, preferred, greatest = self.hints(child, axis)
        inside = subtract(track, before + after)
        size = largest(inside, least)
        size = size if greatest is None else smallest(size, greatest)
        size = self.named("cell", size)
        alignment = int(self.items[child]["layout"].get("alignment", 0))
        slack = subtract(inside, size)
        ends, middles, others = (0x2, 0x4, 0) if axis == "x" else (0x40, 0x80, 0x100)
        if alignment & others:
            position = self.variable("baseline")
        elif alignment & ends:
            position = add(start, before, slack)
        elif alignment & middles or (axis == "y" and not alignment & 0x20):
            position = add(start, before, scale(slack, 0.5))
        else:
            position = add(start, before)
        self.cells[(child, axis)] = (position, size)


# ---- What is checked

class Terms:
    """How a fault is stated for Z3; Numbers, for Qt's geometry."""

    def __init__(self, model):
        self.at = model.at
    less, both, either, plus = staticmethod(lambda a, b: compare("<", a, b)), staticmethod(both), staticmethod(either), staticmethod(add)


class Numbers:
    def __init__(self, sample):
        # Nothing is wrong with an item that isn't there: no comparison with a NaN is true.
        self.at = lambda index, name: float(sample["items"][index][name]) if sample["items"][index] else math.nan
    less, both, either, plus = (staticmethod(lambda a, b: a < b), staticmethod(lambda *all_: all(all_)),
                                staticmethod(lambda *any_: any(any_)), staticmethod(lambda *terms: sum(terms)))


def has_size(m, *items):
    return m.both(*[m.less(TOLERANCE, m.at(item, side)) for item in items for side in ("width", "height")])


def sticks_out(child, parent, axis):
    size = SIDES[axis][0]

    def fault(m):
        start = m.at(child, axis)
        return m.both(has_size(m, child, parent), m.either(
            m.less(start, -TOLERANCE),
            m.less(m.plus(m.at(parent, size), TOLERANCE), m.plus(start, m.at(child, size)))))
    return fault


def squeezed(item, size):
    return lambda m: m.less(m.plus(m.at(item, size), TOLERANCE), m.at(item, "implicit" + size.capitalize()))


def overlap(a, b):
    def beyond(m, first, second, axis, by):
        """Whether `first` ends more than `by` after `second` starts."""
        return m.less(m.plus(m.at(second, axis), by), m.plus(m.at(first, axis), m.at(first, SIDES[axis][0])))

    def leaves(m, inner, outer):
        faults = []
        for axis, (size, *_) in SIDES.items():
            faults.append(m.less(m.plus(m.at(inner, axis), TOLERANCE), m.at(outer, axis)))
            faults.append(m.less(m.plus(m.at(outer, axis), m.at(outer, size), TOLERANCE),
                                 m.plus(m.at(inner, axis), m.at(inner, size))))
        return m.either(*faults)

    def fault(m):
        return m.both(has_size(m, a, b),
                      *[beyond(m, first, second, axis, TOLERANCE) for axis in SIDES for first, second in ((a, b), (b, a))],
                      leaves(m, a, b), leaves(m, b, a))
    return fault


def name(items, index):
    item = items[index]
    where = "%s:%d" % (item["file"].split("/")[-1], item["line"]) if item.get("line") else "the window"
    label = item["type"] + (" " + item["id"] if "id" in item else "")
    if item["parent"] < 0:
        return "the window"
    # A component is used in many places: say which.
    user = item["parent"]
    while user >= 0 and items[user].get("file") in (None, item.get("file")):
        user = items[user]["parent"]
    inside = " (of %s)" % name(items, user) if "file" in item and user >= 0 else ""
    return "%s %s%s" % (where, label, inside)


def faults(model):
    """Each (what it says, the items, the fault), about what can be seen. A comment in the QML can allow one."""
    items = model.items
    shown = [model.shown(index) and item["kind"] != "Repeater" for index, item in enumerate(items)]
    for index, item in enumerate(items):
        if not shown[index] or item["parent"] < 0:
            continue
        may = item.get("may", "")
        # What a parent clips, it cuts off on purpose.
        inside = not items[item["parent"]]["clip"] and not may.startswith("stick out")
        for axis, way in (("x", "sideways"), ("y", "up or down")) if inside else ():
            yield "%s sticks out of %s %s" % (name(items, index), name(items, item["parent"]), way), \
                (index, item["parent"]), sticks_out(index, item["parent"], axis)
        if item["kind"] in ("Text", "Control") and not may.startswith("be smaller"):
            wraps = item["kind"] == "Text" and (item.get("wrapMode") or item.get("elide", 3) != 3 or item.get("fontSizeMode"))
            if not wraps:
                yield "%s is narrower than what is in it" % name(items, index), (index,), squeezed(index, "width")
            yield "%s is lower than what is in it" % name(items, index), (index,), squeezed(index, "height")
        behind = items[item["parent"]].get("background")  # which everything in a control may overlap
        siblings = [other for other in model.children[item["parent"]]
                    if other > index and shown[other] and behind not in (index, other)
                    and not may.startswith("overlap") and not items[other].get("may", "").startswith("overlap")]
        for other in siblings:
            yield "%s and %s overlap" % (name(items, index), name(items, other)), (index, other), overlap(index, other)


# ---- Z3 and Qt

class Failure(Exception):
    """Why nothing could be checked."""


class Solver:
    def __init__(self, path):
        self.process = subprocess.Popen([path, "-in", "-smt2"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def tell(self, lines):
        self.process.stdin.write("\n".join(lines) + "\n")

    def ask(self, question):
        """The answer, a line."""
        self.tell([question])
        self.process.stdin.flush()
        answer = self.process.stdout.readline().strip()
        if not answer or answer.startswith("(error"):
            raise Failure("Z3 answered %r to %s" % (answer, question[:300]))
        return answer

    def close(self):
        self.process.stdin.close()
        self.process.wait()

    def size(self):
        """The window's size in what it found."""
        return tuple(int(self.ask("(eval %s)" % side)) for side in "WH")


def environment(options, qml):
    """The program's command and its environment, with `qml` in place of its own QML."""
    env = dict(os.environ, QML_IMPORT_PATH=os.path.dirname(os.path.dirname(os.path.abspath(options.plugin))))
    for variable, _, path in (setting.partition("=") for setting in options.folder):
        env[variable] = os.path.abspath(path)
    program = [os.path.abspath(options.program)]
    if options.qml:
        program.append(os.path.abspath(qml))
    else:
        env["RB_LOAD_QML"] = os.path.abspath(qml)
    return program, env


def run(options, sizes=(), state=None, case=None):
    """The program's dump, with Qt's geometry at `sizes`, or at the size and in the state of a case."""
    with tempfile.TemporaryDirectory() as folder:
        out = os.path.join(folder, "layout.json")
        program, env = environment(options, case or options.dump)
        env.update(QT_QPA_PLATFORM="offscreen", VERIFY_SOURCE=options.source, VERIFY_SIZES=" ".join("%dx%d" % size for size in sizes), VERIFY_OUT=out,
                   VERIFY_STATES=os.path.abspath(options.states) if options.states else "", VERIFY_STATE=state or "")
        done = subprocess.run(program, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        if done.returncode or not os.path.exists(out):
            raise Failure("%s ended with %d and no layout:\n%s" % (options.program, done.returncode, done.stdout))
        with open(out) as file:
            return json.load(file)


def disagreements(model, solver, samples):
    """Where Qt's geometry doesn't satisfy the equations."""
    found = {}  # each with the first size it is so at
    for sample in samples:
        size = "%dx%d" % (sample["width"], sample["height"])
        solver.tell(["(push)", "(assert (= W %d))" % sample["width"], "(assert (= H %d))" % sample["height"]])
        names = {}
        for (index, prop), term in model.known.items():
            if not model.shown(index) or not sample["items"][index] or not sample["items"][index]["visible"]:
                continue
            seen = sample["items"][index][prop]
            what = "%s: %s is %g" % (name(model.items, index), prop, seen)
            near = both(compare("<=", seen - TOLERANCE, term), compare("<=", term, seen + TOLERANCE))
            if near is False:
                found.setdefault("%s, not %g" % (what, term), size)
            elif near is not True:
                label = "seen_%s_%d" % (prop, index)
                names[label] = what
                solver.tell(["(assert (! %s :named %s))" % (near, label)])
        answer = solver.ask("(check-sat)")
        if answer != "sat":
            core = solver.ask("(get-unsat-core)").strip("()").split()
            found.setdefault("these can't all be so: " + "; ".join(names[label] for label in core if label in names), size)
        solver.tell(["(pop)"])
    return ["at %s, %s" % (size, what) for what, size in found.items()]


def contradictions(solver, least, most):
    """Sizes at which nothing satisfies the equations, where they would prove anything."""
    steps = 12
    for i in range(steps + 1):
        for j in range(steps + 1):
            width, height = (low + (high - low) * k // steps for low, high, k in zip(least, most, (i, j)))
            solver.tell(["(push)", "(assert (= W %d))" % width, "(assert (= H %d))" % height])
            answer = solver.ask("(check-sat)")
            solver.tell(["(pop)"])
            if answer != "sat":
                return ["the equations have no solution at %dx%d" % (width, height)]
    return []


def remedy(solver, term, least, most):
    """What minimum size would rule a fault out, if one would."""
    if isinstance(term, bool):
        return ""
    enough = []
    solver.tell(["(push)", "(assert %s)" % term])
    for side, way, low, high in zip("WH", ("width", "height"), least, most):
        def rules_out(size):
            solver.tell(["(push)", "(assert (>= %s %d))" % (side, size)])
            answer = solver.ask("(check-sat)")
            solver.tell(["(pop)"])
            return answer == "unsat"
        if rules_out(high):
            while low < high:
                middle = (low + high) // 2
                low, high = (low, middle) if rules_out(middle) else (middle + 1, high)
            enough.append("%s of %d" % (way, high))
    solver.tell(["(pop)"])
    return "; a minimum %s would do" % " or ".join(enough) if enough else ""


def prove(options, dump, state=None):
    """What there is to say of the window in a state: the report's lines, whether it holds, and the
    counterexamples, each (state, size, what is wrong)."""
    model = Model(dump)
    asked = [(text_, fault, fault(Terms(model))) for text_, _, fault in faults(model)]
    least, most = dump["from"], dump["to"]
    bounds = ["(assert (<= %d %s %d))" % (low, side, high) for side, low, high in zip("WH", least, most)]
    lines = ["(set-option :produce-unsat-cores true)", "(set-option :timeout 20000)"] + model.lines + bounds
    if options.save:
        with open(options.save + ("." + state if state else ""), "w") as file:
            file.write("\n".join(lines) + "\n")
    solver = Solver(options.z3)
    solver.tell(lines)

    bad, found = [], []

    def shown_wrong(what, term, size):
        line = what + " at %dx%d" % size + remedy(solver, term, least, most)
        bad.append(line)
        found.append((state, size, what))

    if not state and not (dump["minimumWidth"] and dump["minimumHeight"]):
        bad.append("the window has no minimum size (minimumWidth and minimumHeight), so it can be too small for anything")
    wrong = contradictions(solver, least, most) + disagreements(model, solver, dump["samples"])
    # Faults that Qt shows itself, then those that Z3 finds a size for.
    open_, proved = [], 0
    for what, fault, term in asked:
        shows = next((sample for sample in dump["samples"] if fault(Numbers(sample))), None)
        if shows:
            shown_wrong(what, term, (shows["width"], shows["height"]))
            continue
        if term is False:
            proved += 1
            continue
        solver.tell(["(push)", "(assert %s)" % ("true" if term is True else term)])
        answer = solver.ask("(check-sat)")
        if answer == "unsat":
            proved += 1
        else:
            open_.append((what, fault, term, solver.size() if answer == "sat" else None))
        solver.tell(["(pop)"])

    # An item that comes and goes with the size has no equations for that.
    unproved = ["%s shows at some sizes and not at others, which this can't follow" % name(model.items, index)
                for index, item in enumerate(model.items)
                if any(model.shown_at(index)) and not model.shown(index) and model.shown(item["parent"])]
    sizes = sorted({size for *_, size in open_ if size})
    if sizes:
        again = run(options, sizes, state)
        if [item["type"] for item in again["items"]] != [item["type"] for item in model.items]:
            raise Failure("the window has other items when it is opened again, so nothing can be tried in it")
        wrong += [line for line in disagreements(model, solver, again["samples"]) if line not in wrong]
        tried = {(sample["width"], sample["height"]): Numbers(sample) for sample in again["samples"]}
    for what, fault, term, size in open_:
        if size and fault(tried[size]):
            shown_wrong(what, term, size)
        else:
            unproved.append(what + (" (it doesn't at %dx%d, the size Z3 suggested)" % size if size else " (Z3 gave up)"))
    solver.close()

    where = " in " + state if state else ""
    report = ["%s: %d items, windows from %dx%d to %dx%d: %d things proved, %d wrong, %d not proved"
              % (state or "as it opens", len(model.items), *least, *most, proved, len(bad), len(unproved))]
    for heading, lines in (("wrong", bad), ("not proved", unproved), ("Qt differs from the equations", wrong)):
        report += ["%s%s: %s" % (heading, where, line) for line in lines]
    if unproved or wrong:
        report += ["no equation%s for: %s's %s" % (where, name(model.items, index), prop)
                   for index, prop in model.free if model.shown(index)]
    return report, not (bad or unproved or wrong), found


# ---- Counterexamples that are kept

def replay(options, case):
    """A kept counterexample's dump, and each (what is wrong there now, the items)."""
    dump = run(options, case=case)
    sample = Numbers(dump["samples"][0])
    return dump, [(what, items) for what, items, fault in faults(Model(dump)) if fault(sample)]


def retry(options, case):
    """The report on a kept counterexample, and whether the window holds there now."""
    label = "case %s" % case.stem
    try:
        dump, wrong = replay(options, case)
    except Failure as failure:
        return ["wrong in %s: it can't be tried: %s" % (label, failure)], False, []
    size = "%dx%d" % (dump["samples"][0]["width"], dump["samples"][0]["height"])
    return ["%s: tried at %s: %s" % (label, size, "%d wrong" % len(wrong) if wrong else "holds")] + \
        ["wrong in %s: %s at %s" % (label, what, size) for what, _ in wrong], not wrong, []


def keep(options, found):
    """Writes a case for each state and size at which something is wrong. Returns what it did.

    What is wrong in several states is kept for the first of them only.
    """
    # `bazel run` starts this in a folder of its own, and says where the source is.
    folder = pathlib.Path(os.environ.get("BUILD_WORKSPACE_DIRECTORY", ""), options.cases)
    # The program's own path to a file, as seen from a case.
    beside = lambda path: pathlib.PurePath(os.path.relpath(path, options.cases)).as_posix()
    source = options.source
    if source.startswith("file://"):
        source = beside(urllib.request.url2pathname(source[len("file://"):]))
    places, seen = {}, set()
    for state, size, what in found:
        if what in seen:
            continue
        seen.add(what)
        places.setdefault((state, size), []).append(what)
    report = []
    for (state, size), wrong in places.items():
        case = folder / ("%s_%dx%d.qml" % (state or "opens", *size))
        if case.exists():
            report.append("already kept: %s" % case)
            continue
        folder.mkdir(parents=True, exist_ok=True)
        lines = ["import VerifyLayout", "", "// Kept by verify/layout/check.py. At this size this was wrong:"]
        lines += ["//   " + what for what in wrong]
        lines += ["LayoutCase {", "    source: %s" % json.dumps(source)]
        if state:
            lines += ["    states: %s" % json.dumps(beside(options.states)), "    state: %s" % json.dumps(state)]
        lines += ["    width: %d" % size[0], "    height: %d" % size[1], "}"]
        case.write_text("\n".join(lines) + "\n", newline="\n")
        # The window came to this size from others. A case opens it anew, so see that it shows there too.
        try:
            again = replay(options, case)[1]
        except Failure:
            case.unlink()
            raise
        if again:
            report.append("kept: %s" % case)
        else:
            case.unlink()
            report.append("not kept: %s would hold, as the fault shows only after other sizes" % case.name)
    return report or ["nothing to keep"]


def show(options, wanted):
    """Shows a kept counterexample on the screen, until its window is closed."""
    case = next((case for case in kept(options) if case.stem == wanted.removesuffix(".qml")), None)
    if not case:
        raise Failure("no case %s. There are: %s" % (wanted, ", ".join(case.stem for case in kept(options)) or "none"))
    _, wrong = replay(options, case)
    print("\n".join(what for what, _ in wrong) or "nothing is wrong there now", flush=True)
    program, env = environment(options, case)
    env["VERIFY_MARKS"] = " ".join(map(str, sorted({item for _, items in wrong for item in items})))
    env.pop("VERIFY_OUT", None)
    return subprocess.run(program, env=env).returncode


def kept(options):
    return sorted(pathlib.Path(options.cases).glob("*.qml")) if options.cases else []


def picture(dump):
    """What of a dump tells one state from another."""
    return [(item["type"], item.get("text")) for item in dump["items"]], \
        [[item and {key: item[key] for key in ("x", "y", "width", "height", "visible", "opacity")} for item in sample["items"]]
         for sample in dump["samples"]]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("program")
    for option in ("z3", "plugin", "dump", "source"):
        parser.add_argument("--" + option, required=True)
    parser.add_argument("--states", help="a QML file whose root is a LayoutStates")
    parser.add_argument("--folder", action="append", default=[], metavar="NAME=FOLDER",
                        help="run PROGRAM with this environment variable, a folder's absolute path")
    parser.add_argument("--qml", action="store_true", help="PROGRAM is Qt's qml tool")
    parser.add_argument("--save", help="keep the equations in this file")
    parser.add_argument("--cases", metavar="FOLDER", help="the counterexamples that were kept")
    parser.add_argument("--keep", action="store_true", help="keep what is found wrong in --cases")
    parser.add_argument("--show", metavar="CASE", help="only show this one of --cases, on the screen")
    options = parser.parse_args()
    if (options.keep or options.show) and not options.cases:
        parser.error("--keep and --show need --cases")

    def in_state(state):
        dump = run(options, state=state)
        report, holds, found = prove(options, dump, state)
        if picture(dump) == picture(opening):
            return report + ["wrong in %s: it looks just as the window opens, so it isn't a state of its own" % state], False, found
        return report, holds, found

    try:
        if options.show:
            return show(options, options.show)
        opening = run(options)
        if options.states and not opening["states"]:
            raise Failure("%s has no states: functions without parameters" % options.states)
        with concurrent.futures.ThreadPoolExecutor(4) as pool:
            results = [pool.submit(prove, options, opening)] + [pool.submit(in_state, state) for state in opening["states"]] + \
                [pool.submit(retry, options, case) for case in kept(options)]
            results = [result.result() for result in results]
        found = [counterexample for *_, some in results for counterexample in some]
        notes = keep(options, found) if options.keep else []
        if found and options.cases and not options.keep and "TEST_TARGET" in os.environ:
            notes.append("to keep what is wrong as a test: bazel run %s -- --keep" % os.environ["TEST_TARGET"])
    except Failure as failure:
        print("layout: %s" % failure)
        return 2
    for report, *_ in results:
        print("\n".join(report))
    if notes:
        print("\n".join(notes))
    return 0 if all(holds for _, holds, _ in results) else 1


if __name__ == "__main__":
    sys.exit(main())
