// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The state module: an explicit mutable reference, as a handle the core provides.
 *
 * A reference is one box a handle points at (design principles 3.3, "handle types"). `ref` makes a
 * box and answers a handle to it; `get` reads the content; `set` writes it; `fetch_add`,
 * `set_if_null` and `compare_and_set` read and write it in one access. (`update` is not here: it is
 * a function written in Camel in state.cml, a `get` and a `set`.) The six are operators of this
 * module, so what each touches is declared
 * where the operator contract declares it
 * (`OperatorTable::declareResources`, principle 8.8) and not by a body the scheduler cannot see:
 *
 *   ref                     allocates one handle (`state::Ref`), result fresh
 *   get(r)                  reads the resource the handle value names
 *   set(r, v)               write of it (the handle itself is not replaced: the box is)
 *   fetch_add(r, n)         read-modify-write of it, one access
 *   set_if_null(r, v)       read-modify-write of it, one access
 *   compare_and_set(r, e, v) read-modify-write of it, one access
 *
 * One resource per value follows from those two declarations together: a handle names its
 * resource, and a `ref` call's result is fresh, so two references made in one body are two
 * resources and no order edge joins the operations on one to the operations on the other. Two
 * operations on one reference keep the order they are written in, because they reach one value.
 *
 * The storage is the kernel's `Ref` box (`camel/core/rtdata/ref.h`). The handle is a value, so a
 * copy of it retains the box; the box goes when the last handle does. Nothing in this module frees
 * a box by hand.
 */

#include "camel/core/operator_table.h"

#include "camel/core/context/context.h"
#include "camel/core/module/builtin.h"
#include "camel/core/operator_traits.h"
#include "camel/core/resource_semantics.h"
#include "camel/core/rtdata/func.h"
#include "camel/core/rtdata/ref.h"
#include "camel/core/type/native.h"
#include "camel/core/type/ref.h"
#include "camel/execute/executor.h"
#include "camel/execute/function_call.h"
#include "camel/utils/assert.h"

#include "registrations.gen.h"
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

using namespace camel::core::context;
using namespace camel::core::module;
using camel::core::OperatorTable;
using camel::core::rtdata::RefBox;

namespace camel::statemod {

namespace {

namespace mm  = camel::core::mm;
namespace err = camel::core::error;

/// The box a handle points at. The handle is the `Ref` value itself: a pointer to the kernel's
/// box, whose content is traced and counted, and whose release walks the content's count down.
///
/// The check below guards an invariant rather than diagnosing the program (design principles
/// 3.6): the operand of a `state:` operator is a `Ref`, and only a `Ref` reaches this box; a null
/// slot means the type-checked operand list and the runtime arguments parted company.
RefBox &boxOf(ArgsView &norm, size_t index) {
    auto *box = norm.get<RefBox *>(index);
    GUARD(
        box != nullptr,
        "a `state:` operand the type says is a `Ref` is not a reference value at run time");
    return *box;
}

/// `ref(v)`: a new box holding `v`, and a handle to it. The result is fresh, which is what makes
/// two references two resources (resources.h, `ResultAlias`).
slot_t refKernel(ArgsView &, ArgsView &norm, Context &) {
    auto *box = RefBox::createAt(
        std::source_location::current(),
        camel::rt::detail::valueAllocator(),
        norm.type(0),
        norm.slot(0));
    return rtdata::toSlot(box);
}

/// `get(r)`: the content of the box `r` points at. An operator's result owns a reference of its
/// own (the execution plan gives it back at its last use), so a content that carries a count is
/// retained for the answer; the box keeps the reference that holds it.
slot_t getKernel(ArgsView &, ArgsView &norm, Context &) {
    RefBox &box        = boxOf(norm, 0);
    const slot_t value = box.get();
    if (box.contentType() != nullptr && box.contentType()->isGCTraced()) {
        box.retainChild(rtdata::fromSlot<camel::core::rtdata::Object *>(value), box.contentType());
    }
    return value;
}

/// `set(r, v)`: write `v` into the box, and answer `v`. The box retains `v` for its content, and
/// the answer is a reference of the operator's own result. Keep both: the caller's base is given
/// back at the use that passed `v`, not handed to the box.
slot_t setKernel(ArgsView &, ArgsView &norm, Context &) {
    const slot_t value = norm.slot(1);
    RefBox &box        = boxOf(norm, 0);
    box.set(value);
    if (box.contentType() != nullptr && box.contentType()->isGCTraced()) {
        box.retainChild(rtdata::fromSlot<camel::core::rtdata::Object *>(value), box.contentType());
    }
    return value;
}

/// `fetch_add(r, n)`: add `n` to the content, and answer the content from before the add.
slot_t fetchAddKernel(ArgsView &, ArgsView &norm, Context &) {
    return boxOf(norm, 0).fetchAdd(norm.slot(1));
}

/// `set_if_null(r, v)`: write `v` when the content is null, and answer whether it wrote.
slot_t setIfNullKernel(ArgsView &, ArgsView &norm, Context &) {
    return rtdata::toSlot<rtdata::Bool>(boxOf(norm, 0).setIfNull(norm.slot(1)));
}

/// `compare_and_set(r, expected, new)`: write `new` when the content equals `expected`, and answer
/// whether it wrote.
slot_t compareAndSetKernel(ArgsView &, ArgsView &norm, Context &) {
    return rtdata::toSlot<rtdata::Bool>(boxOf(norm, 0).compareAndSet(norm.slot(1), norm.slot(2)));
}

class StateExecutor final : public Executor {
  public:
    explicit StateExecutor(context_ptr_t ctx) : Executor(std::move(ctx), kernels()) {}

  private:
    static std::unordered_map<std::string, operator_t> kernels() {
        return {
            {"ref", refKernel},
            {"get", getKernel},
            {"set", setKernel},
            {"fetch_add", fetchAddKernel},
            {"set_if_null", setIfNullKernel},
            {"compare_and_set", compareAndSetKernel}};
    }
};

class StateModule final : public BuiltinModule {
  public:
    explicit StateModule(context_ptr_t ctx) : BuiltinModule("state", std::move(ctx)) {
        // References are the core handle type (`T&` and named `type X&`): each value is one
        // resource, and a named reference declaration gives its type an identity of its own. The
        // state module declares its operators over `T&` in stdlib/state.cml; there is no native
        // `Ref<T>` name any more.
    }

    bool load() override {
        if (loaded_) {
            return true;
        }
        ::camel::registrations::state::installExecutorFactories(context_);
        auto &table = OperatorTable::instance();
        // `get` promises no write -- a read is a dependence, not an effect (design principles
        // 3.3), and the same section says a read of a read-only resource does not
        // take purity away -- so declaring it pure is what the principle says. It is declared here
        // as **not** pure, and the reason is the edge rather than the promise: a read of a box must
        // stay where the program put it against the `set` that writes the same box, and
        // today no edge is generated for that dependence (`appendOrderDependency` has no caller).
        // A read marked pure while its dependence has no edge leaves the order of the read against
        // the write to the optimizer: `ref.one_box_two_names` then reads the value before the
        // write and `refwrite.shapes` / `ref.array_element` read the wrong one. The declaration is
        // made again the moment a declaration lays the edge (design principles 3.3,
        // `docs/design/evaluation/effect-facts.cn.md` 4: 顺序边按冲突生成); until then stating it
        // would claim an order that nothing keeps. The others make the box a resource: `ref`
        // allocates it, and `set` and the three atomic operations write it, so their traits say
        // they have an effect.
        table.declare(
            "state",
            {{"ref", false},
             {"get", false},
             {"set", false},
             {"fetch_add", false},
             {"set_if_null", false},
             {"compare_and_set", false}});
        // What each touches, in the operator contract (principle 8.8): the handle the operand
        // names. `ref` allocates one, and its result is fresh -- a new box is a new resource.
        {
            using camel::core::sem::AccessMode;
            using camel::core::sem::operandAccess;
            using camel::core::sem::ResourceClass;
            using camel::core::sem::ResourceSpec;
            const std::string name = "state::Ref";

            ResourceSpec makes;
            makes.allocates   = camel::core::sem::Resource{ResourceClass::Handle, "state::Ref"};
            makes.result      = camel::core::sem::ResultAlias{};
            makes.result.kind = camel::core::sem::ResultAlias::Kind::Fresh;

            ResourceSpec reads;
            reads.accesses = {operandAccess(ResourceClass::Handle, 0, AccessMode::Read, name)};
            // What `get` answers is what the box holds, so it may be the object the reference
            // reaches: it is not a fresh value nothing else refers to.
            reads.result = camel::core::sem::ResultAlias{
                .kind    = camel::core::sem::ResultAlias::Kind::MayAlias,
                .operand = 0};

            // `set` answers the value it was handed: its own operand, a write of the box alone.
            // The write reads nothing of the box, so the declaration names it `overwriting`
            // (`docs/design/evaluation/resources.cn.md` 7): it covers every earlier write of the
            // box through the same reference value, and a read after it waits on `set` alone.
            ResourceSpec writes;
            writes.accesses = {operandAccess(ResourceClass::Handle, 0, AccessMode::Write, name)};
            writes.accesses[0].modifiers.overwriting = true;
            writes.result = camel::core::sem::ResultAlias{
                .kind    = camel::core::sem::ResultAlias::Kind::Same,
                .operand = 1};

            // The three atomic operations answer a number or a bool that is not in the box any
            // more: a fresh value, and one access of the reference each. The access is a write
            // whose law is `unordered` (design principles 3.3; evaluation 6.3, 6.9, 9): two
            // updates whose answers the program does not read may cross each other, and one whose
            // answer it reads keeps its order by the one pair rule.
            ResourceSpec atomic = writes;
            atomic.accesses     = {
                operandAccess(ResourceClass::Handle, 0, AccessMode::AtomicUpdate, name)};
            atomic.accesses.front().modifiers.unordered = true;
            atomic.result      = camel::core::sem::ResultAlias{};
            atomic.result.kind = camel::core::sem::ResultAlias::Kind::Fresh;

            table.declareResources(
                "state",
                {
                    {"ref", makes},
                    {"get", reads},
                    {"set", writes},
                    {"fetch_add", atomic},
                    {"set_if_null", atomic},
                    {"compare_and_set", atomic},
                });
        }
        loaded_ = true;
        return true;
    }
};

} // namespace
} // namespace camel::statemod

extern "C" Module *camel_module_create_state(Context *ctx) {
    return new camel::statemod::StateModule(ctx->shared_from_this());
}

// The executor factory of this module: the protocol it answers and how its executor is built. The
// table generated from this macro registers it when the module loads.
CAMEL_EXECUTOR_FACTORY(state, "state", [](::camel::core::context::context_ptr_t ctx) {
    return std::make_shared<camel::statemod::StateExecutor>(ctx);
});
