// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The CApi extension behind `import camel`: a Python project calls the functions of a
 * Camel module and the arrays cross in both directions through DLPack; a contiguous array
 * crosses without a copy, and a strided view is copied once into the compact runtime array.
 *
 * What it is. A host of libcamel, like `camel` itself: one `Context`, module search paths from
 * CAMEL_HOME / CAMEL_PACKAGES / the directories the caller names, and one call is
 *
 *   Definitions::hostFunction(module, function, argumentTypes) -> the function's graph, built once
 *   NodeVMSchedPass::callGraph(program, graph, args)          -> the value, on the node VM
 *
 * `hostFunction` is the runtime's own "a native caller runs a function written in Camel" door
 * (include/camel/runtime/definitions.h) for an export a host calls: the function itself, or --
 * for a generic export -- the instance its argument types fix (design principles 13.3), built
 * from the template the first time those types are asked for and kept under the instance's
 * compile-time key, so a later call that fixes the same type arguments uses it as it is
 * (docs/design/modules/units.cn.md 7). `libraryFunction`, the door a pass written in
 * Camel is registered through, answers everything else, so this binding adds no second way to run
 * a graph. The scheduler is the node VM, the one every `camel <file> std::nvm` run uses.
 *
 * Arrays. A Python argument that has `__dlpack__` (NumPy, PyTorch, CuPy, JAX) is handed over as
 * a DLPack capsule, and `core::array::fromDLPack` adopts the producer's memory as an external
 * data block: no copy, and the producer's deleter runs when the last Camel array that read it is
 * gone. A strided view (a slice with a step, a transpose, a reversed axis) has no compact runtime
 * representation and is copied once; the producer's memory is released before the call returns.
 * A returned array goes back through `core::array::toDLPack`, which retains the block and hands
 * out its address. Both directions are the contract of docs/design/values/memory.cn.md 2.
 *
 * Faults. A module that does not compile raises a DiagnosticError carrying the first error of
 * its own diagnostics container: name, catalogue code, message, suggestion, file, line, column,
 * and the report rendered as `camel` renders it. A fault during the call raises a FaultError
 * built from the error value's Error structure (kind, message, location -- core/rtdata/tagged.h)
 * or from the RuntimeFault the runtime threw. Neither is reworded here: the texts are the ones
 * the compiler and the runtime produced.
 *
 * Callbacks. A Python callable passed for a parameter of function type becomes a Camel function
 * value: a value with a native target (Function::createNative) whose entry calls the callable,
 * with the callable and the declared signature in the value's closure. The closure field is a
 * ForeignResourceObject of the binding's own GC-traced type, so the collector traces the wrapper
 * and runs its deleter -- which takes the GIL -- when the value is gone. The entry converts the
 * arguments to Python the way results leave, the answer back the way arguments arrive, and a
 * Python exception the callable raised becomes a fault of the run.
 *
 * Stable ABI. This file is compiled with `Py_LIMITED_API=0x030A0000` (CMakeLists.txt,
 * `Python3_add_library(... USE_SABI 3.10)`), so one `_camel.abi3` build serves CPython 3.10 and
 * every version after it. What that costs here
 * is macros and struct members that read a Python object's layout: `PyTuple_GET_SIZE` /
 * `GET_ITEM` / `SET_ITEM` and the three `PyTypeObject` members this file used (`tp_name`,
 * `tp_alloc`, `tp_free`) are replaced by their function forms. Nothing else needed to change: the
 * type comes from a spec, the capsules, the module table and the exception classes are all stable
 * API.
 *
 * What it does not do. `libraryFunction` still refuses a generic function -- an operator's
 * definition is one graph, and a generic has none until its type arguments are fixed -- so a
 * host call of one goes to `hostFunction`, whose type arguments are the types of the values the
 * caller passed: a bool, an int, a float, a str, or an array of numeric scalars with its element
 * type and shape. They are never written out by the caller, and a value of no such type fixes no
 * type parameter. A generic call no candidate takes -- a type variable the argument types do not
 * fix, a `when` that does not hold for them -- raises the DiagnosticError of the diagnostic a
 * compile-time call reports, at the declaration.
 * A callback stands for a function type whose arguments cross to Python and whose answer crosses
 * back, with no `with` parameters, no `var` parameter and no rest parameter; a generic function
 * type is refused the same way. A callback whose callable raises fails the call with the runtime
 * error diagnostic at the call site, naming the Python error, not with the Python exception itself.
 * Element types cross when they name a numeric scalar (i8, i16, i32, i64, u8, u16, u32, u64, f16,
 * bf16, f32, f64, bool, c64, c128), and only host memory, one lane (the limits of
 * fromDLPack/toDLPack in src/kernel/core/array/dlpack.cpp).
 */

#define PY_SSIZE_T_CLEAN
#include <Python.h>

#include "camel/core/array/dlpack.h"
#include "camel/core/context/context.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/error/runtime.h"
#include "camel/core/mm.h"
#include "camel/core/mm/block.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/module/userdef.h"
#include "camel/core/rtdata.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/foreign.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/intern.h"
#include "camel/core/type/other.h"
#include "camel/core/type/pure.h"
#include "camel/runtime/definitions.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/install.h"
#include "camel/utils/assert.h"
#include "camel/utils/dll_path.h"
#include "camel/utils/install_layout.h"
#include "camel/utils/path.h"
#include "src/stdlib/std/nvm/nodevm.h"

#include <array>
#include <deque>
#include <memory>
#include <mutex>
#include <new>
#include <optional>
#include <string>
#include <vector>

namespace {

using camel::core::context::context_ptr_t;
using camel::core::mm::RootHandle;
using camel::core::rtdata::ForeignResourceDescriptor;
using camel::core::rtdata::ForeignResourceObject;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::TupleType;
using camel::core::type::Type;
using camel::core::type::TypeCode;

// `Array`, `String`, `Struct` and `Tuple` are the runtime's value classes at global scope
// (include/camel/core/rtdata/*.h); the nested names are the templates that build them.

// ---- the exception types ---------------------------------------------------

PyObject *CamelErrorType      = nullptr;
PyObject *DiagnosticErrorType = nullptr;
PyObject *FaultErrorType      = nullptr;

/// One diagnostic or fault, in the parts a Python caller wants to branch on.
struct Report {
    bool fault = false;      ///< a fault of the run, not a diagnostic of the compiler
    std::string name;        ///< SemanticDiag::UnknownName, or the error value's kind
    std::string code;        ///< "0x03001234" when the diagnostic has a catalogue code
    std::string message;
    std::string suggestion;
    std::string file;        ///< the module's path, or the name the error value recorded
    size_t line   = 0;       ///< 1-based; 0 when the report has no position
    size_t column = 0;       ///< 1-based
    std::string stage;       ///< "parse", "typecheck", "pass:<name>", "run"
    std::string text;        ///< the report as `camel` renders it
};

/// What `str(exception)` gives: the position first, then the name, the code and the sentence.
/// The parts are also attributes, so a caller never has to parse this line back.
std::string oneLineOf(const Report &r) {
    std::string out;
    if (!r.file.empty()) {
        out += r.file;
        out += ":" + std::to_string(r.line) + ":" + std::to_string(r.column) + ": ";
    }
    out += "error[" + r.name + "]";
    if (!r.code.empty()) {
        out += " (" + r.code + ")";
    }
    out += ": " + r.message;
    if (!r.suggestion.empty()) {
        out += "\nhelp: " + r.suggestion;
    }
    return out;
}

void setTextAttribute(PyObject *exception, const char *name, const std::string &value) {
    PyObject *text = PyUnicode_FromStringAndSize(value.c_str(), Py_ssize_t(value.size()));
    if (text == nullptr) {
        PyErr_Clear();
        return;
    }
    if (PyObject_SetAttrString(exception, name, text) != 0) {
        PyErr_Clear();
    }
    Py_DECREF(text);
}

void setIntAttribute(PyObject *exception, const char *name, size_t value) {
    PyObject *number = PyLong_FromSize_t(value);
    if (number == nullptr) {
        PyErr_Clear();
        return;
    }
    if (PyObject_SetAttrString(exception, name, number) != 0) {
        PyErr_Clear();
    }
    Py_DECREF(number);
}

/// Raises the exception `r` describes. Every caller returns as soon as it has called this: the
/// exceptions here are set through `PyErr_SetObject`, so a C++ frame that went on to build a
/// value would hand Python a result and an error at once.
void raiseReport(const Report &r) {
    const std::string line = oneLineOf(r);
    PyObject *type         = r.fault ? FaultErrorType : DiagnosticErrorType;
    PyObject *exception    = PyObject_CallFunction(type, "s", line.c_str());
    if (exception == nullptr) {
        // The exception class itself refused to be built; the error that call set is the best
        // report left, and clearing it would hide a defect of this module.
        PyErr_Print();
        PyErr_SetString(PyExc_RuntimeError, line.c_str());
        return;
    }
    setTextAttribute(exception, "name", r.name);
    setTextAttribute(exception, "code", r.code);
    setTextAttribute(exception, "message", r.message);
    setTextAttribute(exception, "suggestion", r.suggestion);
    setTextAttribute(exception, "file", r.file);
    setTextAttribute(exception, "stage", r.stage);
    setTextAttribute(exception, "camel_text", r.text);
    setIntAttribute(exception, "line", r.line);
    setIntAttribute(exception, "column", r.column);
    PyErr_SetObject(type, exception);
    Py_DECREF(exception);
}

/// Report and leave: what a failure does inside a function that returns a Python object.
#define CAMEL_RAISE(report)  \
    do {                     \
        raiseReport(report); \
        return nullptr;      \
    } while (false)

// ---- the host --------------------------------------------------------------

/// The Camel `Context` of the Python host. It is owned by the `_camel` module, not by a C++
/// static: the registry a compile graph registers itself in is a process static too, and the
/// order in which process statics are destroyed is not ours to choose. The module releases the
/// context while the interpreter and the runtime's statics are still alive.
struct Host {
    context_ptr_t context;
};

/// A heap holder behind a trivial static pointer: reaching it from the module's free function does
/// not make the context's lifetime a C++ static's. The slot is accessed under the GIL, as every
/// Python entry that builds a host is.
static Host *&hostSlot() {
    static Host *slot = nullptr;
    return slot;
}

/// One Camel `Context` for the process, made on the first session. A second session reuses it:
/// the runtime keeps every compiled library in it, so a context per session would compile the
/// same module again for every Python `load`.
static context_ptr_t ensureHost(const std::string &entryDir, const std::vector<std::string> &dirs) {
    Host *&slot = hostSlot();
    if (slot == nullptr) {
        slot = new Host();
    }
    if (slot->context == nullptr) {
        camel::utils::setupLibrarySearchPathForApp();
        // The interpreter is the host here: the runtime's install entry runs before the context is
        // built, so the builtin modules and the kernels are there for the first `load`.
        camel::boot();
        camel_install_compiler_provider();
        std::string dir = entryDir;
        if (dir.empty()) {
            dir = camel::utils::pathToUtf8(std::filesystem::current_path());
        }
        camel::utils::ModuleSearchPathOptions options;
        options.includeDirs = dirs;

        camel::core::context::EntryConfig config;
        config.entryDir    = dir;
        config.entryFile   = "";
        config.searchPaths = camel::utils::buildModuleSearchPaths(dir, options);
        slot->context =
            camel::core::context::Context::create(config, camel::core::error::DiagsConfig{});
    }
    return slot->context;
}

/// Drops the host when the Python module is released, before the interpreter and the process
/// statics (the graph-ownership registry among them) have gone.
static void releaseHost() {
    Host *&slot  = hostSlot();
    Host *holder = slot;
    slot         = nullptr;
    delete holder;
}

// ---- argument conversion ---------------------------------------------------

/// The slots of one call, with the heap objects rooted: callGraph may reach a safepoint, and an
/// argument must stay where it is across it.
struct Arguments {
    std::vector<slot_t> slots;
    std::deque<RootHandle> roots;

    void root(const camel::core::type::Type *type, camel::core::rtdata::Object *object) {
        roots.emplace_back(camel::core::mm::autoSpace(), object, type, "python argument");
    }
};

std::optional<std::string> textOf(PyObject *object, std::string &out) {
    if (!PyUnicode_Check(object)) {
        return "expected a str";
    }
    Py_ssize_t size = 0;
    const char *utf8 = PyUnicode_AsUTF8AndSize(object, &size);
    if (utf8 == nullptr) {
        PyErr_Clear();
        return "the str is not valid UTF-8";
    }
    out.assign(utf8, size_t(size));
    return std::nullopt;
}

/// The text of a Python string as UTF-8, through `PyUnicode_AsUTF8String` + `PyBytes_AsString`
/// rather than `PyUnicode_AsUTF8`: that one is declared in `cpython/unicodeobject.h`, which the
/// limited API does not include (it joins the stable ABI only in 3.13), while these two are
/// declared unconditionally in every CPython from 3.0 on.
std::string pythonText(PyObject *string) {
    if (string == nullptr) {
        return std::string();
    }
    std::string text;
    if (PyObject *bytes = PyUnicode_AsUTF8String(string)) {
        if (const char *utf8 = PyBytes_AsString(bytes)) {
            text = utf8;
        }
        Py_DECREF(bytes);
    }
    PyErr_Clear();
    return text;
}

/// The class name of an exception type, read through an attribute instead of `tp_name`:
/// `PyTypeObject` is an opaque struct under the limited API (PEP 384), so its members are not
/// reachable, and `PyType_GetName` arrived only in 3.11. `type.__name__` says the same thing on
/// every CPython 3.10 and later, which is the range this module is built for.
std::string pythonTypeName(PyObject *type) {
    if (type != nullptr) {
        if (PyObject *name = PyObject_GetAttrString(type, "__name__")) {
            std::string text = pythonText(name);
            Py_DECREF(name);
            if (!text.empty()) {
                return text;
            }
        }
        PyErr_Clear();
    }
    return "an exception";
}

/// The class name and the text of the exception Python has set, cleared: what a message about a
/// failed call into Python carries instead of a guess.
std::string takePythonError() {
    PyObject *type = nullptr, *value = nullptr, *trace = nullptr;
    PyErr_Fetch(&type, &value, &trace);
    PyErr_NormalizeException(&type, &value, &trace);
    std::string text = pythonTypeName(type);
    if (value != nullptr) {
        if (PyObject *shown = PyObject_Str(value)) {
            const std::string detail = pythonText(shown);
            if (!detail.empty()) {
                text += std::string(": ") + detail;
            }
            Py_DECREF(shown);
        }
        PyErr_Clear();
    }
    Py_XDECREF(type);
    Py_XDECREF(value);
    Py_XDECREF(trace);
    return text;
}

/// The Camel array a Python object stands for, through DLPack. An object with `__dlpack__`
/// (NumPy, PyTorch, CuPy, JAX) is asked for its capsule; a capsule is taken as it is, which is
/// what the protocol says a consumer may be handed and what lets a project without any of those
/// libraries still pass an array. The capsule is consumed only when the import succeeds: then
/// its name becomes "used_dltensor" and the memory is adopted by this array, whose block releases
/// it through the producer's deleter. A capsule that was refused keeps its name, so its own
/// destructor gives the memory back to the producer.
std::optional<std::string> adoptArray(PyObject *object, Array *&out, const std::string &what) {
    PyObject *capsule = nullptr;
    if (PyCapsule_CheckExact(object)) {
        capsule = object;
        Py_INCREF(capsule);
    } else {
        if (!PyObject_HasAttrString(object, "__dlpack__")) {
            PyErr_Clear();
            return "a " + what + " array must offer __dlpack__ (NumPy, PyTorch, CuPy and JAX "
                   "do), or be a DLPack capsule";
        }
        capsule = PyObject_CallMethod(object, "__dlpack__", nullptr);
        if (capsule == nullptr) {
            return "its __dlpack__ raised " + takePythonError();
        }
    }
    if (!PyCapsule_CheckExact(capsule)) {
        Py_DECREF(capsule);
        return "its __dlpack__ did not return a capsule";
    }
    void *raw = PyCapsule_GetPointer(capsule, "dltensor");
    if (raw == nullptr) {
        PyErr_Clear();
        const bool consumed = PyCapsule_IsValid(capsule, "used_dltensor") != 0;
        Py_DECREF(capsule);
        return consumed ? "its DLPack capsule was already consumed by another importer"
                        : "its DLPack capsule does not name a dltensor";
    }
    try {
        out = camel::core::array::fromDLPack(
            static_cast<const camel::core::array::DLManagedTensor *>(raw),
            camel::core::mm::autoSpace());
    } catch (const std::exception &e) {
        Py_DECREF(capsule);
        return std::string("its DLPack tensor is not one Camel accepts: ") + e.what();
    }
    // The array owns the memory now: say so, so the capsule's destructor leaves it alone.
    if (PyCapsule_SetName(capsule, "used_dltensor") != 0) {
        PyErr_Clear();
    }
    Py_DECREF(capsule);
    return std::nullopt;
}

/// Whether a runtime array fits the shape an `ArrayType` states. A closed rank must match
/// exactly; an open rank must have at least the stated prefix, and every stated extent that can
/// be evaluated without names must equal the value's dimension. Unknown extents accept what they
/// do not state.
bool fitsDeclaredShape(const Array *array, const ArrayType *declared) {
    const auto extents = declared->extents();
    if (declared->anyRank()) {
        if (array->rank() < extents.size()) {
            return false;
        }
    } else if (array->rank() != extents.size()) {
        return false;
    }
    for (size_t i = 0; i < extents.size(); ++i) {
        const std::optional<int64_t> stated = extents[i].evaluate({});
        if (stated.has_value() && *stated != array->dim(i)) {
            return false;
        }
    }
    return true;
}

/// A runtime shape as an error message writes it: `[3, 4]`.
std::string shapeOf(const Array *array) {
    std::string text = "[";
    for (size_t i = 0; i < array->rank(); ++i) {
        if (i != 0) {
            text += ", ";
        }
        text += std::to_string(array->dim(i));
    }
    text += "]";
    return text;
}

// ---- what a host callable's signature may be -------------------------------

/// Whether a value of this type crosses from Camel to Python: the types `toPython` converts. A
/// callback's arguments cross this way, so a signature with anything else is not one this binding
/// can stand for.
bool crossesToPython(Type *type) {
    if (type == nullptr) {
        return false;
    }
    if (const TupleType *nullable = camel::core::type::asNullable(type)) {
        return crossesToPython(nullable->payloadType());
    }
    if (camel::core::type::asFallible(type) != nullptr) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Bool:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::String:
    case TypeCode::Array:
        return true;
    case TypeCode::Tuple: {
        const auto *tuple = static_cast<const TupleType *>(type);
        for (size_t i = 0; i < tuple->size(); ++i) {
            if (!crossesToPython(tuple->typeAt(i))) {
                return false;
            }
        }
        return true;
    }
    default:
        return false;
    }
}

/// Whether a Python value can enter a parameter of this type: the types `convertArgument`
/// reads. A callback's answer crosses this way.
bool crossesFromPython(Type *type) {
    if (type == nullptr) {
        return false;
    }
    switch (type->code()) {
    case TypeCode::Bool:
    case TypeCode::Int32:
    case TypeCode::Int64:
    case TypeCode::Float32:
    case TypeCode::Float64:
    case TypeCode::String:
    case TypeCode::Array:
        return true;
    default:
        return false;
    }
}

/// Why a Python callable cannot stand for a function of this signature, or nothing. The call forms
/// a Python callable cannot fill -- `with` arguments, `var` parameters, a rest parameter -- and the
/// types that do not cross are refused at the argument, where the boundary is, rather than inside
/// a call the host is already in the middle of.
std::optional<std::string> callbackSignatureProblem(const FunctionType *declared) {
    if (declared->isOpen()) {
        return "a callback of a generic signature is not one this binding carries";
    }
    if (declared->withTypesCount() != 0 || declared->hasWithRest()) {
        return "a callback with `with` parameters is not one this binding carries";
    }
    if (declared->hasRest()) {
        return "a callback with a rest parameter is not one this binding carries";
    }
    if (declared->hasConstas()) {
        return "a callback with a `constas` parameter is not one this binding carries";
    }
    for (size_t k = 0; k < declared->normTypesCount(); ++k) {
        if (declared->normIsVarAt(k)) {
            return "a callback with a `var` parameter is not one this binding carries";
        }
        if (!crossesToPython(declared->normTypeAt(k))) {
            return "its parameter " + std::to_string(k + 1) + " has type " +
                   declared->normTypeAt(k)->toString() + ", which is not one this binding carries";
        }
    }
    if (!declared->hasExitType()) {
        return "its result type is not known";
    }
    Type *exit = declared->exitType();
    if (exit != nullptr && exit->code() != TypeCode::Void && !crossesFromPython(exit)) {
        return "its result type " + exit->toString() + " is not one this binding carries";
    }
    return std::nullopt;
}

/// A Camel function value whose native entry calls a Python callable; defined beside the entry,
/// after the conversions it uses.
Function *makeCallbackValue(PyObject *callable, FunctionType *declared);

/// Converts one Python argument to the slot its declared type asks for. `prepared` is the array
/// the value was adopted into when the call's argument types were read: an array argument is
/// adopted once, and used as it stands here.
std::optional<std::string>
convertArgument(PyObject *object, Type *declared, Arguments &out, Array *prepared = nullptr) {
    switch (declared->code()) {
    case TypeCode::Bool:
        if (!PyBool_Check(object)) {
            return "expected a bool";
        }
        out.slots.push_back(camel::core::rtdata::toSlot<bool>(object == Py_True));
        return std::nullopt;
    case TypeCode::Int32:
    case TypeCode::Int64: {
        if (!PyLong_Check(object)) {
            return "expected an int";
        }
        const long long value = PyLong_AsLongLong(object);
        if (value == -1 && PyErr_Occurred()) {
            PyErr_Clear();
            return "the int does not fit a 64-bit integer";
        }
        if (declared->code() == TypeCode::Int32) {
            if (value < INT32_MIN || value > INT32_MAX) {
                return "the int does not fit an i32";
            }
            out.slots.push_back(camel::core::rtdata::toSlot<int32_t>(int32_t(value)));
        } else {
            out.slots.push_back(camel::core::rtdata::toSlot<int64_t>(int64_t(value)));
        }
        return std::nullopt;
    }
    case TypeCode::Float32:
    case TypeCode::Float64: {
        if (!PyFloat_Check(object) && !PyLong_Check(object)) {
            return "expected a float";
        }
        const double value = PyFloat_AsDouble(object);
        if (value == -1.0 && PyErr_Occurred()) {
            PyErr_Clear();
            return "the number is not a float";
        }
        if (declared->code() == TypeCode::Float32) {
            out.slots.push_back(camel::core::rtdata::toSlot<float>(float(value)));
        } else {
            out.slots.push_back(camel::core::rtdata::toSlot<double>(value));
        }
        return std::nullopt;
    }
    case TypeCode::String: {
        std::string text;
        if (auto problem = textOf(object, text)) {
            return problem;
        }
        String *value = String::from(text, camel::core::mm::autoSpace());
        out.root(declared, value);
        out.slots.push_back(camel::core::rtdata::toSlot<String *>(value));
        return std::nullopt;
    }
    case TypeCode::Array: {
        auto *declaredArray = static_cast<ArrayType *>(declared);
        Array *array        = prepared;
        if (array == nullptr) {
            if (auto problem = adoptArray(object, array, "numeric")) {
                return problem;
            }
        }
        Type *element = declaredArray->elemType();
        if (element != nullptr && element->code() != array->dtype()) {
            return "its element type is not the parameter's " +
                   std::string(element->toString());
        }
        // A value of another rank or extent does not enter a position that states its shape; the
        // explicit conversion is `as` in Camel, so a Python caller is refused rather than given a
        // view of the wrong shape.
        if (!fitsDeclaredShape(array, declaredArray)) {
            return "its shape is " + shapeOf(array) + ", but the parameter expects " +
                   std::string(declaredArray->toString());
        }
        // The block of an imported array is external and freed by the producer's deleter; the
        // array itself is a heap object and must be rooted for the call. One adopted when the
        // argument types were read is rooted already.
        if (prepared == nullptr) {
            out.root(declared, array);
        }
        out.slots.push_back(camel::core::rtdata::toSlot<Array *>(array));
        return std::nullopt;
    }
    case TypeCode::Function: {
        if (!PyCallable_Check(object)) {
            return "expected a callable";
        }
        auto *declaredFunction = static_cast<FunctionType *>(declared);
        if (auto problem = callbackSignatureProblem(declaredFunction)) {
            return problem;
        }
        Function *value = makeCallbackValue(object, declaredFunction);
        out.root(declared, value);
        out.slots.push_back(camel::core::rtdata::toSlot<Function *>(value));
        return std::nullopt;
    }
    default:
        return "its type " + std::string(declared->toString()) + " is not one this binding carries";
    }
}

// ---- result conversion -----------------------------------------------------

/// The capsule destructors the DLPack protocol prescribes: a consumer that has renamed the capsule
/// to "used_dltensor..." has taken the memory over, and this one has not, so it releases it here.
/// The export retained the block, and the managed tensor's deleter drops that reference.
void capsuleDestructor(PyObject *capsule) {
    if (PyCapsule_IsValid(capsule, "dltensor")) {
        void *raw = PyCapsule_GetPointer(capsule, "dltensor");
        if (raw != nullptr) {
            auto *managed = static_cast<camel::core::array::DLManagedTensor *>(raw);
            if (managed->deleter != nullptr) {
                managed->deleter(managed);
            }
        } else {
            PyErr_Clear();
        }
    }
}

void versionedCapsuleDestructor(PyObject *capsule) {
    if (PyCapsule_IsValid(capsule, "dltensor_versioned")) {
        void *raw = PyCapsule_GetPointer(capsule, "dltensor_versioned");
        if (raw != nullptr) {
            auto *managed = static_cast<camel::core::array::DLManagedTensorVersioned *>(raw);
            if (managed->deleter != nullptr) {
                managed->deleter(managed);
            }
        } else {
            PyErr_Clear();
        }
    }
}

/// `legacy_dlpack(capsule)`: a "dltensor_versioned" capsule as the legacy "dltensor" capsule over
/// the same memory, for a consumer that predates DLPack 1.0. The versioned capsule is consumed.
/// The legacy form cannot say the memory is read-only: the caller marks the array it makes.
PyObject *legacyDlpack(PyObject *, PyObject *capsule) {
    if (!PyCapsule_CheckExact(capsule) || !PyCapsule_IsValid(capsule, "dltensor_versioned")) {
        PyErr_SetString(PyExc_TypeError, "legacy_dlpack takes an unconsumed dltensor_versioned capsule");
        return nullptr;
    }
    auto *versioned = static_cast<camel::core::array::DLManagedTensorVersioned *>(
        PyCapsule_GetPointer(capsule, "dltensor_versioned"));
    auto *legacy = camel::core::array::toLegacyDLPack(versioned);
    PyObject *result = PyCapsule_New(legacy, "dltensor", &capsuleDestructor);
    if (result == nullptr) {
        legacy->deleter(legacy);
        return nullptr;
    }
    // The legacy tensor owns the versioned one from here on.
    if (PyCapsule_SetName(capsule, "used_dltensor_versioned") != 0) {
        PyErr_Clear();
    }
    return result;
}

/// The Python object a returned slot stands for. `type` is the function's declared result type,
/// so an array comes back as a DLPack capsule and a number as a Python number.
PyObject *toPython(slot_t value, Type *type) {
    if (type == nullptr || type->code() == TypeCode::Void) {
        Py_RETURN_NONE;
    }
    if (TupleType *nullable = camel::core::type::asNullable(type)) {
        (void)nullable;
        if (value == NullSlot) {
            Py_RETURN_NONE;
        }
        value = camel::core::rtdata::nullablePayload(value);
        type  = camel::core::type::asNullable(type)->payloadType();
        if (type == nullptr) {
            Py_RETURN_NONE;
        }
    }
    switch (type->code()) {
    case TypeCode::Bool:
        return PyBool_FromLong(camel::core::rtdata::fromSlot<bool>(value) ? 1 : 0);
    case TypeCode::Int32:
        return PyLong_FromLong(camel::core::rtdata::fromSlot<int32_t>(value));
    case TypeCode::Int64:
        return PyLong_FromLongLong(camel::core::rtdata::fromSlot<int64_t>(value));
    case TypeCode::Float32:
        return PyFloat_FromDouble(double(camel::core::rtdata::fromSlot<float>(value)));
    case TypeCode::Float64:
        return PyFloat_FromDouble(camel::core::rtdata::fromSlot<double>(value));
    case TypeCode::String: {
        const auto *text = camel::core::rtdata::fromSlot<String *>(value);
        if (text == nullptr) {
            Py_RETURN_NONE;
        }
        return PyUnicode_FromStringAndSize(text->data(), Py_ssize_t(text->size()));
    }
    case TypeCode::Array: {
        auto *array = camel::core::rtdata::fromSlot<Array *>(value);
        if (array == nullptr) {
            Py_RETURN_NONE;
        }
        if (!array->isCompact() || camel::core::type::scalarDataLayout(array->dtype()) == nullptr) {
            PyErr_SetString(
                PyExc_TypeError,
                "only an array of numeric scalars can be handed to Python through DLPack");
            return nullptr;
        }
        // The array is a value that other Camel values may share, so what Python gets is
        // read-only: the DLPack 1.0 flag says so, and the wrapper marks the NumPy view.
        auto *managed = camel::core::array::toDLPackVersioned(array);
        PyObject *capsule =
            PyCapsule_New(managed, "dltensor_versioned", &versionedCapsuleDestructor);
        if (capsule == nullptr) {
            managed->deleter(managed);
            return nullptr;
        }
        return capsule;
    }
    case TypeCode::Tuple: {
        const auto *tuple     = camel::core::rtdata::fromSlot<Tuple *>(value);
        const auto *tupleType = static_cast<const TupleType *>(type);
        if (tuple == nullptr) {
            Py_RETURN_NONE;
        }
        PyObject *result = PyTuple_New(Py_ssize_t(tupleType->size()));
        if (result == nullptr) {
            return nullptr;
        }
        for (size_t i = 0; i < tupleType->size(); ++i) {
            PyObject *item = toPython(tuple->get<slot_t>(i), tupleType->typeAt(i));
            if (item == nullptr) {
                Py_DECREF(result);
                return nullptr;
            }
            // `PyTuple_SET_ITEM` is a macro over the tuple's struct, which the limited API does
            // not describe; `PyTuple_SetItem` is the function form, and it steals the reference
            // on the same terms -- including on failure, where CPython releases `item` itself.
            if (PyTuple_SetItem(result, Py_ssize_t(i), item) != 0) {
                Py_DECREF(result);
                return nullptr;
            }
        }
        return result;
    }
    default:
        PyErr_Format(
            PyExc_TypeError, "this binding does not carry a result of type %s",
            type->toString().c_str());
        return nullptr;
    }
}

// ---- host callables --------------------------------------------------------
//
// A Python callable handed to a Camel parameter of function type becomes a Camel function value:
// a value whose target is native (Function::createNative), whose entry is the trampoline below,
// and whose closure holds the callable and the signature it was converted against. The closure is
// a tuple of one field of the binding's own type, registered GC-traced: a function value's closure
// is traced through its field types, so a capture that holds a Python object must be a value the
// collector reads through. The field is a ForeignResourceObject whose resource is the callable
// and one Python reference the value owns; the collector runs the resource's deleter when the
// value is gone, and the deleter takes the GIL before it drops the reference.

/// The type of the one field in a callback value's closure. Registered once in the OtherType
/// registry, like every type a module adds; the GC-traced flag is what makes the closure's field
/// a counted, traced value.
constexpr const char *kCallableTypeName   = "python::Callable";
constexpr const char *kCallableTypeMangle = "python.callable";
constexpr std::string_view kCallableKind  = "python.Callable";

class CallableType final : public camel::core::type::OtherType {
  public:
    static CallableType *get();

    std::string toString() const override { return kCallableTypeName; }
    std::string mangle() const override { return kCallableTypeMangle; }
    Type *clone(bool deep = false) const override;
    bool equals(Type *other) const override;
    camel::core::type::CastSafety castSafetyFrom(Type *source) const override;
    bool assignableFrom(Type *source) const override;
    camel::core::type::OtherType *cloneWithParams(std::span<Type *const> params) const override;

  private:
    explicit CallableType(TypeCode type) : camel::core::type::OtherType(type) {}
};

CallableType *CallableType::get() {
    static CallableType *instance = nullptr;
    static std::once_flag once;
    std::call_once(once, [] {
        const TypeCode code = camel::core::type::registerOtherType(
            kCallableTypeName,
            camel::core::type::TypeFlag::GC_Traced);
        instance = static_cast<CallableType *>(camel::core::type::TypeTable::instance().internOther(
            code,
            std::span<const uintptr_t>(),
            [&code]() -> Type * {
                void *memory =
                    camel::core::mm::permSpace().alloc(sizeof(CallableType), alignof(CallableType));
                ASSERT(memory != nullptr, "Failed to allocate CallableType from permSpace");
                return new (memory) CallableType(code);
            }));
    });
    return instance;
}

Type *CallableType::clone(bool) const { return get(); }

bool CallableType::equals(Type *other) const {
    return other != nullptr && other->isOtherType() && other->code() == code();
}

camel::core::type::CastSafety CallableType::castSafetyFrom(Type *source) const {
    return equals(source) ? camel::core::type::CastSafety::Safe
                          : camel::core::type::CastSafety::Forbidden;
}

bool CallableType::assignableFrom(Type *source) const { return equals(source); }

camel::core::type::OtherType *CallableType::cloneWithParams(std::span<Type *const>) const {
    // The callback type takes no arguments.
    return get();
}

/// The GIL, held for the scope of a call the runtime makes into Python. The extension is entered
/// from Python, so the thread calling in already holds it and the guard is the re-entrant path;
/// the collector's finalizer can run a foreign resource's deleter on its own thread, where it is
/// not held.
class PythonGIL {
  public:
    PythonGIL() : state_(PyGILState_Ensure()) {}
    ~PythonGIL() { PyGILState_Release(state_); }
    PythonGIL(const PythonGIL &)            = delete;
    PythonGIL &operator=(const PythonGIL &) = delete;

  private:
    PyGILState_STATE state_;
};

/// What a callback value's closure field holds: the Python callable (one reference, owned by the
/// value) and the signature the callable was converted against, a type of the interned type table
/// that lives as long as the program does.
struct CallableHolder {
    PyObject *callable;
    const FunctionType *declared;
};

void deleteCallableHolder(void *resource) {
    auto *holder = static_cast<CallableHolder *>(resource);
    if (holder == nullptr) {
        return;
    }
    PyObject *callable = holder->callable;
    delete holder;
    if (callable != nullptr && Py_IsInitialized()) {
        const PythonGIL held;
        Py_DECREF(callable);
    }
}

/// A wrapper that owns one reference to `callable`; the caller hands its reference over.
ForeignResourceObject *wrapCallable(PyObject *callable, const FunctionType *declared) {
    auto *holder = new CallableHolder{callable, declared};
    try {
        return ForeignResourceObject::create(
            camel::core::mm::autoSpace(),
            ForeignResourceDescriptor{
                .kind                    = std::string(kCallableKind),
                .deleter                 = deleteCallableHolder,
                .clone                   = {},
                .trace                   = {},
                .containsCamelReferences = false,
                .finalizable             = true,
                .movable                 = true,
                .pinned                  = false,
            },
            holder);
    } catch (...) {
        deleteCallableHolder(holder);
        throw;
    }
}

/// The Python error the interpreter has set becomes a fault of this run; the boundary turns it
/// into the exception the Python caller sees. The error is taken off the interpreter first, so
/// the report names it.
[[noreturn]] void raisePythonCallbackFault(const std::string &what) {
    const std::string detail = takePythonError();
    camel::core::error::throwRuntimeFault(
        camel::core::error::RuntimeDiag::RuntimeError,
        "the Python callback " + what + " (" + detail + ")");
}

/// The entry of a callback value: one call of the Python callable its closure holds. The declared
/// signature converts both ways -- a Camel argument to the Python object its parameter's type
/// gives, the answer back into the result type. The arguments the interpreter hands in are
/// borrowed (the caller keeps them alive); the result is a reference this entry owns, as a
/// callee's answer is.
slot_t callableEntry(
    const Function *self, std::span<const slot_t> normal, std::span<const slot_t> with,
    uint32_t depth, camel::core::context::Context &context) {
    (void)with;
    (void)depth;
    (void)context;
    const Tuple *closure = self->tuple();
    const auto *wrapper =
        closure != nullptr && closure->size() >= 1
            ? camel::core::rtdata::fromSlot<ForeignResourceObject *>(closure->get<slot_t>(0))
            : nullptr;
    if (wrapper == nullptr || wrapper->kind() != kCallableKind) {
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            "the Python callback value has no callable in its closure");
    }
    const auto *holder = wrapper->resourceAs<CallableHolder>();
    if (holder == nullptr || holder->callable == nullptr || holder->declared == nullptr) {
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            "the Python callback value has no callable in its closure");
    }
    const FunctionType *declared = holder->declared;
    if (normal.size() != declared->normTypesCount()) {
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            "the Python callback value was called with " + std::to_string(normal.size()) +
                " argument(s), its signature takes " + std::to_string(declared->normTypesCount()));
    }
    // The callable is called with the GIL held: the entry runs on the thread that called into the
    // extension. Every argument is converted before the callable runs, so no Camel value is read
    // across Python code that may come back into the runtime and collect.
    PyObject *arguments = PyTuple_New(Py_ssize_t(normal.size()));
    if (arguments == nullptr) {
        raisePythonCallbackFault("could not build its argument tuple");
    }
    for (size_t k = 0; k < normal.size(); ++k) {
        PyObject *item = toPython(normal[k], declared->normTypeAt(k));
        if (item == nullptr) {
            Py_DECREF(arguments);
            raisePythonCallbackFault("could not convert argument " + std::to_string(k + 1));
        }
        if (PyTuple_SetItem(arguments, Py_ssize_t(k), item) != 0) {
            Py_DECREF(arguments);
            raisePythonCallbackFault("could not build its argument tuple");
        }
    }
    PyObject *answer = PyObject_CallObject(holder->callable, arguments);
    Py_DECREF(arguments);
    if (answer == nullptr) {
        raisePythonCallbackFault("raised");
    }
    const Type *resultType = declared->hasExitType() ? declared->exitType() : nullptr;
    if (resultType == nullptr || resultType->code() == TypeCode::Void) {
        Py_DECREF(answer);
        return NullSlot;
    }
    Arguments converted;
    if (auto problem = convertArgument(answer, const_cast<Type *>(resultType), converted)) {
        Py_DECREF(answer);
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::RuntimeError,
            "the Python callback answered a value that is not a " + resultType->toString() + ": " +
                *problem);
    }
    const slot_t result = converted.slots.front();
    Py_DECREF(answer);
    return result;
}

/// A Camel function value for a Python callable: a native target whose entry is `callableEntry`,
/// and a closure of one field that holds the wrapper owning the Python reference. The value is
/// born with one reference; the caller's argument list roots it for the call.
Function *makeCallbackValue(PyObject *callable, FunctionType *declared) {
    static TupleType *closureLayout = TupleType::create(std::vector<Type *>{CallableType::get()});
    Py_INCREF(callable);
    ForeignResourceObject *wrapper = wrapCallable(callable, declared);
    const RootHandle wrapperRoot(
        camel::core::mm::autoSpace(),
        wrapper,
        CallableType::get(),
        "python callback");
    NativeFunctionTarget target;
    target.entry       = &callableEntry;
    target.normalCount = uint32_t(declared->normTypesCount());
    target.withCount   = uint32_t(declared->withTypesCount());
    Function *value = Function::createNative(target, closureLayout, camel::core::mm::autoSpace());
    auto *live      = wrapperRoot.getAs<ForeignResourceObject>();
    value->tuple()->set<slot_t>(
        0,
        camel::core::rtdata::toSlot<ForeignResourceObject *>(live),
        closureLayout);
    // The closure holds its own reference to the wrapper now; the one the wrapper was made with
    // is given back here, as a container's write gives back what it replaced.
    live->releaseCount();
    return value;
}

// ---- reports from the runtime ---------------------------------------------

/// The Error structure of an error value (core/rtdata/tagged.h): kind, message, location.
Report reportOfErrorValue(slot_t fallible) {
    Report r;
    r.fault = true;
    r.stage = "run";
    const auto *info = camel::core::rtdata::fromSlot<const Struct *>(
        camel::core::rtdata::fallibleError(fallible));
    if (info == nullptr) {
        r.name    = "UnhandledError";
        r.message = "the function failed and left no Error structure";
        return r;
    }
    const auto text = [&](std::string_view field) {
        const auto *s = info->get<const String *>(camel::core::type::errorFieldIndex(field));
        return s != nullptr ? s->toString() : std::string();
    };
    r.name    = text("kind");
    r.message = text("message");
    const std::string location = text("location");
    // `file:line:column`, read from the right: a file name may contain a colon. An error an
    // operator made names the operator instead and has no position (entry_args.cpp, the same
    // reading `camel` itself does when an unhandled error reaches the exit of `main`).
    const size_t last = location.rfind(':');
    if (last != std::string::npos && last > 0) {
        const size_t first = location.rfind(':', last - 1);
        if (first != std::string::npos) {
            const auto number = [&](size_t from, size_t to, size_t &out) {
                const char *begin = location.data() + from;
                const char *end   = location.data() + to;
                const auto parsed = std::from_chars(begin, end, out);
                return begin != end && parsed.ec == std::errc() && parsed.ptr == end && out > 0;
            };
            if (number(first + 1, last, r.line) && number(last + 1, location.size(), r.column)) {
                r.file = location.substr(0, first);
            }
        }
    }
    if (r.file.empty() && !location.empty()) {
        r.message += " (made by " + location + ", which records no position)";
    }
    r.text = "error[" + r.name + "]: " + r.message;
    return r;
}

/// A diagnostic the compiler stored, in the parts the exception carries. The rendering is the
/// diagnostic's own (`Diagnostic::toText`), which is what `camel` prints.
Report reportOfDiagnostic(const camel::core::error::Diagnostic &d) {
    Report r;
    r.name       = d.name;
    r.code       = "0x" + camel::core::error::Diagnostic::hex8(d.diagCode());
    r.message    = d.message;
    r.suggestion = d.suggestion;
    r.stage      = d.stage;
    r.file       = camel::core::error::diagnosticPath(d);
    if (const auto range = camel::core::error::resolveSourceRange(d.range, d.sourceContext)) {
        r.line   = range->start.line + 1;
        r.column = range->start.character + 1;
    }
    r.text = d.toText();
    return r;
}

/// The first error of a module that would not compile, with its position; a module that failed
/// without storing one keeps the reason `problem` gave.
Report reportOfLibrary(
    const std::string &problem,
    const std::shared_ptr<camel::core::module::UserDefinedModule> &module) {
    if (module != nullptr && module->diagnostics() != nullptr) {
        const auto errors = module->diagnostics()->errors();
        if (!errors.empty()) {
            return reportOfDiagnostic(*errors.front());
        }
    }
    Report r;
    r.name    = "LibraryUnavailable";
    r.message = problem;
    r.text    = "error: " + problem;
    return r;
}

// ---- the Session type ------------------------------------------------------

Report reportOfCurrentException() noexcept;

struct SessionObject {
    PyObject_HEAD
    std::string entryDir;
    std::vector<std::string> includeDirs;
};

/// `_camel.Session(entry_dir=None, search_dirs=())`.
PyObject *sessionNewImpl(PyTypeObject *type, PyObject *args, PyObject *kwargs) {
    static const char *names[] = {"entry_dir", "search_dirs", nullptr};
    PyObject *entryDirObject   = Py_None;
    PyObject *searchDirsObject = nullptr;
    if (!PyArg_ParseTupleAndKeywords(
            args, kwargs, "|OO", const_cast<char **>(names), &entryDirObject, &searchDirsObject)) {
        return nullptr;
    }
    // `type->tp_alloc(type, 0)` is the same call -- a heap type from `PyType_FromSpec` carries
    // `PyType_GenericAlloc` in that slot -- and it is the form the limited API can make: the slot
    // is a member of an opaque `PyTypeObject`.
    auto *self = reinterpret_cast<SessionObject *>(PyType_GenericAlloc(type, 0));
    if (self == nullptr) {
        return nullptr;
    }
    new (&self->entryDir) std::string();
    new (&self->includeDirs) std::vector<std::string>();
    if (entryDirObject != Py_None) {
        std::string text;
        if (auto problem = textOf(entryDirObject, text)) {
            PyErr_Format(PyExc_TypeError, "entry_dir: %s", problem->c_str());
            Py_DECREF(self);
            return nullptr;
        }
        self->entryDir = text;
    }
    if (searchDirsObject != nullptr && searchDirsObject != Py_None) {
        PyObject *iterator = PyObject_GetIter(searchDirsObject);
        if (iterator == nullptr) {
            PyErr_SetString(PyExc_TypeError, "search_dirs must be an iterable of str");
            Py_DECREF(self);
            return nullptr;
        }
        PyObject *item = nullptr;
        while ((item = PyIter_Next(iterator)) != nullptr) {
            std::string text;
            if (auto problem = textOf(item, text)) {
                PyErr_Format(PyExc_TypeError, "search_dirs item: %s", problem->c_str());
                Py_DECREF(item);
                Py_DECREF(iterator);
                Py_DECREF(self);
                return nullptr;
            }
            self->includeDirs.push_back(text);
            Py_DECREF(item);
        }
        Py_DECREF(iterator);
        if (PyErr_Occurred()) {
            Py_DECREF(self);
            return nullptr;
        }
    }
    return reinterpret_cast<PyObject *>(self);
}

PyObject *sessionNew(PyTypeObject *type, PyObject *args, PyObject *kwargs) {
    try {
        return sessionNewImpl(type, args, kwargs);
    } catch (...) {
        CAMEL_RAISE(reportOfCurrentException());
    }
}

void sessionDealloc(PyObject *self) {
    auto *session = reinterpret_cast<SessionObject *>(self);
    session->entryDir.~basic_string();
    session->includeDirs.~vector();
    // A type built from a spec is a heap type: releasing an instance releases the type it took a
    // reference on (the `Py_INCREF` of `type_call`). The memory goes back the way
    // `PyType_GenericAlloc` took it -- `PyObject_Malloc`, because this type carries no
    // `Py_TPFLAGS_HAVE_GC` -- rather than through `tp_free`, a member the limited API hides.
    PyTypeObject *type = Py_TYPE(self);
    PyObject_Free(self);
    Py_DECREF(type);
}

/// The report of the C++ exception being handled: a fault of the runtime, a diagnostic of the
/// compiler, or any other failure of the host, as the Camel diagnostic text the exception carries.
/// Called from a `catch` block; no exception leaves it.
Report reportOfCurrentException() noexcept {
    try {
        try {
            throw;
        } catch (const camel::core::error::RuntimeFault &fault) {
            // The same construction src/stdlib/std/cpp/standalone_bridge.cpp uses for a fault of an
            // operator: the catalogue entry plus the ten strings the format has.
            std::array<std::string, 10> a;
            for (size_t i = 0; i < fault.formatArgs().size() && i < a.size(); ++i) {
                a[i] = fault.formatArgs()[i];
            }
            const auto rendered =
                camel::core::error::DiagnosticBuilder::of(fault.diag(), nullptr)
                    .commit(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]);
            Report r;
            r.fault      = true;
            r.stage      = "run";
            r.name       = rendered.name;
            r.code       = "0x" + camel::core::error::Diagnostic::hex8(rendered.diagCode());
            r.suggestion = rendered.suggestion;
            r.message    = rendered.message;
            r.text       = rendered.toText();
            return r;
        } catch (const camel::core::error::Diagnostic &diagnostic) {
            return reportOfDiagnostic(diagnostic);
        } catch (const std::exception &e) {
            Report r;
            r.fault   = true;
            r.stage   = "run";
            r.name    = "HostFailure";
            r.message = e.what();
            r.text    = std::string("error: ") + e.what();
            return r;
        }
    } catch (...) {
        Report r;
        r.fault   = true;
        r.stage   = "run";
        r.name    = "HostFailure";
        r.message = "the host failed in a way it cannot describe";
        r.text    = "error: " + r.message;
        return r;
    }
}

/// The Camel type of a Python argument at a host call, and the array the value was adopted into
/// when it is one. A host call has no call expression to write a generic export's type arguments
/// in, so its type parameters are fixed from the types of the values the caller passed (design
/// principles 13.3): a bool is `bool`, an int is `int`, a float is `float`, a str is `string`,
/// and an array of numeric scalars is an array of its element type and shape. A value of no such
/// type (a tuple, None, an object that offers neither a DLPack capsule nor `__dlpack__`) has no
/// type here: an ordinary function's declared type is what refuses it, and no generic candidate
/// takes it. `why` says what went wrong when the value looked like an array and was not one.
struct ArgumentShape {
    Type *type   = nullptr;
    Array *array = nullptr; ///< adopted here, null unless the argument is a DLPack array
    std::string why;        ///< a refusal from the adoption; empty when the value had a type
};

ArgumentShape shapeOfArgument(PyObject *object) {
    ArgumentShape shape;
    if (PyBool_Check(object)) {
        shape.type = Type::Bool();
        return shape;
    }
    if (PyLong_Check(object)) {
        shape.type = Type::Int();
        return shape;
    }
    if (PyFloat_Check(object)) {
        shape.type = Type::Float();
        return shape;
    }
    if (PyUnicode_Check(object)) {
        shape.type = Type::String();
        return shape;
    }
    if (PyCapsule_CheckExact(object) || PyObject_HasAttrString(object, "__dlpack__")) {
        if (auto problem = adoptArray(object, shape.array, "numeric")) {
            shape.why = *problem;
            return shape;
        }
        std::vector<int64_t> extents(shape.array->rank());
        for (size_t i = 0; i < extents.size(); ++i) {
            extents[i] = shape.array->dim(i);
        }
        shape.type = ArrayType::create(Type::create(shape.array->dtype()), extents);
        return shape;
    }
    PyErr_Clear(); // the attribute probe can leave an error that is not the caller's
    return shape;
}

/// `session.call(library, function, args)` -> the function's value. `args` is a tuple; each item
/// is converted to the declared type of the parameter it stands for.
PyObject *sessionCallImpl(PyObject *self, PyObject *args) {
    auto *session    = reinterpret_cast<SessionObject *>(self);
    const char *library  = nullptr;
    const char *function = nullptr;
    PyObject *arguments  = nullptr;
    if (!PyArg_ParseTuple(args, "ssO", &library, &function, &arguments)) {
        return nullptr;
    }
    if (!PyTuple_Check(arguments)) {
        PyErr_SetString(PyExc_TypeError, "args must be a tuple");
        return nullptr;
    }

    const context_ptr_t context = ensureHost(session->entryDir, session->includeDirs);

    // Read every argument's Camel type first: a generic export's instance is fixed from those
    // types (design principles 13.3), and an array is adopted here, once, and handed to the
    // conversion below. `PyTuple_GET_SIZE` / `PyTuple_GET_ITEM` read the tuple's struct directly
    // and are not in the limited API; `PyTuple_Size` / `PyTuple_GetItem` are their function forms.
    // The function form of the getter can report a bad index, which the macro could not, so the
    // read is checked.
    Arguments converted;
    const Py_ssize_t given = PyTuple_Size(arguments);
    std::vector<ArgumentShape> shapes;
    shapes.reserve(size_t(given));
    for (Py_ssize_t i = 0; i < given; ++i) {
        PyObject *item = PyTuple_GetItem(arguments, i);
        if (item == nullptr) {
            // In range by construction, so this is a tuple that violates its own contract rather
            // than a bad argument; say so instead of handing a null object to the converter.
            PyErr_Clear();
            Report r;
            r.name    = "ArgumentNotReadable";
            r.message = "argument " + std::to_string(i + 1) + " of " + function +
                        " could not be read from the tuple";
            r.text    = "error: " + r.message;
            CAMEL_RAISE(r);
        }
        ArgumentShape shape = shapeOfArgument(item);
        if (shape.array != nullptr) {
            converted.root(shape.type, shape.array);
        }
        shapes.push_back(std::move(shape));
    }
    std::vector<Type *> argumentTypes;
    argumentTypes.reserve(shapes.size());
    for (const ArgumentShape &shape : shapes) {
        argumentTypes.push_back(shape.type);
    }

    std::string problem;
    std::optional<camel::core::error::DiagLabel> errorLocation;
    camel::runtime::DefinitionStore::LibraryLookup lookup;
    std::shared_ptr<const camel::core::error::Diagnostic> errorCause;
    const auto found = context->definitions().hostFunction(
        library,
        function,
        argumentTypes,
        problem,
        &errorLocation,
        &lookup,
        &errorCause);
    if (!found) {
        // A generic call's refusal is the compile-time diagnostic itself, at the declaration;
        // anything else is the runtime's own report of why the module or the function is
        // unavailable. In that report the name says which of the three mistakes it is; the
        // message stays the runtime's own wording (`problem`), which is what a Camel caller is
        // told too.
        Report r = errorCause != nullptr ? reportOfDiagnostic(*errorCause)
                                         : reportOfLibrary(problem, lookup.module);
        if (r.line == 0 && errorLocation.has_value()) {
            r.file = errorLocation->path;
            if (const auto range = camel::core::error::resolveSourceRange(
                    errorLocation->range, context->sourceContext())) {
                r.line   = range->start.line + 1;
                r.column = range->start.character + 1;
            }
        }
        if (lookup.absent) {
            r.name = lookup.declaresUnexported ? "FunctionNotExported" : "NoSuchExport";
        }
        CAMEL_RAISE(r);
    }

    camel::runtime::GCGraph *graph = found->graph;
    const FunctionType *signature  = graph->funcType();
    if (signature == nullptr) {
        Report r;
        r.name    = "LibraryFunctionHasNoSignature";
        r.message = "the compiled graph of " + std::string(library) + "::" + function +
                    " has no function type";
        r.text = "error: " + r.message;
        CAMEL_RAISE(r);
    }
    if (size_t(given) != signature->normTypesCount()) {
        Report r;
        r.name  = "ArgumentCountMismatch";
        r.message = std::string(function) + " takes " +
                    std::to_string(signature->normTypesCount()) + " argument(s), " +
                    std::to_string(given) + " given";
        r.text = "error: " + r.message;
        CAMEL_RAISE(r);
    }

    for (Py_ssize_t i = 0; i < given; ++i) {
        PyObject *item = PyTuple_GetItem(arguments, i);
        if (item == nullptr) {
            // In range by construction, so this is a tuple that violates its own contract rather
            // than a bad argument; say so instead of handing a null object to the converter.
            PyErr_Clear();
            Report r;
            r.name    = "ArgumentNotReadable";
            r.message = "argument " + std::to_string(i + 1) + " of " + function +
                        " could not be read from the tuple";
            r.text = "error: " + r.message;
            CAMEL_RAISE(r);
        }
        Type *declared = signature->normTypeAt(size_t(i));
        if (auto why = convertArgument(item, declared, converted, shapes[size_t(i)].array)) {
            Report r;
            r.name    = "ArgumentNotConvertible";
            r.message = "argument " + std::to_string(i + 1) + " of " + function + ": " + *why;
            r.text    = "error: " + r.message;
            CAMEL_RAISE(r);
        }
    }

    // The scheduler runs the function's graph once. Nothing is caught here but the faults of the
    // runtime itself: a fault of the program is a value (`T!`), not an exception, and is read
    // below.
    slot_t result = NullSlot;
    try {
        NodeVMSchedPass vm(context);
        result = vm.callGraph(
            found->program, graph, std::span<const slot_t>(converted.slots.data(),
                                                            converted.slots.size()));
    } catch (...) {
        CAMEL_RAISE(reportOfCurrentException());
    }

    Type *resultType = signature->hasExitType() ? signature->exitType() : nullptr;
    if (TupleType *fallible = camel::core::type::asFallible(resultType)) {
        if (camel::core::rtdata::isErrorValue(result)) {
            CAMEL_RAISE(reportOfErrorValue(result));
        }
        result     = camel::core::rtdata::falliblePayload(result);
        resultType = fallible->payloadType();
    }
    // The result is a heap object that the next Camel safepoint may move: root it until the
    // Python object holding its data exists.
    std::optional<RootHandle> resultRoot;
    if (result != NullSlot && resultType != nullptr &&
        (resultType->code() == TypeCode::Array || resultType->code() == TypeCode::String)) {
        resultRoot.emplace(
            camel::core::mm::autoSpace(),
            reinterpret_cast<camel::core::rtdata::Object *>(result), resultType, "python result");
    }
    return toPython(result, resultType);
}

/// The entry the interpreter calls. A C++ exception that crossed it would end the process, so
/// every failure of the host is a `CamelError` here.
PyObject *sessionCall(PyObject *self, PyObject *args) {
    try {
        return sessionCallImpl(self, args);
    } catch (...) {
        CAMEL_RAISE(reportOfCurrentException());
    }
}

PyMethodDef sessionMethods[] = {
    {"call", sessionCall, METH_VARARGS,
     "call(library, function, args) -> object\n\n"
     "Runs an exported, non-generic function of a Camel module and gives its value."},
    {nullptr, nullptr, 0, nullptr},
};

/// The type is built from a spec (`PyType_FromSpec`) rather than a filled-in `PyTypeObject`: the
/// struct has more than fifty positional fields, and naming only the five slots this type uses is
/// how the header itself does it (Include/object.h).
PyType_Slot sessionSlots[] = {
    {Py_tp_new, reinterpret_cast<void *>(sessionNew)},
    {Py_tp_dealloc, reinterpret_cast<void *>(sessionDealloc)},
    {Py_tp_methods, sessionMethods},
    {Py_tp_doc, const_cast<char *>("One Camel runtime: a context, its module search paths and "
                                   "the libraries it has compiled.")},
    {0, nullptr},
};

PyType_Spec sessionSpec = {
    "camel._camel.Session", sizeof(SessionObject), 0, Py_TPFLAGS_DEFAULT, sessionSlots};

// ---- the module ------------------------------------------------------------

PyMethodDef moduleMethods[] = {
    {"legacy_dlpack", legacyDlpack, METH_O,
     "legacy_dlpack(capsule) -> capsule\n\n"
     "A dltensor_versioned capsule as a legacy dltensor capsule over the same memory."},
    {nullptr, nullptr, 0, nullptr},
};

/// The module owns the host: a Python host tears its context down here, while the interpreter and
/// the registry the compile graphs registered in are still alive.
void moduleFree(void *) { releaseHost(); }

struct PyModuleDef camelModule = {
    PyModuleDef_HEAD_INIT,
    "_camel",
    "The Camel runtime behind `import camel`.",
    -1,
    moduleMethods,
    nullptr,
    nullptr,
    nullptr,
    moduleFree,
};

} // namespace

PyMODINIT_FUNC PyInit__camel(void) {
    PyObject *sessionType = PyType_FromSpec(&sessionSpec);
    if (sessionType == nullptr) {
        return nullptr;
    }

    PyObject *module = PyModule_Create(&camelModule);
    if (module == nullptr) {
        Py_DECREF(sessionType);
        return nullptr;
    }
    if (PyModule_AddObjectRef(module, "Session", sessionType) < 0) {
        Py_DECREF(sessionType);
        Py_DECREF(module);
        return nullptr;
    }
    Py_DECREF(sessionType);

    CamelErrorType = PyErr_NewExceptionWithDoc(
        "camel.CamelError",
        "Base class of everything this binding raises: the parts are attributes and the rendered "
        "report is str().",
        nullptr, nullptr);
    DiagnosticErrorType = PyErr_NewExceptionWithDoc(
        "camel.DiagnosticError",
        "A diagnostic of the compiler, carrying name, code, message, suggestion, stage and the "
        "position file/line/column.",
        CamelErrorType, nullptr);
    FaultErrorType = PyErr_NewExceptionWithDoc(
        "camel.FaultError",
        "A fault of the run, carrying the kind, the message and, when the error value recorded "
        "one, the position file/line/column.",
        CamelErrorType, nullptr);
    if (CamelErrorType == nullptr || DiagnosticErrorType == nullptr || FaultErrorType == nullptr) {
        Py_DECREF(module);
        return nullptr;
    }
    if (PyModule_AddObjectRef(module, "CamelError", CamelErrorType) < 0 ||
        PyModule_AddObjectRef(module, "DiagnosticError", DiagnosticErrorType) < 0 ||
        PyModule_AddObjectRef(module, "FaultError", FaultErrorType) < 0) {
        Py_DECREF(module);
        return nullptr;
    }
    return module;
}
