// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#include "camel/execute/executor.h"
#include "camel/core/context/context.h"
#include "camel/core/context/frame.h"
#include "camel/core/effect_trace.h"
#include "camel/core/error/diagnostics.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/execute/pass/params.h"
#include "camel/profile/operators.h"
#include "camel/runtime/install.h"
#include "camel/utils/log.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <vector>

using namespace camel::core::error;
using namespace camel::core::context;

namespace {

/// The kernels of the passes written in C++, filed by the operator URI they were registered under.
/// This is their home: a pass written in C++ is a native operator of its protocol, so the store is
/// the executor layer's and the kernel module only asks through it (`PassKernelRegistry`). The
/// order registrations arrived is kept, because the help listing says so in that order.
struct PassKernelStore {
    std::mutex mutex;
    std::vector<std::string> order;
    std::map<std::string, std::shared_ptr<const ::PassDescriptor>> byUri;
};

PassKernelStore &passKernelStore() {
    static PassKernelStore store;
    return store;
}

std::shared_ptr<const ::PassDescriptor> lookupStoredPassKernel(const std::string &uri) {
    PassKernelStore &store = passKernelStore();
    std::lock_guard lock(store.mutex);
    const auto it = store.byUri.find(uri);
    return it == store.byUri.end() ? nullptr : it->second;
}

bool recordStoredPassKernel(
    const std::string &uri, std::shared_ptr<const ::PassDescriptor> kernel) {
    PassKernelStore &store = passKernelStore();
    std::lock_guard lock(store.mutex);
    if (store.byUri.find(uri) != store.byUri.end()) {
        return false;
    }
    store.order.push_back(uri);
    store.byUri.emplace(uri, std::move(kernel));
    return true;
}

void enumerateStoredPassKernels(std::vector<PassKernelEntry> &out) {
    PassKernelStore &store = passKernelStore();
    std::lock_guard lock(store.mutex);
    for (const std::string &uri : store.order) {
        const auto it = store.byUri.find(uri);
        if (it != store.byUri.end()) {
            out.push_back({uri, it->second});
        }
    }
}

const PassKernelRegistry kPassKernelRegistry = {
    &lookupStoredPassKernel,
    &recordStoredPassKernel,
    &enumerateStoredPassKernels,
};

/// Files the kernels of `protocol` in its executor: a pass written in C++ is a native operator of
/// that protocol, so its one implementation is filed in the executor of the module that owns it. A
/// pass written in Camel has no protocol executor -- it is an ordinary function the pipeline calls
/// through the reference executor, and `camel_pass.cpp`'s registration of it is the bridge the
/// fourth step removes.
void installPassKernels(Executor &executor, const std::string &protocol) {
    std::vector<PassKernelEntry> kernels;
    enumerateStoredPassKernels(kernels);
    for (const PassKernelEntry &entry : kernels) {
        const size_t pos = entry.uri.find(':');
        if (pos == std::string::npos || entry.uri.substr(0, pos) != protocol) {
            continue;
        }
        executor.recordPassKernel(entry.uri.substr(pos + 1), entry.kernel);
    }
}

} // namespace

std::shared_ptr<const ::PassDescriptor> Executor::passKernel(const std::string &name) const {
    const auto it = passKernels_.find(name);
    return it == passKernels_.end() ? nullptr : it->second;
}

namespace {

operator_t &installedPassCallOperator() {
    static operator_t op = nullptr;
    return op;
}

/// The executor factories the runtime installs for every context, by protocol
/// (`setInstalledExecutorFactory`). Filled once, by the install entry, before a host builds a
/// context -- so the map is written before anything reads it and needs no lock of its own; a
/// context reads it when it is asked for a protocol it has no factory of its own for, and files the
/// factory into its own map then.
std::map<std::string, installed_executor_factory_t> &installedExecutorFactories() {
    static std::map<std::string, installed_executor_factory_t> factories;
    return factories;
}

} // namespace

void setPassCallOperator(operator_t op) { installedPassCallOperator() = op; }

void setInstalledExecutorFactory(std::string protocol, installed_executor_factory_t factory) {
    // The first registration of a protocol stands: the install entry runs once, and a second call
    // (a host that installs twice) must not replace what the first one filed.
    installedExecutorFactories().emplace(std::move(protocol), std::move(factory));
}

std::optional<operator_t> Executor::find(const std::string &uri) {
    auto it = opsMap_.find(uri);
    if (it != opsMap_.end()) {
        return it->second;
    }
    // A pass the protocol filed a kernel for is a call, and one operator answers every such call:
    // the pass is the URI the call names, so nothing here is per-pass. This is the same rule the
    // core's own executor states with its map (`std:cxx::cse` is an entry there because `std` is
    // the protocol that owns it), said for every module: a module's pass is named as a value
    // because its module loaded it, not because a list here was edited (`registerModulePass`
    // files the kernel, `ExecutorManager` installs it in the executor on the way through).
    if (installedPassCallOperator() != nullptr && !protocol_.empty() &&
        lookupStoredPassKernel(protocol_ + ":" + uri) != nullptr) {
        // The call's traits are declared where the call is answered, and not where the kernel is
        // filed: a call of a pass is pure (its result is the program it hands back), and a pass
        // that no program calls is a word of the pipeline, whose facts about the operator table
        // are the pipeline's business and not a name the compiler may resolve. `std` states the
        // same fact for its own passes (`declareStdPassCallTraits`), in the same place: at the
        // entry the call enters.
        camel::core::OperatorTable::instance().set(protocol_ + ":" + uri, {.pure = true});
        return installedPassCallOperator();
    }
    return std::nullopt;
}

std::string Executor::getNameOfAnOperator(const operator_t &op) {
    for (const auto &[name, func] : opsMap_) {
        if (func == op) {
            return name;
        }
    }
    return "";
}

bool ExecutorManager::factoryRegistered(const std::string &protocol) const {
    std::shared_lock lock(loadedExecutorsMutex);
    if (executorFactories.find(protocol) != executorFactories.end()) {
        return true;
    }
    // A protocol the runtime installs for every context has a factory without this context having
    // registered one; `find` files it into this context's map the first time it is asked for.
    return installedExecutorFactories().find(protocol) != installedExecutorFactories().end();
}

void ExecutorManager::registerExecutorFactory(std::string name, executor_factory_t fact) {
    std::unique_lock lock(loadedExecutorsMutex);
    EXEC_WHEN_DEBUG(
        CAMEL_LOG_DEBUG_S("ExecMgr", "Registering executor factory for protocol: <{}>", name));
    // A protocol has one executor. A second registration replaces the first in this map, and every
    // operator of the replaced table answers "no such operator" from then on, while both modules
    // believe they are loaded: the failure is a call that cannot be resolved, far from the module
    // that made it. The refusal is not an assertion (a Release build compiles those out, which is
    // how the first two modules to do this stayed silent) and it does not merge the two tables
    // (which would decide the protocol's owner by accident). It stops the process where the second
    // registration happens, while both names are still known.
    const std::string owner = context_ != nullptr ? context_->loadingModuleName() : std::string();
    // A protocol the runtime installs itself is answered by that factory whatever a module asks
    // for: registering a second one here would file a factory that is never built. It is the same
    // mistake the check below reports, with the other owner, so it stops the process the same way.
    if (installedExecutorFactories().find(name) != installedExecutorFactories().end()) {
        std::fprintf(
            stderr,
            "protocol `%s` is registered by the runtime, and `%s` registers it again\n",
            name.c_str(),
            owner.c_str());
        std::fflush(stderr);
        std::abort();
    }
    const auto first = executorFactoryOwners.find(name);
    if (first != executorFactoryOwners.end()) {
        std::fprintf(
            stderr,
            "protocol `%s` is already registered by `%s`, and `%s` registers it again\n",
            name.c_str(),
            first->second.c_str(),
            owner.c_str());
        std::fflush(stderr);
        std::abort();
    }
    executorFactoryOwners[name] = owner;
    executorFactories[name]     = std::move(fact);
}

std::optional<operator_t> ExecutorManager::findWithoutImport(const std::string &uri) const {
    const size_t pos = uri.find(":");
    if (pos == std::string::npos || !factoryRegistered(uri.substr(0, pos))) {
        return std::nullopt;
    }
    // The protocol has a factory: find() loads its executor at most, it imports nothing.
    return find(uri);
}

std::optional<operator_t> ExecutorManager::find(const std::string &uri) const {
    const size_t pos = uri.find(":");
    if (pos == std::string::npos) {
        return std::nullopt;
    }
    const std::string protocol = uri.substr(0, pos);
    // With a trace file set by std::profile effect_trace="...", effectful operators are handed
    // out behind a logging trampoline (camel/core/effect_trace.h); otherwise wrap() returns the
    // operator unchanged.
    auto traced = [&uri](std::optional<operator_t> op) -> std::optional<operator_t> {
        if (op && camel::core::effect_trace::enabled()) {
            return camel::core::effect_trace::wrap(uri, *op);
        }
        return op;
    };
    bool coreProtocolMissed = false;
    {
        std::shared_lock lock(loadedExecutorsMutex);
        auto itExec = loadedExecutors.find(protocol);
        if (itExec != loadedExecutors.end()) {
            if (auto op = itExec->second->find(uri.substr(pos + 1))) {
                return traced(op);
            }
            // The core's operators are answered on the protocol the core takes, and their
            // executor is the built-in one, which is registered under the empty name a core URI
            // was written with: `std` is one module name, and its operators are filed in two
            // places by kind (`std:op/…` in the built-in executor, `std:cxx::…` in the std
            // library's), so a name the first does not answer is asked of the second here rather
            // than spelled a second way at the call site.
            if (protocol == camel::core::kCoreOperatorProtocol) {
                if (auto itCore = loadedExecutors.find(""); itCore != loadedExecutors.end()) {
                    return traced(itCore->second->find(uri.substr(pos + 1)));
                }
                // The built-in executor is loaded on first use like a module's, and the prelude's
                // declarations are read while the module that owns it is still loading: it is not
                // there to ask yet. The load below asks it; a name it does not answer is still
                // "no operator", not "an operator nobody had to implement".
                coreProtocolMissed = true;
            } else {
                return std::nullopt;
            }
        }
    }
    if (coreProtocolMissed) {
        static std::mutex coreLoadMutex;
        std::lock_guard loadLock(coreLoadMutex);
        {
            std::shared_lock lock(loadedExecutorsMutex);
            if (auto itCore = loadedExecutors.find(""); itCore != loadedExecutors.end()) {
                return traced(itCore->second->find(uri.substr(pos + 1)));
            }
        }
        if (!factoryRegistered("")) {
            return std::nullopt;
        }
        // The built-in executor is the core's own: its factory is registered when the module that
        // owns it loads, and that load is under way while the prelude's declarations are read, so
        // asking the module to import rather than building the executor from the factory would
        // answer "already loading" and leave every core URI unimplemented. Build it here.
        std::unique_lock coreLock(loadedExecutorsMutex);
        if (auto itCore = loadedExecutors.find(""); itCore != loadedExecutors.end()) {
            return traced(itCore->second->find(uri.substr(pos + 1)));
        }
        auto itCoreFact = executorFactories.find("");
        if (itCoreFact == executorFactories.end()) {
            return std::nullopt;
        }
        auto itCore = loadedExecutors.emplace("", itCoreFact->second()).first;
        itCore->second->setProtocol("");
        installPassKernels(*itCore->second, "");
        return traced(itCore->second->find(uri.substr(pos + 1)));
    }
    if (!factoryRegistered(protocol)) {
        // An operator of a module the program has not imported: the global `exit` is implemented in
        // the process module. Importing the module registers its executor.
        static std::mutex importMutex;
        std::lock_guard importLock(importMutex);
        if (!factoryRegistered(protocol)) {
            try {
                if (!context_ || !context_->importModule(protocol)) {
                    return std::nullopt;
                }
            } catch (const camel::core::error::Diagnostic &) {
                return std::nullopt; // no such module: the operator stays unknown
            }
        }
    }
    std::unique_lock lock(loadedExecutorsMutex);
    auto itExec = loadedExecutors.find(protocol);
    if (itExec == loadedExecutors.end()) {
        // The factory this context uses: the one a module registered with it, or -- when it has
        // none -- the one the runtime installs for every context (`setInstalledExecutorFactory`).
        // The second is handed the context it is building for, and its executor is this context's
        // from then on, loaded once like any other: nothing is filed back into the map a module's
        // registration writes, because this method answers questions rather than registering.
        executor_ptr_t made;
        if (const auto itFact = executorFactories.find(protocol);
            itFact != executorFactories.end()) {
            made = itFact->second();
        } else if (
            const auto itInstalled = installedExecutorFactories().find(protocol);
            itInstalled != installedExecutorFactories().end()) {
            made = itInstalled->second(context_);
        } else {
            return std::nullopt;
        }
        CAMEL_LOG_INFO_S("ExecMgr", "Loading executor for protocol <{}>", protocol);
        itExec = loadedExecutors.emplace(protocol, std::move(made)).first;
        // The executor now knows the protocol it answers for, and installs that protocol's pass
        // kernels: a pass written in C++ is a native operator of this protocol.
        itExec->second->setProtocol(protocol);
        installPassKernels(*itExec->second, protocol);
    }
    return traced(itExec->second->find(uri.substr(pos + 1)));
}

void ExecutorManager::declareBridgeSignature(std::string uri, std::string sig) const {
    bridgeSignatures.insert_or_assign(std::move(uri), std::move(sig));
}

std::optional<std::string> ExecutorManager::signatureOf(const std::string &uri) const {
    const auto it = bridgeSignatures.find(uri);
    if (it == bridgeSignatures.end()) {
        return std::nullopt;
    }
    return it->second;
}
std::string ExecutorManager::getNameOfAnOperator(const operator_t &tracedOp) const {
    const operator_t op = camel::profile::unwrapThunk(camel::core::effect_trace::unwrap(tracedOp));
    for (const auto &[protocol, executor] : loadedExecutors) {
        std::string name = executor->getNameOfAnOperator(op);
        if (!name.empty()) {
            return protocol + ":" + name;
        }
    }
    return "";
}

std::shared_ptr<const ::PassDescriptor>
ExecutorManager::passKernelOf(const std::string &uri) const {
    // A pass kernel is answered by the executor of its protocol: `std:cxx::cse` is asked of the
    // `std` executor under `cxx::cse`, the way every other native operator of `std` is asked of it.
    const size_t pos = uri.find(':');
    if (pos == std::string::npos || pos == 0 || pos + 1 >= uri.size()) {
        return nullptr;
    }
    const std::string protocol = uri.substr(0, pos);
    const std::string name     = uri.substr(pos + 1);
    {
        std::shared_lock lock(loadedExecutorsMutex);
        const auto itExec = loadedExecutors.find(protocol);
        if (itExec != loadedExecutors.end()) {
            if (std::shared_ptr<const ::PassDescriptor> kernel = itExec->second->passKernel(name)) {
                return kernel;
            }
            // An executor that was built before the kernel was filed still answers for it: the
            // store is the home, and the executor's table is filled from it on the way through.
            if (std::shared_ptr<const ::PassDescriptor> kernel = lookupStoredPassKernel(uri)) {
                itExec->second->recordPassKernel(name, kernel);
                return kernel;
            }
            return nullptr;
        }
    }
    if (!factoryRegistered(protocol)) {
        // No executor for this protocol: a pass written in Camel belongs to its module and has no
        // native implementation (the bridge the fourth step removes).
        return nullptr;
    }
    std::unique_lock lock(loadedExecutorsMutex);
    const auto itFact = executorFactories.find(protocol);
    if (itFact == executorFactories.end()) {
        return nullptr;
    }
    auto itExec = loadedExecutors.find(protocol);
    if (itExec == loadedExecutors.end()) {
        itExec = loadedExecutors.emplace(protocol, itFact->second()).first;
        itExec->second->setProtocol(protocol);
        installPassKernels(*itExec->second, protocol);
    }
    if (std::shared_ptr<const ::PassDescriptor> kernel = itExec->second->passKernel(name)) {
        return kernel;
    }
    if (std::shared_ptr<const ::PassDescriptor> kernel = lookupStoredPassKernel(uri)) {
        itExec->second->recordPassKernel(name, kernel);
        return kernel;
    }
    return nullptr;
}

namespace {

/// The answer the kernel module asks for: a pass kernel is the protocol executor's, so the lookup
/// the kernel holds is this one, and the executor layer hands it over in the install entry below.
std::shared_ptr<const ::PassDescriptor>
answerPassKernel(const context_ptr_t &ctx, const std::string &uri) {
    return ctx ? ctx->execMgr().passKernelOf(uri) : nullptr;
}

} // namespace

namespace camel::runtime::detail {

/// The runtime's install entry, not a constructor: the kernel declares the questions and never
/// answers them, so the store above (where a pass is filed) and the lookup below (who answers a
/// protocol) are handed over here, in the one call that also walks the kernel's table. The store
/// comes first, so the kernels that table carries land in it directly instead of waiting.
void installExecutorLayer() {
    setPassKernelRegistry(&kPassKernelRegistry);
    setPassKernelLookup(&answerPassKernel);
}

} // namespace camel::runtime::detail
