# Camel Design Principles

This document holds the rules of the Camel language: what Camel is, what each construct is on the graph, how a program is evaluated and how it produces effects, what types and numerics promise, and what passes and libraries may do. It is normative: each entry gives a rule and one sentence of reason. The full spelling (syntax, boundaries, diagnostics, examples) is in `docs/reference/`, and the trade-offs and derivations are in the design groups at `docs/design/<group>/README.cn.md`. Those documents obey this one and cite it without repeating it. When an implementation, another document or a test conflicts with this document, this document prevails and the conflict is recorded as a defect; semantics are not changed to make a test pass.

Read this document before changing semantics, passes, schedulers, exporters or program transformations. Questions this document does not cover, and the questions listed in section 16, are not decided ad hoc. Section numbers are fixed; code, tests and documents cite them as "design principles N.M". An entry marked as a "tendency" is not a hard rule and is not implemented or checked as a prohibition.

---

## 1. What Camel is

**Why Camel exists.** Hardware is becoming more heterogeneous and more parallel, and a language that is to be a generation ahead in expressiveness cannot be a patch on the imperative model. Today's compilers and machine learning systems already work on graphs, but the graph is captured or guessed from imperative code: order comes from the order of writing, `yield` hides inside control flow, and data-dependent branches and loops are either unrolled at capture time or break the capture. Every place the system cannot see through is a place it cannot move to another device, run in parallel or fuse. Camel turns this around: the graph is the program, and order comes only from data dependence and from conflicting accesses to the same resource. The criterion: whatever decides which part of the graph runs, when, and whether, is written in the structure of the graph, and the engine and the passes read it directly (2.2).

Graph-nativeness is the central feature, and everything else is its natural product:

- **Only the computational intent is modelled**: a program describes "what to compute and who depends on whom"; recomputation and configuration are handled by operators, the runtime and passes.
- **The graph is native, not a product**: what the source writes is the graph; it is not captured or recovered from code in another language.
- **Graph transformation and optimization are written in Camel itself**: rules, facts, whole-program transformations, differentiation and batching are all Camel programs, and so are graphs. C++ keeps only a graph kernel as small as possible, and everything put in the kernel needs an explanation of why Camel cannot write it; what the language cannot express is first a reason to widen the language. A native operator has only two possible identities: acceleration (it is only faster, and promises nothing beyond the equivalent Camel function: atomicity, order and visibility are the same) and primitive (something Camel cannot do, such as calling the operating system or touching hardware; for every extra one, ask what the language lacks). The rewriting passes of the core and of the standard library are all written in Camel, with the C++ implementation kept only for comparison; passes of back ends, exporters and third parties may use C++ (14.4).
- **A pass is a function, a function is a graph, and execution is rewriting down to the empty graph**; compilation only turns source into a graph (10.1).
- **Language elements correspond directly to the graph**: when designing any construct, first answer what it is on the graph; if what it looks like on the graph depends on what is written inside it, it should not be in the language. No syntactic sugar imitates traditional control flow; spellings whose meaning is unambiguous (such as comprehensions) are the exception.
- **Not limited to AI**: Camel is a graph-native general-purpose language, and AI is its primary application domain.
- **There is only one language**: types are values at compile time, and a type function is an ordinary function that runs at compile time, using the same constructs as the value level; generating code from the structure of a type, graph transformation, rules and scheduling are likewise written in the host language (7.5, 7.6). A shorthand is only another spelling of the same semantics and carries no rule of its own.
- **Passes may change semantics**: a commit guarantees only that the graph is well formed, the result is deterministic and the promises hold (the red lines); preserving meaning is the contract of certain passes (such as `std::opt`) and is checked by differential testing (10.5).
- **Red lines are few, and each has an enforcement mechanism**:
  1. A Camel program cannot produce a structurally broken graph (exits present, no cycles, no crossing of regions, port types matching) -- checked at commit, in the regions that were touched and their ancestors (11.3).
  2. A back end sees only a graph in the executable state (one writing per value, no cycles, correctly typed) -- checked at the entry of the back ends and of the export passes.
  3. Rules pass checking before they enter a library; analyses satisfy the merge law and monotonicity (11.2).
  4. Results are deterministic, except for the nondeterminism that `each` and `nondeterministic` declare (4.2, 8.6): between conflicting nodes there is always an order (commit check); parallel work is committed in a fixed order; saturation and extraction follow the canonical order.
  5. Unless `nondeterministic` is granted, numeric results on the same device are reproducible bit for bit.
  6. Promises (`pure`, `uses`) are not violated -- the compiler checks them; at commit it checks again that the resources a function body accesses and the graph does not bind are all written in the effects of the signature.
- **Every rule written as "must" has a check whose cost is under control**, in three tiers by cost: there is no opening in the interface; a runtime check; a test-time check. What cannot be checked in principle is written as a **contract**, and the guarantee holds only for the parts that keep the contract; a "convention" is likewise not a guarantee.
- **No forward compatibility before 1.0**: a removed spelling leaves no alias, no transition layer and no diagnostic pointing to the new spelling. The compiler keeps no "to be supported later" style of rejection: a spelling is either implemented, or an ordinary syntax error, or replaced by a named diagnostic that states the language rule.
- **Normative text states only the rules in force**: this document, the reference, the design documents, code comments and diagnostics are written in terms of the language itself, with no dates, bylines, task numbers or provenance, and no status marks such as "target" or "unimplemented"; provenance is kept only in the principles log. A diagnostic may cite a section of this document or of the reference.
- **Its own libraries are written in Camel as far as possible**, which exposes the language's shortcomings and absorbs common needs into the core (8.8).

---

## 2. Programs and graphs

Reference: `docs/reference/graph.cn.md`; design: `docs/design/graph-model/README.cn.md`.

### 2.1 Language elements and the graph

Reason: designing or understanding any construct starts from "what it is on the graph". The table below is a summary; the full correspondence for each construct and the behaviour that follows from it are in section 12 of `docs/design/graph-model/model.cn.md`.

| Language element | What it is on the graph |
|---|---|
| Expressions, operator calls; functions, lambdas | Nodes and data edges, evaluated by dependency; subgraphs, and a function value is "graph + captured values + environment table" (2.3) |
| `sync` blocks; effects on the same resource | Sync edges; order edges (3.3, 3.4) |
| Generic functions, type functions | Subgraph templates, evaluated at graph construction; the graph holds only concrete instances (7.5) |
| `var`, reads, assignment; construction and path update; `edit`, `:=` | No node (SSA); one `put` node; a draft is a local resource of the block (3.5, 11.3) |
| `if`, `match`, `??`, `!!`, `->`, `x!`, `&&`, `\|\|` | One branch `PICK`, one region per arm; narrowing and `match` are the same graph |
| `T?`, `T!`, `enum`; `fail`, `try` | Wrapping nodes; operators that produce faults (type `never`), and a `try` block is a subgraph whose exit turns a fault into an error value (3.6) |
| `each` (including `arrived`, `by`); `loop`, comprehensions | An `EACH` node; a `LOOP` node (4.2, 4.3) |
| Streams `T..` | Not a new node kind: the type of a sequence output port is `T..` (section 5) |
| Tags `#`; imports, `namespace` | Compile-time facts that produce no node; they decide only name resolution and execute no code (sections 6, 10) |
| Passes | Functions that turn one graph into another (section 10) |

### 2.2 The structure of the graph

- **There are no node references across graphs**: between graphs there is only "a graph refers to a graph" (a call): top-level functions of a module and their generic instances are referred to by name and resolved through the function value's environment table; everything else (lambdas, products of transformations, graphs created at run time) is referred to by value (2.3). Every design is checked against this first.
- **Eleven kinds of node**: `DATA`, `PORT` (values); `OPER`, `FUNC`, `CALL`, `BIND` (computation); `PICK`, `JOIN`, `LOOP`, `EACH` (structure); `GATE` (ordering). `PICK` chooses one of several regions to execute, and `JOIN` makes several regions hand out in turn and joins them into one sequence. Repetition goes only through `LOOP`, `EACH` and recursion; every call of a function value is a call node on the graph, and if an operator needs to call a function value internally, the graph is missing something, and what is added is graph.
- **Structure nodes own regions**: a region is a subgraph with its own exits, one value per exit; what a repetition hands out is the values of the rounds arranged by position into a sequence, whose type is an array or a stream.
- **A subgraph exit has only three behaviours toward faults**: pass them to the outer level, terminate with a location (the root function), turn them into an error value (`try`). The behaviour of an exit is part of the graph, and the runtime handles faults only by it (3.6).
- **Ports are declared in groups**, and readers take them by group name, not by computed position.

### 2.3 The data model of the graph

- **The data model is the most important design**: clear, stable and public; the module cache, passes written in Camel, GPU kernels and `std::cpp` are all built on it. Node attributes belong to this public model, and passes written in Camel can read and write them; the internal representation of the compiler core is not public and may change completely for speed and memory.
- **Only general concepts at the language level are accepted**: when a library needs something, ask first: can it be derived from the graph (if so, do not store it; storing it is a second truth); is it an intent the user wrote (if so, use a tag); is it a type; only if it is none of these and general is a field added. The result of a transformation depends only on the content of the input graph, not on where it came from, nor on marks the user cannot see: a graph is a value.
- **Graphs and programs are immutable values, and a program is the function value `main`**: a function value is its graph, its captured values and an environment table; the environment table binds each top-level name it refers to by name to a graph, and is shared structurally between function values. A modification yields a new graph, `edit d from f` hands out a function value with a new environment table, and whoever holds `f` is unaffected (11.3); the identity of a graph is its content.
- **The only standard intermediate representation is the graph**: semantics are defined by the graph alone; execution plans, bytecode, machine code and scheduling structures are derivatives that back ends compute from the graph and carry no semantics. An execution plan is the cacheable result of the computation shared by the back ends (which nodes are used, what each waits for before executing, the region structure, tail calls, the paths faults travel); it is code reuse between back ends, not an intermediate layer the back ends must follow, and a back end may also compute directly from the graph. When results disagree, the semantics of the graph prevail, and the derivative may be the one that is wrong; consistency is pinned by differential tests against the reference back end.
- **Types produced by a pass are equal to types written in the source**, and enter the graph and the whole-program instance table as usual.

### 2.4 Capacity and budgets

- **A single graph has no capacity limit**; running out of memory is a resource limit and is reported with a location (3.6).
- **The number of inputs of a single node has a format limit of 65535**; exceeding it is a resource limit and is reported with a location.
- An expansion that cannot stop is stopped by an adjustable budget of the pass doing the expansion (the number of rounds of `std::macro`, the number of rounds and nodes of saturation).

### 2.5 Exporting a graph as source

- **A graph is not required to be writable back as source**: passes can produce structures the source cannot write; the meaning of a graph is defined by the graph itself.
- **A tag follows the declaration it is attached to**, and `std::cml` writes all of them back; tags are not classified by "who will read them", and no separate place is set up for any one tag.
- **`std::cml` works on a best-effort basis**: a structure that cannot be written is reported honestly with its location and reason, and no new spelling is invented for it.

---

## 3. Evaluation and effects

Reference: `docs/reference/evaluation.cn.md`, `docs/reference/statements.cn.md`, `docs/reference/errors.cn.md`; design: `docs/design/evaluation/README.cn.md`, `docs/design/values/README.cn.md`.

### 3.1 Evaluation by dependency

- **Order is decided only by dependence and conflict**: starting from the result, the nodes reachable along data edges or sync edges execute; order edges only order, and do not pass on "being used". Among the nodes that execute, the order obeys all three kinds of edge at once. A node executes if and only if a node that executes in its region uses it; dependences are read from the graph at compile time and do not change with runtime choices. Freely arrangeable computation (3.4) is not bound by this.
- **There are three kinds of edge**: data edges (where a value comes from); sync edges (between adjacent statements in a sync block, between the `GATE` at a region exit and the writes the region owes, and between a read of a resource and the writes before it, 3.3); order edges (when both ends execute, the former is before the latter).
- **Writes run with their region**: when a region executes, all writes inside it to external resources and handles (3.3) execute, whether or not anyone reads the written result; whether the region itself executes is still decided by need as usual, so writes in an arm not chosen, in a function not called or in a stream not consumed do not happen. Reason: external resources outlive functions and programs, and a reader of a handle may be outside this graph. When it builds the graph, the front end puts a `GATE` at the region exit, and the nodes that write an external resource or a handle are its sync predecessors; from then on, execution and cleanup go only along edges. This rule constrains execution and the cleanup at commit; it does not constrain passes: a pass may change semantics (section 1), and an edit that names a write may delete it (11.1); passes that preserve meaning keep them, which is the contract of those passes themselves (10.5). The effects of a repetition that hands out a stream happen at the place of consumption (section 5); when a statement position hands out a stream with effects and nobody consumes it, not one round runs, and the compiler gives a diagnostic with a location and does not supply a consumer for the program.
- **What is executed on demand is pure computation, assignment to names and reads of resources.**
- **Output and debugging are kept apart**: `print` writes `console`; `debug::print` writes the resource `observed`, does not change the function type, and does not cause a value nobody uses to be computed.

### 3.2 A function's behaviour is decided by the function itself

- **A call only places the function's subgraph in a larger graph and does not change its structure**: an outer `sync` does not extend into the called function.
- **Pure computation is deterministic**: an operation whose result varies with time, scheduling or the outside world is either an effect (such as `now()`) or nondeterminism the program accepts explicitly (`each`, `each arrived`, and `nondeterministic` of 8.2). Optimizations that reuse results depend on this.

### 3.3 Resources, `uses` and `pure`

- **A resource is mutable state that can be accessed** (`var` is not one). **A read is a dependence, not an effect, but it is an access, and it is recorded in the type; an effect is a write**, and it is used by the region it is in (3.1). Resources are divided into handles and external resources (criterion: whether the state, besides the program itself, is seen or changed by anyone else), with the same rules; an external resource is declared by a library with `resource`, and is taken as unchanged between two writes by the program itself, which is a convention, not a guarantee.
- **A resource is part of a function's type**: `uses fs` only reads, `uses var fs` only writes, and a function that does both lists both; the resources of a Camel function are inferred by the compiler from the function body; in a type there are four spellings: none (open), `uses S` (at least), `uses only [...]` (only those listed), `pure` (writes no resource, including those brought in through parameters); inference always has a unique result; a function type with no clause is generic over resources, and different resources are different instances (14.3). `pure` promises only not writing, and may read anything. The type of a closure mentions all the handles it captures, so ordering and which writes cannot be deleted depend on the type alone. A native implementation is written `native func f(…) => T … from 'uri'` (without `from` it is a compile error; passes implemented in C++ are written the same way, 10.1), declares resources and purity in the signature, writes `panic` if it may fault, and if none of these is written it is treated as a "global" resource.
- **Conflicting accesses are ordered automatically**: two accesses to the same resource conflict if at least one of them is a write, in written order within the same function body; **effects on different resources have no order between them**, and if one is wanted, write `sync` (3.4). **A read depends on every write to the same resource before it**, so a read that executes sees a complete state; a write covered by a later whole overwrite through the same reference value cannot be read, and is not among them. `readonly` is read-only, `observed` is write-only and semantically equal to doing nothing; what a pass may do to writes is decided by the equations the operation declares (`unordered`, `idempotent`, `overwriting`).
- **A resource has no type; the type belongs to the reference, written with `&`**: a resource is an order chain on the graph, and what a program holds in hand is a reference to it (a handle). Named reference types (`type X& = T`, `type X&`, `type X& of P`) each have an identity, and only the name is written where they are used; an anonymous `T&` is compared structurally; a reference is made only through `ref(v)` and library functions that hand out a reference. Different reference types are never the same one; two values of the same reference type are always in written order, unless they can be proved different. A reference may escape, and the escape is written in the type. An access through a derived reference `type X& of P` is an access to the owning `P`, ordered by the chain of `P`; when `P` is the draft of a block, it cannot leave the block (11.3). **A reference's state holds no reference** (statically checked), so values form no cycles and counting is enough for reclamation.
- **Concurrency needs no `async`/`await`**: independent computations and effects that are unordered or on different resources may proceed at the same time, with the same semantics as executing one by one in some legal order; **a race appears only where the program declares it**: only `each` gives up the order between different rounds (4.2), and the strongest consistency tool is `do atomic`.
- **Cancellation is simply no longer being used**: a node no longer used does not start, and effects that have already happened are not rolled back. **Waiting is one access to the clock**, and does not occupy an execution unit.

### 3.4 `sync` blocks

- **`sync` means that the effects of the statements written directly in the block certainly happen, and happen in written order**; whether the block itself executes depends on whether it is needed; pure computation has no observable order (as-if). It is a timeline that exists only inside the block, that is, an anonymous local resource, and it does not enter the function's effects.
- **Not inherited inward**: the arms, loop bodies and nested blocks inside follow their own spelling; the meaning of a block does not change with where it is written.
- **Faults and non-termination are observable**, and, like effects, occupy a place in the written order.
- **Freely arrangeable computation** is computation that is pure, does not read resources the program writes, cannot fault and is known to terminate; this is a predicate used the same way everywhere, passes compute early only what it holds for, and the rest is handled as refinement (10.5).
- **Naming counts as using**: writing only a name in a block (`a;`) counts as using it, and a pass that preserves meaning can neither delete it nor move it.
- **Timing is making evaluation one access to the clock**; `time::timed` is an ordinary library function.

### 3.5 Names, state and memory

- **Naming, writing a resource, and changing a piece and putting it back are three different things, each with one spelling**: `=` only gives a name a new value, produces no node and is not overloaded; writing a resource is a call; "read once, change, write once" uses `edit d from source { … }`. Reason: a draft is thawed from its source and is not equal to the source, while `=` everywhere means that both sides are the same value. When the draft in a block is a value, `=` and path assignment are used; when it is a handle, operations are called on the handle; `:=` is a one-statement `edit` on a handle. **Assignment is a statement and has no value.**
- **A draft is a versioned value**: at the head of the block `operator edit` is called, at the end of the block `operator commit` is called, the draft cannot leave the block, it is frozen exactly once, and if that fails it is not frozen (11.3).
- **Construction, update and nested update are one operator, `put`**; whether it is done in place is decided only by the execution plan.
- **Local mutation has only one pattern: thaw, local resource, freeze**; `sync` and `edit` are both it, and from outside the whole stretch is pure; no mechanism is invented for any single kind of mutable object.
- **`var` is a name that is rebound, and the value is immutable**, always turned into SSA; when nobody shares the value it is updated in place. The only truly mutable and shareable state is the reference `T&` and external resources. **`let` is a name that cannot be rebound.**
- **Mutability is written at the declaration**: to change the caller's name, the parameter is written `var` (the value goes in, a new value comes back), and two `var` arguments in the same call starting with the same name is a compile error, so there is no aliasing.
- **State flowing as values is the preferred spelling** (loop-carried, a function that takes the old state and returns the new state, `with` injection); **a closure captures values**, and cannot assign to a name outside.
- **A reference that does not escape is rewritten into value wiring by the meaning-preserving passes in `std::opt`**, so local mutable state pays no cost.
- A module has only declarations at its top level (14.1); `var` may be used inside a function being differentiated (12.1).
- **Memory management does not enter the semantics**: a value has no observable identity, and neither the time of reclamation nor whether it is reclaimed is observable; immutable values are reclaimed by counting, and the values of a program form no cycles.
- **In-place update is a performance promise, not semantics**: an operation that semantically returns a new value always hands out a new value; when the old value is not used again, the implementation guarantees that it is done in place, decided by the execution plan, and no separate in-place operator appears on the graph.
- **A data block** contains no references (guaranteed by the type system), has a fixed address and carries a count; it is the memory mechanism shared by arrays, `Bytes` and others.

### 3.6 Errors and faults

- **An error value is a fixed built-in structure** (kind name, message, location), written `T!`; `T?` and `T!` are two built-in `enum`s.
- **Errors and faults are two different things**: only operations declared as possibly failing return an error value; integer division by zero, out-of-bounds access and excessive recursion depth are faults. Reason: otherwise every division and every index would have to handle errors. `fail('Kind', message)` produces a fault, of type `never`.
- **A fault is a value that propagates along dependences**: computations that depend on it do not execute, and those that do not depend on it execute as usual, including external accesses, so apart from the unordered execution that `each` declares, which effects were executed is deterministic; when several faults occur at once, the first in the canonical order is reported (10.4).
- **`try { … }` turns the faults produced in the block into error values**: the boundary must be the boundary of a subgraph, and the origin is decided by activation; effects are not rolled back; resource limits are not converted, because they depend on the machine and configuration and converting them would violate red line 4; passes do not take this boundary apart (10.5).
- **`panic` declares that a native operator may fault**; a function with a body does not write it, and "whether it may fault" is a fact derived from the graph.
- **An unhandled error value that reaches the exit of `main`**: is printed to standard error, and the exit code is non-zero; diagnostics are always written to standard error, once each. A timeout is a configuration of the call and returns an error value, not a fault.

### 3.7 Nullable

- **"May be empty" and "may be wrong" are two dedicated built-in forms**, `T?` and `T!`, each carrying one flag, which can be taken apart only with `??`, `!!`, `->`, the suffix `!` and the fixed patterns of `match`.
- **A value is wrapped automatically where it enters the position of `T?` or `T!`**; wrapping is not a conversion and always succeeds, and the opposite direction never happens automatically; in the non-empty arm, `x` is a `T`, the same graph as `match`.

---

## 4. Structures on the graph

Reference: `docs/reference/expressions.cn.md`, `docs/reference/repetition.cn.md`; design: `docs/design/structures/README.cn.md`, `docs/design/execution/README.cn.md`.

### 4.1 Branches and `match`

- **An `if` without `else` has no value itself**; when one arm has no value and the other is a `T`, the branch is `T?`.
- **`match` must have a default branch** (except when the fixed patterns of `bool`, `enum`, `T?` and `T!` are all listed); the compiler does not append arms the user cannot see; if a guard is false, the next `case` is tried.

### 4.2 Repetition and parallelism

**The two repetitions and their values**

- **There are two repetitions, each with one node and one expression**: where each round uses the result of the previous round or produces effects in order, it is `loop` (`LOOP`, 4.3); where the order between different rounds is not fixed, it is `each` (`EACH`).
- **The value of a repetition has only one form: the values of the rounds arranged by position into a sequence**: the value of `each` is `map`, the value of `loop` is the state after each round (`scan`); when the value of the body is `void`, the value of the repetition is `void`, and for a repetition that is traversed for its effects, its writes run with their region (3.1).
- **Whether an array or a stream is handed out is decided by the expected type**, and with no expected type it follows the iteration space; to process an array lazily write `->stream`; an array can go where a stream goes, and a stream cannot go where a value goes (section 5). Whatever `for` can traverse, `each` can traverse, and so can a stream.

**What `each` declares**

- **`each` is the program's declaration that "the order between different rounds is not fixed"**: accesses of different rounds to the same resource may interleave, and each access is atomic by itself; assigning to an outside `var` in the body is a compile error.
- **There are only two numberings**: by position by default, with a deterministic result; `each arrived` numbers by arrival, and is the only spelling that makes the result vary with scheduling. `by key` is grouping by key (section 5).
- **When a round faults**: the fault at the smallest numbered position in the result sequence is reported, and the result is deterministic; whether the effects of rounds with larger numbers happen varies with scheduling.
- **When a round starts and stops**: every round whose outcome can still affect the result being asked for counts as asked for, and may run first; once the result is determined no new rounds are started, abandoned rounds do not go further, and nodes already executing run to completion. `loop` is strictly on demand.

**How much to take**

- **Early stopping is taking the first element of a sequence, `->first`**, with value `T?`. **Computing only as far as what is asked holds only for streams**: a stream advances on demand, and once the result is determined no new rounds are started; this is semantics, not an optimization; an array is a value as a whole, and all rounds execute.
- **A comprehension is a loop that collects in index order, and always hands out an array**: the square brackets are just the array literal, and when the source is a stream the whole stream is read (equal to asserting that the stream is finite), which is the most direct way to gather a stream; `collect` is an ordinary library function whose body is `[x for x in s]`, and `s as T[]` is just one example of giving an expected type with `as`.
- **All repetition in libraries is written in Camel**: `each`, `loop`, and comprehensions plus recursion are enough; scheduling is decided by the back end, and operators do not call back into the back end.

**Where parallelism comes from**

- **Parallelism is not a spelling, it is unordered work visible on the graph**: computations that do not depend on each other (3.3), the different rounds that `each` declares, and the permission that the two kinds of pass below obtain. A name speaks of the result and not of scheduling: an ordered repetition is still parallel when its rounds are freely arrangeable.
- **Rewriting a `LOOP` into an `EACH` is an optimization**, not the semantics of any spelling: a pass cannot declare unordered work on the program's behalf; the condition is that the rounds do not conflict with each other, and that the rounds either write no resources, or cannot fault and are known to terminate (when there are writes and faults, `LOOP` stops at the round that faults, while other rounds of `EACH` may already have written).
- **Default parallelism comes from the numeric permission**: `reassociate` is allowed by default (8.3), and a pass may regroup the accumulation of `fold` into a tree; for the user's own associative operations write `pairwise_fold`. Back ends execute the graph as it is and do not change the grouping of operations, and the results of all back ends are identical bit for bit.
- **Parallel granularity is decided dynamically by parallel capacity**, not by a time threshold.

### 4.3 Loops

- **The condition and the body of `LOOP` are two regions in the same graph**, sharing one frame with the outer level.
- **A loop is an expression with state**: the state is written on the loop head, and the value of the body is the state of the next round; **the value of `loop` is the sequence of states after each round, arranged by round, not including the initial state**; to get the final state use `fold`; for a `loop` without state, the value of each round is the value of the body; early termination is written as a continue condition.
- **The type of the loop state is the type of the initial value**, or the annotation if there is one, and failing to fit is a compile error; a `var` reassigned in the loop is the same, and on the graph it is a state of the `LOOP`.

### 4.4 Splicing and spreading

- **`...` means "put a series of things into this position"**: in a type parameter list it is a pack, in an argument list it is an expansion, and in a literal or in the value of a round it is a spread (`JOIN`).

---

## 5. Streams

Reference: `docs/reference/streams.cn.md`; design: `docs/design/streams/README.cn.md`.

### 5.1 What a stream is

- **A stream `T..`**: a `T`, followed by an indefinite number of elements that arrive over time, may be infinite, and is produced on demand; it is one way of delivering the results of a repetition and does not change what the result is. Arrays, maps and sets cannot have a stream as an element; tuples can.
- **A stream is produced by repetition**: a function that hands out a stream is an ordinary function, and the repetition delivered as a stream in its body produces that stream; on the graph a stream is not a new node kind (2.1).

### 5.2 Advancing on demand

- **The meaning of a stream is defined by the fused loop**: the producer goes on only when the consumer asks for the next position, which is where backpressure comes from, and infinite streams are legal; an executor may go faster, only where it cannot be observed. For a stream produced by `loop`, resident execution keeps three rules: effects follow the order of the elements; the source is read only when pulled; when element k faults, all effects before k have happened and none after. The rounds of `each` may start before the consumer asks, with no order among them (4.2).

### 5.3 Effects and consumption

- **An effect belongs to a computation that has not yet executed, and happens at activation**: a stream, like a function value, records its resources in the type; defining a stream executes no effect; when a stream is consumed in several places, each drives the producer once on its own, and to execute only once, collect it explicitly into an array; a stream takes no part in common subexpression merging or equivalence saturation; a lambda cannot capture a stream (a stream is an input of a region), and a stream is passed in as a parameter.
- **State of the outside world has only two ways of existing on the graph: streams and thaw-freeze**: dealings with the outside are streams, and local modification and handing out once is `edit` (3.5); a source that is gone once read is only read as a stream and written as a destination, and a compile-time warning is given when such a stream is consumed in more than one place.

### 5.4 Arrays, grouping and faults

- **An array can go where a stream goes, and a stream cannot go where a value goes**: gathering into an array is written as a comprehension or `->collect` (4.2).
- **Grouping by key, `each … by`**, releases the order between different keys, while within the same key the original order still holds; the window `segments` and the merge `merge` are library functions.
- **Faults on a stream**: when the producer faults in round k, the stream ends at position k with that fault; reverse differentiation of a function that hands out a stream requires the stream to be finite (12.1).

---

## 6. Syntax and functions

Reference: `docs/reference/lexical.cn.md`, `docs/reference/expressions.cn.md`, `docs/reference/statements.cn.md`; design: `docs/design/operators/syntax.cn.md`, `docs/design/types/functions.cn.md`.

### 6.1 Lexing and statements

- **Angle brackets that touch**: `f<a>` is `f` with arguments, and `f < a` is a comparison. **Spacing shows how tightly things bind**: what touches binds tightly, and the grouping you see is the real grouping (`a + b->f` is `a + (b->f)`). A newline ends a statement; when a symbol with two identities appears at the start of a line, it takes the identity that starts something new.
- Comments use only `//` and `/* */`; `///` above a declaration is its documentation.

### 6.2 Operators

- **`&&` and `||` cannot be overloaded and are translated into branches**, and the right side is evaluated only when needed; `&` and `|` evaluate both sides and can be overloaded.
- **Unary minus is always an operator** and is not merged into literals; `^` binds one level tighter than multiplication and division and is right-associative; `==` and `!=` compare arrays, tuples and structs by content, `===` is element-wise equality, `<`, `>` and so on compare element by element on numeric arrays; `a op= b` is `a = a op b` and is a statement.
- **`...` puts a series of things into this position** (4.4); **a range** `a .. b` is closed on the left and open on the right, with value `Range` (7.4), and there are no floating-point ranges; `f <> g` runs `f` first and then `g`.

### 6.3 Operator overloading

- **Users may overload operators**; `&&`, `||`, `??`, `!!` and `->` cannot be overloaded; a user's overload that is more specific than the built-in one takes priority.

### 6.4 Functions and parameters

- **Two kinds of parameter are distinguished at the language level**: properties to configure (`with` parameters) and inputs to process (ordinary parameters); the configuration that the members of an object hold in other languages is a `with` parameter in Camel.
- **Angle brackets are used only for configuration**: the `f` of `xs->map<f>`, weights and hyperparameters use `with`, while the data that flows through and the function being transformed (such as the function `grad` differentiates) are ordinary parameters; the default behaviour of a transformation follows from this (`grad` differentiates with respect to the weights, and batch mapping acts on the data with weights shared). A value argument in angle brackets is written `const <expression>`, and the rest are read by type.
- **`f<w>` is partial application**, and a `with` parameter is not a generic parameter; `constas` may be written on any parameter, and whether a parameter can enter a type depends only on whether it is `constas` (7.4).
- **Parameters may have default values and arguments may be given by name**, with the same rule for ordinary and `with` parameters; overload selection counts the `with` parameters. A function named at a position whose function type is written takes the defaults for the parameters it has beyond that type; a function value itself carries no defaults.
- **The return type is always written `=> type`, and a signature is "name + function type"**; `=>` followed by a type reads as "hands out", and followed by a value reads as "maps to". A lambda is written `func (parameters) { … }`: curly braces are always the function body, and the last statement is its value. A pipeline may carry extra arguments: `x->f(a, b)` is `f(x, a, b)`.
- **The applicability condition `when`** is a compile-time predicate; if two candidates both apply to the same call it is an error, and no choice is made by written order.

---

## 7. The type system

Reference: `docs/reference/types.cn.md`; design: `docs/design/types/README.cn.md`.

### 7.1 Basic types and numeric types

- **Numeric types**: `i8`…`i64`, `u8`…`u64`, `bf16`, `f16`, `f32`, `f64`, `c64`, `c128`; `int` and `float` are another spelling of `i64` and `f64`.
- **There is no implicit conversion between numeric types**, and likewise none between array element types; only literals take their type from context, taking in turn the expected type, the type of the other operand of a binary operation, and the default type. Overload selection first takes an exact match, then lets literals take the type of the parameter, and having more than one candidate at any step is an ambiguity error.
- **The length of a literal array enters the type**, and a constant index out of bounds is a compile error; operations between literals are computed at compile time on exact values, rounded once at the end to the target type, and failing to fit is a compile-time error.
- **Integer arithmetic wraps by bit width, and integer division by zero is a fault; conversion uses the type name**, and when the target is an integer, failing to fit is a fault, and when the target is floating point, it rounds by IEEE (8.1).

### 7.2 Named types and structural types

- **Structs with a name, and `enum`s, are named types**, whose identity is the name plus the module that declares them, and between which an explicit conversion is required even if the structure is the same; tuples, arrays, function types and `type name = existing type` are compared structurally; a struct value without a name can be used directly as a named type with the same structure.
- **Structural types are finite**: a struct or a tuple cannot directly contain itself, and recursion through arrays, maps, sets or `enum`s is allowed. Reason: the computation of type functions therefore terminates by structure.
- **Function values and types have no identity**, and one cannot compare whether two function values are equal.
- **A resource is part of function types and stream types, and compatibility is by subtyping**, and subtyping works only at the positions of `uses only` and `pure` (3.3); the key of an instance distinguishes by resource (14.3).

### 7.3 `enum`

- **Sum types are done as Rust's `enum`**: variants may carry data, may be generic and may be recursive; when `match` lists all the variants there is no need to write `case _`; variants are not distinguished by the type of the value; no node kind is added on the graph.

### 7.4 Multi-dimensional arrays and dimensions

- **The native multi-dimensional array is a core type** `T[dimensions...]`, with value semantics, and `f32[m, n]` is a whole object; rank 0 is the element itself. A dimension name is bound automatically where it first appears in a parameter type; a value enters a type only through `constas`, and there are no dependent types; the integer key a `static for` expands to is already a compile-time number and may be written in a dimension too; a named dimension produces no new instance. The shape written in the declaration is the type of the value: an array of unknown shape is converted explicitly with `as` and checked. Shape checking is the core's responsibility, and element-wise operations, matrix multiplication and reductions are library functions; arrays and other types have only one set of semantics, and differences come only from the element type.
- **Element-wise operations align by broadcasting; indexing and slicing are dispatched by the type of the value written for this dimension** (`int` takes a position, `Range` slices, an integer array picks by indices); negative indices are not supported; out of bounds is a fault, but a compile-time error when the length is known at compile time and the subscript or slice bound is a constant. **A range is a value, not an array** (the named type `Range`).

### 7.5 Generics

- **A generic function is a subgraph template, instantiated by argument types**: each set of concrete types gives one subgraph whose types are all concrete, and the function body is checked at that time; type parameters are declared in the function head (`first::<T>`), and are usually inferred from the arguments.
- **A generic function may appear wherever a function is expected, and may also be a value without being instantiated**; instantiation is deferred until the type variables can be determined from context, and is produced by the compilation unit of the caller (14.3), and the runtime does not dispatch by type.
- **Exported non-generic functions and recursive functions must write the return type**: the signature of an exported function is the interface of the module.
- **Operations that expand by the structure of a type are written with generics and are not compiler built-ins**: `match type`, `static for`, `static loop` and variadics are expanded at instantiation, and an instance containing them is inlined into the caller automatically.

### 7.6 Type functions and primitives

- **Computation at the type level is always written as type functions**, symmetric with ordinary functions: what `func` defines and `f(...)` calls is an ordinary function, and what `type` defines and `F<...>` calls is a type function, distinguished only by whether the result is a type or a value. A type function appears only at type positions, its body is evaluated at instantiation, and a failure is a compile error at the place of instantiation; when a value may be one of several, use a tagged `enum`.
- **Types enter value code in only two ways: `::<T>` and `typeof`**, so `f<...>` at a value position is always a context parameter, and `F<...>` at a type position is always a type function call.
- **Primitives are used only for what the host language cannot express** (`::<T>`, `constas`, `typeof`, `fields T`, deriving an `enum` from a tuple of types, and a few type functions without a right-hand side); what can be computed from primitives is written in a library and is not a keyword. When a type function without a body has no module that answers it, `TypeFunctionNotApplicable` is reported at the place of use. A type function that can be written is written in Camel, with only one definition; the C++ entry is left for third-party extension libraries, which keep the same contract (8.8).
- **The values of compile time are a closed set**: the `constas` parameters and the `with` arguments of rules must be compile-time values, and since they enter the key of an instance, they must be computable, comparable, storable in the cache and printable in diagnostics.

### 7.7 Name lookup in generics

- **Names are looked up lexically at the definition**; when an operation is applied to a value that depends on a type variable, overloads are also looked up in the module where the type of that value is declared; what the caller imports is not looked at, and to change the operation, pass the function in as a parameter.
- **The operators of a named type travel with the type**: besides lexically visible overloads, the overloads **exported** by the module where the type is declared are also looked up, and likewise for a type obtained through an alias or a re-export; overloads that are not exported are not visible. The operators of a numeric array travel with its element type, and their operator module is `tensor`; when a program applies them to a numeric array it loads that module through the normal module lookup and reads its operator group, counted as a read dependency of the unit on that module's interface (in its closure and its cache key), and imports none of its names.

### 7.8 Variance

- **Generic types are always invariant**: `int[]` cannot be used as `int?[]`; implicit wrapping happens only on leaf values.

### 7.9 Explicit type arguments

- **A type parameter that appears only in the return type is inferred from the expected type**; when it cannot be inferred, write `f::<T>(x)`, in the order declared in the function head, or by name as `f::<T: int>`; written together with a `with` argument it is `f::<T><w>(x)`. The parameter and return types of a lambda can be inferred from context, and when they cannot be, annotations are required.

### 7.10 Every value has a definite type

- **After compilation every value has a definite type**: to accept several types use a type parameter, to put values of different types side by side use a tuple or a struct, to read JSON of known shape use `decode_as`; types are judged only at compile time.

### 7.11 Specialization and recursion

- **An undetermined dimension length does not take part in specialization by type**: an exact length is a property of the value and does not enter the key of an instance.
- **The fixed point of recursion**: along a call cycle, instantiating the same function again with the same key reuses it; when the type arguments of a new key grow in structure, a dedicated diagnostic is reported immediately at the first growth; a depth limit serves only as a backstop.

---

## 8. Operators and the numeric contract

Reference: `docs/reference/types.cn.md`, `docs/reference/tags.cn.md`; design: `docs/design/operators/README.cn.md`.

### 8.1 The canonical algorithm

- **The baseline is the canonical algorithm, not the implementation of any machine**: addition, subtraction, multiplication, division and square root are each correctly rounded by IEEE at every step, strictly in written order, and not contracted into fused multiply-add; when computed by it (`#strict` or safe mode), all back ends and all devices give identical results bit for bit; transcendental functions promise only error bounds declared one by one. The canonical algorithm of matrix multiplication is continuous fused multiply-add with k from small to large, which is its own canonical form and not a relaxation.
- **The defining graph is the specification**: a fused or hand-written implementation must agree with the defining graph of the operator, and faults agree too.
- **The payload bits and signalling bit of NaN are not part of the value**, and comparisons and tests judge only by "is it NaN or not"; floating point is always IEEE, with one rule for scalars, arrays and complex numbers: dividing by zero gives infinity or NaN and is not a fault (integer division by zero is a fault, 7.1).

### 8.2 Permissions

- **Permissions**: `reassociate`, `contract`, `approx_math`, `change_precision`, `finite_math` (the combination of `no_nans`, `no_infs`, `no_signed_zeros` and `flush_subnormals`), `nondeterministic`, `refine_accuracy`; none implies another; a module can declare only what the operator itself does, and cannot widen the permissions on the caller's behalf.
- **The grouping of a reduction is given by the code** (4.2); a pass changing the grouping falls under `reassociate`. Epsilon means machine epsilon, the relative spacing of two adjacent values `2^(1−p)`, which is a different quantity from the relative error bound of one rounding `2^(−p)`.

### 8.3 Defaults: relaxed by default, tightened by declaration

- **`reassociate` and `contract` are allowed by default, and the rest are not allowed by default and are granted with tags**; `#strict` and safe mode take them all back; element-wise array operations have the same defaults as scalars.
- **Permissions govern the changes the compiler makes, not what the user wrote**: the types and conversions written are the precision that is required.
- **Arithmetic optimization does not automatically assume there are no special values**: a rule must keep the behaviour on NaN, infinity, negative zero and subnormals, or require an explicit permission (`#requires`).
- **An f32 matrix multiplication implemented by a library on CPU is available by default just as on GPU**, provided that the result is reproducible (8.6).

### 8.4 Tightening

- `#strict` makes the function or code block it marks compute bit for bit by the canonical algorithm, using no permission. Safe mode is a pipeline parameter (`std::opt safe_fp=true` and the parameter of the same name on back ends); it is a parameter of the pass itself and does not propagate to later passes or to called functions.

### 8.5 Scope

- **A permission takes effect only on the code it is written for**: called functions do not inherit it; when inlining or expanding a defining graph the permissions are kept with the nodes; nodes produced by rules and transformations carry the permissions common to the nodes they replace (9.6); a back-end entry accepts no permissions.

### 8.6 Reproducibility

- **Two runs on the same device with the same configuration give identical results bit for bit**; practices whose result varies with scheduling must not be used unless `nondeterministic` is granted, and an operator declared as such can be used only in code that grants that permission. Bit-for-bit identity between different devices requires strict mode (8.4).

### 8.7 Special values and reductions

- **`max` and `min` adopt `maximum` and `minimum` of IEEE 754-2019**: NaN propagates, and -0 is less than +0; they are associative and commutative, and reductions may be reordered without permission.
- **Reductions**: `sum` over an empty array or an empty axis gives the identity element, while `mean`, `min`, `max`, `argmax` and `argmin` are faults (`InvalidArgument`); integer sums wrap, and a floating-point array reduction accumulates in f64 and rounds once.
- **Floating point to text has only one rule**: the shortest text in the value's own type that reads back as the same number; the text of NaN carries no sign.

### 8.8 Native operators

- **Semantic atoms and implementation atoms are kept apart**: a function's semantics have only two sources, an atomic operator or a Camel definition; execution may additionally have a native kernel: `#impl(f)` marks the native kernel `f` that implements it, where `f` is a `native func f(…) from 'uri'` declaration private to this module, and by default it is not expanded.
- **Atomic operators exist in only three cases**: dealing with the outside world; kernels that need memory and layout control the language does not expose; scalar mathematical functions. The set of atoms is minimal and orthogonal, and everything else is defined in Camel. For expression problems exposed in an implementation, the common need is absorbed into the language core and is not worked around in a library.
- **A C++ operator keeps seven contracts** (the access declaration is complete, it returns only values of the declared type, it creates no mutable state visible to the program, function values are constructed only through the kernel interface, faults agree with the declaration, the result is deterministic, the operator table is fixed after the module is loaded), enforced in three tiers: zero cost, runtime check, test-time check; what cannot be checked in principle is written as a contract, and the guarantee holds only for operators that keep the contract.
- **One record per operator, two equal entries**: the operator's signature, resources, whether it may fault, numeric semantics and other facts hang on one record in the kernel; a Camel declaration (`native func … from 'uri'`, written the same way for passes and operators) and the C++ registration interface are each one entry, and each piece of information comes from only one entry; the Camel name is for the person writing the program, and the URI is the unique identity of each concrete implementation.

---

## 9. Tags, decorators and staging

Reference: `docs/reference/tags.cn.md`, `docs/reference/graph.cn.md`; design: `docs/design/staging/README.cn.md`.

Decorators and tags are two mechanisms that differ greatly underneath, and their spellings are clearly distinguished.

### 9.1 Decorators `@`: transformation

- **`@d<a> func f` is `let f = d<a>(f₀)`**, where `d` is an ordinary function and may change behaviour. A type decorator is a type function: `@D type T = E` is `type T = D<T₀>`; with arguments the decorated type is the last type argument, and `@D<a> type T = E` is `type T = D<a, T₀>`; decorating a generic type acts on each instance, and `@D type T<X> = E` is `type T<X> = D<T₀<X>>`; when the right side is a `struct` or an `enum`, `T₀` is the named type that is declared, and when `D` hands it back unchanged `T` is that type, and when it hands back another type `T` is an alias of that type. A code block can also be decorated: the block is wrapped into a function with no parameters and called at once, and this wrapping itself does not change the behaviour of the block.
- **One per line, acting in turn from the bottom up**: the order is meaningful and is function composition; a repeated composition is defined as a new decorator function. Function decorators are lowercase, and type decorators are capitalized.

### 9.2 Tags `#`: facts on the graph

- **A tag is attached to a declaration or a node, is not "called" and produces no node**; in source it can be written only at a declaration, and after compilation passes can read, add, change and delete it (2.3, 9.6). **The language gives tags no meaning**: the meaning is defined by the library that declares them and implemented by the passes that read them; for standard tags see 9.5.
- **There are two kinds of fact: properties and relations**; a tag is declared with `tag`, `on` lists the positions it can be attached to, and attaching it to a position not listed is a compile error.
- **Facts on regions accumulate**: a node has all the facts of all the marked regions it is in, and for the same name with parameters the inner one prevails; a tag on a namespace block acts on every declaration written directly in the block that can take it, and what an inner declaration writes itself prevails.
- **A tag belongs to a declaration** (the name), and has nothing to do with how a decorator wraps its implementation; it can be attached only at the declaration and cannot be added afterwards to a declaration elsewhere. Reason: adding afterwards would let the same declaration carry different facts in different modules, and would also make the compilation product of the declaring module vary with its users (14.3).

### 9.3 Reading tags

- Tags have a set of names of their own, not shared with functions, types and values; whether a requirement-class tag (such as `#kernel`) is satisfied is checked by the passes of the library.

### 9.4 Keywords

- Modifier keywords are kept only for modifiers that change semantics (`sync`, `atomic`, `export`, `resource`, `tag`); `macro` is the standard tag `#macro` that needs no import; a native implementation is expressed by a declaration without a function body in a module, "as a whole, not expanded" is expressed by tags such as `#kernel`, and data sharing relies on immutable data.

### 9.5 Standard tags

- **Numeric permissions are tags**: `#[reassociate, contract]`; `#strict` takes them all back (section 8).
- The other standard tags: `#macro` (9.8), `#impl` (8.8), `#jvp`, `#transpose`, `#vjp`, `#vmap`, `#recompute` (12.1), `#on` (13.7). `#kernel` is a requirement tag declared by `tiles`, imported from `tiles`.
- **The basic attributes of an operator use no tags**: purity, resources and faults are expressed with `pure`, `uses`, `panic` and `T!`, and the rest is recorded on the operator record (8.8).
- **`#requires(permission, …)`** is written before a rule declaration, and the rule applies only when the code the matched node is in has granted these permissions.

### 9.6 The life cycle of tags

- **A tag is handled away by the pass that reads it**: after a pass has used a tag, the tag may no longer exist; standard tags that affect the result (such as numeric permissions) stay on the node.
- **Nodes produced by rules and transformations carry the intersection of the tags of the nodes they replace**, and widen no permission. A pass that reads tags gives a warning when it finds a tag only on nodes that have been inlined.

### 9.7 The two kinds of early computation are kept apart

- `match type`, `static for` and type functions are always completed at instantiation and are language semantics; the early evaluation of `#macro` is what the pass `std::macro` does (9.8). Type computation is not built on `#macro`.
- **`static` marks "done while building this stretch of graph"**: it means the same at three places: ordinary code, generic instantiation and the right side of a rule; it expands structure (`static for`, `static loop`, `match type`) and computes into constants the computations whose inputs are all known and which touch no resource; written before a call it expands that call, and the parts whose arguments are unknown are left as code, and `static` on a function literal expands it into a specialization. Where it cannot be done (a needed value is not known when the graph is built, or the computation faults), in ordinary code and in generics it is a compile-time error, and on the right side of a rule this application is void, and it is not quietly left as runtime code. `static` performs no access: when a function with effects is expanded the effects are left as code, and marking one access with it is an error. When the graph is built there is only one evaluator, which `static`, `when`, type functions and constant parameters all go through, and its results are the same as at run time.

### 9.8 `macro` and `std::macro`

- **`#macro` is a standard tag provided by the core**: a function it marks can be evaluated early by the `std::macro` pass, which computes static values to form a new static graph. Reason: Camel wants static graphs and full type information for the greatest room for optimization, and the need to construct graphs dynamically is met by `#macro` -- construct the static graph dynamically first, then optimize aggressively, and finally execute or translate.
- **`#macro` itself defines no stage, and is not required**: `std::macro` is a pass in the pipeline, not compile time; without it a `#macro` function is an ordinary function.
- **`std::macro` is not moved into compile time**: it executes a part of the program and may have effects. Reason: moving it into compile time would make compilation execute the user's program and effects, make the compiler carry the whole runtime, make the same source compile to different graphs in different environments, and see only constants that appear literally in the source and not constants computed by other passes. A project that uses it often writes it into the default pipeline of `.opencmlrc` or into a composed pass function; when a terminal translation pass meets a call that has not been executed, the diagnostic names that place and points out that `std::macro` can eliminate it.
- **Only compile-time constants or the return values of `#macro` functions can be handled by `std::macro`**; the effects of the function body happen at evaluation as with an ordinary function, and failure is handled as a runtime fault; the limit on rounds is adjustable and is a different thing from the recursion limit (3.6).

---

## 10. Passes and pipelines

Reference: `docs/reference/graph.cn.md`, `docs/reference/program.cn.md`; design: `docs/design/passes/README.cn.md`, `docs/design/optimizer/README.cn.md`.

### 10.1 Passes and stages

- **The whole run is a multi-stage graph rewrite**, and the stages are defined by the sequence of passes the user composes (10.2); the starting point is engineering convenience: changing the composition of passes is enough for prototyping, debugging, optimization, export and translation.
- **A pass is a function transformation** `(f: F) => F!`: graphs and nodes are immutable values. The root of a program is the root graph: the top-level values of the modules are its nodes, and the exit is one call of the entry function; the passes in a pipeline are applied to the root graph, and applying a pass to a single function is an ordinary call (`loss->simplify`). Graph operations are written only at two places, rules and `edit` (11.3), and in-place modification is not provided.
- **Passes fall conceptually into three kinds**: a rewriting pass returns a new graph and has no effects; a translation pass prints or exports and hands the original graph on; a scheduling pass executes effects and returns the remaining subgraph or the empty graph (`std::macro` and `std::nop` are also scheduling passes). A scheduling pass replaces the computation it has executed by its result, and effects that have already happened leave nothing behind; on the command line the graph is empty after execution, and in source `f->std::nvm` gives back a function of the same type that hands out only the result.
- **A pass is not essentially different from a function or an operator**: a pass is a function that takes a function value and gives back a function value. A pass implemented in C++ is declared the same way as a native operator, written `native func … from 'uri'`, with no separate syntax and no lookup in the operator table to tell them apart; a pipeline recognizes a pass by type, one of the form `(f: F) => F!` is a pass, and a `with` parameter is its setting (10.3); a declaration with no body and no `from` is a compile error.
- **Transformations are distinguished only by whether they preserve meaning**: an optimization pass preserves meaning and leaves the type unchanged; `grad`, `vjp` and `jvp` define new functions, and the type changes with them. Whether the result rewrites the original graph or makes another graph is the implementation of the transformation itself.
- **A graph is a value, and a transformation does not change a graph that others can see**; a graph held by only one holder may be rewritten in place (3.5).
- **At compile time there is only source to graph**: `std::macro` and `std::opt` are ordinary passes written into the pipeline; what is evaluated at compile time is only what decides "which graph to build" and values that can be computed from the literal source, and a computed value must equal what the executor computes, and a difference is a defect.
- **A pass looks only at the graph, and its preconditions can only be properties of the graph**: it does not read the syntax tree and does not call the parser or the compiler, and rules recognize only compiled rule values (11.2); the graph holds no record of "which passes it has gone through", and a pass cannot depend on another pass having run first; on meeting a construct it cannot handle, it calls the implementation shared in the library or refuses and names it.
- **A composed pass is a function made of lower-level passes** (such as `std::opt`), and the steps are written out by itself; the executor inserts no steps for any pass.

### 10.2 The explicit pipeline

- **The pipeline is composed explicitly by the user**: the core does not restrict the order of passes; a module cannot add a pass when it is imported, and neither passes nor the executor insert other passes into the pipeline.
- **There is only one rule**: passes written on the command line run in turn; if none is written, the default pipeline of `.opencmlrc` runs (the nearest one found going up from the directory of the entry file, regardless of the current directory); if the graph is still not empty after that, it is handed to `std::run`; if the graph is still not empty after the pass that `std::run` points to has run, it is an error. A pipeline in source is written as a composed pass function.
- **`std::run` is the step "run this program"**, points to `std::fvm` by default, and is changed in `.opencmlrc`; `std::nvm` is the reference semantics.
- **The `std::` prefix is given only to passes shipped with the core**; a module's passes use the module's own name, and a pass has only one name.

### 10.3 Pass parameters

- **A pass's settings are its `with` parameters**: they have names, have types, and may have default values; on the command line they are written as `key=value` after the pass name, and the value is parsed by the declared type; a pass with its parameters set, and a list of passes, are ordinary values.
- **A setting that belongs to only one pass is a parameter of that pass**, not a global option; global options are kept only for what concerns the whole process. **A setting that changes the meaning or the output of a program does not go into an environment variable**: the same command line gives the same result on any machine; environment variables decide only where to look for files, or affect only terminal presentation.

### 10.4 Source-level rules constrain only graph construction

- **The core does not restrict the order of passes and does not require passes to preserve behaviour**: sensitivity to pass order is not a defect, and "behaviour unchanged under any sequence of passes" is not a property of Camel.
- **Source-level rules (`var`/`let`, `sync`, resources) constrain only the step "source translated to graph"**; after that, the graphs that passes hand out are constrained only by the commit checks (11.3, red lines 1, 4 and 6), and what a pass preserves is its own contract (10.5).
- **The graph interface by default cannot see spelling**: default queries return in canonical order, and `==` compares structure; reading spelling (creation numbers, names, source locations, display text) is an access to the read-only resource `spelling`, which has to be declared in the type. The canonical order is decided only by the structure of the graph, and has nothing to do with the creation order of nodes.

### 10.5 Optimization and the behaviour of passes

- **"Behaviour is the same whether optimization is on or not" is not a principle of Camel**: what a pass keeps and what it deletes is decided by the pass itself; preserving meaning is the contract of certain passes (such as `std::opt`) and is checked by differential testing.
- **Preserving meaning allows refinement**: on inputs where the original program ends normally, the results, effects and the order on each resource are the same; on inputs where the original program faults or does not terminate, the effects before the fault are still executed, and afterwards it may likewise fault or not terminate, or may continue. Faulting less is allowed, faulting more or changing the result is not; the fault reported may be another one in the set of possible faults, and cannot be outside the set. To have a check certainly executed, name it in a sync block or put it on the data path (3.4).
- **Optimization does not change the identity of operators on the graph**: fusing or switching to a library implementation is an implementation choice on node attributes, and the graph keeps the original operator. The recursion limit counts calls that really exist on the graph: spelling does not count as structure, and a pass that changes only spelling and deletes no call does not change the reading of the limit.

### 10.6 Entry and export

- **All passes share `main` as the entry**: when the program expresses only computational intent, export with a composition of passes; when it also serves intents besides computational intent, the program translates the function to be exported into a model value and writes it out (`onnx::model(fn, example)->save<out: ...>`).
- **`main` may take parameters**, which are the inputs of this graph: at export they are model inputs, at run time the outside gives the values (when missing, a clear error with a location is given), and when computing gradients they are the quantities that are differentiated.
- **A program has no result and produces only effects**: writing the return value out is an output effect that the driver attaches after `main`; the exit code is an explicit effect (`process::exit(code)`).
- **Export is a translation pass and does not do many checks**: translate if it can be translated, and report an error if it cannot.

---

## 11. Graph editing

Reference: `docs/reference/graph.cn.md`; design: `docs/design/graph-editing/README.cn.md`.

### 11.1 Graph rewriting and effects

- **Effects are facts derived from the graph and are not stored in the graph**: each commit recomputes them in the regions it touched and checks them against the signature, so a graph whose effects exceed the declaration cannot be committed.
- **External accesses can be deleted only by naming them**: they are used by the `GATE` at the region exit (3.1) and cleanup cannot reach them; only an edit that names one (`erase`, `replace`, or a rule deleting it under the conditions of 11.2) makes it disappear, and no operator is set up separately for effects.
- **Computations that may fault are kept**: when removing the last use of one and it is still to be kept, the use is handed to a `GATE`; written back to source it is a `sync` block containing only the named value and ordering no other statements.
- **Rules have no switch for deletion protection**: effects are protected by `GATE`, and the accesses matched are the responsibility of the rule (11.2). **The commit check and the preservation check are kept apart**: the commit check covers only well-formedness, effects within the declaration and conflicts being ordered; the comparison before and after a pass is done by an explicit comparison or by the library's own contract check.

### 11.2 Rules and facts

- **A rule is a value of type `Rule`, and rule sets are always handed explicitly to passes** (`f->rewrite<rules>`, `f->saturate<rules, rounds: 8>`): writing a rule or importing a module changes nothing about what any pass does; the rewriting passes and the optimization passes written in C++ share one rewriting core. A rule value is a rule object compiled by the compiler, is a constant on the graph and is compiled only once; a rule can capture only compile-time constants. The right side of an action rule is `edit { … }`, one application either entirely succeeds or entirely does not, with the same standing as a pass, and is not marked "proved".
- **Rules and facts may have type parameters and `with` parameters**: type parameters are decided by the matched types, `const` parameters by the matched constants, and `with` parameters are bound once by the person who selects the rule and must be compile-time values; putting a rule with an unbound `with` parameter and no default into a rule set is a compile error. A generic rule is instantiated at the match, and failing to make an instance is silent, with the reason reported by `why_not`.
- **The type of a parameter `x: T` is `Node<T>`**, the same kind of node identity type as `Node of Graph` in `edit`, and it lives only in rules and `edit` blocks. The query argument of a fact is a node, and a query can be written only in a rule condition, in the body of a fact, or in a pass that has been given the node; a `when` condition cannot have effects, and when a query has no result the condition is false.
- **Program-level facts** (who a function value may be, whether a parameter is the same constant, where a function is called) propagate across functions and are computed by the engine's built-in analyses in the same fixed point; devirtualization, defunctionalization, specialization and inlining are written as Camel rules and functions; callers that cannot be seen and native operators are always unknown, set-valued facts use only the built-in union and intersection and do not open custom merging; a pass that uses them has to pass a differential check run once with it on and once with it off.
- **Rules rewrite effects: what is not matched is guarded by the engine, what is matched is the rule's responsibility, the number and order of writes on each resource do not change, and each read still depends on the same writes**; accesses outside the matched range and statements on the timeline of a sync block are never deleted, copied or moved by any application; swapping conflicting accesses cannot be done, and such rewrites use `edit`; a write without readers does not count in "the number of writes". The basis of judgement is a few laws: accesses that do not read each other's writes and do not write the same resource can be swapped; what writes no resource can be copied, and what writes a resource can only be copied into mutually exclusive arms; what writes no resource can be deleted. What can be judged at the definition is judged at the definition, and the missing condition is named in the error; what cannot be judged is judged at each application, and when it does not hold this application is abandoned, explained by `why_not` and not reported as an error.
- **Check at the definition**: both sides may be written as statement blocks, the left side matches a contiguous run of statements, and statements that appear on both sides are anchors; the effects of the right side are contained within the left side, resources and read-write modes both count, and a resource the left side has not touched cannot appear on the right side. That two sections have the same effect is a proposition of the rule's author, decided by `check`.
- **Checking**: each rule goes through `check` before it enters a library, and the verdicts are only `proved`, `refuted` and `sampled`; what cannot be checked must not enter the library (red line 3), and a `refuted` one must not stay in the library; the object of checking is all the rules declared; the sampling seed is derived from the key of the rule instance and has nothing to do with its position in an array.
- **Saturation**: the several writings of a value are placed in the graph's writings side table (like the equivalence classes of an e-graph), may be kept across passes, and are extracted before execution or export (red line 2); the contract is that what is added are equal writings (declarative rules are checked at the definition, action rules by sampling); the budget counts only rounds and nodes and does not cut off by time (red line 4), and when used up it gives back the state reached.
- **The cost of extraction is an explicit function value**, provided by the library of each target; the kernel provides only the mechanism "extract by the given cost" and does not judge what is expensive or cheap; extraction must state which cost it uses, the default pipeline states it too, and there is no implicit extraction; a value read in several places is counted only once for cost. Reason: the same operation is expensive or cheap on different targets, and the kernel judging for the library puts knowledge of the target in the wrong layer. When a rule replaces the node at which an exit sits, the anchor is handed over by the engine; "whether one more subexpression would be computed" and the like are gains that belong to the cost function.

### 11.3 How graph operations are written

- **Graph operations are written at only two places**: rules (11.2) and `edit d from f { … }`. An `edit` block is just a scope construct: on entering the block a draft is opened, the block body is called inside a `try` block, and at the end of the block it commits, and if it fails midway the whole draft is discarded, and operating on a closed draft is a fault; the draft is a local resource of the block, so `edit` is pure toward the outside; `edit` hands out a new function and the original function is unchanged; editing `main` is changing the whole program, and changing a called function gives its new version, while old versions held elsewhere are unchanged. When a block executes is decided by the function it is in, and to do it early, mark the function that calls it `#macro`.
- **A draft's handle cannot leave the block**: each block introduces an unnameable scope tag, and the type of the handle carries it, so it cannot be handed out as the value of the block, stored outside the block or taken away by a closure that leaves the block; a function whose signature mentions a draft handle type is a graph-editing operator and can be called only in a block, with no separate keyword. The identities inside the graph do not leave the scope, and reading a graph outside a block hands out only facts. Reading a graph carries `uses graph`: `graph` is a read-only resource, produces no order, does not affect `pure`, and only marks in the type that "the result depends on how the function is written"; functions that read the graph and transformations whose results may depend on spelling carry it, and rewrites made with proved rules do not, so code without it in the type cannot tell apart two functions with the same behaviour.
- **Editing operators** (`replace`, `erase`, `inline`, `outline`, `order`, `eval`, `replace_input`, `equate`) are for Camel code, and the kernel's graph primitives are for passes written in C++; the primitive layer records each edit and notifies listeners, and whoever changes a graph cannot get around it. The "equal" of `equate` is the author's declaration, under the same contract as `saturate`.
- **A commit makes six checks**: the exit is in the top-level region, no cycles, scope, port types agree with the declaration, effects are contained, conflicts are ordered; between different rounds of `each` the lack of order does not count as a conflict; they are graded by kind of edit and made only in the regions touched and their ancestors: a high-level editing operator checks only the items it can break, and a low-level primitive checks all six.
- **Edits on several writings**: in saturation one can only add writings and merge classes; outside saturation one can also remove a value's redundant writing, so `rewrite` on a single writing and on several writings is in both cases "the matched writing is replaced by the right side"; deleting a value, adding an access, deleting a write, rewiring to elsewhere, and adding an order fail on the spot on a function with several writings, and a transformation that rewrites by node structure fails at the entry with a hint to `extract` first, with no implicit extraction and without doing it once per writing (a transformation that depends on writings, done per writing, would break the class, and one that accumulates along uses would count twice); inlining, specialization and cloning are only copying.

---

## 12. Program transformation

Design: `docs/design/transforms/README.cn.md`.

### 12.1 Automatic differentiation

- **Automatic differentiation is a library built on the pass mechanism, not the language core**: `grad`, `with_grad`, `vjp`, `jvp` and `vmap` are all in libraries and act on the graph handed to them; on a structure they cannot handle (`each arrived`, `->first`, streams, references that are also held outside the function, tree recursion) they refuse, naming that position; when the code of a called function is unknown, dispatch by candidates comes first (defunctionalization), and only when the candidates are also unknown is it refused.
- **Differentiation consists of local rules and three general graph operators**: local rules are written on the function's own declaration (`#jvp`, `#transpose`, `#vjp`, `#vmap`), and a transformation consults only the rule set explicitly handed to it; calls, branches, loops and effects are handled exactly once in `reinterp`, `split` and `transpose`; linearity and lifting do not enter the type system: `transpose` refuses any operator that has no `#transpose` rule, which already guarantees that only linear functions can be transposed.
- **Functions with effects are differentiated as usual**: the skeleton is copied one to one, and the effects of the original function are executed exactly once in the original order; references that the function creates internally can be differentiated.
- **Differentiating through loops and branches**: the shape of the residuals follows the control structure (a tuple for sequential code, an array for loops, a sum type for branches); a linear recursion that calls itself only once is differentiated as usual, and the residual is an `enum` with recursion; residuals have no upper limit, and storing or recomputing is "how to run", not "what to compute" (`#recompute`).
- **A missing rule must be refused**: either the correct derivative is given or the refusal names the place; running through but giving a wrong value is not allowed; a continuous value that depends on the differentiated parameter but has no gradient channel must not silently lose its gradient; the derivative of a discrete value is zero. `grad` and `with_grad` differentiate with respect to the first `with` parameter (the model weights) and treat the rest as constants.

---

## 13. Execution and targets

Reference: `docs/reference/host.cn.md`; design: `docs/design/execution/README.cn.md`, `docs/design/targets/README.cn.md`.

### 13.1 Schedulers and back ends

- **The parallel scheduler executes the same bytecode of `std::fvm` for each sequential stretch of computation**, and the recursion limit is counted by the same rule.
- **Back ends and exporters register their own implementations by operator number**, and the implementation hangs on the operator record (8.8); when a back end shipped with the core meets an operator with no registered implementation, it reports an error and refuses, and does not skip silently or go another way.

### 13.2 `std::cpp`

- **`std::cpp` generates a standalone deployable program**: statically linked, carrying only the objects that the generated code calls; closed by default, with the external interface required to have concrete types, and when openness is needed (the host passes arbitrary types, the graph is changed at run time) an explicit parameter turns it on; faults, the recursion limit and tail calls agree with the interpreter.
- **A host calls a Camel function with the executor that `std::run` points to**: `std::cpp` writes the target of `std::run` at translation time into the generated program, and a parameter `run` specifies another (`std::cpp run=std::jit`).

### 13.3 The Python host boundary

- When the host calls a generic `export func`, it is instantiated on the spot by the argument types the host passes; unhandled error values and faults are unified on the host side into `FaultError`, carrying the kind name.

### 13.4 Scheduling

- **Tendency (not a prohibition)**: the source expresses the computational intent losslessly; environment-dependent content such as tiling, layout, placement and memory strategy is in principle injected by the context at execution time and not written into the source; where a computation runs is the exception (13.7). For the performance ceiling, writing the schedule in the source is allowed (block-level kernels), with granularity down to the function and no finer, and scheduling is also written in Camel.

### 13.5 Low-level computation

- **Low-level computation is also expressed in Camel graphs**, and no other intermediate representation is created; each lowering step is a graph-to-graph rewrite, and only the last step prints target code.

### 13.6 Devices and memory

- **Data follows computation, and where the data is placed is not written**: wherever the computation is, the values it produces and reads are there; moving is the identity on values and is pure computation; the type describes only the value, and an array on a device is still an ordinary array; asynchrony does not enter the semantics. Host effects written in a placement scope are executed as usual, neither rejected nor silently dropped.

### 13.7 Placement

- **Placement has only one mechanism, written on the computation**: `#on(place)` is attached to a function, a block or a namespace block, and the inner one prevails; the residence, movement and synchronization of data are derived from it. It is declared actively by the user, and the GPU is not the default (a tendency, not a red line).
- **A place is a compile-time value, claimed by the passes of the library that defines it**; the kernel and the runtime do not recognize the names of places; which card is used is runtime configuration.

### 13.8 Deployment and data pipelines

- No separate format is set up for deployment: the formats of the existing back ends are enough, and a frozen program can also be exported directly as `.cml` and run; data pipelines need nothing new at the language level: the standard library provides reading, windows, merging and batching, the stream `T..` is a core type, and grouping by key is `each … by` (section 5).

---

## 14. Modules and libraries

Reference: `docs/reference/modules.cn.md`, `docs/reference/stdlib.cn.md`; design: `docs/design/modules/README.cn.md`.

### 14.1 Modules and the graph

- **A module's top level has only declarations, and importing executes no code**: there is no `var` at the top level, and external resources and handles cannot be written; top-level values are evaluated by dependency, regardless of written order, and a cycle is a compile-time error; a function that uses a top-level value obtains it through a capture port by "module + name" (2.2).

### 14.2 Namespaces and names

- **A namespace is a path in the name**; there is only one precedence: local > this module > imported by name > brought in by `using namespace` > built-in; a conflict between two imported names is a compile-time error, and one is not silently taken.
- **A file is a module, and the module name is the file name**; `import` looks first in the module's own directory, so a library resolves to the same place no matter who imports it; when not found, it looks in turn in `-I`, `CAMEL_PACKAGES` and the standard library shipped with the installation.

### 14.3 The module cache

- **The compilation unit is the module**: compiling a module depends only on itself and the modules it imports, and not on who imports it; caching and parallel compilation are both at the granularity of the unit. A generic instance is produced by the unit that uses it and merged by key at load; a library function is compiled into a graph once per instance and goes into the module cache, and the rewrites that passes make to it do not go into the cache. On a cache hit the output and diagnostics are exactly the same as without the cache. The cache is on by default, and can be turned off entirely or moved to another directory; the entry module is not cached.

### 14.4 Library boundary

- **The boundary of the standard library**: primitives that must touch the system or are performance-sensitive use C++ operators, and combinational logic built on primitives is written in Camel.
- **The kernel is the only public C++ interface**: passes, back ends and exporters written in C++ are all Camel functions implemented in C++ inside some module; the layers are one-directional, enforced by the build. The libraries fall into three parts: the kernel (values, types, the storage and editing of graphs, facts, faults, module loading, the driving of passes, plus the built-in operators), `std` (all executors and shared parts, the passes that check and print, the translation and export passes) and `compiler` (parsing and compilation); domain libraries (`tensor`, `nn`, `onnx`, `tiles`) are ordinary modules. A closed program installs no `std` and carries no `compiler`, and whether there is a `compiler` in the process is exactly the line between closed and open.

### 14.5 Standard library conventions

- **`string` is guaranteed to be valid UTF-8**, with indices and length counted by code points; byte sequences use `Bytes`, with explicit encoding and decoding between them.
- **`json::decode` returns the self-describing `Json` type**; bad text gives an error value, not a fault.
- **Maps and sets are built-in types**, with no new literals; **operations return new values, with no separate in-place versions**, for in-place see 3.5.
- **The values being processed are ordinary parameters, and the rest are `with` parameters.** Text written from the same value is the same bytes on every platform, and writing values into text always uses template strings.

### 14.6 Training infrastructure

- **A parameter tree** is made of nested structs and tuples, the leaf boundary is decided by the type of the tree argument, and operations are expanded at compile time into per-leaf ordinary nodes (7.5); **stateless random numbers** are decided by a key and are pure functions, not external effects.

---

## 15. Tools

Reference: `docs/reference/tooling.cn.md`; design: `docs/design/tooling/README.cn.md`.

### 15.1 The debugger

- It provides two views, source lines and graph nodes, and stepping likewise has two kinds, by line and by node; the arms of a branch are merged into the frame of the function they are in by default, switchable to show the real region structure; inlined code is shown in the caller's frame, marked with which function and which call it comes from.
- Line stepping follows the order of execution, and when a line has not been executed because nothing uses its result, an explanation is given; returning from a branch arm to the join point does not stop on the same line a second time, and a breakpoint on that line is hit only on first entry; the rounds of `each` are stepped in index order, which is one legal interleaving.

### 15.2 The language server

- Hover and documentation take only `///` comments; hover shows the inferred resources (3.3) and the type inferred at each call site of a generic function (7.5); namespace members are shown by full name.

---

## 16. Questions not yet decided

The principles of 0.3.0 have no undecided questions. A newly arising undecided question is recorded here with each of its candidates written out, and neither implementations nor documents choose one on their own or reserve a spelling.
