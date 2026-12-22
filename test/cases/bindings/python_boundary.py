#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The Python boundary: what may cross, and what happens when it may not.

* an array handed to Python is read-only -- the DLPack 1.0 flag says so and the NumPy view is not
  writeable -- so Python cannot write memory that a Camel value shares;
* a DLPack import that fails reports its real reason, leaves the capsule unconsumed so that its own
  destructor gives the memory back to the producer, and renames it to "used_dltensor" only when the
  import succeeded;
* nothing the host throws ends the interpreter: it arrives as a Python exception.

    python3 test/cases/bindings/python_boundary.py
"""

import ctypes
import gc
import os
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
CASES = HERE.parent
REPO = HERE.parents[3]

# The package is a source tree, not a build product, so its directory is spelled (see
# python_binding.py): it lives under `packaging/` of the repository root.
sys.path.insert(0, str(REPO / "packaging" / "pypi" / "camel-lang" / "src"))
os.environ.setdefault("CAMEL_HOME", str(REPO / "out" / "latest"))

import camel  # noqa: E402

sys.path.insert(0, str(CASES))
import python_binding as pb  # noqa: E402  (the DLPack structures and the capsule helpers)

try:
    import numpy
except ImportError:
    numpy = None


def check(condition, message):
    if not condition:
        print("FAIL", message)
        raise SystemExit(1)


_IsValid = ctypes.pythonapi.PyCapsule_IsValid
_IsValid.restype = ctypes.c_int
_IsValid.argtypes = [ctypes.py_object, ctypes.c_char_p]

_IsValidPointer = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_char_p)(
    ("PyCapsule_IsValid", ctypes.pythonapi)
)

_Destructor = ctypes.CFUNCTYPE(None, ctypes.c_void_p)
_Deleter = ctypes.CFUNCTYPE(None, ctypes.POINTER(pb.DLManagedTensor))
_keep = []


def producer_capsule(dtype, count=4, values=None, shape=None, strides=None, byte_offset=0):
    """A DLPack capsule the way a producer makes one: with a deleter, and a destructor that calls
    it when the capsule is dropped while still named "dltensor". Returns the capsule and the list
    that records every call of the deleter.

    `strides` is one step per dimension in elements and `byte_offset` is in bytes; a producer that
    hands over a view sets both. The buffer is always one run of c_float, so a test that uses a
    dtype with other widths only checks the layout and ownership, not the numbers.
    """
    calls = []
    if values is None:
        buffer = (ctypes.c_float * count)(*range(count))
    else:
        buffer = (ctypes.c_float * len(values))(*values)
        count = len(values)
    if shape is None:
        shape = (count,)
    shape_array = (ctypes.c_int64 * len(shape))(*shape)
    stride_array = (
        (ctypes.c_int64 * len(strides))(*strides) if strides is not None else None
    )
    managed = pb.DLManagedTensor()
    managed.dl_tensor.data = ctypes.cast(buffer, ctypes.c_void_p)
    managed.dl_tensor.device = pb.DLDevice(1, 0)
    managed.dl_tensor.ndim = len(shape)
    managed.dl_tensor.dtype = dtype
    managed.dl_tensor.shape = ctypes.cast(shape_array, ctypes.POINTER(ctypes.c_int64))
    if stride_array is not None:
        managed.dl_tensor.strides = ctypes.cast(stride_array, ctypes.POINTER(ctypes.c_int64))
    else:
        managed.dl_tensor.strides = None
    managed.dl_tensor.byte_offset = byte_offset
    deleter = _Deleter(lambda _self: calls.append("deleter"))
    managed.deleter = deleter
    address = ctypes.cast(ctypes.byref(managed), ctypes.c_void_p).value

    def destructor(capsule_pointer):
        if _IsValidPointer(capsule_pointer, b"dltensor"):
            managed.deleter(ctypes.byref(managed))

    callback = _Destructor(destructor)
    _keep.append((buffer, shape_array, stride_array, managed, deleter, callback))
    capsule = pb._PyCapsule_New(address, b"dltensor", ctypes.cast(callback, ctypes.c_void_p))
    return capsule, calls


def failure_of(call):
    try:
        call()
    except camel.CamelError as error:
        return error
    check(False, "the call was expected to raise a CamelError")


def main():
    boundary = camel.load(str(CASES / "python_boundary.cml"))
    rules = camel.load(str(CASES / "python_rules.cml"))

    # ---- what Python is given is read-only ----

    raw = boundary.session.call("python_boundary", "table", ())
    check(
        type(raw).__name__ == "PyCapsule" and _IsValid(raw, b"dltensor_versioned"),
        "an array comes back as a DLPack 1.0 capsule",
    )
    managed = pb.versioned_of(raw)
    check(managed.version.major == 1, "the capsule says it is DLPack 1.0")
    check(
        managed.flags & pb.DLPACK_FLAG_BITMASK_READ_ONLY,
        "and carries the READ_ONLY flag: Python may not write the table",
    )
    print("read-only:     the exported capsule is DLPack 1.0 with READ_ONLY set")

    if numpy is not None:
        first = boundary.table()
        check(list(first) == [1.0, 2.0, 3.0], "the table reads 1, 2, 3")
        check(not first.flags.writeable, "the NumPy view is not writeable")
        try:
            first[0] = 5.0
        except ValueError:
            pass
        else:
            check(False, "writing the view must raise")
        try:
            first.flags.writeable = True
        except ValueError:
            pass
        check(not first.flags.writeable, "the view cannot be made writeable again")
        second = boundary.table()
        check(list(second) == [1.0, 2.0, 3.0], "the next call still sees the table unchanged")
        # a consumer that predates DLPack 1.0 is given the legacy capsule; the wrapper marks it
        legacy = camel._as_python(boundary.session.call("python_boundary", "table", ()))
        check(not legacy.flags.writeable, "the array of the default path is read-only too")
        old = camel._CapsuleArray(boundary.session.call("python_boundary", "table", ()))
        capsule = old.__dlpack__()
        check(_IsValid(capsule, b"dltensor"), "an old consumer gets the legacy capsule")
        print("read-only:     the NumPy view is not writeable and the table survives a write attempt")

    # ---- a failed import says why and does not consume the capsule ----

    refused, calls = producer_capsule(pb.DLDataType(2, 8, 1))  # float8: Camel has no such array
    error = failure_of(lambda: rules.energy(refused))
    check("dtype" in str(error), f"the reason is the dtype, not a missing __dlpack__: {error}")
    check(
        _IsValid(refused, b"dltensor") and not _IsValid(refused, b"used_dltensor"),
        "a refused capsule keeps its name, so its destructor can return the memory",
    )
    check(calls == [], "nothing released the producer's memory yet")
    del refused, error
    gc.collect()
    check(calls == ["deleter"], f"dropping the capsule runs the producer's deleter once: {calls}")
    print("import:        a refused float8 capsule keeps its name; its deleter ran once")

    accepted, calls = producer_capsule(pb.DLDataType(2, 32, 1))
    check(rules.energy(accepted) == 14.0, "a float32 capsule imports (0+1+4+9)")
    check(
        _IsValid(accepted, b"used_dltensor") and not _IsValid(accepted, b"dltensor"),
        "an accepted capsule is renamed used_dltensor",
    )
    print("import:        an accepted capsule is renamed used_dltensor")

    # A strided capsule is copied, so the producer's memory is released as soon as the copy is
    # made rather than when the last Camel array that read it goes: there is no such sharing.
    strided, calls = producer_capsule(
        pb.DLDataType(2, 32, 1),
        values=[99.0, 1.0, 99.0, 2.0, 99.0, 3.0, 99.0],
        shape=(3,),
        strides=(2,),
        byte_offset=4,
    )
    check(rules.energy(strided) == 14.0, "a strided capsule imports 1, 2, 3 (energy 14)")
    check(
        _IsValid(strided, b"used_dltensor") and not _IsValid(strided, b"dltensor"),
        "a copied capsule is still consumed and renamed used_dltensor",
    )
    check(calls == ["deleter"], f"the copy released the producer's memory once: {calls}")
    print("import:        a strided capsule is copied and its producer memory released once")

    if numpy is not None:
        readonly = numpy.frombuffer(bytes(16), dtype=numpy.float32)
        message = str(failure_of(lambda: rules.energy(readonly)))
        check("must offer __dlpack__" not in message, f"a read-only array does offer it: {message}")
        check("BufferError" in message, f"the producer's own refusal is named: {message}")
        half = numpy.zeros(4, dtype=numpy.float16)
        check(rules.energy_f16(half) == 0.0, "a float16 array imports now (energy 0)")
        strided = numpy.arange(8, dtype=numpy.float32)[::2]
        check(
            rules.energy(strided) == 56.0,
            "a strided slice imports as a copied compact array (sum of squares 0, 2, 4, 6 = 56)",
        )
        print("import:        NumPy accepts float16 and a strided slice; refusals keep their reasons")

    # ---- nothing the host throws ends the interpreter ----

    probe = "\n".join(
        [
            "import os, sys",
            # The child gets the same package directory the parent imported, spelled once here so
            # the two cannot drift apart from a move again.
            f"sys.path.insert(0, {str(REPO / 'packaging' / 'pypi' / 'camel-lang' / 'src')!r})",
            f"os.environ['CAMEL_HOME'] = {os.environ['CAMEL_HOME']!r}",
            "import camel",
            "session = camel._camel.Session(entry_dir='a' * 100000)",
            "try:",
            "    session.call('python_rules', 'energy', ())",
            "except camel.CamelError as error:",
            "    print('raised', type(error).__name__)",
            "print('alive')",
        ]
    )
    done = subprocess.run([sys.executable, "-c", probe], capture_output=True, text=True)
    check(done.returncode == 0 and "alive" in done.stdout, f"the interpreter survived: {done}")
    print("host failure:  the interpreter survives a session on an impossible path")
    print("python boundary: PASS")


if __name__ == "__main__":
    main()
