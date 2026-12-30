// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "module.h"
#include "camel/core/context/context.h"
#include "camel/core/error/runtime.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/type.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/native.h"
#include "camel/core/type/other.h"
#include "camel/core/type/resolver.h"
#include "camel/utils/env.h"
#include "camel/utils/log.h"
#include "embed.h"
#include "ensure.h"
#include "executor.h"
#include "operators.h"

#include "registrations.gen.h"
#include <exception>
#include <initializer_list>
#include <mutex>
#include <string>
#include <vector>

using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::type;

namespace py = pybind11;

namespace {

// The venv check the module has always made before creating the interpreter. It is made at the
// module's first use now, not at `import` (design principles 3.1), so a program that imports
// `python` and never calls one of its operators does not read the environment at all.
void checkActiveVenvVersion() {
    if (camel::pyembed::activeVenvMatchesBuild())
        return;
    throwRuntimeFault(
        RuntimeDiag::RuntimeError,
        "python module version mismatch (checked at the first use of python, not by import): "
        "current build binds Python " +
            std::to_string(PY_MAJOR_VERSION) + "." + std::to_string(PY_MINOR_VERSION) +
            ", but active environment reports " + camel::pyembed::activeVenvVersion() +
            ". Use a matching venv, or provide routed multi-version bridges.");
}

} // namespace

PythonModule::PythonModule(context_ptr_t ctx) : BuiltinModule("python", ctx) {
    camel::core::type::registerNativeType("python", "PyObject", getPyObjectType());
}

module_ptr_t PythonModule::create(context_ptr_t ctx) { return std::make_shared<PythonModule>(ctx); }

// What interpreter is running and which environment it came from, logged once at the first use.
static void logInterpreterMetadata() {
    try {
        py::module_ sys     = py::module_::import("sys");
        std::string version = py::str(sys.attr("version")).cast<std::string>();
        std::string exe     = py::str(sys.attr("executable")).cast<std::string>();
        std::string prefix  = py::str(sys.attr("prefix")).cast<std::string>();
        // Which environment this is comes from the one place that chooses it, so the tag below
        // names the same environment whose packages the run reads.
        const std::optional<ActivePythonEnvironment> active = activePythonEnvironment();
        std::string envTag  = "none";
        std::string envPath = "-";
        if (active.has_value()) {
            envTag  = active->conda ? "conda" : "venv";
            envPath = active->path;
        }
        std::string verLine = version;
        if (const auto nl = verLine.find('\n'); nl != std::string::npos) {
            verLine.resize(nl);
        }
        CAMEL_LOG_INFO_S("PythonModule", "run | python | {}", verLine);
        CAMEL_LOG_INFO_S("PythonModule", "run | python | executable {}", exe);
        CAMEL_LOG_INFO_S(
            "PythonModule",
            "run | python | prefix {} | env={} | {}",
            prefix,
            envTag,
            envPath);
    } catch (...) {
        CAMEL_LOG_WARN_S("PythonModule", "run | python | could not read sys metadata");
    }
}

bool PythonModule::load() {
    if (loaded_)
        return true;
    // `import` executes no code (design principles 3.1): loading registers the executor and the
    // purity of the operators, which the declaration loader needs, and nothing that touches
    // CPython. The interpreter is created by the first operator call (`ensurePythonInterpreter`),
    // or attached to when `pyplot` created it first.
    ::camel::registrations::python::installExecutorFactories(context_);
    // The purity of every operator of the module (design principles 3.3), which the declaration
    // loader requires before it accepts a body-less declaration (`Builder::declareNativeOperator`,
    // src/compile/src/gir/builder_modules.cpp#declareNativeOperator). All nine are effectful: each
    // one observes or advances the interpreter, which no argument names. `exec`, `eval`, `run_file`
    // and `call` execute arbitrary Python; `attr` and `to_string` may run a descriptor, a property
    // or `__str__`; `import_module` runs a module body and writes `sys.modules`; `to_py` creates
    // an object whose identity and reference count are interpreter state and `from_py` reads an
    // object that Python code can have changed. None is state-only: their state is the
    // interpreter, not a variable of the program.
    camel::core::OperatorTable::instance().declare(
        "python",
        {{"exec", false},
         {"eval", false},
         {"run_file", false},
         {"import_module", false},
         {"attr", false},
         {"call", false},
         {"to_string", false},
         {"to_py", false},
         {"from_py", false}});
    // What the nine touch, in the record and not only in the word above: the interpreter, which
    // no argument names and which the program does not own, so a call is a use of everything in
    // the order the program writes it -- `stdlib/python.cml` says the same in prose. A call reads
    // and writes every resource, the record `uses [*, var *]` states: it depends on what the
    // interpreter and the outside world held before it (a module already imported, an object
    // already changed, a file already written) and may change any of them. That is the reading an
    // undeclared operator gets (docs/reference/evaluation.cn.md 6.6), stated here so the type of
    // every function in this module says it.
    {
        const auto usesEverything =
            camel::core::sem::externalGlobal(camel::core::sem::AccessMode::ReadModifyWrite);
        camel::core::OperatorTable::instance().declareResources(
            "python",
            {{"exec", usesEverything},
             {"eval", usesEverything},
             {"run_file", usesEverything},
             {"import_module", usesEverything},
             {"attr", usesEverything},
             {"call", usesEverything},
             {"to_string", usesEverything},
             {"to_py", usesEverything},
             {"from_py", usesEverything}});
    }
    loaded_ = true;
    return true;
}

void ensurePythonInterpreter(camel::core::context::Context &ctx) {
    // Once for the module object: the environment check, the creation (or the attachment) and the
    // entry directory. The creation itself is guarded across modules by
    // `camel::pyembed::ensureInitialized`, so `pyplot` and this module cannot both create one.
    static std::once_flag firstUse;
    std::call_once(firstUse, [&ctx] {
        checkActiveVenvVersion();
        try {
            camel::pyembed::ensureInitialized();
        } catch (const std::exception &e) {
            throwRuntimeFault(
                RuntimeDiag::RuntimeError,
                std::string(
                    "Failed to initialise python's embedded Python interpreter at its "
                    "first use: ") +
                    e.what());
        }
        // The interpreter exists here (created now, or by `pyplot` earlier) and the GIL is free:
        // take it for the path sync and the metadata line, and give it back at the end.
        py::gil_scoped_acquire gil;
        camel::pyembed::ensureContextPathsInPath(ctx);
        logInterpreterMetadata();
    });
}

extern "C" {

Module *camel_module_create_python(Context *ctx) {
    return new PythonModule(ctx->shared_from_this());
}
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(python, "python", createPythonExecutor);

namespace camel::pyembed {

void ensureContextPathsInPath(camel::core::context::Context &ctx) {
    if (!Py_IsInitialized())
        return;
    try {
        py::module_ sys      = py::module_::import("sys");
        py::module_ os       = py::module_::import("os");
        py::object normalize = py::cpp_function([&os](const std::string &value) {
            py::object pathMod = os.attr("path");
            return pathMod.attr("normcase")(pathMod.attr("normpath")(value));
        });
        py::list path        = sys.attr("path");
        detail::prepend_path_if_missing(path, normalize, ctx.entryDir());
    } catch (...) {
        // Failing to add a path does not block the interpreter.
    }
}

} // namespace camel::pyembed
