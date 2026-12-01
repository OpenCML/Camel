// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * The layout of a body for direct SSA construction: which names stay cells and which become
 * values (scanBodyForSsa), the answer a call gives for a name and the values it hands back
 * (calleeValueOf), the conditions a declaration and a name are read by (argumentMayWriteBack,
 * ssaDeclarationIsEligible, nameIsSsa), and the name a tag binds (bindTemporary).
 */

#include "builder.h"
#include "builder_helpers.h"
#include "builder_support.h"
#include "camel/core/trace.h"
#include <format>

#include "camel/compile/gir/static_function.h"
#include "camel/core/data/composite/struct.h"
#include "camel/core/numeric_convert.h"
#include "camel/core/operator_names.h"
#include "camel/core/rtdata/string.h"
#include "camel/execute/entry_args.h"
#include "camel/runtime/control.h"
#include "camel/runtime/graph.h"
#include "camel/utils/log.h"
#include "camel/utils/scope.h"
#include "camel/utils/str.h"
#include "camel/utils/type.h"
#include "core/module/entity_internal.h"

#include "camel/core/operator_traits.h"
#include "camel/core/type/collection.h"
#include "camel/core/type/other.h"
#include "camel/core/type/ref.h"

#include <atomic>
#include <cctype>
#include <stdexcept>
#define DEBUG_LEVEL -1

using namespace std;
using namespace camel::core::error;
using namespace camel::core::context;
using namespace camel::core::module;
using namespace camel::core::data;
using namespace camel::core::type;

namespace camel::compile::gir {
std::string Builder::bindTemporary(node_handle_t node) {
    std::string name = "$tagged" + std::to_string(tagTemporaries_++);
    insertNode(name, node);
    return name;
}

// ---------------------------------------------------------------------------------------------
// The value environment of a `var` built as SSA
//  A `var` whose every
// read and every write lies in the region that
// declares it is built as a value: the name is bound to the value in `nodeScope_`, and an
// assignment rebinds it (`ssaAssignmentOf`). Nothing reads or writes a cell, so nothing counts
// units and nothing has to be folded afterwards.
// ---------------------------------------------------------------------------------------------

namespace {
/// Whether a node opens a region of the graph: a branch, an `if`/`match` arm, a loop's body, a
/// closure's body, a block that carries tags, a static loop. A `var` read or written across one of
/// them is carried into it -- a join's φ or a loop head's port -- and where there is neither, such
/// a name keeps its cell.
bool opensRegion(GCT::NodeKind kind) {
    switch (kind) {
    case GCT::NodeKind::CASE:
    case GCT::NodeKind::EXEC:
    case GCT::NodeKind::LOOP:
    case GCT::NodeKind::EACH:
    case GCT::NodeKind::COMPREHENSION:
    case GCT::NodeKind::FUNC:
    case GCT::NodeKind::TMTCH:
    case GCT::NodeKind::TCASE:
    case GCT::NodeKind::SFOR:
    case GCT::NodeKind::SLOOP:
    case GCT::NodeKind::SACC:
    case GCT::NodeKind::SCOMP:
        return true;
    default:
        return false;
    }
}

/// Whether a read of `name` stands inside a branch's arm somewhere under `node`. The arm is the
/// region a `CASE`/`TCASE` opens, and a read there is answered by the branch's join rather than by
/// the place the value was made: a name whose next version is taken out of a cell the call filled
/// has no such place, so a callee that reads its `var` parameter in an arm is a shape this
/// lowering does not carry -- the call is refused where it stands (see `calleeReadsVarParamInArm`).
bool readsNameInsideAnArm(const GCT::Node *node, const std::string &name, bool inside = false) {
    if (node == nullptr) {
        return false;
    }
    const bool arm =
        inside || node->type() == GCT::NodeKind::CASE || node->type() == GCT::NodeKind::TCASE;
    if (arm && node->type() == GCT::NodeKind::DREF && node->name() == name) {
        return true;
    }
    for (size_t i = 0; i < node->size(); ++i) {
        if (readsNameInsideAnArm(node->at(i), name, arm)) {
            return true;
        }
    }
    return false;
}

/// The function a module's top level declares as `name`, from the graph construction tree itself:
/// a declaration is a node of that tree, so the body is reachable before any of it is built.
const GCT::Node *findFunctionNamed(const GCT::Node *node, const std::string &name) {
    if (node == nullptr) {
        return nullptr;
    }
    if (node->type() == GCT::NodeKind::FUNC && node->name() == name) {
        return node;
    }
    for (size_t i = 0; i < node->size(); ++i) {
        if (const GCT::Node *found = findFunctionNamed(node->at(i), name)) {
            return found;
        }
    }
    return nullptr;
}

/// What a region does with a `var` that is read and written from outside it: an arm hands the value
/// to the branch's JOIN, a loop body hands it to the loop head's port, and
/// every other region -- a closure's body, a block of its own, a static loop's body, a loop's
/// condition -- has nowhere to put it, so a name used across one of those keeps its cell.
/// `Arm` is this region's old name: a branch whose value is used takes the same carrying rule as a
/// statement branch (what it brings out is its value, then the names its arms wrote), so the arm of
/// either kind of branch is this one region and there is no second road.
enum class SsaRegion : uint8_t { Other, Arm, LoopBody };

/// One region the walk below is inside: the depth of the body it holds, what it can carry, and the
/// node that opened it. The node kind is what a refusal names, and it is kept apart from what the
/// region can carry: an arm carries what the JOIN takes from it, which for a branch whose value is
/// used is the branch's own value and the names its arms wrote together, and a `var` read in it
/// that the branch does not bring out is still refused as an arm -- naming it a captured `var`
/// sends the reader to the closures, where there is nothing to find.
struct OpenRegion {
    size_t contentDepth = 0;
    SsaRegion kind      = SsaRegion::Other;
    GCT::NodeKind opened = GCT::NodeKind::TYPE;
};

/// The scan's walk: a node, the region depth it stands at, the call it is an argument of (null when
/// it is not one of a call's arguments) and that argument's index, whether it stands in a
/// statement, whether it is a loop's body, whether it is written -- an assignment's target -- or
/// read, and whether it is an arm's own body (the block an arm is written as, which is the arm and
/// no region of its own).
using SsaWalk = std::function<void(
    const GCT::Node *, size_t, const GCT::Node *, size_t, bool, bool, bool, bool)>;
} // namespace

std::unordered_map<const GCT::Node *, Builder::SsaAnswer> Builder::scanBodyForSsa(
    const GCT::Node *body) {
    // One walk of the body, before any of it is built: every `var` declaration in it, and whether
    // the declaration may be built as a value. The answer is about the declaration and nothing
    // else, so two builds of the same body decide the same way. A name belongs to the declaration
    // the innermost scope binds it to, and a use rules the declaration out when it stands in
    // another region (the value would have to be carried into it) or at a `var` parameter (the
    // callee writes the caller's cell back, and a value has nowhere to write).
    std::unordered_map<const GCT::Node *, SsaAnswer> eligible;
    std::unordered_map<const GCT::Node *, size_t> declaredIn;
    // The regions the walk is inside, outermost first: the chain between a declaration and a use is
    // what says whether the value can be carried (a branch's JOIN or a loop head).
    std::vector<OpenRegion> regions;
    std::vector<std::unordered_map<std::string, const GCT::Node *>> scopes(1);
    const auto lookup = [&](const std::string &name) -> const GCT::Node * {
        for (size_t i = scopes.size(); i-- > 0;) {
            const auto found = scopes[i].find(name);
            if (found != scopes[i].end()) {
                return found->second; // null for a `let`, a `catch` binding or a parameter
            }
        }
        return nullptr;
    };
    // What a `var` that cannot be carried across a region is refused as: the region the use
    // crossed, by the node that opened it. The kind is asked of the node and not of `SsaRegion`
    // above because the two answer different questions -- `SsaRegion` says whether the region can
    // carry a value, and this says which construct the reader has to look at.
    const auto refusedAcross = [](const OpenRegion &region) {
        switch (region.opened) {
        case GCT::NodeKind::BRCH:
        case GCT::NodeKind::CASE:
        case GCT::NodeKind::TCASE:
            return SsaRefusal::Arm;
        case GCT::NodeKind::LOOP:
            return SsaRefusal::LoopCarried;
        default:
            return SsaRefusal::Captured;
        }
    };
    // The branch is a region of the walk, and an arm body belongs to its arm, only on the SSA path:
    // there a `var` written in an arm is carried by the branch's JOIN, which is what the arm class
    // is. The cell lowering makes its own decision about a `var` here and keeps the walk it has
    // always had, so this reading of the regions does not reach it.
    const bool armRegions = lowering_ == LoweringMode::Ssa;
    const auto use = [&](const GCT::Node *decl,
                         size_t depth,
                         const GCT::Node *call,
                         size_t index,
                         bool written) {
        SsaAnswer &answer = eligible[decl];
        if (declaredIn[decl] != depth) {
            // Across a region the value has to be carried into it. The regions that carry one are
            // the arm of a statement branch, whose JOIN carries it, and a loop body,
            // whose head carries it; every region between the declaration and the use
            // has to be one of those, one inside the other, and nothing else. A closure body, a
            // block of its own, a static loop's body and a loop's condition have nowhere to put the
            // value, so a name used across one of them keeps its cell.
            const size_t declared   = declaredIn[decl];
            bool carried            = depth > declared;
            bool carriedAsAHandle   = depth > declared;
            SsaRefusal crossed      = SsaRefusal::None;
            for (const OpenRegion &region : regions) {
                if (region.contentDepth <= declared) {
                    continue;
                }
                if (region.kind == SsaRegion::Other) {
                    carried = false;
                    if (crossed == SsaRefusal::None) {
                        // The refusal names the construct the use crossed, not the fact that this
                        // region cannot carry: an arm of a branch whose value is used is an arm.
                        crossed = refusedAcross(region);
                    }
                    // A read of a handle across such a region is not a use that has to be carried:
                    // the closure captures the value, which is what a handle is (design principles
                    // 3.5). A write is: it has to land
                    // somewhere the closure and the body share, and a value is not such a place.
                    if (written) {
                        carriedAsAHandle = false;
                    }
                } else if (crossed == SsaRefusal::None) {
                    crossed =
                        region.kind == SsaRegion::Arm ? SsaRefusal::Arm : SsaRefusal::LoopCarried;
                }
            }
            if (!carried) {
                answer.asValue = false;
                if (answer.refusal == SsaRefusal::None) {
                    // The name is used in a region a value cannot be carried into. The loop above
                    // names the construct of the region it crossed; where no region carried a depth
                    // (an arm's body is walked at the arm's depth without opening a region of its
                    // own), the innermost region is still the construct the reader has to look at,
                    // so the refusal names that one instead of falling through to the flat class,
                    // which this lowering answers and which is not what is missing here.
                    answer.refusal = crossed != SsaRefusal::None
                                         ? crossed
                                         : (regions.empty() ? SsaRefusal::Captured
                                                            : refusedAcross(regions.back()));
                }
            }
            if (!carriedAsAHandle) {
                answer.asHandle = false;
            }
        }
        // The write-back a call makes is taken where the build can take it: the call is handed a
        // cell made for it and the value it leaves there is the name's next version
        // (`varArgumentCellOf`, `flushVarArgumentWriteBack`), which is the write-back as a value a
        // `var` parameter hands back (design principles 3.5: the parameter's final value is a
        // returned one). Only a position a signature says is a `var` is taken that way, and only by
        // this lowering: the scan's answer also feeds the cell lowering's first cut, where an
        // argument at such a position stays the variable's cell.
        //
        // The write-back is taken as a value only where the callee reads the position outside a
        // branch's arm: an arm answers a read with the branch's join, and the cell the call filled
        // is not a place such a read can be taken from (`calleeReadsVarParamInArm`). A callee whose
        // answer cannot be read -- no declaration this scan reaches, no parameter name in the
        // signature -- is answered as one that reads in an arm, which keeps the refusal this shape
        // has always had here.
        bool definiteVar = false;
        if (call != nullptr && argumentMayWriteBack(call, index, scopes, &definiteVar) &&
            !(definiteVar && lowering_ == LoweringMode::Ssa &&
              !calleeReadsVarParamInArm(call, index))) {
            answer.asValue  = false; // written by the callee through its `var` parameter
            answer.asHandle = false;
            if (answer.refusal == SsaRefusal::None) {
                // The name escapes to a call that may write it back. A value is not a place the
                // callee can write, so this shape has no answer here -- and it is not the flat
                // class: the declaration and its reads are flat, the call is what is missing.
                answer.refusal = SsaRefusal::VarArgument;
            }
        }
    };
    SsaWalk walk =
        [&](const GCT::Node *node,
            size_t depth,
            const GCT::Node *call,
            size_t index,
            bool statement,
            bool loopBody,
            bool written,
            bool armBody) {
            if (node == nullptr || node->type() == GCT::NodeKind::TYPE) {
                return;
            }
            if (node->type() == GCT::NodeKind::DREF) {
                if (const GCT::Node *decl = lookup(node->name())) {
                    use(decl, depth, call, index, written);
                }
                return;
            }
            // A path handed to a call (`f(xs[i])`, `f(p.a)`) is written back into the name it
            // starts at when the parameter is a `var` (design principles 3.5, 198): the name is
            // answered as if it were handed there itself, and keeps its cell for the write-back.
            // The name is walked below as the read the path makes of it as well.
            if (call != nullptr) {
                if (const GCT::Node *root = placeRootOf(node); root != nullptr) {
                    if (const GCT::Node *decl = lookup(root->name())) {
                        use(decl, depth, call, index, false);
                    }
                }
            }
            const bool declares =
                node->type() == GCT::NodeKind::VARI || node->type() == GCT::NodeKind::NREF;
            // The declaration's own region is the one it is written in, so a `var` in an arm is at
            // the arm's depth and a use of it in an enclosing block is across a region.
            //
            // The block an arm is written as is the arm: `if c then { x = 1 }` writes the arm's
            // body block, and a region opened for that block would be one nothing can carry across,
            // so every write in an arm would keep its cell. The block is walked as part of the arm
            // (`armBody`), and its statements are statements of the arm.
            // A branch is a region of the walk on the SSA path, where the arms of a statement
            // branch are the depth whose writes the JOIN carries.
            //
            // An `EXEC` the lowering introduced is not a block the program wrote: it holds the
            // operands of a composite literal (`{ a: f(), b: g() }`, `(x, y)`) or the names of a
            // destructuring declaration (`let (p, q) = f()`), and `GCT::Node::operands` says which
            // of the two an `EXEC` is. Its expressions take the ordering of the block they stand
            // in, so it opens no region and refuses no name carried across it. Read as a block, it
            // made a `var` written as a tuple in an arm (`t = (t.0 + 1.0, t.1 * 2.0)`) look like a
            // write across a region nothing carries, and the shape of the value decided whether the
            // name could be carried -- which is the one thing the carrying rule must not depend on.
            //
            // Asked on the SSA path only, where the region is a carrying decision: the cell
            // lowering keeps the walk it has always had, so this reading of an `EXEC` does not
            // reach it and its answers do not move.
            const bool opens =
                (opensRegion(node->type()) &&
                 !(armRegions && node->type() == GCT::NodeKind::EXEC && node->operands())) ||
                (armRegions && node->type() == GCT::NodeKind::BRCH);
            const bool region  = node != body && opens && !(armRegions && armBody);
            const size_t inner = declares ? depth : (region ? depth + 1 : depth);
            // The arms of a branch are a depth whose writes are carried, and a loop body is
            // another. A branch whose value is used carries that value as the tuple's first member,
            // under the same rule as a statement branch: what a region brings out is one thing, and
            // a value of its own plus the names its arms wrote are several things, which is a
            // tuple. So there is one carrying rule for both kinds of branch, and `Arm` is that
            // region's old name -- it no longer says "a statement branch", because the other kind
            // is not a second road.
            const bool arm =
                node->type() == GCT::NodeKind::CASE || node->type() == GCT::NodeKind::TCASE;
            const bool statementBranch = arm || (armRegions && node->type() == GCT::NodeKind::BRCH);
            // Anything written directly in a region body is a statement of that body.
            const bool childStatement = region || node == body || armBody;
            // The single child of an arm is the block the arm's body is written as: part of the
            // arm.
            const bool childArmBody =
                node->type() == GCT::NodeKind::CASE || node->type() == GCT::NodeKind::TCASE;
            if (region) {
                scopes.emplace_back();
                // A loop node is a region of the walk like its body is: what the head carries is
                // read in the body and in the loop's own initial values, and the head hands it out
                // after the loop. Its condition is a region of its own inside it and carries
                // nothing ( a name used in a loop's condition keeps its cell).
                const bool carries = loopBody || node->type() == GCT::NodeKind::LOOP;
                regions.push_back(
                    OpenRegion{
                        inner,
                        statementBranch ? SsaRegion::Arm
                                        : (carries ? SsaRegion::LoopBody : SsaRegion::Other),
                        node->type()});
            }
            if (declares) {
                // `var x = e` is a `VARI` over the one name it declares. Any other shape (the names
                // of a destructuring declaration) is left to the declarations below, which bind
                // each of those names as a name this scan does not build as a value.
                const GCT::Node *nameNode = node;
                const bool single         = node->type() == GCT::NodeKind::NREF ||
                                            (node->size() == 1 && node->at(0) != nullptr &&
                                             node->at(0)->type() == GCT::NodeKind::NREF);
                if (!single) {
                    for (size_t i = 0; i < node->size(); ++i) {
                        walk(node->at(i), inner, nullptr, 0, childStatement, false, false, false);
                    }
                    if (region) {
                        scopes.pop_back();
                        regions.pop_back();
                    }
                    return;
                }
                if (node->type() == GCT::NodeKind::VARI) {
                    nameNode = node->at(0);
                }
                // The initializer is read before the name stands for anything.
                const GCT::Node *initializer = nameNode->size() > 0 ? nameNode->at(0) : nullptr;
                // A `var` whose initializer is a type (`var x: T = ...`, or a cell whose value is
                // written where it stands) is the cell itself, not a value over it.
                const bool typed =
                    initializer != nullptr && initializer->type() == GCT::NodeKind::TYPE;
                if (!typed && initializer != nullptr) {
                    walk(initializer, depth, nullptr, 0, false, false, false, false);
                }
                if (node->type() == GCT::NodeKind::VARI && !typed) {
                    eligible[nameNode]   = SsaAnswer{};
                    declaredIn[nameNode] = depth;
                }
                scopes.back()[nameNode->name()] =
                    node->type() == GCT::NodeKind::VARI && !typed ? nameNode : nullptr;
                if (region) {
                    scopes.pop_back();
                    regions.pop_back();
                }
                return;
            }
            const bool isCall = node->type() == GCT::NodeKind::LINK ||
                                node->type() == GCT::NodeKind::WITH ||
                                node->type() == GCT::NodeKind::TAPP;
            // A `var` an in-place operator rewrites keeps its cell: the
            // update takes the value's storage and hands it back by rebinding the name, which needs
            // a cell to write. Two shapes, both read off the GCT node: the plain write of a place
            // (`v[i] = e`, `v.f = e`) and the write of a call over the variable itself.
            //   ASSIGN(Plain, <path>, e)      `v[i] = e`, `v.f = e`
            //   ASSIGN(Plain, v, LINK(method, v, ...))
            //                                 `v = v->append(x)`, `v = append(v, x)`
            // The operator form `v = v + 1` (a `__`-prefixed callee) builds a new value and is not
            // one of these, so it stays a value. A shape this misses only keeps a cell, which is
            // the cheap direction; the other way round drops an in-place update, which `--copies`
            // sees.
            // A write through a path of places (`v[i] = e`, `v.f = e`) is not a reason for a cell
            // under this lowering. Under value semantics the write rebinds `v` to the value that
            // holds `e` where the place was -- a new version of the name and nothing else --
            // and that is exactly the assignment `pathAssignmentOf` builds (`v = __set_index__(v,
            // i, ...)`). The in-place form, which keeps the storage of the last use, is an
            // optimization for that assignment, not its meaning, so the declaration stays a value
            // and the write lands as a version of it. A place the rebuild declines (a field of a
            // call's result, a character of a string) has no such assignment to make: that one
            // keeps the cell, and with it the refusal that names the shape.
            const auto rebuildablePath = [](const GCT::Node *root) {
                const auto isDref = [](const GCT::Node *node, std::string_view name) {
                    return node != nullptr && node->type() == GCT::NodeKind::DREF &&
                           node->name() == name;
                };
                while (root != nullptr && root->type() != GCT::NodeKind::DREF) {
                    const bool element = root->type() == GCT::NodeKind::LINK && root->size() == 3 &&
                                         isDref(root->at(0), "__idx__");
                    if (root->type() != GCT::NodeKind::ACCS && !element) {
                        return false;
                    }
                    root = element ? root->at(1) : root->at(0);
                }
                return root != nullptr;
            };
            if (node->type() == GCT::NodeKind::ASSIGN &&
                node->assignmentForm() == GCT::AssignmentForm::Plain) {
                const GCT::Node *target = node->assignmentTarget();
                const bool plainTarget = target != nullptr && target->type() == GCT::NodeKind::DREF;
                const bool rebuiltBySsa = lowering_ == LoweringMode::Ssa && rebuildablePath(target);
                if (!plainTarget && !rebuiltBySsa) {
                    // The place is written, and what it is written *in* is the variable the path
                    // starts at: `v` of `v[i] = e` and of `v.f = e`. The index of an element
                    // (`i`) is a value the path reads, not a place it writes, so a name that only
                    // stands in an index keeps its own class -- a counter used as `count[r - 1]` is
                    // no cell for that. The walk below reads it as the use it is. A place of a shape
                    // this descent does not know (a field of a call's result) is answered as before:
                    // every name in it keeps a cell.
                    const auto keepCellOf = [&](const GCT::Node *place) {
                        if (place == nullptr || place->type() != GCT::NodeKind::DREF) {
                            return;
                        }
                        if (const GCT::Node *decl = lookup(place->name())) {
                            SsaAnswer &answer = eligible[decl];
                            answer.asValue    = false;
                            answer.asHandle   = false;
                            if (answer.refusal == SsaRefusal::None) {
                                // The write lands in one of the declaration's places, so a cell
                                // is what the name needs. That shape is no step of the cut and
                                // has a name of its own: the refusal says so rather than
                                // naming the flat class, which is one this lowering answers.
                                answer.refusal = SsaRefusal::PathWrite;
                            }
                        }
                    };
                    const std::function<void(const GCT::Node *)> keepEveryName =
                        [&](const GCT::Node *place) {
                            if (place == nullptr) {
                                return;
                            }
                            keepCellOf(place);
                            for (size_t i = 0; i < place->size(); ++i) {
                                keepEveryName(place->at(i));
                            }
                        };
                    const GCT::Node *root = target;
                    while (root != nullptr && root->type() != GCT::NodeKind::DREF) {
                        const bool element = root->type() == GCT::NodeKind::LINK &&
                                             root->size() == 3 && root->at(0) != nullptr &&
                                             root->at(0)->type() == GCT::NodeKind::DREF &&
                                             root->at(0)->name() == "__idx__";
                        if (element) {
                            root = root->at(1);
                        } else if (root->type() == GCT::NodeKind::ACCS && root->size() > 0) {
                            root = root->at(0);
                        } else {
                            keepEveryName(target);
                            root = nullptr;
                        }
                    }
                    keepCellOf(root);
                }
                // A self-referential write through a method (`v = v->append(x)`) is deliberately
                // NOT excluded here, and that is measured, not an omission: making such a name a
                // cell lets the in-place form change its storage *and* the assignment hand out a
                // value, so the append happens twice -- `new_values.macro_append.{nvm,fvm,macro}`
                // printed `[0, 1, 25, 3]` where the program says `[0, 1, 25, 2]`. Keeping the cell
                // is not "putting it back where it was"; it is a change of semantics. So the name
                // stays a value and its update is copied (`--copies` says so at
                // `element_assigned_append`).
            }
            for (size_t i = 0; i < node->size(); ++i) {
                // A loop's body is the region its head carries values around: the walk says
                // so for that child and for nothing else -- a loop's condition, initial values and
                // sequence stand where the loop is written.
                const bool childLoopBody =
                    node->type() == GCT::NodeKind::LOOP && node->loopBody() == node->at(i);
                // A loop's condition is a region of its own, and it carries the head's state the
                // body does: the head declares its ports for the condition as it does for the body,
                // so a read there takes this round's value. A `var` the body writes and the
                // condition reads is therefore loop state, not a reason for a cell.
                const bool childLoopCond = node->type() == GCT::NodeKind::LOOP &&
                                           node->loopCondition() != nullptr &&
                                           node->loopCondition() == node->at(i);
                // The target of an assignment is written, and a write is what a region that carries
                // nothing cannot hold (see `use`). A place's write (`v[i] = e`) keeps its cell by
                // the answer above; what this says is that the name itself is written, so a read
                // across a closure is the only use a handle's cell does not have to be kept for.
                const bool childWritten =
                    node->type() == GCT::NodeKind::ASSIGN &&
                    node->assignmentForm() != GCT::AssignmentForm::Rebuilt &&
                    node->assignmentTarget() == node->at(i);
                if (isCall) {
                    walk(
                        node->at(i),
                        inner,
                        node,
                        i,
                        childStatement,
                        childLoopBody || childLoopCond,
                        childWritten,
                        childArmBody);
                } else {
                    walk(
                        node->at(i),
                        inner,
                        nullptr,
                        0,
                        childStatement,
                        childLoopBody || childLoopCond,
                        childWritten,
                        childArmBody);
                }
            }
            if (region) {
                scopes.pop_back();
                regions.pop_back();
            }
        };
    walk(body, 0, nullptr, 0, false, false, false, false);
    // A branch whose arms write several declarations is carried too: the join has one value slot,
    // and the declarations reach it as a tuple of them (builder_control.cpp, visitBranchNode). No
    // write is refused merely because it shares its branch with another.
    return eligible;
}

Builder::CalleeValue Builder::calleeValueOf(const GCT::Node *callee) {
    CalleeValue value;
    if (callee == nullptr) {
        return value;
    }
    // An operator the compiler made for this node (`:op/assn_i`, `:enum/field`): the id is what
    // names it, and its overloads are a group rather than a function value. Whether such a group
    // writes an argument back is the group's own business -- for the assignment it is the rebinding
    // the builder writes (`ssaAssignmentOf`), not a `var` parameter of a call -- so it is not a
    // write-back this scan counts.
    if (GCT::Tree::of(callee)->operRefOf(callee).has_value()) {
        value.kind = CalleeValueKind::Operator;
        return value;
    }
    const std::string &written = callee->name();
    // A name the compiler wrote for a built-in operator it means itself (`core::compilerNamedOperator`:
    // the `filter` and `map` of a comprehension, the `range` an interval is). The built-in module is
    // where the build resolves it (visitDRefNode), and what it names is a group, so the answer is the
    // same as for any other operator.
    if (written.starts_with(kBuiltinPrefix)) {
        if (context_ != nullptr) {
            const auto entity =
                context_->importModule("")->getNativeEntity(Reference(written.substr(
                    kBuiltinPrefix.size())));
            if (entity.has_value() && entity->isOperGroup()) {
                value.kind = CalleeValueKind::Operator;
            }
        }
        return value;
    }
    // This module's own functions: their graphs exist from the moment the module is declared, and
    // the signature each carries is the one its declaration wrote (design principles 10.2, layers
    // 1 and 2; a name this body binds was answered before this is asked).
    if (const ModuleUnit *unit = currentModuleUnit(); unit != nullptr) {
        if (auto graphs = unit->graphScope->get(moduleLevelName(written), false);
            graphs.has_value()) {
            for (const auto &graph : **graphs) {
                if (graph != nullptr) {
                    value.signatures.push_back(graph->funcType());
                }
            }
            if (!value.signatures.empty()) {
                value.kind = CalleeValueKind::Function;
                return value;
            }
        }
    }
    // The signatures the values a name can stand for carry, in one place: the graphs of the
    // functions declared under it, and the template of a generic one (its declared type is what
    // the name stands for until a call instantiates it). A decorated name is deliberately left
    // out: what it stands for is the decorated graph, whose type is not the declaration's, and a
    // call written as a `var` argument reads the declaration's marks -- reading the decorated
    // type here would turn a cell into a value.
    const auto collectSignatures = [&value](
                                       const graph_scope_ptr_t &graphs,
                                       const template_scope_ptr_t &templates,
                                       const std::string &name) -> bool {
        value.signatures.clear();
        if (graphs != nullptr) {
            if (auto found = graphs->get(name, false); found.has_value()) {
                for (const auto &graph : **found) {
                    if (graph != nullptr) {
                        value.signatures.push_back(graph->funcType());
                    }
                }
            }
        }
        if (value.signatures.empty() && templates != nullptr) {
            if (auto found = templates->get(name);
                found.has_value() && static_cast<bool>(found.value())) {
                // Every overload of the name is a template of its own; the union of their
                // declared types is what the name stands for until a call instantiates one.
                for (const auto &tmpl : *found.value().group()) {
                    if (tmpl == nullptr) {
                        continue;
                    }
                    const FunctionType *signature = tmpl->funcType;
                    if (signature == nullptr && tmpl->func != nullptr && tmpl->func->size() > 0 &&
                        tmpl->func->at(0) != nullptr) {
                        signature = tt::as_ptr<FunctionType>(tmpl->func->at(0)->dataType());
                    }
                    if (signature != nullptr) {
                        value.signatures.push_back(signature);
                    }
                }
            }
        }
        return !value.signatures.empty();
    };
    // The entity an import layer brings, read the same way.
    const auto collectFromEntity = [&value](const camel::core::module::entity &entity) -> bool {
        if (entity.isOperGroup()) {
            value.kind = CalleeValueKind::Operator;
            return true;
        }
        if (camel::core::module::detail::EntityAccess::isGraphSet(entity)) {
            for (const auto &graph : *asCompileGraphSet(
                     camel::core::module::detail::EntityAccess::graphSet(entity))) {
                if (graph != nullptr) {
                    value.signatures.push_back(graph->funcType());
                }
            }
            if (!value.signatures.empty()) {
                value.kind = CalleeValueKind::Function;
                return true;
            }
        }
        if (camel::core::module::detail::EntityAccess::isGenericTemplate(entity)) {
            for (const auto &tmpl : genericTemplatesOfEntity(entity)) {
                if (tmpl == nullptr) {
                    continue;
                }
                const FunctionType *signature = tmpl->funcType;
                if (signature == nullptr && tmpl->func != nullptr && tmpl->func->size() > 0 &&
                    tmpl->func->at(0) != nullptr) {
                    signature = tt::as_ptr<FunctionType>(tmpl->func->at(0)->dataType());
                }
                if (signature != nullptr) {
                    value.signatures.push_back(signature);
                }
            }
            if (!value.signatures.empty()) {
                value.kind = CalleeValueKind::Function;
                return true;
            }
        }
        return false; // a decorated one or an exported value: the type is not read here
    };
    const ModuleUnit *unit = currentModuleUnit();
    // This module's own functions, by the name the module declares them under (design principles
    // 10.2, layers 1 and 2; a name this body binds was answered before this is asked).
    if (unit != nullptr &&
        collectSignatures(
            unit->graphScope, unit->templateScope,
            moduleLevelName(written))) {
        value.kind = CalleeValueKind::Function;
        return value;
    }
    // A function declared in a body of this one, in the scopes between here and the module's top
    // level: those are functions the program made where it stands, and their declarations carry
    // the same types.
    if (unit != nullptr) {
        for (graph_scope_ptr_t scope = graphScope_; scope != nullptr && scope != unit->graphScope;
             scope                   = scope->outer()) {
            if (auto found = scope->get(written, false); found.has_value()) {
                for (const auto &graph : **found) {
                    if (graph != nullptr) {
                        value.signatures.push_back(graph->funcType());
                    }
                }
                if (!value.signatures.empty()) {
                    value.kind = CalleeValueKind::Function;
                    return value;
                }
            }
        }
    }
    // Layers 3 to 5, in the order visitDRefNode reads them: a name imported by name, then a name
    // a `using namespace` in force brings, then a spelling an import brings (operators take their
    // overloads from every layer), then the ambient ones.
    std::optional<camel::core::module::entity> entity;
    if (module_->hasImportedRef(written, ImportLayer::Named)) {
        entity = importedEntity(written, ImportLayer::Named);
    }
    if (!entity.has_value()) {
        if (auto match = throughUsing(written, const_cast<GCT::Node *>(callee));
            match.has_value()) {
            if (!match->ownName.empty()) {
                // A name of this module, opened by a `using namespace` of one of its namespaces.
                if (unit != nullptr &&
                    collectSignatures(
                        unit->graphScope, unit->templateScope,
                        match->ownName)) {
                    value.kind = CalleeValueKind::Function;
                    return value;
                }
            } else if (match->entity.has_value()) {
                if (collectFromEntity(*match->entity)) {
                    return value;
                }
            }
        }
    }
    if (!entity.has_value()) {
        if (isOperatorName(written) || module_->hasImportedRef(written)) {
            entity = importedEntity(written);
        } else if (module_->hasImportedRef(written, ImportLayer::Ambient)) {
            entity = importedEntity(written, ImportLayer::Ambient);
        }
    }
    if (!entity.has_value()) {
        return value;
    }
    collectFromEntity(*entity);
    return value;
}

bool Builder::argumentMayWriteBack(
    const GCT::Node *call, size_t index,
    const std::vector<std::unordered_map<std::string, const GCT::Node *>> &scopes, bool *definite) {
    // A `var` parameter is two-way: the callee reads the argument and writes into it, so the
    // argument cannot be a value. Which position that is, the callee's function type says -- the
    // `var` marks its parameters carry -- so the answer is read off the value the callee name
    // stands for and never off the spelling of the name.
    //
    // `definite` answers whether that question was answered by a signature this scan read. Every
    // other `true` below is "may write, this scan cannot tell", which the new lowering still
    // refuses: a value is handed to a callee only where the signature says the position writes it.
    if (definite != nullptr) {
        *definite = false;
    }
    if (call == nullptr || index == 0) {
        return false; // the callee itself is named, not handed
    }
    if (call->type() != GCT::NodeKind::LINK && call->type() != GCT::NodeKind::WITH) {
        return false;
    }
    const bool byWith       = call->type() == GCT::NodeKind::WITH;
    const GCT::Node *callee = call->at(0);
    if (callee == nullptr) {
        return true; // nothing to name the callee by: answered as one that may write
    }
    if (callee->type() == GCT::NodeKind::TAPP && callee->size() > 0) {
        callee = callee->at(0); // `f::<T>(x)`: the function is still the first child
    }
    if (callee->type() == GCT::NodeKind::WITH && callee->size() > 0) {
        callee = callee->at(0); // `f<w>(x)`: the callee is under the `with` bindings
    }
    if (callee == nullptr || callee->type() != GCT::NodeKind::DREF) {
        return true; // a lambda written where the callee stands: its parameters are not read here
    }
    for (size_t i = scopes.size(); i-- > 0;) {
        if (scopes[i].contains(callee->name())) {
            return true; // a name this body binds: a function value whose parameters are unknown
        }
    }
    const CalleeValue value = calleeValueOf(callee);
    if (value.kind == CalleeValueKind::Unknown) {
        // Nothing of this program is named so in a way this scan can see, and this scan cannot say
        // what the callee reads and writes: answered as one that may write, because a write-back
        // lost to a value is a wrong program while a cell costs one unit.
        return true;
    }
    if (value.kind == CalleeValueKind::Operator) {
        return false;
    }
    const size_t at = index - 1;
    for (const FunctionType *signature : value.signatures) {
        if (signature == nullptr) {
            continue;
        }
        const size_t count = byWith ? signature->withTypesCount() : signature->normTypesCount();
        if (at < count && (byWith ? signature->withIsVarAt(at) : signature->normIsVarAt(at))) {
            if (definite != nullptr) {
                *definite = true; // a signature of this program says the position is a `var`
            }
            return true;
        }
    }
    return false;
}

bool Builder::calleeReadsVarParamInArm(const GCT::Node *call, size_t index) {
    // The callee the call names, by the route `argumentMayWriteBack` takes: the call's first child,
    // under the type application and the `with` bindings, as a name.
    if (call == nullptr || index == 0) {
        return true;
    }
    if (call->type() != GCT::NodeKind::LINK && call->type() != GCT::NodeKind::WITH) {
        return true;
    }
    const bool byWith       = call->type() == GCT::NodeKind::WITH;
    const GCT::Node *callee = call->at(0);
    if (callee != nullptr && callee->type() == GCT::NodeKind::TAPP && callee->size() > 0) {
        callee = callee->at(0); // `f::<T>(x)`: the function is still the first child
    }
    if (callee != nullptr && callee->type() == GCT::NodeKind::WITH && callee->size() > 0) {
        callee = callee->at(0); // `f<w>(x)`: the callee is under the `with` bindings
    }
    if (callee == nullptr || callee->type() != GCT::NodeKind::DREF) {
        return true; // a lambda written where the callee stands, or nothing to name it by
    }
    // The body is the declaration's graph construction tree node, which exists from the moment the
    // module is declared -- not the built graph, which may not exist yet.
    const ModuleUnit *unit = currentModuleUnit();
    if (unit == nullptr) {
        return true;
    }
    const std::string written = callee->name();
    const GCT::Node *func     = nullptr;
    if (unit->tree != nullptr) {
        func = findFunctionNamed(unit->tree->root(), written);
        if (func == nullptr && moduleLevelName(written) != written) {
            func = findFunctionNamed(unit->tree->root(), moduleLevelName(written));
        }
    }
    if (func == nullptr) {
        return true;
    }
    // The parameter's name is the one the signature records (design principles 4.4: a position's
    // name and its `var` mark stand together in the signature), so no second table of names is
    // kept.
    const CalleeValue value = calleeValueOf(callee);
    const size_t at         = index - 1;
    bool decided            = false;
    for (const FunctionType *signature : value.signatures) {
        if (signature == nullptr) {
            continue;
        }
        const size_t count = byWith ? signature->withTypesCount() : signature->normTypesCount();
        if (at >= count) {
            continue;
        }
        const size_t slot = byWith ? at : signature->withTypesCount() + at;
        if (!signature->hasArgNames() || slot >= signature->argNamesCount()) {
            continue;
        }
        const std::string parameter{signature->argNameAt(slot)};
        if (parameter.empty()) {
            continue;
        }
        decided = true;
        if (readsNameInsideAnArm(func, parameter)) {
            return true;
        }
    }
    // No signature of this program named the position: answered as one that reads the parameter in
    // an arm, so a shape this scan cannot read keeps the refusal it has always been given here.
    return !decided;
}

bool Builder::ssaDeclarationIsEligible(
    const GCT::node_ptr_t &decl, const std::string &name, bool aHandle) {
    // A module's top level is not a region of a body: its `var`s are cells every function of the
    // module reaches, and they stay cells. A declaration the scan never saw is not
    // one of the body's own, and is answered as a cell.
    if (regionBodies_.empty() || currGraph_ == rootGraph_ || decl == nullptr) {
        return false;
    }
    const GCT::Node *body = regionBodies_.back();
    auto scanned          = ssaScan_.find(body);
    if (scanned == ssaScan_.end()) {
        scanned = ssaScan_.emplace(body, scanBodyForSsa(body)).first;
    }
    const auto found = scanned->second.find(decl);
    if (found == scanned->second.end()) {
        return false;
    }
    return aHandle ? found->second.asHandle : found->second.asValue;
}

bool Builder::nameIsSsa(const std::string &name) const {
    return ssa_.find(nodeScope_, name) != nullptr;
}

node_handle_t
Builder::varArgumentCellOf(const SsaEnv::Entry *entry, node_handle_t value, node_handle_t call) {
    GUARD(
        entry != nullptr && value != nullptr,
        "A `var` argument is a name the SSA environment stands for a value.");
    // The cell is made for this call alone: the name keeps standing for a value, and the value the
    // callee leaves in the cell is read back against the name when it is next used. That is the
    // write-back of a `var` parameter as a value (design principles 3.5: the parameter's final
    // value is a returned one), and it is not the declaration's cell -- no read of the name reads
    // it and no later call shares it.
    node_handle_t cell = newVariable(value);
    originNames_.try_emplace(cell, entry->name);
    varArgumentWriteBack_[entry->key] = VarArgumentWriteBack{cell, call};
    varArgumentCells_.insert(cell);
    return cell;
}

node_handle_t Builder::flushVarArgumentWriteBack(const std::string &name) {
    if (varArgumentWriteBack_.empty()) {
        return nullptr;
    }
    const SsaEnv::Entry *entry = ssa_.find(nodeScope_, name);
    if (entry == nullptr) {
        return nullptr;
    }
    const auto found = varArgumentWriteBack_.find(entry->key);
    if (found == varArgumentWriteBack_.end()) {
        return nullptr;
    }
    const VarArgumentWriteBack pending = found->second;
    varArgumentWriteBack_.erase(found);
    node_handle_t value = readVariable(pending.cell);
    if (value == nullptr) {
        return nullptr;
    }
    // The name's version is what the callee left behind, by the same two rules a write follows: it
    // is the arm's write where an arm is being built, and the round's next state where a loop head
    // carries the name (ssaAssignmentOf, noteLoopStateWrite).
    ssa_.rebind(nodeScope_, entry->name, value, armWritesHere());
    // Both of the rules a write follows (ssaAssignmentOf): `rebind` above is the arm's write where
    // an arm is being built, and this note is the round's next state where a loop head carries the
    // name. It stands here whether or not the write is in an arm: a loop body is built as an arm
    // too, and `noteLoopStateWrite` answers for a name no head carries by recording nothing.
    noteLoopStateWrite(entry->name, value);
    return value;
}

Builder::SsaRefusal Builder::ssaDeclarationRefusal(const GCT::node_ptr_t &decl) {
    if (decl == nullptr) {
        return SsaRefusal::None;
    }
    if (regionBodies_.empty() || currGraph_ == rootGraph_) {
        // A module's top level is not a region of a body: its `var`s are the module's resources,
        // the ones a value of another module reads and writes. Making a value stand for one is the
        // step the migration takes last, so the refusal names that shape -- and not the flat class,
        // which is one this lowering already answers.
        return SsaRefusal::ExportedValue;
    }
    const GCT::Node *body = regionBodies_.back();
    auto scanned          = ssaScan_.find(body);
    if (scanned == ssaScan_.end()) {
        scanned = ssaScan_.emplace(body, scanBodyForSsa(body)).first;
    }
    const auto found = scanned->second.find(decl);
    return found == scanned->second.end() ? SsaRefusal::None : found->second.refusal;
}

} // namespace camel::compile::gir
