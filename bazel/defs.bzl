"""Rules for Qt Quick programs with a Rattle backend."""

load("@rattle//bazel:rules.bzl", "rattle_binary")
load("@rules_cc//cc:cc_library.bzl", "cc_library")
load("@rules_shell//shell:sh_test.bzl", "sh_test")

def qml_test(name, program, check, **kwargs):
    """Tests a program through QML: runs it offscreen with `check` in place of its own QML.

    The check drives the program's objects and exits with Qt.exit(0) to pass, or another status
    to fail, as apps/hello/tests/hello_check.qml does.

    Args:
      name: the test.
      program: the program, a rattle_qt_app.
      check: a .qml file of this package.
      **kwargs: for sh_test, such as size or tags.
    """
    sh_test(
        name = name,
        srcs = [Label("//bazel:qml_test.sh")],
        args = ["$(rootpath %s)" % program, "$(rootpath %s)" % check],
        data = [program, check],
        **kwargs
    )

def qml_verify(name, program, uri = None, srcs = None, backend = None, modules = {}, states = None, cases = "tests/layout", folders = {}, data = [], lint_size = "small", layout_size = "small", **kwargs):
    """Verifies a program's QML: `bazel test :NAME` runs all of it.

    It makes two tests, and the test_suite NAME of both:

      - NAME_lint, a qml_lint_test: each use of the backend has the right type, no properties depend
        on each other in a loop, and Tab reaches all that takes input and gets stuck nowhere;
      - NAME_layout, a qml_layout_test: the window holds its layout at every size it can have.

    Args:
      name: the test_suite, such as "verify".
      program: the program, a rattle_qt_app or a rattle_qt_proved_app.
      uri: its QML module's URI, as the program has it.
      srcs: for qml_lint_test.
      backend: for qml_lint_test.
      modules: for qml_lint_test.
      states: for qml_layout_test.
      cases: for qml_layout_test.
      folders: for qml_layout_test.
      data: for qml_layout_test.
      lint_size: NAME_lint's size.
      layout_size: NAME_layout's size.
      **kwargs: for both tests, such as tags.
    """
    qml_lint_test(
        name = name + "_lint",
        size = lint_size,
        srcs = srcs,
        backend = backend,
        modules = modules,
        uri = uri,
        **kwargs
    )
    qml_layout_test(
        name = name + "_layout",
        size = layout_size,
        cases = cases,
        data = data,
        folders = folders,
        program = program,
        states = states,
        uri = uri,
        **kwargs
    )
    native.test_suite(
        name = name,
        tests = [name + "_lint", name + "_layout"],
    )

def qml_lint_test(name, uri = None, srcs = None, backend = None, modules = {}, **kwargs):
    """Runs qmllint, with the Verify plugin, over a package's QML. Any warning fails it.

    It needs neither the program nor Rattle's compiler. docs/verification.md says what it finds.

    Args:
      name: the test.
      uri: the program's QML module's URI. By default the package's last folder.
      srcs: the QML files. By default all under qml/ and tests/.
      backend: the program's Rattle sources, whose declarations give the types of its objects. By
        default all under src/, if there are any.
      modules: the other QML modules that the files import, each URI with its qml_module, as
        {"common": "//demos/common:qml"}.
      **kwargs: for sh_test, such as size or tags.
    """
    uri = uri or native.package_name().split("/")[-1]
    srcs = native.glob(["qml/**/*.qml", "tests/**/*.qml"], allow_empty = True) if srcs == None else srcs
    backend = native.glob(["src/**/*.rt"], allow_empty = True) if backend == None else backend
    if not srcs:
        fail("%s has no QML files to lint" % name)
    files = {
        module: native.package_relative_label(target).same_package_label(native.package_relative_label(target).name + "_files")
        for module, target in modules.items()
    }
    sh_test(
        name = name,
        srcs = [Label("//verify:lint.py")],
        args = ["--%s=$(rootpath %s)" % (option, label) for option, label in _LINT.items()] + [
            "'--module=%s $(rootpaths %s)'" % (module, label)
            for module, label in files.items()
        ] + (
            ["'--backend=%s %s'" % (uri, " ".join(["$(rootpath %s)" % source for source in backend]))] if backend else []
        ) + ["$(rootpath %s)" % src for src in srcs],
        data = list(_LINT.values()) + list(files.values()) + srcs + backend,
        **kwargs
    )

_LINT = {
    "qmllint": Label("@qt6//:qmllint"),
    "plugin": Label("//verify:qmllint_plugins"),
    "summarize": Label("//verify:summarize.sh"),
    "qmltypes": Label("//scripts:qmltypes.py"),
    "layout-types": Label("//verify/layout:plugins.qmltypes"),
}

def qml_layout_test(name, program, uri = None, states = None, cases = "tests/layout", folders = {}, data = [], **kwargs):
    """Proves that a program's window holds its layout at every size it can have.

    From the window's minimum size to its maximum (or 3840 x 2160), no item sticks out of its
    parent, no text or control is smaller than what is in it, and no siblings partly overlap.
    docs/verification.md says what that covers.

    Args:
      name: the test.
      program: the program, a rattle_qt_app or a rattle_qt_proved_app.
      uri: its QML module's URI, as the program has it.
      states: a .qml file of this package whose root is a LayoutStates: each of its functions puts
        the window into a state to prove too, besides the one it opens in.
      cases: a folder of this package for counterexamples, which the test tries again. It need not
        exist: `bazel run :NAME -- --keep` puts what is wrong there.
      folders: environment variables for the program that name folders of this package, such as
        {"PICTURES": "tests/pictures"}. They get absolute paths. `data` has the files in them.
      data: files that the program needs.
      **kwargs: for sh_test, such as size or tags.
    """
    uri = uri or native.package_name().split("/")[-1]
    files = [states] if states else []
    sh_test(
        name = name,
        srcs = [Label("//verify/layout:check.py")],
        args = _LAYOUT_ARGS + [
            "--folder=%s=%s/%s" % (variable, native.package_name(), folder)
            for variable, folder in folders.items()
        ] + ["--states=$(rootpath %s)" % file for file in files] + ["--cases=%s/%s" % (native.package_name(), cases), "--source=qrc:/qt/qml/%s/Main.qml" % uri.replace(".", "/"), "$(rootpath %s)" % program],
        data = _LAYOUT_DATA + [program] + files + native.glob([cases + "/*.qml"], allow_empty = True) + data,
        **kwargs
    )

_LAYOUT_DATA = [Label("//verify/layout:Dump.qml"), Label("//verify/layout:plugin"), Label("@z3//:bin/z3")]
_LAYOUT_ARGS = [
    "--z3=$(rootpath %s)" % _LAYOUT_DATA[2],
    "--dump=$(rootpath %s)" % _LAYOUT_DATA[0],
    "--plugin=$(rootpath %s)" % _LAYOUT_DATA[1],
]

# Bytes of stack for Qt, which runs under Rattle's main: the event loop, the QML engine, and the
# scene graph's renderer when it renders on the main thread. They come out of `ulimit -s`.
QT_FOREIGN_STACK = 4 * 1024 * 1024

def rattle_qt_app(name, uri = None, qml = None, deps = [], cc_deps = [], foreign_stack = QT_FOREIGN_STACK, **kwargs):
    """A Qt Quick program whose main() is Rattle's: src/main.rt, with its QML in qml/.

    Its `main` sets up objects with the `qt` crate (//qt), then loads the QML that this builds into
    it and runs the event loop:

        fn main() -> u8 {
            let app = qt::App::new();
            // classes, objects, expose
            if !app.load_module("hello") {
                return 1;
            }
            app.run()
        }

    Foreign code calls into it, so it is built unproved.

    Args:
      name: the program.
      uri: its QML module's URI, so the URL of qml/Main.qml is qrc:/qt/qml/<uri, dots as slashes>/Main.qml.
        By default the package's last folder.
      qml: its QML files and assets. By default everything under qml/. NAME_qml builds them.
      deps: the Rattle crates it uses, besides std and qt.
      cc_deps: the C and C++ libraries it calls, besides the bridge.
      foreign_stack: bytes of stack for Qt (see QT_FOREIGN_STACK).
      **kwargs: for rattle_binary, such as o3.
    """
    module = name + "_qml"
    qml_module(
        name = module,
        srcs = native.glob(["qml/**"]) if qml == None else qml,
        strip_prefix = "qml",
        uri = uri or native.package_name().split("/")[-1],
        visibility = kwargs.get("visibility"),
    )
    rattle_binary(
        name = name,
        cc_deps = [Label("//:bridge"), ":" + module] + cc_deps,
        deps = [Label("@rattle//library/std"), Label("//qt")] + deps,
        foreign_stack = foreign_stack,
        proved = False,
        **kwargs
    )

def rattle_qt_proved_app(name, uri = None, qml = None, deps = [], cc_deps = [], axioms = [], programs = [], foreign_stack = QT_FOREIGN_STACK, **kwargs):
    """A Qt Quick program with a verdict: src/main.rt, with its proofs in proofs/ and QML in qml/.

    C never calls it. Its `main` asks for events with the `served` crate (//qt/served), as
    apps/tally does. The contracts of that crate's C functions are the verdict's axioms, and
    NAME.verdict.axioms lists them.

    Args:
      name: the program.
      uri: its QML module's URI, as for rattle_qt_app.
      qml: its QML files and assets, as for rattle_qt_app.
      deps: the Rattle crates it uses, besides std and served.
      cc_deps: the C and C++ libraries it calls, besides the bridge.
      axioms: paths of other foreign functions whose contracts the verdict may assume.
      programs: programs that it runs with `served::Program`, which are built with it. The path
        of one from this package, such as "render/render", is the path to run it by. With these, NAME
        is a link to NAME_app, and so the verdict is NAME_app.verdict.
      foreign_stack: bytes of stack for what Qt does on the program's own stack, as it is set up.
      **kwargs: for rattle_binary.
    """
    module = name + "_qml"
    qml_module(
        name = module,
        srcs = native.glob(["qml/**"]) if qml == None else qml,
        strip_prefix = "qml",
        uri = uri or native.package_name().split("/")[-1],
        visibility = kwargs.get("visibility"),
    )
    if programs:
        _with_programs(
            name = name,
            app = name + "_app",
            programs = programs,
            visibility = kwargs.get("visibility"),
        )
        name += "_app"
    rattle_binary(
        name = name,
        axioms = ["served"] + axioms,
        cc_deps = [Label("//:bridge"), ":" + module] + cc_deps,
        deps = [Label("@rattle//library/std"), Label("//qt/served")] + deps,
        foreign_stack = foreign_stack,
        **kwargs
    )

def _with_programs_impl(ctx):
    link = ctx.actions.declare_file(ctx.label.name)
    ctx.actions.symlink(output = link, target_file = ctx.executable.app, is_executable = True)
    return [DefaultInfo(executable = link, runfiles = ctx.runfiles([ctx.executable.app] + ctx.files.programs))]

_with_programs = rule(
    implementation = _with_programs_impl,
    doc = "A program under another name, with the programs that it runs. It finds them beside itself.",
    attrs = {
        "app": attr.label(executable = True, cfg = "target", mandatory = True),
        "programs": attr.label_list(allow_files = True, cfg = "target"),
    },
    executable = True,
)

def _alias(src, strip_prefix):
    if strip_prefix and src.startswith(strip_prefix + "/"):
        return src[len(strip_prefix) + 1:]
    return src

def qml_module(name, uri, srcs, strip_prefix = "", visibility = None):
    """QML files and their assets, built into the program under qrc:/qt/qml/<uri, dots as slashes>/.

    The program loads its window with rb_app_load(S("qrc:/qt/qml/<path>/Main.qml")). A generated
    qmldir lists each top-level .qml file whose name starts with a capital as a type, so other QML
    can also `import <uri>`. A file with a `pragma Singleton` line is listed as a singleton.

    Args:
      name: the cc_library to link into the program. NAME_files has its files.
      uri: the module's URI, such as "life" or "demos.life".
      srcs: files of this package: .qml files, images and other assets.
      strip_prefix: a folder of this package that holds them, such as "src", which is left out of
        their paths in the module.
      visibility: the cc_library's visibility.
    """
    path = uri.replace(".", "/")
    entries = [(src, _alias(src, strip_prefix)) for src in srcs]
    types = [
        (src, "%s 1.0 %s" % (alias[:-len(".qml")], alias))
        for src, alias in entries
        if alias.endswith(".qml") and "/" not in alias and alias[0].isupper()
    ]

    gen = name + "_rcc"
    qmldir = gen + "/qmldir"
    qrc = gen + "/module.qrc"
    cpp = gen + ".cpp"
    files = ['<file alias=\\"qmldir\\">$$PWD/$(location %s)</file>' % qmldir] + [
        '<file alias=\\"%s\\">$$PWD/$(location %s)</file>' % (alias, src)
        for src, alias in entries
    ]
    native.genrule(
        name = gen,
        srcs = srcs,
        outs = [qmldir, qrc, cpp],
        tools = ["@qt6//:rcc"],
        cmd = " && ".join([
            "export LC_ALL=C.UTF-8",
            "printf '%%s\\n' 'module %s' > $(location %s)" % (uri, qmldir),
        ] + [
            "{ grep -q '^pragma Singleton' $(location %s) && printf 'singleton '; printf '%%s\\n' '%s'; } >> $(location %s)" % (src, line, qmldir)
            for src, line in types
        ] + [
            "printf '%%s\\n' %s > $(location %s)" % (
                " ".join(['"%s"' % line for line in ['<RCC><qresource prefix=\\"/qt/qml/%s\\">' % path] + files + ["</qresource></RCC>"]]),
                qrc,
            ),
            "$(location @qt6//:rcc) --name %s --output $(location %s) $(location %s)" % (name, cpp, qrc),
        ]),
    )
    # For qml_lint_test, where another package's QML imports this.
    native.filegroup(
        name = name + "_files",
        srcs = srcs,
        visibility = visibility,
    )
    cc_library(
        name = name,
        srcs = [cpp],
        alwayslink = True,
        visibility = visibility,
        deps = ["@qt6//:qt"],
    )
