"""Finds Z3, the solver that //verify/layout proves with, as @z3//:bin/z3.

Its Linux release needs a newer glibc than most systems have; its Python wheel's program doesn't.
"""

_VERSION = "5.5.0"
_URL = "https://github.com/Z3Prover/z3/releases/download/z3-{v}/z3_solver-{v}.0-py3-none-manylinux_2_27_x86_64.whl"
_SHA256 = "fd14a8733748c4e5a6f8aa458ab592753436c97ee0900a17bcfd6f618bc7d060"

def _z3_repository_impl(rctx):
    rctx.download_and_extract(url = _URL.format(v = _VERSION), sha256 = _SHA256, type = "zip")
    rctx.symlink("z3_solver-%s.0.data/data/bin/z3" % _VERSION, "bin/z3")
    rctx.execute(["chmod", "+x", "bin/z3"])
    rctx.file("BUILD.bazel", 'exports_files(["bin/z3"])\n')

_z3_repository = repository_rule(implementation = _z3_repository_impl)

def _z3_impl(_mctx):
    _z3_repository(name = "z3")

z3 = module_extension(implementation = _z3_impl)
