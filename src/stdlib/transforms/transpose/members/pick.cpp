// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * A join: the cotangent of the chain downstream of it, sent to the arm that produced the
 * value. Both arms are built -- each in its own region -- and their cotangents are joined
 * and not added, because only one of them ran.
 *
 * The arm of `buildTransposeMember`'s switch for this family, moved here whole: the same lines, the
 * same comments, the same order, indented one level less (the project formatter joins the few
 * continuations that then fit). Nothing was deleted and nothing was merged with a neighbour -- the
 * duplication this file makes visible beside its siblings is the next step's subject.
 */

#include "transpose/walk_member.h"

#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace camel::transforms {

using camel::runtime::gateWaitsOf;
using camel::runtime::valueBehindGates;

namespace mm = camel::core::mm;
namespace rt = camel::runtime;
using camel::core::type::ArrayType;
using camel::core::type::FunctionType;
using camel::core::type::Type;
using camel::runtime::gc_node_ref_t;
using camel::runtime::GraphId;

bool MemberWalk::nodePick(gc_node_ref_t ref, const camel::runtime::GCNode *node) {
    // The cotangent of a join is the cotangent of the chain downstream of it; which arm
    // produced the value decides which arm's chain receives it. Both arms are built,
    // each in its own region, and the join picks one -- so the two arms' cotangents are
    // joined, not added: only one of them ran.
    // A join whose tuple was read member by member (a branch that yields the tangents
    // of several members) is answered by the members' cotangents, joined as the other
    // aggregates are. A join also used whole keeps that cotangent in the same sum.
    if (const auto memberSlots = memberCotangents.find(ref);
        memberSlots != memberCotangents.end()) {
        if (!joinMemberRead(ref, memberSlots->second)) {
            return false;
        }
    }
    const gc_node_ref_t ctJoin = cotangent[ref];
    const auto arms            = function->view().armResultsOf(ref);
    const gc_node_ref_t branch = function->view().branchOf(ref);
    if (arms.size() < 2 || branch == rt::kInvalidNodeRef) {
        refuse(TransposeRefusalCause::Join);
        os << " arms=" << arms.size() << '\n';
        return false;
    }
    // The join carries whichever arm's cotangent came back, so its value type is the
    // cotangent of the value it joins -- read from the source node, which is the value
    // both arms are cotangents of. A join created as `float` and then fed one `f32` arm
    // and one `f32` arm breaks the graph's own edge invariant ("arm 0 yields a f32, the
    // merge is a float"), which is a graph the run cannot carry.
    Type *joinType = cotangentTypeOf(ref);
    if (joinType == nullptr && ctJoin != rt::kInvalidNodeRef && node->dataType() != nullptr &&
        camel::core::hasPartialTangent(node->dataType())) {
        // A join of a tuple that mixes moving and discrete members has no cotangent space as
        // a whole, but a gradient type of its own (the same type its member cotangents join
        // into). The arms carry the memberwise tuple, and the member join already built
        // `ctJoin`; the branch is reversed once, with the aggregate cotangent it holds.
        joinType = camel::core::gradientTypeOf(const_cast<Type *>(node->dataType()));
    }
    if (joinType == nullptr) {
        refuse(TransposeRefusalCause::Join);
        os << " node=" << ref << " no-cotangent-space\n";
        return false;
    }
    // Where an arm's chain stops. The answer of the transposed function is the
    // cotangent of the *tangents* the backward half is given, so an arm of a
    // residual-bundle half stops at its first tangent port -- not at the bundle, whose
    // cotangent is a second-order quantity (a value the cut carried, not a parameter a
    // caller differentiates). The bundle is still a stop, so a cotangent that lands on
    // it is placed rather than unplaced: it is collected and dropped, which is the
    // statement that it contributes nothing to the answer. A function that is not a
    // residual bundle keeps the single stop it had.
    const auto &stopPorts = function->normPorts();
    std::vector<gc_node_ref_t> stops;
    if (carriesClosure) {
        // The chain stops at the tangent the arm answers and at the captures it read:
        // the captures are values the cut carried, not parameters a caller
        // differentiates, so a cotangent that lands on one is collected and dropped --
        // the statement that it contributes nothing to the answer. One tangent is what
        // an arm answers today, as for the residual bundle; more than one would have to
        // answer a tuple per arm.
        // A tangent port of a value with no cotangent space (an integer parameter's
        // slot) is not an answer: the chain stops there like at any port, and the
        // arm answers the one tangent that has a space.
        size_t spaceful = 0;
        for (const gc_node_ref_t port : stopPorts) {
            spaceful += cotangentTypeOf(port) != nullptr ? 1 : 0;
        }
        // The arm answers the first of its stops, so the one tangent that has a space
        // stands first: a port with none (an integer's slot, a struct of discrete
        // fields) is a stop the chain ends at, after it.
        if (spaceful == 1) {
            for (const gc_node_ref_t port : stopPorts) {
                if (cotangentTypeOf(port) != nullptr) {
                    stops.push_back(port);
                }
            }
        }
        for (const gc_node_ref_t port : stopPorts) {
            if (spaceful != 1 || cotangentTypeOf(port) == nullptr) {
                stops.push_back(port);
            }
        }
        for (const gc_node_ref_t port : closurePorts) {
            stops.push_back(port);
        }
    } else if (bundlesResiduals && !stopPorts.empty()) {
        if (stopPorts.size() > 2) {
            // One tangent is what an arm of a cut half answers today; more than one
            // would have to answer a tuple per arm, and nothing builds that yet.
            refuse(TransposeRefusalCause::ArmTangents);
            os << " ports=" << stopPorts.size() << '\n';
            return false;
        }
        stops.push_back(stopPorts[1]);
        stops.push_back(stopPorts.front());
    } else {
        stops.push_back(stopPorts.front());
    }
    // A branch in the middle of the body is not the answer: the cotangent it hands to
    // the tangent the arms read is one more contribution to that tangent's own, added
    // to what the rest of the body hands it. (A branch that is the answer is the whole
    // of it.)
    if (ref != valueBehindGates(*function, function->exitNodeRef())) {
        // The tangent ports that have a cotangent space are the places the arms answer:
        // one is a single cotangent, several are a tuple of them (the same rule as a
        // branch that is the answer). A port with no space (an integer's slot) is a
        // stop the chain ends at and answers nothing.
        std::vector<size_t> answeredStops;
        std::vector<Type *> answeredTypes;
        if (carriesClosure) {
            for (size_t i = 0; i < stopPorts.size(); ++i) {
                if (cotangentTypeOf(stopPorts[i]) != nullptr) {
                    answeredStops.push_back(i);
                    answeredTypes.push_back(cotangentTypeOf(stopPorts[i]));
                }
            }
        } else if (stopPorts.size() == 1) {
            answeredStops.push_back(0);
            answeredTypes.push_back(cotangentTypeOf(stopPorts.front()));
        }
        if (answeredStops.empty() || answeredTypes.front() == nullptr) {
            refuse(TransposeRefusalCause::ArmTangents);
            os << " ports=" << stopPorts.size()
               << " why=a-branch-inside-the-body-of-a-"
                  "function-of-several-tangents\n";
            return false;
        }
        if (answeredStops.size() > 1) {
            armStopAnswers   = answeredStops;
            branchAnswerType = camel::core::type::TupleType::create(answeredTypes);
        } else {
            branchAnswerType = answeredTypes.front();
        }
        const gc_node_ref_t placed = transposeBranchInRegion(ref, ctJoin, stops);
        branchAnswerType           = nullptr;
        armStopAnswers.clear();
        if (placed == rt::kInvalidNodeRef) {
            return false;
        }
        for (const auto &landed : pendingHome) {
            addCotangent(landed.first, landed.second);
        }
        pendingHome.clear();
        if (answeredStops.size() > 1) {
            for (size_t k = 0; k < answeredStops.size(); ++k) {
                const gc_node_ref_t member = draft.addMemberReadNode(answeredTypes[k], k);
                draft.setNormInputs(member, std::span<const gc_node_ref_t>(&placed, 1));
                addCotangent(stopPorts[answeredStops[k]], member);
            }
        } else {
            addCotangent(stopPorts[answeredStops.front()], placed);
        }
        return true;
    }
    std::vector<size_t> answeredStops;
    std::vector<Type *> answeredTypes;
    if (carriesClosure) {
        for (size_t i = 0; i < stopPorts.size(); ++i) {
            if (cotangentTypeOf(stopPorts[i]) != nullptr) {
                answeredStops.push_back(i);
                answeredTypes.push_back(cotangentTypeOf(stopPorts[i]));
            }
        }
    }
    // An arm answers the cotangent of the stop it ends at, not the cotangent of the value
    // the branch joins. When the branch answers one stop, the join and the one-slot answer
    // tuple therefore carry that stop's cotangent type; the middle branch below already
    // types its one-stop answer this way. A branch that answers one cotangent per tangent
    // port keeps its tuple path.
    const bool singleAnswer = answeredStops.size() == 1;
    if (singleAnswer) {
        joinType = answeredTypes.front();
    }
    if (answeredStops.size() > 1) {
        // Each arm answers one cotangent per tangent port that has a space, as a tuple;
        // the join is theirs to merge, and each port takes its member of it.
        armStopAnswers                = answeredStops;
        branchAnswerType              = camel::core::type::TupleType::create(answeredTypes);
        const gc_node_ref_t tupleJoin = transposeBranchInRegion(ref, ctJoin, stops);
        armStopAnswers.clear();
        branchAnswerType = nullptr;
        if (tupleJoin == rt::kInvalidNodeRef) {
            return false;
        }
        for (const auto &landed : pendingHome) {
            addCotangent(landed.first, landed.second);
        }
        pendingHome.clear();
        for (size_t k = 0; k < answeredStops.size(); ++k) {
            const gc_node_ref_t member = draft.addMemberReadNode(answeredTypes[k], k);
            draft.setNormInputs(member, std::span<const gc_node_ref_t>(&tupleJoin, 1));
            addCotangent(stopPorts[answeredStops[k]], member);
        }
        return true;
    }
    Type *const previousAnswerType = branchAnswerType;
    if (singleAnswer) {
        branchAnswerType = answeredTypes.front();
    }
    const gc_node_ref_t join = transposeBranchInRegion(ref, ctJoin, stops);
    if (singleAnswer) {
        branchAnswerType = previousAnswerType;
    }
    if (join == rt::kInvalidNodeRef) {
        return false;
    }
    for (const auto &landed : pendingHome) {
        addCotangent(landed.first, landed.second);
    }
    pendingHome.clear();
    // The arms answer one cotangent each, and the join is theirs to merge. The
    // transposed function's answer is one cotangent per parameter the transposition
    // answers for, so the join's single value is wrapped in the one-slot tuple the
    // signature promises -- the shape every arity has. The
    // member type is the one the join was typed with above: asking the source graph for
    // it by a *draft* ref would read whatever source node sits at that index, which is
    // a different value.
    if (carriesClosure && stopPorts.size() > 1) {
        // The answer has a member per tangent port: the one with a cotangent space is
        // the join, and the others answer the zero of their own (discrete) space, which
        // the assembly of the exit writes for a port nothing landed on.
        for (const gc_node_ref_t port : stopPorts) {
            if (cotangentTypeOf(port) != nullptr) {
                addCotangent(port, join);
                break;
            }
        }
        return true;
    }
    result = tupleOf({join}, {joinType}).first;
    return true;
}

} // namespace camel::transforms
