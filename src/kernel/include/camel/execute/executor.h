// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

#pragma once

#include "camel/core/context/context.h"
#include "camel/core/context/frame.h"
#include "camel/core/operator.h"
#include "camel/core/type.h"

#include <functional>
#include <memory>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <vector>

/// The kernel of a pass (`camel/execute/pass/params.h`): named here, not included, so the executor
/// layer keeps its include set and a kernel stays a kernel module's type.
struct PassDescriptor;

class Executor : public std::enable_shared_from_this<Executor> {
  protected:
    camel::core::context::context_ptr_t context_;

    std::unordered_map<std::string, operator_t> opsMap_;

    /// The protocol this executor answers for (`std` in `std:cxx::cse`), set by the manager on the
    /// executor its factory built: the pass kernels are the protocol's table
    /// (`recordExecutorPassKernel`), so a kernel is asked for through the executor of its protocol.
    std::string protocol_;

  public:
    Executor(
        camel::core::context::context_ptr_t ctx, std::unordered_map<std::string, operator_t> ops)
        : context_(ctx), opsMap_(ops) {};
    virtual ~Executor() = default;

    std::optional<operator_t> find(const std::string &uri);
    std::string getNameOfAnOperator(const operator_t &op);

    void setProtocol(std::string protocol) { protocol_ = std::move(protocol); }
    /// The pass kernel the protocol registered under `name` (`cxx::cse` for `std:cxx::cse`), or
    /// null: a pass written in C++ is a native operator, and its one implementation is filed here,
    /// in the table of the protocol that owns the operator. A pass written in Camel has no entry --
    /// it is an ordinary function the pipeline calls through the reference executor, and its kernel
    /// registration in `camel_pass.cpp` is removed with that bridge (step 4).
    std::shared_ptr<const ::PassDescriptor> passKernel(const std::string &name) const;
    /// Installs one kernel of this executor's protocol (called when the executor is built, from the
    /// registrations the modules made at load time).
    void recordPassKernel(std::string name, std::shared_ptr<const ::PassDescriptor> kernel) {
        passKernels_.insert_or_assign(std::move(name), std::move(kernel));
    }

  protected:
    /// The pass kernels of this protocol. Filled when the executor is built (`ExecutorManager`), so
    /// a kernel is answered by the executor of its protocol rather than by the operator table.
    std::unordered_map<std::string, std::shared_ptr<const ::PassDescriptor>> passKernels_;
};

/// The operator that answers a call of a pass a module filed a kernel for: one function for every
/// such pass, because the pass is the URI the call names. Running a pass is the standard library's
/// work (src/stdlib/std/exec/pass_call_operator.cpp), so the operator is installed from there
/// while the program loads and the executor asks for it here; until it is installed a filed kernel
/// answers no operator.
void setPassCallOperator(operator_t op);

/// The macro a pass call operator is written with. The unit that answers the passes a program names
/// as values writes one `CAMEL_PASS_CALL_OPERATOR` naming the operator, and
/// `scripts/gen-registrations.mjs` collects it into that unit's `registrations.gen.*` table, which
/// the unit's entry walks:
///
///     CAMEL_PASS_CALL_OPERATOR(passCall, camel::execute::passCallOperator);
///
/// The macro defines a function, and nothing is handed over while the library loads. The slot holds
/// one operator, so a unit's table carries one use of this macro.
#define CAMEL_PASS_CALL_OPERATOR(name, ...)                                                        \
    namespace camel::pass_call_operators {                                                         \
    void camelPassCallOperator_##name() { ::setPassCallOperator(&__VA_ARGS__); }                   \
    }

using executor_ptr_t = std::shared_ptr<Executor>;

/// An executor factory, registered for the process by its unit's install entry and not while the
/// library loads.
///
/// A factory written as a bare call in a module's `load` is tied to no table a reader can
/// enumerate, and a static link takes only the object files something references: a module's own
/// source can be dropped, and the protocol it answers then has no executor at all -- no error, no
/// entry, a call that fails somewhere else.
///
/// This macro defines a function, and nothing runs at load time. `scripts/gen-registrations.mjs`
/// collects every use of it into the unit's `registrations.gen.*` table, and the unit's entry calls
/// `installExecutorFactories` while it installs, so a protocol appears exactly when its unit -- a
/// module, or the kernel's built-in entry -- is installed. The registration is the process's
/// (`setInstalledExecutorFactory`): the protocol answers the same way in every context, and the
/// factory is handed the context it builds for.
///
/// The macro is the whole of the fact: there is no second list to keep in step, and a factory whose
/// macro the table does not carry is a check failure rather than a protocol that quietly has no
/// executor.
///
///     CAMEL_EXECUTOR_FACTORY(env, "env", createEnvExecutor);
///
/// `make` is called with the context the executor is built for, and `protocol` is the one it
/// answers. A call made by an install entry rather than by a module's `load` has no context to
/// hand over, and the registration's owner is then the runtime.
#define CAMEL_EXECUTOR_FACTORY(name, protocol, make)                                               \
    namespace camel::executor_factories {                                                          \
    void camelExecutorFactory_##name(::camel::core::context::context_ptr_t ctx) {                  \
        ::setInstalledExecutorFactory(                                                             \
            protocol,                                                                              \
            make,                                                                                  \
            ctx ? ctx->loadingModuleName() : ::std::string());                                     \
    }                                                                                              \
    }

/// A factory for a protocol's executor, registered once for the process and taking the context it
/// is building the executor for: the context exists when the factory is asked, not when it is
/// registered, so a factory never holds one.
using installed_executor_factory_t =
    std::function<executor_ptr_t(camel::core::context::context_ptr_t ctx)>;

/// Registers the executor factory of `protocol` for every context this process builds, and returns
/// nothing: `owner` is the module whose `load` is registering it, empty for the runtime's own
/// entries. The runtime's install entry calls this for the protocols the library answers itself
/// (`std`, and the built-in operators' `""` and `array`), and a module's `load` for its own
/// protocol. A context takes the factory the first time the protocol is asked for, so a host that
/// loads no module still has the protocols the runtime answers.
///
/// One registration per protocol. The same owner registering a protocol again is idempotent -- a
/// module loaded in a second context registers the same table and nothing changes -- while a
/// different owner registering a registered protocol stops the process and names both, because a
/// protocol has one executor and the second table would otherwise answer "no such operator" far
/// from the module that made the mistake.
void setInstalledExecutorFactory(
    std::string protocol, installed_executor_factory_t factory, std::string owner = {});

class ExecutorManager {
  private:
    camel::core::context::context_ptr_t context_;
    mutable std::unordered_map<std::string, executor_ptr_t> loadedExecutors;
    // find() loads an executor on the first use of its protocol, and parallel schedulers call
    // it from several workers at once. The mutex guards the map.
    mutable std::shared_mutex loadedExecutorsMutex;
    bool factoryRegistered(const std::string &protocol) const;
    // The operators whose result may cross the bridge (signatureOf): a small, explicit table, so a
    // module opts in per operator instead of every operator having to say it cannot.
    mutable std::unordered_map<std::string, std::string> bridgeSignatures;

  public:
    // The executor manager is a member of its context, so its back-reference to that context must
    // not own it: an owning one would keep the context alive through the context's own member. As
    // in Module, the conversion belongs in the constructor rather than at the construction site,
    // which is Context::create alone.
    ExecutorManager(camel::core::context::context_ptr_t ctx)
        : context_(ctx ? ctx->handle() : camel::core::context::context_ptr_t{}) {};
    ~ExecutorManager() = default;

    std::optional<operator_t> find(const std::string &uri) const;
    /// find() for whoever must not import a module by asking: the operator when the executor of
    /// its protocol is loaded or registered already, nothing when finding it would import the
    /// module first (or when there is no such operator).
    std::optional<operator_t> findWithoutImport(const std::string &uri) const;
    std::string getNameOfAnOperator(const operator_t &op) const;

    /// The kernel of the pass `uri`, asked of the executor of its protocol: `std:cxx::cse` is asked
    /// of the `std` executor under `cxx::cse`. Nothing when the protocol has no executor (a pass
    /// written in Camel belongs to its module, not to a protocol with a native executor).
    std::shared_ptr<const ::PassDescriptor> passKernelOf(const std::string &uri) const;

    /// The generic signature of an operator whose *result* may cross the bridge into a generated
    /// program as a runtime object (`tensor:ones` and its family), or nothing when the operator has
    /// not been declared bridgeable. The signature says which kind of value it returns -- the
    /// concrete type of one call is an instance fact and is described by the call site, because a
    /// result like `T[..]` depends on the type argument and on the shape argument.
    std::optional<std::string> signatureOf(const std::string &uri) const;

    /// Declares that the result of `uri` may cross the bridge, with the generic signature `sig`.
    /// Only the modules that offer such an operator call this; every other operator stays unknown
    /// to signatureOf() and the bridge refuses to carry its result.
    void declareBridgeSignature(std::string uri, std::string sig) const;
};

using exec_mgr_uptr_t = std::unique_ptr<ExecutorManager>;
