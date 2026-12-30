// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * One graph of the program as one C++ function (docs/design/targets/cpp.cn.md,
 * section 5).
 *
 * The statements follow the execution order std::fvm compiles the graph in
 * (ExecPlan::topo): only live nodes, every edge (data, `with`, control)
 * respected, the arms of each branch laid out as contiguous ranges. A branch is an if /
 * else-if / else statement at the place of its PICK, its arms the statements of their nodes:
 * in the form the front end gives (each arm a graph of its own, called by a FUNC node) the arm
 * graph is lowered into the function in place of the call; in the form std::cxx::inline leaves (the
 * arm's nodes between the PICK and its merge) the range of the arm is.
 *
 * A call of the function itself whose value is the function's value, with nothing after it, is
 * a jump back to the start: the body is a loop and the call assigns the parameters. Every
 * other call passes the count of open calls on (camel/rt/core.h, rt::call), which
 * checks the recursion limit at the call.
 */

#pragma once

#include "camel/core/operator_table.h"
#include "camel/runtime/control_regions.h"
#include "camel/runtime/graph.h"
#include "camel/runtime/program_fwd.h"

#include "code.h"
#include "cpp_types.h"
#include "fault_sites.h"
#include "operator_rules.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace camel::passes::cpp {

using camel::runtime::gc_node_ref_t;
using camel::runtime::GCGraph;

/// A construct of the program that std::cpp does not translate: the pass reports it as
/// TranslationRefused at the construct (or at the function, for its signature).
struct Refusal {
    const GCGraph *graph = nullptr;
    gc_node_ref_t node   = camel::runtime::kInvalidNodeRef;
    std::string reason;
    bool aboutFunction = false;
};

/// What every function of a program shares while it is written.
struct ProgramParts {
    /// The program the graphs are of: it names the graphs a graph calls.
    // program-holder-exempt: borrow-or-foreign-type -- the parts are built per function of the
    // program the pass holds for the translation.
    const camel::runtime::Program *program = nullptr;
    ProgramValues values;
    SiteTable sites;
    /// The C++ name of each graph that is a function of the generated program.
    std::unordered_map<const GCGraph *, std::string> functionNames;
    /// Operators that go through the runtime module that implements them, by URI: the name
    /// of the generated accessor. Empty while the program is standalone.
    std::unordered_map<std::string, std::string> bridgedOperators;
    /// The root graph when it is a function of the program (it computes values of the top
    /// level before it calls `main`), and its call of `main`. Neither that call nor a call
    /// that computes a top-level value counts towards the recursion limit
    /// (camel/execute/limits.h, kEntryCalls).
    const GCGraph *root      = nullptr;
    gc_node_ref_t entryCall  = camel::runtime::kInvalidNodeRef;
    const GCGraph *entryMain = nullptr;
    /// Where the first of them is used: the warning that the program links the runtime is
    /// located there.
    const GCGraph *firstBridgedGraph = nullptr;
    gc_node_ref_t firstBridgedNode   = camel::runtime::kInvalidNodeRef;
    /// The limit on open calls the program is translated with (camel/execute/limits.h): the
    /// reports of the calls that meet it name it, and the generated program's `run` gets it.
    size_t recursionLimit = 1000;

    explicit ProgramParts(camel::core::context::context_ptr_t context)
        : sites(std::move(context)) {}
};

/// "function 'f'" or "an anonymous function", as refusals name a graph.
std::string describeFunction(const GCGraph *graph);

/// The URI of the operator of the OPER node `ref`: what the rule table (operator_rules.h) and
/// the messages name it by.
std::string operatorUri(const GCGraph *graph, gc_node_ref_t ref);

/// The operator-table id of the OPER node `ref`: what the operators the translation treats
/// itself (variables, the `:mark/` operators) are recognised by.
camel::core::OperId operatorId(const GCGraph *graph, gc_node_ref_t ref);

class FunctionEmitter {
  public:
    /// One function (`members` has one graph), or a group of functions that call each other
    /// in tail position: their bodies run in one loop, named `groupName`, and each keeps a
    /// function of its own name that enters it (design note 6.3).
    FunctionEmitter(
        ProgramParts &program, std::vector<GCGraph *> members, std::string groupName = {});

    /// `int64_t fib(rt::Depth depth, int64_t n);` for each function (and the group's loop).
    std::vector<std::string> declarations() const;
    /// The definitions: the bodies, or the group's loop and the functions that enter it.
    std::string definition();
    /// The other functions called in tail position, known once definition() has run: the
    /// program groups functions that call each other so.
    const std::unordered_set<const GCGraph *> &tailCallees() const { return tailCallees_; }

    /// The C++ name of parameter `i` (the `with` ports, then the others, then the captures).
    static std::string parameterName(const GCGraph *graph, gc_node_ref_t port);

  private:
    struct Parameter {
        gc_node_ref_t port;
        std::string type;
        std::string name;  // as the function's own parameter
        std::string local; // in the body (in a group, prefixed with the function's name)
        const Type *valueType = nullptr;
    };
    struct Member {
        GCGraph *graph = nullptr;
        std::string name;
        std::string result;
        std::vector<Parameter> params;
        size_t index           = 0;
        size_t normalCount     = 0;
        size_t withCount       = 0;
        const Type *resultType = nullptr;
    };

    void collectParameters(Member &member);
    std::string signatureOf(const Member &member) const;
    std::string groupSignature() const;
    /// The inline slot-interface entry of one function, when its parameters, result and captures
    /// are all carried by the slot interface.
    std::string slotEntryDefinition(const Member &member) const;
    bool hasSlotEntry(const Member &member) const;
    Block lowerMember(const Member &member);

    /// The values of one activation of a graph lowered into this function: the function's
    /// own graph.
    struct Frame {
        GCGraph *graph = nullptr;
        std::unordered_map<gc_node_ref_t, CppValue> values;
        /// Nodes already lowered as part of something else (the arms of a branch, its merge).
        std::unordered_set<gc_node_ref_t> consumed;
        /// A closure node's graph and the value of each capture, kept so that a call can spell
        /// the function value the way the parameter's function type does.
        std::unordered_map<gc_node_ref_t, std::pair<GCGraph *, std::vector<std::string>>> closures;
        /// A collection member read only by a length: the count of rounds its loop ran, keyed by
        /// the member-read node, instead of an array that keeps every round.
        std::unordered_map<gc_node_ref_t, std::string> collectionLengths;
        /// The results of the sequences being lowered: each is used once more, by the end of
        /// its sequence (a return, or the assignment of a branch's value).
        std::unordered_multiset<gc_node_ref_t> results;
    };

    /// What becomes of the value of a sequence of statements at its end.
    struct Tail {
        enum class Kind { Return, Assign, Discard } kind = Kind::Discard;
        std::string variable; // Assign
    };

    Block lowerSequence(
        Frame &frame, const std::vector<gc_node_ref_t> &order, gc_node_ref_t result, Tail tail);
    Block lowerSequenceBody(
        Frame &frame, const std::vector<gc_node_ref_t> &order, gc_node_ref_t result, Tail tail);
    /// Lowers node `ref`; true when it was the sequence's result and its own lowering already
    /// did what `tail` asks (a branch whose arms end the function, a tail call).
    bool
    lowerNode(Frame &frame, gc_node_ref_t ref, Block &out, bool isTailResult, const Tail &tail);
    bool lowerBranch(
        Frame &frame, gc_node_ref_t pick, const std::vector<gc_node_ref_t> &order, Block &out,
        bool joinIsTail, const Tail &tail);
    /// A loop whose condition and body are regions of the graph: its state in variables, and its
    /// rounds in a `for (;;)`. The nodes of its regions are in `order`, before the LOOP node.
    void lowerLoop(
        Frame &frame, gc_node_ref_t loop, const std::vector<gc_node_ref_t> &order, Block &out);
    /// An EACH, written as the rounds of a loop that carries no state: the value is the array of
    /// what the rounds give, or the first round's result that is a value.
    void lowerEach(
        Frame &frame, gc_node_ref_t each, const std::vector<gc_node_ref_t> &order, Block &out);
    /// A JOIN (`followed_by`, an array literal with a spread): its segments in the order they
    /// run, each spreading its own result -- a stream through an activity, an array by its first
    /// dimension, a single value once -- with the terminal a segment ended with handed to the next
    /// through the port gate the builder put in it, and the stream's own terminal left where its
    /// recipe ends (`stream.h`; docs/reference/streams.cn.md 3.7).
    void lowerJoin(
        Frame &frame, gc_node_ref_t join, const std::vector<gc_node_ref_t> &order, Block &out);
    /// What walking a space opens: the array the rounds read (an interval is written out as the
    /// array of its integers) or the stream value they open, the index of the next round, and --
    /// when the space is a stream -- the activity that pulls it. A space written as a tuple holding
    /// a stream is walked by members: the tuple value, the rounds' upper bound when a counted
    /// component gives one, and the stream value and activity of every stream component, in the
    /// order the space states them.
    struct Iteration {
        std::string array;
        std::string index;
        std::string activity; // empty unless the space is one stream
        bool tuple = false;
        std::string cap; // the rounds' upper bound; empty when every component is a stream
        struct Component {
            std::string elemCpp;
            std::string stream;
            std::string activity;
        };
        std::vector<Component> components; // the stream components, in the space's order
    };
    /// How many stream components a space written as a tuple holds; 0 when the space is not one.
    static size_t tupleSpacePulls(const Type *space);
    /// Whether a space written as a tuple has a counted component, i.e. its rounds have an upper
    /// bound.
    static bool tupleSpaceCounts(const Type *space);
    /// A stream space opens an activity of its stream; a lazy activity is opened on the first
    /// pull, which is the loop state a stream recipe carries. A pulled tuple space opens one
    /// activity per stream component the same way. A tuple or struct space no stream is pulled
    /// from is refused here, named as one.
    Iteration openIteration(
        Frame &frame, gc_node_ref_t owner, gc_node_ref_t iterable, bool interval,
        const std::vector<gc_node_ref_t> &bounds, gc_node_ref_t element, Block &out,
        bool lazy = false, gc_node_ref_t cap = camel::runtime::kInvalidNodeRef);
    /// The start of a round: it ends the repetition when the array is spent, else binds the
    /// element.
    void bindRoundElement(
        Frame &frame, gc_node_ref_t iterable, const std::string &array, const std::string &index,
        gc_node_ref_t element, Block &round);
    /// The start of a round of a stream space: the next element of the activity, or `stop` when
    /// the stream is spent (a consumer leaves its loop, a recipe answers an empty element); the
    /// index moves on. A lazy activity is opened at this pull.
    void bindStreamElement(
        Frame &frame, const std::string &stream, const std::string &activity,
        const std::string &index, bool lazy, gc_node_ref_t element, const std::string &stop,
        Block &round);
    /// The start of a round of a space written as a tuple holding a stream: the rounds' upper bound
    /// ends the repetition before any stream is pulled, and every stream component is pulled in the
    /// space's order -- a lazy activity opened at its first pull -- or `stop` when one has nothing
    /// left; the index moves on. Answers the element each stream component handed out, in that
    /// order.
    std::vector<std::string> bindTupleRound(
        Frame &frame, const Iteration &iteration, bool lazy, const std::string &stop, Block &round);

    void lowerCall(
        Frame &frame, gc_node_ref_t ref, Block &out, bool isTailResult, const Tail &tail,
        bool &handled);
    void lowerOperator(Frame &frame, gc_node_ref_t ref, Block &out);
    void lowerFill(Frame &frame, gc_node_ref_t ref, Block &out);
    void lowerAccess(Frame &frame, gc_node_ref_t ref);
    /// COPY: a copy of a value is that value, and every holder of a shared array sees it unchanged.
    void lowerCopyValue(Frame &frame, gc_node_ref_t ref);
    bool lowerCallValue(
        Frame &frame, gc_node_ref_t ref, Block &out, bool isTailResult, const Tail &tail);
    void lowerCast(Frame &frame, gc_node_ref_t ref, Block &out);
    /// `fail('Kind', message)` (:op/fail): the value of type `never`, under the report the
    /// program's own kind names (design principles 3.6); false for any other operator.
    bool lowerFail(Frame &frame, gc_node_ref_t ref, const std::string &uri, Block &out);
    /// `map`, `filter`, `fold`, `scan`, `pairwise_fold`, `pairwise_scan`, `foreach`, `attempt`;
    /// false for any other operator.
    bool lowerHigherOrder(Frame &frame, gc_node_ref_t ref, const std::string &uri, Block &out);
    /// The function value of `function` with `captures`, as a C++ expression. `expected` is the
    /// function type of the position the value fills, when that is known: the value then spells
    /// that type, and a `void` one drops the result the function gives (a `(x: int) => int` value
    /// is what a `(x: int) => void` parameter takes, and C++ does not convert it by itself).
    std::optional<std::string> functionValue(
        GCGraph *function, const std::vector<std::string> &captures, const Type *expected = nullptr);
    void lowerBind(Frame &frame, gc_node_ref_t ref, Block &out);
    static GCGraph *functionConstantOf(const GCGraph *graph, gc_node_ref_t ref);
    static bool bridgeCarries(const Type *type);
    /// The count of open calls a call at `ref` passes: `rt::call(depth, site)`, which checks
    /// the limit, or `depth` for a call of the entry.
    std::string callDepth(const GCGraph *graph, gc_node_ref_t ref);
    /// The site a call at `ref` checks its count at: the report names the graph the call is
    /// written in (camel/execute/limits.h).
    std::string callSite(const GCGraph *graph, gc_node_ref_t ref);
    /// `T` of a call whose result is `T!`, as the argument of `rt::attempt<R>`: `rt::Unit` for
    /// a `void` result. Null when the call's result is not a `T!`.
    std::optional<std::string> attemptPayloadType(const GCGraph *graph, gc_node_ref_t ref);
    /// Whether the graph is the program's entry activation. Its calls keep their own activation
    /// and are not tail-replaced: the entry graph's call of `main` is the call the recursion limit
    /// excuses, and the entry graph itself is not a call of the program (design principles 3.6).
    bool isEntryGraph(const GCGraph *graph) const;

    /// Names the value of `ref`: a statement `const T name = expr;` (or `expr;` when nothing
    /// uses it), or the expression itself when it may be moved to its one use. The C++ type is the
    /// one the node's Camel type names: a type has one representation, whichever operator built the
    /// value (docs/design/targets/cpp.cn.md 3).
    void bind(
        Frame &frame, gc_node_ref_t ref, std::string expr, bool inlinable, Block &out,
        const std::string &hint);
    const CppValue &valueOf(Frame &frame, gc_node_ref_t ref);
    std::string cppType(const GCGraph *graph, gc_node_ref_t ref, const Type *type);
    /// The accessor of the runtime operator `uri` in the generated file, and the registration that
    /// makes the program one including bridge.h and linking the runtime (the first bridged node is
    /// remembered for the warning that says so).
    std::string bridgeOperator(const GCGraph *graph, gc_node_ref_t ref, const std::string &uri);

    /// Whether only nodes that write nothing (constants, ports, gates, joins of order) come
    /// after position `at` of `order`.
    bool nothingAfter(const Frame &frame, const std::vector<gc_node_ref_t> &order, size_t at) const;
    size_t liveUses(const GCGraph *graph, gc_node_ref_t ref);

    [[noreturn]] void refuse(const GCGraph *graph, gc_node_ref_t ref, std::string reason) const;

    ProgramParts &program_;
    std::vector<Member> members_;
    std::string group_; // the name of the group's loop; empty for one function
    const Member *current_ = nullptr;
    std::unordered_set<const GCGraph *> tailCallees_;
    NameScope locals_;
    size_t nextValue_ = 1;
    bool loops_       = false; // a tail call jumps back: the body is a loop
    std::unordered_map<const GCGraph *, std::vector<gc_node_ref_t>> orders_;
    std::unordered_map<const GCGraph *, std::unordered_map<gc_node_ref_t, size_t>> uses_;
};

} // namespace camel::passes::cpp
