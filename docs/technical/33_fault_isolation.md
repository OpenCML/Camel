# Fault Isolation (`try` blocks) and Clean-up Before Termination

This note describes the fault-isolation boundary and what happens to the state of a run when a
fault ends the program or is isolated. The normative text is `docs/design-principles.cn.md`
section 3.9, "空值、错误与故障": a fault ends the program with a located diagnostic, *but can
be isolated at the boundary of a subgraph*, where it becomes an error value; before a program
is ended, its output is flushed and its external resources are released.

A program writes the boundary as a `try` block. The block becomes its own subgraph, and what that
subgraph's exit does with a fault that reaches it is a property of the graph
(`GraphExitBehavior::FaultsBecomeErrors`) rather than of the call the program wrote: the design is
`docs/design/release/internals/exec-relation.cn.md` section 5, and this note is its implementation. The
consequence a reader should keep is in section 7: every back end decides "is this call a boundary"
by reading the callee graph, never by the name of the call.

Choices the design principles do not make are collected in section 9 as questions for the
language author. Each is implemented the way section 9 recommends and marked in the code and
in the tests with `DESIGN-QUESTION(<label>)`, so that a rule can be applied in one place.

The call a boundary is entered by reaches the operator registered as `std:mark/isolate`
(`camel::execute::kFaultIsolationUri`, `src/kernel/include/camel/execute/fault_isolation.h`),
whose internal name is `__isolate__`. No program writes that operator and no pass builds a node of
it: schedulers recognise a boundary by the callee graph's exit behaviour, and the shape the
operator declares is one no graph holds (`ElementShape::Isolate`; `std::prl` refuses a node of it
outright, `src/stdlib/std/prl/prl_sched.cpp`). The name `attempt` no longer names anything a program
writes: the transform that carried it is gone, so a fault boundary is written as a `try` block and
the block's own body graph is the boundary. The name is the label of the questions in section 9 and
the name of the plan and the case directory that pin this behaviour
(`test/plans/feat/consistency/attempt.plan.toml`, `test/cases/consistency/attempt/`); this note
describes the mechanism as what a program writes, the boundary of a `try` block.

## 1. Surface form and graph mapping

### 1.1 Form

A `try` block is an expression whose value is the block's value, with `!` appended: a fault that
arises inside the block and reaches its exit becomes an error value, and the reader of the
expression reads it the way it reads any `T!`.

```camel
func half(x: int) => int {
    return 100 / x
}

func main() sync {
    println((try { half(4) }) !! -1)                     // 25: the block's value
    println((try { half(0) }) !! -1)                     // -1: the fault became an error value
    println(describe(try { half(4)->plus_one }))         // the value carried on with `->`
    println(describe(try { half(0) }))                   // matched: `case error e => e.kind`
}
```

The three ways to read the result are the three every `T!` has: `!!` with a fallback, `->` with the
result carried on, and `match ... case error e` against the error. The value can be stored, passed
and printed like any other `T!`. The whole of it, with `describe`, is
`test/cases/consistency/attempt/forms.cml`, and the output of a run is at the end of 1.3.

A block is a block: the names it uses from outside are captured, as in any lambda (principle 3.5),
so a value a `try` block needs is written outside it and the block says nothing about it. There is
no argument list on a `try` block, and so no argument-count or argument-type rule of its own; a
name the block captures is evaluated where it stands, outside the boundary (1.4).

(The sketch in the design principles writes `!! []`. An empty array literal takes its element
type from an annotation only (`let none: int[] = []`); written in place it is a `void[]`, which
`!!` refuses, and `[] as int[]` is refused too. The fallback is a named empty array or a
non-empty literal; that is a limit of array literals, not of this boundary.)

### 1.2 Type

| the block's value | the `try` block's type | `(try { … }) !! d` |
|---|---|---|
| `T` | `T!` | `T` |
| `U?` | `U?!` | `U?` (`29`, 4.3: "may fail, and the result may be absent") |
| `U!` | `U!` — **not** `U!!` | `U` |

When the block's value already is `U!`, the boundary's type is `U!`: an error value the block
produced is handed on unchanged, and a fault inside the block becomes an error value of the same
type. `T!!` is rejected by the type system (`TaggedTypeNesting`) because the second mark adds
nothing a program could use; the same reasoning applies here, as the consumer handles "it did not
produce a value" once, with one `!!`. The kind name tells the two apart when needed:
`DESIGN-QUESTION(attempt-fallible-target)`.

The block's body graph has an open signature (it has no parameters and captures what it uses), so
the resource pass settles it like any other closure's: what a call of it reaches is what the
callee's own graph reaches (design effects plan 2.2).

### 1.3 On the graph

A `try` block becomes a subgraph of its own when the program is built, the way a lambda does
(principle 2.1): the block's own computation is inside, and the values it captured are inputs. The
graph carries the exit behaviour that makes it a boundary, and the graph's declared type is the
boxed form of what its exit hands out — `int` at the exit, `int!` as the graph's type.

From `camel test/cases/consistency/attempt/forms.cml std::rgir std::fvm` for
`(try { half(4) }) !! -1` (attributes shortened; the block's subgraph has no name of its own):

```
subgraph cluster_F01 {
    label="main";
    subgraph cluster_F02 {
        label="__g_67__";
        tooltip="() => int! pure";               // the block's graph: declared int!
        N03 [label="4", type="DATA", value_type="int", span="40:24-40:25"];
        N04 [label="half", type="FUNC", value_type="int", span="40:19-40:26"];
        N03 -> N04 [label="0|0", type="NORM"];
        N04 -> O02 [label="0", type="EXIT"];     // the exit hands the value out, unboxed
    }
    N42 [label="Functio\nn(gr...", type="DATA", value_type="() => int! pure", span="40:13-40:28"];
    N43 [label="CALL", type="CALL", value_type="int!", span="40:13-40:28"];
    N42 -> N43 [label="0|0", type="WITH", style=dashed];   // the call of a function value
    ...
}
```

Three things in that picture are the whole mechanism:

- **Where the boundary is.** It is the block's subgraph, and the flag that says what it does is the
  graph's own `GraphExitBehavior`: `FaultsBecomeErrors` turns a fault that reached the exit into
  the error of the value the exit hands on, `PassOn` (every other graph) hands the fault to the
  caller, `Terminate` ends the run there. The flag is written by the graph builder when the body
  graph belongs to a `try` block (`src/compile/src/gir/builder.cpp`), and it is encoded, decoded
  and compared with the graph, so a reader of a graph sees a boundary without seeing the text.
- **How the call looks.** Like every call through a function value: the closure is a `DATA` node
  on the `WITH` edge of a `CALL`, and the callee is the block's graph. Nothing at the call site
  says "boundary".
- **Who reads the flag.** The readers are the ones that must not cross it: the inliner, which
  refuses to weld a graph whose exit is `FaultsBecomeErrors` into its caller (moving a computation
  that may fault outside the block would produce a fault where an error value is owed); the type
  check of a call (`src/kernel/runtime/graph_edges.cpp`), which lets the declared `T!` of the call
  node be the failed form of what the exit hands out; the execution plan, which keeps such a graph
  in an activation of its own (5); and each back end, which opens the boundary where it calls such
  a graph (3).

The exit's two outcomes are decided in one place for every back end
(`src/kernel/include/camel/execute/fault_isolation.h`): `exitValueType` reads the static type of
the node the exit hands on (the graph is asked, not the signature), `wrapExitResult` boxes the
value on the normal path — the value itself when it already is `U!`, otherwise `U!` — and
`faultToExitError` builds the error value for a fault that reached the boundary: its kind and message,
and the place the error records — the one a fault carries for an error that `x!` raised as a fault, and
the fault's own place otherwise — so an error value a `try` block hands back for a `!` records where
the error was made, not where the `!` stands.

That invocation of `forms.cml` exits **0** and prints the block's value, the error value, the
carried value and the matched error, then the rest of the program:

```
25
-1
value 26
error DivisionByZero
error DivisionByZero
error DivisionByZero: Attempted division by zero.
...
end
```

No node kind was added for the boundary, and no node carries it: a fault boundary is a graph whose
exit says so. That is also why a reader that sees an operator of the isolate shape in a graph knows
the graph was built by no pass.

### 1.4 The boundary

**The boundary is the activation of the block's graph**, together with everything it calls,
directly or indirectly, on whatever thread.

- A fault inside the boundary ends the evaluation of everything inside it and nothing else.
  The exit produces the failed form of the block's `T!`; the nodes of the enclosing graph run as
  if the block had returned.
- A fault raised while evaluating a **captured** value is outside: a capture is evaluated where the
  block stands, and that place is in the enclosing graph. So is the recursion-limit check made
  *for* the call: it is the caller that has no room. An enclosing `try` block, if there is one,
  isolates those.
- **Effects that happened inside the boundary before the fault stay.** Lines already printed
  are printed, files written are written, and a `var` written inside the boundary keeps the
  value written, and nothing is rolled back. A `try` block is not a transaction.
- Values under construction inside the boundary are dropped. Nothing of them is visible
  outside, because the only way out of the boundary is the value the exit hands on.
- A call whose value nothing uses is not evaluated, like any other call: the block's `T!` counts
  as used where `!!`, `->` or `match` reads it, and by 3.2 whether the block's effects happen is
  decided by the block's own graph.

## 2. Which faults can be isolated

The error value is the fixed built-in `Error` structure (`29`, 2.3): `kind` is the name of
the fault's diagnostic without the `RuntimeDiag::` prefix, `message` is the diagnostic's
message, `location` is `file:line:column` of the place the diagnostic points at (the same
format `error(kind, message)` records; the file name without its directory).

| Fault | Isolated | Why |
|---|---|---|
| `DivisionByZero`, `IndexOutOfRange`, `FieldNotFound` | yes | faults of the program's own computation |
| `InvalidNumberText`, `FormatFailed`, `InvalidArgument`, `OperandTypeUnsupported`, `DimensionMismatch` | yes | an operator refused its operands (includes failed conversions) |
| `FileSystemError`, `RegexInvalid`, `TimeFormatFailed` | yes | a library operator that is not declared `T!` failed |
| `RuntimeError` | yes | the generic fault of module operators (e.g. an exception raised in Python) |
| `MaxRecursionDepthExceeded` (count reached, native stack nearly full, frame pool full) | yes | the check is made before the call that would not fit, with head room left (1/16 of the stack); unwinding to the boundary returns every frame and the whole stack above it, so the state at the boundary is the state before the call (3.5). Verified: after it, the same recursion to a depth that fits runs, on all four back ends |
| `MemoryExhausted` | **no** | it is not a `RuntimeFault` but an exception of the allocator, raised with the heap full. Building the error value allocates; nothing guarantees the unwinding freed anything (the objects may be reachable from outside). `DESIGN-QUESTION(attempt-memory-exhausted)` |
| `PassInternalError`, `GraphTooLarge`, any `InternalDiag`, a failed `ASSERT`, a C++ exception that is not a `RuntimeFault` | **no** | defects or limits of the compiler, not faults of the program. Hiding one behind `!! default` would turn a compiler bug into a wrong result |
| `MacroEvaluationFailed`, `EntryArgument*`, `EntryResultNotWritten`, `TranslationRefused`, `UnrecognizedGraphPass` | **no** | not raised while a graph runs |
| `exit(n)` | **no** | not a fault: the program asked to end. It unwinds through the boundary like any exception |

The set is an allow-list (`camel::core::error::isIsolatableFault`, one `switch`): a diagnostic
added later is not isolated until it is put on the list. That is the safe default, since the
cost of a missing entry is a located termination, the behaviour every program has today.
`DESIGN-QUESTION(attempt-fault-set)`.

Nothing here turns a fault into an error value by itself, and what counts as a fault is
unchanged. A fault outside every `try` block ends the program as before.

## 3. How each back end returns to the boundary

### 3.1 The common part: an isolated fault is an exception that was never recorded

A fault is a `RuntimeFault` thrown by an operator or a scheduler. The scheduler that catches
it knows the node or pc and calls `reportRuntimeFault`, which **records** the diagnostic in
the sink and returns it to be thrown on. Under the command line the sink stops at the first
run-time error: recording throws `DiagnosticsLimitExceededException`, which is what actually
unwinds the scheduler of a program that ends with a fault.

Inside a boundary the fault must not be recorded (it is not a diagnostic of the run), but it
needs its message and position. So:

- `camel::core::error::FaultIsolationScope` (RAII, `camel/core/error/runtime.h`) counts, per
  thread, the boundaries open around the code that thread is running.
- `reportRuntimeFault` asks: is a boundary open on this thread, and is the fault on the
  allow-list? Then it builds the located `Diagnostic` exactly as before
  (`RuntimeErrorReporter::describe`), does **not** add it to the sink, and returns it.
  `Diagnostic::persisted` is false for it.
- Every scheduler already throws what `reportRuntimeFault` returns and already has unwinding
  paths for a `Diagnostic` in flight (they release frames and restore counters). The activation
  that called a boundary graph catches `Diagnostic`, asks `isIsolatedFault` (not recorded, on the
  allow-list), and builds the error value with `camel::execute::faultToExitError`; on the normal
  path it boxes the value with `wrapExitResult`.

A program that writes no `try` block never opens a scope: the only added work is one
thread-local read on the path of a fault that is already ending the program.

Everything not on the allow-list is recorded as before and passes the boundary as the
exception it is.

### 3.2 `std::nvm`

Every call is a nested activation of `NodeVMSchedPass::call` on the native stack. Each
activation catches `Diagnostic`, releases its tail frames and its root frame (LIFO, so the
frame pool's top is back where the caller left it), decrements `currRecursionDepth_`, and
rethrows.

```
call(main) -> call(block) -> call(g) -> ... fault
                  ^ the activation of the call into the boundary graph opens the scope,
                    catches (Diagnostic), and writes the error value
```

The boundary is opened **at the call site**, not inside the callee: the type the failed form is
boxed at is the call site's declared result type, and the callee graph does not carry it. So the
site that calls a graph whose exit is `FaultsBecomeErrors` acquires the callee's frame, opens the
scope, calls, and on `Diagnostic` writes the error value into the call node's slot; on the normal
path it boxes the value with `wrapExitResult`. Nothing else needs restoring: the activation
asserts in debug builds that the recursion depth is what it was before the call.

What keeps the caller's loops running is the activation's own start: an activation that leaves with
a fault gives back the loops and releases the frames at and above its start -- its root frame when
the pool holds one that is its own; the position the pool's top had when it entered otherwise (a
borrowed root is the lender's, a root a store keeps is the store's, and what the activation opened
is above that position). `giveBackOpenLoopsOfEveryFrame` and `FramePool::releaseFrom` take that one
start (`camel/core/context/frame.h`), so the frames below it belong to activations that go on
running and their loops are untouched. On `std::nvm` every activation is entered with a frame the
pool acquired (all of its call sites acquire the root frame), so its start is always its root
frame; the mark is what `std::fvm`'s nested activation keeps, where a root is borrowed from a lender
or kept by a store. A root a store keeps is not in the pool: its own open loops
and held counts are given back by `giveBackStoredRoot` (`camel/execute/loop_frame.h`), once, and the
store finds nothing left when it lets the frame go. A floor kept on the pool itself
(`FramePool::IsolationFloor`) is gone. A fault departure does not write the loop's round count to
-1: the loop stays open, so the give-back runs its exit rows once, the same rows `loopEnd` runs on
the normal leave.

### 3.3 `std::fvm`

A direct call does not nest on the native stack: it pushes pc and frame on `pcStack_` /
`frameStack_`. The execution plan keeps a call into a boundary graph out of tail position (5), so
such a call lands in an activation of its own, and that activation is where the boundary is
answered:

```
call#0 [pcStack: main ...] --CALL into a boundary graph--> call#1 [pcStack: block, g, h ...] fault
```

One function, `runFaultBoundaryNested`, owns the floor, the scope, the nested activation and the
exit (`src/stdlib/std/fvm/fastvm.cpp`), so a direct call and a call through a function value state
the exit once. The room for the call is the caller's: a recursion limit reached at the call is a
fault of the enclosing graph, outside the boundary. `call#1`'s existing handler releases every
frame it pushed (`stackDepth_` back to its base), its root frame, and the boundary's handler
restores `nestedCalls_` to its base as well (that count is not RAII), then builds the error value
with `faultToExitError`; on the normal path it boxes with `wrapExitResult`.

The two answers are the ones a `try` block states: the callee graph's exit behaviour decides, not
the presence of a `try` anywhere in the program text, and `gotovm` at its three call sites reads
the same flag for the same reason.

### 3.4 `std::jit`

Compiled code calls no C++ and only itself (`07`, section 16). A fault raised in it must reach
the activation that answers at the exit (3.1) without a C++ exception crossing a native frame;
that is what the fault stub is for. The possible stacks, `f` and `g` being whatever runs compiled
inside the boundary:

```
(a) call(main) -> call(block) -> invokeOwnedJitFrame -> [wrapper | f f f ...]   native self-recursion
(b) call(main) -> call(block) -> interp(f) -FUNC-> invokeOwnedJitFrame -> [wrapper | g g ...]
(c) call(main) -> call(block) -> interp(f) -> SCHD map -> callElement -> invokeOwnedJitFrame -> [...]
```

In every shape the native frames between a wrapper and the faulting instruction belong to
one compiled function. The fault stub records kind and pc in `JitContext`, resets `rsp` to
the wrapper's, and the wrapper returns to `invokeOwnedJitFrame`, which releases the frame and
throws the `Diagnostic` from C++. **No C++ exception ever crosses a native frame**; from
there on it is the `std::fvm` case. `raiseJitFault` clears `faultKind`/`faultPc` before it
throws, so the `JitContext` is clean at the boundary; `depthBudget` is recomputed on every
entry into compiled code.

Verified with a compiled callee (`compiled.cml`): shape (a) with a division by zero
in straight-line code under `std::jit`, and with a native self-recursion that exceeds the
limit under `std::cxx::inline std::jit`; the compiled code runs again afterwards.

The case "compiled `f` calls another graph through the interpreter" does not exist today: a
graph that calls another graph is not compiled. If trampolines are added, `07` 16.5 applies
unchanged (the trampoline must catch and re-raise through the stub); isolation adds no
requirement to it.

**Not verified: Windows x64** (calling convention, the `s_jit_save_depth` path of clang on
Windows). Only Linux x86-64 was run. No JIT code was changed.

### 3.5 What is restored at the boundary

| State | How |
|---|---|
| Frame pool (`FramePool`, `EachFramePool`) | every activation releases its own frames while the exception passes -- the frames at and above its start (`FramePool::releaseFrom`); the boundary's handler releases the callee frame if the callee did not |
| The activation's start (its root frame, or `FramePool::mark`'s position when its root is kept by a store) | each activation that leaves with a fault gives back the open loops of the frames it opened and no others (`giveBackOpenLoopsOfEveryFrame`), so a loop the block stands in goes on with its next round; a borrowed root is left to its lender |
| Call depth (`currRecursionDepth_`; `stackDepth_`/`nestedCalls_`; `ThreadState::callDepth`) | decremented by the same handlers / RAII (`OpenCall`, `InheritedDepth`) |
| Native stack | unwound by the exception |
| Collector roots | frames are roots only while active in a pool; `RootHandle`s and `GcRegion`s are RAII. Temporaries of the boundary are unreachable once it is left. No new root interface was added |
| JIT context | `faultKind`/`faultPc` cleared when the fault is raised; `depthBudget` set on entry |
| Scheduling state of `sync` | none exists at run time: control edges are part of the graph, and the linear order is computed per graph, not kept in the scheduler |
| Diagnostics sink | nothing was added (3.1) |
| `var` written inside the boundary | **not rolled back** (1.4) |
| Output buffers | untouched: what was printed stays, in order |

### 3.6 `std::prl`

Tasks may run on other worker threads. One fact of the existing scheduler makes isolation
possible without new machinery: **every task flow is joined by the thread that started it**
(`runOnExecutor`: `corun` on a worker, `run(...).get()` otherwise; `Subflow::join`). An
exception thrown in a task is kept and rethrown in the starting thread after the flow has
finished. So when the exception arrives at the activation that called the boundary graph, on the
thread that runs it, no task started inside the boundary is still running.

What has to be scoped is "which fault is *the* fault". The run has a root **fault domain**
(`FaultDomain`) and every activation whose callee graph is a boundary opens one for it
(`opensFaultBoundary`); the domain a thread works in is part of its `ThreadState`, inherited by
every task exactly where the call depth already is (`InheritedDepth`), together with the
thread-local count of open boundaries of 3.1. A boundary graph is never handed to an interpreter,
whatever the plan says: the exit's two outcomes belong to this activation, and an interpreter has
no domain to give them.

- `raiseFault` describes a fault and throws the diagnostic; it records nothing. Concurrent
  element functions can fault together, and which of their faults is the fault is decided
  where their operator has waited for them (below). The fault that arrives at the entry of
  the run is recorded in the sink there (`apply`); one that is not on the allow-list passes
  through every boundary on its way.
- The boundary's activation catches the `Diagnostic` after the flows inside were joined, and
  writes the error value.

Sibling work outside the boundary is in another domain and is not affected (`concurrent.cml`).

**What a failure stops** (ruled: design principles 3.9), for an isolated
fault and for one that ends the run alike:

- tasks that have started run to their end, with everything they start (there is no
  preemption; they may still print and write `var`s);
- tasks that have not started do not start: a scope skips its remaining chains
  (`FlowInstance::failed`), and an unordered operator skips the elements after the smallest
  faulting index it knows
  (`src/stdlib/std/prl/handoff.cpp#BytecodeHandoff::runEachRange`);
- whoever started the flow waits for all that started, so nothing of a boundary runs after
  the boundary is left.

A task that has started is never cut short at its next node, and no item of any graph polls a
flag: the only state a failure leaves behind is "do not start what has not started".

For `try { xs->map<bad> }` where one element faults: on the linear back ends no element
after the faulting one runs; on `std::prl` some do, a different number from run to run, each
of them completely. *Which* effects of the other elements happen thus differs between a
linear and a parallel run, as 3.6 already says for effects in a parallel `map`.

**Which of several concurrent faults is reported** (ruled: design principles 3.6): the one
of the smallest element index; for nested operators the outer index decides first, then the
inner one. The rounds of an `EACH` (the library's `map` and `filter`, and the language's `each`) that run in
blocks do not let an exception escape into the executor (which would cancel the whole flow):
each keeps its failure, a round whose index is above the smallest faulting index known does not
start, and the thread that started the repetition rethrows the fault of the smallest index after
it has waited. A nested operator has
chosen its own smallest index before its fault arrives as the fault of the outer element.

For the report not to depend on which element a worker picked first, "does not start" applies
to the elements *after* the smallest faulting index: an element before it still runs, as it
would have run first on a back end that takes the elements in order. So the fault reported is
the one `std::nvm` and `std::fvm` report, on every run (`lowest_index.cml`, and
`faults/parallel_lowest_index.cml` for a fault that ends the run). The author ruled this the
rule (3.6), not an implementation detail: "同一输入同一输出" counts for more than
stopping as early as possible, what runs in addition is only elements below the reported index,
and 3.6 does not order effects between elements, so no program can tell.
`partial_fault.cml` pins it: one element faults at once while the elements below it are still
queued, and every one of them starts and runs to its end on all four back ends.

## 4. Clean-up

### 4.1 Output

Not changed, verified again (`06` 4.4.4; `test/plans/feat/consistency/cleanup.plan.toml`): a
fault, `exit(n)` and a normal return all leave through the return of the command line's
`main`; C++ streams are flushed, `fs` operators have closed their files, Python's standard
output is flushed. An isolated fault flushes nothing: what was printed stays buffered, in
order.

### 4.2 External resources at the end of a run

An external resource is a `ForeignResourceObject` (`23`): a collected wrapper whose finalizer
releases the resource when the collector finds the wrapper dead. **Wrappers still alive when
the run ends are finalized however the run ends** — also on a normal return: a Python object
held by `main` is released and its `__del__` runs, so a file it held is flushed.

`camel::core::rtdata::disposeAllForeignResources()` releases every resource still held,
newest first, and the command line calls it when it leaves `main`, on every path, before the
context and the modules go away. It uses the existing `dispose()` of the control block
(idempotent; a later finalizer only drops the reference), through a registry of live control
blocks; the collector was not touched. A program that creates no foreign resource pays
nothing. `camel-db` and the embedding API do not call it yet (they do not end a process per
run); it is one call to add.

### 4.3 When a fault is isolated

Nothing is finalized at the boundary: objects created inside become unreachable and are
finalized by the next collection that finds them, like any garbage, and at the latest by 4.2
when the run ends. An external resource therefore outlives the boundary by an unspecified
time (`DESIGN-QUESTION(attempt-finalizers)`: the alternative, a collection at every isolated
fault, would make an isolated fault cost a full collection).

## 5. Passes and other libraries

- **Inlining.** A `try` block's body is a graph whose exit is a fault boundary, and the inliner
  refuses to weld such a graph into its caller: a computation that may fault, moved outside the
  block, would produce a fault where an error value is owed. Inlining *inside* the block is
  unaffected (the boundary is the block's graph, whatever was inlined into it). The cost: a
  function called only from a `try` block keeps its call. **No pass was changed.** A pass that
  later specialises higher-order operators on a constant function value must not weld a graph whose
  exit is `FaultsBecomeErrors` into its caller either; `GraphExitBehavior::FaultsBecomeErrors` is
  the test.
- **The execution plan.** A graph that keeps its own boundary makes no tail call from its own body
  (handing that frame to a call would erase the boundary it answers at), and a call *into* such a
  graph is not a tail call either, so the callee always has an activation to answer at
  (`directCallTailEligible`, `src/stdlib/std/exec/exec_plan.cpp`). The plan states which calls
  cross a boundary; each back end reads the same two facts, the plan's bit and the callee graph's
  exit behaviour.
- **fold / cse / dce.** A call is not folded: what it does is what the callee does, and its result
  depends on whether the call faults. `std::opt` specialises a callee on a constant argument and
  then warns (`ConstantExpressionFaults`) that the division in the specialised copy always faults;
  it does not fold it, and the behaviour is unchanged.
- **`std::macro`.** A macro function's body is a body: a `try` block in it is a graph of its own,
  and the evaluator calls it like any other step, so a call with constant arguments is evaluated
  ahead of time and the block's exit produces the error value the caller reads
  (`in_macro.cml`, entry `attempt.macro.marked_call`: no "Macro cannot call non-macro function",
  and the two answers are the ones the program prints when it runs). Without `std::macro` the
  function is an ordinary one (`attempt.macro.ordinary`).
- **Autodiff and ONNX export.** Each refuses with a located diagnostic, with no change to them:
  `grad` at the place the value crosses the boundary, naming the operator it has no rule for
  (`no derivative rule for operator 'std:op/tag_error_value'`, the operator that reads the ok
  payload of the boxed value); `onnx::export_model` at the call whose callee's exit is a boundary
  (`refuseFaultBoundary`, a `TranslationRefused`), and it names the place the value crosses rather
  than an operator, because a boundary is no operator
  (`DESIGN-QUESTION(onnx-block-refusal)`). Both report the construct the program wrote.
- **`std::cpp`.** It translates the block's graph as it translates any closure: the closure becomes
  an `rt::Fn` whose lambda calls the generated function of the block's graph, and that function's
  body is the block's body with a C++ try around the call to it
  (`lib/std/cpp/include/camel/standalone/hof.h`). That the translated program prints what
  `std::fvm` prints is checked by `trans.cpp.agree_with_fvm`.
- **Safepoint.** Entering the block's graph and leaving it (normally or through a fault) are graph
  boundaries, where every live value is in a frame.

## 6. Cost for programs that write no `try` block

No node kind and no frame field was added; the boundary is one field on a graph, encoded once per
graph, and a fault path that already ends the program reads one thread-local word. The changed
shared code is `reportRuntimeFault` (one thread-local read, on the fault path) and the registry
insert/erase of 4.2 per foreign resource; in `std::prl` two more words are copied when a task
inherits its context. Measurements are in section 8.

## 7. Tests

`test/plans/feat/consistency/attempt.plan.toml` (cases under
`test/cases/consistency/attempt/`): every isolatable kind of fault; every place (straight-line
code, three calls deep, branch arm, closure, element function of `map`/`filter`/`fold`/`foreach`,
round 501 of a tail-recursive loop); nesting; the forms of the result; effects; recursion depth;
boundaries side by side; compiled callees; 200000 rounds of fault-and-isolate; collector
stress with heap verification; parallel siblings; what is not isolated (`exit`, a fault
outside, a fault in a captured value); the type rule; eight optimisation pipelines; library
functions written in Camel (`array`); refusals by `std::cpp`, `onnx::export_model`, `grad`; macro
functions; release of external resources for the four ways a run ends.

## 8. Verification results

Linux x86-64, release build, inside the shared build container (other work was running on
the machine; times are minima of several runs and still noisy).

- **One million isolated faults** (`many.cml`, `N=1000000`: one isolated fault a round, plus
  10000 rounds with the fault in a `map` element). Peak resident memory:

  | N | `std::nvm` | `std::fvm` | `std::jit` | `std::prl` |
  |---|---|---|---|---|
  | 10 000 | 20.6 MiB | 20.7 MiB | 21.1 MiB | 19.9 MiB |
  | 100 000 | 72.7 MiB | 72.7 MiB | 73.0 MiB | 72.3 MiB |
  | 300 000 | | | | 119.7 MiB |
  | 1 000 000 | 108.7 MiB | 109.0 MiB | 109.4 MiB | |
  | 3 000 000 | | 109.0 MiB | | |

  The growth up to about 109 MiB is the collector's heap reaching its working size (every
  isolated fault allocates an error value: two boxes, a struct, three strings); from one to
  three million rounds the peak does not move. The frame pool of `std::nvm`/`std::fvm` is
  one fixed block (4 KiB a call the limit allows; about 1 MiB when this was measured): a frame lost per fault would exhaust
  it after a few thousand rounds, and the run would end with `MaxRecursionDepthExceeded`.
  Time: about 24 µs per isolated fault on `std::fvm`, 31 µs on `std::nvm` (a C++ exception
  through several activations, the located diagnostic, the error value); `std::prl` about
  130 µs.
- **Collector.** `collector.cml` with `--gc-check verify=both`, `--gc-stress alloc=5`,
  `--gc-stress safepoint=1`, modes `major` and `both`, on the four back ends, and with
  `--gc kind=generational` on `std::nvm`, `std::fvm`, `std::prl`: correct output, no
  verification issue.
- **A `try` block that does not fault.** Two million calls of a one-line function in a
  tail-recursive loop, directly / through a function value / through `try { … } !! 0`:
  `std::nvm` 813 / 922 / 2385 ms, `std::fvm` 223 / 265 / 868 ms, `std::jit` 272 / 400 /
  1159 ms, `std::prl` 2718 / 3042 / 4377 ms. That is 0.3 µs (`std::fvm`) to 0.8 µs per
  boundary call over a direct call: an activation of its own, the allocation of the `T!` box, and
  the branch of `!!`.
- **Programs that write no `try` block.** `test/plans/perf/fib.plan.toml`, mean of 10 passes,
  minimum of five runs, in ms: `nvm` 624, `inline_nvm` 612, `fvm` 137, `inline_fvm` 103, `jit`
  164, `inline_jit` 5.8. `fib_recursive.cml` on `std::prl`, whole process, minimum of 7: 1848
  and 2431 in two series. The machine's load average was about 20
  throughout: the differences between series are noise of the machine. The budgets of the plan
  are for another machine and are exceeded by this one.

## 9. Questions for the language author

Each is implemented as recommended.

- **`attempt-name`.** Ruled on (design principles 3.9): the operator behind the boundary is the one
  named `attempt`, and a program writes the boundary as a `try` block. The name appears in the
  operator table and in the labels below, not in a program.
- **`attempt-fallible-target`.** A block whose value is `U!`.
  ```camel
  func checked(x: int) => int! { ... return error('Negative', ...) ... return 100 / x }
  (try { checked(0) })      // int!: error DivisionByZero
  (try { checked(-4) })     // int!: error Negative
  ```
  Implemented: the type is `U!`; errors the block produced pass unchanged. Alternatives: make the
  type `U!!` (the type system rejects nested marks elsewhere, `TaggedTypeNesting`).
- **`attempt-fault-set`.** Which faults are isolated (section 2). Implemented: an allow-list
  of the faults of the program's computation, recursion depth included; compiler defects,
  memory exhaustion and `exit` are not. Alternatives: a deny-list (new faults isolated by
  default); excluding recursion depth; excluding the generic `RuntimeError` of modules.
- **`attempt-memory-exhausted`.** `try { build_huge() } !! [-1]` when the heap is full.
  Implemented: not isolated, the program ends with the `MemoryExhausted` diagnostic.
  Alternative: isolate it after a collection at the boundary, when that frees enough.
- *Ruled (design principles 3.9; were `attempt-parallel-siblings` and
  `attempt-parallel-first-fault`):* started elements run to their end, elements not yet
  started do not start, and of several faults the one of the smallest index is reported
  (section 3.6).
- **`parallel-fault-lower-elements`.** `(0..64)->map<bad>` where every element faults
  and a worker happens to run element 40 first. Implemented: after that fault only the
  elements above 40 do not start; 0 to 39 still run, element 0 faults, and its fault is the
  one reported, as on the linear back ends, on every run. Alternative: start nothing at all
  after the first fault met; the fault reported is then the smallest index among the
  elements that happened to start, and differs from run to run.
- **`attempt-finalizers`.** A resource acquired inside a boundary that faults.
  ```camel
  func hold(d: int) => int sync { let r = open_resource('b'); return 100 / d }
  (try { hold(0) }) !! -1       // when is 'b' released?
  ```
  Implemented: by the next collection that finds it, at the latest when the run ends.
  Alternative: a collection at the boundary whenever a fault is isolated.
- **What is outside the block** (not marked in code; it follows from "the boundary is the block's
  graph"). A captured value is evaluated where the block stands, so `let d = 10 / z` before the
  block, and a `try` block written when the recursion limit is already reached, fault outside the
  boundary. Alternative: treat the whole enclosing expression as the boundary.