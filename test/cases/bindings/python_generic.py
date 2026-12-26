#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""A host calls a generic `export func`: the binding fixes its type arguments from the values.

A host call has no call expression to write type arguments in (design principles 13.3), so
`session.call` hands the runtime the types of the Python values -- a bool is `bool`, an int
`int`, a float `float`, a str `string`, an array of numeric scalars its element type and shape --
and the runtime builds the instance from the module's template on the spot, under the key the
compile-time instance of those types has (modules/units 7). A later call that fixes the same
type arguments, an array of another length included, uses the instance already there.

What is asserted:

* an int, a float, a str, a bool and an array cross into an instance each, and come back with the
  value the generic body makes of them (`id`, `add`, `count`);
* two arrays of different lengths fix the same type argument and select the same instance, as
  two calls of a Camel program do;
* `make` (its type parameter only in the result) and `only_int` given a str (its `when` does not
  hold) raise `camel.DiagnosticError` with the name, the code and the message of the diagnostic
  the compiler prints for a Camel call of the same declaration (`python_generic_err_*.cml`),
  reported at the declaration;
* the refused calls leave the module and its instances as they were: the calls that fit still
  run afterwards.

Run it with the interpreter whose extension module was built:

    python3 test/cases/bindings/python_generic.py
"""

import ctypes
import os
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
CASES = HERE.parent
REPO = HERE.parents[3]

sys.path.insert(0, str(REPO / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO)
INSTALL = str(Path(EXE).resolve().parents[1])
os.environ["CAMEL_HOME"] = INSTALL

# The extension module and libcamel are the ones beside that binary; the package is read from its
# directory in this tree, which is not a build product.
sys.path.insert(0, str(REPO / "packaging" / "pypi" / "camel-lang" / "src"))

import camel  # noqa: E402


# ---- the DLPack capsule an array crosses in as, so that no library is needed --


class DLDevice(ctypes.Structure):
    _fields_ = [("device_type", ctypes.c_int32), ("device_id", ctypes.c_int32)]


class DLDataType(ctypes.Structure):
    _fields_ = [("code", ctypes.c_uint8), ("bits", ctypes.c_uint8), ("lanes", ctypes.c_uint16)]


class DLTensor(ctypes.Structure):
    _fields_ = [
        ("data", ctypes.c_void_p),
        ("device", DLDevice),
        ("ndim", ctypes.c_int32),
        ("dtype", DLDataType),
        ("shape", ctypes.POINTER(ctypes.c_int64)),
        ("strides", ctypes.POINTER(ctypes.c_int64)),
        ("byte_offset", ctypes.c_uint64),
    ]


class DLManagedTensor(ctypes.Structure):
    pass


DLManagedTensor._fields_ = [
    ("dl_tensor", DLTensor),
    ("manager_ctx", ctypes.c_void_p),
    ("deleter", ctypes.CFUNCTYPE(None, ctypes.POINTER(DLManagedTensor))),
]

_PyCapsule_New = ctypes.pythonapi.PyCapsule_New
_PyCapsule_New.restype = ctypes.py_object
_PyCapsule_New.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p]

# The buffers, shapes and managed tensors a capsule points at must outlive it: the runtime adopts
# the memory, so nothing here may be collected while a Camel array still reads it.
_alive = []


def managed_capsule(flat, dtype, shape):
    """A DLPack capsule over a ctypes buffer, with no producer deleter."""
    shape_array = (ctypes.c_int64 * len(shape))(*shape)
    managed = DLManagedTensor()
    managed.dl_tensor.data = ctypes.cast(flat, ctypes.c_void_p)
    managed.dl_tensor.device = DLDevice(1, 0)  # kDLCPU
    managed.dl_tensor.ndim = len(shape)
    managed.dl_tensor.dtype = dtype
    managed.dl_tensor.shape = ctypes.cast(shape_array, ctypes.POINTER(ctypes.c_int64))
    managed.dl_tensor.strides = None
    managed.dl_tensor.byte_offset = 0
    managed.manager_ctx = None
    managed.deleter = ctypes.cast(None, ctypes.CFUNCTYPE(None, ctypes.POINTER(DLManagedTensor)))
    _alive.append((shape_array, managed))
    return _PyCapsule_New(ctypes.cast(ctypes.byref(managed), ctypes.c_void_p), b"dltensor", None)


def float32_capsule(flat):
    """A DLPack capsule over a ctypes buffer of f32, shaped [len]."""
    return managed_capsule(flat, DLDataType(2, 32, 1), (len(flat),))


def int32_capsule(flat):
    """A DLPack capsule over a ctypes buffer of i32, shaped [len]."""
    return managed_capsule(flat, DLDataType(0, 32, 1), (len(flat),))


def check(condition, message):
    if not condition:
        print("FAIL", message)
        raise SystemExit(1)


def declaration_line(name):
    """The line of `export func name::<` in the module this test measures."""
    text = (CASES / "python_generic.cml").read_text(encoding="utf-8")
    for number, line in enumerate(text.splitlines(), 1):
        if line.startswith(f"export func {name}::<"):
            return number
    raise AssertionError(f"no declaration of {name} in python_generic.cml")


def compile_refusal(case):
    """The diagnostic the compiler prints for a Camel call of the same declaration.

    The `python_generic_err_*.cml` cases import `python_generic` and call `make` / `only_int`
    the way no Camel program can succeed; the returned tuple is the diagnostic's name, its code
    and the short-format line it was printed on.
    """
    env = dict(os.environ, CAMEL_HOME=INSTALL)
    done = subprocess.run(
        [EXE, "--diag-format", "short", str(CASES / case)],
        capture_output=True,
        text=True,
        env=env,
        timeout=120,
    )
    check(done.returncode != 0, f"the compile-time call in {case} must be refused")
    output = done.stdout + done.stderr
    line = next((one for one in output.splitlines() if "(name=" in one), None)
    check(line is not None, f"no diagnostic line in the run of {case}: {output!r}")
    match = re.search(r"\(name=([^,]+), code=(0x[0-9A-Fa-f]+)\)", line)
    check(match is not None, f"the diagnostic line names its diagnostic: {line!r}")
    return match.group(1), match.group(2), line


def main():
    generic = camel.load(str(CASES / "python_generic.cml"))

    # ---- a value of each type fixes its own instance ----
    check(generic.id(7) == 7, f"id(7) is 7, not {generic.id(7)!r}")
    check(generic.id(2.5) == 2.5, f"id(2.5) is 2.5, not {generic.id(2.5)!r}")
    check(generic.id("ab") == "ab", f"id('ab') is 'ab', not {generic.id('ab')!r}")
    check(generic.id(True) is True, f"id(True) is True, not {generic.id(True)!r}")
    check(generic.add(2, 3) == 5, f"add(2, 3) is 5, not {generic.add(2, 3)!r}")
    check(generic.add(1.5, 2.25) == 3.75, f"add(1.5, 2.25) is 3.75, not {generic.add(1.5, 2.25)!r}")
    check(generic.add(2, 3) == 5, "a second add<int> call is 5 again")
    print(
        "values:        id<int>=7 id<float>=2.5 id<string>='ab' id<bool>=True "
        "add<int>=5 add<float>=3.75"
    )

    # One template, several element types: T of `xs: T[]` is the element type of the array.
    f32 = (ctypes.c_float * 4)(1.0, 2.0, 3.0, 4.0)
    i32 = (ctypes.c_int32 * 2)(7, 8)
    check(generic.count(float32_capsule(f32)) == 4, "count of an f32[4] is 4")
    check(generic.count(int32_capsule(i32)) == 2, "count of an i32[2] is 2")
    # The same type argument again, from an array of another length: an instance is keyed by its
    # type arguments (T = f32), not by the shape of the value that fixed them, so this call finds
    # the instance the f32[4] call built.
    check(
        generic.count(float32_capsule((ctypes.c_float * 6)(*range(6)))) == 6,
        "count of an f32[6] is 6",
    )
    print("arrays:        count<f32>=4 count<i32>=2 count<f32> again=6 (one instance per type)")

    # ---- a call no candidate takes is the compile-time diagnostic, at the declaration ----
    def refused(
        function, argument, case, fragments, same_message=False, suggestion=None, host_only=()
    ):
        try:
            getattr(generic, function)(argument)
        except camel.DiagnosticError as raised:
            name, code, line = compile_refusal(case)
            check(raised.name == name, f"{function}: the diagnostic is {name}, not {raised.name}")
            check(raised.code == code, f"{function}: the code is {code}, not {raised.code}")
            for fragment in fragments:
                check(
                    fragment in raised.message,
                    f"{function}: the message does not say {fragment!r}: {raised.message}",
                )
                check(
                    fragment in line,
                    f"{function}: the compile-time message does not say {fragment!r}: {line}",
                )
            for fragment in host_only:
                check(
                    fragment in raised.message,
                    f"{function}: the message does not say {fragment!r}: {raised.message}",
                )
            if suggestion is not None:
                check(
                    suggestion in raised.suggestion,
                    f"{function}: the help does not say {suggestion!r}: {raised.suggestion}",
                )
                check(
                    suggestion in line,
                    f"{function}: the compile-time help does not say {suggestion!r}: {line}",
                )
            if same_message:
                check(
                    raised.message in line,
                    f"{function}: the message is not the compile-time one: "
                    f"{raised.message!r} vs {line!r}",
                )
            check(
                raised.file.endswith("python_generic.cml"),
                f"{function}: the diagnostic is in the declaring module, not {raised.file!r}",
            )
            check(
                raised.line == declaration_line(function),
                f"{function}: the diagnostic is at its declaration (line "
                f"{declaration_line(function)}), not {raised.line}",
            )
            check(raised.column > 0, f"{function}: the column is a position: {raised.column}")
            print(
                f"refused:       camel.DiagnosticError name={raised.name} code={raised.code} "
                f"at {raised.file}:{raised.line}:{raised.column}: {raised.message}"
            )
        else:
            check(False, f"{function}({argument!r}) must raise: no candidate takes its types")

    # `make`'s reason clause says what a host call can say ("from the argument types"); the
    # compiler's clause goes on to advise an expected result or explicit `make::<...>` type
    # arguments, which a host call cannot write. The call description, the variable and the
    # signature suggested are the compile-time ones.
    refused(
        "make",
        1,
        "python_generic_err_underivable.cml",
        (
            "The generic function 'make' cannot be called with argument types (int)",
            "the type variable(s) T",
        ),
        suggestion="Signature: make: (x: int) => T",
        host_only=("cannot be determined from the argument types",),
    )
    # `only_int`'s whole message is the compile-time one: the call, the arguments and the
    # candidate with the condition it wrote.
    refused(
        "only_int",
        "a",
        "python_generic_err_when.cml",
        (
            "No candidate of 'only_int' applies to (string)",
            "every candidate's 'when' condition is false",
            "Candidates: only_int — when is_integer::<T>()",
        ),
        same_message=True,
    )

    # A value that is no Camel value fixes no type argument: the call is refused at the
    # declaration and says which argument has no type, rather than reading a type that is not
    # there.
    try:
        generic.id(None)
    except camel.DiagnosticError as raised:
        check(
            raised.name == "SemanticDiag::GenericArgumentsMismatch",
            f"id(None): the diagnostic is the generic one, not {raised.name}",
        )
        check(
            "argument 1 has no type" in raised.message,
            f"id(None): the message names the argument with no type: {raised.message}",
        )
        check(
            raised.line == declaration_line("id"),
            f"id(None): the diagnostic is at the declaration (line {declaration_line('id')}), not {raised.line}",
        )
        print(
            f"no type:       camel.DiagnosticError name={raised.name} code={raised.code} at "
            f"{raised.file}:{raised.line}:{raised.column}: {raised.message}"
        )
    else:
        check(False, "id(None) must raise: None is no Camel value and fixes no type argument")

    # ---- the refused calls reported and left the module usable ----
    check(generic.only_int(4) == 8, "only_int(4) is 8, and the module still runs after the refusals")
    check(generic.id(9) == 9, "id(9) is 9 after the refused calls")
    print("after:         only_int<int>=8 id<int>=9 (the refusals left the module as it was)")

    print("python generic: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
