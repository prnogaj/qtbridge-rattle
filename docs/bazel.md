# Bazel rules

Rattle builds with Bazel, so the bridge does too. The rules are in [bazel/defs.bzl](../bazel/defs.bzl):

```python
load("//bazel:defs.bzl", "qml_layout_test", "qml_lint_test", "qml_module", "qml_test", "qml_verify", "rattle_qt_app", "rattle_qt_proved_app")
```

## rattle_qt_app

```python
rattle_qt_app(
    name = "viewer",
    cc_deps = ["//demos/common:qml"],             # more QML modules, or C/C++ libraries
    deps = ["@rattle//examples/ray_tracer/fast"], # more Rattle crates
    o3 = True,                                    # anything else goes to rattle_binary
)
```

A Qt Quick program whose `main` is Rattle's: `src/main.rt` and the rest of `src/`, with its QML from `qml/`.

| Attribute | |
|---|---|
| `name` | The program. |
| `uri` | Its QML module's URI. By default the package's last folder, so `load_module("<uri>")` loads `qml/Main.qml`. |
| `qml` | Its QML files and assets. By default everything under `qml/`. |
| `deps` | Rattle crates it uses, besides `std` and `qt`. |
| `cc_deps` | C and C++ libraries it links, besides the bridge: other `qml_module`s, for one. |
| `foreign_stack` | Bytes of stack for Qt, which runs on `main`'s stack under Rattle. Default `QT_FOREIGN_STACK`, 4 MiB, taken out of `ulimit -s`. |
| `**kwargs` | Passed on to Rattle's `rattle_binary`, such as `o3` or `visibility`. |

It makes `NAME_qml`, the program's QML module, and builds the program unproved: C calls into it, and Rattle proves only code that it alone calls. The crates the program uses keep their proofs, but an unproved build runs the reference code of an `asm fn` and not its machine code, so the ray tracer took twice as long in one ([troubleshooting.md](troubleshooting.md#slower-than-rattles-own-programs)).

## rattle_qt_proved_app

```python
rattle_qt_proved_app(name = "tally")
```

A Qt Quick program with a verdict, which C never calls: see [Programs with a verdict](proved-programs.md). It takes what `rattle_qt_app` does, and uses the `served` crate in place of `qt`. Its proofs are in `proofs/`. `axioms` lists other foreign functions whose contracts the verdict may assume, besides `served`'s, and `NAME.verdict.axioms` is the list of them all. `programs` lists programs that it runs with `served::Program`, which are built with it. Then `NAME` is a link to `NAME_app`, whose verdict is `NAME_app.verdict`.

## qml_module

```python
qml_module(
    name = "qml",
    srcs = glob(["qml/*.qml"]),
    strip_prefix = "qml",
    uri = "common",
    visibility = ["//visibility:public"],
)
```

QML files and assets, compiled into a program with Qt's `rcc`, under `qrc:/qt/qml/<uri, dots as slashes>/`. Its generated `qmldir` lists each top-level `.qml` file whose name starts with a capital as a type, so other QML can `import common` and use `PillButton`. A file with a `pragma Singleton` line is listed as a singleton, as `Theme` is. [demos/common](../demos/common/BUILD.bazel) is one, shared by both demos.

| Attribute | |
|---|---|
| `name` | The `cc_library` to link into a program, with `alwayslink`. |
| `uri` | The module's URI, such as `"common"` or `"demos.common"`. |
| `srcs` | `.qml` files, pictures and other assets of the package. |
| `strip_prefix` | A folder of the package that holds them, left out of their paths in the module. |

## qml_test

```python
qml_test(
    name = "life_test",
    size = "small",
    check = "tests/life_check.qml",
    program = ":life",
)
```

An `sh_test` that runs `program` offscreen with `check` in place of its own QML (`RB_LOAD_QML`). The check passes with `Qt.exit(0)` and fails with any other status. `scripts/check_with_rustc.sh` runs the same checks on the programs as rustc builds them.

## qml_verify

```python
qml_verify(
    name = "verify",
    modules = {"common": "//demos/common:qml"},
    program = ":life",
    states = "tests/life_states.qml",
)
```

Verifies a program's QML ([Verifying QML](verification.md)). `bazel test //demos/life:verify` runs its two tests: `verify_lint`, a `qml_lint_test`, and `verify_layout`, a `qml_layout_test`. It takes their arguments and gives each its own, except that `size` is `lint_size` and `layout_size`, both `small` by default.

## qml_lint_test

Runs qmllint with the Verify plugin over a package's QML: any warning fails it. It finds uses of the backend that its declarations don't allow, binding loops, and input that Tab can't reach or leave. It builds neither the program nor anything with Rattle's compiler. Use it alone for QML without a window of its own, as `demos/common` does.

| Attribute | |
|---|---|
| `srcs` | The QML files. By default all under `qml/` and `tests/`. |
| `backend` | The Rattle sources that declare the program's objects. By default all under `src/`. |
| `uri` | The program's module's URI, if it isn't the package's last folder. |
| `modules` | The other modules that the files import, each URI with its `qml_module`. |

## qml_layout_test

Proves that the program's window holds its layout at every size it can have: [Layout](verification.md#layout).

| Attribute | |
|---|---|
| `program` | The program. |
| `uri` | Its module's URI, if it isn't the package's last folder. |
| `states` | A QML file with [states](verification.md#states) to prove besides the one the window opens in. |
| `cases` | The folder of [counterexamples that were kept](verification.md#keeping-a-counterexample). By default `tests/layout`, which need not exist. |
| `folders` | Environment variables for the program, with the absolute paths of folders of the package, as `demos/tracer` has for its pictures. |
| `data` | The files in them. |

The first such test fetches Z3, about 30 MB, from its release on GitHub ([bazel/z3.bzl](../bazel/z3.bzl)).

## How Qt is found

[bazel/qt.bzl](../bazel/qt.bzl) is a module extension that makes the `@qt6` repository from an installed Qt:

- `QT6_DIR`, the Qt installation, as `~/Qt/6.12.1/gcc_64`. `scripts/setup_bazel.sh` writes it into `user.bazelrc` as `--repo_env=QT6_DIR=...`.
- With no `QT6_DIR`, the `qtpaths6` or `qtpaths` on `PATH`: the system's Qt.

`@qt6//:qt` gives the headers and links Core, Gui, Network, OpenGL, Qml, QmlModels and Quick, with an rpath to a Qt that isn't the system's. `@qt6//:qt_private` adds the private headers that the bridge's runtime needs, and `@qt6//:rcc` is the resource compiler. `@qt6//:moc`, `@qt6//:qmllint`, `@qt6//:qml` and `@qt6//:qmltestrunner` are those tools, and `@qt6//:qml_compiler` adds QtQmlCompiler, which [verify/](../verify)'s qmllint plugin builds on. `@qt6//:qt_layouts_private` adds the private headers of QtQuick and its layouts, for [verify/layout](../verify/layout).

To change Qt, run `scripts/setup_bazel.sh` again, as `QT6_DIR=~/Qt/6.13.0/gcc_64 scripts/setup_bazel.sh`.

## Settings

[.bazelrc](../.bazelrc) sets:

- `--norun_validations`: skips the proofs of Rattle's own crates that the programs use, which take hours for the ray tracer. `bazel test //...` still checks the proofs of this repo's crates. Pass `--run_validations` to check them all.
- `--incompatible_strict_action_env`, so a change to your shell's `PATH` doesn't rebuild everything.
- `--test_output=errors`.

`user.bazelrc` is yours, and Git ignores it.
