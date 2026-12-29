#!/usr/bin/env python3
"""Writes what QML tools need to know of a program's backend: a qmldir and a .qmltypes file.

    qmltypes.py URI OUT_DIR SOURCE.rt...

It reads the `qt::qobject!` and `qt::gadget!` declarations of the sources, as the macros read
them, and writes OUT_DIR/qmldir and OUT_DIR/<uri>.qmltypes for the module URI. A class declared
`singleton` is the singleton of that name, which `expose()` registers at run time. Gadgets are
value types. qmllint, given OUT_DIR's parent as an import folder, then checks QML's use of them.

In a program with a verdict, it reads each `served::object!` declaration instead, and each call
`served::object(b"Name", b"members")` that gives the members in the text.

Classes made at run time with `Class::new`, and objects exposed with `Object::expose`, aren't
declarations, so they aren't here. A type this doesn't know is an error, not a guess.
"""

import os
import re
import sys

# Rattle's types as `QmlType` names them, here as C++ types: (name, is a pointer).
SCALARS = {
    "bool": ("bool", False),
    "i64": ("int", False),
    "i32": ("int", False),
    "f64": ("double", False),
    "String": ("QString", False),
    "Object": ("QObject", True),
    "Model": ("QAbstractItemModel", True),
}


class Error(Exception):
    pass


def strip_comments(text):
    """The text without // comments, keeping string literals and line breaks."""
    out, i = [], 0
    while i < len(text):
        if text.startswith("//", i):
            end = text.find("\n", i)
            i = len(text) if end < 0 else end
        elif text[i] == '"':
            end = i + 1
            while end < len(text) and text[end] != '"':
                end += 2 if text[end] == "\\" else 1
            out.append(text[i:end + 1])
            i = end + 1
        else:
            out.append(text[i])
            i += 1
    return "".join(out)


def balanced(text, start):
    """The index just past the bracket that closes the one at `start`."""
    pairs = {"{": "}", "(": ")", "[": "]", "<": ">"}
    stack = []
    for i in range(start, len(text)):
        c = text[i]
        if c in pairs and (c != "<" or stack):
            stack.append(pairs[c])
        elif stack and c == stack[-1]:
            stack.pop()
            if not stack:
                return i + 1
        elif c in ")}]" and stack:
            raise Error(f"unbalanced '{c}'")
    raise Error("unclosed bracket")


def split_top(text, sep=","):
    """Splits at `sep` outside brackets, dropping empty parts."""
    parts, depth, current = [], 0, []
    for c in text:
        if c in "{([<":
            depth += 1
        elif c in "})]>" and not (c == ">" and current and current[-1] in "-="):  # not -> or =>
            depth -= 1
        if c == sep and depth == 0:
            parts.append("".join(current))
            current = []
        else:
            current.append(c)
    parts.append("".join(current))
    return [p.strip() for p in parts if p.strip()]


def macro_blocks(text, name):
    """The bodies of each `name! { .. }` (or with parentheses), with or without a path."""
    for match in re.finditer(r"(?:\bqt::|\$crate::|(?<![\w:]))" + name + r"!\s*([{(])", text):
        start = match.start(1)
        yield text[start + 1:balanced(text, start) - 1]


def sections(body):
    """`word { .. }` pairs of a class's body, in order."""
    found, i = [], 0
    while True:
        match = re.compile(r"\s*(\w+)\s*\{").match(body, i)
        if not match:
            if body[i:].strip():
                raise Error(f"unexpected text: {body[i:].strip()[:40]!r}")
            return found
        end = balanced(body, match.end() - 1)
        found.append((match.group(1), body[match.end():end - 1]))
        i = end


NAMED = r"(\w+)(?:\s+as\s+(\w+))?"


def qml_name(match):
    return match.group(2) or match.group(1)


def parse_args(text):
    args = []
    for item in split_top(text):
        m = re.fullmatch(r"(\w+)\s*:\s*(.+)", item, re.S)
        if not m:
            raise Error(f"bad parameter {item!r}")
        args.append((m.group(1), m.group(2).strip()))
    return args


def parse_class(body, served=False):
    """The class of a `qobject!`, or of a `served::object!`, which starts with `mod name;` and may
    have `models` and `wake`."""
    m = re.match(r"\s*(singleton\s+)?(\w+)\s*\{", body)
    if not m:
        raise Error(f"bad qobject! {body.strip()[:40]!r}")
    end = balanced(body, m.end() - 1)
    if body[end:].strip():
        raise Error(f"text after the class: {body[end:].strip()[:40]!r}")
    cls = {"name": m.group(2), "singleton": bool(m.group(1)),
           "properties": [], "signals": [], "methods": []}
    models = []  # The runtime declares them after the other properties.
    for word, text in sections(body[m.end():end - 1]):
        if word == "wake" and served:
            continue
        for item in split_top(text):
            if word == "models" and served:
                mm = re.fullmatch(NAMED + r"\s*\{.*\}", item, re.S)
                if not mm:
                    raise Error(f"bad models entry {item!r}")
                models.append((qml_name(mm), "Model", False))
                continue
            if word in ("properties", "writable"):
                pm = re.fullmatch(NAMED + r"\s*:\s*(.+?)" + (r"\s*=>\s*\w+" if word == "writable" else ""), item, re.S)
                if not pm:
                    raise Error(f"bad {word} entry {item!r}")
                cls["properties"].append((qml_name(pm), pm.group(3).strip(), word == "writable"))
            elif word in ("signals", "methods"):
                cm = re.fullmatch(NAMED + r"\s*\((.*)\)\s*(?:->\s*(.+))?", item, re.S)
                if not cm or (word == "signals" and cm.group(4)):
                    raise Error(f"bad {word} entry {item!r}")
                ret = cm.group(4).strip() if cm.group(4) else None
                cls[word].append((qml_name(cm), parse_args(cm.group(3)), ret))
            else:
                raise Error(f"unknown section {word!r} of {cls['name']}")
    # Read-only properties come first, as the macro declares them, so the indexes match.
    cls["properties"].sort(key=lambda p: p[2])
    cls["properties"] += models
    return cls


def parse_gadget(body):
    m = re.fullmatch(r"\s*(\w+)\s*\{(.*)\}\s*", body, re.S)
    if not m:
        raise Error(f"bad gadget! {body.strip()[:40]!r}")
    fields = []
    for item in split_top(m.group(2)):
        fm = re.fullmatch(NAMED + r"\s*:\s*(.+)", item, re.S)
        if not fm:
            raise Error(f"bad field {item!r}")
        fields.append((qml_name(fm), fm.group(3).strip()))
    return {"name": m.group(1), "fields": fields}


SERVED = {"bool": "bool", "int": "i32", "double": "f64", "string": "String"}


def served_type(word, where):
    if word not in SERVED:
        raise Error(f"{where}: a served object has no type {word!r}")
    return SERVED[word]


def served_args(text, where):
    args = []
    for part in text.split(",") if text.strip() else []:
        words = part.split()
        if len(words) != 2:
            raise Error(f"bad parameter {part.strip()!r} of {where}")
        args.append((words[1], served_type(words[0], where)))
    return args


def served_objects(text):
    """The class of each `served::object(b"Name", b"int count; void add(int by)")`. The members may
    also be a constant of the same file."""
    constants = dict(re.findall(r'\bconst\s+(\w+)\s*:[^=;]*=\s*b"([^"\\]*)"\s*;', text))
    for call in re.finditer(r"\bserved::object\s*\(", text):
        m = re.compile(r'\s*b"(\w+)"\s*,\s*(?:b"([^"\\]*)"|(\w+))\s*,?\s*\)').match(text, call.end())
        if re.compile(r"\s*(\w+)::name\(\)").match(text, call.end()):
            continue  # The members are those of an `object!`.
        if not m or (m.group(3) and m.group(3) not in constants):
            raise Error('served::object takes b"Name", and b"members" or a constant of this file')
        cls = {"name": m.group(1), "singleton": True, "properties": [], "signals": [], "methods": []}
        models = []  # The runtime declares them after the other properties.
        for member in (constants[m.group(3)] if m.group(3) else m.group(2)).split(";"):
            where = f"{cls['name']}: {member.strip()!r}"
            pm = re.fullmatch(r"\s*(writable\s+)?(\w+)\s+(\w+)\s*", member)
            mm = re.fullmatch(r"\s*(\w+)\s+(\w+)\s*\((.*)\)\s*", member, re.S)
            if pm:
                cls["properties"].append((pm.group(3), served_type(pm.group(2), where), bool(pm.group(1))))
            elif mm:
                kind, name, args = mm.group(1), mm.group(2), served_args(mm.group(3), where)
                if kind == "model":
                    models.append((name, "Model", False))
                elif kind == "signal":
                    cls["signals"].append((name, args, None))
                else:
                    cls["methods"].append((name, args, None if kind == "void" else served_type(kind, where)))
            else:
                raise Error(f"bad member of {where}")
        cls["properties"] += models
        yield cls


def cpp_type(rattle, gadgets, where):
    base = rattle.split("::")[-1].strip()
    if base in SCALARS:
        return SCALARS[base]
    if base in gadgets:
        return (base, False)
    raise Error(f"{where}: no QML type for {rattle!r}: use bool, i64, i32, f64, String, Object, Model or a gadget")


def quote(text):
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


def typed(cpp):
    name, pointer = cpp
    return f"type: {quote(name)}" + ("; isPointer: true" if pointer else "")


def params(args, gadgets, where):
    return " ".join(
        f"Parameter {{ name: {quote(n)}; {typed(cpp_type(t, gadgets, where))} }}" for n, t in args)


def render(uri, classes, gadgets):
    lines = ["import QtQuick.tooling 1.2", "",
             "// Generated by scripts/qmltypes.py from the program's qobject! and gadget! declarations.",
             "", "Module {"]
    for g in gadgets.values():
        lines += ["    Component {", f"        file: {quote(g['file'])}", f"        name: {quote(g['name'])}",
                  '        accessSemantics: "value"']
        for index, (name, t) in enumerate(g["fields"]):
            cpp = cpp_type(t, gadgets, f"{g['name']}.{name}")
            lines.append(f"        Property {{ name: {quote(name)}; {typed(cpp)}; index: {index} }}")
        lines.append("    }")
    for c in classes:
        lines += ["    Component {", f"        file: {quote(c['file'])}", f"        name: {quote(c['name'])}",
                  '        accessSemantics: "reference"', '        prototype: "QObject"']
        if c["singleton"]:
            lines += [f'        exports: [{quote(uri + "/" + c["name"] + " 1.0")}]', "        isCreatable: false",
                      "        isSingleton: true", "        exportMetaObjectRevisions: [256]"]
        for index, (name, t, writable) in enumerate(c["properties"]):
            cpp = cpp_type(t, gadgets, f"{c['name']}.{name}")
            extra = "" if writable else "; isReadonly: true"
            lines.append(f"        Property {{ name: {quote(name)}; {typed(cpp)}; read: {quote(name)}; "
                         f"notify: {quote(name + 'Changed')}; index: {index}{extra} }}")
        for name, _, _ in c["properties"]:
            lines.append(f"        Signal {{ name: {quote(name + 'Changed')} }}")
        for name, args, _ in c["signals"]:
            body = params(args, gadgets, f"{c['name']}.{name}")
            lines.append(f"        Signal {{ name: {quote(name)}" + (f"; {body}" if body else "") + " }")
        for name, args, ret in c["methods"]:
            where = f"{c['name']}.{name}"
            parts = [f"name: {quote(name)}"]
            if ret:
                parts.append(typed(cpp_type(ret, gadgets, where)))
            body = params(args, gadgets, where)
            if body:
                parts.append(body)
            lines.append("        Method { " + "; ".join(parts) + " }")
        lines.append("    }")
    lines.append("}")
    return "\n".join(lines) + "\n"


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip().splitlines()[2].strip(), file=sys.stderr)
        return 2
    uri, out_dir, sources = argv[0], argv[1], argv[2:]
    classes, gadgets = [], {}
    try:
        for path in sources:
            with open(path, encoding="utf-8") as f:
                text = strip_comments(f.read())
            # The qt crate's own macro definitions aren't declarations.
            text = re.sub(r"macro_rules!\s*\w+\s*\{", "", text)
            for body in macro_blocks(text, "gadget"):
                if "$" in body:
                    continue
                g = parse_gadget(body)
                g["file"] = path
                gadgets[g["name"]] = g
            for body in macro_blocks(text, "qobject"):
                if "$" in body:
                    continue
                c = parse_class(body)
                c["file"] = path
                classes.append(c)
            for body in macro_blocks(text, "served::object"):
                c = parse_class(re.sub(r"^\s*mod\s+\w+\s*;", "", body), served=True)
                c["singleton"] = True
                c["file"] = path
                classes.append(c)
            for c in served_objects(text):
                c["file"] = path
                classes.append(c)
        names = [c["name"] for c in classes if c["singleton"]]
        if len(names) != len(set(names)):
            raise Error(f"a singleton declared twice: {sorted(names)}")
        text = render(uri, classes, gadgets)
    except (Error, OSError) as e:
        print(f"qmltypes.py: {e}", file=sys.stderr)
        return 1
    os.makedirs(out_dir, exist_ok=True)
    name = uri + ".qmltypes"
    with open(os.path.join(out_dir, name), "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    with open(os.path.join(out_dir, "qmldir"), "w", encoding="utf-8", newline="\n") as f:
        # QAbstractItemModel, a Model's type, is described by QtQml.Models.
        f.write(f"module {uri}\ntypeinfo {name}\ndepends QtQml.Models\n")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
