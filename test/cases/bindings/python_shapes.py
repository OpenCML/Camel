#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The shapes the Python boundary accepts: a value enters a parameter only with the rank and
extents the parameter states.

* a two-dimensional array does not enter `f32[]`, even when its elements are contiguous f32;
* a one-dimensional array of another length does not enter `f32[3]`;
* `f32[2, ...]` takes any rank whose first dimension is 2, and `f32[...]` takes any rank;
* a refused argument is `ArgumentNotConvertible` and names both shapes, without reshaping;
* a transposed or reversed view is copied into a compact array, then its shape and its elements
  are read the same way as a compact argument's.

    python3 test/cases/bindings/python_shapes.py
"""

import ctypes
import os
import sys
from pathlib import Path

HERE = Path(__file__).resolve()
CASES = HERE.parent
REPO = HERE.parents[3]

# The package is a source tree, not a build product; see python_binding.py.
sys.path.insert(0, str(REPO / "packaging" / "pypi" / "camel-lang" / "src"))
os.environ.setdefault("CAMEL_HOME", str(REPO / "out" / "latest"))

import camel  # noqa: E402

sys.path.insert(0, str(CASES))
import python_binding as pb  # noqa: E402  (the DLPack structures and the capsule helpers)

_alive = []


def capsule(values, shape, strides=None, byte_offset=0):
    """An f32 DLPack capsule over a fresh buffer, compact unless `strides` names a view."""
    flat = [float(value) for value in values]
    buffer = (ctypes.c_float * len(flat))(*flat)
    dims = (ctypes.c_int64 * len(shape))(*shape)
    steps = (ctypes.c_int64 * len(strides))(*strides) if strides is not None else None
    managed = pb.DLManagedTensor()
    managed.dl_tensor.data = ctypes.cast(buffer, ctypes.c_void_p)
    managed.dl_tensor.device = pb.DLDevice(1, 0)  # kDLCPU
    managed.dl_tensor.ndim = len(shape)
    managed.dl_tensor.dtype = pb.DLDataType(2, 32, 1)  # kDLFloat, 32 bits, 1 lane
    managed.dl_tensor.shape = ctypes.cast(dims, ctypes.POINTER(ctypes.c_int64))
    managed.dl_tensor.strides = (
        ctypes.cast(steps, ctypes.POINTER(ctypes.c_int64)) if steps is not None else None
    )
    managed.dl_tensor.byte_offset = byte_offset
    managed.manager_ctx = None
    managed.deleter = ctypes.cast(None, ctypes.CFUNCTYPE(None, ctypes.POINTER(pb.DLManagedTensor)))
    _alive.append((buffer, dims, steps, managed))
    return pb._PyCapsule_New(ctypes.cast(ctypes.byref(managed), ctypes.c_void_p), b"dltensor", None)


def check(condition, message):
    if not condition:
        print("FAIL", message)
        raise SystemExit(1)


def refusal_of(call):
    try:
        call()
    except camel.CamelError as error:
        return error
    check(False, "the call was expected to raise a CamelError")


def main():
    rules = camel.load(str(CASES / "python_rules.cml"))
    shapes = camel.load(str(CASES / "python_shapes.cml"))

    # ---- a closed rank is part of the parameter type ----

    error = refusal_of(lambda: rules.energy(capsule(range(12), (3, 4))))
    expected = "argument 1 of energy: its shape is [3, 4], but the parameter expects f32[]"
    check(error.name == "ArgumentNotConvertible", f"the rank refusal is a conversion error: {error}")
    check(error.message == expected, f"the rank refusal names both shapes: {error.message}")
    print("rank:          a contiguous [3, 4] capsule is refused where f32[] is expected")
    print(f"report:        {expected}")

    # ---- a copied strided view is checked by its shape too ----

    error = refusal_of(lambda: rules.energy(capsule(range(12), (4, 3), strides=(1, 4))))
    expected = "argument 1 of energy: its shape is [4, 3], but the parameter expects f32[]"
    check(error.name == "ArgumentNotConvertible", f"the copied view's refusal is a conversion error: {error}")
    check(error.message == expected, f"the copied view's refusal names both shapes: {error.message}")
    print("transpose:     a copied [4, 3] transpose is refused where f32[] is expected")

    # ---- a stated extent is checked too ----

    error = refusal_of(lambda: shapes.row_length(capsule([1.0, 2.0, 3.0, 4.0], (4,))))
    expected = "argument 1 of row_length: its shape is [4], but the parameter expects f32[3]"
    check(error.name == "ArgumentNotConvertible", f"the extent refusal is a conversion error: {error}")
    check(error.message == expected, f"the extent refusal names both shapes: {error.message}")
    print("extent:        an f32[4] capsule is refused where f32[3] is expected")
    print(f"report:        {expected}")

    error = refusal_of(lambda: shapes.prefixed_length(capsule([1.0, 2.0, 3.0, 4.0], (3, 2))))
    check(
        "its shape is [3, 2], but the parameter expects f32[2, ...]" in error.message,
        f"the open-rank prefix is checked: {error.message}",
    )
    print("prefix:        an f32[3, 2] capsule is refused where f32[2, ...] is expected")

    # ---- what the declared shapes accept keeps reaching the function ----

    check(shapes.row_length(capsule([1.0, 2.0, 3.0], (3,))) == 3, "f32[3] accepts three elements")
    check(
        shapes.grid_length(capsule([float(i) for i in range(1, 7)], (2, 3))) == 2,
        "f32[2, 3] accepts a two-row grid",
    )
    check(
        shapes.prefixed_length(capsule([float(i) for i in range(1, 7)], (2, 3))) == 2,
        "f32[2, ...] accepts a rank-2 grid whose first dimension is 2",
    )
    check(
        shapes.open_length(capsule([float(i) for i in range(1, 7)], (2, 3))) == 2,
        "f32[...] accepts a rank-2 grid",
    )
    print("accept:        f32[3], f32[2, 3], f32[2, ...] and f32[...] reach their functions")

    # ---- a transpose and a reversed axis copy to the elements they address ----

    grid = [1.0, 2.0, 3.0, 4.0, 5.0, 6.0]

    def view(strides, byte_offset):
        # Every call consumes its capsule, so each position reads a fresh view over the same grid.
        return capsule(grid, (2, 3), strides=strides, byte_offset=byte_offset)

    check(shapes.grid_at(view((1, 2), 0), 0, 0) == 1.0, "the transposed view's [0, 0] is its first element")
    check(shapes.grid_at(view((1, 2), 0), 1, 2) == 6.0, "the transposed view's [1, 2] is its last element")
    check(shapes.grid_at(view((3, -1), 8), 0, 0) == 3.0, "the reversed axis starts at the row's last element")
    check(shapes.grid_at(view((3, -1), 8), 1, 2) == 4.0, "the reversed axis ends at the row's first element")
    print("strided:       a transpose and a reversed axis copy to the elements they address")

    print("python shapes: PASS")


if __name__ == "__main__":
    main()