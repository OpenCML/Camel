# 4. Execution model

English | [中文](../04_execution_model.md)

> The rules of this chapter come from sections 2–4 of [the design principles](../../design-principles.en.md), which prevail in case of conflict.

A Camel program is a graph. This chapter explains how this graph is evaluated: evaluation by dependency, `sync`, `var`, `macro`, faults and exit, passes.

| Language element | What it is on the graph |
|---|---|
| Expression, operator call | A node with data edges; only nodes reachable along edges from the function's exit are executed |
| Function | A subgraph of its own; a call site is a node in the enclosing graph that points to that subgraph |
| `sync { ... }` block | Control edges between the adjacent statements it writes directly |
| `var x = v`, a read, an assignment | No node: the name is bound to a value, an assignment makes the name name a new value, and a read takes the latest binding (turned into SSA) |
| `var` parameter | The callee hands back one more value (the parameter's final value), which the call site writes back |
| `if`, `match`, `??`, `!!`, `->` over a `T?` / `T!` | A branch node; each arm is a subgraph |
| `try { ... }` | The block becomes a subgraph of its own, which the enclosing graph calls with an ordinary call; the exit of that subgraph turns a fault that arose in the block into an error value |
| `#macro` function | An ordinary subgraph; the `std::macro` pass can evaluate it ahead of time and materialise the result as a constant in the graph |

---

## 4.1 Program and entry

- Every source file is a module, made up of declarations ([8.1](08_top_level_and_grammar.md#81-program)).
- The entry is the function named `main`. Like any other function it is a subgraph, and it can take parameters and return a value:

  - The parameters are the inputs of the program, given on the command line with `--arg name=value`; a missing one is the located error `RuntimeDiag::EntryArgumentMissing`, and is not replaced by zero or a default value. A value is read by the parameter's declared type, and an integer or a float at the declared **width**: an `i32` is an int32 and an `f32` a float, a value the type cannot hold is refused with that type's name and range (`i32`, `f32`), and a value that fits is converted once at that width. A complex number is written as the language writes one (`1+2i`, `0.5-0.25i`, or `-2i` for the imaginary part only), and a real number is its real part with an imaginary part of zero (`1.5` is `1.5+0i`, as `let z: c128 = 1.5` does; a literal takes its type from context, design principles 5.1).
  - **`main` is an ordinary function: the program itself has no result, only effects** ([design principles 9.8](../../design-principles.en.md#98-entry-and-export)). The **exit code is only what `process::exit(code)` of the standard library gives**; without a call it is 0, and an unhandled error value or a fault still gives a non-zero code.
  - The value it returns is the value of that function, the same meaning for every type, and the same when it is exported, differentiated or called. The driver attaches an output effect after `main` only when asked to: `-o <file>` writes the value. On standard output the command line prints it only when it is not status-like (`int`, `bool`, `byte`), so a program whose `main` returns its status reads as it did.
  - When it returns `void`, nothing is written. A `main` that does not write a return type still has a body value ([7.4.1](07_statements.md#741-declaration)), but the driver writes it nowhere; a body that ends in `println('a')` has the value `void`, since `println` returns `void` (4.2).
  - When the return type is `T!`: a value that has not failed is treated as its `T`; an **error value nobody handled** is printed on **standard error** as the diagnostic `RuntimeDiag::UnhandledError`, at the place recorded in the error value, and the exit code is 1 (see [4.6](#46-faults-exit-and-resource-limits)).

```cml
// camel greet.cml --arg name=Camel --arg times=2
func main(name: string, times: int) sync {
    println(`Hello, ${name}! x${times}`)
}
```

```text
Hello, Camel! x2
```

For the detailed rules see "Programs whose `main` takes parameters or returns a value" in [cli.md](../../cli.md).

## 4.2 Evaluation by dependency

Evaluation is driven by dependencies, and there is no fixed order of execution: an expression is evaluated if and only if its result is needed, that is, it reaches the function's return through data edges or control edges. Expressions that do not depend on each other have no order between them and may run out of order or in parallel.

**Reads on demand, writes with their region.** A read -- of a variable or of an outside resource -- executes if and only if its result is needed. A **write to a resource outside the program is used by the region it is written in** (design principles 3.1): when the region runs, its writes to outside resources run, whether or not anything uses their results, and no `sync` is needed. The body of `main` is a region, so a bare `println(x)` in a body that is not `sync` still runs:

```cml
func main() {
    println('alpha')
    println('beta')
}
```

```text
alpha
beta
```

A statement that writes runs with the region it is written in: a loop whose value nobody wants still runs, and the writes in its body run; a branch written as a statement runs the arm it takes, while an arm that is not taken is a region that does not run, and the writes in it go with it. The compiler reports nothing about "a value nobody wants" -- a statement that did not run is not something to report, and a value nobody wants is a fact about the value, not about an effect:

```cml
func main() {
    loop s = 0 for i in [0, 1] do { println('round'); s + i }   // nobody uses the value; the writes in the body run
}
```

```text
round
round
```

What really does not run is **a read nobody wants**: an external read whose result nobody uses does not run, as a read of a variable nobody uses does not, and nothing is reported for that statement either. What `sync` changes is not whether a write runs, but the order of the adjacent statements of a region (4.3).

```cml
func greet() => int {
    println('hello from greet')     // a write to an outside resource: when greet's body runs, this line runs
    return 1
}

func main() sync {
    println(greet())
}
```

```text
hello from greet
1
```

**Cancelling is being no longer used.** A node runs because its result is used; the losing rounds of an `each arrived` once the round wanted is settled, the rounds of an `each` above the first one taken, and the later rounds of a stream its consumer no longer wants ([7.3.2](07_statements.md#732-streams)) are no longer used, so they do not start. A node on the graph is atomic: the node running now runs to its end and nobody uses its result; a long computation that has to be stoppable midway is written as a loop, and stops between rounds. Waiting for an outside event (the clock, the network) is an input that has not arrived yet, and a wait no longer used is simply dropped. Effects already made are not rolled back.

**Program output and debug observation are apart.** `print` and `println` write `console`: they are the program's output, and they return `void`. To look at a value inside a data flow, use `debug::print(x)`: it returns `x`, so `x->debug::print->f` works. Written in a pure function it does not change the function's type: the resource it writes, `debug::channel`, is `observed` -- it is only written, and in the semantics a write to it equals doing nothing, so it is not in the function's resource set and is not ordered, yet no pass may delete or merge it, and no program may read it.

The warning goes to standard error and the program runs as usual. Turn one off with `-Wno-unused-assigned-value`, all of them with `-Wnone`; treat warnings as errors with `-Werror` (see "Diagnostics" in [cli.md](../../cli.md)).

## 4.3 `sync`

`sync` appears in two positions, with different meanings.

### 4.3.1 Sync blocks (block modifier)

A `sync` written before a block marks a sync block: **once the block runs, the effects of the statements it writes directly certainly happen, and in the order written**. Whether the block itself runs is decided as for any expression, by whether it is needed. Pure computation has no observable order, and the compiler arranges it freely. This is the as-if rule of C and Java: whatever the program can observe happens in the order written.

**A fault is observable too.** A computation that may fault (integer division, a subscript, a conversion that can fail, and so on, by the operator table's conservative classification) stays where it is written, just as an effect does, so `check(0)` does not print `after` (as with Java's precise exceptions):

```cml
func check(z: int) sync {
    let r = 5 / z
    println('after')        // not printed when z is zero: the division faulted before this line
}
```

Only computation that is **pure, cannot fault and is known to terminate** is arranged freely by the compiler. Possible non-termination is treated like a possible fault: moving a computation that may never finish into the one arm that uses it would turn "never finishes" into "finishes", and the observable behaviour would change. A call is judged by its callee: a function whose body holds a computation that may fault makes the call one that may fault, and a recursive function does not count as known to terminate. The sync chain links only the statements with effects or with a computation that may fault (and the arms and loops that contain them); a statement of pure computation is not on it.

- As a function body: `func f(...): T sync { ... }` (`sync` comes after the return type).
- As a branch arm or lambda body: `if c then sync { ... }`, `(x: int) => sync { ... }`.
- As a standalone block statement `sync { ... }`. Note that it is itself an expression too, and its value may go unused; but the block is **not** a region that may run or not, so the writes to outside resources in it run all the same (4.2; design principles 3.1: a write is a root of its region).
- **A sync block does not inherit inward** ([design principles 3.4](../../design-principles.en.md#34-sync-blocks)): a sync block orders only the statements it writes directly; the branch arms, loop bodies and nested blocks written inside it follow their own spelling, and to synchronise one of them, write `sync` there — what a block means does not change with where it is written. The `if` below is itself on the sync chain, and its value is `println(2)`; when the arm is taken both statements execute (an outside access is used by its region, 4.2), and they write one resource, `console`, so they keep the order written. When effects on different resources in the arm must also keep the order written, write `if c then sync { ... }`:

```cml
func f(c: bool) => int sync {
    if c then { println(1); println(2) }   // when the arm is taken both run, in order on one resource
    return 0
}
```

```cml
func greet() => int sync {
    println('hello from greet')     // sync block: executed, and before the return
    return 1
}
```

### 4.3.2 A function's behaviour is decided by the function itself

A function is compiled into its own subgraph. A call only places this subgraph node into a larger graph and does not change its structure. So when a function whose body is not a sync block is called from a sync block, the body is still **a region**, and the writes in it run:

```cml
func log(x: int) => int {
    println(x)          // the result is wanted by nobody, but it is a write: the body region runs it
    return x + 1
}

func main() sync {
    let a = log(1)
    let b = log(a)
    println(b)
}
```

```text
1
2
3
```

The body of `main` is a sync block, and the two calls of `log` execute in order, each printing its argument first (`1`, `2`); then `main` prints `3`. `println(x)` belongs to `log`'s own function body, and that body is a region, so it runs -- no `sync`, and no warning (4.2: reads on demand, writes with their region).

### 4.3.3 `sync` on a function body (function modifier)

`sync` is the only modifier of a function ([7.4.4](07_statements.md#744-modifiers)), written in the **function body position**, and it makes that body a sync block (4.3.1): the statements written directly in it execute in the order written, and they have all finished when the function hands out its result. It does not change the function's value semantics, it only adds ordering constraints; the caller needs no cooperation (a `var` parameter is a resource parameter, design principles 3.3, and needs no declaration).

```cml
func f() => int {
    println('f')        // runs: the body is a region
    return 1
}

func g() => int sync {
    println('g')        // runs, and in order with its neighbours
    return 2
}

func main() sync {
    println(f() + g())
}
```

```text
f
g
3
```

Both `f` and `g` print: a body without `sync` means only that the statements in it have no order from `sync`, not that its writes do not run.

To make a function body execute in order, write the `sync` in the function body position; the body of a lambda is a block, and the `sync` is written before it: `(x: int) => sync { ... }`. A lambda head has no modifier (`sync (x: int) => ...` is a syntax error), and neither has a function type: `sync` is a property of a block, not of a type.

### 4.3.4 `do atomic`

Ordinary code has no data races: conflicting accesses to one resource are put in order by the resource system ([design principles 3.3](../../design-principles.en.md#33-resources-uses-and-pure)). A race happens only where the program itself declares one, in the family `each`, `find` and `race` ([6.8.7](06_expressions.md#687-each-and-each-arrived)): they give up the order between rounds, and accesses to one resource from different rounds may interleave. The tools for consistency there, from weakest to strongest:

- **Every single access is atomic**, always: one `println` writes a whole line, one `get` reads a whole value.
- **A resource whose writes commute with each other**: for a resource declared `unordered`, the order of the writes does not matter (a summary log, a counter).
- **The atomic operations that take values only**, `fetch_add`, `set_if_null` and `compare_and_set`: they read and write in one access. They take values, not functions: taking a function to run inside the atomic step would be the runtime running a function on the program's behalf.
- **`do atomic`**: when several accesses must hold together as one, write the body of the `each` as `do atomic`: on the resources the body touches the rounds do not interleave, and behave as if run one round after another in some order.

<!-- camel-snippet: fragment: xs, orders and account are the surrounding program's values -->

```cml
let count = ref(0)
each for x in xs do set(count, get(count) + 1)    // loses counts: two rounds may both read 0 and both write back 1
each for x in xs do fetch_add(count, 1)           // loses none: the read and the write are one access

each for order in orders do atomic {
    let balance = get(account)
    if balance >= order.amount then set(account, balance - order.amount)
}
```

- **Which resources**: without a list, the body's whole footprint, that is every resource the body touches; with a list (`do atomic (account) { ... }`), only the resources listed, which narrows it.
- **No deadlock**: while a round runs it cannot enter `do atomic` again -- written in the body or entered through a call, this is a compile error when the compiler can see it, and entered through a function value it is a fault on entry. How the runtime does it (taking everything at once in the canonical order, retrying on a conflict) is the implementation's business.
- **A fault releases it too, and nothing is rolled back**: when the round faults, the resources are released all the same, and the accesses already made are not undone.
- **`exclusive` resources**: a resource declared with the modifier `exclusive` cannot be used interleaved across rounds (a session such as a TCP connection); in the body of this family such a resource must be among the resources of `do atomic`.
- There are no lock objects, and no `lock()` or `unlock()`: `atomic` is a property of `each` that speaks of how the rounds relate (they do not interleave). Only `each`, `find` and `race` have concurrent rounds, so only they need it.

### 4.3.5 Timing and waiting

Time is the outside resource `clock`. `now()` reads the clock; by the rule for outside resources, reading the clock counts as a write, as reading standard input does ([design principles 3.3](../../design-principles.en.md#33-resources-uses-and-pure)), so two `now()` calls are never merged, and in one function body they happen in the order written.

**Timing.** Under the as-if rule a pure computation has no time: two `now()` calls around a pure call do not measure it, because the compiler may compute the pure call earlier, move it, or merge it with another. To measure how long one computation takes, that evaluation itself has to be an access to the clock. `time::timed` is an ordinary library function:

<!-- camel-snippet: fragment: the declaration of time::timed, quoted from the standard library -->

```cml
func timed::<T, R>(f: (x: T) => R uses var clock, x: T) => (R, float) {
    let t0 = now()
    let r = f(x)
    let t1 = now()
    (r, t1 - t0)
}
```

The type of the parameter `f` says `uses var clock`. **A call through a function value takes its resources from the type of the position it goes through**: a position that writes a resource clause gives the call those resources, and only one that writes none is filled in by the instantiation. So a call through this parameter is a write to the clock even when a pure function is passed in, on the same resource as the two clock reads around it, in the order written. It is an effect, so it is not computed earlier, not moved, not merged with another and not folded; the access completing is the computation really done, on a device too. A pass that replaces the callee with a known function, or inlines it, keeps the resources of that call. Repeated measurements and their statistics are `perf::timeit`, built on it.

**Waiting is the arrival of the clock.** The functions that wait are in the `time` module. The value of the primitive `until(t)` arrives when the clock reaches `t`: no earlier than `t`, and how much later depends on the schedule. The runtime holds the wait, and it takes no unit of execution; the access happens only at the moment of arrival, so the waits of different rounds may overlap. `sleep(d)` is `until(now() + d)`, `ticks(d)` is a stream of the clock, and `with_timeout` is written with `race`; they are all library functions of the `time` module.

- What comes after a wait is ordered after it by the dependencies that already exist: use the value that arrived, write it in a `sync` block (`sync { sleep(0.5); println('later') }`), or write a `loop` over a stream of the clock (something periodic).
- A wait that nothing uses does not run, and the compiler warns.
- Under test the runtime may hold these arrivals on a virtual clock: a test that waits takes no real time, and its result is determinate.

## 4.4 `var` and the order of writes

`var` is not a mutable thing but a way of writing values ([design principles 3.5](../../design-principles.en.md#35-references-var-and-let)): `var x = v` binds a name, `x = e` makes `x` name a new value, and a read takes the latest binding. The compiler turns these into wires between values (SSA), and the graph has no node for them; values themselves never change, and the language has no mutable cell. The only state that is really mutable and shared is a `Ref<T>` and the outside resources ([3.3](../../design-principles.en.md#33-resources-uses-and-pure)). Camel favours data flow: `var` is convenient to write, and means the same as the data flow written with `let`.

- **Assigning a `var` is not an effect.** An assignment gives a new value, and the reads after it take it; an assignment nobody reads is a value nobody uses, and is not computed: in `x = 1; x = 2; return x` nothing uses the value of the first assignment. A `var` is not a resource, so its writes carry no order edges between them, and the order a reader sees is the data dependency.
- **Mutability is written at the declaration.** A function that changes a name of its caller writes the parameter `var`; a C++ operator that changes an input in place marks that input `var` in its declaration in the same way. A function without a `var` parameter cannot change any name of its caller. Passing a `let` to a `var` parameter, and assigning to a non-`var` parameter inside a function body, are both compile-time errors (`SemanticDiag::ImmutablePassedToVarParam`); this is a check at compile time, not a lock on memory.
- **A `var` parameter is "a value in, a new value back"**: with a parameter `var y`, `f(x)` is `x = f'(x)`, where `f'` also returns the final value of `y`, which the call site writes back; inside the body `y` is the function's own name. This is Swift's `inout`. The argument must be a `var` name or a path that starts with one (`f(a[i])` writes back to `a[i]`); two `var` arguments of one call that start with the same name are a compile-time error (the write-back target repeats; an index is known only at run time, so the root decides), and so there are no aliases. The parameter's final value is only a returned value, so a function with a `var` parameter can still be pure, and need not be sync:

```cml
func bump(var counter: int) => int {
    counter += 1
    return counter
}

func twice() => int {
    var c = 0
    bump(c)
    bump(c)
    return c
}

func main() sync {
    println(twice())
}
```

```text
2
```

- A `var` context parameter (`with <var t: T>`) is likewise a value in and a value back, written back where the call is; so it cannot be partially applied ([6.4](06_expressions.md#64-calls)).
- **Assignments in branches and loops**: assigning an outer `var` in a branch is one of the branch's results (`if c then { x = 1 }` is `x = if c then 1 else x`); assigning an outer `var` in a loop body makes it state the loop carries.
- **A closure captures values**: a closure holds the value the name had when the closure was made, and cannot assign a name outside it (`SemanticDiag::ClosureAssignsCapturedName`, [6.9](06_expressions.md#69-lambdas-and-function-types)).
- **To share, use a `Ref`**: state that accumulates across calls flows as values first -- carried by a loop, taken as the old state by a function that returns the new one, injected at the call by a `with` context parameter. State that really has to be shared and mutable (state between callbacks when an outside framework runs the event loop, a buffer two consumers share, and the like) is the explicit mutable reference `Ref<T>`: `ref(v)` makes one, `get` reads it, `set` and `update` write it; the handle itself never changes, what it points to does, and a closure may capture it.
- **No `var` at the top of a module**: the top level holds declarations only and is evaluated once, with nowhere to bind a name again, so a top-level `var` is a compile-time error that suggests `let`; a `var` cannot be exported either -- export the functions that read and write it.

## 4.5 `#macro` functions

`#macro` is a standard tag ([6.2](../../design-principles.en.md), [8](../../design-principles.en.md)), written before a function declaration, usable without an import:

```cml
#macro func cube(x: int) => int { return x * x * x }

func main() sync {
    println(cube(3))
}
```

`camel m.cml` and `camel m.cml std::macro std::nvm` both print `27`; in the graph of the latter, `cube(3)` is already the constant `27` (which can be seen with `camel m.cml std::macro std::rgir std::nop`).

`#macro` is a mark on the declaration, not part of the function type: the function type is that of an ordinary function. It may be written only on a function declaration; on a type, field, parameter or block it is a tag-position error, and `#macro<...>` is a tag-argument-count error. A lambda has no declaration to carry it, so `#macro` cannot be written there.

- The tag itself does not define a stage, and it is not mandatory: when the pipeline has no `std::macro`, a macro function is just an ordinary function.
- Only calls whose arguments are all constants (or results of another macro call) are evaluated ahead of time; otherwise the call is left to run time.
- Side effects in the body of a macro function are handled as in an ordinary function: they happen at the time of evaluation.
- Evaluation proceeds in rounds: a round's results become the next round's constants, until no call can be evaluated ahead of time any more. A macro function value obtained in one round can therefore be expanded in the next.
- A failure of ahead-of-time evaluation (an operator reports an error, or the evaluation depth limit is exceeded; the default is 64 levels, adjustable with `--max-macro-depth`) is a run-time fault, like a fault during the run of any pass: the stage is `pass:std::macro`, the position is the call, the program does not run, and the effects the evaluation performed before failing stay. A loop evaluated by `std::macro` runs at most 1,000,000 rounds (`--max-macro-rounds`), and passing that is the same fault.
- `grad` and the other automatic-differentiation operators are macro operators — a fact of the operator declaration, not the `#macro` tag; using them requires `std::macro` in the pipeline (section 16 of the tutorial). This is a precondition of that library, not a constraint of the language.

## 4.6 Faults, exit and resource limits

A **fault** is a situation in which the program cannot continue: a zero divisor, an out-of-range subscript, a `match` with no matching case, too deep a recursion, number text that cannot be converted, and so on. A fault terminates the program with a source location and exit code 1; output produced before it is written out as usual. A fault is not an error value, and `!!` cannot catch it; a fault written in a `try` block becomes an error value at the exit of the block (see below).

A fault propagates along dependencies: a computation that faults gives no value, the computations that depend on it do not run, and those that do not depend on it run as usual, external accesses included, so which effects ran is determinate, whatever the scheduler. When several faults occur, the first in the canonical order is reported; a repetition whose rounds have no order among them (an `each`) reports the one at the lowest index ([4.8](#48-order-in-higher-order-operators)).

<!-- camel-snippet: counter-example: the index is deliberately past the end and the program is written to stop there; a wrong program like this is not a program a graph pass can finish -->

```cml
func main() sync {
    let xs = [1, 2, 3]
    println('before')
    println(xs[5])
    println('after')
}
```

```text
before
error[RuntimeDiag::IndexOutOfRange]: Index 5 is out of range for an array of length 3.
  --> fault.cml:4:15
   |
 4 |     println(xs[5])
   |               ^
help: Ensure the index is within the valid range of the collection.
```

The path in the location line is the one written on the command line: `camel fault.cml` prints `fault.cml:4:15`, `.\fault.cml` prints `.\fault.cml:4:15`, and an absolute path is printed as an absolute path. The compiler does not rewrite it, so the same source gives the same diagnostic on any machine.

**A `try` block turns faults into error values** (see [6.6.1](06_expressions.md#661-try-blocks)): the block of `try { … }` becomes a subgraph of its own when the graph is built, which the enclosing graph calls once; a fault made in the block becomes an error value at the exit of that subgraph, and the value's type is `T!`. The exit of a subgraph has three behaviours for a fault and no others: an ordinary function and an ordinary block hand it outwards, the root function of the whole program terminates with a location, and the subgraph of a `try` block turns a fault that arose in the block into an error value. A resource limit such as too deep a recursion or running out of memory is not turned, and still terminates the program.

**`exit(n)`** ends the program immediately with exit code `n`; earlier output is written out as usual.

**Recursion depth.** A call in tail position does not occupy a stack frame, and tail recursion can be arbitrarily deep. The number of calls open at the same time in non-tail recursion has a limit, 1000 by default; exceeding it is the fault `RuntimeDiag::MaxRecursionDepthExceeded`; adjust it with `--max-recursion-depth <n>`. The count includes calls through function values and the calls a higher-order operator makes for each element. The default is the same on every back end, and the parallel scheduler counts like the others.

<!-- camel-snippet: counter-example: the last call is chosen to go past the limit and the program is written to stop there; a wrong program like this is not a program a graph pass can finish -->

```cml
func depth(n: int) => int {
    return if n == 0 then 0 else 1 + depth(n - 1)     // non-tail recursion
}

func count(n: int, acc: int) => int {
    return if n == 0 then acc else count(n - 1, acc + 1)   // tail recursion
}

func main() sync {
    println(count(1000000, 0))
    println(depth(200))
    println(depth(1200))
}
```

```text
1000000
200
error[RuntimeDiag::MaxRecursionDepthExceeded]: Maximum recursion depth (1000) exceeded when evaluating graph '__g_7__'.
```

(Followed by the location and a suggestion.)

**Other limits**: the nodes, blocks and edge-table entries of a single graph are each at most 65,535; the three memory regions graph space, permanent space and metaspace are 256 MB each, adjusted with `--spaces graph_mb=`, `--spaces perm_mb=` and `--spaces meta_mb=` respectively, and exhausting one is `RuntimeDiag::MemoryExhausted`. For the full table see "Resource limits" in [cli.md](../../cli.md).

## 4.7 Passes and pipelines

A program is processed by the sequence of passes on the command line: `camel file.cml pass1 pass2 ...`. Each pass transforms the graph, executes the graph (a scheduling pass) or translates the graph into something else (a translation pass).

| Pass | What it does |
|---|---|
| (none written) | `std::run`, that is `std::fvm` |
| `std::nvm` | Node VM: interprets directly on the graph |
| `std::fvm` | Bytecode VM |
| `std::jit` | Bytecode VM with JIT compilation; graphs that cannot be compiled are executed by the interpreter |
| `std::prl` | Parallel scheduling: nodes that do not depend on each other can execute concurrently |
| `std::macro` | Evaluates macro calls ahead of time |
| `std::opt` (the name of the default pipeline), `std::cxx::inline`, `std::cxx::fold`, `std::cxx::cse`, `std::cxx::dce` | Optimisation |
| `std::rgir`, `std::gir` | Print the graph (DOT format) and hand it on unchanged |
| `std::stats` | Prints statistics of the graph and passes the graph on unchanged |
| `onnx::export_model`, `std::cpp` | Translate to an ONNX model, to C++ source |

- **The language does not restrict the order of passes, and the order can affect the result.** Passes modify the graph and may have side effects; "the same behaviour under any sequence of passes" is not a property of the language.
- A scheduling pass executes the program and answers with the residual graph or an empty one; passes written after one that answered with an empty graph do not run (there is a warning `RuntimeDiag::PassesNeverRun`). A rewriting pass and a translation pass both hand a graph on, so the passes after them still run. `std::nop` is the scheduling pass that produces no effect: to look without running, write it last. When the graph is still there after the passes written, the default pass runs next.
- The source-level rules (`var`/`let`, `sync`) constrain how the compiler builds the graph; once the graph has been obtained, these rules no longer constrain later passes. The optimisation passes of the standard library aim not to change the result of the program; this is a quality requirement on those passes, ensured by tests.
- When a pass of some module (such as `onnx::export_model`) is written on the command line, the compiler loads that module automatically.

## 4.8 Order in higher-order operators

Repetition comes in two kinds: one whose rounds use the previous round's result, or produce effects in order, is a `loop` ([6.8.6](06_expressions.md#686-loop)); one whose rounds have no order among them is an `each`, a `find` or a `race` ([6.8.7](06_expressions.md#687-each-and-each-arrived)). The higher-order operators of the library are written with these two and ordinary recursion. Whether rounds may run out of order, and whether they may run in parallel, is decided by properties -- the element function is pure, the rounds' effects do not conflict, the merge tree is fixed -- or written out by the program with `each`, never by a function's name, so the library has no `unordered_` names.

- `map` and `filter` are library functions written with `each`: `xs->map<f>` is `each for x in xs do f(x)`, and `xs->filter<p>` is `each for x in xs if p(x) do x`; a round's value is the element handed out. The output follows the input: each name in the library has one definition -- an array in gives an array out, a stream in gives a stream out; an array argument gives an array result, and a chain of calls fuses into one loop in which the intermediate arrays disappear ([6.10](06_expressions.md#610-higher-order-operators)). The element function may have effects: `each` is the program's declaration that the rounds have no order, so their effects may interleave, each access is atomic, and the results are still by position; when the effects must happen in the order of the elements, use `foreach`.
- `fold(xs, f, init)` is `(loop acc = init for x in xs->stream do f(acc, x))->last`: from left to right, each step using the previous step's result, giving the final state, and `init` when there is no round; it walks the input as a stream inside, only one state flows throughout, and the sequence is not stored. `scan(xs, f, init)` is the value of that same loop (the same meaning as JAX's `lax.scan`), item k being the state after round k, without `init`. Both work on arrays and on streams. For an associative numeric operation (such as addition), writing `fold` is enough to run in parallel: the `reassociate` permission, granted by default, lets an optimisation pass regroup the accumulation into a tree, computed in parallel and with the precision of pairwise summation; `#strict` takes the permission back, and the fold runs strictly from left to right ([3.2.1](03_data_model.md#321-the-numeric-contract-of-floating-point)).
- `foreach(xs, f)` is `loop for x in xs do f(x)` and runs the effects in index order. When the rounds' footprints do not conflict the order is not observable, and an optimisation pass may rewrite it as an `EACH`; with a conflict it may not, since only the program itself, with `each`, gives up the order between conflicting accesses.
- `pairwise_fold(xs, op)` merges pairwise, level by level, with no initial value; `op` has the type `(a: T, b: T) => T`. A `loop` goes up one level at a time, and on each level an `each` merges every two neighbours into one, the last one waiting for the next level when the count is odd, until one is left; an empty array has no result and is the fault `InvalidArgument`. The merge tree is given by this code and fixed by the number of elements alone, so the result is the same bits on every back end, floating point included; an `op` that is not associative still gives a determinate result, only no longer the left-to-right fold. The pairs of one level do not depend on each other, and the parallel scheduler runs them concurrently as usual. `pairwise_scan(xs, op)` gives the prefix results on the same tree: position k is the merge of the first k+1 elements. Both are for arrays. For an associative operation the user defines (merging statistics, a chain of matrix products), an optimisation pass cannot tell whether it may be regrouped; writing `pairwise_fold` says that merging in pairs is allowed. A numeric operation needs only `fold` (the `fold` item of this section).
- **A race happens only where the program declares one.** In ordinary code, conflicting accesses to one resource are put in order by the resource system, and there is no data race; only `each`, `find` and `race` give up the order between rounds. Writing one accepts the nondeterminism that comes with it; to keep rounds consistent with each other, use an atomic operation or `do atomic` ([4.3.4](#434-do-atomic)).
- **Faults**: when a round of an `each` faults, the rounds already started run to their end; the rounds not yet started whose index is above the lowest known fault may not start, and those below it still do; the fault at the lowest index is reported. Taking `->first` of an `each`'s result is the hit at the lowest index, together with the faults met before it. `map` and `filter` are written with `each`: when element k faults, the stream their stream version hands out ends at position k with that fault ([7.3.2](07_statements.md#732-streams)), and the result of their array version is that fault.
