// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The rewrite module: rules as values, and the engines that apply them to a program.
 *
 * `rule name(params) { left => right }` is read as two functions of the same parameters and
 * `let name = __rule('name', ...)` (graph store 5.2: a rule is the shorthand of a pair of
 * functions; rewrite design 2 (second version) 8.5: the rule is a value); the front end writes
 * the import of this module itself. The engines, `rewrite`, `run`, `saturate` and `extract`, take
 * the rules as an array.
 *
 * The callable operators (`run` among them) are declared in `stdlib/rewrite.cml`; this
 * file keeps their kernels, the executor and their purity. The reserved groups the language's
 * `rule` and `fact` declarations compile to (`__rule`, `__rule_when`, `__rule_generic`,
 * `__fact`) have no callable Camel name, so they stay exported from here.
 */

#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/axis.h"
#include "camel/core/type/native.h"
#include "checkreport.h"
#include "pass_kernels.rewrite.generated.h"
#include "proof.h"
#include "rule.h"

#include "fact.h"

#include "../graph/handle.h"
#include "../graph/txn.h"

#include "camel/core/context/context.h"
#include "camel/core/context/context_runtime_facts.h"
#include "camel/core/data/composite/tuple.h"
#include "camel/core/data/primary.h"
#include "camel/core/mm.h"
#include "camel/core/mm/blocking.h"
#include "camel/core/mm/root_handle.h"
#include "camel/core/module/builtin.h"
#include "camel/core/operator_names.h"
#include "camel/core/operator_table.h"
#include "camel/core/operator_traits.h"
#include "camel/core/rtdata/array.h"
#include "camel/core/rtdata/equality.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/half.h"
#include "camel/core/rtdata/string.h"
#include "camel/core/rtdata/struct.h"
#include "camel/core/rtdata/tagged.h"
#include "camel/core/rtdata/tuple.h"
#include "camel/core/rtdata/variant.h"
#include "camel/core/type/composite/array.h"
#include "camel/core/type/composite/func.h"
#include "camel/core/type/composite/struct.h"
#include "camel/core/type/composite/tuple.h"
#include "camel/core/type/enum.h"
#include "camel/core/type/resolver.h"
#include "camel/core/type/typevar.h"
#include "camel/execute/executor.h"
#include "camel/execute/observer.h"
#include "camel/execute/pass/opt.h"
#include "camel/execute/pass/params.h"
#include "camel/execute/pass/registration.h"
#include "camel/execute/pass/warnings.h"
#include "camel/execute/shaped_operators.h"
#include "camel/graph/graph.h"
#include "camel/graph/graph_view.h"
#include "camel/nvm/schedule.h"
#include "camel/passes/opt/static_access.h"
#include "camel/runtime/core_facts.h"
#include "camel/runtime/draft_inline.h"
#include "camel/runtime/draft_session.h"
#include "camel/runtime/frozen_resource_owner.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/graph_walk.h"
#include "camel/runtime/operator_instance.h"
#include "camel/runtime/program.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/reachable.h"
#include "camel/runtime/rule_templates.h"
#include "camel/runtime/rules.h"
#include "camel/runtime/writings.h"
#include "camel/utils/assert.h"
#include "camel/utils/phase_timer.h"
#include "verify/translate.h"

#include "camel/core/error/diagnostics/messages/runtime.h"
#include "camel/core/operator_names.h"
#include "camel/runtime/env_table.h"
#include "registrations.gen.h"
#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <optional>
#include <ostream>
#include <random>
#include <set>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::rtdata;
using namespace camel::core::type;
using namespace camel::core::rtdata;
using camel::graphmod::Handle;
using camel::graphmod::HandleKind;
using camel::graphmod::HandleType;
using camel::rewritemod::CheckRow;
using camel::rewritemod::kPropositionEquality;
using camel::rewritemod::kPropositionErrorBound;
using camel::rewritemod::kPropositionRealEquality;
using camel::rewritemod::kVerdictProved;
using camel::rewritemod::kVerdictRefuted;
using camel::rewritemod::kVerdictSampled;
using camel::rewritemod::linkAfter;
using camel::rewritemod::linkBefore;
using camel::rewritemod::ProofObject;
using camel::rewritemod::renderRows;
using camel::rewritemod::RewriteRecord;
using camel::rewritemod::RuleCapture;
using camel::rewritemod::RuleObject;
using camel::rewritemod::RuleType;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GenericRuleEntry;
using camel::runtime::GenericRuleInstance;
using camel::runtime::RuleConditionAt;

namespace {

namespace mm     = camel::core::mm;
namespace rtdata = camel::core::rtdata;
namespace data   = camel::core::data;

/// The program the function's graph belongs to, as the context knows it. The closure base takes
/// this owner explicitly; a function value is never asked for its program here. The value's own
/// table says which program version holds it when a newer program shares the graph but carries
/// copied tables.
const camel::runtime::Program *ownerOf(Context &ctx, const ::Function *function) {
    if (function == nullptr || function->graph() == nullptr) {
        return nullptr;
    }
    return camel::core::context::ContextRuntimeFacts(ctx).programOfRuntimeGraphForFacts(
        *function->graph(),
        function->envTable());
}

/// The owner of the function value a handle names, or the closure the handle reads for a handle
/// of a published graph. The handle's function is not asked for its program.
const camel::runtime::Program *ownerOf(Context &ctx, const Handle *handle) {
    if (handle == nullptr) {
        return nullptr;
    }
    return handle->function() != nullptr ? ownerOf(ctx, handle->function()) : handle->closure();
}

/// The name one instance of a rule is written under, what the engines put in a step and what
/// `explain` names: the rule, the type tuple it was made at, and -- for a rule that declares `with`
/// parameters -- the values it was bound to. Both halves are the instance's key, so a reader of a
/// report tells `add_tile<int>(tile = 3)` from `add_tile<int>(tile = 0)` by the name itself
/// (design principles 7.4, 7.5).
std::string
instanceNameOf(const RuleObject &rule, const camel::runtime::GenericRuleInstance &instance) {
    if (instance.withText.empty()) {
        return std::format("{}<{}>", rule.name(), instance.typeText);
    }
    return std::format("{}<{}>({})", rule.name(), instance.typeText, instance.withText);
}

/// The value of one `with` parameter a rule value was bound to, as the compile-time datum an
/// instance is keyed by and reads from a static slot (design principles 7.4, 7.5): the kinds a
/// compile-time constant has. The argument is a value of the parameter's own type, which the call
/// that bound it held to it, so nothing is converted here. Null is returned for a type no instance
/// can be keyed by; the call that binds a rule's `with` parameter refuses one where it is written
/// (`RuleWithArgumentNotConstant`), so nothing reaches this.
data::data_ptr_t dataOfRuleValue(ArgsView &norm, size_t index) {
    type::Type *type = norm.type(index);
    if (type == nullptr) {
        return nullptr;
    }
    switch (type->code()) {
    case TypeCode::Int32:
        return std::make_shared<data::PrimaryData<int32_t>>(norm.get<int32_t>(index));
    case TypeCode::Int64:
        return std::make_shared<data::PrimaryData<int64_t>>(norm.get<int64_t>(index));
    case TypeCode::Float32:
        return std::make_shared<data::PrimaryData<float>>(norm.get<float>(index));
    case TypeCode::Float64:
        return std::make_shared<data::PrimaryData<double>>(norm.get<double>(index));
    case TypeCode::Bool:
        return std::make_shared<data::PrimaryData<bool>>(norm.get<rtdata::Bool>(index));
    case TypeCode::String:
        return std::make_shared<data::StringData>(std::string(norm.get<String *>(index)->view()));
    case TypeCode::Float16:
    case TypeCode::BFloat16:
        return std::make_shared<data::HalfData>(
            static_cast<uint16_t>(norm.get<rtdata::Int64>(index)),
            type);
    default:
        return nullptr;
    }
}

slot_t ruleKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto name = camel::core::internSymbol(norm.get<String *>(0)->view());
    // The seventh argument, when the declaration writes one, says the right side is an action
    // block (`=> edit { … }`, graph-editing README 16).
    const bool action = norm.size() > 6 && norm.get<rtdata::Bool>(6);
    auto *object      = RuleObject::create(
        name,
        norm.get<rtdata::Bool>(1),
        static_cast<camel::core::sem::PermissionMask>(norm.get<rtdata::Int64>(2)),
        static_cast<uint64_t>(norm.get<rtdata::Int64>(3)),
        norm.get<::Function *>(4),
        norm.get<::Function *>(5),
        nullptr,
        mm::autoSpace(),
        0,
        {},
        action);
    return toSlot(object);
}

slot_t ruleWhenKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto name = camel::core::internSymbol(norm.get<String *>(0)->view());
    // The eighth argument, when the declaration writes one, says the right side is an action block.
    const bool action = norm.size() > 7 && norm.get<rtdata::Bool>(7);
    auto *object      = RuleObject::create(
        name,
        norm.get<rtdata::Bool>(1),
        static_cast<camel::core::sem::PermissionMask>(norm.get<rtdata::Int64>(2)),
        static_cast<uint64_t>(norm.get<rtdata::Int64>(3)),
        norm.get<::Function *>(4),
        norm.get<::Function *>(5),
        norm.get<::Function *>(6),
        mm::autoSpace(),
        0,
        {},
        action);
    return toSlot(object);
}

/// `__rule_generic('name', two_way, needs, consts, module[, <the with values>])`: the maker of a
/// rule that is instantiated -- one whose head declares type parameters or `with` parameters. The
/// maker is given the key of the module that declares the rule (a fact of the declaration, the
/// same in every program that loads it) and the value of each `with` parameter, in the order the
/// declaration writes them: such a rule has no function values to hold, so it keeps the module key
/// and the values, and the engine makes its sides where it matches, one instance per type tuple
/// and set of values. The rule's entry is the one the program that runs the maker registered for
/// (module key, name): the entry is registered from the declaration before any body exists, so
/// the number the value keeps is this program's own and never a number written into a body.
slot_t genericRuleKernel(ArgsView &, ArgsView &norm, Context &context) {
    const std::string_view written = norm.get<String *>(0)->view();
    const auto name                = camel::core::internSymbol(written);
    uint64_t ruleId                = 0;
    if (norm.type(4) != nullptr && norm.type(4)->code() == TypeCode::String) {
        const std::string moduleKey(norm.get<String *>(4)->view());
        ruleId = camel::runtime::declaredRuleId(context, moduleKey, written);
        if (ruleId == 0) {
            throw std::runtime_error(
                std::format(
                    "the rule '{}' of module '{}' is not registered in this program's rule table "
                    "when "
                    "its value is made",
                    written,
                    moduleKey));
        }
    } else {
        // A maker call written by hand may pass a number of the rule table: the compiler writes
        // the module key instead, and a program writes every rule it makes as a top-level
        // declaration, so a body the compiler built carries a module key and never a number.
        ruleId = static_cast<uint64_t>(norm.get<rtdata::Int64>(4));
    }
    std::vector<data::data_ptr_t> withValues;
    // The rule's declaration read top-level values in its templates: each follows the `with`
    // values as (module key, name, value), and the rule value keeps them so that a condition made
    // for an instance can be closed over them. How many `with` values the declaration takes is a
    // fact of its entry, so the tail is read only after them.
    const size_t withCount = [&]() -> size_t {
        const auto *entry = camel::runtime::genericRuleEntry(context, ruleId);
        return entry != nullptr ? entry->withParams.size() : 0;
    }();
    for (size_t i = 5; i < 5 + withCount && i < norm.size(); ++i) {
        withValues.push_back(dataOfRuleValue(norm, i));
    }
    std::vector<RuleCapture> captures;
    for (size_t i = 5 + withCount; i + 2 < norm.size(); i += 3) {
        RuleCapture capture;
        capture.module = std::string(norm.get<String *>(i)->view());
        capture.name   = std::string(norm.get<String *>(i + 1)->view());
        capture.type   = norm.type(i + 2);
        capture.value  = norm.slot(i + 2);
        captures.push_back(std::move(capture));
    }
    auto *object = RuleObject::create(
        name,
        norm.get<rtdata::Bool>(1),
        static_cast<camel::core::sem::PermissionMask>(norm.get<rtdata::Int64>(2)),
        static_cast<uint64_t>(norm.get<rtdata::Int64>(3)),
        nullptr,
        nullptr,
        nullptr,
        mm::autoSpace(),
        ruleId,
        std::move(withValues),
        false,
        std::move(captures));
    return toSlot(object);
}

slot_t nameKernel(ArgsView &, ArgsView &norm, Context &) {
    return toSlot(String::from(std::string(norm.get<RuleObject *>(0)->name()), mm::autoSpace()));
}

slot_t twoWayKernel(ArgsView &, ArgsView &norm, Context &) {
    return toSlot<rtdata::Bool>(norm.get<RuleObject *>(0)->twoWay());
}

slot_t needsKernel(ArgsView &, ArgsView &norm, Context &) {
    return toSlot<rtdata::Int64>(norm.get<RuleObject *>(0)->needs());
}

slot_t constsKernel(ArgsView &, ArgsView &norm, Context &) {
    return toSlot<rtdata::Int64>(static_cast<int64_t>(norm.get<RuleObject *>(0)->constParams()));
}

/// One node VM a condition or an action block runs on: a run of its own -- one frame pool and one
/// count of open calls -- so two calls never run on one at once. A call that enters Camel code
/// takes a VM of its own; the pool below hands one out and takes it back, and nothing else holds a
/// VM across user code.
struct WhenVM {
    explicit WhenVM(Context &ctx) : pass(std::make_shared<NodeVMRunner>(ctx.shared_from_this())) {}
    std::shared_ptr<NodeVMRunner> pass;
};

/// The idle node VMs of one compiled rule set (or of one condition and action set a report
/// compiles for itself). A call takes an idle VM and makes a new one when none is idle, and puts
/// it back when the call ends: a worker never waits for a VM another worker runs Camel code on.
/// The mutex is held only while a VM is taken or put back, never across a call; the pool keeps up
/// to `kMaxIdle` returned VMs and drops the rest. The context outlives the pool, which lives in the
/// compiled rules the context keeps or in a local rule set a call compiles.
class WhenPool {
  public:
    static constexpr size_t kMaxIdle = 8;

    explicit WhenPool(Context &ctx) : context_(&ctx) {}

    /// An idle VM, or a new one when none is idle. The wait for the pool's lock is announced like
    /// any wait a condition does inside a GC region (`camel/core/mm/blocking.h`).
    std::shared_ptr<WhenVM> take() {
        {
            std::unique_lock<std::mutex> lock(mutex_, std::defer_lock);
            {
                mm::BlockingWaitScope wait;
                lock.lock();
            }
            if (!idle_.empty()) {
                std::shared_ptr<WhenVM> vm = std::move(idle_.back());
                idle_.pop_back();
                return vm;
            }
        }
        return std::make_shared<WhenVM>(*context_);
    }

    /// Keeps `vm` for the next call, or drops it when the pool already keeps `kMaxIdle`. A dropped
    /// VM is destroyed after the pool's lock is released.
    void put(std::shared_ptr<WhenVM> vm) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (idle_.size() < kMaxIdle) {
            idle_.push_back(std::move(vm));
        }
    }

  private:
    std::mutex mutex_;
    std::vector<std::shared_ptr<WhenVM>> idle_;
    Context *context_;
};

/// A rule value a compiled rule keeps: the root keeps it relocatable across a collection, and the
/// reference held beside the root keeps its count above zero when the compiled rule (kept for the
/// context's life) outlives the rule value it was made from. In count mode the root alone traces
/// and does not count, so the value would be freed while the compiled rule still named it. The
/// root is cleared before the reference is given back, so the value is not freed under a handle
/// that still names it.
class HeldRule final {
  public:
    HeldRule(RuleObject *rule, std::string name)
        : root_(mm::autoSpace(), rule, RuleType::get(), std::move(name)) {
        if (rule != nullptr) {
            rule->retainCount();
        }
    }
    ~HeldRule() {
        RuleObject *held = root_.getAs<RuleObject>();
        root_.reset(nullptr, nullptr);
        if (held != nullptr) {
            held->releaseCount();
        }
    }

    HeldRule(const HeldRule &)            = delete;
    HeldRule &operator=(const HeldRule &) = delete;
    HeldRule(HeldRule &&)                 = delete;
    HeldRule &operator=(HeldRule &&)      = delete;

    template <typename T> T *getAs() const noexcept { return root_.getAs<T>(); }

  private:
    mm::RootHandle root_;
};

/// A function value a compiled rule keeps: the root keeps it relocatable across a collection, and
/// the reference held beside the root keeps its count above zero when the compiled rule (kept for
/// the context's life) outlives the function value it was made from. In count mode the root alone
/// traces and does not count, so the value would be freed while the compiled rule still named it.
/// The root is cleared before the reference is given back, so the value is not freed under a handle
/// that still names it.
class HeldFunction final {
  public:
    HeldFunction(::Function *function, std::string name)
        : root_(mm::autoSpace(), function, nullptr, std::move(name)) {
        if (function != nullptr) {
            function->retainCount();
        }
    }
    ~HeldFunction() {
        ::Function *held = root_.getAs<::Function>();
        root_.reset(nullptr, nullptr);
        if (held != nullptr) {
            held->releaseCount();
        }
    }

    HeldFunction(const HeldFunction &)            = delete;
    HeldFunction &operator=(const HeldFunction &) = delete;
    HeldFunction(HeldFunction &&)                 = delete;
    HeldFunction &operator=(HeldFunction &&)      = delete;

    template <typename T> T *getAs() const noexcept { return root_.getAs<T>(); }

  private:
    mm::RootHandle root_;
};

/// The state a condition closure needs: the rule object, rooted and held by a reference so that
/// the closure can read the condition function from it after every safepoint and the rule value
/// stays alive as long as the compiled condition does, and the pool of node VMs the conditions and
/// actions of one compiled set run on (`WhenPool`). An instance of a generic rule has no rule
/// object to read: its program and its condition graph belong to the context, which pins it for
/// its own lifetime, and the fields after `pool` carry what the engine needs of the declaration the
/// instance was made from -- how many parameters the rule has, which of them are `const`, how many
/// the condition takes, and the name the messages use (camel/runtime/rule_templates.h). Its
/// condition is a function value like an ordinary rule's when the declaration captures top-level
/// values: the value holds the captures the declaration read, and `when` keeps it for as long as
/// this call description lives.
struct WhenCall {
    std::shared_ptr<HeldRule> rule;
    std::shared_ptr<WhenPool> pool;
    /// The instance's condition as a function value, when its declaration captures top-level
    /// values: the closure is filled from the rule value the instance was asked for. Null for an
    /// instance whose condition captures none (its graph is run directly) and for an ordinary rule
    /// (whose rule object holds the function).
    std::shared_ptr<HeldFunction> when;
    /// The instance, when the condition belongs to one: its program and its condition graph.
    // program-holder-exempt: kept-by-another-root -- an instance's program belongs to the
    // context, which pins it for its own lifetime (rule_templates.cpp).
    const camel::runtime::Program *program = nullptr;
    const camel::runtime::GCGraph *graph   = nullptr;
    /// The rule's own parameters as the condition takes them (one per rule parameter, a pack one
    /// parameter holding the array of its nodes), how many parameters the condition takes, and
    /// which of the rule's ports are `const`: one flag per left-side port, a pack's ports clear.
    size_t own           = 0;
    size_t arity         = 0;
    std::vector<uint8_t> constParams;
    /// How many ports of the left side each of the rule's parameters takes: one for an ordinary
    /// parameter and one per member for a pack parameter. Empty when the rule writes no pack (one
    /// port each).
    std::vector<uint32_t> paramPorts;
    /// The name the messages use.
    std::string name;
};

/// A VM taken from a pool for one condition or action block call and returned when the call ends.
/// The pool's mutex is not held while the call runs; only the call's own VM is.
struct WhenLease {
    explicit WhenLease(const WhenCall &call) : pool(call.pool), vm(pool->take()) {}
    ~WhenLease() { pool->put(std::move(vm)); }
    WhenLease(const WhenLease &)            = delete;
    WhenLease &operator=(const WhenLease &) = delete;

    std::shared_ptr<WhenPool> pool;
    std::shared_ptr<WhenVM> vm;
    WhenVM *operator->() const { return vm.get(); }
};

/// A node handle for a parameter of a condition: it names the transaction the writings belong to,
/// which is the only way a handle can be in a draft.
Handle *nodeHandleOf(camel::runtime::DraftWritings &writings, camel::runtime::gc_node_ref_t ref) {
    return Handle::createInTransaction(writings.transaction(), ref, nullptr, mm::autoSpace());
}

/// The same node as a handle of the graph a match was made on. A view block names its graph with
/// a published Graph handle and the match is read against that graph; a node of it is a handle of
/// the published program, which no transaction owns and which stays valid as long as the function
/// the view read. An edit block names its draft and a node of it belongs to the transaction.
Handle *matchNodeHandleOf(
    camel::runtime::DraftWritings &writings, camel::runtime::gc_node_ref_t ref,
    Handle *graphHandle) {
    if (graphHandle != nullptr && graphHandle->transaction() == nullptr) {
        return Handle::create(
            HandleKind::Node,
            graphHandle->function(),
            graphHandle->closure(),
            graphHandle->graph(),
            ref,
            nullptr,
            mm::autoSpace());
    }
    return nodeHandleOf(writings, ref);
}

/// Whether a rule's condition holds at this match (rewrite design 2 (second version) 1). A `const`
/// parameter is the constant's value, of the type the parameter is declared with, so the guard is
/// written on the value (`c > 0.0`) instead of reading it out of a node. Every other parameter is
/// a Node handle of the draft being rewritten. The condition's last parameters are the hidden node
/// parameters of the `const` ones -- one per `const` parameter, whether or not the condition writes
/// `node_of` for it -- which is what `node_of(c)` was rewritten to at build time; a `const`
/// parameter reaches its node only through them. A parameter the left side does not use names no
/// node and faults when it is read.
bool callWhen(const WhenCall &call, const camel::runtime::Match &match) {
    // The rule is read from the rooted handle, and the errors below read it again from there: a
    // condition is Camel code, so making the argument handles below collects, and a RuleObject the
    // engine held by address across one of those safepoints would be stale. The closure that calls
    // this holds only the WhenCall, whose RootHandle the collector keeps up to date. An instance of
    // a generic rule has no rule object: how many parameters the rule has and which are `const` was
    // read from the declaration through its root when the instance was made, and the call
    // description has carried those copies since.
    const RuleObject *rule = call.rule != nullptr ? call.rule->getAs<RuleObject>() : nullptr;
    const size_t arity =
        rule != nullptr ? static_cast<size_t>(rule->when()->graph()->funcType()->normTypesCount())
                        : call.arity;
    const size_t own =
        rule != nullptr ? static_cast<size_t>(rule->lhs()->graph()->normPorts().size()) : call.own;
    // Which ports are `const`: an ordinary rule's declaration bits say it per parameter, which is
    // one port each; an instance carries the bits already expanded over its ports (a pack's ports
    // are clear).
    const uint64_t ruleConstParams = rule != nullptr ? rule->constParams() : 0;
    const auto constAt             = [&](size_t port) -> bool {
        return rule != nullptr ? port < 64 && ((ruleConstParams >> port) & 1) != 0
                               : port < call.constParams.size() && call.constParams[port] != 0;
    };
    // Where each of the rule's parameters begins on the left side, and how many ports it takes:
    // a pack parameter (`...xs: ...P`) takes one port per member of its run, and the condition
    // takes it as the array of the nodes those ports matched (`Node[]`, graph.cn.md 3.1), while an
    // ordinary parameter is one port and the handle it matched. The condition's signature says
    // which of its own parameters is a pack's array.
    const auto widthOf = [&](size_t p) -> uint32_t {
        return rule == nullptr && p < call.paramPorts.size() ? call.paramPorts[p] : 1;
    };
    std::vector<uint32_t> portStarts(own, 0);
    {
        uint32_t next = 0;
        for (size_t p = 0; p < own; ++p) {
            portStarts[p] = next;
            next += widthOf(p);
        }
    }
    const ::Function *whenFunction =
        rule != nullptr ? rule->when()
                        : (call.when != nullptr ? call.when->getAs<::Function>() : nullptr);
    const camel::runtime::GCGraph *conditionGraph =
        whenFunction != nullptr ? whenFunction->graph() : call.graph;
    const camel::core::type::FunctionType *conditionType =
        conditionGraph != nullptr ? conditionGraph->funcType() : nullptr;
    const auto packParamOf = [&](size_t p) {
        if (p >= own || conditionType == nullptr || p >= conditionType->normTypesCount()) {
            return false;
        }
        camel::core::type::Type *type = conditionType->normTypeAt(p);
        const auto *array = type != nullptr ? camel::core::type::asArrayType(type) : nullptr;
        return array != nullptr && HandleType::is(array->elemType(), HandleKind::Node);
    };
    // The rule's name, read where it is needed: an ordinary rule's object moves under the
    // collector, an instance's name is part of the call description.
    const auto ruleName = [&]() -> std::string_view {
        const RuleObject *current = call.rule != nullptr ? call.rule->getAs<RuleObject>() : nullptr;
        return current != nullptr ? current->name() : std::string_view(call.name);
    };
    auto &writings = match.writings;
    // One slot per parameter: a rooted Node handle for a node parameter, a rooted object for a
    // constant the collector can move, and nothing for a constant whose bits are copied below.
    // `owned` holds the references the handles and arrays made here were created with; each root
    // writes its object's new place into the handle, and the references come back after the call
    // (roots are destroyed before `owned`, which is declared first).
    std::vector<std::unique_ptr<camel::rt::heap::ValueHandle>> owned;
    std::vector<std::unique_ptr<mm::RootHandle>> roots;
    std::vector<slot_t> args;
    roots.reserve(arity);
    args.reserve(arity);
    const auto constantOf = [&](size_t port) {
        return port < match.vars.size()
                   ? match.constant(static_cast<uint32_t>(port))
                   : std::optional<std::pair<slot_t, camel::core::type::Type *>>{};
    };
    // The `const` parameter the hidden node parameter `i` belongs to: the hidden ones follow the
    // rule's own in the order of the `const` parameters, so it is the (i - own)-th of them, and a
    // `const` parameter is one port (a pack is never `const`).
    const auto constParamOfNode = [&](size_t i) {
        const size_t wanted = i - own;
        size_t seen         = 0;
        for (size_t p = 0; p < own; ++p) {
            const uint32_t port = portStarts[p];
            if (constAt(port)) {
                if (seen == wanted) {
                    return p;
                }
                ++seen;
            }
        }
        return SIZE_MAX;
    };
    for (size_t i = 0; i < arity; ++i) {
        if (i < own) {
            const uint32_t start = portStarts[i];
            const uint32_t span  = widthOf(i);
            const bool isConst   = constAt(start);
            if (isConst) {
                const auto found = constantOf(start);
                if (!found) {
                    throw std::runtime_error(
                        std::format(
                            "Rule '{}': parameter {} of its condition is `const`, and the left "
                            "side "
                            "bound no constant there.",
                            ruleName(),
                            i + 1));
                }
                roots.push_back(
                    found->second != nullptr && found->second->isGCTraced()
                        ? std::make_unique<mm::RootHandle>(
                              mm::autoSpace(),
                              rtdata::fromSlot<rtdata::Object *>(found->first),
                              found->second,
                              "rewrite.whenConst")
                        : nullptr);
                continue;
            }
            if (packParamOf(i)) {
                // The pack's run: the array of the handles its ports matched. The array is rooted
                // before its members are made, because making a handle can collect.
                const auto *conditionArray =
                    camel::core::type::asArrayType(conditionType->normTypeAt(i));
                ArrayType *arrayType = const_cast<ArrayType *>(conditionArray);
                Array *array         = Array::create(mm::autoSpace(), span);
                auto ownedArray      = std::make_unique<camel::rt::heap::ValueHandle>(array);
                roots.push_back(
                    std::make_unique<mm::RootHandle>(
                        mm::autoSpace(),
                        array,
                        arrayType,
                        "rewrite.whenPack",
                        ownedArray.get()));
                owned.push_back(std::move(ownedArray));
                for (uint32_t k = 0; k < span; ++k) {
                    const uint32_t at = start + k;
                    const camel::runtime::gc_node_ref_t ref =
                        at < match.vars.size() ? match.vars[at] : camel::runtime::kInvalidNodeRef;
                    if (ref == camel::runtime::kInvalidNodeRef) {
                        continue;
                    }
                    camel::graphmod::HandleRef handle(nodeHandleOf(writings, ref));
                    // Making a handle can collect: the array is read from its root after that.
                    auto *array = static_cast<::Array *>(roots.back()->get());
                    array->set<Object *>(k, handle.get(), arrayType);
                }
                continue;
            }
            const camel::runtime::gc_node_ref_t ref =
                start < match.vars.size() ? match.vars[start] : camel::runtime::kInvalidNodeRef;
            Handle *handle = nodeHandleOf(writings, ref);
            auto ownedHandle = std::make_unique<camel::rt::heap::ValueHandle>(handle);
            roots.push_back(
                std::make_unique<mm::RootHandle>(
                    mm::autoSpace(),
                    handle,
                    HandleType::get(HandleKind::Node),
                    "rewrite.whenArg",
                    ownedHandle.get()));
            owned.push_back(std::move(ownedHandle));
            continue;
        }
        // A hidden node parameter: the node the `const` parameter it belongs to was bound to.
        const size_t constParam = constParamOfNode(i);
        if (constParam == SIZE_MAX || !constantOf(portStarts[constParam])) {
            // A `const` parameter the left side does not use has no node to hand over: a node the
            // condition could read does not exist, and the rule says nothing about the program.
            throw camel::runtime::RuleCompileError(
                std::format(
                    "Rule '{}': parameter {} of its condition is the node of a `const` parameter "
                    "(`node_of`), but the left side binds no node for it.",
                    ruleName(),
                    i + 1));
        }
        const camel::runtime::gc_node_ref_t bound = match.vars[portStarts[constParam]];
        if (bound == camel::runtime::kInvalidNodeRef) {
            throw camel::runtime::RuleCompileError(
                std::format(
                    "Rule '{}': parameter {} of its condition is the node of a `const` parameter "
                    "(`node_of`), and the left side bound no node there.",
                    ruleName(),
                    i + 1));
        }
        Handle *handle = nodeHandleOf(writings, bound);
        auto ownedHandle = std::make_unique<camel::rt::heap::ValueHandle>(handle);
        roots.push_back(
            std::make_unique<mm::RootHandle>(
                mm::autoSpace(),
                handle,
                HandleType::get(HandleKind::Node),
                "rewrite.whenNodeArg",
                ownedHandle.get()));
        owned.push_back(std::move(ownedHandle));
    }
    // Making a handle can collect: the arguments are read from the roots after the last one, so
    // each slot names where the collector put it, or the constant's bits.
    for (size_t i = 0; i < arity; ++i) {
        if (i < own) {
            const uint32_t start = portStarts[i];
            if (constAt(start)) {
                args.push_back(
                    roots[i] != nullptr ? toSlot(roots[i]->get()) : constantOf(start)->first);
                continue;
            }
            if (packParamOf(i)) {
                args.push_back(toSlot(roots[i]->get()));
                continue;
            }
        }
        args.push_back(toSlot(roots[i]->getAs<Handle>()));
    }
    // A call can move the objects: the condition is read from the rooted rule after the last
    // allocation and immediately before the call. An instance's condition is the graph the context
    // published for it, which no safepoint moves.
    ::Function *when = rule != nullptr
                           ? rule->when()
                           : (call.when != nullptr ? call.when->getAs<::Function>() : nullptr);
    const camel::runtime::Program *whenProgram = call.program;
    const auto *whenGraph                      = when != nullptr ? when->graph() : call.graph;
    ASSERT(
        whenGraph != nullptr && (when != nullptr || whenProgram != nullptr),
        "A condition is a function of a rule value or the graph of an instance.");
    // The condition is a function *value*: what its body captured where the rule was written (a
    // rule of the module, a value of the program) lives in the closure the value was made with, and
    // the frame of the condition reads its captures from the closure nodes of its graph. An
    // instance's condition is a function value too when its declaration captures top-level values:
    // the closure was filled from the rule value when the instance was made (`call.when`), and this
    // call hands it the arguments the way an ordinary rule's condition is called. Only an instance
    // whose condition captures nothing runs its graph directly, with no closure to bind.
    // The arguments are borrowed by the callee (`callFunction` takes one reference for each counted
    // formal and gives it back): the handles and arrays made here stay owned by `owned` until the
    // call has returned. The answer is the caller's own result; a condition answers `Bool`, which
    // carries no reference.
    const camel::execute::CallResult result = [&]() -> camel::execute::CallResult {
        // This call runs on a VM of its own, taken from the set's pool and returned at the end;
        // another worker asking a rule of the same set runs on another VM of the pool, not behind
        // this one.
        const WhenLease lease(call);
        try {
            if (when != nullptr) {
                return lease->pass->callFunction(when, args);
            }
            // The node VM reads the graph it runs -- its layout, its ports and its values -- and
            // writes no value slot of it; what it fills lazily is the plan its frame layout keeps,
            // filled once and published under the plan store's own lock (`exec_plan_store.cpp`).
            // So the graph is taken without `const` for that plan cache, not because the call
            // writes the graph.
            return lease->pass->callGraph(
                whenProgram,
                const_cast<camel::runtime::GCGraph *>(whenGraph),
                args);
        } catch (const camel::core::error::FactQueryNoValue &) {
            // A fact query inside the condition named parts that are no value's operands: the
            // condition is false -- this rule does not apply here -- and not a failure of the pass.
            // A condition is a question of whether the rule applies, so a query that finds nothing
            // answers no rather than ending the run.
            return camel::execute::CallResult(toSlot<rtdata::Bool>(false), nullptr);
        }
    }();
    return fromSlot<rtdata::Bool>(result.slot());
}

/// Runs the block of an action rule over the draft (graph-editing README 16.1, 16.2).
///
/// The block's parameters are the rule's own -- a value parameter a Node handle of what the left
/// side matched, a `const` one its constant value -- followed by the aliases of the matched root,
/// which the declaration's value `let` names (`{ let m = x * y; m } => edit { … }`: `m` is the
/// root); every alias is a Node handle of the root. The block's value is the node the matched
/// value becomes.
///
/// A fault of the block, a fact query that finds no value, and a graph operation the engine's mode
/// refuses are all the block failing: the application is dropped, and what the block did is taken
/// back by the engine to the savepoint it made before this call. A fault that is not one of the
/// program's own (a defect or a limit of the run) is not the block's to answer for and is thrown
/// on.
camel::runtime::RuleActionOutcome
callAction(const WhenCall &call, const camel::runtime::Match &match) {
    camel::runtime::RuleActionOutcome outcome;
    const RuleObject *rule = call.rule != nullptr ? call.rule->getAs<RuleObject>() : nullptr;
    if (rule == nullptr || rule->lhs() == nullptr || rule->rhs() == nullptr) {
        outcome.reason = "the rule has no block to run";
        return outcome;
    }
    const size_t own   = static_cast<size_t>(rule->lhs()->graph()->normPorts().size());
    const size_t arity = static_cast<size_t>(rule->rhs()->graph()->funcType()->normTypesCount());
    if (arity < own) {
        outcome.reason = "its block takes fewer parameters than the rule";
        return outcome;
    }
    const uint64_t constParams = rule->constParams();
    auto &writings             = match.writings;
    // One slot per parameter: a rooted Node handle for a node parameter, a rooted object for a
    // constant the collector can move, and nothing for a constant whose bits are copied below.
    // `owned` holds the handles' own references until the block has returned; roots destroy first.
    std::vector<std::unique_ptr<camel::rt::heap::ValueHandle>> owned;
    std::vector<std::unique_ptr<mm::RootHandle>> roots;
    roots.reserve(arity);
    for (size_t i = 0; i < arity; ++i) {
        const bool isConst = i < own && i < 64 && ((constParams >> i) & 1) != 0;
        if (isConst) {
            const auto found = match.constant(static_cast<uint32_t>(i));
            if (!found) {
                outcome.reason = std::format(
                    "parameter {} of its block is `const`, and the left side bound no constant "
                    "there",
                    i + 1);
                return outcome;
            }
            roots.push_back(
                found->second != nullptr && found->second->isGCTraced()
                    ? std::make_unique<mm::RootHandle>(
                          mm::autoSpace(),
                          rtdata::fromSlot<rtdata::Object *>(found->first),
                          found->second,
                          "rewrite.actionConst")
                    : nullptr);
            continue;
        }
        // A value parameter is what the left side bound to it; an alias of the root is the root
        // itself, whichever alias it is.
        camel::runtime::gc_node_ref_t ref = match.root;
        if (i < own) {
            ref = i < match.vars.size() ? match.vars[i] : camel::runtime::kInvalidNodeRef;
        }
        Handle *handle = nodeHandleOf(writings, ref);
        auto ownedHandle = std::make_unique<camel::rt::heap::ValueHandle>(handle);
        roots.push_back(
            std::make_unique<mm::RootHandle>(
                mm::autoSpace(),
                handle,
                HandleType::get(HandleKind::Node),
                "rewrite.actionArg",
                ownedHandle.get()));
        owned.push_back(std::move(ownedHandle));
    }
    // Making a handle can collect: the arguments are read from the roots after the last one, so
    // each slot names where the collector put it, or the constant's bits.
    std::vector<slot_t> args;
    args.reserve(arity);
    for (size_t i = 0; i < arity; ++i) {
        if (i < own && i < 64 && ((constParams >> i) & 1) != 0) {
            const auto found = match.constant(static_cast<uint32_t>(i));
            args.push_back(roots[i] != nullptr ? toSlot(roots[i]->get()) : found->first);
            continue;
        }
        args.push_back(toSlot(roots[i]->getAs<Handle>()));
    }
    // The block is read from the rooted rule after the last allocation and immediately before the
    // call: the rule object may move under the collector.
    const RuleObject *current = call.rule->getAs<RuleObject>();
    ::Function *block         = current != nullptr ? current->rhs() : nullptr;
    if (block == nullptr) {
        outcome.reason = "the rule has no block to run";
        return outcome;
    }
    camel::execute::CallResult result;
    {
        // Two workers can run the set's action rules at once: each block runs on a VM of its own,
        // taken from the set's pool and returned when the block ends.
        const WhenLease lease(call);
        try {
            // A fault of the block does not end the run: the scope describes it instead of
            // recording it, and the application is dropped with the diagnostic's text as its
            // reason.
            camel::core::error::DescribedFaultScope described;
            result = lease->pass->callFunction(block, args);
        } catch (const camel::core::error::Diagnostic &d) {
            if (camel::core::error::isIsolatedFault(d)) {
                outcome.reason = d.message.empty() ? std::string("its block faulted") : d.message;
                return outcome;
            }
            throw;
        } catch (const camel::core::error::FactQueryNoValue &) {
            outcome.reason = "a fact query in its block found no value";
            return outcome;
        }
    }
    // The answer is the caller's own result: it holds the reference the block held its answer
    // with and keeps it rooted while the tagged value is read. The arguments above were borrowed
    // and are given back when `owned` leaves scope.
    Type *exit        = block->graph()->funcType()->exitType();
    slot_t answerSlot = result.slot();
    // The block's value is the new writing, with the one tag the engine reads over it: `eval` and
    // `fuse` answer `Node?`, so the node comes out of the tagged value, and a block whose value
    // is `Node!` answers the tagged form an error or a node. That the block answers a node at all
    // -- `Node`, `Node?` or `Node!` -- is checked where the rule is written (README 16.1), so a
    // block whose answer type is nothing of the kind here is a defect of the compiler: the rule
    // should have been refused at its declaration. Report it as the internal error it is
    // (`reportPassFailure` names the pass and records `RuntimeDiag::PassInternalError`) and do
    // not read the slot: a number read as a handle is a crash, not a report.
    Type *answer = exit;
    if (auto *nullable = asNullable(answer); nullable != nullptr) {
        answer = nullable->payloadType();
    } else if (auto *fallible = asFallible(answer); fallible != nullptr) {
        answer = fallible->payloadType();
    }
    if (!HandleType::is(answer, HandleKind::Node)) {
        throw std::runtime_error(
            std::format(
                "the block of action rule '{}' answers a value of type '{}', and a block of an "
                "action rule must answer a node (a defect of the compiler: the rule should have "
                "been "
                "refused where it was written)",
                rule->name(),
                exit != nullptr ? exit->toString() : std::string("nothing")));
    }
    // A block that answered no node has no new writing to give, and the application is dropped.
    if (asNullable(exit) != nullptr) {
        if (answerSlot == NullSlot) {
            outcome.reason = "its block answered no node";
            return outcome;
        }
        answerSlot = nullablePayload(answerSlot);
    } else if (asFallible(exit) != nullptr) {
        if (isErrorValue(answerSlot)) {
            outcome.reason = "its block answered an error";
            return outcome;
        }
        answerSlot = falliblePayload(answerSlot);
    }
    Handle *value = fromSlot<Handle *>(answerSlot);
    if (value == nullptr || value->kind() != HandleKind::Node) {
        outcome.reason = "its block answered no node";
        return outcome;
    }
    if (value->transaction() != &writings.transaction() ||
        value->graph() != writings.transaction().graph().id()) {
        outcome.reason = "its block answered a node of another graph than the one it edits";
        return outcome;
    }
    outcome.ok    = true;
    outcome.value = value->index();
    return outcome;
}

/// What a rule object says, as the compiler of rules takes it. `call` is set when the rule has a
/// condition; the closure shares it, and with it the rooted rule object.
camel::runtime::RuleSource sourceOf(
    const RuleObject &rule, uint16_t id, const std::shared_ptr<WhenCall> &call,
    const camel::runtime::Program *owner) {
    camel::runtime::RuleSource source;
    source.name          = std::string(rule.name());
    source.id            = id;
    source.needs         = rule.needs();
    source.bidirectional = rule.twoWay();
    if (owner != nullptr) {
        source.owner    = camel::runtime::frozenResourceOwner(*owner);
        source.hasOwner = true;
    }
    // The condition's function value is called through the program that owns its graph; the
    // owner is passed in from the context query, not read from the function value.
    if (call != nullptr) {
        call->program = owner;
    }
    source.lhs           = rule.lhs()->graph();
    source.rhs           = rule.rhs()->graph();
    for (int bit = 0; bit < 64; ++bit) {
        source.constParams.push_back((rule.constParams() >> bit) & 1);
    }
    if (rule.when() != nullptr) {
        source.whenArity =
            static_cast<uint32_t>(rule.when()->graph()->funcType()->normTypesCount());
        // The parameters of the condition that are the rule's own are its first ones: it takes
        // them in the order the rule writes them and then one hidden node per `const` parameter,
        // in the same order. The hidden node parameters therefore begin where the sides' parameters
        // end, whatever order the `const` ones stand in.
        source.whenNodesStart = static_cast<uint32_t>(rule.lhs()->graph()->normPorts().size());
        // The closure keeps the rooted rule (`call`), never its address: the engine holds it across
        // the safepoints of every condition the application evaluates, and the rule moves under it.
        source.when = [call](const camel::runtime::Match &match) { return callWhen(*call, match); };
    }
    if (rule.action()) {
        // An action rule's right side is a block the engine runs over the draft, not a pattern it
        // builds (graph-editing README 16): the closure keeps the rooted rule and the node VM, and
        // runs the block where the engine applies the rule.
        source.action         = true;
        source.actionCallback = [call](const camel::runtime::Match &match) {
            return callAction(*call, match);
        };
    }
    return source;
}

/// Whether a graph is one side of a rule: those are the patterns, not part of the program the
/// rules are applied to. The rule declaration marked its sides, and the mark travels on the graph
/// through encoding and decoding; a graph the program wrote is not a side whatever its name is.
bool isRuleSide(const camel::runtime::GCGraph &graph) {
    return graph.ruleSide() != camel::runtime::GraphRuleSide::None;
}

/// The `const` bits of an instance's left side, one per port: the rule's mask says which of the
/// rule's parameters are `const`, and a pack parameter (`...xs: ...P`) takes one port per member of
/// its run, so the parameters are expanded the same way the instance's left side was. A pack is
/// never `const` (the declaration refuses it), so its ports are clear; an ordinary parameter's port
/// carries its bit.
std::vector<uint8_t>
instanceConstPorts(const RuleObject &rule, const GenericRuleInstance &instance) {
    std::vector<uint8_t> ports;
    if (instance.paramPorts.empty()) {
        const size_t portCount = instance.lhs->normPorts().size();
        ports.reserve(portCount);
        for (size_t bit = 0; bit < portCount && bit < 64; ++bit) {
            ports.push_back(static_cast<uint8_t>((rule.constParams() >> bit) & 1));
        }
        return ports;
    }
    const uint64_t mask = rule.constParams();
    for (size_t i = 0; i < instance.paramPorts.size(); ++i) {
        const uint32_t width  = instance.paramPorts[i];
        const uint8_t isConst = width == 1 && i < 64 ? static_cast<uint8_t>((mask >> i) & 1) : 0;
        ports.insert(ports.end(), width, isConst);
    }
    return ports;
}

/// How many parameters the condition of an instance takes of its own: one per rule parameter, a
/// pack parameter as one parameter -- the array of the nodes its run matched -- where the left
/// side takes one port per member of the run. Empty `paramPorts` is a rule without a pack, one
/// port per parameter.
uint32_t instanceWhenParams(const GenericRuleInstance &instance) {
    return instance.paramPorts.empty() ? static_cast<uint32_t>(instance.lhs->normPorts().size())
                                       : static_cast<uint32_t>(instance.paramPorts.size());
}

/// What one instance of a generic rule says, as the compiler of rules takes it: the graphs the
/// context published for the type tuple, under the name the reports use (`add_zero<i32>`, so
/// `explain` names the instance a step came from). There is no rule object behind an instance: the
/// closure keeps the call description, whose parts do not move.
camel::runtime::RuleSource instanceOf(
    const RuleObject &rule, uint16_t id, const GenericRuleInstance &instance,
    const std::shared_ptr<WhenCall> &call) {
    camel::runtime::RuleSource source;
    source.name          = instanceNameOf(rule, instance);
    source.id            = id;
    source.generic       = true;
    source.needs         = rule.needs();
    source.bidirectional = rule.twoWay();
    if (instance.program != nullptr) {
        source.owner    = camel::runtime::frozenResourceOwner(*instance.program);
        source.hasOwner = true;
    }
    source.lhs           = instance.lhs;
    source.rhs           = instance.rhs;
    source.action        = rule.action();
    source.paramPorts    = instance.paramPorts;
    source.constParams   = instanceConstPorts(rule, instance);
    if (instance.when != nullptr) {
        source.whenArity = instance.whenArity;
        // The parameters of the condition that are the rule's own are its first ones, as for an
        // ordinary rule: the condition takes them in the order the rule writes them, a pack as the
        // array of its nodes.
        source.whenNodesStart = instanceWhenParams(instance);
        source.when = [call](const camel::runtime::Match &match) { return callWhen(*call, match); };
    }
    return source;
}

/// The types of every value the program has, each once, in the order the graphs write them. A
/// `check` given a program adds them to its candidate set: the tuples a generic rule is
/// instantiated at are the types the node it matches gives it, and the check's own product is the
/// registered types plus these.
std::vector<Type *> programValueTypes(const camel::runtime::Program &program) {
    std::vector<Type *> types;
    for (const auto *graph : program.graphs()) {
        if (isRuleSide(*graph)) {
            continue;
        }
        for (auto it = graph->nodes().begin(); it != graph->nodes().end(); ++it) {
            // The type of the value, not the cell a `var` parameter is held in: a law is
            // instantiated at the type of the value it applies to (`float`, not `var float`),
            // and built for `var float` its guard would pass a reference where the guard's own
            // instance takes the value (`float_combine__when<var float>`
            // would pass a `var float` to `combineSameSign<float>`).
            Type *type = camel::core::type::valueTypeOf(graph->node(it.ref())->dataType());
            // A value of `never` never exists (design principles 3.6): the node that has the type
            // ends the run, and no law is written for the value it does not give.
            if (type == nullptr || type->code() == TypeCode::Void ||
                type->code() == TypeCode::Never) {
                continue;
            }
            const bool known = std::any_of(types.begin(), types.end(), [&](const Type *seen) {
                return seen == type || seen->equals(type);
            });
            if (!known) {
                types.push_back(type);
            }
        }
    }
    return types;
}

/// The compiled rules of one instance of a generic rule, made now if this is the first read and
/// kept on the instance for the program that runs it: the instance is compiled once, so a second
/// application of the same rule at the same types in the same program pays nothing. A second
/// program has its own instance and its own compiled rules.
///
/// Two workers of the scheduler run two chains of one program at once and can apply the same rule
/// at the same types in it: the instance and its compiled rules belong to the program, not to the
/// ask, so the ask takes the registry lock through `genericRuleInstanceCompiled`, builds once
/// there, and the second worker reads the first answer. The answer is held by the instance (a
/// deque element), so the reference stays valid and points at the same vector for the context's
/// life. `none` when the program has no instance at `index`.
const std::vector<camel::runtime::Rule> &instanceRules(
    Context &ctx, const camel::runtime::Program *program, uint64_t ruleId, const RuleObject &rule,
    size_t index) {
    static const std::vector<camel::runtime::Rule> none;
    const std::shared_ptr<void> compiled =
        camel::runtime::genericRuleInstanceCompiled(ctx, program, ruleId, index, [&]() {
            const GenericRuleInstance *found =
                camel::runtime::genericRuleInstanceAt(ctx, program, ruleId, index);
            if (found == nullptr) {
                return std::shared_ptr<void>();
            }
            camel::utils::phase::count("rules.compiled", 1);
            const GenericRuleInstance &instance = *found;
            std::shared_ptr<WhenCall> call;
            if (instance.when != nullptr) {
                call              = std::make_shared<WhenCall>();
                call->pool        = std::make_shared<WhenPool>(ctx);
                call->program     = instance.program;
                call->graph       = instance.when;
                call->own         = instanceWhenParams(instance);
                call->arity       = instance.whenArity;
                call->constParams = instanceConstPorts(rule, instance);
                call->paramPorts  = instance.paramPorts;
                call->name        = instanceNameOf(rule, instance);
                // The condition reads top-level values the declaration captured: the rule value
                // carries each by its declaration identity, and the closure of the instance's
                // condition is filled from it here, where the instance is made. A value the
                // declaration reads and the rule value does not hold is a compiler error, not a
                // condition that reads zero in its place.
                if (!instance.whenCaptureIdentities.empty()) {
                    const auto *closureType = instance.when->closureTupleType();
                    GUARD(
                        closureType != nullptr &&
                            closureType->size() == instance.whenCaptureIdentities.size(),
                        "the condition of a generic rule instance has a capture port per value the "
                        "compiler recorded, and the recorded values number as many as the ports.");
                    auto *whenFunction = ::Function::create(
                        const_cast<camel::runtime::GCGraph *>(instance.when),
                        closureType,
                        mm::autoSpace(),
                        camel::runtime::holderTableOf(*instance.program, instance.when));
                    for (size_t at = 0; at < instance.whenCaptureIdentities.size(); ++at) {
                        const auto &identity = instance.whenCaptureIdentities[at];
                        const RuleCapture *capture =
                            rule.captureOf(identity.first, identity.second);
                        if (capture == nullptr) {
                            throw std::runtime_error(
                                std::format(
                                    "the condition of rule '{}' (instance '{}') reads the "
                                    "top-level value "
                                    "'{}' of module '{}', which the rule value carries no capture "
                                    "of",
                                    rule.name(),
                                    instanceNameOf(rule, instance),
                                    identity.second,
                                    identity.first));
                        }
                        whenFunction->tuple()->set<slot_t>(at, capture->value, closureType);
                    }
                    call->when =
                        std::make_shared<HeldFunction>(whenFunction, "rewrite.whenInstance");
                }
            }
            // The instance's own place in its rule is its id, so that the id a step records is
            // the same in every application. Ids are numbered within each rule, not across the
            // rules of a run: the engine records this id and reads nothing by it (an ordinary
            // rule's ids are numbered per run, which is the same thing when a run holds one
            // rule).
            const camel::runtime::RuleSource source =
                instanceOf(rule, static_cast<uint16_t>(index + 1), instance, call);
            return std::shared_ptr<void>(std::make_shared<std::vector<camel::runtime::Rule>>(
                camel::runtime::compileRule(ctx, source)));
        });
    if (compiled == nullptr) {
        return none;
    }
    return *static_cast<const std::vector<camel::runtime::Rule> *>(compiled.get());
}

/// A rule whose right side reads matched values under a `static` step is matched through a shell
/// whose right side is a placeholder; the rule applied is the one built for the values the match
/// bound. This puts that step on the rule the engine holds: it reads the bound values from the
/// match, asks the compiler for the instance built with them, and answers the rule to apply. A
/// matched value that is not a constant, or a right side that cannot be built from these values,
/// answers nothing and says why; the engine abandons the application and `why_not` reports the
/// reason.
void installBoundSpecialization(
    Context &ctx, const camel::runtime::Program *program, const RuleObject &ruleObject,
    GenericRuleEntry &entry, const std::vector<Type *> &types, camel::runtime::Rule &rule) {
    if (entry.boundParams.empty() || rule.specialize) {
        return;
    }
    if (camel::runtime::ruleStaticBindings(ctx, ruleObject.ruleId(), types).empty()) {
        return;
    }
    auto rooted = std::make_shared<HeldRule>(const_cast<RuleObject *>(&ruleObject), "rewrite.rule");
    std::shared_ptr<Context> context            = ctx.shared_from_this();
    const uint64_t ruleId                       = ruleObject.ruleId();
    camel::runtime::RuleWithArguments with      = ruleObject.withValues();
    std::vector<Type *> boundTypes              = rule.paramTypes;
    rule.specialize = [rooted, context, program, ruleId, types, with, boundTypes](
                          const camel::runtime::Match &match,
                          std::string &why) -> std::shared_ptr<const camel::runtime::Rule> {
        const camel::runtime::StaticBindingProvider provider =
            [&match, &boundTypes](const camel::runtime::StaticBindingSite &site)
            -> camel::runtime::StaticBindingAnswer {
            camel::runtime::StaticBindingAnswer answer;
            const auto constant = match.constant(site.position);
            if (!constant) {
                answer.lookup = camel::runtime::StaticBindingLookup::NotConstant;
                return answer;
            }
            answer.lookup = camel::runtime::StaticBindingLookup::Found;
            answer.slot   = constant->first;
            answer.type   = constant->second;
            answer.declared =
                site.position < boundTypes.size() ? boundTypes[site.position] : constant->second;
            return answer;
        };
        size_t index = 0;
        if (camel::runtime::genericRuleInstanceBound(
                *context,
                program,
                ruleId,
                types,
                with,
                provider,
                why,
                nullptr,
                &index) == nullptr) {
            return nullptr;
        }
        if (camel::runtime::genericRuleInstanceAt(*context, program, ruleId, index) == nullptr) {
            why = "the rule's bound instance could not be built";
            return nullptr;
        }
        RuleObject *current = rooted->getAs<RuleObject>();
        if (current == nullptr) {
            why = "the rule value is no longer held";
            return nullptr;
        }
        const std::vector<camel::runtime::Rule> &compiled =
            instanceRules(*context, program, ruleId, *current, index);
        if (compiled.empty()) {
            why = "the bound instance compiles to no rule";
            return nullptr;
        }
        return std::make_shared<camel::runtime::Rule>(compiled.front());
    };
}

/// Takes a lock that guards compiled rules -- one table's, or the one that makes a table. An
/// engine asks for them inside a native operator, inside a GC region; a worker that waits for the
/// lock announces the wait (`mm/blocking.h`) the way an ask of the rule registry does, so a
/// collection is not held back for as long as it waits.
std::unique_lock<std::mutex> lockCompiledRules(std::mutex &mutex) {
    std::unique_lock<std::mutex> lock(mutex, std::defer_lock);
    {
        camel::core::mm::BlockingWaitScope wait;
        lock.lock();
    }
    return lock;
}

/// The rules a context has compiled for its engines, kept for the context's life: a pass that runs
/// an engine twice reads what the first call compiled instead of compiling the set again.
///
/// The key is what the values stand for -- a declaration for a rule that is instantiated, a value
/// for an ordinary rule -- in the order they were given, and the types of the program they are
/// applied to, because a rule that is instantiated has one instance per type tuple the program has.
/// Not an address: a value moves in a collection, and a table keyed by where a value happened to be
/// would go on answering for whatever the collector put there next.
///
/// Compiling a rule copies constant slots out of the graph they were read from, so the table holds
/// roots the collector must keep relocatable: the tracer below does for the compiled set what the
/// engine's own root scope does for the rules of one run.
///
/// The table is shared by the workers of a program's run: two chains of one program can apply one
/// rule set at once, so every read and store of either half takes the table's mutex. A worker that
/// misses builds its set outside the lock and stores it through `keep`, which keeps the first
/// answer and returns it to both; the instance's own compiled rules are made once beside the
/// instance (`instanceRules`), so a second build of the set only repeats the compile of the
/// ordinary rules it holds.
class CompiledRuleSets {
  public:
    CompiledRuleSets() {
        camel::core::mm::autoSpace().registerExternalRootTracer(
            this,
            "rewrite.compiledRules",
            [this](const camel::core::mm::GenerationalAllocatorWithGC::RefRelocator &relocate) {
                for (auto &entry : sets_) {
                    camel::runtime::traceRuleConstants(entry.second, relocate);
                }
                for (auto &entry : values_) {
                    camel::runtime::traceRuleConstants(entry.second, relocate);
                }
            });
    }
    ~CompiledRuleSets() { camel::core::mm::autoSpace().unregisterExternalRootTracer(this); }
    CompiledRuleSets(const CompiledRuleSets &)            = delete;
    CompiledRuleSets &operator=(const CompiledRuleSets &) = delete;

    /// The compiled rules kept under `key`, or null when this call is the first one.
    const std::vector<camel::runtime::Rule> *find(const std::string &key) const {
        auto lock     = lockCompiledRules(mutex_);
        const auto at = sets_.find(key);
        return at == sets_.end() ? nullptr : &at->second;
    }
    /// Keeps `rules` under `key` and answers with them; a map node's address does not move when
    /// another key is added, so the answer outlives the next store. The first store of a key wins.
    const std::vector<camel::runtime::Rule> &
    keep(const std::string &key, std::vector<camel::runtime::Rule> rules) {
        auto lock = lockCompiledRules(mutex_);
        return sets_.emplace(key, std::move(rules)).first->second;
    }

    /// The compiled rules of one rule value (`serial`): a rule value's own sides are the same
    /// wherever it is applied, so this half of the table is keyed by the value alone and a rule
    /// that is applied to a program of other types is still compiled once.
    const std::vector<camel::runtime::Rule> *findValue(uint32_t serial) const {
        auto lock     = lockCompiledRules(mutex_);
        const auto at = values_.find(serial);
        return at == values_.end() ? nullptr : &at->second;
    }
    const std::vector<camel::runtime::Rule> &
    keepValue(uint32_t serial, std::vector<camel::runtime::Rule> rules) {
        auto lock = lockCompiledRules(mutex_);
        return values_.emplace(serial, std::move(rules)).first->second;
    }

  private:
    mutable std::mutex mutex_;
    std::map<std::string, std::vector<camel::runtime::Rule>> sets_;
    std::map<uint32_t, std::vector<camel::runtime::Rule>> values_;
};

/// The table a context compiled its engine rules into, made on the first ask. The table belongs to
/// the context, and the context makes its one table under its own library-state lock: two workers
/// of one context asking together receive the same table, and a worker of another context is not
/// held back by this one's first ask.
CompiledRuleSets &compiledRuleSetsOf(Context &ctx) {
    return ctx.libraryTable<CompiledRuleSets>("rewrite.compiled_rules");
}

/// The key a rule-value set is compiled under: what each value stands for, in the order the array
/// writes them. A rule that is instantiated stands for its declaration (`where`, the site it is
/// written at, which the same declaration has again in another load of its module), because the
/// descriptor and its compiled templates are a fact about the declaration -- unless it declares
/// `with` parameters: those values decide its instances too, so the value itself is the key then.
/// Two values of one declaration bound to different `with` values are different rules, and keying
/// them by the declaration alone answered one with the other's instances (read on
/// `modules.rules/rules.with_parameter_and_a_type_parameter`, whose dump lost two nodes). An
/// ordinary rule stands for its value's serial: its two sides are the value's own functions, and
/// nothing is shared between two loads of it. A generic rule's instances are made at the node it
/// matches, so the program and the subject are not part of what the compiled set stands for.
std::string ruleSetKey(Context &ctx, ArgsView &norm, size_t argument) {
    std::string key;
    // The rule set is an array, or the single rule a one-rule `Rule` parameter carries.
    const bool single =
        norm.type(argument) == nullptr || norm.type(argument)->code() != TypeCode::Array;
    const Array *values = single ? nullptr : norm.get<Array *>(argument);
    const size_t count  = single ? 1 : values->size();
    for (size_t i = 0; i < count; ++i) {
        const RuleObject *value =
            single ? norm.get<RuleObject *>(argument) : values->get<RuleObject *>(i);
        const GenericRuleEntry *entry =
            value->ruleId() != 0 ? camel::runtime::genericRuleEntry(ctx, value->ruleId()) : nullptr;
        if (entry == nullptr) {
            key += 'o';
            key += std::to_string(value->serial());
        } else {
            key += 'g';
            key += std::to_string(entry->where);
            if (!entry->withParams.empty()) {
                key += ':';
                key += std::to_string(value->serial());
            }
        }
        key += ',';
    }
    return key;
}

/// The engine's rules for the rule values of an array, compiled now.
///
/// Compiling a rule makes constants and can collect: the array is read again from the argument,
/// which the collector keeps up to date, each time. A generic rule contributes a descriptor: at
/// each node its head can root at, the engine asks the descriptor for the concrete instances the
/// node's types make and matches those with the ordinary matcher.
std::vector<camel::runtime::Rule> buildEngineRules(
    Context &ctx, const camel::runtime::Program *program, ArgsView &norm, size_t argument) {
    std::vector<camel::runtime::Rule> out;
    auto pool          = std::make_shared<WhenPool>(ctx);
    uint16_t next      = 1;
    // The rule set is an array, or the single rule a one-rule `Rule` parameter carries.
    const bool single =
        norm.type(argument) == nullptr || norm.type(argument)->code() != TypeCode::Array;
    const size_t count = single ? 1 : norm.get<Array *>(argument)->size();
    const auto ruleAt  = [&](size_t i) -> RuleObject  *{
        return single ? norm.get<RuleObject *>(argument)
                      : norm.arrayValue(argument)->get<RuleObject *>(i);
    };
    for (size_t i = 0; i < count; ++i) {
        RuleObject *rule = ruleAt(i);
        if (rule->ruleId() != 0) {
            const uint64_t ruleId = rule->ruleId();
            const std::string name(rule->name());
            camel::runtime::GenericRuleHead head;
            if (!camel::runtime::ruleHead(ctx, ruleId, head)) {
                throw camel::runtime::RuleCompileError(
                    std::format(
                        "Rule '{}' has no head recorded, so the engine cannot tell where it "
                        "matches",
                        name));
            }
            camel::runtime::Rule descriptor;
            descriptor.name    = name;
            descriptor.needs   = rule->needs();
            descriptor.twoWay  = rule->twoWay();
            descriptor.generic = true;
            // A pack spread is the only reader of operand sites: the engine builds them only for
            // a rule whose declaration writes one, and only as deep as its operand path reads.
            if (head.packSite.arity != 0 || !head.packSite.path.empty()) {
                descriptor.packSiteDepth = static_cast<int16_t>(head.packSite.path.size());
            }
            if (head.operatorHead) {
                if (head.operatorUris.empty()) {
                    throw camel::runtime::RuleCompileError(
                        std::format(
                            "Rule '{}' has operator head `{}` with no operator to root it at",
                            name,
                            head.head));
                }
                for (const std::string &uri : head.operatorUris) {
                    const std::optional<camel::core::OperId> oper =
                        camel::core::OperatorTable::instance().lookup(uri);
                    if (!oper) {
                        throw camel::runtime::RuleCompileError(
                            std::format(
                                "Rule '{}' has operator head `{}` whose URI `{}` is not registered",
                                name,
                                head.head,
                                uri));
                    }
                    if (std::find(
                            descriptor.rootOpers.begin(),
                            descriptor.rootOpers.end(),
                            *oper) == descriptor.rootOpers.end()) {
                        descriptor.rootOpers.push_back(*oper);
                    }
                }
                const auto group = camel::core::overloadableOperatorGroup(head.head, head.arity);
                if (!group) {
                    throw camel::runtime::RuleCompileError(
                        std::format(
                            "Rule '{}' has operator head `{}` whose group is not known",
                            name,
                            head.head));
                }
                descriptor.headGroup = std::string(*group);
            } else {
                if (head.head.empty()) {
                    throw camel::runtime::RuleCompileError(
                        std::format("Rule '{}' has a generic shape whose head is not known", name));
                }
                descriptor.callRoot = true;
            }
            std::shared_ptr<HeldRule> root = std::make_shared<HeldRule>(rule, "rewrite.rule");
            Context *context           = &ctx;
            const std::string headText = head.head;
            descriptor.materialize     = [root, context, program, ruleId, name, headText](
                                             const camel::runtime::RuleNodeTypes &node)
                -> std::shared_ptr<const camel::runtime::RuleBatch> {
                RuleObject *current = root->getAs<RuleObject>();
                if (current == nullptr) {
                    throw camel::runtime::RuleCompileError(
                        std::format(
                            "Rule '{}' is no longer held where its instances are made",
                            name));
                }
                std::vector<std::vector<Type *>> tuples;
                std::string unsupported;
                if (!camel::runtime::ruleNodeTypeTuples(
                        *context,
                        ruleId,
                        node,
                        tuples,
                        unsupported)) {
                    throw camel::runtime::RuleCompileError(
                        std::format(
                            "Rule '{}' (head `{}`) cannot be instantiated at the matched node: {}",
                            name,
                            headText,
                            unsupported));
                }
                auto batch = std::make_shared<camel::runtime::RuleBatch>();
                for (const std::vector<Type *> &types : tuples) {
                    current = root->getAs<RuleObject>();
                    if (current == nullptr) {
                        throw camel::runtime::RuleCompileError(
                            std::format(
                                "Rule '{}' is no longer held where its instances are made",
                                name));
                    }
                    const size_t index = camel::runtime::genericRuleInstance(
                        *context,
                        program,
                        ruleId,
                        types,
                        current->withValues());
                    // Making an instance builds a body and encodes graphs: the entry is read again
                    // from the context and the value from its root, after it.
                    GenericRuleEntry *entry = camel::runtime::genericRuleEntry(*context, ruleId);
                    const GenericRuleInstance *instance =
                        camel::runtime::genericRuleInstanceAt(*context, program, ruleId, index);
                    if (entry == nullptr || instance == nullptr || !instance->made) {
                        // A type tuple the rule cannot be written for says nothing: the rule keeps
                        // a failed instantiation quiet, and `why_not` is where the reason is read.
                        continue;
                    }
                    current = root->getAs<RuleObject>();
                    if (current == nullptr) {
                        throw camel::runtime::RuleCompileError(
                            std::format(
                                "Rule '{}' is no longer held where its instances are made",
                                name));
                    }
                    const std::vector<camel::runtime::Rule> &compiled =
                        instanceRules(*context, program, ruleId, *current, index);
                    current = root->getAs<RuleObject>();
                    if (current == nullptr) {
                        throw camel::runtime::RuleCompileError(
                            std::format(
                                "Rule '{}' is no longer held where its instances are made",
                                name));
                    }
                    for (const camel::runtime::Rule &one : compiled) {
                        camel::runtime::Rule candidate = one;
                        installBoundSpecialization(
                            *context,
                            program,
                            *current,
                            *entry,
                            types,
                            candidate);
                        batch->rules.push_back(std::move(candidate));
                    }
                }
                return batch;
            };
            out.push_back(std::move(descriptor));
            continue;
        }
        std::shared_ptr<WhenCall> call;
        if (rule->when() != nullptr || rule->action()) {
            call       = std::make_shared<WhenCall>();
            call->rule = std::make_shared<HeldRule>(rule, "rewrite.rule");
            call->pool = pool;
        }
        // A rule value is compiled once: an engine call that comes after the one that compiled it
        // reads what that one made, whatever program it is applying the rule to.
        CompiledRuleSets &values = compiledRuleSetsOf(ctx);
        if (const std::vector<camel::runtime::Rule> *known = values.findValue(rule->serial())) {
            camel::utils::phase::count("rules.valueFromCache", 1);
            for (const camel::runtime::Rule &compiled : *known) {
                out.push_back(compiled);
            }
            continue;
        }
        const camel::runtime::RuleSource source =
            sourceOf(*rule, next++, call, ownerOf(ctx, rule->lhs()));
        camel::utils::phase::count("rules.compiled", 1);
        std::vector<camel::runtime::Rule> mine;
        for (camel::runtime::Rule &compiled : camel::runtime::compileRule(ctx, source)) {
            mine.push_back(std::move(compiled));
        }
        for (const camel::runtime::Rule &compiled :
             values.keepValue(rule->serial(), std::move(mine))) {
            out.push_back(compiled);
        }
    }
    return out;
}

/// The rules an engine runs, compiled: the first call for a set of values and a program compiles
/// them, and every call after it reads the same rules again.
const std::vector<camel::runtime::Rule> &
engineRules(Context &ctx, const camel::runtime::Program *program, ArgsView &norm, size_t argument) {
    camel::utils::phase::count("rules.engineCalls", 1);
    CompiledRuleSets &sets = compiledRuleSetsOf(ctx);
    std::string key        = ruleSetKey(ctx, norm, argument);
    // The rules of a generic rule are compiled from the instances of the program they run in, so
    // two programs that apply the same rule values keep separate compiled sets. The root graph id
    // is the program's own and the context never hands the same id out twice.
    key += "|p";
    key += std::to_string(
        program != nullptr && program->root() != nullptr
            ? camel::runtime::toValue(program->root()->id())
            : 0);
    if (const std::vector<camel::runtime::Rule> *known = sets.find(key)) {
        camel::utils::phase::count("rules.fromCache", 1);
        return *known;
    }
    camel::utils::phase::count("rules.compiledSets", 1);
    return sets.keep(key, buildEngineRules(ctx, program, norm, argument));
}

// ---------------------------------------------------------------------- the proof

/// `Proof`, the opaque type of `explain` and `explain_all` (rewrite design 8.7). A proof holds a
/// copy of the run's record: the steps are values, not references into a graph that may be gone.
class ProofType final : public OtherType {
  public:
    static ProofType *get();
    static bool is(const Type *type);

    std::string toString() const override { return "Proof"; }
    std::string mangle() const override { return "rewrite.Proof"; }
    Type *clone(bool deep = false) const override;
    bool equals(Type *other) const override;
    CastSafety castSafetyFrom(Type *source) const override;
    bool assignableFrom(Type *source) const override;
    OtherType *cloneWithParams(std::span<Type *const> params) const override;

  private:
    explicit ProofType(TypeCode code) : OtherType(code) {}
};

/// The record of one attributed application (rewrite design 8.7): the steps, and for each graph
/// the runtime node id every live draft node took in the program the run produced. A step names
/// its nodes by draft id, the identity that chains one step to the next; the map is what lets a
/// `Node` of the produced program find the rewrite it stands in.
///
/// The definition is in proof.h: the debugger reads a proof's record from the proof the module
/// hands it, so the format has one owner, not a second copy in the tool.
/// `Proof`: what `explain` and `explain_all` answer (rewrite design 8.7), declared in proof.h for
/// the same reason. This file builds and prints it (proof.cpp holds those methods).

ProofType *ProofType::get() {
    // One object for the one `Proof` code, from the type table (see intern.h).
    static ProofType *instance = nullptr;
    static std::once_flag once;
    std::call_once(once, [] {
        const TypeCode code = registerOtherType("rewrite::Proof", TypeFlag::GC_Traced);
        instance            = static_cast<ProofType *>(
            TypeTable::instance().internOther(code, std::span<const uintptr_t>(), [&]() -> Type            *{
                void *mem = mm::permSpace().alloc(sizeof(ProofType), alignof(ProofType));
                ASSERT(mem != nullptr, "Failed to allocate ProofType from permSpace");
                return new (mem) ProofType(code);
            }));
    });
    return instance;
}

bool ProofType::is(const Type *type) { return type != nullptr && type->code() == get()->code(); }

Type *ProofType::clone(bool) const { return get(); }

bool ProofType::equals(Type *other) const { return is(other); }

CastSafety ProofType::castSafetyFrom(Type *source) const {
    return is(source) ? CastSafety::Safe : CastSafety::Forbidden;
}

bool ProofType::assignableFrom(Type *source) const { return is(source); }

OtherType *ProofType::cloneWithParams(std::span<Type *const>) const { return get(); }

/// What a verdict is about, read off the permissions the rule asks for:
///
///   * `reassociate` and `contract` let the rewriting change the rounding, so the proposition is
///     the two halves the rule gives it: real equality on the finite inputs and IEEE equality,
///     bit for bit, on the values a real model does not have (NaN, the infinities, -0) -- unless
///     the rule asks for `no_nans` / `no_infs` / `no_signed_zeros`, which narrow the domain the
///     assumptions cover rather than change what is claimed.
///   * `refine_accuracy` proves an error bound, not an equality (licence 2).
///   * `change_precision` claims the difference stays inside the error bound of the precision the
///     rewriting moves to (design principles 8.2), which is an error bound as well.
///   * everything else claims bit-for-bit equality, which is what a rule that needs no permission
///     is checked against (`kNoPermissions` compares slots, no tolerance).
std::string propositionOf(camel::core::sem::PermissionMask needs) {
    using camel::core::sem::kChangePrecision;
    using camel::core::sem::kContract;
    using camel::core::sem::kReassociate;
    using camel::core::sem::kRefineAccuracy;
    if ((needs & kRefineAccuracy) != 0) {
        return kPropositionErrorBound;
    }
    if ((needs & (kReassociate | kContract)) != 0) {
        return kPropositionRealEquality;
    }
    if ((needs & kChangePrecision) != 0) {
        return kPropositionErrorBound;
    }
    return kPropositionEquality;
}

/// The stream one rule's samples are drawn from: the seed is derived from the rule's identity --
/// its name together with the type tuple of the instance, `add_zero<i32>` -- and not from its place
/// in the array the caller passed, so the same rule draws the same samples in any call, whatever
/// else is checked beside it. `seed` stays the caller's knob: the identity decides *which* stream,
/// the seed *where* in it.
uint64_t sampleStreamOf(uint64_t seed, std::string_view identity) {
    uint64_t hash = 1469598103934665603ull; // FNV-1a, 64 bit
    for (const char c : identity) {
        hash ^= static_cast<uint64_t>(static_cast<uint8_t>(c));
        hash *= 1099511628211ull;
    }
    return seed ^ (hash * 1000003ull);
}

/// The function an engine is applied to (`f` of `f->rewrite<rules>`), read again from the
/// arguments each time it is used: a rule's condition is Camel code, and a safepoint, so the
/// collector may have moved it.
::Function *subjectOf(ArgsView &norm, size_t index = 0) { return norm.get<::Function *>(index); }

/// The function `norm[index]` is, over the graphs of `committed` (design principles 10.1: a
/// transform gives a function of the type it was given). The closure it had is kept, so the
/// values it captured are captured still, and the graph it names is the same graph.
::Function *functionOver(ArgsView &norm, size_t index, const camel::runtime::Program *committed) {
    ::Function *subject = subjectOf(norm, index);
    const camel::runtime::GraphId id =
        subject->graph() != nullptr ? subject->graph()->id() : camel::runtime::kInvalidGraphId;
    mm::NoCollectionScope noCollection;
    auto *target = committed->graph(id);
    if (target == nullptr) {
        target = committed->root();
    }
    // The value keeps the table its module has in the committed program; a root graph carries the
    // committed program's root table. It is made over the pair the committed program gives the
    // graph, with a copy of the subject's captures.
    return ::Function::createOver(
        *subject,
        target,
        mm::autoSpace(),
        camel::runtime::holderTableOf(*committed, target));
}

/// One application of rules: the program it produced and what the engine counted while applying
/// them (the rewrites and the nodes are summed over the graphs; the rounds are the rounds the
/// whole application made, each graph advancing in the same round).
struct Application {
    // program-holder-exempt: kept-by-another-root -- the detached commit is tracked by the
    // context, and the function value handed back reaches it through the heap.
    const camel::runtime::Program *program = nullptr;
    camel::runtime::RewriteStats stats;
    /// The subject's captured values became constants of the new graph the subject was rewritten as
    /// (see `specializeClosureBoundGraphInDraft`): the function value the caller gets has no
    /// closure to carry.
    bool captured = false;
    /// The graph of `program` the function value the caller gets names: the subject's own graph
    /// when it was edited in place, or the new graph the subject's graph was rewritten as when the
    /// value carried captures (`specializeClosureBoundGraphInDraft`).
    camel::runtime::GraphId graph = camel::runtime::kInvalidGraphId;
};

/// The function the rules rewrote from a subject that carried captures, over `committed` and with
/// no closure: the captured values became constants of the new graph `graph` the subject was
/// rewritten as, so the value has none to carry and the graph it names keeps the signature it had
/// (design principles 10.1: a transform gives a function of the type it was given).
::Function *
functionOverBound(const camel::runtime::Program *committed, camel::runtime::GraphId graph) {
    mm::NoCollectionScope noCollection;
    auto *target                          = committed->graph(graph);
    auto *named                           = target != nullptr ? target : committed->root();
    const camel::runtime::EnvTable *table = camel::runtime::holderTableOf(*committed, named);
    auto *function = ::Function::create(named, TupleType::create(), mm::autoSpace(), table);
    return function;
}

/// The graphs a rewrite may edit: the function it starts from, the graphs that function calls,
/// the graphs written inside it, and the graphs the transaction made. A graph the function only
/// names as a value is not a target: the graph dependencies of a function include the graph of
/// every function constant it holds (`describe(subject)` holds `subject`), while a call is a FUNC
/// node or a CALL whose callee value is a function of a graph. Reading that value (`describe`)
/// reads the program's value, and a rewrite hands out a new graph, leaving the value it was
/// (principles 11.3). A graph the root calls is a target by that call edge even when a function
/// constant also names it; the call's version is the new graph the new program carries, and the old
/// value stays as it was.
std::vector<camel::runtime::GCGraph *>
rewriteTargets(camel::runtime::RuntimeGraphDraftSession &session, camel::runtime::GCGraph *root) {
    // Adopt the programs the closure names and make the graphs the transaction made visible.
    session.collectReachableRuntimeGraphs();
    std::vector<camel::runtime::GCGraph *> targets;
    std::unordered_set<const camel::runtime::GCGraph *> seen;
    std::vector<camel::runtime::GCGraph *> queue;
    const auto push = [&](camel::runtime::GCGraph *graph) {
        if (graph != nullptr && seen.insert(graph).second) {
            queue.push_back(graph);
        }
    };
    push(root);
    for (auto *made : session.madeGraphs()) {
        push(made);
    }
    for (size_t head = 0; head < queue.size(); ++head) {
        auto *graph = queue[head];
        targets.push_back(graph);
        auto &draft        = session.edit(graph).edit();
        const size_t count = draft.nodeSlotCount();
        for (camel::runtime::gc_node_ref_t ref = 0; ref < count; ++ref) {
            if (!draft.alive(ref)) {
                continue;
            }
            const auto *header = draft.header(ref);
            if (header == nullptr) {
                continue;
            }
            if (header->kind == camel::runtime::GCNodeKind::Func) {
                // The target is the one the draft calls now, not the one the committed graph named
                // before this pass specialized the call: specialization retargets a FUNC node to a
                // copy that is neither a graph of the base program nor in its reach set, and the
                // committed call still names the declaration it replaced.
                if (camel::runtime::GCGraph *callee = draft.calleeGraphOf(ref)) {
                    push(callee);
                }
                continue;
            }
            if (header->kind != camel::runtime::GCNodeKind::Call) {
                continue;
            }
            // A CALL's callee is the function value it carries: follow the graph of that value when
            // the value is a function constant (or a bound function), so a call through a value is
            // a call edge while a value only passed as an argument is not.
            const auto with = draft.withInputsOf(ref);
            if (with.empty()) {
                continue;
            }
            camel::runtime::gc_node_ref_t value = with.front();
            for (size_t depth = 0; depth < 8; ++depth) {
                const auto *valueHeader = draft.header(value);
                if (valueHeader == nullptr ||
                    valueHeader->kind != camel::runtime::GCNodeKind::Gate) {
                    break;
                }
                const auto forwarded = draft.normInputsOf(value);
                if (forwarded.empty()) {
                    break;
                }
                value = forwarded.front();
            }
            const auto *valueHeader = draft.header(value);
            if (valueHeader == nullptr) {
                continue;
            }
            if (valueHeader->kind == camel::runtime::GCNodeKind::Bind) {
                // A BIND carries its target the same way a FUNC does, by value or by name; the
                // draft's resolver answers both, and follows a BIND that a specialization retired.
                if (camel::runtime::GCGraph *callee = draft.calleeGraphOf(value)) {
                    push(callee);
                }
                continue;
            }
            if (valueHeader->kind != camel::runtime::GCNodeKind::Data ||
                valueHeader->dataIndex >= 0) {
                continue;
            }
            const size_t index = static_cast<size_t>(-static_cast<int64_t>(valueHeader->dataIndex));
            const auto slots   = draft.staticSlots();
            const auto types   = draft.staticSlotTypes();
            if (index >= slots.size() || index >= types.size()) {
                continue;
            }
            const auto *type = types[index];
            if (type == nullptr || type->code() != TypeCode::Function) {
                continue;
            }
            ::Function *function = fromSlot<::Function *>(slots[index]);
            if (function == nullptr || function->graph() == nullptr) {
                continue;
            }
            session.adoptFunction(*function);
            push(session.work().graph(function->graph()->id()));
        }
        for (const auto id : draft.subGraphs()) {
            push(session.work().graph(id));
        }
    }
    return targets;
}

/// Specializes one round of the calls that pass a constant `with` argument, over every graph the
/// rewrite may edit: the copy of the callee the call names has that formal erased and the value
/// written as a constant.
///
/// This is the half binding the value's closure into its own graph does not reach. `f<w>` is a
/// `BIND` over the declaration's graph, and the product that reads `w` is in the *callee's* graph,
/// where `w` is a `with` port fed by the value at the call -- so binding the function value's own
/// closure leaves the graph a rule matches holding a port. Specializing the call puts the constant
/// where the product is.
///
/// Two entries, one rule each. A call the *subject* makes on a value it carries (its own closure,
/// the functor's `this`) goes through `specializeBoundFuncCallInDraft`
/// (`src/kernel/include/camel/runtime/draft_inline.h#specializeBoundFuncCallInDraft`), which bakes
/// it although it is GC-managed: the value belongs to that function value, and the carrier keeps
/// the same object. Everything else goes through the optimizer's own entry
/// (`src/kernel/include/camel/runtime/draft_inline.h#specializeDirectFuncInDraft`), which keeps
/// every GC-managed argument of a shared call dynamic -- a computed value another name also sees is
/// never frozen here.
///
/// Only a call whose every `with` argument is a constant (or one of the subject's captured values)
/// is specialized: a call carrying a value the program computes is left as it is. Answers whether
/// it specialized one, which is what makes the caller loop to a fixpoint: a copy made here can hold
/// a call of its own.
bool specializeConstantCalls(
    camel::runtime::RuntimeGraphDraftSession &session, camel::runtime::GCGraph *subject,
    ::Function *function, bool bound) {
    bool specialized = false;
    for (auto *graph : rewriteTargets(session, subject)) {
        if (isRuleSide(*graph)) {
            continue;
        }
        auto &transaction  = session.edit(graph);
        auto &draft        = transaction.edit();
        const size_t count = draft.nodeSlotCount();
        // The subject is the value the rules were handed, so its own closure is a value the caller
        // holds: a call it makes into a declaration that reads `with` is specialized on it
        // (`specializeBoundFuncCallInDraft`) -- as a capture port, or as the constant a
        // closure-bound version of the graph bound that port to. Every other graph only specializes
        // on constants.
        const bool boundGraph = bound && graph->id() == subject->id();
        for (camel::runtime::gc_node_ref_t ref = 0; ref < count; ++ref) {
            const auto *node = draft.header(ref);
            if (node == nullptr || node->kind != camel::runtime::GCNodeKind::Func) {
                continue;
            }
            const std::span<const camel::runtime::gc_node_ref_t> with = draft.withInputsOf(ref);
            if (with.empty()) {
                continue;
            }
            bool constant = true;
            for (const camel::runtime::gc_node_ref_t value : with) {
                const auto *argument = draft.header(value);
                const bool carried   = boundGraph &&
                                     std::ranges::find(draft.closureNodes(), value) !=
                                         draft.closureNodes().end();
                // A static value is a DATA node that reads the program's static area: the
                // negative data index is the slot, and no mark beside the node says it.
                const bool staticValue = argument != nullptr &&
                                         argument->kind == camel::runtime::GCNodeKind::Data &&
                                         argument->dataIndex < 0;
                constant = constant && argument != nullptr && (carried || staticValue);
            }
            if (!constant) {
                continue;
            }
            const bool boundCall =
                boundGraph &&
                camel::runtime::specializeBoundFuncCallInDraft(session, transaction, ref, function);
            specialized |= boundCall ||
                           camel::runtime::specializeDirectFuncInDraft(session, transaction, ref);
        }
    }
    return specialized;
}

/// The value a metric reads as `Match<rules>`, with the roots of the handles and values in it.
/// `value` owns the Match's one reference and keeps it rooted for the argument's lifetime; the
/// field roots in `roots` die first, then the Match's reference is given back.
struct MetricMatchArg {
    camel::execute::CallResult value;
    std::vector<std::unique_ptr<mm::RootHandle>> roots;
};

/// One parameter field of a `Match` record while it is being made. Handles and GC values are rooted
/// before anything else is allocated, then read from the root after the last allocation: a slot
/// written before a safepoint would name the old place of an object the collector moved.
struct MetricField {
    bool rooted   = false;
    size_t rootAt = 0;
    slot_t raw    = NullSlot;
    /// A field made here with one reference of its own. The Match record retains it when it stores
    /// the field; this handle gives the maker's reference back when the fields leave scope. A value
    /// the candidate already owns (a constant, the graph handle it passed) leaves this empty.
    std::unique_ptr<camel::rt::heap::ValueHandle> owned;
};

/// The id of the graph `program` resolves a by-name callee `name` of the graph `graphId` to: the
/// graph itself when the program holds it (its table is derived from the set), else the table the
/// key's module declares, which the program holds for every module it loads. A name no table holds
/// answers an invalid id.
camel::runtime::GraphId resolvedCalleeId(
    const camel::runtime::Program *program, camel::runtime::GraphId graphId,
    camel::core::SymId name) {
    if (program == nullptr || name == camel::core::kEmptySym) {
        return camel::runtime::kInvalidGraphId;
    }
    const camel::runtime::GCGraph *held = program->graph(graphId);
    const camel::runtime::GCGraph *target =
        held != nullptr ? program->calleeOfName(program->enclosingTable(held), name) : nullptr;
    if (target == nullptr) {
        target = program->calleeOfName(program->declaredTable(name), name);
    }
    return target != nullptr ? target->id() : camel::runtime::kInvalidGraphId;
}

/// Builds the `Match<rules>` value of one candidate for its metric. A `Node` field is a handle of
/// the draft the candidate was matched in; a `Graph` field (a generic rule's function parameter) is
/// a handle of the callee's graph, or the matched node's handle where the callee is an operator
/// (the graph of an operator is not a graph, and a metric that does not read that field keeps
/// working); a function value is the value itself; a plain constant field is the constant. The last
/// field is the value the instantiated right side built.
MetricMatchArg matchValueOf(
    const camel::runtime::Program *base, const camel::runtime::Rule &rule,
    const camel::runtime::Match &match, camel::runtime::gc_node_ref_t result, Type *matchType,
    camel::runtime::gc_node_ref_t root, Handle *graphHandle, uint32_t binding) {
    MetricMatchArg out;
    auto &writings = const_cast<camel::runtime::DraftWritings &>(match.writings);
    // A match can be in a graph this edit made (`static` expansion, `outline`), and that graph is
    // not in the program the rewrite read: it is in the draft's program, which holds the published
    // graphs and what the session adopted or made (`GraphDraft::program`,
    // docs/design/graph-editing/edit.cn.md 1). Resolving a callee or making a Graph handle
    // against the published base would leave the handle with no published graph, and a metric
    // reading it (`size(h)`) would fault (`graph.nodes`: the graph is not in its program). The
    // draft's program is the program its graphs are read in.
    const camel::runtime::Program *draftProgram = writings.transaction().graph().program();
    const camel::runtime::Program *program      = draftProgram != nullptr ? draftProgram : base;
    auto rootHandle = [&](Handle *handle,
                          HandleKind kind,
                          camel::rt::heap::ValueHandle *relocated = nullptr) -> MetricField {
        out.roots.push_back(
            std::make_unique<mm::RootHandle>(
                mm::autoSpace(),
                handle,
                HandleType::get(kind),
                "rewrite.metric",
                relocated));
        return MetricField{true, out.roots.size() - 1, NullSlot};
    };
    auto rootValue = [&](slot_t value,
                         Type *type,
                         camel::rt::heap::ValueHandle *relocated = nullptr) -> MetricField {
        if (type != nullptr && type->isGCTraced()) {
            out.roots.push_back(
                std::make_unique<mm::RootHandle>(
                    mm::autoSpace(),
                    rtdata::fromSlot<rtdata::Object *>(value),
                    type,
                    "rewrite.metricValue",
                    relocated));
            return MetricField{true, out.roots.size() - 1, NullSlot};
        }
        return MetricField{false, 0, value};
    };
    auto nodeOf = [&](camel::runtime::gc_node_ref_t ref) -> MetricField {
        Handle *handle    = matchNodeHandleOf(writings, ref, graphHandle);
        auto owned        = std::make_unique<camel::rt::heap::ValueHandle>(handle);
        MetricField field = rootHandle(handle, HandleKind::Node, owned.get());
        field.owned       = std::move(owned);
        return field;
    };
    auto functionOf = [&](camel::runtime::gc_node_ref_t node, Type *fieldType) -> MetricField {
        if (node == camel::runtime::kInvalidNodeRef) {
            return MetricField{false, 0, NullSlot};
        }
        camel::runtime::GraphId callee = camel::runtime::kInvalidGraphId;
        auto &draft                    = writings.transaction().edit();
        const auto *header             = draft.header(node);
        if (header != nullptr && (header->kind == camel::runtime::GCNodeKind::Func ||
                                  header->kind == camel::runtime::GCNodeKind::Bind)) {
            const camel::core::SymId name = draft.calleeNameOf(node);
            if (name != camel::core::kEmptySym) {
                callee = resolvedCalleeId(program, draft.id(), name);
            } else {
                callee = draft.calleeIdOf(node);
            }
        }
        if (!camel::runtime::isValid(callee)) {
            // An operator is not a graph: the field is a Node handle, which a metric that does
            // not read the field never looks through. Reading it as a function faults with the
            // mismatch named by the caller's type.
            return nodeOf(node);
        }
        camel::runtime::GCGraph *graph = program != nullptr ? program->graph(callee) : nullptr;
        if (graph == nullptr) {
            return nodeOf(node);
        }
        const camel::runtime::EnvTable *table = camel::runtime::holderTableOf(*program, graph);
        ::Function *function =
            ::Function::create(graph, graph->closureTupleType(), mm::autoSpace(), table);
        auto owned = std::make_unique<camel::rt::heap::ValueHandle>(function);
        out.roots.push_back(
            std::make_unique<mm::RootHandle>(
                mm::autoSpace(),
                function,
                fieldType != nullptr ? fieldType : graph->funcType(),
                "rewrite.metricFunction",
                owned.get()));
        MetricField field{true, out.roots.size() - 1, NullSlot};
        field.owned = std::move(owned);
        return field;
    };
    const auto *enumType = camel::core::type::asEnumType(matchType);
    const auto *singleRecord =
        enumType == nullptr ? dynamic_cast<const StructType *>(matchType) : nullptr;
    // The variant of a rule set's enum is named by the rule, not by an instance (`fold_unary`, not
    // `fold_unary<int>`): an instance name is its declaration's name and a suffix after `<` or `#`.
    uint32_t tag             = 0;
    const StructType *record = singleRecord;
    if (enumType != nullptr) {
        const auto &variants        = enumType->variants();
        bool found                  = false;
        const std::string_view name = rule.name;
        for (uint32_t at = 0; at < variants.size(); ++at) {
            const std::string_view variant = variants[at].name;
            if (name == variant || name.starts_with(std::string(variant) + "<") ||
                name.starts_with(std::string(variant) + "#")) {
                tag   = at;
                found = true;
                break;
            }
        }
        if (!found && !variants.empty()) {
            // An instance name can be decorated in another way; the first variant whose name is
            // the beginning of the rule's name still names the rule.
            for (uint32_t at = 0; at < variants.size(); ++at) {
                if (name.starts_with(variants[at].name)) {
                    tag   = at;
                    found = true;
                    break;
                }
            }
        }
        const auto &variant = enumType->variant(tag);
        if (variant.fieldTypes.empty()) {
            throw camel::runtime::RuleCompileError(
                std::format(
                    "Rule '{}': the metric's Match enum has no field for the match.",
                    rule.name));
        }
        record = dynamic_cast<const StructType *>(variant.fieldTypes[0]);
        if (record == nullptr) {
            throw camel::runtime::RuleCompileError(
                std::format(
                    "Rule '{}': the metric's Match enum variant is not a record of the match.",
                    rule.name));
        }
    }
    if (record == nullptr) {
        throw camel::runtime::RuleCompileError(
            std::format(
                "Rule '{}': a metric's parameter is not a Match record or enum of rules.",
                rule.name));
    }
    const size_t fieldCount = record->size();
    if (fieldCount == 0) {
        throw camel::runtime::RuleCompileError(
            std::format("Rule '{}': the metric's Match record has no fields.", rule.name));
    }
    // The record is the rule's own parameters, then the three fields the engine keeps (root,
    // graph, binding), and `result` last. A metric reads the parameters and `result`; the three
    // are read by `at:`.
    if (fieldCount < 4) {
        throw camel::runtime::RuleCompileError(
            std::format("Rule '{}': the metric's Match record has no fields.", rule.name));
    }
    const size_t ownParams     = fieldCount - 4;
    const size_t hiddenRoot    = fieldCount - 4;
    const size_t hiddenGraph   = fieldCount - 3;
    const size_t hiddenBinding = fieldCount - 2;
    const size_t resultAt      = fieldCount - 1;
    // Where each parameter's ports begin on the left side: a pack parameter (`...xs: ...P`) is one
    // run of ports, one per member its instance expanded it into, and the metric's field for it is
    // the array of the handles those ports matched; an ordinary parameter is one port. A rule that
    // writes no pack has one port per parameter.
    std::vector<uint32_t> portStarts(ownParams, 0);
    {
        uint32_t next = 0;
        for (size_t i = 0; i < ownParams; ++i) {
            portStarts[i] = next;
            next += i < rule.paramPorts.size() ? rule.paramPorts[i] : 1;
        }
    }
    std::vector<MetricField> values;
    values.reserve(fieldCount);
    for (size_t i = 0; i < fieldCount; ++i) {
        Type *fieldType = record->typeAt(i);
        if (i == hiddenRoot) {
            values.push_back(
                root == camel::runtime::kInvalidNodeRef ? MetricField{false, 0, NullSlot}
                                                        : nodeOf(root));
            continue;
        }
        if (i == hiddenGraph) {
            values.push_back(
                graphHandle != nullptr ? rootHandle(graphHandle, HandleKind::Graph)
                                       : MetricField{false, 0, NullSlot});
            continue;
        }
        if (i == hiddenBinding) {
            values.push_back(MetricField{false, 0, toSlot<Int64>(binding)});
            continue;
        }
        if (i == resultAt) {
            values.push_back(
                result == camel::runtime::kInvalidNodeRef ? MetricField{false, 0, NullSlot}
                                                          : nodeOf(result));
            continue;
        }
        const uint32_t portStart = i < portStarts.size() ? portStarts[i] : static_cast<uint32_t>(i);
        const uint32_t portWidth = i < rule.paramPorts.size() ? rule.paramPorts[i] : 1;
        const bool isPack =
            fieldType != nullptr && camel::core::type::asArrayType(fieldType) != nullptr &&
            HandleType::is(camel::core::type::asArrayType(fieldType)->elemType(), HandleKind::Node);
        const bool isNode     = HandleType::is(fieldType, HandleKind::Node);
        const bool isGraph    = HandleType::is(fieldType, HandleKind::Graph);
        const bool isFunction = fieldType != nullptr && fieldType->code() == TypeCode::Function;
        const bool isConst =
            portStart < rule.constParams.size() && rule.constParams[portStart] != 0;
        const camel::runtime::gc_node_ref_t bound =
            portStart < match.vars.size() ? match.vars[portStart] : camel::runtime::kInvalidNodeRef;
        const auto constantOfField = [&]() -> std::optional<std::pair<slot_t, Type *>> {
            if (portStart >= match.vars.size()) {
                return std::nullopt;
            }
            return match.constant(static_cast<uint32_t>(portStart));
        };
        if (isPack) {
            // The field is the run of handles the pack parameter's ports matched, one per member:
            // an empty run is the empty array, a value the metric can read the length of.
            const auto *arrayType = camel::core::type::asArrayType(fieldType);
            Array *array          = Array::create(mm::autoSpace(), portWidth);
            auto owned            = std::make_unique<camel::rt::heap::ValueHandle>(array);
            MetricField field     = rootValue(toSlot(array), fieldType, owned.get());
            field.owned           = std::move(owned);
            for (uint32_t k = 0; k < portWidth; ++k) {
                const uint32_t at = portStart + k;
                if (at >= match.vars.size() || match.vars[at] == camel::runtime::kInvalidNodeRef) {
                    continue;
                }
                camel::graphmod::HandleRef member(
                    matchNodeHandleOf(writings, match.vars[at], graphHandle));
                // Making a handle can collect: the array is read from its root after that.
                auto *held = static_cast<::Array *>(out.roots[field.rootAt]->get());
                held->set<Object *>(k, member.get(), arrayType);
            }
            values.push_back(std::move(field));
            continue;
        }
        if (bound == camel::runtime::kInvalidNodeRef) {
            values.push_back(MetricField{false, 0, NullSlot});
            continue;
        }
        if (isNode) {
            values.push_back(nodeOf(bound));
        } else if (isGraph || isFunction) {
            const auto constant = constantOfField();
            if (isConst && constant.has_value() && constant->second != nullptr &&
                constant->second->code() == TypeCode::Function) {
                values.push_back(rootValue(constant->first, constant->second));
            } else if (isFunction) {
                values.push_back(functionOf(bound, fieldType));
            } else {
                // A generic rule's function parameter is a Graph handle. A callee graph gives one;
                // an operator has no graph, so its node handle stands in (and is not read as a
                // graph by a metric that does not use the field).
                camel::runtime::GraphId callee = camel::runtime::kInvalidGraphId;
                auto &draft                    = writings.transaction().edit();
                const auto *header             = draft.header(bound);
                if (header != nullptr && (header->kind == camel::runtime::GCNodeKind::Func ||
                                          header->kind == camel::runtime::GCNodeKind::Bind)) {
                    const camel::core::SymId name = draft.calleeNameOf(bound);
                    if (name != camel::core::kEmptySym) {
                        callee = resolvedCalleeId(program, draft.id(), name);
                    } else {
                        callee = draft.calleeIdOf(bound);
                    }
                }
                if (camel::runtime::isValid(callee)) {
                    Handle *handle = Handle::create(
                        HandleKind::Graph,
                        graphHandle != nullptr ? graphHandle->function() : nullptr,
                        program,
                        callee,
                        0,
                        nullptr,
                        mm::autoSpace());
                    auto owned        = std::make_unique<camel::rt::heap::ValueHandle>(handle);
                    MetricField field = rootHandle(handle, HandleKind::Graph, owned.get());
                    field.owned       = std::move(owned);
                    values.push_back(std::move(field));
                } else {
                    values.push_back(nodeOf(bound));
                }
            }
        } else {
            const auto constant = constantOfField();
            if (!constant.has_value()) {
                values.push_back(MetricField{false, 0, NullSlot});
            } else {
                values.push_back(rootValue(constant->first, constant->second));
            }
        }
    }
    auto materialize = [&](const std::vector<MetricField> &pending, size_t count) {
        std::vector<slot_t> slots;
        slots.reserve(count);
        for (size_t i = 0; i < count; ++i) {
            slots.push_back(
                pending[i].rooted ? toSlot(out.roots[pending[i].rootAt]->get()) : pending[i].raw);
        }
        return slots;
    };
    if (singleRecord != nullptr) {
        const auto slots    = materialize(values, fieldCount);
        Struct *recordValue = Struct::create(fieldCount, mm::autoSpace());
        // The type releases the fields' references and is what retains them when they are written;
        // it stands on the value before a field holding a reference is written.
        recordValue->setType(singleRecord);
        for (size_t i = 0; i < slots.size(); ++i) {
            recordValue->set(i, slots[i]);
        }
        out.value = camel::execute::CallResult(toSlot(recordValue), matchType);
        // The record holds the fields now; the references their makers held come back when the
        // fields leave scope. `out.value` keeps the record rooted and holds the one reference the
        // record was made with.
        // The record owns its fields; the roots that only kept the makers' values alive are no
        // longer needed. Drop those roots while the handles they write into are still alive, then
        // give the makers' references back.
        out.roots.clear();
        values.clear();
        return out;
    }
    const auto slots = materialize(values, fieldCount);
    Struct *payload  = Struct::create(fieldCount, mm::autoSpace());
    payload->setType(record);
    for (size_t i = 0; i < slots.size(); ++i) {
        payload->set(i, slots[i]);
    }
    out.roots.push_back(
        std::make_unique<mm::RootHandle>(
            mm::autoSpace(),
            payload,
            record,
            "rewrite.metricPayload"));
    const size_t payloadAt = out.roots.size() - 1;
    Variant *variantValue = Variant::create(tag, 1, mm::autoSpace());
    variantValue->setType(enumType);
    out.value = camel::execute::CallResult(toSlot(variantValue), matchType);
    variantValue->set(0, toSlot(out.roots[payloadAt]->get()));
    // The variant holds the payload's fields now; the reference the payload itself was made with
    // comes back before any further safepoint. Neither the payload root nor a counted handle may
    // outlive the other here, so the root goes first and the handle releases at once.
    {
        camel::rt::heap::ValueHandle payloadOwned(out.roots[payloadAt]->get());
        out.roots[payloadAt].reset();
    }
    // The variant (and its payload) owns the fields now; drop the field roots while the handles
    // they write into are still alive, then give the makers' references back. `out.value` keeps
    // the Match rooted and holds its one reference.
    out.roots.clear();
    values.clear();
    return out;
}

/// The value a metric reads for one candidate; the position is the engine's own and stays
/// unfilled for a metric, which never reads it.
MetricMatchArg metricMatchOf(
    const camel::runtime::Program *base, const camel::runtime::RewriteCandidate &candidate,
    Type *matchType) {
    return matchValueOf(
        base,
        candidate.rule,
        candidate.match,
        candidate.result,
        matchType,
        candidate.match.root,
        nullptr,
        0);
}

static std::function<double(const camel::runtime::RewriteCandidate &)>
makeByCost(Context &ctx, ::Function *cost, Type *costType);

/// The selection a `rewrite` call asks for: the metrics the call wrote, read from its `with`
/// parameters, and the one table of keys whose equality decides what shares a charge. The table
/// lives in the closure for the whole rewrite (across rounds); it remembers a key's value, rooted,
/// not its address. The local `by:` cost is read from its own parameter and is independent of the
/// whole-pass metrics: `metricBase` names the first metric parameter (rewrite 5, run absent).
camel::runtime::RewriteSelection makeRewriteSelection(
    Context &ctx, ArgsView &with, const camel::runtime::Program *base, size_t metricBase,
    size_t byIndex) {
    auto optionalFunction = [&](size_t index) -> ::Function * {
        if (with.size() <= index) {
            return nullptr;
        }
        // A metric parameter is `((m: Match<rules>) => int)?`: the value a call writes for it is
        // the one-slot tuple the nullable form puts around the function, or the null slot when
        // it is left out. Read the payload, not the tuple's address as a function value.
        slot_t slot = with.slot(index);
        if (asNullable(with.type(index)) != nullptr) {
            if (isNullWord(slot)) {
                return nullptr;
            }
            slot = nullablePayload(slot);
        } else if (with.type(index) == nullptr || with.type(index)->code() == TypeCode::Void) {
            return nullptr;
        }
        return fromSlot<::Function *>(slot);
    };
    ::Function *score    = optionalFunction(metricBase);
    ::Function *cost     = optionalFunction(metricBase + 1);
    ::Function *key      = optionalFunction(metricBase + 2);
    const int64_t budget = with.size() > metricBase + 3 ? with.get<Int64>(metricBase + 3) : -1;
    ::Function *by       = optionalFunction(byIndex);
    const bool measured  = score != nullptr || cost != nullptr || key != nullptr || budget >= 0;
    if (!measured && by == nullptr) {
        return {};
    }
    ::Function *primary = score != nullptr ? score : (cost != nullptr ? cost : key);
    Type *matchType     = nullptr;
    if (primary != nullptr && primary->graph() != nullptr &&
        primary->graph()->funcType() != nullptr) {
        const auto types = primary->graph()->funcType()->normTypesSpan();
        if (!types.empty()) {
            matchType = types[0];
        }
    }
    struct KeyEntry {
        Type *type = nullptr;
        camel::execute::CallResult owned;
    };
    auto keys = std::make_shared<std::vector<KeyEntry>>();
    auto vm   = std::make_shared<NodeVMRunner>(ctx.shared_from_this());
    camel::runtime::RewriteSelection selection;
    selection.budget = budget;
    if (by != nullptr) {
        Type *byType     = by->graph() != nullptr ? by->graph()->funcType() : nullptr;
        selection.byCost = makeByCost(ctx, by, byType);
    }
    if (measured) {
        selection.measure = [base, score, cost, key, matchType, keys, vm](
                                const camel::runtime::RewriteCandidate &candidate) {
            camel::runtime::RewriteMeasure answer;
            if (score == nullptr && cost == nullptr && key == nullptr) {
                return answer;
            }
            if (matchType == nullptr || matchType->code() == TypeCode::TypeVar) {
                throw camel::runtime::RuleCompileError(
                    "A rewrite metric's `Match` must name a literal rule set; a rule set held in a "
                    "variable or computed is not supported (`Match<[rule, ...]>` names the literal "
                    "array, `Match<rule>` one rule).");
            }
            MetricMatchArg argument = metricMatchOf(base, candidate, matchType);
            // A call keeps the caller's references (`callGraph` takes one of its own for every
            // counted formal and gives that back at the formal's last use). A candidate's Match is
            // one value given to every metric it names (`score`, `charge`, `key`); `argument.value`
            // owns the reference the Match was made with and keeps it rooted and current after
            // every trace, and gives it back when the argument leaves scope, after its roots.
            const auto callMetric = [&](::Function *function) -> camel::execute::CallResult {
                if (function == nullptr) {
                    return {};
                }
                std::vector<slot_t> args{argument.value.slot()};
                return vm->callFunction(function, args);
            };
            const auto numberOf = [](slot_t slot, Type *type, double fallback) -> double {
                if (type == nullptr) {
                    return fallback;
                }
                switch (type->code()) {
                case TypeCode::Float64:
                    return rtdata::fromSlot<double>(slot);
                case TypeCode::Float32:
                    return static_cast<double>(rtdata::fromSlot<float>(slot));
                case TypeCode::Int32:
                    return static_cast<double>(rtdata::fromSlot<int32_t>(slot));
                case TypeCode::Int64:
                    return static_cast<double>(rtdata::fromSlot<Int64>(slot));
                default:
                    return fallback;
                }
            };
            if (score != nullptr) {
                const auto value = callMetric(score);
                answer.score =
                    numberOf(value.slot(), score->graph()->funcType()->exitType(), answer.score);
            }
            if (cost != nullptr) {
                const auto value    = callMetric(cost);
                const double number = numberOf(
                    value.slot(),
                    cost->graph()->funcType()->exitType(),
                    static_cast<double>(answer.cost));
                answer.cost = static_cast<int64_t>(number);
            } else {
                answer.cost = 1;
            }
            if (answer.cost < 0) {
                answer.cost = 0;
            }
            if (key != nullptr) {
                Type *keyType = key->graph()->funcType()->exitType();
                KeyEntry current{keyType, callMetric(key)};
                size_t id = 0;
                for (size_t at = 0; at < keys->size(); ++at) {
                    const KeyEntry &known = (*keys)[at];
                    if (known.type != nullptr && keyType != nullptr &&
                        camel::core::rtdata::valuesEqualByContent(
                            known.owned.slot(),
                            current.owned.slot(),
                            keyType)) {
                        id = at + 1;
                        break;
                    }
                }
                if (id == 0) {
                    keys->push_back(std::move(current));
                    id = keys->size();
                }
                answer.hasKey = true;
                answer.key    = id;
            }
            return answer;
        };
    }
    return selection;
}

/// The argument view a constant-folding operator kernel reads: the operands are static slots, the
/// way `eval` and the C++ fold read a constant expression.
class RewriteStaticArgs final : public ArgsView {
  public:
    RewriteStaticArgs(std::vector<slot_t> slots, std::vector<Type *> types)
        : slots_(std::move(slots)), types_(std::move(types)) {}
    size_t size() const override { return slots_.size(); }
    slot_t slot(size_t index) const override { return slots_[index]; }
    void setSlot(size_t index, slot_t value) override { slots_[index] = value; }
    TypeCode code(size_t index) const override { return types_[index]->code(); }
    Type *type(size_t index) const override { return types_[index]; }

  private:
    std::vector<slot_t> slots_;
    std::vector<Type *> types_;
};

/// Folds a static operator call (`op(x, y)` whose callee is matched as an operator) when all its
/// operands are constants. The operator is the one node's record names, and its kernel is run with
/// the operands as static slots; a step that cannot be done returns the reason, so the application
/// that wrote the `static` call is void and `why_not` can name it (design principles 3.6, 9.7). A
/// kernel that faults when evaluated warns once, as fold does (design principles 3.6). The result
/// is a constant node in the draft.
camel::runtime::StaticExpansion foldStaticOperator(
    Context &ctx, camel::runtime::DraftWritings &writings, camel::runtime::gc_node_ref_t node) {
    const auto failed = [](std::string reason) {
        return camel::runtime::StaticExpansion{camel::runtime::kInvalidNodeRef, std::move(reason)};
    };
    auto &draft        = writings.transaction().edit();
    const auto *header = draft.header(node);
    if (header == nullptr) {
        return failed("static operator fold: the call has no node record");
    }
    if (header->kind != camel::runtime::GCNodeKind::Oper) {
        return failed("static operator fold: the callee is not an operator");
    }
    if (header->dataType == nullptr) {
        return failed("static operator fold: the operator has no result type");
    }
    if (!draft.withInputsOf(node).empty()) {
        return failed(
            "static operator fold: the operator call has inputs that are not static operands");
    }
    const auto *body =
        reinterpret_cast<const camel::runtime::GCOperBody *>(draft.payloadOf(node).data());
    if (body == nullptr) {
        return failed("static operator fold: the operator call has no operator record");
    }
    if (camel::core::OperatorTable::instance().effectOf(body->oper) !=
        camel::core::sem::Effect::Pure) {
        return failed("static operator fold: the operator is not pure");
    }
    std::vector<slot_t> slots;
    std::vector<Type *> types;
    size_t operand = 0;
    for (camel::runtime::gc_node_ref_t input : draft.normInputsOf(node)) {
        const auto value = writings.constantOf(input);
        if (!value.has_value() || value->second == nullptr) {
            return failed(
                std::format(
                    "static operator fold: operand {} of the operator is not a constant when the "
                    "rule "
                    "is applied",
                    operand));
        }
        slots.push_back(value->first);
        types.push_back(value->second);
        ++operand;
    }
    operator_t kernel = body->op;
    if (kernel == nullptr) {
        const auto found = ctx.execMgr().find(std::string(body->uri()));
        if (!found) {
            return failed("static operator fold: the operator has no kernel");
        }
        kernel = *found;
    }
    RewriteStaticArgs with({}, {});
    RewriteStaticArgs norm(std::move(slots), std::move(types));
    with.setResultType(header->dataType);
    norm.setResultType(header->dataType);
    slot_t result = NullSlot;
    try {
        result = kernel(with, norm, ctx);
    } catch (const camel::core::error::RuntimeFault &fault) {
        raisePassWarning(
            ctx,
            camel::core::error::RuntimeDiag::ConstantExpressionFaults,
            draft.nodeOrigin(node),
            fault.what());
        return failed(std::format("static operator fold: the operator faulted: {}", fault.what()));
    } catch (...) {
        return failed("static operator fold: the operator raised an error");
    }
    return camel::runtime::StaticExpansion{
        writings
            .constantNode(result, header->dataType, header->permissions, draft.nodeRegion(node)),
        {}};
}

/// One expander for every caller that has a draft session and can inline a callee: an operator
/// `static` call is folded, and a function `static` call is devirtualized and inlined in place.
/// The graph and session are the caller's, and so is the draft the expansion writes. A failure is
/// the reason the application that wrote the call is void.
camel::runtime::DraftWritings::StaticCallExpander makeStaticCallExpander(
    Context &ctx, camel::runtime::RuntimeGraphDraftSession &session,
    camel::runtime::GraphTransaction &transaction, camel::runtime::DraftWritings &writings) {
    return [&ctx, &session, &transaction, &writings](
               camel::runtime::gc_node_ref_t node) -> camel::runtime::StaticExpansion {
        const auto failed = [](std::string reason) {
            return camel::runtime::StaticExpansion{
                camel::runtime::kInvalidNodeRef,
                std::move(reason)};
        };
        if (node == camel::runtime::kInvalidNodeRef) {
            return failed("static call expansion: the call is not a live node");
        }
        const auto *header = transaction.edit().header(node);
        if (header == nullptr) {
            return failed("static call expansion: the call has no node record");
        }
        if (header->kind == camel::runtime::GCNodeKind::Oper) {
            return foldStaticOperator(ctx, writings, node);
        }
        try {
            if (header->kind == camel::runtime::GCNodeKind::Call &&
                !camel::runtime::devirtualizeStaticCallInDraft(session, transaction, node, true)) {
                return failed(
                    "static call expansion: the callee cannot be determined when the rule is "
                    "applied");
            }
            header = transaction.edit().header(node);
            if (header == nullptr || header->kind != camel::runtime::GCNodeKind::Func) {
                return failed("static call expansion: the callee is not a function");
            }
            const camel::runtime::DraftInlineResult result =
                camel::runtime::inlineCallableInDraft(session, transaction, node);
            if (!result) {
                if (result.gaveUpOnValueExit) {
                    return failed(
                        "static call expansion: the callee's body has no value to hand back");
                }
                return failed("static call expansion: the callee cannot be expanded at this site");
            }
            return camel::runtime::StaticExpansion{result.valueExit, {}};
        } catch (const camel::runtime::RuleSkipped &e) {
            return failed(std::string("static call expansion: ") + e.what());
        } catch (const camel::core::error::RuntimeFault &fault) {
            return failed(std::format("static call expansion: {}", fault.what()));
        }
    };
}

/// The names of the action rules in a compiled set, in the set's order: a rewrite or saturation
/// reports on these by name even when one of them matched nothing at all.
std::vector<std::string> actionRuleNames(std::span<const camel::runtime::Rule> compiled) {
    std::vector<std::string> names;
    for (const camel::runtime::Rule &rule : compiled) {
        if (rule.action) {
            names.push_back(rule.name);
        }
    }
    return names;
}

/// Adds up the action-rule reports of the graphs one call edited: an application's count is the
/// call's count, and the reasons of each dropped application are kept as they came.
void addActionReports(
    std::vector<camel::runtime::ActionRuleReport> &into,
    const std::vector<camel::runtime::ActionRuleReport> &from) {
    for (const camel::runtime::ActionRuleReport &report : from) {
        const auto found = std::find_if(into.begin(), into.end(), [&](const auto &other) {
            return other.rule == report.rule;
        });
        if (found == into.end()) {
            into.push_back(report);
            continue;
        }
        found->applied += report.applied;
        found->reasons.insert(found->reasons.end(), report.reasons.begin(), report.reasons.end());
    }
}

/// The reasons a rule lost applications as one phrase: each distinct reason once, with how many
/// applications it lost, cut short when a block's own fault message is long.
std::string actionDropReasons(const std::vector<std::string> &reasons) {
    std::vector<std::pair<std::string, size_t>> counted;
    for (const std::string &reason : reasons) {
        std::string text = reason;
        if (text.size() > 160) {
            text.resize(157);
            text += "...";
        }
        const auto found = std::find_if(counted.begin(), counted.end(), [&](const auto &other) {
            return other.first == text;
        });
        if (found == counted.end()) {
            counted.emplace_back(std::move(text), 1);
        } else {
            ++found->second;
        }
    }
    std::string joined;
    for (const auto &[reason, count] : counted) {
        if (!joined.empty()) {
            joined += "; ";
        }
        joined += reason;
        if (count > 1) {
            joined += std::format(" (x{})", count);
        }
    }
    return joined;
}

/// Tells the user what the action rules of one `rewrite`/`saturate` call did: one warning per rule
/// that lost an application, with how many applied, how many were dropped and why, and -- for a
/// saturation, whose contract is that its rules add writings (graph-editing README 16.2) -- one
/// for a rule that did not succeed once. A dropped application is not a fault of the program, so
/// the call goes on.
void warnActionRules(
    Context &ctx, const std::vector<camel::runtime::ActionRuleReport> &reports,
    const std::vector<std::string> &actionRules, const char *mode, bool reportNeverSucceeded) {
    for (const std::string &rule : actionRules) {
        const auto found = std::find_if(reports.begin(), reports.end(), [&](const auto &report) {
            return report.rule == rule;
        });
        const size_t applied = found != reports.end() ? found->applied : 0;
        const size_t dropped = found != reports.end() ? found->reasons.size() : 0;
        if (dropped == 0 && !(reportNeverSucceeded && applied == 0)) {
            continue;
        }
        std::string detail = std::format(
            "Action rule '{}' during {}: {} applied, {} dropped",
            rule,
            mode,
            applied,
            dropped);
        if (dropped != 0) {
            detail += std::format(" ({})", actionDropReasons(found->reasons));
        } else {
            detail += std::format("; no application succeeded in this {}", mode);
        }
        detail += '.';
        raisePassWarning(
            ctx,
            camel::core::error::RuntimeDiag::RuleActionVoided,
            camel::source::kInvalidOriginId,
            detail);
    }
}

/// Applies `compiled` one way, in place, to a fixpoint over at most `maxRounds` rounds, to every
/// graph of `base` that is not a side of a rule. A condition is Camel code, and so is a safepoint:
/// every draft the session has opened must keep its static values relocatable until the commit
/// reads them again, not only the one being rewritten now.
///
/// `log`, when given, is the attribution of the application (rewrite design 8.7): the engine
/// records one step per rewrite, and this function names the graph each step was made in and the
/// runtime node id each live draft node took in the program the commit made. It is passed in from
/// `run` and is null for every other caller, so a plain `rewrite` records nothing and allocates
/// nothing for the record.
Application applyRewrite(
    Context &ctx, const camel::runtime::Program *base, ::Function *function,
    std::span<const camel::runtime::Rule> compiled, camel::core::sem::NumericPolicy policy,
    size_t maxRounds, RewriteRecord *record = nullptr,
    camel::runtime::DeletionProtection protection = {}, bool ordered = false,
    const camel::runtime::RewriteSelection &selection = {}) {
    camel::runtime::GCGraph *const namedSubject = function->graph();
    // A value that carries captures is rewritten as a **new** graph: its closure is baked into a
    // closure-bound version of the graph (design principles 11.3: a rewrite hands out a new graph,
    // leaving the value it was). The graph the value named keeps its capture ports, because its
    // callers still call it by name and pass the captures (`main`'s direct call of a captured
    // declaration, the BIND over a bound value's graph); a rule edit of that version would hand
    // them a graph of another arity. A value that carries no captures is edited in place, its
    // version moving with the same signature. Which of the two is the case is the kernel helper's
    // answer: it returns the graph the rewrite edits, the value's own when it carries no captures
    // and a new graph otherwise.
    camel::runtime::GCGraph *subject = namedSubject;
    camel::runtime::RuntimeGraphDraftSession session(ctx.shared_from_this(), base, namedSubject);
    session.setKeepValueHeldFunctions(true);
    camel::runtime::RuntimeGraphDraftSession::RootScope draftRoots(session);
    camel::runtime::RewriteStats total;
    total.fixpoint                  = true;
    camel::runtime::RewriteLog *log = record != nullptr ? &record->steps : nullptr;
    // What the action rules did, gathered over the graphs this call edits: the warning is the
    // call's, not one graph's (see `warnActionRules`).
    std::vector<camel::runtime::ActionRuleReport> actionReports;
    // The values the subject captured are constants of the graph the rules read, before the first
    // round: `matmul(x, w)` with `w` bound (`f<w>`, `--arg`) or captured is a product over a
    // constant, not over a port (see `specializeClosureBoundGraphInDraft`).
    bool captured = false;
    if (camel::runtime::GCGraph *bound = camel::runtime::specializeClosureBoundGraphInDraft(
            session,
            function,
            session.nextSpecializationNonce());
        bound != nullptr && bound != namedSubject) {
        subject  = bound;
        captured = true;
        // A graph this edit made is delivered by the commit whether or not a draft names it yet;
        // nothing in the program the commit starts from names this one.
        session.noteMadeGraph(subject);
    }
    // The calls that pass a value the subject carries, or a constant, into their callee are
    // specialized before the rules run, to a fixpoint over the copies each specialization makes:
    // the product that reads a bound weight is in the callee's graph, and only the specialized copy
    // holds the constant where it is read (see `specializeConstantCalls`). The bound-call entry
    // recognizes the argument as one of the graph's captured values (`GraphDraft::closureNodes`)
    // or, in the new version of a captured value's graph, as the constant that version's closure
    // binding put there. Eight rounds is the guard: a chain of calls deeper than that is left to
    // whatever runs next, and the graph is sound either way.
    for (size_t round = 0; round < 8; ++round) {
        if (!specializeConstantCalls(session, subject, function, captured)) {
            break;
        }
    }
    // A member read on a constant is a constant before the first rule asks: a weight the program
    // wrote inside a struct reads `m.w` (an access node) until the optimizer's own static-access
    // fold runs, and `is_constant` asks about the node, not about what it reads. The fold is the
    // one `std::cxx::fold` runs (`camel::passes::opt::foldStaticAccess`,
    // `src/stdlib/std/cxx/opt/include/camel/passes/opt/static_access.h#foldStaticAccess`).
    //
    // It is asked here with no bound, and that is not a second budget policy: the engine already
    // materializes the values a function value carries with no bound
    // (`specializeClosureBoundGraphInDraft`), and the bounded policy belongs to `std::opt`, whose
    // `constant_budget` is a pass parameter this function is not given (`rewrite(p, rules)` has no
    // such word). The bound a caller writes still decides
    // what `std::opt` folds; the same fold reading "everything" here keeps the one implementation.
    // Folding repeats until it stops, because folding one read can expose another (a field of a
    // struct the fold held back before the struct itself was folded).
    for (auto *graph : rewriteTargets(session, subject)) {
        if (isRuleSide(*graph)) {
            continue;
        }
        auto &transaction = session.edit(graph);
        for (size_t round = 0; round < 8; ++round) {
            bool folded        = false;
            const size_t count = transaction.edit().nodeSlotCount();
            for (camel::runtime::gc_node_ref_t ref = 0; ref < count; ++ref) {
                folded |= camel::passes::opt::foldStaticAccess(
                    transaction, ref, std::numeric_limits<size_t>::max());
            }
            if (!folded) {
                break;
            }
        }
    }
    // The rules run over the graphs the rewrite may edit -- the subject, the graphs its calls and
    // nested values reach, and the specialized copies, which are no longer graphs of `base` and
    // are not in its reach set. A value only held in a static slot is not one of them.
    for (auto *graph : rewriteTargets(session, subject)) {
        if (isRuleSide(*graph)) {
            continue;
        }
        auto &transaction = session.edit(graph);
        camel::runtime::DraftWritings writings(transaction, policy, protection, ordered);
        writings.setStaticCallExpander(makeStaticCallExpander(ctx, session, transaction, writings));
        writings.setMadeGraphHook([&](camel::runtime::GCGraph *made) {
            if (session.program()->graph(made->id()) == nullptr) {
                session.noteMadeGraph(made);
            }
        });
        const size_t from                        = log != nullptr ? log->size() : 0;
        const camel::runtime::RewriteStats stats =
            writings.rewrite(compiled, maxRounds, log, selection);
        if (log != nullptr) {
            for (size_t i = from; i < log->size(); ++i) {
                (*log)[i].graph   = graph->name();
                (*log)[i].graphId = graph->id();
            }
            // The ids the steps name are draft ids; the encoder numbers the committed nodes its
            // own way. Kept before the commit, which encodes the drafts as they are now.
            record->nodeRefsByGraph[graph->id()] = session.committedNodeRefs(graph);
        }
        total.rounds = std::max(total.rounds, stats.rounds);
        total.visited += stats.visited;
        total.applied += stats.applied;
        total.erased += stats.erased;
        total.fixpoint = total.fixpoint && stats.fixpoint;
        addActionReports(actionReports, stats.actionRules);
    }
    // A dropped action-rule application leaves the program as it was: the caller gets the program
    // and a warning naming the rule, not an error value.
    warnActionRules(ctx, actionReports, actionRuleNames(compiled), "rewrite", false);
    // The commit returns the program the caller's function value is made over; the context's entry
    // stays as it is (design principles 10.1). The value names the graph the rules edited: the
    // subject's own version, or the new graph a captured subject was rewritten as.
    return {session.commit(), total, captured, subject->id()};
}

/// `rewrite(p, rules)` and `rewrite(p, rules, strict)`: the program with the rules applied one way,
/// in place, to a fixpoint (rewrite design 3). The third parameter chooses the numeric policy of
/// the pass itself (design principles 8.4, 8.5): `strict` grants no permission, as
/// `std::opt safe_fp=true` does, so only the laws that need none fire.
/// An error value when a rule cannot be a rule, holds both ways, or the result is not a program.
/// Only this module's own rule errors become error values. Anything else leaves by the exception
/// it already is: a limit, a fault or a defect of another part of the compiler reported as a
/// rule that is badly written would name the wrong cause and drop whatever the exception carried.
/// The `with` parameter as an optional function value, the same reading `makeRewriteSelection`
/// uses: the payload of its one-slot nullable form, or null when the caller left it out.
::Function *optionalWithFunction(ArgsView &with, size_t index) {
    if (with.size() <= index) {
        return nullptr;
    }
    slot_t slot = with.slot(index);
    if (asNullable(with.type(index)) != nullptr) {
        if (isNullWord(slot)) {
            return nullptr;
        }
        slot = nullablePayload(slot);
    } else if (with.type(index) == nullptr || with.type(index)->code() == TypeCode::Void) {
        return nullptr;
    }
    return fromSlot<::Function *>(slot);
}

/// One match `rewrite<at: …>` will apply: the root it stands at, the rule it belongs to and the
/// graph it was read from. The graph is checked against the function being rewritten before any
/// match is applied, so a set from another function is refused rather than silently empty.
struct AtPick {
    std::string rule;
    camel::runtime::gc_node_ref_t root = camel::runtime::kInvalidNodeRef;
    camel::runtime::GraphId graph      = camel::runtime::kInvalidGraphId;
};

/// The `at:` parameter of a rewrite: absent when no set was given, empty when `at: []`.
std::optional<std::vector<AtPick>> atPicksOf(
    ArgsView &with, size_t index, const camel::runtime::Program *base,
    camel::runtime::GraphId subjectGraph, const std::vector<camel::runtime::Rule> &compiled,
    Context &ctx) {
    if (with.size() <= index) {
        return std::nullopt;
    }
    Type *written = with.type(index);
    if (written == nullptr || written->code() == TypeCode::Void) {
        return std::nullopt;
    }
    slot_t slot     = with.slot(index);
    Type *valueType = written;
    if (asNullable(written) != nullptr) {
        if (isNullWord(slot)) {
            return std::nullopt;
        }
        slot      = nullablePayload(slot);
        valueType = asNullable(written)->payloadType();
    }
    if (valueType == nullptr || valueType->code() != TypeCode::Array) {
        return std::nullopt;
    }
    const auto *arrayType = static_cast<const ArrayType *>(valueType);
    Type *matchType       = arrayType->elemType();
    Array *array          = fromSlot<Array *>(slot);
    if (array == nullptr) {
        return std::vector<AtPick>{};
    }
    std::vector<AtPick> picks;
    // The rewritten function is its own graph and every graph its calls reach; a match read from a
    // view of that function may name any of them, and no other graph.
    std::vector<camel::runtime::GCGraph *> reached;
    if (base != nullptr) {
        if (auto *subject = base->graph(subjectGraph); subject != nullptr) {
            reached = camel::runtime::collectReachableGraphs(*base, subject);
        }
    }
    for (size_t i = 0; i < array->size(); ++i) {
        Object *value        = array->get<Object *>(i);
        const Struct *record = nullptr;
        std::string ruleName;
        const auto *enumType = camel::core::type::asEnumType(matchType);
        if (enumType != nullptr) {
            auto *variant = dynamic_cast<Variant *>(value);
            if (variant == nullptr || variant->tag() >= enumType->variantCount()) {
                throw camel::runtime::RuleCompileError(
                    "rewrite: `at:` holds a match of a rule set it does not belong to.");
            }
            ruleName = enumType->variant(variant->tag()).name;
            record   = dynamic_cast<const Struct *>(fromSlot<Object *>(variant->get(0)));
        } else {
            record = dynamic_cast<const Struct *>(value);
            if (!compiled.empty()) {
                ruleName = compiled.front().name;
            }
        }
        if (record == nullptr || record->size() < 4) {
            throw camel::runtime::RuleCompileError(
                "rewrite: `at:` holds a value that is not a match record.");
        }
        const size_t count = record->size();
        Handle *root       = record->get<Handle *>(count - 4);
        Handle *graph      = record->get<Handle *>(count - 3);
        if (root == nullptr || graph == nullptr) {
            throw camel::runtime::RuleCompileError(
                "rewrite: `at:` holds a match that no longer names its graph.");
        }
        const auto *owner = ownerOf(ctx, graph);
        bool inFunction   = owner == base && graph->graph() == subjectGraph;
        if (!inFunction) {
            for (const camel::runtime::GCGraph *candidate : reached) {
                if (candidate->id() == graph->graph()) {
                    inFunction = true;
                    break;
                }
            }
        }
        if (!inFunction) {
            throw camel::runtime::RuleCompileError(
                "rewrite: the matches of `at:` belong to another function; take them from a view "
                "of the function being rewritten.");
        }
        picks.push_back(AtPick{std::move(ruleName), root->index(), graph->graph()});
    }
    return picks;
}

/// `matches<r>(d)`: every match of the rules in the draft `d`, each as the `Match<r>` record the
/// compiler gave the call. The matcher is the engine's own; nothing is applied and nothing of the
/// draft changes.
slot_t matchesKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    auto *handle = norm.get<Handle *>(0);
    if (handle == nullptr || handle->closure() == nullptr) {
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::InvalidArgument,
            "<rewrite::matches>",
            "the graph is not a graph of a view or edit block");
    }
    const auto *base = ownerOf(ctx, handle);
    auto *graph      = base->graph(handle->graph());
    if (graph == nullptr) {
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::InvalidArgument,
            "<rewrite::matches>",
            "the graph does not exist");
    }
    Type *resultType = norm.resultType();
    if (resultType == nullptr || resultType->code() != TypeCode::Array) {
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::InvalidArgument,
            "<rewrite::matches>",
            "the result is not a list of matches");
    }
    const auto *arrayType                             = static_cast<const ArrayType *>(resultType);
    Type *matchType                                   = arrayType->elemType();
    const std::vector<camel::runtime::Rule> &compiled = engineRules(ctx, base, with, 0);
    // The rewrite visits every graph the function reaches, and so does the match: a view block
    // names the function's own graph, and the matches in a graph it calls are matches of the same
    // function. A view block's graph is published, so each graph is read through a transaction that
    // owns nothing and the match keeps handles of that published graph; an edit block names a draft
    // and a match is read in the draft of its graph.
    std::vector<Handle *> graphHandles;
    if (handle->transaction() != nullptr) {
        graphHandles = camel::graphmod::draftGraphHandles(handle, "<rewrite::matches>");
    } else {
        std::vector<camel::runtime::GCGraph *> reached =
            camel::runtime::collectReachableGraphs(*base, graph);
        std::sort(
            reached.begin(),
            reached.end(),
            [](camel::runtime::GCGraph *a, camel::runtime::GCGraph *b) {
                return a->id() < b->id();
            });
        for (camel::runtime::GCGraph *reachedGraph : reached) {
            graphHandles.push_back(
                Handle::create(
                    HandleKind::Graph,
                    handle->function(),
                    base,
                    reachedGraph->id(),
                    0,
                    nullptr,
                    mm::autoSpace()));
        }
    }
    std::vector<MetricMatchArg> records;
    for (Handle *graphHandle : graphHandles) {
        std::unique_ptr<camel::runtime::GraphTransaction> decoded;
        camel::runtime::GraphTransaction *transaction = graphHandle->mutableTransaction();
        if (transaction == nullptr) {
            decoded =
                camel::runtime::GraphTransaction::decode(*base, base->graph(graphHandle->graph()));
            transaction = decoded.get();
        }
        camel::runtime::DraftWritings writings(*transaction);
        camel::runtime::RewriteSelection selection;
        selection.collectOnly = true;
        selection.onMatch     = [&](const camel::runtime::Rule &rule,
                                    camel::runtime::gc_node_ref_t root,
                                    const camel::runtime::Match &match) {
            records.push_back(
                matchValueOf(base, rule, match, root, matchType, root, graphHandle, 0));
        };
        writings.rewrite(compiled, 1, nullptr, selection);
    }
    Array *array = Array::create(mm::autoSpace(), arrayType, records.size());
    for (size_t i = 0; i < records.size(); ++i) {
        array->setSlot(i, records[i].value.slot(), arrayType);
    }
    return toSlot(array);
}

/// `apply<r>(n)`: one application at `n`, in the draft of the edit block that holds it. The
/// engine's own rewrite does the matching, the condition, the savepoint and the rollback; this
/// narrows it to the one root and one application and reports whether it landed.
slot_t applyKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    const auto *node = norm.get<Handle *>(0);
    if (node == nullptr || node->transaction() == nullptr) {
        camel::core::error::throwRuntimeFault(
            camel::core::error::RuntimeDiag::InvalidArgument,
            "<rewrite::apply>",
            "the node is not in the draft of an edit block");
    }
    auto &transaction = *node->mutableTransaction();
    camel::runtime::RuntimeGraphDraftSession &session =
        camel::graphmod::draftSessionOf(node, "<rewrite::apply>");
    const std::vector<camel::runtime::Rule> &compiled =
        engineRules(ctx, session.program(), with, 0);
    camel::runtime::DraftWritings writings(transaction);
    writings.setStaticCallExpander(makeStaticCallExpander(ctx, session, transaction, writings));
    writings.setMadeGraphHook([&](camel::runtime::GCGraph *made) {
        if (session.program()->graph(made->id()) == nullptr) {
            session.noteMadeGraph(made);
        }
    });
    camel::runtime::RewriteSelection selection;
    const camel::runtime::gc_node_ref_t root = node->index();
    selection.pickRoot = [root](const camel::runtime::Rule &, camel::runtime::gc_node_ref_t at) {
        return at == root;
    };
    selection.singleApplication = true;
    if (::Function *by = optionalWithFunction(with, 1); by != nullptr) {
        Type *byType     = by->graph() != nullptr ? by->graph()->funcType() : nullptr;
        selection.byCost = makeByCost(ctx, by, byType);
    }
    return toSlot<Bool>(writings.rewrite(compiled, 1, nullptr, selection).applied > 0);
}

slot_t rewriteKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    const TupleType *resultType = TupleType::fallible(norm.type(0));
    const auto *base            = ownerOf(ctx, subjectOf(norm));
    camel::runtime::ProgramHold baseHold(ctx, base);
    const bool strict           = with.size() > 1 && with.get<Bool>(1);
    try {
        const std::vector<camel::runtime::Rule> &compiled = engineRules(ctx, base, with, 0);
        const auto *subjectGraph                          = subjectOf(norm)->graph();
        const auto picks                                  = atPicksOf(
            with,
            10,
            base,
            subjectGraph != nullptr ? subjectGraph->id() : camel::runtime::kInvalidGraphId,
            compiled,
            ctx);
        if (picks.has_value() && picks->empty()) {
            return makeOkAt(std::source_location::current(), toSlot(subjectOf(norm)), resultType);
        }
        camel::runtime::RewriteSelection selection = makeRewriteSelection(ctx, with, base, 5, 9);
        if (picks.has_value()) {
            selection.pickRoot =
                [picks,
                 &compiled](const camel::runtime::Rule &rule, camel::runtime::gc_node_ref_t root) {
                    for (const AtPick &pick : *picks) {
                        if (pick.root != root || pick.rule != rule.name) {
                            continue;
                        }
                        return true;
                    }
                    return false;
                };
        }
        const Application application = applyRewrite(
            ctx,
            base,
            subjectOf(norm),
            compiled,
            strict ? camel::core::sem::NumericPolicy::strict()
                   : camel::core::sem::NumericPolicy::relaxed(),
            16,
            nullptr,
            {with.get<Bool>(2), with.get<Bool>(3)},
            with.get<Bool>(4),
            std::move(selection));
        // The function value made for the answer is rooted while the box is made: that allocation
        // can collect. The box holds a reference of its own for the value, so the reference the
        // value was made with comes back once the box holds it: the answer is the box.
        ::Function *produced = application.captured
                                   ? functionOverBound(application.program, application.graph)
                                   : functionOver(norm, 0, application.program);
        mm::RootHandle producedRoot(
            mm::autoSpace(),
            produced,
            norm.type(0),
            "rewrite.rewrite.result");
        const slot_t answer = makeOkAt(
            std::source_location::current(),
            toSlot(producedRoot.getAs<::Function>()),
            resultType);
        producedRoot.getAs<::Function>()->releaseCount();
        return answer;
    } catch (const camel::runtime::RuleCompileError &e) {
        return makeErrorAt(
            std::source_location::current(),
            "RuleInvalid",
            e.what(),
            "<rewrite::rewrite>");
    } catch (const std::invalid_argument &e) {
        return makeErrorAt(
            std::source_location::current(),
            "RuleTwoWay",
            e.what(),
            "<rewrite::rewrite>");
    } catch (const mm::MemoryExhausted &) {
        throw;
    }
}

/// `run<rules, rounds: 16, strict: false, explain: false>(p)`: one application of the rules, with
/// what it cost. The configuration is the declaration's `with` parameters, which is why the
/// kernel reads them from `with` and the program from `norm`. It answers the
/// `Run<Program>` that `stdlib/rewrite.cml` declares: a struct with the program, the rewrites
/// applied, the rounds, the nodes visited, the nodes erased, whether the last round reached a
/// fixpoint, the wall time in seconds, and the proof when the attribution was recorded. The fields
/// are built in the declaration's order, which is the only place their names and positions are
/// decided together with `Run`.
///
/// `explain` opens the attribution record (rewrite design 8.7); a run the debugger starts opens it
/// too, because the debugger is asking about it. Only when either asks is a record kept and a
/// `Proof` made and put in the struct; otherwise the field is null and no step was recorded, so a
/// plain run pays nothing for a reader that never comes.
/// Only this module's own rule errors become error values (see `rewriteKernel`).
slot_t runKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    const auto *base = ownerOf(ctx, subjectOf(norm));
    camel::runtime::ProgramHold baseHold(ctx, base);
    const int64_t rounds = with.size() > 1 ? with.get<Int64>(1) : 16;
    const bool strict    = with.size() > 2 && with.get<Bool>(2);
    const bool explain =
        (with.size() > 3 && with.get<Bool>(3)) || camel::execute::executionObserver() != nullptr;
    TupleType *proofType = TupleType::nullable(ProofType::get());
    StructTypeFactory factory;
    factory.add("result", norm.type(0));
    factory.add("rewrites", Type::Int());
    factory.add("rounds", Type::Int());
    factory.add("visited", Type::Int());
    factory.add("erased", Type::Int());
    factory.add("fixpoint", Type::Bool());
    factory.add("seconds", Type::Float64());
    factory.add("proof", proofType);
    StructType *runType         = factory.build();
    const TupleType *resultType = TupleType::fallible(runType);
    try {
        const auto start                                  = std::chrono::steady_clock::now();
        const std::vector<camel::runtime::Rule> &compiled = engineRules(ctx, base, with, 0);
        RewriteRecord record;
        record.strict                 = strict;
        record.ordered                = with.get<Bool>(6);
        record.protection             = {with.get<Bool>(4), with.get<Bool>(5)};
        record.input                  = base;
        const Application application = applyRewrite(
            ctx,
            base,
            subjectOf(norm),
            compiled,
            strict ? camel::core::sem::NumericPolicy::strict()
                   : camel::core::sem::NumericPolicy::relaxed(),
            rounds < 0 ? 0 : static_cast<size_t>(rounds),
            explain ? &record : nullptr,
            record.protection,
            record.ordered,
            makeRewriteSelection(ctx, with, base, 1000, 7));
        const double seconds =
            std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        // The function the run produced is rooted while the struct is made: that allocation can
        // collect.
        ::Function *produced = application.captured
                                   ? functionOverBound(application.program, application.graph)
                                   : functionOver(norm, 0, application.program);
        mm::RootHandle producedRoot(mm::autoSpace(), produced, norm.type(0), "rewrite.run.result");
        // The struct is rooted while the fallible box is made: that allocation can collect.
        Struct *run = Struct::create(8, mm::autoSpace());
        // The type describes the fields' layout and is what releases their references; it stands
        // on the value before a field holding a reference is written, so the write retains it.
        run->setType(runType);
        run->set(0, toSlot(producedRoot.getAs<::Function>()));
        // The run holds the produced program now; the reference the function was made with comes
        // back once that hold exists, as the answer box takes over the run's own reference below.
        producedRoot.getAs<::Function>()->releaseCount();
        run->set(1, toSlot<Int64>(static_cast<int64_t>(application.stats.applied)));
        run->set(2, toSlot<Int64>(static_cast<int64_t>(application.stats.rounds)));
        run->set(3, toSlot<Int64>(static_cast<int64_t>(application.stats.visited)));
        run->set(4, toSlot<Int64>(static_cast<int64_t>(application.stats.erased)));
        run->set(5, toSlot<Bool>(application.stats.fixpoint));
        run->set(6, toSlot<Float64>(seconds));
        run->set(7, NullSlot);
        mm::RootHandle root(mm::autoSpace(), run, runType, "rewrite.run");
        if (explain) {
            // The proof allocation can collect; the run is rooted, and the program it produced is
            // already in its first slot, so both survive while the proof is made.
            ProofObject *proof = ProofObject::create(record, application.stats, mm::autoSpace());
            mm::RootHandle proofRoot(mm::autoSpace(), proof, ProofType::get(), "rewrite.proof");
            const slot_t proofSome =
                makeSomeAt(std::source_location::current(), toSlot(proof), proofType);
            run->set(7, proofSome);
            // The run and the nullable tuple take over the references the proof and the tuple
            // were made with; the makers give their own back now those holds exist.
            proofRoot.getAs<ProofObject>()->releaseCount();
            fromSlot<rtdata::Object *>(proofSome)->releaseCount();
        }
        const slot_t answer =
            makeOkAt(std::source_location::current(), toSlot(root.getAs<Struct>()), resultType);
        // The box holds the run now; the reference the run was made with has done its work.
        root.getAs<Struct>()->releaseCount();
        return answer;
    } catch (const camel::runtime::RuleCompileError &e) {
        return makeErrorAt(
            std::source_location::current(),
            "RuleInvalid",
            e.what(),
            "<rewrite::run>");
    } catch (const std::invalid_argument &e) {
        return makeErrorAt(
            std::source_location::current(),
            "RuleTwoWay",
            e.what(),
            "<rewrite::run>");
    } catch (const mm::MemoryExhausted &) {
        throw;
    }
}

namespace {
/// The draft node id a handle names: the inverse of the map the run recorded for a node of the
/// program it produced, and the node's own id for a node of the program it started from (a
/// decoded draft numbers its nodes exactly as the program it was decoded from, draft.cpp). Null
/// for a handle of another program, or of a value no step of the run named.
std::optional<camel::runtime::gc_node_ref_t> draftNodeOf(
    const RewriteRecord &record, const camel::runtime::Program *input,
    const camel::runtime::Program *result, const camel::graphmod::Handle *handle, Context &ctx) {
    const auto found = record.nodeRefsByGraph.find(handle->graph());
    if (found == record.nodeRefsByGraph.end()) {
        return std::nullopt;
    }
    // A handle of a function value reads a closure built for it; the run records the function's
    // own program, so the identity compared here is that program (the closure's owner), not the
    // per-query satellite.
    const auto *owner = ownerOf(ctx, handle);
    if (owner == result) {
        for (size_t draft = 0; draft < found->second.size(); ++draft) {
            if (found->second[draft] == handle->index()) {
                return static_cast<camel::runtime::gc_node_ref_t>(draft);
            }
        }
        return std::nullopt;
    }
    if (owner == input && handle->index() < found->second.size()) {
        return static_cast<camel::runtime::gc_node_ref_t>(handle->index());
    }
    return std::nullopt;
}
} // namespace

/// The shortest chain of rewrites of `record` that connects `a` and `b`, over the steps as
/// undirected edges: a rewrite is an equality, so a chain may read a step backwards (a value that
/// was replaced is a writing of the value that replaced it, not just the other way round). When
/// two chains are equally short, both are returned, in schedule order — the order of the step with
/// the smallest index each chain uses, then the next, so the answer does not depend on how the
/// graph happens to be stored.
///
/// The answer refuses to guess: a value the run never rewrote has no chain to anything but itself,
/// and the proof prints why, rather than an empty chain. A chain may pass through a value that was
/// rewritten away later; that value is named by the text the step recorded, and the step that
/// reads it backwards is marked in the print.
ProofObject::Chain findChain(
    const RewriteRecord &record, const camel::runtime::Program *input,
    const camel::runtime::Program *result, const camel::graphmod::Handle *a,
    const camel::graphmod::Handle *b, Context &ctx) {
    using namespace camel::runtime;
    ProofObject::Chain chain;
    chain.from = std::format("%{}", a->index());
    chain.to   = std::format("%{}", b->index());
    if (a->graph() != b->graph()) {
        chain.none = std::format(
            "the two values are in different graphs (%{} in graph {} and %{} in graph {}): no "
            "rewrite connects them",
            a->index(),
            camel::runtime::toText(a->graph()),
            b->index(),
            camel::runtime::toText(b->graph()));
        return chain;
    }
    const auto startDraft = draftNodeOf(record, input, result, a, ctx);
    const auto goalDraft  = draftNodeOf(record, input, result, b, ctx);
    if (!startDraft || !goalDraft) {
        chain.none = std::format(
            "the run made no rewrite at {}: it is not a value any step of the run matched or "
            "produced, so no chain starts there",
            startDraft ? chain.to : chain.from);
        return chain;
    }
    if (*startDraft == *goalDraft) {
        chain.same = true;
        return chain;
    }
    struct Edge {
        gc_node_ref_t other;
        size_t step;
        bool reverse;
    };
    std::unordered_map<gc_node_ref_t, std::vector<Edge>> adjacency;
    for (size_t i = 0; i < record.steps.size(); ++i) {
        const RewriteStep &step = record.steps[i];
        if (step.graphId != a->graph() || step.matched.empty()) {
            continue;
        }
        const gc_node_ref_t lhs = step.matched.front();
        const gc_node_ref_t rhs = step.produced;
        if (lhs == kInvalidNodeRef || rhs == kInvalidNodeRef || lhs == rhs) {
            continue;
        }
        adjacency[lhs].push_back({rhs, i, false});
        adjacency[rhs].push_back({lhs, i, true});
    }
    // Breadth first, so the first time the goal is reached is the shortest chain. Every shortest
    // predecessor is kept, which is how the equally short chains are enumerated afterwards.
    std::unordered_map<gc_node_ref_t, size_t> distance;
    std::unordered_map<gc_node_ref_t, std::vector<std::pair<gc_node_ref_t, Edge>>> from;
    std::deque<gc_node_ref_t> queue;
    distance[*startDraft] = 0;
    queue.push_back(*startDraft);
    while (!queue.empty()) {
        const gc_node_ref_t node = queue.front();
        queue.pop_front();
        const auto found = adjacency.find(node);
        if (found == adjacency.end()) {
            continue;
        }
        for (const Edge &edge : found->second) {
            const auto seen = distance.find(edge.other);
            if (seen == distance.end()) {
                distance[edge.other] = distance[node] + 1;
                from[edge.other].push_back({node, edge});
                queue.push_back(edge.other);
            } else if (seen->second == distance[node] + 1) {
                from[edge.other].push_back({node, edge});
            }
        }
    }
    const auto reached = distance.find(*goalDraft);
    if (reached == distance.end()) {
        chain.none = std::format(
            "no chain of rewrites connects {} and {}: the run made no step that turns one into the "
            "other, directly or through a value it rewrote in between",
            chain.from,
            chain.to);
        return chain;
    }
    // At most this many equally short chains are printed; a run that ties more often than this is
    // reported with the first ones rather than with a proof nobody can read.
    constexpr size_t kMaxChains = 16;
    ProofObject::ChainPath reversed;
    std::vector<ProofObject::ChainPath> paths;
    std::function<void(gc_node_ref_t)> walk = [&](gc_node_ref_t node) {
        if (paths.size() >= kMaxChains) {
            return;
        }
        if (node == *startDraft) {
            paths.emplace_back(reversed.rbegin(), reversed.rend());
            return;
        }
        const auto found = from.find(node);
        if (found == from.end()) {
            return;
        }
        for (const auto &[previous, edge] : found->second) {
            if (distance[previous] + 1 != distance[node]) {
                continue;
            }
            reversed.push_back({edge.step, edge.reverse});
            walk(previous);
            reversed.pop_back();
        }
    };
    walk(*goalDraft);
    std::sort(
        paths.begin(),
        paths.end(),
        [](const ProofObject::ChainPath &x, const ProofObject::ChainPath &y) {
            for (size_t i = 0; i < std::min(x.size(), y.size()); ++i) {
                if (x[i].step != y[i].step) {
                    return x[i].step < y[i].step;
                }
            }
            return x.size() < y.size();
        });
    chain.paths = std::move(paths);
    if (!chain.paths.empty()) {
        const ProofObject::ChainPath &first = chain.paths.front();
        chain.from = linkBefore(record.steps[first.front().step], first.front().reverse);
        chain.to   = linkAfter(record.steps[first.back().step], first.back().reverse);
    }
    return chain;
}

/// `explain_all(r)`: the full record of the run `r` (rewrite design 8.7), every step it made in
/// the order it made them. This is the debugging view; `explain` narrows the same record to the
/// chain between two values.
slot_t explainAllKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto *run    = norm.get<Struct *>(0);
    const slot_t field = run->slotAt(7);
    // The run's seventh field is `proof: Proof?`, so its declared type is what says whether the
    // run recorded an attribution; the word alone would answer for a `Proof` holding the zero slot.
    const auto *runType = static_cast<const StructType *>(norm.type(0));
    if (isAbsent(runType->typeAt(7), field)) {
        return makeErrorAt(
            std::source_location::current(),
            "NoAttribution",
            "the run was made without attribution: call run(..., explain: true) to record it",
            "<rewrite::explain_all>");
    }
    const TupleType *resultType = TupleType::fallible(ProofType::get());
    auto *full                  = fromSlot<ProofObject *>(nullablePayload(field));
    ProofObject *copy = ProofObject::create(full->record(), full->stats(), mm::autoSpace());
    mm::RootHandle root(mm::autoSpace(), copy, ProofType::get(), "rewrite.proof");
    return makeOkAt(std::source_location::current(), toSlot(copy), resultType);
}

/// `explain(r, a, b)`: the shortest chain of rewrites of the run `r` that connects the values `a`
/// and `b` (rewrite design 8.7). Only that chain is printed — the full record stays available as
/// `explain_all` — and a pair no chain connects is an error value, never an empty chain.
slot_t explainKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    const auto *run    = norm.get<Struct *>(0);
    const slot_t field = run->slotAt(7);
    // The run's seventh field is `proof: Proof?`, so its declared type is what says whether the
    // run recorded an attribution; the word alone would answer for a `Proof` holding the zero slot.
    const auto *runType = static_cast<const StructType *>(norm.type(0));
    if (isAbsent(runType->typeAt(7), field)) {
        return makeErrorAt(
            std::source_location::current(),
            "NoAttribution",
            "the run was made without attribution: call run(..., explain: true) to record it",
            "<rewrite::explain>");
    }
    const auto *a = with.get<const camel::graphmod::Handle *>(0);
    const auto *b = with.get<const camel::graphmod::Handle *>(1);
    if (a == nullptr || b == nullptr || a->kind() != camel::graphmod::HandleKind::Node ||
        b->kind() != camel::graphmod::HandleKind::Node) {
        return makeErrorAt(
            std::source_location::current(),
            "InvalidArgument",
            "explain reads two nodes of the function the run produced",
            "<rewrite::explain>");
    }
    auto *full                             = fromSlot<ProofObject *>(nullablePayload(field));
    const camel::runtime::Program *program = ownerOf(ctx, fromSlot<::Function *>(run->slotAt(0)));
    const camel::runtime::Program *input   = full->input();
    const auto known                       = [&](const camel::graphmod::Handle *h) {
        const auto *owner = ownerOf(ctx, h);
        return owner == program || (input != nullptr && owner == input);
    };
    if (!known(a) || !known(b)) {
        return makeErrorAt(
            std::source_location::current(),
            "InvalidArgument",
            "a names a node of a program the run neither started from nor produced: there is no "
            "record of it",
            "<rewrite::explain>");
    }
    ProofObject::Chain chain = findChain(full->record(), input, program, a, b, ctx);
    if (!chain.none.empty()) {
        return makeErrorAt(
            std::source_location::current(),
            "NoChain",
            chain.none,
            "<rewrite::explain>");
    }
    ProofObject *proof =
        ProofObject::createChain(full->record(), full->stats(), std::move(chain), mm::autoSpace());
    mm::RootHandle root(mm::autoSpace(), proof, ProofType::get(), "rewrite.proof");
    return makeOkAt(
        std::source_location::current(),
        toSlot(proof),
        TupleType::fallible(ProofType::get()));
}

/// `why_not(r, rule, v)`: why `rule` did not fire at the value `v` of the run `r` (rewrite design
/// 8.7). The answer names the first place the left side fails to match with the value the program
/// has there, or the permission the value lacks, or the condition that is false with the values it
/// matched, or the rule that did fire and made `v`. It matches the way the run did: with the
/// same numeric policy and against the same program.
slot_t whyNotKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    const auto *run    = norm.get<Struct *>(0);
    const slot_t field = run->slotAt(7);
    // The run's seventh field is `proof: Proof?`, so its declared type is what says whether the
    // run recorded an attribution; the word alone would answer for a `Proof` holding the zero slot.
    const auto *runType = static_cast<const StructType *>(norm.type(0));
    if (isAbsent(runType->typeAt(7), field)) {
        return makeErrorAt(
            std::source_location::current(),
            "NoAttribution",
            "the run was made without attribution: call run(..., explain: true) to record it",
            "<rewrite::why_not>");
    }
    const auto *rule  = with.get<RuleObject *>(0);
    const auto *value = with.get<const camel::graphmod::Handle *>(1);
    if (value == nullptr || value->kind() != camel::graphmod::HandleKind::Node) {
        return makeErrorAt(
            std::source_location::current(),
            "InvalidArgument",
            "why_not reads a node of the function the run produced",
            "<rewrite::why_not>");
    }
    if (ownerOf(ctx, value) != ownerOf(ctx, fromSlot<::Function *>(run->slotAt(0)))) {
        return makeErrorAt(
            std::source_location::current(),
            "InvalidArgument",
            "why_not reads a node of the program the run produced; a value the run started from is "
            "followed with explain, which names the value it became",
            "<rewrite::why_not>");
    }
    auto *full                  = fromSlot<ProofObject *>(nullablePayload(field));
    const RewriteRecord &record = full->record();
    // The record is the proof's own copy of the run's log, on the C++ heap: this reference stays
    // good whatever the collector does with the proof itself.
    //
    // Everything else this kernel reads lives on the GC heap, and every call below can collect -- a
    // generic rule's instance is made here and a rule's `when` condition runs here -- so each is
    // read again from where the collector keeps it, which is rule 2 of
    // The rule is the address most exposed to this: under
    // `--gc-check poison` the collector writes its poison word where the rule had been, and
    // `rule->name()` in the answer at the end of this function would read that word -- SIGSEGV with
    // `nameId` 0xf3900000. The rule is rooted for the length of the kernel and read from the
    // handle at every use; the program and its graphs are read from the frame again wherever a
    // collecting call stands between the read and the use; and the value's graph and index are
    // read once, as numbers.
    mm::RootHandle ruleRoot(
        mm::autoSpace(),
        const_cast<RuleObject *>(rule),
        RuleType::get(),
        "rewrite.whyNotRule");
    const auto ruleNow    = [&ruleRoot]() { return ruleRoot.getAs<RuleObject>(); };
    const auto runNow     = [&norm]() { return norm.get<Struct *>(0); };
    const auto programNow = [&runNow, &ctx]() {
        return ownerOf(ctx, fromSlot<::Function *>(runNow()->slotAt(0)));
    };
    const camel::runtime::GraphId graphId = value->graph();
    const uint32_t valueIndex             = value->index();
    const auto draftNode                  = draftNodeOf(record, nullptr, programNow(), value, ctx);
    const TupleType *resultType           = TupleType::fallible(Type::String());
    const auto answer                     = [&](std::string text) -> slot_t {
        String *out = String::from(std::move(text), mm::autoSpace());
        mm::RootHandle root(mm::autoSpace(), out, Type::String(), "rewrite.why_not");
        return makeOkAt(std::source_location::current(), toSlot(out), resultType);
    };
    if (!draftNode) {
        return answer(
            std::format(
                "the run made no rewrite at %{}: the value is not one any step matched or produced",
                valueIndex));
    }
    // A value the run produced has a step behind it: the question "why not" is answered by saying
    // which rewrite did happen, and by which rule.
    // `answer` allocates, so the iteration below reads the step it answers about and returns: the
    // record's iterators are not read after that allocation (the record itself does not move).
    for (const camel::runtime::RewriteStep &step : record.steps) {
        if (step.graphId == graphId && step.produced == *draftNode) {
            const std::string before =
                step.matchedText.empty() ? std::string("%?") : step.matchedText.front();
            if (step.rule == ruleNow()->name()) {
                return answer(
                    std::format(
                        "the rule fired here in round {} of graph {}: {} was made from {}",
                        step.round,
                        step.graph,
                        step.producedText,
                        before));
            }
            if (step.rule.starts_with(std::string(ruleNow()->name()) + "<")) {
                // The step came from an instance of this generic rule: the answer names it, since
                // which types an instance was made for is the one thing a generic rule's report
                // has to say.
                return answer(
                    std::format(
                        "the rule fired here in round {} of graph {} as `{}`: {} was made from {}",
                        step.round,
                        step.graph,
                        step.rule,
                        step.producedText,
                        before));
            }
            return answer(
                std::format(
                    "another rule fired here in round {} of graph {}: {} was made from {} by `{}`",
                    step.round,
                    step.graph,
                    step.producedText,
                    before,
                    step.rule));
        }
    }
    if (programNow() == nullptr || programNow()->graph(graphId) == nullptr) {
        return answer(
            std::format(
                "the graph {} the value belongs to is not in the program the run produced",
                camel::runtime::toText(graphId)));
    }
    try {
        if (ruleNow()->ruleId() != 0) {
            // A generic rule has no sides of its own: what the value's type has is an instance,
            // and the question is about it. Which types the rule was instantiated at, and what came
            // of each, is what a reader of a generic rule needs to know.
            const auto *graph = programNow()->graph(graphId);
            const Type *type  = graph != nullptr ? graph->node(valueIndex)->dataType() : nullptr;
            if (type == nullptr) {
                return answer(
                    std::format(
                        "`{}` is a generic rule, and the type of this value is not known here",
                        ruleNow()->name()));
            }
            const uint64_t ruleId = ruleNow()->ruleId();
            // What the messages below say about the type is read before the instance is made:
            // making it runs the compiler, which can collect, and `type` is an address on the GC
            // heap.
            const std::string typeText = type->toString();
            GenericRuleEntry *entry    = camel::runtime::genericRuleEntry(ctx, ruleId);
            // The rule's own number of type parameters: a rule that declares none is asked at the
            // empty tuple, and the values it was bound to are the rest of its key.
            const size_t arity = entry != nullptr ? entry->typeParams.size() : 0;
            // The engine solves a generic rule's type tuples from the node it is matching: the
            // value's own type, its operands, and the callee of a call. The same solver is asked
            // here, on the draft node, so the tuples and the order they are tried in are the
            // engine's; a tuple the solver does not offer is not materialized by the run either.
            // `check` keeps its own full product of the registered types: there the question is
            // what the law says over every type, not what one node's types make.
            camel::runtime::RuntimeGraphDraftSession session(ctx.shared_from_this(), programNow());
            session.setKeepValueHeldFunctions(true);
            // A condition is Camel code, and so is a safepoint (see saturate): the draft this
            // session opens must keep its static values relocatable until the commit reads it, and
            // ruleNodeTypeTuples asks the condition while it is open.
            camel::runtime::RuntimeGraphDraftSession::RootScope draftRoots(session);
            auto &transaction =
                session.edit(const_cast<camel::runtime::GCGraph *>(programNow()->graph(graphId)));
            camel::runtime::DraftWritings writings(
                transaction,
                record.strict ? camel::core::sem::NumericPolicy::strict()
                              : camel::core::sem::NumericPolicy::relaxed(),
                record.protection,
                record.ordered);
            writings.setStaticCallExpander(
                makeStaticCallExpander(ctx, session, transaction, writings));
            camel::runtime::GenericRuleHead siteHead;
            const bool siteHeadKnown = camel::runtime::ruleHead(ctx, ruleId, siteHead);
            // The operand sites a pack spread reads are asked for only when the declaration
            // writes one, as deep as its operand path, exactly as the engine does.
            const int packSiteDepth =
                siteHeadKnown && (siteHead.packSite.arity != 0 || !siteHead.packSite.path.empty())
                    ? static_cast<int>(siteHead.packSite.path.size())
                    : -1;
            const camel::runtime::RuleNodeTypes nodeTypes =
                writings.nodeTypes(*draftNode, packSiteDepth);
            std::vector<std::vector<Type *>> candidates;
            std::string unsupported;
            if (!camel::runtime::ruleNodeTypeTuples(
                    ctx,
                    ruleId,
                    nodeTypes,
                    candidates,
                    unsupported)) {
                camel::runtime::GenericRuleHead head;
                const bool known = camel::runtime::ruleHead(ctx, ruleId, head);
                throw camel::runtime::RuleCompileError(
                    known ? std::format(
                                "Rule '{}' (head `{}`) cannot be instantiated at the matched "
                                "node: {}",
                                ruleNow()->name(),
                                head.head,
                                unsupported)
                          : std::format(
                                "Rule '{}' cannot be instantiated at the matched node: {}",
                                ruleNow()->name(),
                                unsupported));
            }
            std::string firstTuple;
            std::string firstWhy;
            size_t tried = 0;
            for (const std::vector<Type *> &tuple : candidates) {
                ++tried;
                const size_t index = camel::runtime::genericRuleInstance(
                    ctx,
                    programNow(),
                    ruleId,
                    tuple,
                    ruleNow()->withValues());
                // Making an instance can collect: the rule value, the entry and the types are read
                // from where they live, again.
                entry = camel::runtime::genericRuleEntry(ctx, ruleId);
                const GenericRuleInstance *found =
                    camel::runtime::genericRuleInstanceAt(ctx, programNow(), ruleId, index);
                if (entry == nullptr || found == nullptr) {
                    continue;
                }
                const GenericRuleInstance &instance = *found;
                if (!instance.made) {
                    if (firstWhy.empty()) {
                        // The tuple, not the instance's whole name: the sentence says which type
                        // tuple was tried first, and the values are not what it varies by.
                        firstTuple = instance.typeText;
                        firstWhy   = instance.why;
                    }
                    continue;
                }
                // The first tuple that was made is the instance the question is about: the answer
                // names it and says why it did not fire at this value.
                const std::string instanceText = instanceNameOf(*ruleNow(), instance);
                const std::vector<camel::runtime::Rule> &compiled =
                    instanceRules(ctx, programNow(), ruleId, *ruleNow(), index);
                if (compiled.empty()) {
                    return answer(std::format("`{}` compiles to no rule", instanceText));
                }
                camel::runtime::Rule probe = compiled.front();
                installBoundSpecialization(ctx, programNow(), *ruleNow(), *entry, tuple, probe);
                const camel::runtime::RuleMiss miss = writings.whyNot(probe, *draftNode);
                return answer(
                    std::format(
                        "`{}` did not fire at {}: {}",
                        instanceText,
                        writings.textOf(*draftNode),
                        miss.detail));
            }
            if (firstWhy.empty()) {
                return answer(
                    std::format(
                        "`{}` is a generic rule, and no instance of it could be made for '{}'",
                        ruleNow()->name(),
                        typeText));
            }
            if (arity <= 1) {
                // One type parameter: the tuple the value's type makes is the tuple, and the reason
                // is the whole answer.
                return answer(
                    std::format(
                        "`{}` is a generic rule, and no instance of it could be made for '{}': {}",
                        ruleNow()->name(),
                        typeText,
                        firstWhy));
            }
            // Two or more: the tuples come from this node's own types, so which one was tried
            // first is what the reader has to be told to judge the reason.
            return answer(
                std::format(
                    "`{}` is a generic rule, and no instance of it could be made for '{}': "
                    "`{}<{}>` is the first of the {} type tuple(s) the node's types supply, and it "
                    "did not come about: {}",
                    ruleNow()->name(),
                    typeText,
                    ruleNow()->name(),
                    firstTuple,
                    tried,
                    firstWhy));
        }
        std::shared_ptr<WhenCall> call;
        if (ruleNow()->when() != nullptr) {
            call       = std::make_shared<WhenCall>();
            call->rule = std::make_shared<HeldRule>(
                const_cast<RuleObject *>(ruleNow()),
                "rewrite.whyNotRule");
            call->pool = std::make_shared<WhenPool>(ctx);
        }
        const camel::runtime::RuleSource source =
            sourceOf(*ruleNow(), 1, call, ownerOf(ctx, ruleNow()->lhs()));
        std::vector<camel::runtime::Rule> compiled = camel::runtime::compileRule(ctx, source);
        if (compiled.empty()) {
            return answer(std::format("`{}` compiles to no rule", ruleNow()->name()));
        }
        camel::runtime::RuntimeGraphDraftSession session(ctx.shared_from_this(), programNow());
        session.setKeepValueHeldFunctions(true);
        // A condition is Camel code, and so is a safepoint (see saturate): the draft this
        // session opens must keep its static values relocatable until the commit reads it, and
        // whyNot asks the condition while it is open.
        camel::runtime::RuntimeGraphDraftSession::RootScope draftRoots(session);
        auto &transaction =
            session.edit(const_cast<camel::runtime::GCGraph *>(programNow()->graph(graphId)));
        camel::runtime::DraftWritings writings(
            transaction,
            record.strict ? camel::core::sem::NumericPolicy::strict()
                          : camel::core::sem::NumericPolicy::relaxed(),
            record.protection,
            record.ordered);
        writings.setStaticCallExpander(makeStaticCallExpander(ctx, session, transaction, writings));
        const camel::runtime::RuleMiss miss = writings.whyNot(compiled.front(), *draftNode);
        return answer(
            std::format(
                "`{}` did not fire at {}: {}",
                ruleNow()->name(),
                writings.textOf(*draftNode),
                miss.detail));
    } catch (const camel::runtime::RuleCompileError &e) {
        return makeErrorAt(
            std::source_location::current(),
            "RuleInvalid",
            e.what(),
            "<rewrite::why_not>");
    } catch (const mm::MemoryExhausted &) {
        throw;
    }
}

/// `saturate(p, rules, rounds)` and `saturate(p, rules, rounds, strict)`: the program with the
/// rules applied both ways to the writings of every value, adding writings until nothing new is
/// found or `rounds` rounds were made (rewrite design 3, graph store 3.5). The last parameter is
/// the pass's numeric policy, as for `rewrite`. The result has values with several writings:
/// `extract` (or the pipeline, before a pass that runs or translates it) chooses one.
slot_t saturateKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    const TupleType *resultType = TupleType::fallible(norm.type(0));
    const auto *base            = ownerOf(ctx, subjectOf(norm));
    camel::runtime::ProgramHold baseHold(ctx, base);
    const int64_t rounds        = with.get<Int64>(1);
    const bool strict           = with.size() > 2 && with.get<Bool>(2);
    try {
        const std::vector<camel::runtime::Rule> &compiled = engineRules(ctx, base, with, 0);
        camel::runtime::RuntimeGraphDraftSession session(
            ctx.shared_from_this(),
            base,
            subjectOf(norm)->graph());
        session.setGraphState(camel::runtime::GraphState::Tabled);
        session.setKeepValueHeldFunctions(true);
        // A condition is Camel code, and so is a safepoint: every draft this session has opened
        // must keep its static values relocatable until the commit reads them again, not only the
        // one the engine is saturating now.
        camel::runtime::RuntimeGraphDraftSession::RootScope draftRoots(session);
        camel::runtime::Budget budget;
        budget.rounds = rounds < 0 ? 0 : static_cast<size_t>(rounds);
        std::vector<camel::runtime::ActionRuleReport> actionReports;
        // Saturation and the extraction that follows it range over the same graphs: the ones the
        // function runs (`graph_walk.h#forEachRunTarget`), rather than every graph its module
        // declares. A declaration no node uses has no reader; giving it a writing leaves a table
        // the function's extraction does not reach and a later pass still refuses (`hasWritings`).
        const auto targets = camel::runtime::runGraphs(
            *base,
            subjectOf(norm)->graph(),
            /*currentFunctionVersions=*/false);
        for (auto *graph : targets) {
            if (isRuleSide(*graph)) {
                continue;
            }
            auto &transaction = session.edit(graph);
            camel::runtime::DraftWritings writings(
                transaction,
                strict ? camel::core::sem::NumericPolicy::strict()
                       : camel::core::sem::NumericPolicy::relaxed(),
                {with.get<Bool>(3), with.get<Bool>(4)},
                with.get<Bool>(5));
            writings.setMadeGraphHook([&](camel::runtime::GCGraph *made) {
                if (session.program()->graph(made->id()) == nullptr) {
                    session.noteMadeGraph(made);
                }
            });
            writings.build();
            // What a round applied and whether the budget cut it is the run's own answer, and the
            // driver reports it instead of dropping it: a run that stopped inside a round is not
            // saturated, and a pass that returned its program anyway would hand the caller a state
            // its own documentation says it does not produce (the library stops without an error --
            // the arithmetic is the pass's, so the reading of it is too).
            const camel::runtime::SaturateStats stats = writings.saturate(compiled, budget);
            if (stats.stoppedMidRound) {
                return makeErrorAt(
                    std::source_location::current(),
                    "SaturateBudget",
                    std::format(
                        "saturation stopped inside round {} after applying {} writing(s): the "
                        "program "
                        "is not a fixpoint, so the pass returns no program",
                        stats.rounds,
                        stats.appliedThisRound),
                    "<rewrite::saturate>");
            }
            addActionReports(actionReports, stats.actionRules);
            writings.save();
        }
        // A saturation's action rule is expected to add a writing: one that never succeeded in this
        // saturation is usually a mistake, and is reported along with the dropped applications.
        warnActionRules(ctx, actionReports, actionRuleNames(compiled), "saturate", true);
        // As `rewrite`: the commit returns the program the result is made over; the context's entry
        // is left alone.
        const camel::runtime::Program *committed = session.commit();
        return makeOkAt(
            std::source_location::current(),
            toSlot(functionOver(norm, 0, committed)),
            resultType);
    } catch (const camel::runtime::RuleCompileError &e) {
        return makeErrorAt(
            std::source_location::current(),
            "RuleInvalid",
            e.what(),
            "<rewrite::saturate>");
    } catch (const mm::MemoryExhausted &) {
        throw;
    }
}

/// A price written in Camel, `(n: Node) => float`: what one run of the node costs, without the
/// costs of the values it reads (the engine accounts for those, counting every selected node
/// once). A node that is no operator (a constant, a port, a branch) costs 1.0, as it did when the
/// model summed; the price function is asked only about operator nodes. The node is handed over
/// as a `Node` of the transaction's graph rather than as its operator, so the function reads the
/// operator, the shapes of the operands and the operator's own record -- the facts a target
/// judges dear by -- and not a name. The function is Camel code, so it runs at a safepoint: it is
/// rooted, and read again from the root at every call.
class CamelCostModel final : public camel::runtime::CostModel {
  public:
    CamelCostModel(Context &ctx, ::Function *cost, Type *costType)
        : vm_(std::make_shared<NodeVMRunner>(ctx.shared_from_this())),
          cost_(mm::autoSpace(), cost, costType, "rewrite.cost") {}

    double nodeCost(const camel::runtime::CostContext &context, camel::runtime::gc_node_ref_t node)
        const override {
        const auto *header = context.transaction.graph().header(node);
        if (header == nullptr || header->kind != camel::runtime::GCNodeKind::Oper) {
            return 1.0;
        }
        const auto bytes = context.transaction.graph().payloadOf(node);
        if (bytes.size() < sizeof(camel::runtime::GCOperBody)) {
            return 1.0;
        }
        // The node handle is rooted while the call runs: the cost function may allocate and
        // collect.
        auto *subjectHandle = camel::graphmod::Handle::createInTransaction(
            context.transaction,
            node,
            nullptr,
            mm::autoSpace());
        camel::graphmod::HandleRef subject(subjectHandle);
        mm::RootHandle subjectRoot(
            mm::autoSpace(),
            subjectHandle,
            camel::graphmod::HandleType::get(camel::graphmod::HandleKind::Node),
            "rewrite.cost.node",
            &subject);
        const slot_t args[1] = {toSlot(subject.get())};
        // The handle is borrowed by the callee; `subject` keeps this caller's reference while the
        // call runs (the root writes the handle's new place into it) and gives it back when it
        // leaves scope. The answer is the caller's own result and is a scalar `float`, which
        // carries no reference.
        const auto answer  = vm_->callFunction(cost_.getAs<::Function>(), args);
        const double price = fromSlot<Float64>(answer.slot());
        if (!(price > 0.0)) {
            throw std::logic_error("A cost function gives every node a positive price.");
        }
        return price;
    }

  private:
    std::shared_ptr<NodeVMRunner> vm_;
    mutable mm::RootHandle cost_;
};

/// The local `by:` cost of one candidate (2.12): the shared-cost measure applied to the writing
/// the candidate built and the values it reads, with the candidate's root treated as the value
/// being written (so a right side that reads it does not charge itself). Every node reachable
/// from the candidate's result counts once; existing values outside the candidate keep their own
/// writings' cost, and the shared ones are counted once by each candidate, as extraction's total
/// counts them.
static std::function<double(const camel::runtime::RewriteCandidate &)>
makeByCost(Context &ctx, ::Function *cost, Type *costType) {
    auto model = std::make_shared<CamelCostModel>(ctx, cost, costType);
    return [model, &ctx](const camel::runtime::RewriteCandidate &candidate) {
        auto &writings    = candidate.match.writings;
        auto &transaction = writings.transaction();
        const auto &graph = transaction.graph();
        const camel::runtime::CostContext costContext{transaction, &ctx};
        const gc_node_ref_t root = candidate.match.root;
        std::unordered_set<gc_node_ref_t> visited;
        std::vector<gc_node_ref_t> stack;
        const auto visit = [&](gc_node_ref_t node) {
            if (node != camel::runtime::kInvalidNodeRef && node != root && graph.alive(node) &&
                visited.insert(node).second) {
                stack.push_back(node);
            }
        };
        visit(candidate.result);
        double total = 0.0;
        while (!stack.empty()) {
            const gc_node_ref_t node = stack.back();
            stack.pop_back();
            total += model->nodeCost(costContext, node);
            for (gc_node_ref_t input : graph.normInputsOf(node)) {
                visit(input);
            }
            for (gc_node_ref_t input : graph.withInputsOf(node)) {
                visit(input);
            }
            for (gc_node_ref_t wait :
                 graph.view().predecessors(node, camel::graph::EdgeKind::Sync)) {
                visit(wait);
            }
        }
        return total;
    };
}

/// `f->extract<cost>`: one writing for every value, chosen by the cost function `cost`.
slot_t extractKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    const TupleType *resultType = TupleType::fallible(norm.type(0));
    const auto *base            = ownerOf(ctx, subjectOf(norm));
    camel::runtime::ProgramHold baseHold(ctx, base);
    CamelCostModel model(ctx, with.get<::Function *>(0), with.type(0));
    const camel::runtime::Program *extracted = camel::runtime::extractWritings(
        ctx.shared_from_this(),
        base,
        model,
        subjectOf(norm)->graph());
    return makeOkAt(
        std::source_location::current(),
        toSlot(functionOver(norm, 0, extracted)),
        resultType);
}

/// `rewrite::extract cost=<module>::<function>`: the same choice as a **pass** of the pipeline, the
/// only extraction there is (extraction names its cost, and nothing extracts on its
/// own). The cost is a function value the pipeline names -- `rules::nodes` prices every node one --
/// so the pass hands the function to `CamelCostModel` and the kernel's `extractWritings` does the
/// rest. The pass lives in this module and not in the kernel because a cost function is called
/// with a node of the `graph` module's `Node` type, which the kernel does not link.
///
/// It accepts the state with several writings, which is the state it is for: a driver that refused
/// it would leave the pipeline no way to extract at all.
class ExtractPass final : public RuntimeGraphRewritePass {
  public:
    ExtractPass(const camel::core::context::context_ptr_t &ctx, const PassFunction &cost)
        : RuntimeGraphRewritePass(ctx), cost_(cost) {}
    const Function *apply(const camel::runtime::Program *program, std::ostream &) override {
        CamelCostModel model(*context_, fromSlot<::Function *>(cost_.value), cost_.type);
        return passResultFunction(camel::runtime::extractWritings(context_, program, model));
    }
    bool acceptsWritings() const override { return true; }

  private:
    PassFunction cost_;
};


// ---- the check of a rule (graph store decision 5) ----

/// A tensor sample: its elements as bytes, so it outlives the calls that follow. A collection may
/// move the Array a value was made in, and the next call reads the sample again; the copy has no
/// references into the GC heap.
struct TensorSample {
    TypeCode dtype = TypeCode::Float32;
    std::vector<int64_t> shape;
    std::vector<uint8_t> bytes;
};

/// A value of a parameter type, as the operators read it. `tensor` is set for a tensor type, whose
/// slot is made afresh right before each call (`Sampler::materialize`).
struct Sample {
    TypeCode code   = TypeCode::Void;
    slot_t slot     = 0;
    double asDouble = 0.0;
    std::shared_ptr<TensorSample> tensor;
};

/// The element type a tensor dtype holds, as the type an Array of it is made with. Every element
/// type a tensor stores is here, the two reduced-precision floating types included (a `bf16` or
/// an `f16` element is two bytes, camel/core/rtdata/half.h): a dtype this returns nothing for is
/// one the check cannot make a value of, and it says so by name rather than widening it to f32.
const Type *tensorElementType(TypeCode dtype) {
    switch (dtype) {
    case TypeCode::Float32:
        return Type::Float32();
    case TypeCode::BFloat16:
        return Type::BFloat16();
    case TypeCode::Float16:
        return Type::Float16();
    case TypeCode::Int64:
        return Type::Int64();
    case TypeCode::Bool:
        return Type::Bool();
    default:
        return nullptr;
    }
}

/// The bytes one element of a tensor dtype takes.
size_t elementBytesOf(TypeCode dtype) {
    switch (dtype) {
    case TypeCode::Float64:
    case TypeCode::Int64:
        return 8;
    case TypeCode::Float32:
    case TypeCode::Int32:
        return 4;
    case TypeCode::BFloat16:
    case TypeCode::Float16:
        return 2;
    default:
        return 1;
    }
}

/// One element of a tensor sample, as a double. A bf16 or an f16 element is widened to the f32 it
/// is exactly (camel/core/rtdata/half.h), which is the value the operator the rule was written
/// with saw: the check never compares the two-byte pattern of an element whose arithmetic is f32.
double elementOfBytes(TypeCode dtype, const uint8_t *at) {
    switch (dtype) {
    case TypeCode::Float64: {
        double value = 0.0;
        std::memcpy(&value, at, sizeof(double));
        return value;
    }
    case TypeCode::Float32: {
        float value = 0.0F;
        std::memcpy(&value, at, sizeof(float));
        return value;
    }
    case TypeCode::Int32: {
        int32_t value = 0;
        std::memcpy(&value, at, sizeof(int32_t));
        return static_cast<double>(value);
    }
    case TypeCode::Int64: {
        int64_t value = 0;
        std::memcpy(&value, at, sizeof(int64_t));
        return static_cast<double>(value);
    }
    case TypeCode::BFloat16: {
        uint16_t bits = 0;
        std::memcpy(&bits, at, sizeof(bits));
        return static_cast<double>(halfToFloat<BFloat16>(halfSlotOfBits(bits)));
    }
    case TypeCode::Float16: {
        uint16_t bits = 0;
        std::memcpy(&bits, at, sizeof(bits));
        return static_cast<double>(halfToFloat<Float16>(halfSlotOfBits(bits)));
    }
    default:
        return *at != 0 ? 1.0 : 0.0;
    }
}

/// The text of one element of a bf16 or an f16 tensor sample: the element type's own shortest
/// text (camel/core/rtdata/half.h, `halfText`), never the f32 text of the value it widens to.
std::string halfTextOf(const TensorSample &t, size_t at) {
    uint16_t bits = 0;
    std::memcpy(&bits, t.bytes.data() + at * 2, sizeof(bits));
    return t.dtype == TypeCode::BFloat16 ? halfText(BFloat16::fromBits(bits))
                                         : halfText(Float16::fromBits(bits));
}

/// The least positive subnormal of a floating element type, in the type's own value. A rounding
/// below the smallest normal is absolute rather than relative, so the error bound carries one such
/// step per rounding; a type that has none here reads as 0 and the term drops out.
double smallestSubnormalOf(TypeCode dtype) {
    switch (dtype) {
    case TypeCode::BFloat16:
        return 0x1p-133; // bf16 has f32's exponent range: 2^-133 is its least subnormal
    case TypeCode::Float16:
        return 0x1p-24; // the least subnormal of binary16
    case TypeCode::Float64:
        return 4.9e-324;
    default:
        return 1.4e-45;
    }
}

// ---- the reference's own precision: an explicit wide type, the same on every platform ---------
//
// A rule that asks for `refine_accuracy` is judged by the error of each side against this
// reference, not by bits, so the reference must hold MORE precision -- and MORE range -- than the
// element type being judged (design principles 8.1: a transcendental promises a written error
// bound in ulps, not the same bits on every device, and the special values exactly). A `long
// double` is that only where the platform's long double is wider than double: x86-64 Linux, where
// it is 80 bits with a 15-bit exponent. On the MSVC ABI (the Windows leg builds with clang-cl) and
// on Apple arm64 it is 53 bits, exactly the width of the `float` being judged, so the judged
// value's own rounding read as the reference's "error" and an accurate rule was refuted on those
// two legs alone: `refuted accurate_log1p ... its error 7.28033e-16 exceeds the original's 0`.
// The reference is therefore an explicit type here, on every platform: an unevaluated sum of two
// doubles times a power of two -- 106 bits of mantissa and a range of 2^+-100000, against f64's 53
// bits and 2^+-1022. One declared precision and one declared range, no dependence on what
// `long double` happens to be on the machine running the check.
//
// Both halves of that matter, and the range is not a luxury: the reference's job is to hold the
// value the element type rounded AWAY from. A softmax over `{..., 853.383}` draws `exp(-854)`,
// which is 1e-371 -- an ordinary intermediate the f32 element type answers with 0, and 80-bit
// `long double` held it on this platform. A type with only the double range answers 0 there, which
// makes the reference agree with the wrong side and REFUTES a rewrite that is exactly right
// (measured: `refuted array_log_softmax_of_softmax ... at (tensor<f32> [3] {-0.5, 832.754,
// 1e-40}, 0): its error inf exceeds the original's 0`). So the scale is part of the type.
//
// Every step is the usual Knuth/Dekker pair -- `twoSum` for the exact sum of two doubles,
// `twoProduct` through `std::fma` for the exact product -- on normalized mantissas, and each
// function is a series after an exact reduction of its argument, cut where its next term falls
// below 2^-106 of the result. There is no `long double` left in the reference: what it computes is
// the same number on a Linux runner, a Windows runner and an arm64 Mac.
namespace wide {

/// The exact sum of two doubles: `sum + error` is `a + b` with no rounding at all.
inline void twoSum(double a, double b, double &sum, double &error) {
    sum                  = a + b;
    const double shifted = sum - a;
    error                = (a - (sum - shifted)) + (b - shifted);
}

/// The exact sum of two doubles when `|a| >= |b|`: the fast case of `twoSum`.
inline void quickTwoSum(double a, double b, double &sum, double &error) {
    sum   = a + b;
    error = b - (sum - a);
}

/// ln 2 split into a 32-bit head and a tail: `k * head` is exact for every `|k|` a reduction of an
/// f64 argument can reach, so `k * (head + tail)` carries the reduction's own rounding no further.
constexpr double kLn2Head = 6.93147180369123816490e-01;
constexpr double kLn2Tail = 1.90821492927058770002e-10;

/// The range this type declares, as a power of two: 2^-100000 to 2^100000, about 10^-30103 to
/// 10^30103. It is far past f32 (10^-45 .. 10^38) and f64 (10^-308 .. 10^308) on purpose -- see
/// the header above -- and bounded so that a scale is an `int` and no step can wrap it.
constexpr int64_t kScaleLimit = 100000;

/// A power of two kept inside the declared range.
inline int clampedScale(int64_t digits) {
    return static_cast<int>(std::clamp<int64_t>(digits, -kScaleLimit, kScaleLimit));
}

} // namespace wide

/// A number as `(hi + lo) * 2^scale`, with `hi` leading in `[1, 2)` and `lo` the term below it:
/// 106 bits of mantissa over a range of 2^+-100000, on every platform.
class WideReal {
  public:
    WideReal() = default;
    /// A double is exact in this type.
    WideReal(double value) { assign(value); }
    /// The components as given: `hi` and `lo` at `scale`, not renormalized (see `wideNormalize`).
    WideReal(double hi, double lo, int scale) : hi_(hi), lo_(lo), scale_(scale) {}

    static WideReal infinity() {
        WideReal out;
        out.assign(std::numeric_limits<double>::infinity());
        return out;
    }
    static WideReal quietNaN() {
        WideReal out;
        out.assign(std::numeric_limits<double>::quiet_NaN());
        return out;
    }

    double hi() const { return hi_; }
    double lo() const { return lo_; }
    int scale() const { return scale_; }
    /// The value rounded once to the nearest double: `hi + lo` is one correctly rounded addition of
    /// the exact sum, and the scaling is exact unless the answer leaves the double range -- which
    /// is exactly what rounding into a double does. The specials come out of it too.
    double toDouble() const { return std::scalbn(hi_ + lo_, scale_); }

    bool isNaN() const { return std::isnan(hi_); }
    bool isInf() const { return std::isinf(hi_); }
    bool isFinite() const { return std::isfinite(hi_); }
    /// The leading half of a normalized value is zero for the number zero and for nothing else.
    bool isZero() const { return hi_ == 0.0; }
    /// -1 or 1; a NaN has no sign (its leading half compares false both ways).
    int sign() const { return hi_ < 0.0 ? -1 : 1; }

  private:
    void assign(double value) {
        if (!std::isfinite(value) || value == 0.0) {
            hi_    = value;
            lo_    = 0.0;
            scale_ = 0;
            return;
        }
        const int exponent = std::ilogb(value);
        hi_                = std::scalbn(value, -exponent);
        lo_                = 0.0;
        scale_             = wide::clampedScale(exponent);
    }

    double hi_ = 0.0;
    double lo_ = 0.0;
    int scale_ = 0;
};

/// `(hi + lo) * 2^scale` in the type's own form: `hi` leading in `[1, 2)`, `lo` below it, and the
/// shift of the leading bit folded into the scale.
inline WideReal wideNormalize(double hi, double lo, int64_t scale) {
    if (!std::isfinite(hi)) {
        return WideReal(hi, 0.0, 0);
    }
    if (hi == 0.0) {
        hi = lo;
        lo = 0.0;
        if (hi == 0.0) {
            return WideReal(0.0, 0.0, 0);
        }
    }
    const int exponent = std::ilogb(hi);
    return WideReal(
        std::scalbn(hi, -exponent),
        std::scalbn(lo, -exponent),
        wide::clampedScale(int64_t(scale) + exponent));
}

/// `a * 2^digits`, exactly.
inline WideReal wideShift(const WideReal &a, int64_t digits) {
    if (!a.isFinite() || a.isZero()) {
        return a;
    }
    return wideNormalize(a.hi(), a.lo(), int64_t(a.scale()) + digits);
}

/// `b`'s components expressed on `a`'s scale. What is more than four thousand binades below the
/// other term cannot change it at 106 bits, so it underflows to zero here -- the rounding this type
/// makes, and the reason a sum is scale-invariant.
inline void wideOnScale(const WideReal &a, const WideReal &b, double &hi, double &lo) {
    const int64_t delta = int64_t(b.scale()) - int64_t(a.scale());
    if (delta > 4000 || delta < -4000) {
        hi = 0.0;
        lo = 0.0;
        return;
    }
    hi = std::scalbn(b.hi(), static_cast<int>(delta));
    lo = std::scalbn(b.lo(), static_cast<int>(delta));
}

/// `a + b`, the special values included: a NaN or an infinity is IEEE arithmetic on the value the
/// double range holds, which is what the comparison of a special value is about.
inline WideReal operator+(const WideReal &a, const WideReal &b) {
    if (!a.isFinite() || !b.isFinite()) {
        return WideReal(a.toDouble() + b.toDouble());
    }
    if (a.isZero()) {
        return b;
    }
    if (b.isZero()) {
        return a;
    }
    if (a.scale() < b.scale()) {
        return b + a; // the larger magnitude leads, so the smaller one is what rounds away
    }
    double lead, leadLo;
    wideOnScale(a, b, lead, leadLo);
    double hi, lo, tail, tailError;
    wide::twoSum(a.hi(), lead, hi, lo);
    wide::twoSum(a.lo(), leadLo, tail, tailError);
    lo += tail;
    wide::quickTwoSum(hi, lo, hi, lo);
    lo += tailError;
    wide::quickTwoSum(hi, lo, hi, lo);
    return wideNormalize(hi, lo, a.scale());
}

inline WideReal operator-(const WideReal &a) { return WideReal(-a.hi(), -a.lo(), a.scale()); }

inline WideReal operator-(const WideReal &a, const WideReal &b) { return a + (-b); }

/// `a * b`: the leading halves' exact product plus the cross terms, renormalized; the scales add.
inline WideReal operator*(const WideReal &a, const WideReal &b) {
    if (!a.isFinite() || !b.isFinite()) {
        return WideReal(a.toDouble() * b.toDouble());
    }
    if (a.isZero() || b.isZero()) {
        return WideReal(0.0);
    }
    const double product   = a.hi() * b.hi();
    const double exactPart = std::fma(a.hi(), b.hi(), -product);
    const double tail      = exactPart + a.hi() * b.lo() + a.lo() * b.hi();
    double hi, lo;
    wide::quickTwoSum(product, tail, hi, lo);
    return wideNormalize(hi, lo, int64_t(a.scale()) + int64_t(b.scale()));
}

/// `a / b` in two refinement steps from the quotient of the two leading halves, which leaves it at
/// 106 bits; the scales subtract.
inline WideReal operator/(const WideReal &a, const WideReal &b) {
    if (!a.isFinite() || !b.isFinite() || b.isZero()) {
        return WideReal(a.toDouble() / b.toDouble());
    }
    if (a.isZero()) {
        return WideReal(0.0);
    }
    const WideReal leadA(a.hi(), a.lo(), 0);
    const WideReal leadB(b.hi(), b.lo(), 0);
    const double first  = a.hi() / b.hi();
    const WideReal rest = leadA - WideReal(first) * leadB;
    const double second = rest.toDouble() / b.hi();
    const double third  = (rest.toDouble() - second * b.hi()) / b.hi();
    double hi, lo;
    wide::quickTwoSum(first, second, hi, lo);
    return wideNormalize(hi, lo + third, int64_t(a.scale()) - int64_t(b.scale()));
}

/// The order of the real numbers the two name; a NaN is unordered, as in IEEE.
inline bool operator<(const WideReal &a, const WideReal &b) {
    if (a.isNaN() || b.isNaN()) {
        return false;
    }
    if (a.isZero() || b.isZero()) {
        const int signA = a.isZero() ? 0 : a.sign();
        const int signB = b.isZero() ? 0 : b.sign();
        return signA < signB;
    }
    if (a.sign() != b.sign()) {
        return a.sign() < b.sign();
    }
    if (a.scale() != b.scale()) {
        // A mantissa leading in [1, 2) makes the scale the exponent of the value, so the larger
        // scale is the larger magnitude -- with the order turned over for two negative numbers.
        return a.sign() < 0 ? a.scale() > b.scale() : a.scale() < b.scale();
    }
    if (a.hi() != b.hi()) {
        return a.sign() < 0 ? a.hi() > b.hi() : a.hi() < b.hi();
    }
    return a.sign() < 0 ? a.lo() > b.lo() : a.lo() < b.lo();
}
inline bool operator<=(const WideReal &a, const WideReal &b) { return !(b < a); }
inline bool operator>(const WideReal &a, const WideReal &b) { return b < a; }
inline bool operator==(const WideReal &a, const WideReal &b) {
    if (a.isNaN() || b.isNaN()) {
        return false;
    }
    if (a.isZero() || b.isZero()) {
        return a.isZero() && b.isZero(); // a zero of either sign is the number zero
    }
    if (a.scale() != b.scale()) {
        return false;
    }
    return a.hi() == b.hi() && a.lo() == b.lo();
}

inline WideReal wideAbs(const WideReal &a) { return a < WideReal(0.0) ? -a : a; }

/// The square root: the mantissa is moved into an even binade (an exact doubling), one Newton step
/// from its correctly rounded root leaves a relative error below 2^-106, and the scale is halved.
inline WideReal wideSqrt(const WideReal &a) {
    if (!a.isFinite() || a.hi() < 0.0) {
        return WideReal(std::sqrt(a.toDouble()));
    }
    if (a.isZero()) {
        return a;
    }
    int scale = a.scale();
    double hi = a.hi();
    double lo = a.lo();
    if (scale % 2 != 0) {
        hi = hi * 2.0; // exact
        lo = lo * 2.0;
        scale -= 1;
    }
    const double root = std::sqrt(hi);
    const WideReal refined =
        (WideReal(root) + WideReal(hi, lo, 0) / WideReal(root)) * WideReal(0.5);
    return wideShift(refined, int64_t(scale) / 2);
}

/// e^x: the argument reduced by the nearest multiple of ln 2, then the Taylor series of the
/// remainder (`|r| <= ln2/2`, whose 29th term is below 2^-106 of the sum), then the exact scaling
/// -- a shift of the scale, so an answer far below the double range survives as itself.
inline WideReal wideExp(const WideReal &a) {
    if (!a.isFinite()) {
        return WideReal(std::exp(a.toDouble()));
    }
    if (a.isZero()) {
        return WideReal(1.0);
    }
    if (a.scale() > 16) {
        // The answer is past the range this type declares (2^+-100000) and past every width the
        // language has, so the element type answers it with 0 or an infinity and so does this.
        return WideReal(std::exp(a.toDouble()));
    }
    const double steps = std::nearbyint(a.toDouble() / wide::kLn2Head);
    if (std::fabs(steps) > 90000.0) {
        return WideReal(std::exp(a.toDouble())); // the scaling alone would leave the declared range
    }
    const WideReal k(steps);
    const WideReal remainder = a - k * WideReal(wide::kLn2Head) - k * WideReal(wide::kLn2Tail);
    WideReal term(1.0), sum(1.0);
    for (int n = 1; n <= 29; ++n) {
        term = term * remainder / WideReal(static_cast<double>(n));
        sum  = sum + term;
    }
    return wideShift(sum, static_cast<int64_t>(steps));
}

/// ln x: `ln m + e ln 2`, with the mantissa `m` moved into `[1/sqrt2, sqrt2)` (an exact halving)
/// and `e` the value's own scale; then `ln m = 2 atanh(t)` with `t = (m - 1) / (m + 1)`,
/// `|t| <= 0.1716`, whose odd series' 31st term is below 2^-106 of the result.
inline WideReal wideLog(const WideReal &a) {
    if (!a.isFinite() || a.hi() <= 0.0) {
        return WideReal(std::log(a.toDouble()));
    }
    WideReal mantissa(a.hi(), a.lo(), 0);
    int64_t binade = int64_t(a.scale());
    if (mantissa > WideReal(1.41421356237309504880)) {
        mantissa = mantissa * WideReal(0.5); // exact
        binade += 1;
    }
    const WideReal t      = (mantissa - WideReal(1.0)) / (mantissa + WideReal(1.0));
    const WideReal square = t * t;
    WideReal term = t, sum = t;
    for (int k = 1; k <= 31; ++k) {
        term = term * square;
        sum  = sum + term / WideReal(static_cast<double>(2 * k + 1));
    }
    const WideReal binades(static_cast<double>(binade));
    return WideReal(2.0) * sum + binades * WideReal(wide::kLn2Head) +
           binades * WideReal(wide::kLn2Tail);
}

/// ln(1 + x): `1 + x` is exact in this type -- a term thousands of binades below 1 cannot move it,
/// which is the whole point of `log1p` -- so the small-x case is the reduction `wideLog` makes.
inline WideReal wideLog1p(const WideReal &a) {
    if (!a.isFinite() || (a.hi() <= -1.0 && a.scale() == 0)) {
        return WideReal(std::log1p(a.toDouble()));
    }
    return wideLog(WideReal(1.0) + a);
}

/// e^x - 1: the Taylor series where `|x| <= 1/2` (no cancellation, 29th term below 2^-106 of the
/// result), and `e^x - 1` otherwise.
inline WideReal wideExpm1(const WideReal &a) {
    if (!a.isFinite()) {
        return WideReal(std::expm1(a.toDouble()));
    }
    if (wideAbs(a) > WideReal(0.5)) {
        return wideExp(a) - WideReal(1.0);
    }
    WideReal term = a, sum = a;
    for (int n = 2; n <= 29; ++n) {
        term = term * a / WideReal(static_cast<double>(n));
        sum  = sum + term;
    }
    return sum;
}
// ---- the higher-precision reference of the check ------------------------------------------

/// One value of the reference: a scalar or a row-major tensor, in the reference's own precision (a
/// double-double, `WideReal` above). A rule that asks for `refine_accuracy` is judged by the error
/// of each side against this, not by bits, so the reference must hold more precision than the
/// element type being judged.
struct RefTensor {
    std::vector<int64_t> shape;
    std::vector<WideReal> values;
};

struct RefValue {
    bool tensor     = false;
    WideReal scalar = WideReal(0.0);
    RefTensor t;

    static RefValue ofScalar(WideReal value) {
        RefValue out;
        out.scalar = value;
        return out;
    }
    static RefValue ofTensor(RefTensor value) {
        RefValue out;
        out.tensor = true;
        out.t      = std::move(value);
        return out;
    }
};

/// The row-major strides of a shape.
std::vector<int64_t> refStrides(const std::vector<int64_t> &shape) {
    std::vector<int64_t> strides(shape.size(), 1);
    for (size_t i = shape.size(); i-- > 1;) {
        strides[i - 1] = strides[i] * shape[i];
    }
    return strides;
}

/// `value` with `fn` applied to every scalar or every element.
template <typename Fn> RefValue refMap(const RefValue &value, Fn &&fn) {
    if (!value.tensor) {
        return RefValue::ofScalar(fn(value.scalar));
    }
    RefTensor out;
    out.shape = value.t.shape;
    out.values.resize(value.t.values.size());
    for (size_t i = 0; i < out.values.size(); ++i) {
        out.values[i] = fn(value.t.values[i]);
    }
    return RefValue::ofTensor(std::move(out));
}

/// `fn(a, b)` with the same broadcasting the tensor operators give: a scalar applies to every
/// element, and two tensors are aligned from the right.
RefValue refBinary(
    const RefValue &a, const RefValue &b, const std::function<WideReal(WideReal, WideReal)> &fn) {
    if (!a.tensor && !b.tensor) {
        return RefValue::ofScalar(fn(a.scalar, b.scalar));
    }
    if (a.tensor && !b.tensor) {
        return refMap(a, [&](WideReal x) { return fn(x, b.scalar); });
    }
    if (!a.tensor && b.tensor) {
        return refMap(b, [&](WideReal y) { return fn(a.scalar, y); });
    }
    const size_t rank = std::max(a.t.shape.size(), b.t.shape.size());
    std::vector<int64_t> aShape(rank, 1), bShape(rank, 1), outShape(rank, 1);
    for (size_t i = 0; i < a.t.shape.size(); ++i) {
        aShape[rank - a.t.shape.size() + i] = a.t.shape[i];
    }
    for (size_t i = 0; i < b.t.shape.size(); ++i) {
        bShape[rank - b.t.shape.size() + i] = b.t.shape[i];
    }
    for (size_t i = 0; i < rank; ++i) {
        if (aShape[i] != bShape[i] && aShape[i] != 1 && bShape[i] != 1) {
            throw std::invalid_argument("the reference cannot broadcast the two shapes");
        }
        outShape[i] = std::max(aShape[i], bShape[i]);
    }
    const std::vector<int64_t> aStrides = refStrides(aShape);
    const std::vector<int64_t> bStrides = refStrides(bShape);
    RefTensor out;
    out.shape     = outShape;
    int64_t count = 1;
    for (int64_t extent : outShape) {
        count *= extent;
    }
    out.values.resize(static_cast<size_t>(count));
    std::vector<int64_t> coords(rank, 0);
    for (int64_t flat = 0; flat < count; ++flat) {
        int64_t rest = flat;
        for (size_t d = rank; d-- > 0;) {
            coords[d] = rest % outShape[d];
            rest /= outShape[d];
        }
        int64_t ia = 0, ib = 0;
        for (size_t d = 0; d < rank; ++d) {
            ia += (aShape[d] == 1 ? 0 : coords[d]) * aStrides[d];
            ib += (bShape[d] == 1 ? 0 : coords[d]) * bStrides[d];
        }
        out.values[static_cast<size_t>(flat)] =
            fn(a.t.values[static_cast<size_t>(ia)], b.t.values[static_cast<size_t>(ib)]);
    }
    return RefValue::ofTensor(std::move(out));
}

/// The axis a reduction over `rank` dimensions names, as a 0-based index: a position counted from
/// 0, never one counted from the last. A negative axis is refused here, in the words the
/// interpreter's kernel uses (modules/tensor/kernels/reduce.cpp, `reduceAxis`): a call that means a
/// dimension has to say which one (design principles 7.4).
size_t refReductionAxis(int64_t axis, size_t rank) {
    return camel::core::rtdata::requireAxis(axis, rank, [&](const std::string &why) {
        throw std::invalid_argument(why);
    });
}

/// The axis a softmax over `rank` dimensions names, as a 0-based index: `-1` is the last axis here,
/// which is the operator's own *stated default* (`softmax` and `log_softmax` are declared with
/// `axis = -1`), so the value this reference sees when the program wrote no axis is -1 and is read
/// from the last one. It is not an acceptance of a written negative: a program that writes `-1`
/// is refused before this reference runs, by the operator's own reading of its axis
/// (`modules/tensor/ops/reduction_ops.cpp#softmaxInfer` and the kernel's `normalizeAxis`), and
/// "the default is -1" is not "the caller wrote -1".
size_t refSoftmaxAxis(int64_t axis, size_t rank) {
    int64_t normalized = axis < 0 ? axis + static_cast<int64_t>(rank) : axis;
    if (normalized < 0 || normalized >= static_cast<int64_t>(rank)) {
        throw std::invalid_argument(
            "axis " + std::to_string(axis) + " is out of range for a rank-" + std::to_string(rank) +
            " tensor");
    }
    return static_cast<size_t>(normalized);
}

enum class RefReduce { Sum, Max, Min, Mean };

/// The reduction of `x` over `axis`, keeping the reduced extent as 1 when `keep` is set.
RefValue refReduce(const RefTensor &x, int64_t axisArg, bool keep, RefReduce kind) {
    const size_t axis = refReductionAxis(axisArg, x.shape.size());
    int64_t outer = 1, inner = 1;
    for (size_t d = 0; d < axis; ++d) {
        outer *= x.shape[d];
    }
    for (size_t d = axis + 1; d < x.shape.size(); ++d) {
        inner *= x.shape[d];
    }
    const int64_t extent = x.shape[axis];
    std::vector<int64_t> outShape;
    for (size_t d = 0; d < x.shape.size(); ++d) {
        if (d == axis) {
            if (keep) {
                outShape.push_back(1);
            }
        } else {
            outShape.push_back(x.shape[d]);
        }
    }
    RefTensor out;
    out.shape = outShape;
    out.values.resize(static_cast<size_t>(outer * inner));
    for (int64_t o = 0; o < outer; ++o) {
        for (int64_t i = 0; i < inner; ++i) {
            WideReal value = kind == RefReduce::Max   ? -WideReal::infinity()
                             : kind == RefReduce::Min ? WideReal::infinity()
                                                      : WideReal(0.0);
            for (int64_t e = 0; e < extent; ++e) {
                const WideReal element =
                    x.values[static_cast<size_t>(o * extent * inner + e * inner + i)];
                switch (kind) {
                case RefReduce::Sum:
                case RefReduce::Mean:
                    value = value + element;
                    break;
                case RefReduce::Max:
                    value = value.isNaN() || element.isNaN() ? WideReal::quietNaN()
                                                             : std::max(value, element);
                    break;
                case RefReduce::Min:
                    value = value.isNaN() || element.isNaN() ? WideReal::quietNaN()
                                                             : std::min(value, element);
                    break;
                }
            }
            if (kind == RefReduce::Mean && extent != 0) {
                value = value / WideReal(static_cast<double>(extent));
            }
            out.values[static_cast<size_t>(o * inner + i)] = value;
        }
    }
    return RefValue::ofTensor(std::move(out));
}

/// `softmax(x, axis)` or `log_softmax(x, axis)` in the reference's precision, computed as its
/// definition: the maximum is subtracted first, then exp, sum and divide (or `(x - m) - log s`).
RefValue refSoftmax(const RefTensor &x, int64_t axisArg, bool logarithm) {
    const size_t axis = refSoftmaxAxis(axisArg, x.shape.size());
    int64_t outer = 1, inner = 1;
    for (size_t d = 0; d < axis; ++d) {
        outer *= x.shape[d];
    }
    for (size_t d = axis + 1; d < x.shape.size(); ++d) {
        inner *= x.shape[d];
    }
    const int64_t extent = x.shape[axis];
    RefTensor out;
    out.shape = x.shape;
    out.values.resize(x.values.size());
    for (int64_t o = 0; o < outer; ++o) {
        for (int64_t i = 0; i < inner; ++i) {
            WideReal maximum = -WideReal::infinity();
            for (int64_t e = 0; e < extent; ++e) {
                maximum = std::max(
                    maximum,
                    x.values[static_cast<size_t>(o * extent * inner + e * inner + i)]);
            }
            WideReal sum(0.0);
            for (int64_t e = 0; e < extent; ++e) {
                const WideReal element =
                    x.values[static_cast<size_t>(o * extent * inner + e * inner + i)];
                sum = sum + wideExp(element - maximum);
            }
            const WideReal logSum = wideLog(sum);
            for (int64_t e = 0; e < extent; ++e) {
                const WideReal element =
                    x.values[static_cast<size_t>(o * extent * inner + e * inner + i)];
                out.values[static_cast<size_t>(o * extent * inner + e * inner + i)] =
                    logarithm ? (element - maximum) - logSum : wideExp(element - maximum) / sum;
            }
        }
    }
    return RefValue::ofTensor(std::move(out));
}

/// The tensor of a sample as reference-precision elements. A bf16 or an f16 element is the f32 it
/// widens to exactly, which is the value the operator the reference is a reference for computes on.
RefTensor tensorOfSample(const TensorSample &sample) {
    RefTensor out;
    out.shape    = sample.shape;
    size_t count = 1;
    for (int64_t extent : sample.shape) {
        count *= static_cast<size_t>(extent < 0 ? 0 : extent);
    }
    out.values.resize(count);
    const size_t elementBytes = elementBytesOf(sample.dtype);
    for (size_t i = 0; i < count; ++i) {
        if (sample.bytes.size() < (i + 1) * elementBytes) {
            out.values[i] = WideReal(0.0);
            continue;
        }
        out.values[i] =
            WideReal(elementOfBytes(sample.dtype, sample.bytes.data() + i * elementBytes));
    }
    return out;
}

/// `value` rounded once into `element`: the value the element type's own arithmetic would hold, so
/// a step whose exact result leaves the type's range reads as the infinity (or the zero) it becomes
/// there. The reduced-precision types are rounded through f32 and their own two bytes, exactly as
/// the sampler rounds a drawn value into a parameter's type.
WideReal roundToElement(const WideReal &value, TypeCode element) {
    switch (element) {
    case TypeCode::Float64:
        return WideReal(static_cast<double>(value.toDouble()));
    case TypeCode::Float32:
        return WideReal(static_cast<float>(value.toDouble()));
    case TypeCode::BFloat16:
        return WideReal(
            halfToFloat<BFloat16>(halfFromFloat<BFloat16>(static_cast<float>(value.toDouble()))));
    case TypeCode::Float16:
        return WideReal(
            halfToFloat<Float16>(halfFromFloat<Float16>(static_cast<float>(value.toDouble()))));
    default:
        return value;
    }
}

/**
 * The higher-precision reference of one side of a rule: the side's expression evaluated over the
 * same argument values in the reference's own precision (`WideReal`, a double-double on every
 * platform). It reads the operators the accuracy library uses, and
 * refuses (rather than guesses) an operator it does not know, so a rule the check cannot examine
 * fails the check instead of passing it silently.
 *
 * With an `element` it also holds the side in that element type: every step is rounded into it and
 * the special values the steps produce are recorded. That is the arithmetic the side is written in,
 * and it is what the licences `no_nans` and `no_infs` speak about (`no_infs` assumes no value is an
 * infinity, the intermediate results included, design principles 8.2).
 */
class RefEvaluator {
  public:
    RefEvaluator(
        const camel::runtime::GCGraph &graph, const std::vector<Sample> &args,
        std::optional<TypeCode> element = std::nullopt)
        : graph_(graph), args_(args), element_(element),
          ports_(graph.normPorts().begin(), graph.normPorts().end()) {}

    RefValue eval(camel::runtime::gc_node_ref_t ref) {
        const auto found = memo_.find(ref);
        if (found != memo_.end()) {
            return found->second;
        }
        RefValue value = evalUncached(ref);
        if (element_) {
            value = refMap(value, [&](WideReal x) { return roundToElement(x, *element_); });
        }
        recordSpecials(value);
        memo_.emplace(ref, value);
        return value;
    }

    /// Whether a step of the side evaluated to an infinity / a NaN. Both are false without an
    /// element type: the reference's own precision is not the side's arithmetic.
    bool stepWasInfinite() const { return sawInfinity_; }
    bool stepWasNaN() const { return sawNaN_; }

  private:
    void recordSpecials(const RefValue &value) {
        const auto note = [&](const WideReal &x) {
            sawInfinity_ = sawInfinity_ || x.isInf();
            sawNaN_      = sawNaN_ || x.isNaN();
        };
        if (!value.tensor) {
            note(value.scalar);
            return;
        }
        for (const WideReal &x : value.t.values) {
            note(x);
        }
    }

    RefValue evalUncached(camel::runtime::gc_node_ref_t ref) {
        const camel::runtime::GCNode *node = graph_.node(ref);
        // Whether there is a node here at all, and which writing it is, are the view's answers: the
        // nothing `kindOfNode` answers is both a place the graph holds no record at and a place a
        // removal landed on (`graph_view.h`), and the kind is what a reader asks. The table pairing
        // that kind with the stored byte is the graph layer's (`node_kind_table.h`).
        const std::optional<camel::graph::NodeKind> kind = graph_.view().kindOfNode(ref);
        if (!kind) {
            throw std::runtime_error("the reference reads a node that is not there");
        }
        // A conversion and a copy evaluate to what they were given: asked of the operation, because
        // a graph may write them as the calls `cast` and `copy`, not only as the kinds the front
        // end still builds (`camel/execute/shaped_operators.h`).
        switch (camel::execute::shapeOfOperation(graph_, ref)) {
        case camel::execute::OperShape::Conversion:
        case camel::execute::OperShape::Entering:
        // Three labels on one body, not a family: what the reference asks is what the node's value
        // is, and a cast, an entering and a copy each hand on the value they were given. A
        // refinement keeps the generic path (see the table below), as it does in the lowering.
        case camel::execute::OperShape::Clone: {
            const auto inputs = graph_.normInputsOf(ref);
            if (inputs.empty()) {
                throw std::runtime_error("the reference reads a copy without an input");
            }
            return eval(inputs.front());
        }
        default:
            break;
        }
        switch (*kind) {
        case camel::graph::NodeKind::Data:
            return constant(*node);
        case camel::graph::NodeKind::Port:
            return argument(ref);
        case camel::graph::NodeKind::Oper:
            return operate(ref);
        default:
            throw std::runtime_error("the reference cannot evaluate this kind of node");
        }
    }

    RefValue constant(const camel::runtime::GCNode &node) {
        if (node.dataIndex >= 0) {
            throw std::runtime_error("the reference reads a value that is not a constant");
        }
        const size_t index = static_cast<size_t>(-node.dataIndex);
        if (index >= graph_.staticSlots().size()) {
            throw std::runtime_error("the reference reads a constant the graph does not have");
        }
        const Type *type = node.dataType();
        if (type == nullptr) {
            throw std::runtime_error("the reference reads a constant without a type");
        }
        const slot_t slot = graph_.staticSlots()[index];
        if (const auto shape = camel::runtime::fact::shapeOfType(type)) {
            const auto *array = fromSlot<Array *>(slot);
            if (array == nullptr) {
                throw std::runtime_error(
                    "the reference reads a tensor constant that is not an array");
            }
            TensorSample sample;
            sample.dtype = array->dtype();
            sample.shape.assign(array->shape(), array->shape() + array->rank());
            if (array->byteSize() != 0) {
                array->requireHostElements("rewrite reference");
                const auto *bytes = array->dataAs<uint8_t>();
                sample.bytes.assign(bytes, bytes + array->byteSize());
            }
            return RefValue::ofTensor(tensorOfSample(sample));
        }
        switch (type->code()) {
        case TypeCode::Float32:
            return RefValue::ofScalar(WideReal(fromSlot<Float32>(slot)));
        case TypeCode::Float64:
            return RefValue::ofScalar(WideReal(fromSlot<Float64>(slot)));
        case TypeCode::Int32:
            return RefValue::ofScalar(WideReal(fromSlot<Int32>(slot)));
        case TypeCode::Int64:
            return RefValue::ofScalar(WideReal(fromSlot<Int64>(slot)));
        case TypeCode::Bool:
            return RefValue::ofScalar(WideReal(fromSlot<Bool>(slot) ? 1.0 : 0.0));
        case TypeCode::BFloat16:
            // A constant of a reduced-precision type is the f32 it widens to, exactly: the
            // reference holds more precision than the element type, which is the one thing an
            // accuracy comparison needs of it.
            return RefValue::ofScalar(WideReal(halfToFloat<BFloat16>(slot)));
        case TypeCode::Float16:
            return RefValue::ofScalar(WideReal(halfToFloat<Float16>(slot)));
        default:
            throw std::runtime_error("the reference cannot read a constant of this type");
        }
    }

    RefValue argument(camel::runtime::gc_node_ref_t ref) {
        size_t index = 0;
        for (; index < ports_.size(); ++index) {
            if (ports_[index] == ref) {
                break;
            }
        }
        if (index >= ports_.size()) {
            throw std::runtime_error("the reference reads a port that is not a parameter");
        }
        const Sample &sample = args_[index];
        if (sample.tensor != nullptr) {
            return RefValue::ofTensor(tensorOfSample(*sample.tensor));
        }
        return RefValue::ofScalar(WideReal(sample.asDouble));
    }

    RefValue operate(camel::runtime::gc_node_ref_t ref) {
        const camel::runtime::KernelArguments arguments =
            camel::runtime::kernelArgumentsOf(graph_, ref);
        if (!arguments.with.empty()) {
            throw std::runtime_error(
                "the reference cannot read an operator with a context argument");
        }
        const auto *body = graph_.nodeBodyAs<camel::runtime::GCOperBody>(ref);
        std::vector<RefValue> in;
        for (camel::runtime::gc_node_ref_t input : arguments.norm) {
            in.push_back(eval(input));
        }
        const std::string uri(body->uri());
        const auto unary = [&](auto &&fn) {
            if (in.size() != 1) {
                throw std::runtime_error(
                    "the reference reads an operator with the wrong number of inputs");
            }
            return refMap(in[0], fn);
        };
        const auto binary = [&](auto &&fn) {
            if (in.size() != 2) {
                throw std::runtime_error(
                    "the reference reads an operator with the wrong number of inputs");
            }
            return refBinary(in[0], in[1], [&](WideReal a, WideReal b) { return fn(a, b); });
        };
        // The element type a side is written in decides the operator's uri, and the
        // reduced-precision types have stems of their own -- `_bf` for bfloat16, `_f6` for float16
        // (src/kernel/builtin/modules/globals.cpp) -- so a rule instantiated at bf16 or f16 is read
        // exactly as one at f32 or f64 is. `_f` is f32's stem and `_d` is f64's.
        if (uri == camel::core::uri::AddFloat || uri == camel::core::uri::AddDouble ||
            uri == camel::core::uri::AddBFloat16 || uri == camel::core::uri::AddFloat16) {
            return binary([](WideReal a, WideReal b) { return a + b; });
        }
        if (uri == camel::core::uri::SubtractFloat || uri == camel::core::uri::SubtractDouble ||
            uri == camel::core::uri::SubtractBFloat16 || uri == camel::core::uri::SubtractFloat16) {
            return binary([](WideReal a, WideReal b) { return a - b; });
        }
        if (uri == camel::core::uri::MultiplyFloat || uri == camel::core::uri::MultiplyDouble ||
            uri == camel::core::uri::MultiplyBFloat16 || uri == camel::core::uri::MultiplyFloat16) {
            return binary([](WideReal a, WideReal b) { return a * b; });
        }
        if (uri == camel::core::uri::DivideFloat || uri == camel::core::uri::DivideDouble ||
            uri == camel::core::uri::DivideBFloat16 || uri == camel::core::uri::DivideFloat16) {
            return binary([](WideReal a, WideReal b) { return a / b; });
        }
        if (uri == camel::core::uri::NegateFloat || uri == camel::core::uri::NegateDouble ||
            uri == camel::core::uri::NegateBFloat16 || uri == camel::core::uri::NegateFloat16) {
            return unary([](WideReal a) { return -a; });
        }
        if (uri == "math:sqrt") {
            return unary([](WideReal a) { return wideSqrt(a); });
        }
        if (uri == "math:exp_f" || uri == "math:exp_d") {
            return unary([](WideReal a) { return wideExp(a); });
        }
        if (uri == "math:log_f" || uri == "math:log_d") {
            return unary([](WideReal a) { return wideLog(a); });
        }
        if (uri == "math:log1p_f" || uri == "math:log1p_d") {
            return unary([](WideReal a) { return wideLog1p(a); });
        }
        if (uri == "math:expm1_f" || uri == "math:expm1_d") {
            return unary([](WideReal a) { return wideExpm1(a); });
        }
        if (uri == "math:abs_f" || uri == "math:abs_d") {
            return unary([](WideReal a) { return wideAbs(a); });
        }
        if (uri == "tensor:add") {
            return binary([](WideReal a, WideReal b) { return a + b; });
        }
        if (uri == "tensor:subtract") {
            return binary([](WideReal a, WideReal b) { return a - b; });
        }
        if (uri == "tensor:multiply") {
            return binary([](WideReal a, WideReal b) { return a * b; });
        }
        if (uri == "tensor:divide") {
            return binary([](WideReal a, WideReal b) { return a / b; });
        }
        if (uri == "tensor:maximum") {
            return binary([](WideReal a, WideReal b) { return std::max(a, b); });
        }
        if (uri == "tensor:minimum") {
            return binary([](WideReal a, WideReal b) { return std::min(a, b); });
        }
        if (uri == "tensor:neg") {
            return unary([](WideReal a) { return -a; });
        }
        if (uri == "tensor:abs") {
            return unary([](WideReal a) { return wideAbs(a); });
        }
        if (uri == "tensor:exp") {
            return unary([](WideReal a) { return wideExp(a); });
        }
        if (uri == "tensor:log") {
            return unary([](WideReal a) { return wideLog(a); });
        }
        if (uri == "tensor:sqrt") {
            return unary([](WideReal a) { return wideSqrt(a); });
        }
        if (uri == "tensor:sum" && in.size() == 1) {
            WideReal total(0.0);
            for (const WideReal &value : in[0].t.values) {
                total = total + value;
            }
            return RefValue::ofScalar(total);
        }
        if (uri == "tensor:sum_axis" || uri == "tensor:max_axis" || uri == "tensor:min_axis" ||
            uri == "tensor:mean_axis") {
            if (in.size() < 2 || !in[0].tensor || in[1].tensor) {
                throw std::runtime_error("the reference reads a reduction without its axis");
            }
            const bool keep = in.size() > 2 && !in[2].tensor && !in[2].scalar.isZero();
            const auto kind = uri == "tensor:sum_axis"   ? RefReduce::Sum
                              : uri == "tensor:max_axis" ? RefReduce::Max
                              : uri == "tensor:min_axis" ? RefReduce::Min
                                                         : RefReduce::Mean;
            return refReduce(in[0].t, static_cast<int64_t>(in[1].scalar.toDouble()), keep, kind);
        }
        if (uri == "tensor:softmax" || uri == "tensor:log_softmax") {
            if (in.empty() || !in[0].tensor) {
                throw std::runtime_error("the reference reads a softmax without its tensor");
            }
            const int64_t axis =
                in.size() > 1 && !in[1].tensor ? static_cast<int64_t>(in[1].scalar.toDouble()) : -1;
            return refSoftmax(in[0].t, axis, uri == "tensor:log_softmax");
        }
        throw std::runtime_error(
            "the check has no higher-precision reference for operator '" + uri + "'");
    }

    const camel::runtime::GCGraph &graph_;
    const std::vector<Sample> &args_;
    std::optional<TypeCode> element_;
    std::vector<camel::runtime::gc_node_ref_t> ports_;
    std::unordered_map<camel::runtime::gc_node_ref_t, RefValue> memo_;
    bool sawInfinity_ = false;
    bool sawNaN_      = false;
};

/// The normalized error of a native value against the reference: the difference relative to the
/// magnitude (absolutely when the value is small), with NaNs that agree and equal infinities
/// treated as exact. Both numbers are reference-precision values: the native is exact in that type,
/// so the whole of the difference is the element type's own.
WideReal refScalarError(const WideReal &native, const WideReal &reference) {
    if (native.isNaN() || reference.isNaN()) {
        return native.isNaN() && reference.isNaN() ? WideReal(0.0) : WideReal::infinity();
    }
    if (native.isInf() || reference.isInf()) {
        return native == reference ? WideReal(0.0) : WideReal::infinity();
    }
    if (reference.isZero()) {
        return wideAbs(native);
    }
    // Relative error, not absolute: the benefit of `log1p` is its accuracy near zero, where an
    // absolute bound would call the 100% error of `log(1 + x)` invisible.
    return wideAbs(native - reference) / wideAbs(reference);
}

/// The largest normalized error of a sample against the reference of its side.
WideReal refSampleError(const Sample &native, const RefValue &reference) {
    if (native.tensor != nullptr) {
        if (!reference.tensor || reference.t.shape != native.tensor->shape) {
            return WideReal::infinity();
        }
        const RefTensor values = tensorOfSample(*native.tensor);
        WideReal worst(0.0);
        for (size_t i = 0; i < values.values.size(); ++i) {
            worst = std::max(worst, refScalarError(values.values[i], reference.t.values[i]));
        }
        return worst;
    }
    if (reference.tensor) {
        return WideReal::infinity();
    }
    return refScalarError(WideReal(native.asDouble), reference.scalar);
}

/// The measurement floor of "not worse" and of the error ratio is two machine epsilons of the
/// element type (camel/core/operator_semantics.h, `elementEpsilon`): one rounding may move a value
/// by half the spacing, so two of them is the noise the comparison must not charge to the rule.

/// Whether the right side's error is not larger than the left side's, allowing the two-machine-
/// epsilon measurement floor of the element type so that the measurement itself does not make an
/// accurate rule fail.
bool refNotWorse(const WideReal &left, const WideReal &right, TypeCode code) {
    if (left.isInf()) {
        return true; // both sides missed the same special value; the rewrite adds nothing
    }
    return right <= left + WideReal(2.0 * camel::core::sem::elementEpsilon(code));
}

/// The reported ratio of the right side's error to the left side's, with the element type's
/// two-machine-epsilon measurement floor so that an exact left side does not divide by zero.
double refErrorRatio(const WideReal &left, const WideReal &right, TypeCode code) {
    if (right.isZero()) {
        return 0.0;
    }
    const WideReal floor(2.0 * camel::core::sem::elementEpsilon(code));
    return (right / std::max(left, floor)).toDouble();
}

/// Whether every value the reference produced is finite. A sample whose reference is not finite
/// is outside the finite domain the accuracy proposition compares on.
bool refValueIsFinite(const RefValue &value) {
    if (!value.tensor) {
        return value.scalar.isFinite();
    }
    for (const WideReal &element : value.t.values) {
        if (!element.isFinite()) {
            return false;
        }
    }
    return true;
}

/// What the check reports for one sample of a rule that carries `refine_accuracy`.
struct AccuracyResult {
    bool ok                 = true;
    bool referenceAvailable = true;
    bool skipped            = false;
    WideReal leftError      = WideReal(0.0);
    WideReal rightError     = WideReal(0.0);
    double ratio            = 0.0;
    std::string reason;
};

/// One side of a rule as its real value: the side's expression over the same argument values,
/// evaluated in the reference's precision. Throws for an operator outside the reference's fragment
/// (rewrite 8.10), which each caller turns into what it can say instead.
RefValue realValueOf(const camel::runtime::GCGraph &graph, const std::vector<Sample> &values) {
    RefEvaluator evaluator(graph, values);
    return evaluator.eval(graph.exitNodeRef());
}

AccuracyResult compareAgainstReference(
    const camel::runtime::GCGraph &lhsGraph, const camel::runtime::GCGraph &rhsGraph,
    const std::vector<Sample> &values, const Sample &left, const Sample &right, TypeCode code) {
    AccuracyResult result;
    try {
        const RefValue referenceLeft  = realValueOf(lhsGraph, values);
        const RefValue referenceRight = realValueOf(rhsGraph, values);
        if (!refValueIsFinite(referenceLeft) || !refValueIsFinite(referenceRight)) {
            result.skipped = true;
            return result;
        }
        result.leftError  = refSampleError(left, referenceLeft);
        result.rightError = refSampleError(right, referenceRight);
    } catch (const std::exception &e) {
        result.ok                 = false;
        result.referenceAvailable = false;
        result.reason             = e.what();
        return result;
    }
    result.ratio = refErrorRatio(result.leftError, result.rightError, code);
    result.ok    = refNotWorse(result.leftError, result.rightError, code);
    return result;
}

AccuracyResult compareBeforeAfter(
    const camel::runtime::GCGraph &beforeGraph, const camel::runtime::GCGraph &afterGraph,
    const std::vector<Sample> &values, const Sample &before, const Sample &after, TypeCode code) {
    AccuracyResult result;
    try {
        const RefValue referenceBefore = realValueOf(beforeGraph, values);
        const RefValue referenceAfter  = realValueOf(afterGraph, values);
        if (!refValueIsFinite(referenceBefore) || !refValueIsFinite(referenceAfter)) {
            result.skipped = true;
            return result;
        }
        result.leftError  = refSampleError(before, referenceBefore);
        result.rightError = refSampleError(after, referenceAfter);
    } catch (const std::exception &e) {
        result.ok                 = false;
        result.referenceAvailable = false;
        result.reason             = e.what();
        return result;
    }
    result.ratio = refErrorRatio(result.leftError, result.rightError, code);
    result.ok    = refNotWorse(result.leftError, result.rightError, code);
    return result;
}

/// The element type a sample's result is measured in.
TypeCode elementCodeOf(const Sample &sample) {
    return sample.tensor != nullptr ? sample.tensor->dtype : sample.code;
}

/// Random values of one parameter type (the scalar ones and the tensors the shape reader knows).
/// Floats include the special values the permissions of the rule do not rule out, except that an
/// accuracy rule samples only finite values.
class Sampler {
  public:
    Sampler(uint64_t seed, camel::core::sem::PermissionMask needs) : rng_(seed), needs_(needs) {}

    /// Whether `value` can make a sample of this type: the scalars it knows (int, i32, float, f32,
    /// `bf16`, `f16`, bool) and a tensor whose element type it knows. A rule instance whose
    /// parameters are of another type cannot be checked, and the report says so instead of failing
    /// the whole check (`the check cannot make a value of type '...'`).
    bool canDraw(const Type *type) const {
        const auto shape = camel::runtime::fact::shapeOfType(type);
        if (shape) {
            return tensorElementType(shape->dtype.value_or(TypeCode::Float32)) != nullptr;
        }
        switch (type->code()) {
        case TypeCode::Int64:
        case TypeCode::Int32:
        case TypeCode::Float64:
        case TypeCode::Float32:
        case TypeCode::BFloat16:
        case TypeCode::Float16:
        case TypeCode::Bool:
            return true;
        default:
            return false;
        }
    }

    /// A scalar or tensor sample of `type`. `rankHint` is used only when the type does not carry
    /// its rank: the caller derives it from the axis operands of the rule, so a reduction over
    /// axis 2 is given a rank-3 tensor instead of the old fixed rank-1 vector.
    Sample value(const Type *type, bool constant, size_t rankHint = 1) {
        const auto shape = camel::runtime::fact::shapeOfType(type);
        if (shape) {
            return tensor(*shape, constant, rankHint);
        }
        switch (type->code()) {
        case TypeCode::Int64: {
            const int64_t v = pickInt(constant);
            return {TypeCode::Int64, toSlot<Int64>(v), static_cast<double>(v), nullptr};
        }
        case TypeCode::Int32: {
            const int32_t v = static_cast<int32_t>(pickInt(constant));
            return {TypeCode::Int32, toSlot<Int32>(v), static_cast<double>(v), nullptr};
        }
        case TypeCode::Float64: {
            const double v = pickFloat(constant, TypeCode::Float64);
            return {TypeCode::Float64, toSlot<Float64>(v), v, nullptr};
        }
        case TypeCode::Float32: {
            const float v = static_cast<float>(pickFloat(constant, TypeCode::Float32));
            return {TypeCode::Float32, toSlot<Float32>(v), static_cast<double>(v), nullptr};
        }
        case TypeCode::BFloat16:
            return reducedFloat<BFloat16>(TypeCode::BFloat16, constant);
        case TypeCode::Float16:
            return reducedFloat<Float16>(TypeCode::Float16, constant);
        case TypeCode::Bool: {
            const bool v = (rng_() & 1) != 0;
            return {TypeCode::Bool, toSlot<Bool>(v), v ? 1.0 : 0.0, nullptr};
        }
        default:
            throw std::invalid_argument("a parameter of a rule has a type the check cannot make");
        }
    }

    /// A fixed integer sample, for an operand the sampler must choose (an axis) rather than draw.
    Sample fixedInt(const Type *type, int64_t value) {
        if (type->code() == TypeCode::Int32) {
            return {
                TypeCode::Int32,
                toSlot<Int32>(static_cast<int32_t>(value)),
                static_cast<double>(value),
                nullptr};
        }
        return {TypeCode::Int64, toSlot<Int64>(value), static_cast<double>(value), nullptr};
    }

    /// The sample as an argument slot. A scalar keeps its slot; a tensor is an Array made now,
    /// from the bytes of the sample. Call it right before the call that reads the argument: no
    /// allocation may run in between (the Array can move).
    slot_t materialize(Sample &sample) {
        if (sample.tensor == nullptr) {
            return sample.slot;
        }
        const TensorSample &t = *sample.tensor;
        const Type *element   = tensorElementType(t.dtype);
        if (element == nullptr) {
            throw std::invalid_argument(
                "a tensor parameter has an element type the check cannot make");
        }
        auto *arrayType = ArrayType::create(const_cast<Type *>(element));
        Array *array    = Array::create(mm::autoSpace(), arrayType, t.shape, true);
        if (array->byteSize() != t.bytes.size()) {
            throw std::logic_error("a tensor sample and its array have different sizes");
        }
        if (!t.bytes.empty()) {
            std::memcpy(array->dataAs<uint8_t>(), t.bytes.data(), t.bytes.size());
        }
        sample.slot = toSlot(array);
        return sample.slot;
    }

  private:
    /// A sample of one of the two reduced-precision floating types. The drawn value is rounded
    /// once into the element type -- that rounding is the type's own store rounding, the same one
    /// a literal and a written conversion use -- and both the slot the argument is passed in and
    /// the double the check compares are that stored element, never the wider value it was drawn
    /// from. A check that compared the drawn value would be comparing a number the operator never
    /// saw.
    template <typename Half> Sample reducedFloat(TypeCode code, bool constant) {
        const slot_t slot = halfFromFloat<Half>(static_cast<float>(pickFloat(constant, code)));
        return {code, slot, static_cast<double>(halfToFloat<Half>(slot)), nullptr};
    }

    /// A tensor of the type's element type. The shape is the one the type carries; an unknown
    /// rank is a vector of three and an unknown extent is two. A type with a large known shape is
    /// sampled in the same rank at two elements per extent (elementwise laws do not depend on
    /// the extents, and the check stays small).
    Sample tensor(const camel::runtime::fact::TensorShape &shape, bool constant, size_t rankHint) {
        auto sample          = std::make_shared<TensorSample>();
        sample->dtype        = shape.dtype.value_or(TypeCode::Float32);
        const TypeCode dtype = sample->dtype;
        const Type *element  = tensorElementType(dtype);
        if (element == nullptr) {
            throw std::invalid_argument(
                "a tensor parameter has an element type the check cannot make");
        }
        std::vector<std::optional<int64_t>> dims;
        if (shape.dims) {
            dims = *shape.dims;
        } else {
            // The rank comes from the operator's operands (an axis), and rotates through 1, 2 and
            // 3 so that every rule sees a vector, a matrix and a rank-3 tensor in one check.
            const size_t rank = std::clamp<size_t>(rankHint, 1, 4);
            if (rank == 1) {
                dims = {3};
            } else if (rank == 2) {
                dims = {2, 3};
            } else {
                dims = std::vector<std::optional<int64_t>>(rank, 2);
            }
        }
        int64_t elements = 1;
        for (std::optional<int64_t> &extent : dims) {
            // An extent nobody stated (or a negative one) has no size: the sample takes 2.
            if (!extent || *extent < 0) {
                extent = 2;
            }
            elements *= *extent;
        }
        if (elements > 1024) {
            for (std::optional<int64_t> &extent : dims) {
                extent = 2;
            }
            elements = 1;
            for (const std::optional<int64_t> &extent : dims) {
                elements *= *extent;
            }
        }
        sample->shape.clear();
        sample->shape.reserve(dims.size());
        for (const std::optional<int64_t> &extent : dims) {
            // The two loops above gave every extent a size, so each one is engaged here.
            sample->shape.push_back(extent.value());
        }
        switch (dtype) {
        case TypeCode::Float32: {
            // The bytes of a vector of bytes are not aligned for a float: fill a typed buffer and
            // copy it in (the same on the way out, `tensorElement`).
            std::vector<float> values(static_cast<size_t>(elements));
            for (float &value : values) {
                value = static_cast<float>(pickFloat(false, TypeCode::Float32));
            }
            // The measured counterexample for the stable softmax: a vector whose maximum is far
            // from one element. The stable form's `x - max` is then about -27, and rounding the
            // difference (and exp's argument scaling) makes its relative error about 1.9e-6,
            // while the naive form exponentiates values near zero and stays near 7.8e-8. The
            // first rank-1 accuracy tensor is this vector so the rejection is reproducible; the
            // rest of the domain is sampled as before.
            if (!usedFarApartProbe_ && needs_ == camel::core::sem::kRefineAccuracy &&
                values.size() == 3) {
                values             = {-1e-16f, 27.004f, -33.563f};
                usedFarApartProbe_ = true;
            }
            sample->bytes.resize(values.size() * sizeof(float));
            std::memcpy(sample->bytes.data(), values.data(), sample->bytes.size());
            break;
        }
        case TypeCode::BFloat16:
        case TypeCode::Float16: {
            // Two bytes per element, in the element's own bit pattern (camel/core/rtdata/half.h;
            // the tensor module stores these two types the same way). Each element is rounded once
            // into the element type, exactly as a bf16 or f16 literal is.
            sample->bytes.resize(static_cast<size_t>(elements) * 2);
            for (int64_t i = 0; i < elements; ++i) {
                const float drawn   = static_cast<float>(pickFloat(false, dtype));
                const uint16_t bits = dtype == TypeCode::BFloat16
                                          ? halfBitsOfSlot(halfFromFloat<BFloat16>(drawn))
                                          : halfBitsOfSlot(halfFromFloat<Float16>(drawn));
                std::memcpy(sample->bytes.data() + static_cast<size_t>(i) * 2, &bits, 2);
            }
            break;
        }
        case TypeCode::Int64: {
            std::vector<int64_t> values(static_cast<size_t>(elements));
            for (int64_t &value : values) {
                value = pickInt(false);
            }
            sample->bytes.resize(values.size() * sizeof(int64_t));
            std::memcpy(sample->bytes.data(), values.data(), sample->bytes.size());
            break;
        }
        case TypeCode::Bool: {
            sample->bytes.resize(static_cast<size_t>(elements));
            for (int64_t i = 0; i < elements; ++i) {
                sample->bytes[static_cast<size_t>(i)] = (rng_() & 1) != 0 ? 1 : 0;
            }
            break;
        }
        default:
            throw std::invalid_argument(
                "a tensor parameter has an element type the check cannot make");
        }
        Sample result;
        result.code   = shape.dtype.value_or(TypeCode::Float32);
        result.tensor = std::move(sample);
        return result;
    }

    int64_t pickInt(bool constant) {
        static const int64_t edges[] = {
            0,
            1,
            -1,
            2,
            3,
            7,
            -5,
            100,
            255,
            1000,
            -1000,
            std::numeric_limits<int32_t>::max(),
            std::numeric_limits<int32_t>::min()};
        const uint64_t roll = rng_() % 8;
        if (roll < 4) {
            return edges[rng_() % (sizeof(edges) / sizeof(edges[0]))];
        }
        const int64_t range = constant ? 64 : 100000;
        return static_cast<int64_t>(rng_() % (2 * range + 1)) - range;
    }

    double pickFloat(bool constant, TypeCode code) {
        const bool noNans  = (needs_ & camel::core::sem::kNoNans) != 0;
        const bool noInfs  = (needs_ & camel::core::sem::kNoInfs) != 0;
        const bool noZeros = (needs_ & camel::core::sem::kNoSignedZeros) != 0;
        std::vector<double> specials{0.0, 1.0, -1.0, 2.0, -2.0, 0.5, -0.5, 3.0, -3.0, 4.0, 0.1};
        // A special has to be a value of the parameter's own type: 1e300 is finite as a float64
        // and an infinity as a float32, which would smuggle an infinity past `no_infs` and make
        // every float32 rule that assumes finiteness fail its own check. The two reduced-precision
        // types need the same care, one step further: bf16's range is f32's (8 exponent bits) but
        // its largest finite value is 3.3895314e38, so 3.4e38 already rounds to an infinity, and
        // f16's range is 65504, where 1e30 and 1e-300 are an infinity and a zero. Each type's list
        // below is a list of values *of that type*.
        // The accuracy rules are the ones that promise a smaller error over the whole interesting
        // domain, so their sampler includes the overflow, underflow, denormal and near-zero
        // regions. The other rules keep the narrower set: a law like
        // `(x * c) + (y * c) => (x + y) * c` is exact on finite values but not at an overflow, and
        // it does not claim to be.
        const bool accuracy = (needs_ & camel::core::sem::kRefineAccuracy) != 0;
        // An accuracy rule's error is defined on finite values only: NaN and infinity are outside
        // that proposition, so an accuracy sampler does not draw them even when the rule asks for
        // neither `no_nans` nor `no_infs`.
        if (code == TypeCode::Float32 || code == TypeCode::BFloat16) {
            // bf16 has f32's exponent range and one byte of f32's significand: the same regions,
            // with the largest finite value of bf16 instead of f32's for the near-overflow probe.
            specials.push_back(1e-30);
            specials.push_back(1e30);
            specials.push_back(1e-40); // subnormal
            if (accuracy) {
                specials.push_back(code == TypeCode::BFloat16 ? 1e-41 : 1e-45);   // least subnormal
                specials.push_back(code == TypeCode::BFloat16 ? 3.3e38 : 3.4e38); // near overflow
                specials.push_back(100.0); // exp overflows f32 here (e^100 = 2.7e43)
                specials.push_back(-100.0);
                specials.push_back(1000.0);
                specials.push_back(-1000.0);
                specials.push_back(1e-8); // the log(1 + x) near-zero region
                specials.push_back(-1e-8);
                specials.push_back(1e-16);
                specials.push_back(-1e-16);
            }
        } else if (code == TypeCode::Float16) {
            // The whole region of binary16: 65504 is its largest finite value, 6.1035156e-05 its
            // least normal and 5.9604645e-08 its least subnormal.
            specials.push_back(6.1e-5); // the least normal
            specials.push_back(1.0e-6);
            specials.push_back(1.0e-7); // subnormal
            specials.push_back(1.0e-4);
            specials.push_back(1.0e4);
            if (accuracy) {
                specials.push_back(6.0e-8);  // the least subnormal
                specials.push_back(65000.0); // near overflow
                specials.push_back(100.0);
                specials.push_back(-100.0);
                specials.push_back(1000.0);
                specials.push_back(-1000.0);
                specials.push_back(1e-3); // the log(1 + x) near-zero region of this type
                specials.push_back(-1e-3);
            }
        } else {
            specials.push_back(1e-300);
            specials.push_back(1e300);
            specials.push_back(1e-310); // subnormal
            if (accuracy) {
                specials.push_back(1e-320);  // smallest subnormal
                specials.push_back(1.7e308); // near overflow
                specials.push_back(1000.0);
                specials.push_back(-1000.0);
                specials.push_back(1e-16); // the log(1 + x) near-zero region
                specials.push_back(-1e-16);
                specials.push_back(1e-300);
                specials.push_back(-1e-300);
            }
        }
        if (!noZeros) {
            specials.push_back(-0.0);
        }
        // An accuracy rule's error is defined on finite values. Its slots for the infinite and
        // NaN specials hold the type's near-overflow finite value instead: the domain is finite,
        // and keeping the slots (rather than dropping them) leaves the finite sample sequence
        // unchanged.
        const double accuracyEdge = code == TypeCode::Float32    ? 3.4e38
                                    : code == TypeCode::BFloat16 ? 3.3e38
                                    : code == TypeCode::Float16  ? 65000.0
                                                                 : 1.7e308;
        if (!noInfs && !constant) {
            if (accuracy) {
                specials.push_back(accuracyEdge);
                specials.push_back(-accuracyEdge);
            } else {
                specials.push_back(std::numeric_limits<double>::infinity());
                specials.push_back(-std::numeric_limits<double>::infinity());
            }
        }
        if (!noNans && !constant) {
            if (accuracy) {
                specials.push_back(accuracyEdge * 0.5);
            } else {
                specials.push_back(std::numeric_limits<double>::quiet_NaN());
            }
        }
        const uint64_t roll = rng_() % 8;
        if (roll < 3) {
            return specials[rng_() % specials.size()];
        }
        if (constant) {
            // A coefficient a law reads is normally a value its element type holds exactly, and
            // the guards of the coefficient laws are about those values. Small integers are exact
            // in every element type; the inexact specials above still reach the guards.
            return static_cast<double>(static_cast<int64_t>(rng_() % 129) - 64);
        }
        const double range = 1000.0;
        return (static_cast<double>(rng_() % 2000001) / 1000000.0 - 1.0) * range;
    }

    std::mt19937_64 rng_;
    bool usedFarApartProbe_ = false;
    camel::core::sem::PermissionMask needs_;
};

/// Whether two float results agree: NaN agrees with NaN, and otherwise bit for bit when the rule
/// needs no permission, or within the numeric contract below when it does. `element` is the
/// element type the two values are of (`f32`, `f64`, `bf16` or `f16`): it decides both the bit
/// pattern an exact comparison compares and the epsilon a bounded one is measured in, so a
/// reduced-precision instance is never judged with f32's tolerance. `needs` decides what an exact
/// comparison looks at: `no_signed_zeros` says a zero's sign is not observable, so the two zeros
/// are one bit pattern under it, where a rule without the licence has the sign as part of its bits.
bool agreeFloat(
    double x, double y, TypeCode element, const camel::core::sem::RewriteErrorBound &bound,
    double scale, camel::core::sem::PermissionMask needs) {
    if (std::isnan(x) || std::isnan(y)) {
        return std::isnan(x) && std::isnan(y);
    }
    if (!bound.checkable) {
        return true; // no contract to compare against (reported as unchecked)
    }
    if (bound.ulps == 0.0 && bound.relative == 0.0) {
        if ((needs & camel::core::sem::kNoSignedZeros) != 0 && x == 0.0 && y == 0.0) {
            return true;
        }
        // A bf16 or an f16 widens to its f32 exactly (camel/core/rtdata/half.h), so comparing the
        // widened f32 bits compares the two-byte patterns: the two paths are one comparison.
        return element == TypeCode::Float64
                   ? std::bit_cast<uint64_t>(x) == std::bit_cast<uint64_t>(y)
                   : std::bit_cast<uint32_t>(static_cast<float>(x)) ==
                             std::bit_cast<uint32_t>(static_cast<float>(y)) &&
                         std::signbit(x) == std::signbit(y);
    }
    if (std::isinf(x) || std::isinf(y)) {
        return x == y;
    }
    const double eps       = camel::core::sem::elementEpsilon(element);
    const double magnitude = std::abs(x) + std::abs(y) + scale;
    // The smallest subnormal: a rounding in the subnormal range is absolute, not relative.
    const double smallest = smallestSubnormalOf(element);
    const double allowed  = (bound.ulps * eps + bound.relative) * magnitude + bound.ulps * smallest;
    return std::abs(x - y) <= allowed;
}

/// One element of a tensor sample, as a double (the bytes of a sample are not aligned for the
/// element type).
double tensorElement(const TensorSample &t, size_t at) {
    return elementOfBytes(t.dtype, t.bytes.data() + at * elementBytesOf(t.dtype));
}

/// Whether two tensor results agree elementwise (the scalar rule above, per element): a NaN agrees
/// with a NaN, an exact rule compares bits (a signed zero included), a permission-bound rule uses
/// its bound per element. Every floating element type is compared elementwise, the reduced
/// precision ones included, so an instance at `bf16` is measured with bf16's epsilon and not with
/// a byte comparison (which would fail a legal rounding) nor with f32's (which would call an
/// illegal one equal).
bool agreeTensor(
    const TensorSample &a, const TensorSample &b, const camel::core::sem::RewriteErrorBound &bound,
    double scale, camel::core::sem::PermissionMask needs) {
    if (a.dtype != b.dtype || a.shape != b.shape || a.bytes.size() != b.bytes.size()) {
        return false;
    }
    if (!isFloatingScalar(a.dtype)) {
        return a.bytes == b.bytes;
    }
    const size_t elementBytes = elementBytesOf(a.dtype);
    const size_t count        = elementBytes == 0 ? 0 : a.bytes.size() / elementBytes;
    for (size_t i = 0; i < count; ++i) {
        if (!agreeFloat(tensorElement(a, i), tensorElement(b, i), a.dtype, bound, scale, needs)) {
            return false;
        }
    }
    return true;
}

/// Whether two results agree: bit for bit when the rule needs no permission (a NaN is a NaN),
/// otherwise within the numeric contract of the rule's permissions and the operators' declared
/// bounds (camel/core/operator_semantics.h, rewriteErrorBound). `needs` is the rule's licences: an
/// exact comparison reads the sign of a zero only when `no_signed_zeros` is not one of them.
bool agree(
    const Sample &a, const Sample &b, const camel::core::sem::RewriteErrorBound &bound,
    double scale, camel::core::sem::PermissionMask needs) {
    if (a.tensor != nullptr || b.tensor != nullptr) {
        return a.tensor != nullptr && b.tensor != nullptr &&
               agreeTensor(*a.tensor, *b.tensor, bound, scale, needs);
    }
    if (isFloatingScalar(a.code)) {
        return agreeFloat(a.asDouble, b.asDouble, a.code, bound, scale, needs);
    }
    if (a.code == TypeCode::Int32) {
        return fromSlot<Int32>(a.slot) == fromSlot<Int32>(b.slot);
    }
    return a.slot == b.slot;
}

// ---- the proposition of a `reassociate` / `contract` rule ------------------------------------
//
// The rule corrects what these rules are
// checked against. `reassociate` licenses a different rounding, and a different rounding may differ
// from the written one by far more than one rounding step when the expression cancels -- the right
// side is then the *more* accurate one -- so "the two sides differ by less than a rounding bound"
// is not the proposition. The proposition is the two halves the rule gives it: real equality on
// the finite values, and IEEE equality, bit for bit, on the values the real model does not have
// (NaN, the infinities, a signed zero) -- unless the rule asked for `no_nans` / `no_infs` /
// `no_signed_zeros`, which narrow its domain.
//
// The finite half is compared where the real value is: both sides are evaluated in the reference's
// precision and the comparison is made there, never one element-type result against another. The
// contract that remains is the rule's own -- a rule whose syntax rounds (`x * (c1 + c2)` folds
// `c1 + c2` in the element type, one rounding the permission covers) may differ by that rounding --
// but the cancellation that inflates two element-type results is not part of the comparison any
// more, which is the whole of the correction: at `x = 1e+30` the library's `tensor_combine_mixed`
// has two element-type results 27 ulps apart and one real value.
//
// The method needs the reference, so it applies to the element types the reference reads; a rule
// whose fragment the reference cannot evaluate falls back to the element type's own comparison,
// so a `reassociate` rule outside the fragment is not
// refuted for the check's own limitation.

/// Whether the element type is one the higher-precision reference can evaluate: the values
/// `tensorOfSample` reads and the operators of the reference's fragment are declared for.
bool realComparable(TypeCode code) {
    return code == TypeCode::Float32 || code == TypeCode::Float64;
}

/// Whether two real values are the same number under the rule's numeric contract: the comparison
/// the element type's own results get (`agreeFloat`), applied to the values the reference
/// computed. The contract stays the rule's -- a rule whose own syntax rounds (`c1 + c2` folded in
/// the element type is one rounding the permission covers) may differ by that rounding -- but the
/// cancellation that inflates two element-type results is not in the comparison at all.
bool refScalarsAgree(
    const WideReal &x, const WideReal &y, bool single,
    const camel::core::sem::RewriteErrorBound &bound, double scale) {
    if (x.isNaN() || y.isNaN()) {
        return x.isNaN() && y.isNaN();
    }
    if (!bound.checkable) {
        return true; // no contract to compare against (reported as unchecked)
    }
    if (bound.ulps == 0.0 && bound.relative == 0.0) {
        return x == y;
    }
    if (x.isInf() || y.isInf()) {
        return x == y;
    }
    const TypeCode element   = single ? TypeCode::Float32 : TypeCode::Float64;
    const double eps         = camel::core::sem::elementEpsilon(element);
    const WideReal magnitude = wideAbs(x) + wideAbs(y) + WideReal(scale);
    // The smallest subnormal: a rounding in the subnormal range is absolute, not relative.
    const WideReal smallest(smallestSubnormalOf(element));
    const WideReal allowed =
        WideReal(bound.ulps * eps + bound.relative) * magnitude + WideReal(bound.ulps) * smallest;
    return wideAbs(x - y) <= allowed;
}

/// Whether two reference values are the same number, elementwise for tensors.
bool refValuesAgree(
    const RefValue &a, const RefValue &b, bool single,
    const camel::core::sem::RewriteErrorBound &bound, double scale) {
    if (a.tensor != b.tensor) {
        return false;
    }
    if (!a.tensor) {
        return refScalarsAgree(a.scalar, b.scalar, single, bound, scale);
    }
    if (a.t.shape != b.t.shape || a.t.values.size() != b.t.values.size()) {
        return false;
    }
    for (size_t i = 0; i < a.t.values.size(); ++i) {
        if (!refScalarsAgree(a.t.values[i], b.t.values[i], single, bound, scale)) {
            return false;
        }
    }
    return true;
}

/// Whether the two natives are both zeros of different sign: a special value the element type's own
/// bits decide and the real model does not have. A zero against a nonzero is not this case -- an
/// underflowed zero and a subnormal are both roundings of one real value, and the licence covers
/// the path that lost the value.
bool zeroSignsDiffer(const Sample &a, const Sample &b) {
    if (a.tensor != nullptr || b.tensor != nullptr) {
        if (a.tensor == nullptr || b.tensor == nullptr) {
            return false;
        }
        if (a.tensor->dtype != TypeCode::Float32 || b.tensor->dtype != TypeCode::Float32 ||
            a.tensor->shape != b.tensor->shape ||
            a.tensor->bytes.size() != b.tensor->bytes.size()) {
            return false;
        }
        const size_t count = a.tensor->bytes.size() / sizeof(float);
        for (size_t i = 0; i < count; ++i) {
            const double x = tensorElement(*a.tensor, i);
            const double y = tensorElement(*b.tensor, i);
            if (x == 0.0 && y == 0.0 && std::signbit(x) != std::signbit(y)) {
                return true;
            }
        }
        return false;
    }
    if (a.code != TypeCode::Float32 && a.code != TypeCode::Float64) {
        return false;
    }
    return a.asDouble == 0.0 && b.asDouble == 0.0 &&
           std::signbit(a.asDouble) != std::signbit(b.asDouble);
}

/// Whether a licence of the rule puts this point outside the domain the rule claims. A rule that
/// asks for `no_infs` or `no_nans` assumes that no value is an infinity or a NaN, the intermediate
/// results of its own sides included (design principles 8.2), so a point where a step of either
/// side produces one is not a counterexample to it: the check leaves that point out instead of
/// refusing the rule with it. Both sides are evaluated in the element type they are written in, so
/// a step that leaves the type's range reads as the infinity it becomes there. One side the
/// reference cannot read is not evidence about the licence and does not keep a point the other side
/// puts outside it; when neither side can be read the caller judges the point as it did before.
bool outsideLicensedDomain(
    const camel::runtime::GCGraph &leftGraph, const camel::runtime::GCGraph &rightGraph,
    const std::vector<Sample> &values, TypeCode element, camel::core::sem::PermissionMask needs) {
    const bool noInfs = (needs & camel::core::sem::kNoInfs) != 0;
    const bool noNans = (needs & camel::core::sem::kNoNans) != 0;
    if (!noInfs && !noNans) {
        return false;
    }
    bool infinity = false;
    bool nan      = false;
    bool readOne  = false;
    for (const auto *side : {&leftGraph, &rightGraph}) {
        if (side->normPorts().size() > values.size()) {
            continue; // the two sides do not take the same arguments
        }
        try {
            RefEvaluator reference(*side, values, element);
            reference.eval(side->exitNodeRef());
            readOne  = true;
            infinity = infinity || reference.stepWasInfinite();
            nan      = nan || reference.stepWasNaN();
        } catch (const std::exception &) {
            // A side the reference cannot read is not evidence about the licence: the other side
            // still is.
        }
    }
    if (!readOne) {
        return false; // no side could be read: the caller's own comparison stands
    }
    return (noInfs && infinity) || (noNans && nan);
}

/// What the check found when it compared two values under the proposition of a `reassociate` /
/// `contract` rule.
struct RealComparison {
    /// Whether the two values agree under that proposition (meaningless when `compared` is false).
    bool agree = true;
    /// True when the higher-precision reference decided the comparison. False when the rule's
    /// method does not apply to this rule -- its proposition is not real equality, or its element
    /// type is not one the reference reads -- or when the reference cannot evaluate a side; the
    /// caller then compares the two element-type values as it did before.
    bool compared = false;
    /// True when a licence of the rule puts this point outside the domain the rule claims, so the
    /// point is not a counterexample and the caller leaves it out of the comparison.
    bool outsideDomain = false;
    /// Which half of the proposition failed, for the row's line.
    std::string why;
};

/// The comparison the rule gives a rule of this proposition: real equality on the finite values,
/// bit for bit on a special value. `leftGraph` and `rightGraph` are the two sides over the same
/// arguments (`values`), and `leftValue` / `rightValue` the two element-type results the VM made of
/// them -- the special half is read off those, the finite half off the reference.
RealComparison propositionComparison(
    const std::string &proposition, const camel::runtime::GCGraph &leftGraph,
    const camel::runtime::GCGraph &rightGraph, const std::vector<Sample> &values,
    const Sample &leftValue, const Sample &rightValue, camel::core::sem::PermissionMask needs,
    const camel::core::sem::RewriteErrorBound &bound, double scale) {
    RealComparison result;
    if (outsideLicensedDomain(leftGraph, rightGraph, values, elementCodeOf(leftValue), needs)) {
        result.outsideDomain = true;
        return result;
    }
    if (proposition != kPropositionRealEquality || !realComparable(elementCodeOf(leftValue)) ||
        leftGraph.normPorts().size() != rightGraph.normPorts().size()) {
        return result;
    }
    RefValue referenceLeft, referenceRight;
    try {
        referenceLeft  = realValueOf(leftGraph, values);
        referenceRight = realValueOf(rightGraph, values);
    } catch (const std::exception &) {
        return result; // the reference cannot read this fragment: the element type's own comparison
    }
    result.compared = true;
    // A side whose native value is a NaN or an infinity where the real model has a finite value is
    // not a rounding of that value: there the proposition is the IEEE half, and `agree` with no
    // numeric contract is exactly that comparison (a NaN agrees with a NaN, the bits otherwise).
    const bool special = refSampleError(leftValue, referenceLeft).isInf() ||
                         refSampleError(rightValue, referenceRight).isInf();
    if (special) {
        result.agree = agree(leftValue, rightValue, {}, 1.0, needs);
        result.why   = "a special value is not the same bit for bit";
        return result;
    }
    if ((needs & camel::core::sem::kNoSignedZeros) == 0 && zeroSignsDiffer(leftValue, rightValue)) {
        result.agree = false;
        result.why   = "a zero of the other sign is a different bit pattern";
        return result;
    }
    result.agree = refValuesAgree(
        referenceLeft,
        referenceRight,
        elementCodeOf(leftValue) == TypeCode::Float32,
        bound,
        scale);
    result.why = "the real values differ by more than the permission's rounding";
    return result;
}

std::string sampleText(const Sample &s) {
    if (s.tensor != nullptr) {
        const TensorSample &t = *s.tensor;
        std::string text      = std::format("tensor<{}>", typeCodeToString(t.dtype));
        text += " [";
        for (size_t i = 0; i < t.shape.size(); ++i) {
            text += (i == 0 ? "" : ", ") + std::to_string(t.shape[i]);
        }
        text += "] {";
        const size_t count = t.bytes.size() / elementBytesOf(t.dtype);
        const size_t shown = std::min<size_t>(count, 8);
        for (size_t i = 0; i < shown; ++i) {
            if (i != 0) {
                text += ", ";
            }
            switch (t.dtype) {
            case TypeCode::Float32:
                // A NaN's text carries no sign (design principles 8.1,
                // docs/design/operators/floating.cn.md 7): `withoutNaNSign` is what every path that
                // formats a number through a library applies first, and this one prints a value of
                // the language like any other.
                text += std::format(
                    "{}",
                    camel::utils::withoutNaNSign(static_cast<float>(tensorElement(t, i))));
                break;
            case TypeCode::Float64:
                text += std::format("{}", camel::utils::withoutNaNSign(tensorElement(t, i)));
                break;
            case TypeCode::Int64:
                text += std::to_string(static_cast<int64_t>(tensorElement(t, i)));
                break;
            case TypeCode::BFloat16:
            case TypeCode::Float16:
                // The text of the element is the element type's own (design principles 8.7): the
                // shortest digits that read back as the same bf16 or f16, not the f32 text of the
                // value it widens to.
                text += halfTextOf(t, i);
                break;
            default:
                text += t.bytes[i] != 0 ? "true" : "false";
                break;
            }
        }
        if (count > shown) {
            text += ", ...";
        }
        return text + "}";
    }
    switch (s.code) {
    case TypeCode::Int64:
        return std::to_string(fromSlot<Int64>(s.slot));
    case TypeCode::Int32:
        return std::to_string(fromSlot<Int32>(s.slot));
    case TypeCode::Bool:
        return fromSlot<Bool>(s.slot) ? "true" : "false";
    case TypeCode::BFloat16:
        return halfText(BFloat16::fromBits(halfBitsOfSlot(s.slot)));
    case TypeCode::Float16:
        return halfText(Float16::fromBits(halfBitsOfSlot(s.slot)));
    default:
        return std::format("{}", camel::utils::withoutNaNSign(s.asDouble));
    }
}

Sample resultOf(camel::execute::CallResult result, const Type *type) {
    if (camel::runtime::fact::shapeOfType(type)) {
        auto *array   = fromSlot<Array *>(result.slot());
        auto tensor   = std::make_shared<TensorSample>();
        tensor->dtype = array->dtype();
        tensor->shape.assign(array->shape(), array->shape() + array->rank());
        if (array->byteSize() != 0) {
            array->requireHostElements("rewrite result");
            array             = fromSlot<Array *>(result.slot());
            const auto *bytes = array->dataAs<uint8_t>();
            tensor->bytes.assign(bytes, bytes + array->byteSize());
        }
        Sample sample;
        sample.code   = type->code();
        sample.slot   = result.slot();
        sample.tensor = std::move(tensor);
        return sample;
    }
    const slot_t slot = result.slot();
    switch (type->code()) {
    case TypeCode::Int64:
        return {TypeCode::Int64, slot, static_cast<double>(fromSlot<Int64>(slot)), nullptr};
    case TypeCode::Int32:
        return {TypeCode::Int32, slot, static_cast<double>(fromSlot<Int32>(slot)), nullptr};
    case TypeCode::Float32:
        return {TypeCode::Float32, slot, static_cast<double>(fromSlot<Float32>(slot)), nullptr};
    case TypeCode::Float64:
        return {TypeCode::Float64, slot, fromSlot<Float64>(slot), nullptr};
    case TypeCode::BFloat16:
        // The slot holds the two bytes of the format; the value the check compares is the f32 it
        // widens to, exactly (camel/core/rtdata/half.h).
        return {
            TypeCode::BFloat16,
            slot,
            static_cast<double>(halfToFloat<BFloat16>(slot)),
            nullptr};
    case TypeCode::Float16:
        return {TypeCode::Float16, slot, static_cast<double>(halfToFloat<Float16>(slot)), nullptr};
    default:
        return {type->code(), slot, fromSlot<Bool>(slot) ? 1.0 : 0.0, nullptr};
    }
}

/// Counts the operators of a function graph (the steps that round).
size_t stepsOf(const camel::runtime::GCGraph &graph) {
    size_t steps = 0;
    for (camel::runtime::gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        steps += graph.node(ref)->kind == camel::runtime::GCNodeKind::Oper ? 1 : 0;
    }
    return steps;
}

/// The ulps the operators of one side declare between them (operator_semantics.h, stepUlps).
double declaredUlpsOf(const camel::runtime::GCGraph &graph) {
    const auto &table = camel::core::OperatorTable::instance();
    double ulps       = 0.0;
    for (camel::runtime::gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const camel::runtime::GCNode *node = graph.node(ref);
        if (node->kind != camel::runtime::GCNodeKind::Oper || !node->hasPayload()) {
            continue;
        }
        const camel::core::sem::OperatorSemantics *declared =
            table.semantics(graph.nodeBodyAs<camel::runtime::GCOperBody>(ref)->oper);
        ulps += camel::core::sem::stepUlps(
            declared != nullptr ? declared->numeric : camel::core::sem::NumericSemantics{});
    }
    return ulps;
}

/// The index of `ref` among the graph's form ports, the function's parameters. A port list is the
/// graph's shape, so it is asked of the graph's face.
std::optional<size_t>
portIndexIn(const camel::graph::GraphView &graph, camel::runtime::gc_node_ref_t ref) {
    const std::vector<camel::graph::NodeRef> ports = graph.ports(camel::graph::PortGroup::Normal);
    for (size_t i = 0; i < ports.size(); ++i) {
        if (ports[i] == ref) {
            return i;
        }
    }
    return std::nullopt;
}

/// Whether the operator takes an axis operand at index 1 (2 for the gradient form). The check
/// reads the operator's own declaration, not the rule's parameter names, so it knows which
/// integer operand is an axis and can give the tensor a rank the axis fits.
bool takesAxisAt(std::string_view uri, size_t &index) {
    if (uri == "tensor:sum_axis" || uri == "tensor:mean_axis" || uri == "tensor:max_axis" ||
        uri == "tensor:min_axis" || uri == "tensor:argmax_axis" || uri == "tensor:argmin_axis" ||
        uri == "tensor:softmax" || uri == "tensor:log_softmax") {
        index = 1;
        return true;
    }
    if (uri == "tensor:softmax_grad") {
        index = 2;
        return true;
    }
    return false;
}

/// Marks the parameters the rule's own operators use as an axis. An axis parameter is sampled
/// from the valid range of its tensor's rank -- a negative axis is not in that range -- and the
/// tensor's rank is `axis + 1` at least.
std::vector<uint8_t> axisPortsOf(const camel::runtime::GCGraph &graph) {
    std::vector<uint8_t> marks(graph.normPorts().size(), 0);
    for (camel::runtime::gc_node_ref_t ref = 0; ref < graph.nodeCount(); ++ref) {
        const camel::runtime::GCNode *node = graph.node(ref);
        if (node->kind != camel::runtime::GCNodeKind::Oper || !node->hasPayload()) {
            continue;
        }
        const std::string_view uri = graph.nodeBodyAs<camel::runtime::GCOperBody>(ref)->uri();
        size_t index               = 0;
        if (!takesAxisAt(uri, index)) {
            continue;
        }
        const auto inputs = camel::runtime::kernelArgumentsOf(graph, ref).norm;
        if (index >= inputs.size()) {
            continue;
        }
        if (const auto port = portIndexIn(graph.view(), inputs[index])) {
            marks[*port] = 1;
        }
    }
    return marks;
}

/// The smallest rank a tensor parameter carries in its type, if the type states one.
std::optional<size_t> knownRankOf(const Type *type) {
    const auto shape = camel::runtime::fact::shapeOfType(type);
    if (!shape || !shape->dims) {
        return std::nullopt;
    }
    return shape->dims->size();
}

/// The `const` parameters of a rule as the bit mask a rule object keeps them in: a rule source
/// carries one byte per parameter.
uint64_t constMaskOf(const camel::runtime::RuleSource &source) {
    uint64_t mask = 0;
    for (size_t i = 0; i < source.constParams.size() && i < 64; ++i) {
        if (source.constParams[i] != 0) {
            mask |= (uint64_t{1} << i);
        }
    }
    return mask;
}

/// One rule of the check's list, whatever it came from: an ordinary rule, or one instance of a
/// generic law (`add_zero<i32>`), whose two sides, condition and permissions are the ones the
/// instance's graphs carry. `samples` random instances of its two sides (random constants for the
/// const parameters, random values for the others) must agree, and the engine must fire the rule on
/// its own left side and agree too. A rule that asks for `refine_accuracy` is compared by its error
/// against a higher-precision reference instead, sample by sample, and the worst error ratio is
/// reported. `stream` picks the samples; the caller derives it from the rule's identity, not from
/// its place in the array.
///
/// The rows this appends are the verdict table `check` answers
/// (docs/design/testing/checking.cn.md 2): the verdict, what it is about, and the
/// evidence or the reason it is what it is. With no solver in the build a rule
/// whose two sides agree on every sample is `sampled`, never `proved`: the check compared samples,
/// and `proved` is reserved for a licence's proposition being established.
void checkOneRule(
    Context &ctx, const camel::runtime::Program *program, const camel::runtime::RuleSource &source,
    int64_t samples, uint64_t stream, std::string_view instance, std::vector<CheckRow> &rows) {
    // The table has a column for the rule and a column for the instance, so the rule's own name is
    // the law's name without the type tuple the instance adds: the engine names an instance
    // `int_add_zero<int>`, and the row says `int_add_zero` and `int` (the rendering puts them back
    // together, so the name a reader sees is the one the engine, `explain` and the old report use).
    std::string ruleName             = source.name;
    const std::string instanceSuffix = std::format("<{}>", instance);
    if (!instance.empty() && ruleName.ends_with(instanceSuffix)) {
        ruleName.resize(ruleName.size() - instanceSuffix.size());
    }
    const std::string proposition                = propositionOf(source.needs);
    const bool conditional                       = source.when != nullptr;
    const camel::core::sem::PermissionMask needs = source.needs;
    // What the translation layer made of this rule's two sides
    // (docs/design/testing/checking.cn.md 2). The sides are read once, here: the same
    // two sides are the rule's own graphs, whatever the instance. A rule the
    // layer cannot translate is `sampled` with the reason written in the coverage column.
    const std::string coverage = camel::verify::translate(source).column();
    const auto addRow          = [&](std::string_view verdict,
                                     std::string evidence,
                                     std::string reason,
                                     std::string detail) {
        CheckRow row;
        row.rule        = ruleName;
        row.instance    = std::string(instance);
        row.verdict     = std::string(verdict);
        row.proposition = proposition;
        row.evidence    = std::move(evidence);
        row.reason      = std::move(reason);
        row.detail      = std::move(detail);
        row.coverage    = coverage;
        rows.push_back(std::move(row));
    };
    const uint64_t constParams             = constMaskOf(source);
    const auto *lhsGraph                   = source.lhs;
    const auto *rhsGraph                   = source.rhs;
    const auto *lhsType                    = lhsGraph->funcType();
    const size_t params                    = lhsType->normTypesCount();
    const Type *resultType                 = lhsType->exitType();
    const size_t steps                     = stepsOf(*lhsGraph) + stepsOf(*rhsGraph);
    const double declaredUlps              = declaredUlpsOf(*lhsGraph) + declaredUlpsOf(*rhsGraph);
    // The bound is the numeric contract of the permissions the rule needs, read together
    // with the operators' declarations (not one uniform rounding bound).
    const camel::core::sem::RewriteErrorBound bound =
        camel::core::sem::rewriteErrorBound(needs, steps, declaredUlps);
    const bool accuracy = (needs & camel::core::sem::kRefineAccuracy) != 0;
    // The rule's own operators say which integer parameters are axes. The rank of an
    // otherwise unshaped tensor follows the axis it is reduced over, and rotates through 1,
    // 2 and 3 so that a vector, a matrix and a rank-3 tensor are all sampled.
    std::vector<uint8_t> axisPorts          = axisPortsOf(*lhsGraph);
    const std::vector<uint8_t> rhsAxisPorts = axisPortsOf(*rhsGraph);
    for (size_t i = 0; i < axisPorts.size() && i < rhsAxisPorts.size(); ++i) {
        axisPorts[i] = static_cast<uint8_t>(axisPorts[i] | rhsAxisPorts[i]);
    }
    std::optional<size_t> knownRank;
    for (size_t i = 0; i < params; ++i) {
        if (const auto rank = knownRankOf(lhsType->normTypeAt(i))) {
            knownRank = knownRank ? std::min(*knownRank, *rank) : *rank;
        }
    }
    Sampler sampler(stream, needs);
    const auto drawValues = [&](int64_t sampleIndex) {
        std::vector<Sample> drawn(params);
        int64_t maxAxis = -1;
        for (size_t i = 0; i < params; ++i) {
            if (i >= axisPorts.size() || axisPorts[i] == 0) {
                continue;
            }
            // The axis is an operand, not a free constant: cycle through the positions a vector, a
            // matrix and a rank-3 tensor have, and stop at the last position of a rank the rule
            // states. A tensor whose rank is not stated here is only known to have the first
            // position, so that is the one drawn; a negative axis is not a position and is never
            // drawn.
            static constexpr int64_t kAxisCycle[] = {0, 1, 2};
            int64_t axis                          = 0;
            if (knownRank && *knownRank > 0) {
                axis = std::min<int64_t>(
                    kAxisCycle[sampleIndex % 3],
                    static_cast<int64_t>(*knownRank) - 1);
            }
            drawn[i] = sampler.fixedInt(lhsType->normTypeAt(i), axis);
            maxAxis  = std::max(maxAxis, axis);
        }
        const size_t rankHint = std::max<size_t>(
            static_cast<size_t>(1 + (sampleIndex % 3)),
            static_cast<size_t>(maxAxis + 1));
        for (size_t i = 0; i < params; ++i) {
            if (i < axisPorts.size() && axisPorts[i] != 0) {
                continue;
            }
            const bool isConst = i < 64 && ((constParams >> i) & 1) != 0;
            drawn[i]           = sampler.value(lhsType->normTypeAt(i), isConst, rankHint);
        }
        return drawn;
    };
    NodeVMRunner vm(ctx.shared_from_this());
    // What went wrong, in the shape a row wants it: the `detail` line, the `evidence` the verdict
    // rests on ("counterexample" when a value is the witness, "none" when nothing could be
    // compared), and the `reason` the rule has written apart from the verdict.
    std::string failure;
    std::string failureEvidence;
    std::string failureReason;
    /// The condition was asked on the samples and held on none of them (`sampled`, not `refuted`).
    bool conditionNeverHeld = false;
    double worstRatio = 0.0;
    // Samples whose reference is not finite are outside the comparison domain: the direct and
    // engine comparison functions each report them as skipped, and the row says how many there
    // were rather than letting them read as samples that were measured and agreed.
    size_t skippedDirect = 0;
    size_t skippedEngine = 0;
    std::set<std::vector<int64_t>> shapesSeen;
    std::set<int64_t> axesSeen;
    if (!bound.checkable) {
        // `nondeterministic` has no numeric contract: there is nothing to compare against, so
        // nothing was examined. The verdict stays `sampled` -- the three words are closed -- but
        // the reason is written in its own column and is never left out, so a reader cannot take
        // this `sampled` for one that sampled.
        addRow(kVerdictSampled, "none", "no numeric bound", "");
        return;
    }
    // A condition is part of the equation: the two sides need not agree on values the
    // condition rejects, and the tool cannot ask the condition about sampled values. Such a
    // rule is checked by the engine path below only.
    for (int64_t sample = 0; !conditional && sample < samples && failure.empty(); ++sample) {
        std::vector<Sample> values = drawValues(sample);
        std::vector<slot_t> args;
        double scale = 1.0;
        for (size_t i = 0; i < values.size(); ++i) {
            scale = std::max(scale, std::abs(values[i].asDouble) + 1.0);
            if (values[i].tensor != nullptr) {
                shapesSeen.insert(values[i].tensor->shape);
            }
            if (i < axisPorts.size() && axisPorts[i] != 0) {
                axesSeen.insert(static_cast<int64_t>(values[i].asDouble));
            }
        }
        // A tensor argument is an Array: it is made right before the call that reads it, so no
        // allocation can move it in between (and the call below is a safepoint).
        const auto fillArgs = [&] {
            args.resize(values.size());
            for (size_t i = 0; i < values.size(); ++i) {
                args[i] = sampler.materialize(values[i]);
            }
        };
        fillArgs();
        const Sample left = resultOf(
            vm.callGraph(program, const_cast<camel::runtime::GCGraph *>(lhsGraph), args),
            resultType);
        fillArgs();
        const Sample right = resultOf(
            vm.callGraph(program, const_cast<camel::runtime::GCGraph *>(rhsGraph), args),
            resultType);
        if (accuracy) {
            const AccuracyResult checked = compareAgainstReference(
                *lhsGraph,
                *rhsGraph,
                values,
                left,
                right,
                elementCodeOf(left));
            if (checked.skipped) {
                ++skippedDirect;
                continue;
            }
            worstRatio = std::max(worstRatio, checked.ratio);
            if (!checked.ok) {
                std::string at;
                for (size_t i = 0; i < values.size(); ++i) {
                    at += (i == 0 ? "" : ", ") + sampleText(values[i]);
                }
                if (checked.referenceAvailable) {
                    // The reference says the right side is worse on this sample: the error bound
                    // the permission asks for is false here, which is a counterexample, not a
                    // missing comparison.
                    failureEvidence = "counterexample";
                    failure         = std::format(
                        "the right side is worse at ({}): its error {:.6g} exceeds the left "
                        "side's {:.6g} (ratio {:.6g})",
                        at,
                        checked.rightError.toDouble(),
                        checked.leftError.toDouble(),
                        checked.ratio);
                } else {
                    // Nothing could be compared: the rule is outside what the check can examine,
                    // and the rule has that said out loud rather than reported as a failure.
                    failureEvidence = "none";
                    failureReason   = checked.reason;
                    failure         = std::format("the check cannot examine this rule at ({})", at);
                }
            }
        } else {
            const double sampleScale  = std::min(scale * scale, std::numeric_limits<double>::max());
            const RealComparison real = propositionComparison(
                proposition,
                *lhsGraph,
                *rhsGraph,
                values,
                left,
                right,
                needs,
                bound,
                sampleScale);
            if (real.outsideDomain) {
                continue; // a licence of the rule leaves this point outside what it claims
            }
            const bool holds =
                real.compared ? real.agree : agree(left, right, bound, sampleScale, needs);
            if (!holds) {
                std::string at;
                for (size_t i = 0; i < values.size(); ++i) {
                    at += (i == 0 ? "" : ", ") + sampleText(values[i]);
                }
                failureEvidence = "counterexample";
                failure         = real.compared ? std::format(
                                                      "the two sides differ at ({}): {} and {} ({})",
                                                      at,
                                                      sampleText(left),
                                                      sampleText(right),
                                                      real.why)
                                                : std::format(
                                                      "the two sides differ at ({}): {} and {}",
                                                      at,
                                                      sampleText(left),
                                                      sampleText(right));
            }
        }
    }
    // The engine applies the rule to the left side with a drawn value standing for every scalar
    // parameter: a `const` one because the pattern matches a constant only there, and an ordinary
    // one because the condition is asked about the values the pattern matched and a bare port has
    // no value to ask about (`nonnegative(x)` on a port reads no value and the condition's fact
    // falls back to false, so no instance is ever rewritten). It must fire, and the function it
    // gives must agree too.
    size_t fired = 0, tried = 0;
    // What the condition answered over the instances. Two ways of not firing are different
    // faults -- the samples (or the condition) never met it, or it held and the engine still
    // rewrote nothing -- and the counts are what tells them apart in the report.
    size_t heldInstances      = 0; // instances the condition admitted
    size_t heldWithoutRewrite = 0; // of those, the ones the engine rewrote nothing on
    if (failure.empty()) {
        auto compiled            = camel::runtime::compileRule(ctx, source);
        camel::runtime::Rule one = std::move(compiled.front());
        one.twoWay               = false;
        const camel::core::sem::NumericPolicy policy{needs, true};
        // A condition selects its instances: a rule whose condition accepts few constants
        // needs more draws before it can be seen firing.
        const int64_t instances = std::min<int64_t>(samples, conditional ? 64 : 8);
        for (int64_t instance = 0; instance < instances && failure.empty(); ++instance) {
            ++tried;
            std::vector<Sample> consts;
            // A session over the left side alone: its result is a program of its own, the
            // program the rule is in is left as it is.
            camel::runtime::RuntimeGraphDraftSession session(
                ctx.shared_from_this(),
                program,
                const_cast<camel::runtime::GCGraph *>(lhsGraph));
            session.setKeepValueHeldFunctions(true);
            // A condition is Camel code, and so is a safepoint (see `saturate`): the draft this
            // session opens must keep its static values relocatable until the commit reads it, and
            // the condition below runs while it is open.
            camel::runtime::RuntimeGraphDraftSession::RootScope draftRoots(session);
            auto &transaction = session.edit(const_cast<camel::runtime::GCGraph *>(lhsGraph));
            auto &draft       = transaction.edit();
            const std::vector<camel::runtime::gc_node_ref_t> ports(
                draft.normPorts().begin(),
                draft.normPorts().end());
            std::vector<slot_t> args;
            std::vector<Sample> values = drawValues(instance);
            // Where the sample stands in the graph: the node of the parameter's drawn value, which
            // is what the condition is asked about (see below).
            std::vector<camel::runtime::gc_node_ref_t> sampleNodes(
                params,
                camel::runtime::kInvalidNodeRef);
            double scale = 1.0;
            for (size_t i = 0; i < params; ++i) {
                const bool isConst = i < 64 && ((constParams >> i) & 1) != 0;
                Type *type         = lhsType->normTypeAt(i);
                scale              = std::max(scale, std::abs(values[i].asDouble) + 1.0);
                // A tensor argument is an Array the call makes, so it does not stand in the graph;
                // every scalar does, `const` or not (see above).
                if (isConst || values[i].tensor == nullptr) {
                    const auto constant = draft.materializeStaticValue(values[i].slot, type);
                    draft.replaceAllValueUses(ports[i], constant);
                    sampleNodes[i] = constant;
                }
            }
            camel::runtime::DraftWritings writings(transaction, policy);
            // The condition is asked about the sample itself: each of its parameters is the node
            // the sample's value has in the graph, so the question is the one the engine would ask
            // at a match -- which is what says whether this sample is an instance of the law at
            // all.
            bool held = false;
            if (one.when) {
                const camel::runtime::Match match{
                    writings,
                    camel::runtime::kInvalidNodeRef,
                    sampleNodes,
                    camel::runtime::MatchRemainder{}};
                held = one.when(match);
            }
            const auto stats = writings.rewrite(std::span<const camel::runtime::Rule>(&one, 1));
            if (conditional) {
                if (!held) {
                    // The sample is not an instance of the law: the two sides say nothing about it
                    // and nothing is compared there.
                    continue;
                }
                ++heldInstances;
            }
            if (stats.applied == 0) {
                if (conditional) {
                    // The condition held and the engine still rewrote nothing: the count of those
                    // is what the report names after the loop.
                    ++heldWithoutRewrite;
                }
                continue;
            }
            ++fired;
            const camel::runtime::Program *rewritten = session.commit();
            const auto fillArgs                      = [&] {
                args.resize(values.size());
                for (size_t i = 0; i < values.size(); ++i) {
                    args[i] = sampler.materialize(values[i]);
                }
            };
            fillArgs();
            const Sample before = resultOf(
                vm.callGraph(program, const_cast<camel::runtime::GCGraph *>(lhsGraph), args),
                resultType);
            fillArgs();
            const Sample after = resultOf(
                vm.callGraph(rewritten, rewritten->graph(lhsGraph->id()), args),
                resultType);
            if (accuracy) {
                const AccuracyResult checked = compareBeforeAfter(
                    *lhsGraph,
                    *rewritten->graph(lhsGraph->id()),
                    values,
                    before,
                    after,
                    elementCodeOf(before));
                if (checked.skipped) {
                    ++skippedEngine;
                    continue;
                }
                worstRatio = std::max(worstRatio, checked.ratio);
                if (!checked.ok) {
                    std::string at;
                    for (const Sample &value : values) {
                        at += (at.empty() ? "" : ", ") + sampleText(value);
                    }
                    if (checked.referenceAvailable) {
                        failureEvidence = "counterexample";
                        failure         = std::format(
                            "the rewritten left side is less accurate at ({}): its error {:.6g} "
                            "exceeds the original's {:.6g} (ratio {:.6g})",
                            at,
                            checked.rightError.toDouble(),
                            checked.leftError.toDouble(),
                            checked.ratio);
                    } else {
                        failureEvidence = "none";
                        failureReason   = checked.reason;
                        failure =
                            std::format("the check cannot examine the rewritten side at ({})", at);
                    }
                }
            } else {
                const double sampleScale =
                    std::min(scale * scale, std::numeric_limits<double>::max());
                const RealComparison real = propositionComparison(
                    proposition,
                    *lhsGraph,
                    *rewritten->graph(lhsGraph->id()),
                    values,
                    before,
                    after,
                    needs,
                    bound,
                    sampleScale);
                if (real.outsideDomain) {
                    continue; // a licence of the rule leaves this point outside what it claims
                }
                const bool holds =
                    real.compared ? real.agree : agree(before, after, bound, sampleScale, needs);
                if (!holds) {
                    std::string at;
                    for (const Sample &value : values) {
                        at += (at.empty() ? "" : ", ") + sampleText(value);
                    }
                    failureEvidence = "counterexample";
                    failure         = real.compared
                                          ? std::format(
                                                "the rewritten left side differs at ({}): {} and {} ({})",
                                                at,
                                                sampleText(before),
                                                sampleText(after),
                                                real.why)
                                          : std::format(
                                                "the rewritten left side differs at ({}): {} and {} "
                                                "(bound {} ulps, {} relative, scale {})",
                                                at,
                                                sampleText(before),
                                                sampleText(after),
                                                bound.ulps,
                                                bound.relative,
                                                scale * scale);
                }
            }
        }
        if (failure.empty() && fired == 0) {
            if (conditional && heldInstances > 0) {
                // The condition held on samples whose values the engine had in hand and the engine
                // still rewrote nothing there: the rule or the matcher is what to look at, so the
                // verdict is `refuted`, and the sentence names the samples it is about.
                failureEvidence = "none";
                failureReason   = std::format(
                    "the condition held on {} of the {} samples and the rule was not rewritten "
                    "there",
                    heldWithoutRewrite,
                    heldInstances);
                failure = std::format(
                    "the rule did not fire on the {} samples where its condition held",
                    heldWithoutRewrite);
            } else if (conditional) {
                // The condition said no on every sample, so no value was ever compared: that is
                // not a counterexample to the equation and not a fault of the rule -- the samples
                // or the condition are what to look at. It is `sampled` with that reason, never
                // `refuted`.
                conditionNeverHeld = true;
            } else {
                // The engine never applied the rule to its own left side. That is not a
                // counterexample to the equation -- no values were compared -- so the evidence is
                // `none` and the reason says what happened; the verdict is still `refuted`,
                // because a rule the engine cannot fire on its own left side must not pass a
                // check that guards the library.
                failureEvidence = "none";
                failureReason =
                    std::format("the rule never fired on its own left side in {} tries", tried);
                failure = "the rule never fired on its own left side";
            }
        }
    }
    // A conditional rule is credited with the samples its condition met: a sample the condition
    // rejects is not an instance of the law, and saying `fired 0 of 64` about the ones it never
    // admitted would read as a fault of the rule.
    const size_t admitted = conditional ? heldInstances : tried;
    if (!failure.empty()) {
        addRow(kVerdictRefuted, failureEvidence, failureReason, failure);
    } else if (conditionNeverHeld) {
        addRow(
            kVerdictSampled,
            std::format("samples {}", samples),
            std::format("the condition never held on any of the {} samples", tried),
            "");
    } else if (accuracy) {
        std::string shapesText;
        for (const auto &shape : shapesSeen) {
            shapesText += shapesText.empty() ? "" : " ";
            shapesText += "[";
            for (size_t i = 0; i < shape.size(); ++i) {
                shapesText += (i == 0 ? "" : ", ") + std::to_string(shape[i]);
            }
            shapesText += "]";
        }
        std::string axesText;
        for (int64_t axis : axesSeen) {
            axesText += axesText.empty() ? "" : " ";
            axesText += std::to_string(axis);
        }
        const std::string ratio =
            std::isinf(worstRatio) ? "inf" : std::format("{:.3g}", worstRatio);
        std::string detail =
            std::format("worst error ratio {}, fired {} of {}", ratio, fired, admitted);
        if (!shapesText.empty()) {
            detail += ", shapes " + shapesText;
        }
        if (!axesText.empty()) {
            detail += ", axes " + axesText;
        }
        if (skippedDirect + skippedEngine > 0) {
            detail += std::format(
                ", skipped {} sample(s) whose reference is not finite ({} direct, {} engine)",
                skippedDirect + skippedEngine,
                skippedDirect,
                skippedEngine);
        }
        addRow(kVerdictSampled, std::format("samples {}", samples), "", detail);
    } else if (conditional) {
        // The values were compared where the condition held: the engine path rewrote the left
        // side on those samples, and the function it gave was called and compared there. The
        // detail says how many of the samples the condition admitted were rewritten, and how many
        // of the drawn samples it admitted at all, so a reader can tell a condition that selects
        // few samples from one that selects none.
        addRow(
            kVerdictSampled,
            std::format("samples {}", samples),
            "",
            std::format("fired {} of {} admitted", fired, admitted));
    } else {
        addRow(
            kVerdictSampled,
            std::format("samples {}", samples),
            "",
            std::format("fired {} of {}", fired, tried));
    }
}

/// The instances of one generic rule, checked one by one.
///
/// The candidate tuples are the product of the types the operator groups registered
/// (`camel::runtime::ruleInstanceTypes`) over the rule's type parameters, each tuple filtered by
/// the rule's condition at the type level: a tuple the condition rejects is not an instance of the
/// law and says nothing. A tuple the pattern cannot be written for is not an instance either, and
/// is quiet as well; `why_not` is where that reason is read. An instance that was made but whose
/// values the check cannot draw is `sampled` with that reason: that is the one place where the
/// check covers less than the law says, and the reason column is where the rule has it written.
void checkGenericRule(
    Context &ctx, RuleObject &rule, int64_t samples, uint64_t seed,
    const std::vector<Type *> &programTypes, std::vector<CheckRow> &rows) {
    // The rule is a value of the program being checked, and the collector moves it: building an
    // instance below collects. The id and the name are copied here, while the reference this
    // function was given still names the object; every other read of the rule is made through the
    // handle, which the collector keeps up to date.
    const uint64_t ruleId = rule.ruleId();
    const std::string name(rule.name());
    auto root = std::make_shared<mm::RootHandle>(
        mm::autoSpace(),
        &rule,
        RuleType::get(),
        "rewrite.checkGenericRule");
    const auto live  = [&]() { return root->getAs<RuleObject>(); };
    const auto whole = [&](const std::string &reason) {
        CheckRow row;
        row.rule        = name;
        row.verdict     = kVerdictSampled;
        row.proposition = propositionOf(live()->needs());
        row.evidence    = "none";
        row.reason      = reason;
        // No two sides were built, so there is nothing the translation layer could read.
        row.coverage = camel::verify::uncoveredColumn(
            "the check did not build the rule's two sides: " + reason);
        rows.push_back(std::move(row));
    };
    GenericRuleEntry *entry = camel::runtime::genericRuleEntry(ctx, ruleId);
    if (entry == nullptr) {
        whole("its templates are not in this context");
        return;
    }
    const size_t arity = entry->typeParams.size();
    if (arity == 0 && entry->withParams.empty()) {
        whole("its head declares no type parameter, so it has no instance to make");
        return;
    }
    // A rule of no type parameters is instantiated at the empty tuple, once per value it was bound
    // to: what its instances are made at is the pair (type tuple, values), and the values are the
    // rule value's own (design principles 7.4, 7.5).
    // The types the operator groups registered, and then the types a program the call was given
    // has: a call that leaves the
    // parameter out reads its null and the candidate set is the registered types alone, which is
    // every reading the check had before the parameter existed.
    std::vector<Type *> universe = camel::runtime::ruleInstanceTypes(ctx);
    for (Type *type : programTypes) {
        const bool known = std::any_of(universe.begin(), universe.end(), [&](const Type *seen) {
            return seen == type || seen->equals(type);
        });
        if (!known) {
            universe.push_back(type);
        }
    }
    if (universe.empty()) {
        whole("no operator group registered a type to instantiate it at");
        return;
    }
    // Every tuple of the product the condition admits, in the order the types were registered (the
    // first type parameter varies fastest, as a counter does). The condition is asked before
    // anything is instantiated: a rejected tuple costs one compile-time question. The whole
    // product is walked; a product too large to enumerate is stopped and reported, never sampled
    // down to a subset.
    constexpr size_t kMaxCheckTuples = 1'000'000;
    size_t product                   = 1;
    for (size_t i = 0; i < arity; ++i) {
        if (universe.size() != 0 &&
            product > std::numeric_limits<size_t>::max() / universe.size()) {
            throw camel::runtime::RuleCompileError(
                std::format(
                    "Rule '{}' asks the check for more than {} type tuples at arity {} over {} "
                    "types; the check stops instead of walking a sampled subset",
                    name,
                    kMaxCheckTuples,
                    arity,
                    universe.size()));
        }
        product *= universe.size();
        if (product > kMaxCheckTuples) {
            throw camel::runtime::RuleCompileError(
                std::format(
                    "Rule '{}' asks the check for {} type tuples (arity {} over {} types); the "
                    "check stops instead of walking a sampled subset",
                    name,
                    product,
                    arity,
                    universe.size()));
        }
    }
    std::vector<std::vector<Type *>> tuples;
    for (size_t n = 0; n < product; ++n) {
        std::vector<Type *> tuple(arity);
        size_t rest = n;
        for (size_t i = 0; i < arity; ++i) {
            tuple[i] = universe[rest % universe.size()];
            rest /= universe.size();
        }
        std::string why;
        if (camel::runtime::ruleConditionAt(ctx, ruleId, tuple, why) == RuleConditionAt::Fails) {
            continue;
        }
        tuples.push_back(std::move(tuple));
    }
    for (const std::vector<Type *> &tuple : tuples) {
        const size_t place =
            camel::runtime::genericRuleInstance(ctx, nullptr, ruleId, tuple, rule.withValues());
        // Making an instance builds a body and encodes graphs: the instance is read again, after
        // it. A check runs nothing, so it asks for the unexecuted instance (no program).
        const GenericRuleInstance *found =
            camel::runtime::genericRuleInstanceAt(ctx, nullptr, ruleId, place);
        if (found == nullptr || !found->made) {
            continue;
        }
        const GenericRuleInstance &instance = *found;
        const std::string instanceName      = std::format("{}<{}>", name, instance.typeText);
        const auto *lhsType                 = instance.lhs->funcType();
        // The seed follows the instance's identity, not its place in the array the caller passed.
        const uint64_t stream = sampleStreamOf(seed, instanceName);
        Sampler probe(stream, live()->needs());
        std::string cannot;
        for (size_t i = 0; i < lhsType->normTypesCount(); ++i) {
            const Type *parameter = lhsType->normTypeAt(i);
            if (!probe.canDraw(parameter)) {
                cannot = parameter->toString();
                break;
            }
        }
        // The rule source is built before the sampler is asked anything: the translation layer
        // reads the same two sides, and its answer belongs on the row even when no value could be
        // made.
        std::shared_ptr<WhenCall> call;
        if (instance.when != nullptr) {
            call              = std::make_shared<WhenCall>();
            call->pool        = std::make_shared<WhenPool>(ctx);
            call->program     = instance.program;
            call->graph       = instance.when;
            call->own         = instanceWhenParams(instance);
            call->arity       = instance.whenArity;
            call->constParams = instanceConstPorts(*live(), instance);
            call->paramPorts  = instance.paramPorts;
            call->name        = instanceName;
        }
        const RuleObject &currentRule           = *live();
        const camel::runtime::RuleSource source = instanceOf(currentRule, 1, instance, call);
        if (!cannot.empty()) {
            CheckRow row;
            row.rule        = name;
            row.instance    = instance.typeText;
            row.verdict     = kVerdictSampled;
            row.proposition = propositionOf(rule.needs());
            row.evidence    = "none";
            row.reason      = std::format("the check cannot make a value of type '{}'", cannot);
            row.coverage    = camel::verify::translate(source).column();
            rows.push_back(std::move(row));
            continue;
        }
        checkOneRule(ctx, instance.program, source, samples, stream, instance.typeText, rows);
    }
}

/// The text of the verdict words of a row, in the order of the enum `Verdict` the module declares,
/// and the propositions in the order of `Proposition`.
constexpr const char *kVerdictWords[] = {
    camel::rewritemod::kVerdictProved,
    camel::rewritemod::kVerdictRefuted,
    camel::rewritemod::kVerdictSampled};
constexpr const char *kPropositionWords[] = {
    camel::rewritemod::kPropositionEquality,
    camel::rewritemod::kPropositionRealEquality,
    camel::rewritemod::kPropositionErrorBound};

/// The report `check` answers: the struct `CheckReport { rows: CheckRow[] }` the module declares
/// (stdlib/rewrite.cml), built against the type of the call's result, whose field types and field
/// order are the declaration's. The values of the enums are their variants in declaration order.
slot_t reportValue(Type *reportType, const std::vector<CheckRow> &rows) {
    // Nothing is allocated between the first object and the last that could move another.
    mm::NoCollectionScope noCollection;
    const auto *report   = static_cast<const StructType *>(reportType);
    const auto *rowsType = static_cast<const ArrayType *>(report->typeAt(0));
    Array *array         = Array::create(mm::autoSpace(), rows.size());
    const auto index     = [](const char *const *words, size_t count, const std::string &word) {
        for (size_t k = 0; k < count; ++k) {
            if (word == words[k]) {
                return static_cast<uint32_t>(k);
            }
        }
        return static_cast<uint32_t>(count - 1);
    };
    for (size_t i = 0; i < rows.size(); ++i) {
        const CheckRow &row = rows[i];
        Struct *out         = Struct::create(8, mm::autoSpace());
        out->set(0, toSlot(String::from(row.rule, mm::autoSpace())));
        out->set(1, toSlot(String::from(row.instance, mm::autoSpace())));
        out->set(
            2,
            toSlot(Variant::create(index(kVerdictWords, 3, row.verdict), 0, mm::autoSpace())));
        out->set(
            3,
            toSlot(
                Variant::create(index(kPropositionWords, 3, row.proposition), 0, mm::autoSpace())));
        out->set(4, toSlot(String::from(row.evidence, mm::autoSpace())));
        out->set(5, toSlot(String::from(row.reason, mm::autoSpace())));
        out->set(6, toSlot(String::from(row.coverage, mm::autoSpace())));
        out->set(7, toSlot(String::from(row.detail, mm::autoSpace())));
        array->set<Object *>(i, out, rowsType);
    }
    Struct *out = Struct::create(1, mm::autoSpace());
    out->set(0, toSlot(array));
    return toSlot(out);
}

/// The rows of a report value, as text: what `reportValue` put into it.
std::vector<CheckRow> rowsOfReport(const Struct *report) {
    std::vector<CheckRow> rows;
    const auto *array = fromSlot<const Array *>(report->slotAt(0));
    for (size_t i = 0; i < array->size(); ++i) {
        const auto *out = array->get<const Struct *>(i);
        const auto text = [&](size_t field) {
            return fromSlot<const String *>(out->slotAt(field))->toString();
        };
        CheckRow row;
        row.rule               = text(0);
        row.instance           = text(1);
        const auto verdict     = fromSlot<const Variant *>(out->slotAt(2))->tag();
        const auto proposition = fromSlot<const Variant *>(out->slotAt(3))->tag();
        row.verdict            = kVerdictWords[verdict < 3 ? verdict : 2];
        row.proposition        = kPropositionWords[proposition < 3 ? proposition : 0];
        row.evidence           = text(4);
        row.reason             = text(5);
        row.coverage           = text(6);
        row.detail             = text(7);
        rows.push_back(std::move(row));
    }
    return rows;
}

/// `check(rules, samples, seed)`: for every rule, `samples` random instances (random constants
/// for the const parameters, random values for the others) of its two sides, which must agree.
/// A rule that asks for `refine_accuracy` is compared by its error against a higher-precision
/// reference instead, sample by sample, and the worst error ratio is reported.
/// A generic rule is checked once per instance its condition admits over the types the operator
/// groups registered.
///
/// It answers a `CheckReport` (docs/design/testing/checking.cn.md 2): the verdict
/// table, one row per rule or per instance of a generic law, each row carrying the rule, the
/// instance, the verdict, what the verdict is about and the evidence or the reason. The verdict is
/// published by `check` and the text output is the fixed rendering of that table, which is what a
/// reader reads.
slot_t checkRules(ArgsView &with, ArgsView &norm, Context &ctx, bool over) {
    // `samples` and `seed` are the whole `with` list of both overloads of `check`, in that order:
    // the two declarations name each `with` position the same way, which is what lets a named
    // argument (`check<samples: 1000>`) mean one position in the overload set at all. Read by that
    // layout, not by counting back from the end.
    const int64_t samples = std::max<int64_t>(1, with.get<Int64>(0));
    const uint64_t seed   = static_cast<uint64_t>(with.get<Int64>(1));
    // The program the check is about, or none: `check` alone takes no function and has no types of
    // its own to add. It is the second ordinary argument of `check_over` (the declaration keeps it
    // out of the `with` list so that both overloads name each `with` position the same way), so the
    // kernel reads it there and not from `with`.
    std::vector<Type *> programTypes;
    if (over) {
        // `over: f`: the values of the function `f` have types of their own to add.
        if (norm.size() > 1) {
            if (const ::Function *given = norm.get<::Function *>(1); given != nullptr) {
                if (const camel::runtime::Program *owner = ownerOf(ctx, given); owner != nullptr) {
                    programTypes = programValueTypes(*owner);
                }
            }
        }
    }
    std::vector<CheckRow> rows;
    const size_t count = norm.get<Array *>(0)->size();
    for (size_t index = 0; index < count; ++index) {
        // The array moves when a function runs: it is read again each time.
        RuleObject *made = norm.arrayValue(0)->get<RuleObject *>(index);
        if (made->ruleId() != 0) {
            // A generic rule has no two sides of its own: it is checked once per instance its
            // condition admits over the types the operator groups registered. The index is not
            // passed: the seed of a rule follows its identity, not its place in this array.
            checkGenericRule(ctx, *made, samples, seed, programTypes, rows);
            continue;
        }
        // A condition is read again from the rule object after every call, so the object is
        // rooted while the check runs.
        std::shared_ptr<HeldRule> ruleRoot;
        std::shared_ptr<WhenCall> call;
        if (made->when() != nullptr) {
            ruleRoot   = std::make_shared<HeldRule>(made, "rewrite.checkRule");
            call       = std::make_shared<WhenCall>();
            call->rule = ruleRoot;
            call->pool = std::make_shared<WhenPool>(ctx);
        }
        const RuleObject *rule = ruleRoot ? ruleRoot->getAs<RuleObject>() : made;
        // The rule object is read now and not again: a function runs below, and objects move.
        const camel::runtime::Program *ruleOwner = ownerOf(ctx, rule->lhs());
        camel::runtime::ProgramHold ruleOwnerHold(ctx, ruleOwner);
        const camel::runtime::RuleSource source = sourceOf(*rule, 1, call, ruleOwner);
        // The seed follows the rule's own name.
        checkOneRule(
            ctx,
            ruleOwnerHold.get(),
            source,
            samples,
            sampleStreamOf(seed, std::string_view(source.name)),
            "",
            rows);
    }
    return reportValue(norm.resultType(), rows);
}

/// `rules->check<samples, seed>`.
slot_t checkKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return checkRules(with, norm, ctx, false);
}

/// `rules->check<over, samples, seed>`: the rules are also checked at the types of `over`.
slot_t checkOverKernel(ArgsView &with, ArgsView &norm, Context &ctx) {
    return checkRules(with, norm, ctx, true);
}

/// The report's fixed rendering, as a string: for a caller that wants the text as a value (to
/// compare it, to store it, or to hand it to something that reads strings).
slot_t checkTextKernel(ArgsView &, ArgsView &norm, Context &) {
    const auto text = renderRows(rowsOfReport(norm.get<const Struct *>(0)));
    return toSlot(String::from(text, mm::autoSpace()));
}

class RewriteExecutor final : public Executor {
  public:
    explicit RewriteExecutor(context_ptr_t ctx) : Executor(std::move(ctx), kernels()) {}

  private:
    static std::unordered_map<std::string, operator_t> kernels() {
        return {
            {"rule", ruleKernel},
            {"rule_when", ruleWhenKernel},
            {"rule_generic", genericRuleKernel},
            {"name", nameKernel},
            {"two_way", twoWayKernel},
            {"needs", needsKernel},
            {"consts", constsKernel},
            {"rewrite", rewriteKernel},
            {"matches", matchesKernel},
            {"apply", applyKernel},
            {"run", runKernel},
            {"explain", explainKernel},
            {"explain_all", explainAllKernel},
            {"why_not", whyNotKernel},
            {"saturate", saturateKernel},
            {"extract", extractKernel},
            {"check", checkKernel},
            {"check_over", checkOverKernel},
            {"check_text", checkTextKernel},
            {"fact", camel::rewritemod::factKernel},
        };
    }
};

class RewriteModule final : public BuiltinModule {
  public:
    explicit RewriteModule(context_ptr_t ctx) : BuiltinModule("rewrite", std::move(ctx)) {
        camel::core::type::registerNativeType("rewrite", "Rule", RuleType::get());
        camel::core::type::registerNativeType("rewrite", "Proof", ProofType::get());
        // The declared coverage of the translation layer is a value of the module, read as a
        // name (`coverage_table`), not called.
        exportValue(
            Reference("coverage_table"),
            std::make_shared<camel::core::data::StringData>(camel::verify::coverageTable()));
        // The rule makers (`__rule`, `__rule_when`, `__rule_generic`) are declared in
        // `stdlib/rewrite.cml` like the other callable operators; the compiler writes their calls.
        // `__fact` (rewrite design 7.5): the compiled form of a `fact` declaration. Its arity is
        // 8 + w + k + 3n: the name, the fact's type arguments (empty for a fact whose head declares
        // none), the five functions the fact is made of (initial, join, meet, widen, narrow), the
        // number w of `with` arguments the query was written with, those arguments, the k nodes the
        // query was written on (one, `n`, in the one-value form), then for each case its pattern
        // function, its fact function and the mask of its `const` parameters.
        exportEntity(
            "__fact",
            OperatorGroup::create(
                "__fact",
                {{"rewrite:fact",
                  DynamicFuncTypeResolver::create(
                      {{0, {}}, {-1, {}}},
                      "(name: string, types: string, initial: F, join: F, meet: F, widen: F, "
                      "narrow: F, withCount: int, ...) => T",
                      [](const type_vec_t &, const type_vec_t &norm) -> std::optional<Type *> {
                          if (norm.size() < 9 || norm[0]->code() != TypeCode::String ||
                              norm[1]->code() != TypeCode::String) {
                              return std::nullopt;
                          }
                          for (size_t i = 2; i < 7; ++i) {
                              if (norm[i]->code() != TypeCode::Function) {
                                  return std::nullopt;
                              }
                          }
                          if (norm[7]->code() != TypeCode::Int64) {
                              return std::nullopt;
                          }
                          // The cases follow the queried nodes as triples that begin with a
                          // function. A `with` argument is a compile-time value and a queried
                          // node is a node, so neither begins one.
                          size_t at = 8;
                          while (at < norm.size() && norm[at]->code() != TypeCode::Function) {
                              ++at;
                          }
                          if (at >= norm.size() || (norm.size() - at) % 3 != 0) {
                              return std::nullopt;
                          }
                          for (size_t i = at; i < norm.size(); i += 3) {
                              if (norm[i]->code() != TypeCode::Function ||
                                  norm[i + 1]->code() != TypeCode::Function ||
                                  norm[i + 2]->code() != TypeCode::Int64) {
                                  return std::nullopt;
                              }
                          }
                          const auto *initial = static_cast<const FunctionType *>(norm[2]);
                          if (initial->exitType() == nullptr) {
                              return std::nullopt;
                          }
                          return initial->exitType();
                      })}}));
        // The callable operators (`rewrite`, `saturate`, `extract`, `check`, `run`, the four rule
        // readers and the three rule makers) are declared in `stdlib/rewrite.cml`; the
        // declarations are the one source of their signatures, so the module exports none of them
        // itself.
    }

    bool load() override {
        if (loaded_)
            return true;
        ::camel::registrations::rewrite::installExecutorFactories(context_);
        // The readers are pure, and so is what builds a rule: making a rule value changes nothing
        // outside the program. The makers and `fact` are declared below with the fact that
        // keeps a pass from folding them, which is a different question from the effect.
        camel::core::OperatorTable::instance().declare(
            "rewrite",
            {{"name", true},
             {"two_way", true},
             {"needs", true},
             {"consts", true},
             {"rewrite", false},
             {"matches", false},
             {"apply", false},
             {"run", false},
             {"explain", true},
             {"explain_all", true},
             {"why_not", false},
             {"saturate", false},
             {"extract", false},
             {"check", false},
             {"check_over", false},
             {"check_text", true},
             {"fact", true}});
        // What builds a rule and what compiles a fact declaration has no effect on anything
        // outside the program: the rule value it makes is the program's own, and the facts a
        // fact declaration installs are the declaration's. What is true of them is that a pass
        // may not fold them away: the value of a rule holds the functions of its sides, which a
        // static area does not trace, and a fact declaration's facts are installed where the
        // program writes the declaration.
        camel::core::OperatorTable::instance().declareUnfoldable(
            "rewrite",
            {"rule", "rule_when", "rule_generic", "fact"});
        // What the operators that read a graph touch: the graph module's readonly `graph` resource,
        // read and never written. It is the resource `graph.cml` declares and the graph module's
        // own queries name as `graph::graph`, so the read of a rewrite operator and the read of a
        // query are one resource, ordered together.
        // `saturate` reads the graphs of the rules'
        // two sides and of the function it is applied to, and hands back a new function value --
        // the graph it read is an immutable value, so no clause writes it. `check` reads the same
        // graphs and answers a report, writing nothing. The rules arrive as a `Rule[]` value in an
        // argument and are not a resource, so no access names them. Its random sampling takes a
        // fixed stream: the samples of a rule are drawn from `seed` (default 0) and the rule's own
        // identity (`sampleStreamOf`), so the operators read no generator and no clock.
        //
        // The four that apply a rule set rather than examine it read the same thing: `rewrite` and
        // `run` match the rules against the graph of the function they are handed and answer the
        // graph they built (`rewriteKernel`, `runKernel`); `why_not` reads the node of the program
        // a run produced and compares it with the run's (`whyNotKernel`); `check_over` reads the
        // types of the function it is given (`checkRules` with `over`). None writes a graph, a
        // file or the console, and none reads a clock: the sampling stream is the rule's own.
        {
            using camel::core::sem::AccessMode;
            using camel::core::sem::ambientAccess;
            using camel::core::sem::operandAccess;
            using camel::core::sem::ResourceClass;
            camel::core::sem::ResourceSpec readsGraph;
            readsGraph.accesses = {ambientAccess(
                "graph::graph",
                AccessMode::Read,
                camel::core::sem::ResourceModifiers{.readonly = true})};
            // `matches` reads the draft of its graph; `apply` writes the draft the node belongs to.
            // Both bind the draft their handle names, the way the graph's query and edit operators
            // do.
            camel::core::sem::ResourceSpec readsDraft;
            readsDraft.accesses = {
                operandAccess(ResourceClass::Handle, 0, AccessMode::Read, "graph::draft")};
            camel::core::sem::ResourceSpec editsDraft;
            editsDraft.accesses = {operandAccess(
                ResourceClass::Handle,
                0,
                AccessMode::ReadModifyWrite,
                "graph::draft")};
            camel::core::OperatorTable::instance().declareResources(
                "rewrite",
                {{"saturate", readsGraph},
                 {"check", readsGraph},
                 {"extract", readsGraph},
                 {"rewrite", readsGraph},
                 {"matches", readsDraft},
                 {"apply", editsDraft},
                 {"run", readsGraph},
                 {"why_not", readsGraph},
                 {"check_over", readsGraph}});
        }
        // The pass of the module: the kernel is registered when the module loads, by the table
        // generated from the macros under this directory, and its declaration is
        // `stdlib/rewrite.cml` (`extract`, `with <cost: ...>`), which is where its parameters
        // and its documentation come from.
        ::camel::pass_kernels::rewrite::installAll();
        loaded_ = true;
        return true;
    }
};

} // namespace

// The module's own pass kernel, registered by the table its load entry walks (design 3.6: a
// module's kernels are the module's to register, and nothing registers while the library loads).
CAMEL_PASS_KERNEL(
    rewriteExtractKernel, "rewrite:extract",
    [](const camel::core::context::context_ptr_t &ctx, const PassArgs &args) {
        return std::make_unique<ExtractPass>(ctx, args.getFunction("cost"));
    });

extern "C" Module *camel_module_create_rewrite(Context *ctx) {
    return new RewriteModule(ctx->shared_from_this());
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(rewrite, "rewrite", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<RewriteExecutor>(ctx);
});
