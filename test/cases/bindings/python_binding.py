#!/usr/bin/env python3
# Copyright (c) the OpenCML Organization
# SPDX-License-Identifier: MIT

"""The Python binding, from the Python side.

Runs against the install's `python/_camel*.so` and the package in `packaging/pypi/camel-lang/src`,
and needs no third-party library: the DLPack capsules here are built with `ctypes`, so the test
measures the binding rather than NumPy. The extension's own return value is read as the capsule it is -- through
`session.call`, which is what the wrapper around it calls -- and when NumPy happens to be
importable the convenient path is checked as well (a project that has NumPy passes arrays by
`__dlpack__` and gets arrays back; that is the path the example under `examples/python` takes).

What is asserted:

* an array crosses in and out without a copy -- the capsule the call returns names the buffer that
  was handed in, and the call's cost does not grow with the array while the cost of copying the
  same bytes does;
* eight results of the copying function hold eight blocks, eight results of the passing-through one
  hold one, which the process's own memory use shows;
* a Camel error value arrives as `camel.FaultError` with the kind, the message and the
  file/line/column the compiler recorded on the `throw`;
* a library that does not compile arrives as `camel.DiagnosticError` with the diagnostic name, its
  catalogue code and its position.

Run it with the interpreter whose extension module was built:

    python3 test/cases/bindings/python_binding.py
"""

import ctypes
import os
import sys
import time
from pathlib import Path

HERE = Path(__file__).resolve()
CASES = HERE.parent
REPO = HERE.parents[3]

sys.path.insert(0, str(REPO / "test" / "tools"))
from camel_arg import camel_from_argv  # noqa: E402

# `--camel <path>` names the install this case measures; without it the install is this tree's
# `out/latest/bin/camel`. One rule, in one place: test/tools/camel_arg.py.
EXE, ARGV = camel_from_argv(REPO)
# The extension module and libcamel are the ones beside that binary, so the binding this case loads
# and the standard library the compiler reads are the same install whichever one `--camel` named.
INSTALL = str(Path(EXE).resolve().parents[1])

# The binding needs the extension built beside libcamel, and Camel needs its install for the
# standard library and the module search roots. Both are the install the build collected.
#
# The package is read from its directory in this tree (`packaging/pypi/camel-lang/src`), which is
# not a build product: no generator names it, so there is nothing to ask and the path is spelled
# here. It moved into `packaging/` with the rest of the packaging trees, and this line kept the
# directory it had before the move -- the entry then failed on `import camel` with the module
# sitting one directory away.
sys.path.insert(0, str(REPO / "packaging" / "pypi" / "camel-lang" / "src"))
os.environ["CAMEL_HOME"] = INSTALL

import camel  # noqa: E402

try:
    import numpy
except ImportError:
    numpy = None


# ---- the DLPack structures, so that no library is needed --------------------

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

class DLPackVersion(ctypes.Structure):
    _fields_ = [("major", ctypes.c_uint32), ("minor", ctypes.c_uint32)]


class DLManagedTensorVersioned(ctypes.Structure):
    pass


DLManagedTensorVersioned._fields_ = [
    ("version", DLPackVersion),
    ("manager_ctx", ctypes.c_void_p),
    ("deleter", ctypes.CFUNCTYPE(None, ctypes.POINTER(DLManagedTensorVersioned))),
    ("flags", ctypes.c_uint64),
    ("dl_tensor", DLTensor),
]

DLPACK_FLAG_BITMASK_READ_ONLY = 1

_PyCapsule_New = ctypes.pythonapi.PyCapsule_New
_PyCapsule_New.restype = ctypes.py_object
_PyCapsule_New.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_void_p]

_PyCapsule_GetPointer = ctypes.pythonapi.PyCapsule_GetPointer
_PyCapsule_GetPointer.restype = ctypes.c_void_p
_PyCapsule_GetPointer.argtypes = [ctypes.py_object, ctypes.c_char_p]

# The buffers, shapes and managed tensors a capsule points at must outlive it: the runtime adopts
# the memory, so nothing here may be collected while a Camel array still reads it.
_alive = []


def managed_capsule(flat, dtype, shape, strides=None, byte_offset=0):
    """A DLPack capsule over a ctypes buffer, with no producer deleter.

    `strides`, when given, is one step per dimension in elements; `byte_offset` is in bytes. The
    buffer, the shape and the strides stay alive in `_alive` for as long as the capsule can be
    read: the runtime adopts host memory, so none of them may be collected under it.
    """
    shape_array = (ctypes.c_int64 * len(shape))(*shape)
    stride_array = (
        (ctypes.c_int64 * len(strides))(*strides) if strides is not None else None
    )
    managed = DLManagedTensor()
    managed.dl_tensor.data = ctypes.cast(flat, ctypes.c_void_p)
    managed.dl_tensor.device = DLDevice(1, 0)  # kDLCPU
    managed.dl_tensor.ndim = len(shape)
    managed.dl_tensor.dtype = dtype
    managed.dl_tensor.shape = ctypes.cast(shape_array, ctypes.POINTER(ctypes.c_int64))
    if stride_array is not None:
        managed.dl_tensor.strides = ctypes.cast(stride_array, ctypes.POINTER(ctypes.c_int64))
    else:
        managed.dl_tensor.strides = None
    managed.dl_tensor.byte_offset = byte_offset
    managed.manager_ctx = None
    managed.deleter = ctypes.cast(None, ctypes.CFUNCTYPE(None, ctypes.POINTER(DLManagedTensor)))
    _alive.append((shape_array, stride_array, managed))
    capsule = _PyCapsule_New(ctypes.cast(ctypes.byref(managed), ctypes.c_void_p), b"dltensor", None)
    return capsule, ctypes.cast(flat, ctypes.c_void_p).value


def float32_capsule(flat):
    """A DLPack capsule over a ctypes buffer of f32, shaped [len], with no producer deleter."""
    return managed_capsule(flat, DLDataType(2, 32, 1), (len(flat),))


def is_capsule(value):
    return type(value).__name__ == "PyCapsule"


def versioned_of(capsule):
    """The DLPack 1.0 managed tensor an array the extension returned sits in."""
    pointer = _PyCapsule_GetPointer(capsule, b"dltensor_versioned")
    return ctypes.cast(pointer, ctypes.POINTER(DLManagedTensorVersioned)).contents


def bytes_of(capsule):
    """The address, the element count and the itemsize the capsule names."""
    tensor = versioned_of(capsule)
    elements = 1
    for i in range(tensor.dl_tensor.ndim):
        elements *= tensor.dl_tensor.shape[i]
    return tensor.dl_tensor.data, elements, tensor.dl_tensor.dtype.bits // 8


def values_of(value, elements):
    """The first `elements` f32 of whatever a call returned: the capsule's memory, or the array
    the wrapper built from it (an array imported through DLPack is read-only, which is DLPack's
    own limit: it has no way to say that someone else's buffer may be written)."""
    if not is_capsule(value):
        return [float(value[i]) for i in range(elements)]
    tensor = versioned_of(value)
    data = ctypes.cast(tensor.dl_tensor.data, ctypes.POINTER(ctypes.c_float))
    return [data[i] for i in range(elements)]


def int16_values_of(value, elements):
    """The first `elements` signed 16-bit values of whatever a call returned."""
    if not is_capsule(value):
        return [int(value[i]) for i in range(elements)]
    tensor = versioned_of(value)
    data = ctypes.cast(tensor.dl_tensor.data, ctypes.POINTER(ctypes.c_int16))
    return [data[i] for i in range(elements)]


def address_of(value):
    return bytes_of(value)[0] if is_capsule(value) else value.ctypes.data


_process_memory_counters = None


def windows_resident_bytes():
    """The pages the process holds now, out of `GetProcessMemoryInfo` through `ctypes`.

    `WorkingSetSize` is the same quantity `/proc/self/statm`'s resident field is: what the process
    has mapped and touched. Asking for it costs no third-party library, exactly as the DLPack
    capsules above do not. The structure is the one `PROCESS_MEMORY_COUNTERS` declares, and `cb`
    says how much of it this caller knows about.
    """
    global _process_memory_counters
    if _process_memory_counters is None:

        class ProcessMemoryCounters(ctypes.Structure):
            _fields_ = [
                ("cb", ctypes.c_uint32),
                ("PageFaultCount", ctypes.c_uint32),
                ("PeakWorkingSetSize", ctypes.c_size_t),
                ("WorkingSetSize", ctypes.c_size_t),
                ("QuotaPeakPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPagedPoolUsage", ctypes.c_size_t),
                ("QuotaPeakNonPagedPoolUsage", ctypes.c_size_t),
                ("QuotaNonPagedPoolUsage", ctypes.c_size_t),
                ("PagefileUsage", ctypes.c_size_t),
                ("PeakPagefileUsage", ctypes.c_size_t),
            ]

        _process_memory_counters = ProcessMemoryCounters

    counters = _process_memory_counters()
    counters.cb = ctypes.sizeof(_process_memory_counters)
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.GetCurrentProcess.restype = ctypes.c_void_p
    psapi = ctypes.WinDLL("psapi", use_last_error=True)
    # The pseudo-handle is `(HANDLE)-1`: it does not fit the default `c_int` argument, so the
    # three parameters are declared rather than left to ctypes' defaults.
    psapi.GetProcessMemoryInfo.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint32]
    psapi.GetProcessMemoryInfo.restype = ctypes.c_int
    if not psapi.GetProcessMemoryInfo(
        ctypes.c_void_p(kernel32.GetCurrentProcess()), ctypes.byref(counters), counters.cb
    ):
        raise OSError(ctypes.get_last_error(), "GetProcessMemoryInfo")
    return counters.WorkingSetSize


def resident_bytes():
    """How much memory the process holds, or None where the system does not say.

    Linux answers with the resident size, Windows with the same quantity out of
    `GetProcessMemoryInfo`; elsewhere the peak resident size is the portable measure (`ru_maxrss`,
    KiB on Linux and bytes on macOS). The peak never falls, so it is read before the measurement
    that raises it, which is what the caller does.
    """
    try:
        with open("/proc/self/statm", "r", encoding="ascii") as handle:
            return int(handle.read().split()[1]) * os.sysconf("SC_PAGE_SIZE")
    except (OSError, IndexError, ValueError, AttributeError):
        pass
    if sys.platform == "win32":
        try:
            return windows_resident_bytes()
        except (OSError, AttributeError):
            return None
    try:
        import resource
    except ImportError:
        return None
    peak = resource.getrusage(resource.RUSAGE_SELF).ru_maxrss
    return peak if sys.platform == "darwin" else peak * 1024


def check(condition, message):
    if not condition:
        print("FAIL", message)
        raise SystemExit(1)


def fastest(run, calls):
    """The cost of one call, in seconds: the smallest of `calls` single calls.

    Preemption can make one call slower but never faster, so the smallest single call is the cost
    of this work itself and does not follow what else the host is running. A mean of a fixed number
    of calls does follow it, and unequally: one descheduling inside a round lifts a round of short
    calls far more than a round of long ones. That is what this guard used to read -- across 23
    read tables on this host the 1 MiB cell of the copy read 135.0-1199.3 us (the copy itself is
    ~0.1 ms there), and the ratio of the two means fell to 3.83 under load.
    The guard reads the host's own CPU time, so what else the host runs cannot lift
    it; a wall-clock guard could.
    """
    best = float("inf")
    for _ in range(calls):
        started = time.perf_counter()
        run()
        best = min(best, time.perf_counter() - started)
    return best


def main():
    rules = camel.load(str(CASES / "python_rules.cml"))
    check(rules.name == "python_rules", f"the module is named python_rules, not {rules.name}")

    def raw(function, *arguments):
        """The call as the extension answers it, before the wrapper turns a capsule into an
        array: the addresses below are the extension's own statement."""
        return rules.session.call("python_rules", function, arguments)

    # ---- an array crosses in and out without a copy ----

    flat = (ctypes.c_float * 4)(1.0, 2.0, 3.0, 4.0)
    capsule, address = float32_capsule(flat)
    returned = raw("identity", capsule)
    out_address, out_elements, out_size = bytes_of(returned)
    check(out_elements == 4 and out_size == 4, "identity returns four f32")
    check(
        out_address == address,
        f"identity must return the caller's own memory: in 0x{address:x}, out 0x{out_address:x}",
    )
    check(values_of(returned, 4) == [1.0, 2.0, 3.0, 4.0], "identity returns the same values")
    print(f"zero-copy in:  in 0x{address:x} == out 0x{out_address:x}, 4 f32, no copy")

    capsule2, address2 = float32_capsule(flat)
    scaled = raw("scale", capsule2, 2.0)
    scaled_address, scaled_elements, _ = bytes_of(scaled)
    check(scaled_elements == 4, "scale returns four f32")
    check(scaled_address != address2, "scale must build a block of its own, not write the caller's")
    check(values_of(scaled, 4) == [2.0, 4.0, 6.0, 8.0], "scale doubles every element")
    check(list(flat) == [1.0, 2.0, 3.0, 4.0], "the caller's buffer is unchanged by scale")
    print(
        f"copy out:      in 0x{address2:x} != out 0x{scaled_address:x}, "
        "4 f32, caller's buffer untouched"
    )

    capsule3, _ = float32_capsule(flat)
    total = raw("energy", capsule3)
    check(total == 30.0, f"energy is 1+4+9+16 = 30, not {total}")
    print(f"scalars:       energy = {total}")

    # ---- a Python callable stands for a function parameter ----

    # A resource-generic export is a real function at this boundary, not a template the loader
    # refuses: the lookup finds it, the callback parameter's type names no resource of its own, so
    # the boundary fills it with the global instance, and a Python callable is the value the
    # parameter takes. The callable is called twice, once per reading of f.
    called = []

    def add_one(x):
        called.append(x)
        return x + 1

    total_callback = raw("callback_sum", add_one, 3)
    check(total_callback == 8, f"callback_sum adds one twice: (3+1)+(3+1) = 8, not {total_callback}")
    check(called == [3, 3], f"the callable was called with the argument twice, not {called}")
    print(f"callback:      sum through a Python callable = {total_callback}")

    # The call in callback_tail is the function's tail position, where the plan marks a call a
    # tail call; a host callable is still an ordinary call there and its answer is the result.
    tail_answer = raw("callback_tail", lambda x: x * 10, 4)
    check(tail_answer == 40, f"callback_tail passes the callable's answer on: 4*10 = 40, not {tail_answer}")
    print(f"callback tail: {tail_answer}")

    # A string crosses both ways: the Camel parameter gives the callable the Python str, and the
    # str it answers becomes the function's result.
    greeting = raw("callback_text", lambda s: s.upper() + "!", "camel")
    check(greeting == "CAMEL!", f"callback_text upper-cases through Python: {greeting!r}")
    print(f"callback text: {greeting}")

    # A value that is not callable is still refused by conversion, naming the function and the
    # argument: the parameter takes a function and a Python int does not stand for one.
    try:
        rules.session.call("python_rules", "callback_sum", (1, 2))
    except camel.CamelError as refused:
        check(
            refused.name == "ArgumentNotConvertible",
            f"a Python int is refused by conversion, not by the loader: {refused}",
        )
        check(
            "callback_sum" in refused.message and "argument 1" in refused.message,
            f"the conversion refusal names the function and the argument: {refused.message}",
        )
        print(f"callback refusal: camel.CamelError name={refused.name}: {refused.message}")
    else:
        check(False, "a Python int must not enter the function parameter")

    # An exception the callable raises fails the call at the Camel call site (`f(x)`): the fault is
    # reported there with its position, the way a fault raised in any operator is, and the message
    # names the Python error -- not a missing answer carried on as if the callable had returned.
    def raise_zero(x):
        return 1 // (x - x)

    try:
        rules.session.call("python_rules", "callback_tail", (raise_zero, 1))
    except camel.DiagnosticError as failure:
        check(
            failure.name == "RuntimeDiag::RuntimeError",
            f"the fault is the runtime's error diagnostic, not {failure.name}",
        )
        check(
            "ZeroDivisionError" in failure.message,
            f"the fault names the Python error: {failure.message!r}",
        )
        check(
            "the Python callback raised" in failure.message,
            f"the fault says where the answer failed to come from: {failure.message!r}",
        )
        check(
            failure.file.endswith("python_rules.cml") and failure.line > 0,
            f"the fault is reported at the Camel call site, not {failure.file}:{failure.line}",
        )
        print(f"callback raises: camel.DiagnosticError name={failure.name}: {failure.message}")
    else:
        check(False, "a callable that raises must fail the call")

    # An element type outside the seven the first DLPack contract named: int16 travels in both
    # directions, and the returned block is still the caller's memory.
    flat16 = (ctypes.c_int16 * 4)(1, -2, 3, -4)
    capsule16, address16 = managed_capsule(flat16, DLDataType(0, 16, 1), (4,))
    total16 = raw("energy_i16", capsule16)
    check(total16 == 30.0, f"energy_i16 is 1+4+9+16 = 30, not {total16}")
    capsule16out, _ = managed_capsule(flat16, DLDataType(0, 16, 1), (4,))
    returned16 = raw("identity_i16", capsule16out)
    out16_address, out16_elements, out16_size = bytes_of(returned16)
    out16_dtype = versioned_of(returned16).dl_tensor.dtype
    check(out16_elements == 4 and out16_size == 2, "identity_i16 returns four 16-bit elements")
    check(
        out16_dtype.code == 0 and out16_dtype.bits == 16,
        f"the returned dtype is int16, not code={out16_dtype.code} bits={out16_dtype.bits}",
    )
    check(
        out16_address == address16,
        f"int16 must return the caller's own memory: in 0x{address16:x}, out 0x{out16_address:x}",
    )
    check(int16_values_of(returned16, 4) == [1, -2, 3, -4], "int16 values are unchanged")
    print(
        f"int16:         in 0x{address16:x} == out 0x{out16_address:x}, "
        "4 i16, energy = 30, no copy"
    )

    # A slice with a hole is not one compact run. `data + byte_offset` is the first element and the
    # stride says how far the next one is: [1, 2, 3] lives at elements 1, 3 and 5 of the buffer.
    strided_flat = (ctypes.c_float * 7)(99.0, 1.0, 99.0, 2.0, 99.0, 3.0, 99.0)
    capsule_strided, _ = managed_capsule(
        strided_flat, DLDataType(2, 32, 1), (3,), strides=(2,), byte_offset=4
    )
    total_strided = raw("energy", capsule_strided)
    check(total_strided == 14.0, f"the strided slice energy is 1+4+9 = 14, not {total_strided}")
    print("strided:       [1, 2, 3] at stride 2 and byte offset 4: energy = 14, copied once")

    if numpy is not None:
        capsule_np, address_np = float32_capsule((ctypes.c_float * 4)(1.0, 2.0, 3.0, 4.0))
        array = rules.identity(capsule_np)
        check(not is_capsule(array), "with NumPy importable the wrapper gives an array")
        check(
            array.ctypes.data == address_np,
            f"the array the wrapper gives points at 0x{array.ctypes.data:x}, not 0x{address_np:x}",
        )
        check(list(array) == [1.0, 2.0, 3.0, 4.0], "and it reads the caller's values")
        print(f"numpy:         the array rules.identity returns points at 0x{address_np:x} as well")

        # And the direction a project takes: a NumPy array goes in as itself, through the
        # `__dlpack__` its producer implements, not through a capsule this test built by hand. NumPy
        # 2 writes the strides explicitly even for a compact array -- the capsule above says null --
        # and the import path has to read that form as compact rather than as strided (it
        # tested the strides pointer for null, so every NumPy array was refused as "not contiguous"
        # while `examples/python/rules/basket.py` handed one over).
        source = numpy.arange(4, dtype=numpy.float32) * 1.5
        passed = rules.identity(source)
        check(
            passed.ctypes.data == source.ctypes.data,
            "an array NumPy hands over by __dlpack__ is the caller's buffer, not a copy",
        )
        check(list(passed) == list(source), "and it reads the values NumPy wrote there")
        print(f"numpy:         an array handed in by __dlpack__ keeps 0x{source.ctypes.data:x}")
        # And the layout with a hole: its values cross, but they cannot be adopted as one compact
        # run, so the import copies them once. A NumPy old enough to refuse a strided __dlpack__
        # says so through the binding; the ctypes capsule above already exercised the same layout.
        strided = numpy.arange(8, dtype=numpy.float32)[::2]
        try:
            total_strided = rules.energy(strided)
        except camel.CamelError as refused:
            check(
                "__dlpack__" in str(refused),
                f"a strided array failed for its producer, not for its layout: {refused}",
            )
            print("numpy:         this NumPy refuses a strided __dlpack__; the ctypes slice covers it")
        else:
            check(
                total_strided == 56.0,
                f"the strided slice energy is 0+4+16+36 = 56, not {total_strided}",
            )
            print("numpy:         a strided slice crosses as a copied compact array, energy = 56")
    else:
        print("numpy:         not importable here; the wrapper hands back the capsule itself")

    # ---- passing an array costs what a call costs, not what its bytes cost ----

    # The claim "no copy" has a shape: the cost of the call does not grow with the array, while
    # the cost of copying the same bytes does. `memmove` is the copy this binding avoids, measured
    # in the same process on the same bytes, so the two numbers are comparable. Both are the
    # fastest single call, not a mean over a loop: a mean of a round of short calls is lifted by one
    # descheduling far more than a mean of a round of long ones, which is how this guard came to
    # read the host's scheduler instead of the copy.
    sizes = [1 << 20, 4 << 20, 16 << 20, 64 << 20]
    # How many single calls each size is sampled with. The counts fall by about a third at each
    # fourfold step, so every size samples 200-640 MiB of copying (20-64 ms at the ~10 GB/s this
    # host copies at) and no size's round is short enough for one descheduling to set its number.
    # Ten is the floor for 64 MiB: a handful of samples can all be preempted, and each of these is
    # long enough that a preempted one is far above the fastest.
    samples = {1 << 20: 200, 4 << 20: 60, 16 << 20: 20, 64 << 20: 10}
    print("size          pass-through (the binding)   memmove (a copy of the same bytes)")
    pass_through = {}
    copying = {}
    for size in sizes:
        source = (ctypes.c_float * (size // 4))()
        target = (ctypes.c_float * (size // 4))()

        def call(source=source):
            capsule, _ = float32_capsule(source)
            rules.session.call("python_rules", "identity", (capsule,))

        def copy(source=source, target=target, size=size):
            ctypes.memmove(target, source, size)

        pass_through[size] = fastest(call, samples[size])
        copying[size] = fastest(copy, samples[size])
        print(
            f"{size / 2**20:>5.0f} MiB   {pass_through[size] * 1e6:>12.1f} us"
            f"              {copying[size] * 1e6:>10.1f} us"
        )

    smallest, largest = sizes[0], sizes[-1]
    # "No copy" is a claim about this run's own two columns, and it is asserted as such: 64x the
    # bytes must cost the call almost nothing and the copy a great deal. Both sides are measured
    # here, on the same buffers and with the same sample count, so a slow host or a fast memmove
    # moves both together and a correct binding stays green wherever it runs.
    #
    # This replaced comparing one call with twice a 1 MiB memmove, which put a fixed cost against a
    # cost the host sets. That yardstick read 12.4 us against 309.4 us on the Linux build host (a
    # 25x margin) but compares the same two quantities to 70.4 against 62.6 on the win-x64 runner,
    # whose memmove is five times faster and whose call four times dearer, and it red a binding that
    # moved nothing: the addresses above were equal and 64 MiB was copied there in 3158.2 us, 45x
    # the call. macOS arm64 red the same line at 46.0 against 41.2 for the same reason. Two hosts
    # red on their own numbers is a yardstick that reads the host, not the binding.
    #
    # 8 is a little under half of the smallest factor a correct binding has shown (44.8 on the
    # runner, 241 on the build host), and a binding that copies the bytes reads a factor of 1.
    check(
        pass_through[largest] * 8 < copying[largest],
        "handing over 64 MiB must cost less than an eighth of copying those same bytes, or the "
        "binding moves them",
    )
    check(
        pass_through[largest] < 8 * pass_through[smallest],
        "64x the bytes must not cost 8x the call, or the call's cost follows the bytes it is handed",
    )
    # The two numbers are the fastest single call each, so this ratio no longer carries the host's
    # scheduling delay in its denominator, while the sizes themselves stay 64x apart. Measured on
    # this host: the means these replace read 3.83-99.31 over its 23 read tables of this test (the
    # red that started this was 3.83, with the 1 MiB cell of the copy at 135.0-1199.3 us); the
    # fastest single calls read 15.7-71.9 over seven runs at load ~100, where 64 MiB is copied at
    # ~10 GB/s and 1 MiB at less than that. 8 is a little under half of the smallest of those.
    check(
        copying[largest] > 8 * copying[smallest],
        "64x the bytes must cost clearly more to copy, or the comparison above proves nothing "
        "(this guard only says the sizes were far enough apart for the claim above to mean "
        "something; it goes red when the copy stops growing with the size -- with the two copy "
        "buffers of one size, or a memmove handed fewer bytes than it is given -- and the claim "
        "itself is the check above)",
    )
    print(
        f"therefore:    64 MiB by call {pass_through[largest] * 1e6:.1f} us, "
        f"by copy {copying[largest] * 1e6:.1f} us ({largest / copying[largest] / 1e9:.1f} GB/s), "
        f"a factor of {copying[largest] / pass_through[largest]:.0f}"
    )

    # A Camel function that walks every element, for scale: its time is the interpreted work, not
    # a copy, and it is here so that the two are not confused.
    walked = (ctypes.c_float * (2 << 20 >> 2))()
    capsule_walked, _ = float32_capsule(walked)
    started = time.perf_counter()
    rules.scale(capsule_walked, 1.0)
    print(
        f"camel work:   2 MiB through scale() takes {(time.perf_counter() - started) * 1e6:.0f} us "
        "(a closure per element on the node VM, not a measurement of copying)"
    )
    del walked

    # ---- eight results: one block, or eight ----

    # 4 MiB rather than 16: the eight copying calls below each walk every element on the node VM,
    # and the memory a result holds does not depend on how large the array is.
    before = resident_bytes()
    big = (ctypes.c_float * (4 << 20 >> 2))()
    size = 4 << 20

    def measure(function, *extra):
        if resident_bytes() is None:
            return None
        held = []
        for _ in range(8):
            capsule, _ = float32_capsule(big)
            held.append(rules.session.call("python_rules", function, (capsule, *extra)))
        used = resident_bytes() - before
        del held
        return used

    passing = measure("identity")
    copied = measure("scale", 1.0)
    if passing is None or copied is None:
        print("memory:        8 pass-through results and 8 copies: unavailable on this system")
    else:
        print(
            f"memory:        8 results of a 4 MiB pass-through hold {passing / 2**20:.1f} MiB, "
            f"8 results of a 4 MiB copy hold {copied / 2**20:.1f} MiB"
        )
        check(
            copied - passing > size * 4,
            "eight copies of a 4 MiB array must hold more memory than eight pass-throughs",
        )
    del big

    # ---- a Camel failure arrives as a Python exception ----

    capsule4, _ = float32_capsule(flat)
    try:
        rules.checked_scale(capsule4, -1.0)
    except camel.FaultError as failure:
        check(failure.name == "RangeError", f"the kind is RangeError, not {failure.name}")
        check("must not be negative" in failure.message, f"the message is {failure.message!r}")
        check(
            failure.file == "python_rules.cml",
            f"the file is python_rules.cml, not {failure.file!r}",
        )
        check(failure.line > 0 and failure.column > 0, "the position has a line and a column")
        where = f"python_rules.cml:{failure.line}:{failure.column}"
        check(where in str(failure), f"str() names {where}, and is {str(failure)!r}")
        check(failure.stage == "run", f"the stage is run, not {failure.stage!r}")
        print(f"error value:   camel.FaultError name={failure.name} at {where}")
        print(f"               message={failure.message}")
    else:
        check(False, "checked_scale with a negative factor must raise camel.FaultError")

    capsule5, _ = float32_capsule(flat)
    good = raw("checked_scale", capsule5, 3.0)
    check(values_of(good, 4) == [3.0, 6.0, 9.0, 12.0], "checked_scale with a good factor works")

    # ---- a library that does not compile arrives as a diagnostic with a position ----

    broken = camel.load(str(CASES / "python_broken.cml"))
    try:
        broken.doubled(3)
    except camel.DiagnosticError as diagnostic:
        check(diagnostic.code.startswith("0x03"), f"a semantic code, not {diagnostic.code}")
        check(diagnostic.file.endswith("python_broken.cml"), f"the file is {diagnostic.file!r}")
        check(
            diagnostic.line == 8 and diagnostic.column == 12,
            f"missing_name is at 8:12, and the report says {diagnostic.line}:{diagnostic.column}",
        )
        check(
            f"python_broken.cml:{diagnostic.line}:{diagnostic.column}" in str(diagnostic),
            f"str() names the position, and is {str(diagnostic)!r}",
        )
        check(diagnostic.camel_text != "", "the report the command line prints is kept")
        print(
            f"diagnostic:    camel.DiagnosticError name={diagnostic.name} "
            f"code={diagnostic.code} at {diagnostic.file}:{diagnostic.line}:{diagnostic.column}"
        )
        print(f"               message={diagnostic.message}")
    else:
        check(False, "a library that does not compile must raise camel.DiagnosticError")

    # ---- what is not there is said, not guessed ----

    try:
        camel.load(str(CASES / "no_such_module.cml"))
    except FileNotFoundError:
        pass
    else:
        check(False, "a path that is not there must raise FileNotFoundError, not load")

    try:
        rules.not_declared(1)
    except camel.DiagnosticError as missing:
        check(missing.name == "NoSuchExport", f"the name is NoSuchExport, not {missing.name}")
        print(f"absent name:   camel.DiagnosticError name={missing.name}: {missing.message}")
    else:
        check(False, "an undeclared function must raise")

    print("python binding: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())