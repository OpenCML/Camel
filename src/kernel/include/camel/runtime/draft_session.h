// Copyright (c) the OpenCML Organization
// SPDX-License-Identifier: MIT

/*
 * Runtime graph draft session.
 *
 * The session is the runtime-side rewrite transaction boundary:
 * - decode reachable GCGraph objects into editable GraphDrafts on demand
 * - let passes mutate drafts without touching compile-time GIR
 * - commit by re-encoding the reachable runtime closure and replacing the
 *   manager-owned runtime root atomically
 *
 * The session intentionally operates on runtime graph identity only. It does
 * not delegate structural edits back to compile-time GIR.
 */

#pragma once

#include "camel/core/context/context_fwd.h"
#include "camel/core/mm/alloc/growable.h"
#include "camel/runtime/committed_graphs.h"
#include "camel/runtime/draft_fwd.h"
#include "camel/runtime/graph_txn.h"
#include "camel/runtime/program_fwd.h"
#include "camel/runtime/program_hold.h"
#include "camel/runtime/resources.h"
#include "camel/runtime/specializations.h"

#include <cstdint>
#include <memory>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

class Function;

namespace camel::runtime {

struct RuntimeDraftIdentity {
    GCGraph *sourceGraph = nullptr;
    std::string mangledName;
    std::string name;
};

/// The key a session remembers a specialization under within itself: the callee graph version
/// itself and the bindings. The program keeps its own key (specializations.h): an id and a
/// content revision, so an entry outlives the version it was made for.
struct RuntimeSpecializationKey {
    GCGraph *baseGraph = nullptr;
    std::vector<RuntimeSpecializationBindingKey> bindings;

    bool operator==(const RuntimeSpecializationKey &other) const = default;
};

/// Thrown when a draft cannot be encoded because the space runtime graphs live in is at its
/// limit. It is the allocator's mm::MemoryExhausted, told with the graph that was being
/// encoded; the type lets the driver of an open-ended rewrite (an export that unrolls a
/// recursion) say what grew, and where.
class GraphSpaceExhausted : public camel::core::mm::MemoryExhausted {
  public:
    GraphSpaceExhausted(
        const camel::core::mm::MemoryExhausted &cause, size_t bytes, const std::string &graph,
        uint64_t origin = 0)
        : camel::core::mm::MemoryExhausted(cause.during("encoding graph '" + graph + "'", origin)),
          bytes_(bytes), graph_(graph) {}

    /// The size of the graph that could not be placed, and its name.
    size_t bytes() const { return bytes_; }
    const std::string &graph() const { return graph_; }

  private:
    size_t bytes_;
    std::string graph_;
};

/// Suffix tag of the name of a specialization that binds no value and only refines parameter
/// types (`loop$tspec3`); GCGraph::typeSpecializationRoot records what it derives from.
inline constexpr std::string_view kTypeSpecializationTag = "tspec";

struct RuntimeSpecializationKeyHasher {
    size_t operator()(const RuntimeSpecializationKey &key) const;
};

#ifndef NDEBUG
/// Debug-only companion of RuntimeGraphDraftSession, read by the safepoint check that enforces
/// the draft-root invariant (draft_session.cpp): the drafts the session has open, the RootScopes
/// covering all of them, and the EngineRootScopes covering one. It registers no root itself; it
/// is a record of what the session owns, not a second way to register a root. It is a cell of its
/// own so that it survives a move of the session, like the drafts do (the drafts_ map holds
/// unique_ptrs, and the GraphDraft objects stay where they are).
struct DraftRootsDebug {
    struct Entry {
        const GraphDraft *draft = nullptr;
        /// EngineRootScopes (DraftWritings) covering this draft; a RootScope on the session
        /// covers every draft and is counted in sessionRoots.
        unsigned roots = 0;
    };

    explicit DraftRootsDebug(std::string label);
    ~DraftRootsDebug();
    DraftRootsDebug(const DraftRootsDebug &)            = delete;
    DraftRootsDebug &operator=(const DraftRootsDebug &) = delete;

    /// Where the session was opened and which program root it rewrites.
    std::string label;
    /// The RootScopes open on the session; they cover every entry of `drafts`.
    unsigned sessionRoots = 0;
    std::vector<Entry> drafts;
};

/// A DraftWritings's EngineRootScope covers its own draft, not a whole session: record it for
/// the safepoint check. A draft of no session (one the front end built) is ignored.
void debugDraftRootOpened(const GraphTransaction &transaction);
void debugDraftRootClosed(const GraphTransaction &transaction);
#endif

/// A flag of a cell of its own rather than a member: the check is about every commit of the
/// process, and a test sets it without opening a session.
bool draftDeliveryCheckEnabled();
void setDraftDeliveryCheckEnabled(bool enabled);

/// What each body written in Camel does, against the declaration of the operator it implements
/// (`resources.h`, `bodyWithinDeclaration`): the judgement a program owes before it runs.
///
/// A body is the operator's semantics, so what it does is what every call of the operator does, and
/// a pass or a caller that reads the declaration has to be able to trust it. The judgement is asked
/// of the program a pass list is about to run, before the first pass, so it does not depend on
/// reachability and on whether a pass commits at all. A body that does more is recorded as
/// `RuntimeDiag::ImplBodyBeyondDeclaration`, which stops the run; returns false in that case.
bool judgeImplBodyEffects(const Program &program, const core::context::context_ptr_t &ctx);

class RuntimeGraphDraftSession {
  public:
    /// `location` names the place the session was opened, for the Debug-only safepoint check
    /// that reports a draft this session left unrooted (draft_session.cpp). A default argument
    /// captures the call site; a Release build does not read it.
    /// A session over the graphs reachable from the root of `program`.
    RuntimeGraphDraftSession(
        const camel::core::context::context_ptr_t &context, const Program *program,
        std::source_location location = std::source_location::current());
    /// A session over the graphs reachable from `runtimeRoot`, a graph of `program`.
    RuntimeGraphDraftSession(
        const camel::core::context::context_ptr_t &context, const Program *program,
        GCGraph *runtimeRoot, std::source_location location = std::source_location::current());
    /// A session over the closure of a function value: the graphs the value reaches and the
    /// tables its names resolve in. The session's program is a satellite built from the value's
    /// graph and table (`ProgramGraphHold::holdClosureOf`), with the value's graph as the runtime
    /// root.
    RuntimeGraphDraftSession(
        const camel::core::context::context_ptr_t &context, const Function &function,
        std::source_location location = std::source_location::current());
    /// A session over the graphs the function value reaches from `runtimeRoot`, a graph of the
    /// value's closure.
    RuntimeGraphDraftSession(
        const camel::core::context::context_ptr_t &context, const Function &function,
        GCGraph *runtimeRoot, std::source_location location = std::source_location::current());

    /// The program the session rewrites; after a commit, the program it produced.
    const Program *program() const { return program_.get(); }
    /// The program the drafts of the session read the graphs they refer to in: `program()`
    /// and what the session added to it (the graphs of function values of other programs it
    /// met, the specializations it made). Not a published program.
    const Program &work() const { return *work_; }
    /// Makes every graph the closure of a function value reaches visible to the drafts when
    /// `work()` lacks it: the graph the value names, the graphs the tables its names resolve in
    /// reach, and every graph the references and by-name calls of those graphs reach. The program
    /// the closure names is asked from the closure (`programOfRuntimeGraphForFacts`), not taken
    /// from the value. A graph the value's program made carries that record on itself
    /// (`GCGraph::madeByPass`), so it stays the pass's own edit here; an inherited graph brings
    /// none.
    void adoptFunction(const Function &function) const;
    /// The same walk for a caller that holds a closure -- the graph and the table a value carries
    /// -- and makes no function value to carry them: the program the pair names is the value's
    /// program (`programOfRuntimeGraphForFacts`), and the walk takes in the graphs the pair
    /// reaches. A carrier value would be a heap value outside the pools after the adoption, which
    /// the graph-space root rule reads as a holder of the program.
    void adoptClosure(GCGraph *graph, const EnvTable *table) const;
    /// Takes `graph`, made by this session, into the work table. A specialization or lifted
    /// version names `base` (the graph it was made from) and reads its names in `base`'s recorded
    /// table; a graph made with no base reads its names in the table of the session's root.
    void adoptGraph(GCGraph *graph, const GCGraph *base = nullptr) const;
    /// A graph this transaction **made**, not one of the program's edited: the function value
    /// `outline` hands out names one, and so does anything that builds a graph in a draft instead
    /// of editing an existing one. What a commit delivers is the draft: the graphs the root
    /// reaches *and the graphs this edit made* (docs/design/graph-editing/edit.cn.md 4), so a made
    /// graph is delivered whether or not a draft names it yet -- while `adoptGraph` alone only
    /// makes it visible to the drafts, and a graph nothing names is in no closure and so was
    /// dropped. The graph is taken into the work table (`adoptGraph`) and encoded by the next
    /// commit as a version the program did not hold, beside the graphs the root reaches.
    void noteMadeGraph(GCGraph *graph);
    /// The graphs this transaction made, in the order they were made.
    const std::vector<GCGraph *> &madeGraphs() const { return madeGraphs_; }
    GCGraph *runtimeRoot() const { return runtimeRoot_; }
    /// The context of the program the session rewrites.
    const camel::core::context::context_ptr_t &context() const { return context_; }

    bool hasDraft(const GCGraph *graph) const;
    /// Whether anything was changed through the session: an edit recorded on a draft, or a graph
    /// made. A session that was only read leaves its program as it was.
    bool hasEdits() const;
    GraphTransaction *tryDraft(const GCGraph *graph);
    const GraphTransaction *tryDraft(const GCGraph *graph) const;

    /// The state of the graphs the commit encodes (graph.h, GraphState); the validator applies
    /// the rules of that state. Executable by default; a pass that proves equivalences between
    /// nodes says Tabled.
    void setGraphState(GraphState state) { graphState_ = state; }

    /// Whether a commit keeps a function value that its draft reads as data in the program it came
    /// from, instead of cloning it into the program the commit builds. False by default: every
    /// graph reachable from the entry, including a function passed on as a value, is cloned into
    /// the new program. The rewrite pass sets it because `opt::optimize` defines its scope over
    /// calls: a function value read as data keeps its graph, while a call follows the rewritten
    /// one.
    void setKeepValueHeldFunctions(bool keep) { keepValueHeldFunctions_ = keep; }

    /// The graph of `graph`, to edit in place, and the root graph's. **Handed out by reference**:
    /// a pass binds it and keeps it, so the session answers the one graph it holds for that
    /// graph, at one address, for as long as it holds it -- never a fresh object per call. The
    /// static_assert after this class keeps an accessor from being changed to return by value,
    /// which a call site could not see: `auto &draft = session.edit(g)` would bind the graph of a
    /// temporary transaction that dies at the end of the statement.
    GraphTransaction &edit(GCGraph *graph);
    GraphTransaction &rootDraft();

    /// The specialization made for `key`, if this session or the program it works on already has
    /// it: the session's own copies first, then the program's table (specializations.h), whose
    /// entry is used only while the program still holds the graph, the callee is still the
    /// version the entry was made for, and everything the specialization calls is in the program.
    GCGraph *findSpecialization(const RuntimeSpecializationKey &key) const;
    /// Remembers the graph the session made for `key`, in the session and (when the key binds no
    /// GC-managed value) in the program, so a later session over the program finds it.
    void rememberSpecialization(RuntimeSpecializationKey key, GCGraph *graph);
    /// The root and the bindings a copy of `graph` stands for, when the program's table still has
    /// the entry: a copy is the root with those bindings erased, so a call written against the copy
    /// is answered by the key instead of by the copy's own identity.
    const ProgramSpecializationKey *specializationOriginOf(GraphId graph) const;
    /// The name numbers of new specializations, kept by the program so that a program derived
    /// from another continues where it left off instead of naming a second graph `walk$spec0`.
    uint64_t nextSpecializationNonce();
    uint64_t nextLiftNonce();

    /// Traces the static values the open drafts hold. The drafts keep them as raw slots, outside
    /// the object graph, so a collection at a safepoint would otherwise move one and leave the
    /// draft (and the graph a commit encodes) pointing at where it was. `ownerType` is the type
    /// of the value that owns the session (a transaction), for the tracing report; `ownerKind`
    /// names that owner there.
    void traceStaticSlots(
        const camel::core::rtdata::Object::RefRelocator &relocate,
        const camel::core::type::Type *ownerType, std::string_view ownerKind = "Txn");

    /// Keeps the static values of every open draft alive and relocatable while Camel code may run:
    /// a `when` condition of the rewrite engine is a safepoint, and the drafts are raw slots the
    /// object graph does not reach. A transaction opens one too, for its whole lifetime (its own
    /// trace callback also calls traceStaticSlots; tracing a draft twice is harmless). The
    /// rewrite engine opens one from the first edit to the commit, because it rewrites one draft
    /// after another while every condition can collect. The session must not be moved while a
    /// scope is open. A Debug build checks at every safepoint that every open draft is covered by
    /// one of these (or by the EngineRootScope of its DraftWritings).
    class RootScope {
      public:
        explicit RootScope(RuntimeGraphDraftSession &session);
        ~RootScope();
        RootScope(const RootScope &)            = delete;
        RootScope &operator=(const RootScope &) = delete;

      private:
        RuntimeGraphDraftSession &session_;
    };

    /// Type-only specializations (see kTypeSpecializationTag) of the function `root` that the
    /// program holds: those reachable when first asked, plus those noted since.
    size_t typeSpecializationCount(GraphId root);
    void noteTypeSpecialization(GraphId root);

    std::vector<GCGraph *> collectReachableRuntimeGraphs() const;
    /// How many edits the drafts this session holds have recorded, added up. It answers one
    /// question -- whether a batch of primitive writes went into the record as one named edit or as
    /// one entry per primitive -- and takes part in no decision: the commit reads the record itself
    /// (EditedRegions, EditTier), never this number.
    size_t recordedEdits() const;
    /// Encodes the edited closure into a new program and returns it. A commit publishes nothing:
    /// the caller receives the new program through the function value it hands on, and every
    /// holder of an earlier function value keeps the graph it was made in. The caller holds the
    /// returned program while it uses it; the context does not.
    /// `declaration` is the type this commit answers the effect question against, when the caller
    /// states one (a block answers for the type its position declares); left null the graph's own
    /// type is the declaration. It is the one place the question is decided: no second path judges
    /// a body against the type it happens to carry. When `out` is non-null it receives the graph
    /// handoff of this commit (`committedGraphs()`); a failed commit leaves it empty.
    const Program *commit(
        const camel::core::type::FunctionType *declaration = nullptr,
        bool declarationStated = false, CommittedGraphs *out = nullptr);
    /// The program the drafts of this session would produce as they stand, encoded but not judged
    /// and not delivered: the graphs `commit` judges, before any of its checks. A pass whose edit
    /// gives a body an access its type does not name (`tiles`: a device submission writes the
    /// ambient `tiles:driver`) reads the body here -- through the same `bodySignature` the commit's
    /// check reads -- and states the widened type on the draft (`GraphDraft::setFuncType`) before
    /// the commit that judges it, which is how a pass declares the type its own edit needs. The
    /// commit widens nothing itself: a body whose type no caller declared is refused.
    const Program *prepared();
    /// The graph versions the last successful commit delivered, keyed by the version it replaced:
    /// a graph the commit left unchanged or retracted has no entry. `prepared` keeps the handoff
    /// of the last commit; a commit that runs and fails, or has no program to encode, leaves it
    /// empty.
    const CommittedGraphs &committedGraphs() const { return committedGraphs_; }
    /// The runtime node id every live node of `graph`'s draft takes in the program the commit
    /// makes, indexed by draft node id (kInvalidNodeRef where the rewrite erased the node). Empty
    /// when the session holds no draft of `graph`. Read it before commit: the commit encodes the
    /// drafts as they are now. The encoder drops the dead places and numbers the rest in order
    /// (unless the draft keeps its ids), so this is the only way a step recorded with draft ids
    /// can name a node of the committed program (rewrite design 8.7).
    std::vector<gc_node_ref_t> committedNodeRefs(GCGraph *graph) const;

  private:
    struct DraftEntry {
        /// The graph the session rewrites. The transaction owns it: a session reaches the storage
        /// the same way every other handle does, and the graph it commits is the transaction's.
        std::unique_ptr<GraphTransaction> transaction;
        RuntimeDraftIdentity identity;
        /// The draft's `mutations()` when the last commit that delivered it finished. What the
        /// session wrote since then is what the next commit has to deliver: `mutations()` counts
        /// the commit's own closing of the draft too, so the counter alone would make a second
        /// commit over the same draft look like a write.
        uint64_t deliveredMutations = 0;
    };

    GraphTransaction &ensureDraft(GCGraph *graph);
    /// `commit` and `prepared` are the same run of the encoder, and `staged` is the one thing that
    /// tells them apart: true stops it after the encode, before the checks and the delivery.
    const Program *runCommit(
        bool staged, const camel::core::type::FunctionType *declaration = nullptr,
        bool declarationStated = false);
    /// Refuses a draft whose operator port names a node the draft does not have: a graph version
    /// cannot be written around a reference to nothing, and the guard that judges a pass's program
    /// promises to refuse exactly this shape. Throws, so the pipeline names the pass that made it.
    void validateDraftPorts() const;
    /// The graphs a pass is handed as what a rewrite reaches (`withDrafts` false), and the closure
    /// a commit delivers (`withDrafts` true). Both start with the runtime root and the graphs this
    /// session made; a commit's closure goes on from the graphs the program keeps
    /// (`ProgramGraphHold::keptGraphs`), the ones its holders carry, after the graphs the rewrite
    /// itself reaches (`rewrittenOut`). A rewrite that inlines the last call to a graph leaves the
    /// walk from the root without a path to it; the program still keeps it, the commit still
    /// delivers it, and the callees it names -- a specialization, a nested declaration -- are
    /// delivered beside it.
    std::vector<GCGraph *>
    collectCommitClosure(bool withDrafts, size_t *rewrittenOut = nullptr) const;
    /// What a commit encodes: the graphs that get a new version (`fresh`, a graph -> its copy), the
    /// bytes allocated for each, the order they were allocated in, the graphs it asked for a
    /// version (`changed`, the closure narrowed to what this commit changed), and the ids its
    /// table was bound with so that the encoder could resolve them (`tableBound`).
    struct CommitEncoding {
        std::vector<GCGraph *> changed;
        std::unordered_map<GCGraph *, GCGraph *> fresh;
        std::unordered_map<GCGraph *, size_t> bytes;
        std::vector<GCGraph *> order;
        std::vector<uint32_t> tableBound;
    };
    /// The graphs this commit delivers: the closure, then what the program's holders reach beside
    /// it (`Program::holders`). `rewritten` is the count before the carry -- what this commit
    /// itself rewrote, which is what the retraction at the end asks about.
    std::vector<GCGraph *> collectClosureAndCarried(size_t &rewritten);
    /// Closes what a rewrite left behind in every draft this commit will encode: chain places,
    /// gates that wait on nothing, and order edges the rewrite moved into another control region.
    /// A draft nothing was written into, decoded from the version the program holds, was closed by
    /// the commit that delivered that version.
    void closeDrafts(const std::vector<GCGraph *> &closure, bool staged);
    /// The program this commit produces, with the tables the encoder reads: the closure bound, the
    /// session's whole table bound (so that every id the encoded graphs name resolves), and the
    /// specializations.
    Program *bindCommittedTable(const std::vector<GCGraph *> &closure, CommitEncoding &encoding);
    /// The ids of the graphs a program keeps, read through its one list of holders.
    std::unordered_set<uint32_t> keptGraphIds(const Program *program) const;
    /// Whether the program this session started from holds this exact version of the graph.
    bool holdsGraphVersion(const GCGraph *graph) const;
    /// A version for every graph this commit changed, in the order they were allocated, and for
    /// every graph that reaches one: a function value names the program it resolves in, which must
    /// hold that version too. The new program's environment tables are built and attached here
    /// before any graph is encoded: every function value the commit makes names its new graph
    /// version and the table of that version from the start, and the old program's values keep
    /// the old tables.
    void encodeChangedGraphs(
        Program *committed, const Program *base, const std::vector<GCGraph *> &closure,
        CommitEncoding &encoding);
    /// Builds the new program's environment tables from the old program's, with every entry whose
    /// graph this commit encoded naming the new version, and every graph of `closure` bringing the
    /// modules of its by-name references into the table it reads its names in. The old program and
    /// its tables stay as they were. The set is attached to `committed` here, before the encode: a
    /// static function value the commit makes is made over the table this set derives for its
    /// graph.
    void rebuildCommittedEnvTables(
        Program *committed, const Program *base, const std::vector<GCGraph *> &closure,
        const CommitEncoding &encoding);
    /// The content of the graphs a commit is replacing, read from the drafts that hold it: the
    /// tables are rebuilt before any graph is encoded, so the walk of the rebuild cannot read a
    /// copy's graph. A graph with a draft answers from the draft, a graph the program holds from
    /// itself (`EnvTableGraphContent`).
    class CommitTableContent;
    /// The revision a copy carries: the one of the graph it was encoded from, or a new one when the
    /// content changed.
    void inheritDeliveredRevisions(const CommitEncoding &encoding) const;
    /// The three questions every encoded graph answers: its payload, its calls, and the port types
    /// its own signature declares.
    void validateEncodedGraphs(Program *committed, const CommitEncoding &encoding);
    /// What the delivery names stays: the table was bound so that the encoder could resolve every
    /// id, and a graph nothing in the delivery names is not one the program holds.
    void retainNamedGraphs(
        Program *committed, std::vector<GCGraph *> &closure, const CommitEncoding &encoding);
    /// Binds the declarations this commit hands on where the program it started from had them, and
    /// reads back the ids the program keeps after the commit.
    std::unordered_set<uint32_t>
    bindDeclarations(Program *committed, const Program *base, const GCGraph *root);
    /// The draft's delivery read back against the graph the program is about to hold, edge by edge:
    /// on in a Debug build and in a test that asks for it (`setDraftDeliveryCheckEnabled`).
    void verifyDeliveredGraphs(Program *committed, const CommitEncoding &encoding) const;
    /// The effect and order checks of every graph this commit changed, through the one function
    /// every commit path uses (`commitViolation`).
    void askCommitChecks(
        Program *committed, const Program *base, const std::vector<GCGraph *> &closure,
        const CommitEncoding &encoding, const camel::core::type::FunctionType *declaration,
        bool declarationStated);
    /// Gives up the graphs this commit rewrote that no holder of the program reaches any more.
    void retractUnreachedGraphs(
        Program *committed, std::vector<GCGraph *> &closure, size_t rewritten,
        const std::unordered_set<uint32_t> &keptBefore,
        const std::unordered_set<uint32_t> &keptAfter);
    /// Forgets the specializations the program does not hold: the table is a cache, not an owner.
    void pruneSpecializations(Program *committed);
    /// Leaves the session over the program the commit produced: the drafts and the edit record are
    /// dropped, while the function values of the graphs it left as they were keep the program
    /// they were made in. The made books move to the copies this commit delivered: a graph a
    /// commit made or adopted is named by the version the committed table holds.
    void resetAfterCommit(const Program *committed, const CommitEncoding &encoding);
    /// The graphs the draft of `graph` refers to (visitDraftGraphs) in the work table, in visiting
    /// order. Each entry keeps the reference's id beside the graph it resolved to there; a
    /// reference that resolves to none yet is kept with a null graph so that the closure can follow
    /// it once another draft has adopted the program that holds it. Kept while the draft's revision
    /// and the table are the same, so that asking again does not walk every draft again.
    const std::vector<std::pair<GraphId, GCGraph *>> &draftRefs(GCGraph *graph) const;
    /// Whether a specialization with these bindings may outlive the session: it binds only
    /// values (no GC-managed object), so the same key means the same specialization in a later
    /// session over the program (specializations.h).
    bool specializationLivesInProgram(const RuntimeSpecializationKey &key) const;
    ProgramSpecializationKey programKeyOf(const RuntimeSpecializationKey &key) const;

    camel::core::context::context_ptr_t context_;
    /// The program the session rewrites, and after a commit the one it produced. Held through
    /// ProgramHold because the commit hands it to the caller as a function value and the session
    /// resets to it; the context does not install it.
    ProgramHold program_;
    /// The working copy of the program: the table the drafts are built and read in. A program of
    /// the context's (reserved, so that what it binds is freed like any other graph) and held
    /// through ProgramHold, because a commit encodes into it while the drafts' conditions may run
    /// Camel code -- a safepoint.
    mutable ProgramHold work_;
    /// The program the last `prepared` encoded, held so that a pass can read the bodies of the
    /// graphs the commit is about to judge: released by the next `commit` (or `prepared`), which
    /// makes a program of its own.
    ProgramHold staged_;
    /// The graph objects the last successful commit delivered for the versions it replaced.
    CommittedGraphs committedGraphs_;
    GCGraph *runtimeRoot_        = nullptr;
    GraphState graphState_       = GraphState::Executable;
    bool keepValueHeldFunctions_ = false;
    std::unordered_map<GCGraph *, std::unique_ptr<DraftEntry>> drafts_;
    /// The graphs handed out for editing (edit, rootDraft) or changed by the commit itself.
    /// The commit drops those it encodes back to the same content (sameContent).
    std::unordered_set<GCGraph *> edited_;
    /// The graphs this transaction made but the program did not have (`noteMadeGraph`), in the
    /// order they were made, named by the versions the current program holds: they are delivered
    /// by every commit of the session, the closure being the graphs the root reaches and these.
    /// A commit moves each entry to the copy it delivered and drops the graphs its table does not
    /// hold, so a collection between two commits cannot leave a freed address in this book.
    std::vector<GCGraph *> madeGraphs_;
    struct DraftRefs {
        uint64_t revision = 0;
        uint64_t table    = 0;
        bool valid        = false;
        /// The graphs the references resolved to in the table they were read in, by reference id; a
        /// reference not resolved yet stays with a null graph.
        std::vector<std::pair<GraphId, GCGraph *>> graphs;
    };
    mutable std::unordered_map<GCGraph *, DraftRefs> draftRefs_;
    /// Advanced by every draft of the session when what it refers to may have changed; a cell of
    /// its own, so that the drafts keep pointing at it when the session is moved.
    std::unique_ptr<uint64_t> refsEpoch_ = std::make_unique<uint64_t>(0);
    /// The closure last collected, and the state of the session it was collected in.
    struct ClosureCache {
        bool valid     = false;
        uint64_t epoch = 0;
        uint64_t table = 0;
        size_t drafts  = 0;
        /// The graphs this transaction made when the closure was collected. They are part of what
        /// the commit delivers and no draft has to name them, so a closure collected before one
        /// was made is not the closure of this session any more.
        size_t made   = 0;
        /// Whether the closure is a commit's delivery (the walk goes on from the graphs the
        /// program keeps): a pass is handed the closure up to the carry, a commit the whole one.
        bool withDrafts = false;
        /// The graphs the rewrite itself reaches, before the commit's walk goes on from what the
        /// program keeps: what the retraction of a commit asks about.
        size_t rewritten = 0;
        GCGraph *root = nullptr;
        std::vector<GCGraph *> graphs;
    };
    mutable ClosureCache closureCache_;
    /// The graph whose draft the session holds, at the id of the graph: the closure walk asks for
    /// every graph, and what the commit encodes for that id is the draft. One id has one draft
    /// (`ensureDraft` asserts it), so the walk reads the draft by its id, never scanning `drafts_`
    /// for an object of that id.
    std::vector<GCGraph *> draftedGraphs_;
    std::unordered_map<RuntimeSpecializationKey, GCGraph *, RuntimeSpecializationKeyHasher>
        specializationCache_;
    std::unordered_map<GraphId, size_t> typeSpecializationCounts_;
    bool typeSpecializationCountsReady_ = false;
#ifndef NDEBUG
    /// What the Debug-only safepoint draft-root check reads (DraftRootsDebug). Destroyed before
    /// drafts_, so it unregisters while the drafts it names still exist.
    std::unique_ptr<DraftRootsDebug> debugRoots_;
#endif
};

/// Encodes new graphs that may refer to one another, such as the mutually recursive graphs a
/// transform synthesizes. Each member is reserved first: the returned GraphId is the graph's,
/// wherever a graph is named in the drafts (FUNC callees, and the member a static Function value
/// holds, which materializeFunctionValue places and encode() fills in once the graph exists), and
/// encode() builds the graphs. The members form a program with the graphs of the one the group is
/// made over (program()). That program is held here, in C++ -- through ProgramHold, which roots it
/// for as long as the group lives: a reserved program nothing reaches is a program whose static
/// values the collector does not keep fresh, and a group is made inside a running call.
class GraphDraftGroup {
  public:
    GraphDraftGroup(const camel::core::context::context_ptr_t &context, const Program *base);
    /// A group made over the closure of a function value. `owner` is the program the value's
    /// graph belongs to, passed explicitly so the closure base does not ask the value for its
    /// program; it may be null when the caller has none.
    GraphDraftGroup(
        const camel::core::context::context_ptr_t &context, const Function *base,
        const Program *owner);
    ~GraphDraftGroup();

    GraphDraftGroup(const GraphDraftGroup &)            = delete;
    GraphDraftGroup &operator=(const GraphDraftGroup &) = delete;

    /// Reserves a member with an empty draft and returns its id. `nameComesFromSource` is the
    /// member's answer to `GraphView::nameComesFromSource`: a reserved graph has no source graph
    /// to inherit it from, so it is given here.
    GraphId reserve(std::string mangledName, std::string name, bool nameComesFromSource);
    /// Reserves a member that is a new version of `graph`: the version has an identity of its
    /// own, while its name, mangled name, name-completion fact and signature are the graph's, and
    /// its draft is decoded from the graph, so the nodes the edit leaves alone keep the numbers and
    /// the static values they had. `graph` is a graph of the program the group is made over.
    GraphId openVersion(const GCGraph &graph);
    /// The member's transaction, to build the graph in.
    GraphTransaction &transaction(GraphId id);
    /// Replaces the graph of a member.
    void define(GraphId id, std::unique_ptr<GraphTransaction> transaction);

    /// Places a function value of the member `graph` in the draft of the member `owner`. A
    /// member's graph object exists only when the group encodes, so the value is left out of the
    /// slot until then: the slot is a static slot of the value's type `type` in `owner`'s draft,
    /// empty until encode(), and `closureType` is the layout of the value's closure (empty for a
    /// graph function value). The answer is the Data node that reads the slot, the node
    /// materializeStaticValue would answer. encode() builds the value once its graph exists;
    /// until then the slot is Null, which the static-reference walks skip and the draft's
    /// relocation leaves alone, and nothing reads it through the draft. The group counts `graph`
    /// as a reference of `owner` where the value will stand, so the bytes, reference table and
    /// subgraphs encode() reserves and writes are the ones the value needs.
    gc_node_ref_t materializeFunctionValue(
        GraphId owner, GraphId graph, camel::core::type::FunctionType *type,
        const camel::core::type::TupleType *closureType);

    /// Makes the graphs of `program` that the group's program lacks visible to the members (the
    /// specializations and copies the transformation made on the way, which members call).
    void adopt(const Program &program);
    /// Encodes all members.
    void encode();
    /// The members, in the order they were reserved.
    const std::vector<GraphId> &ids() const { return order_; }
    /// The graph encoded for `id`.
    GCGraph *encoded(GraphId id) const;
    /// The program of the group: the graphs of the program it is made over, and the members
    /// once encoded, the first one reserved as its root. A draft names a member by the id
    /// reserve() returned -- a call's callee, a function value's slot -- and it resolves in this
    /// program once the group is encoded.
    const Program *program() const { return program_.get(); }

  private:
    struct Member {
        RuntimeDraftIdentity identity;
        /// The member's graph, held the way every graph is: by the transaction it is built in.
        std::unique_ptr<GraphTransaction> transaction;
        GCGraph *encoded = nullptr;
    };
    /// A function value a member holds of a graph the group builds: `owner`'s draft has it in
    /// static slot `slot` (Null until encode() fills it), and its closure has the layout
    /// `closureType`.
    struct PendingFunction {
        GraphId owner                                   = GraphId::Invalid;
        GraphId member                                  = GraphId::Invalid;
        size_t slot                                     = 0;
        const camel::core::type::TupleType *closureType = nullptr;
    };

    Member &member(GraphId id);
    const Member &member(GraphId id) const;

    camel::core::context::context_ptr_t context_;
    std::unordered_map<GraphId, std::unique_ptr<Member>> members_;
    std::vector<GraphId> order_;
    std::vector<PendingFunction> pendingFunctions_;
    /// The group's program, and the root that holding it in C++ takes (ProgramHold).
    ProgramHold program_;
    bool encoded_ = false;
};

// A session hands out the graph it edits by reference, and a pass binds what it is given for as
// long as it edits: an accessor that returned the graph by value would put the graph of a
// temporary transaction in the caller's hands, and nothing at the call site would say so.
static_assert(
    std::is_reference_v<
        decltype(std::declval<RuntimeGraphDraftSession &>().edit(std::declval<GCGraph *>()))>,
    "RuntimeGraphDraftSession::edit hands out the graph by reference: a caller binds it and keeps "
    "it, so a graph returned by value would be a temporary's.");

} // namespace camel::runtime
