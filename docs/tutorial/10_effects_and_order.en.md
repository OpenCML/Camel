# Chapter 10 · Effects and order

[中文](10_effects_and_order.cn.md) | English · [Back to the contents](../../README.md)

Chapter 9's sentence has a price: **an expression is evaluated because somebody needs its result**. So why does
"print a line" happen at all? And which of two prints goes first? This chapter is Camel's answer to both: effects and
order are not defaults, they are **written in the program**, and the graph has edges that say so.

## What nobody needs: a read does not run, a write does

[`examples/10_unused_effect.cml`](examples/10_unused_effect.cml):

```cml
// A write whose result nothing needs still runs: `greet`'s body is a region, so its `println`
// prints although nothing uses the result and the body is not a sync block (3.1).
// Run: camel docs/tutorial/examples/10_unused_effect.cml

func greet() => int {
    println('hello from greet')
    return 1
}

func main() sync {
    println(greet())
}
```

```bash
camel docs/tutorial/examples/10_unused_effect.cml
```

```text
hello from greet
1
```

Both lines are printed. The `1` that `greet` returns still does not depend on that `println`'s result, but a
`println` is a **write**: a write to a resource outside the program is used by the region it is written in, and
`greet`'s body is a region, so it runs -- no `sync` needed. What really is dropped for lack of a reader? A **read**:
an external read whose result nobody uses does not run, and nothing is reported for it
([language reference 4.2](../language/en/04_execution_model.md#42-evaluation-by-dependency)). A write of a handle
(`Ref` and the other named reference types) follows that same rule
([design principles 3.1](../design-principles.en.md#31-evaluation-by-dependency),
[3.3](../design-principles.en.md#33-resources-uses-and-pure)), for the reason the outside write has: its reader may
stand in the caller, in a closure called later, or behind another name of the same box, and this graph cannot see all
of them.

The rule and its reason: the only order a program can observe comes from **values being passed** and from **order
written down**. Everything else may run in parallel, be reordered, be dropped -- so the compiler assumes nothing. Write
`sync` where order matters. Whether something runs at all is a second rule: a read runs when its result is needed, a
write runs when its region runs.

## `sync` on a function body

`sync` after the return type says that this function body is a **sync block**: the statements written directly in it
run in the order written, and they have all finished when the function hands out its result. The same program as above,
with `greet`'s body made a sync block ([`examples/10_sync_body.cml`](examples/10_sync_body.cml)):

```cml
// The same two statements as 10_unused_effect.cml, in a sync body: now both run.
// Run: camel docs/tutorial/examples/10_sync_body.cml

func greet() => int sync {
    println('hello from greet')
    return 1
}

func main() sync {
    println(greet())
}
```

```bash
camel docs/tutorial/examples/10_sync_body.cml
```

```text
hello from greet
1
```

Both lines appear, and the warning is gone. **A function's behaviour is decided by the function itself**: `main`'s sync
block has no say over the statements inside `greet`, and the other way round -- a call puts one function's subgraph into
a larger graph without changing its structure
([language reference 4.3.2](../language/en/04_execution_model.md#432-a-functions-behaviour-is-decided-by-the-function-itself)).

## `sync` does not reach inward

A sync block orders only **the statements written directly in it**. An `if`, a loop body or a nested block written
inside it behaves as it is written: write `sync` there too if you want order there.
[`examples/10_sync_block.cml`](examples/10_sync_block.cml):

```cml
// A sync function body orders its own statements. What is written inside it -- an arm, a loop
// body -- is ordered only if it says `sync` itself.
// Run: camel docs/tutorial/examples/10_sync_block.cml

func report(second: bool) => int sync {
    println('the body is a sync block')
    if second then { println('three'); println('four') }
    if second then sync { println('five'); println('six') }
    return 0
}

func main() sync {
    println(report(true))
}
```

```bash
camel docs/tutorial/examples/10_sync_block.cml
```

```text
the body is a sync block
three
four
five
six
0
```

`three` is printed too: that `if`'s arm is not a sync block, but the arm is a region, and a write to `console` in it is
used by that region -- `println('three')`'s result is wanted by nobody and it runs all the same. What the arm's missing
`sync` decides is **order**: those two statements have none. The second `if`'s arm says `sync`, and both of its
statements run, in order.

The reason for this rule is that **a block's meaning does not change with where it is written**: if an arm inherited the
outer `sync`, the same lines would mean two different things depending on their neighbours, and a reader would have to
look upward to know whether they are ordered
([design principles 3.4](../design-principles.en.md#34-sync-blocks)). One sentence worth remembering: `sync` says "this
block is in order", not "everything from here on is in order".

## `var` and the order of writes

A `var` is a name that can be rebound to a new value; the order of its writes and reads also comes from the sync block it is written
in. [`examples/10_var_order.cml`](examples/10_var_order.cml):

```cml
// A `var` and the order of its writes: in a sync body the statements run in the order written, a
// read takes the value of the most recent write before it, and a write nobody reads does not run.
// Run: camel docs/tutorial/examples/10_var_order.cml

func bump(var counter: int) => int sync {
    counter += 1
    return counter
}

func twice() => int sync {
    var c = 0
    bump(c)
    bump(c)
    return c
}

func latest() => int sync {
    var c = 1
    c = 2
    let before = c
    c = 3
    return before
}

func main() sync {
    println(twice())
    println(latest())
}
```

```bash
camel docs/tutorial/examples/10_var_order.cml
```

```text
warning[SemanticDiag::UnusedAssignedValue]: The value this assignment stores is never read.
   --> docs/tutorial/examples/10_var_order.cml:21:7
    |
 21 |     c = 3
    |       ^
help: An assignment stores a value for whatever reads the variable afterwards, and nothing reads this one: the value the assignment computes is dead. Remove the assignment, or read the variable after it.

2
2
```

Two rules, one `2` each:

- `twice`: both `bump` calls are in the same sync block, so they run in the order written, the second sees the value the
  first wrote, and the result is `2`.
- `latest`: `let before = c` **reads the most recent write before it**, the version written by `c = 2`; the later
  `c = 3` cannot reach back to it. So `before` is `2`, whatever `c` becomes afterwards.

That last `c = 3` stores a value nothing reads, which is what the warning above says: **a write that nothing reads
afterwards leaves a value nobody uses**. It leads to the next rule. The same variable, two function bodies, the same output,
and the same one report for both -- assigning to a `var` is not an effect
([design principles 3.1](../design-principles.cn.md#31-按依赖求值), 3.3), so what is reported is "this value is never
read", not "this assignment has side effects"
([`examples/10_write_nobody_reads.cml`](examples/10_write_nobody_reads.cml)):

```cml
// A write nobody reads is not executed, and outside a sync block nothing orders it after the
// earlier uses of the variable. Both programs below print the same `1`: what the sync block adds is
// the guarantee, not the value.
// Run: camel docs/tutorial/examples/10_write_nobody_reads.cml

func unordered() => int {
    var c = 1
    let before = c
    c = 5
    return before
}

func ordered() => int sync {
    var c = 1
    let before = c
    c = 5
    return before
}

func main() sync {
    println(unordered())
    println(ordered())
}
```

```bash
camel docs/tutorial/examples/10_write_nobody_reads.cml
```

```text
warning[SemanticDiag::UnusedAssignedValue]: The value this assignment stores is never read.
  --> docs/tutorial/examples/10_write_nobody_reads.cml:9:7
   |
 9 |     c = 5
   |       ^
help: An assignment stores a value for whatever reads the variable afterwards, and nothing reads this one: the value the assignment computes is dead. Remove the assignment, or read the variable after it.

warning[SemanticDiag::UnusedAssignedValue]: The value this assignment stores is never read.
   --> docs/tutorial/examples/10_write_nobody_reads.cml:16:7
    |
 16 |     c = 5
    |       ^
help: An assignment stores a value for whatever reads the variable afterwards, and nothing reads this one: the value the assignment computes is dead. Remove the assignment, or read the variable after it.

1
1
```

Both functions print `1`: the read takes the version from before the write, the write is read by nobody, and both are
reported as `SemanticDiag::UnusedAssignedValue` -- one diagnostic asks only whether anything reads the **value**, which
has nothing to do with whether the write runs. The difference is the guarantee: the write inside the sync block
**certainly happens** (the statements written directly in a block run with the block), while the write outside one has
nothing that wants it and does not run at all. Remove the assignment, or read the variable after it -- either is a fix.

What is really dropped for lack of a reader is a **read**: an external read whose result nobody uses does not
run, and nothing is reported for it -- the diagnostic that used to name a statement which does not run went with the
region roots (the ruling of 2026-11-17), because a call, a loop and a block that write run with the region they are
written in.
The read below is wanted by nobody, so it does not run; `println` is a
**write** to standard output, used by the region it is written in, so it runs:

```cml
import { get_env } from env

func main() {
    get_env("CAMEL_TUTORIAL_NOBODY_READS_THIS")
    println(7)
}
```

```text
7
```

One sentence to take away: **correct output is not the same as a correct program**. Write `sync` where order matters,
and the compiler may no longer move it.

## Effects on one resource order themselves

What an effect acts on is called a **resource**: standard output is one, the file system is one; a `var` is not one --
assigning to a variable of the program is not an effect, it is a value under another name
([design principles 3.3](../design-principles.en.md#33-resources-uses-and-pure)). **Two effects on the same resource
that both execute happen in the order written, and need no sync block**. In
[`examples/10_same_resource.cml`](examples/10_same_resource.cml) both prints go to standard output, so they happen in
the order written with no warning at all:

```cml
// Two effects on the same resource (the console) keep the written order without a sync block.
// Run: camel docs/tutorial/examples/10_same_resource.cml

func report() {
    println(5)
    println(5)
}

func main() {
    report()
}
```

```bash
camel docs/tutorial/examples/10_same_resource.cml
```

```text
5
5
```

`report` holds two prints, and what runs them is not a reader of their result -- `println` gives back `void`, nothing at
all -- but the **write itself**: the writes of a region run with that region
([design principles 3.1](../design-principles.en.md#31-evaluation-by-dependency)). There is no `sync` here and no warning
-- **the order within one resource comes from the resource itself**.

The other way round: two effects on **different** resources have no order between them unless you write them into one
sync block. So a requirement like "write the file first, then print" is written as a sync block, not left to the
compiler to guess.

## Effects as resources: `uses` in a signature

Which resources a call touches is **part of its type**: `func save(p: Params): unit uses var fs`. In Camel you may write it
by hand or leave it out -- the compiler infers it from the callees of the body (taking a fixed point on recursion) and
records it in the function type it displays. This program puts the forms side by side
([`examples/10_resources.cml`](examples/10_resources.cml)):

```cml
// What a call touches: a resource of the module, a group of them, a handle type and `uses` on a
// handle parameter. A variable is never written in a clause -- a `var` parameter is declared by the
// `var` in the parameter list and its uses are measured from the body -- so `bump` writes the variable
// it is handed and every clause here names exactly what its body reaches.
// Run: camel docs/tutorial/examples/10_resources.cml

import state

resource db
resource io = [db, console]

/// A named handle type: `type Stream& = Slot` declares a named reference type whose values are
/// handles (design principles 3.3, 3.5); `Slot` is the content. The function that promises
/// `uses s` for the handle takes the anonymous reference type `Slot&`: the clause names the one
/// handle it is handed, not every handle of the type.
type Slot = { id: int }
type Stream& = Slot

func read_id(s: Slot&) => int uses s {
    return state::get(s).id
}

func tick() => void uses var io {
}

func bump(var cell: int) => int sync {
    cell += 1
    return cell
}

func main() sync {
    let initial: Slot = { id: 7 }
    let s: Stream = state::ref(initial)
    println(read_id(s))
    tick()
    var cell = 0
    println(bump(cell))
}
```

```bash
camel docs/tutorial/examples/10_resources.cml
```

```text
7
1
```

What may follow `uses`: the grammar is `resourceClause` in
[language reference 8.5](../language/en/08_top_level_and_grammar.md#85-the-complete-grammar), the meaning is
[design principles 3.3](../design-principles.en.md#33-resources-uses-and-pure).

- **A resource the module declares**: `resource db`. A module may declare its own resources, and may group several of
  them: `resource io = [db, console]`.
- **A resource every program has**: `console`, `clock`, `env`, `fs`, `heap`.
- **A handle parameter**: `uses s`. This says "the call touches the value you hand it" -- handle-style: operations on one
  handle keep the written order, different handles do not constrain each other. A `var` parameter is not written this
  way: it is a variable, see the next entry.
- **How the call touches it is written in front of the name**: without `var` the entry reads, with `var` it writes, the
  same meaning a `var` parameter has (design principles 3.3): `uses s` reads the handle, `uses var s` writes it,
  `uses fs` reads a file, `uses var fs` writes it. An **external** resource follows the same rule -- there is no
  exception that one of them always carries `var`: for a resource a call only reads, such as `clock` or `env`, the
  entry is written without it. An inferred type, a `tooltip` and a diagnostic all print the entry that way, so
  `uses fs` and `uses var fs` are told apart at a glance.
- **A variable is not written in `uses`**: a `var` parameter, a module-level `var`, a captured variable and a local
  are all variables, and a clause names none of them (`SemanticDiag::VariableInUses`). A variable is declared in one
  place -- the `var` in a parameter list, the `var` of a module declaration, the `var` or `let` that binds it -- and
  which calls touch it, reading or writing, is measured from the body and printed in the signature the compiler
  derives. `bump` above is that case: its clause is empty and its type still reads `uses var cell`.
- **A named reference type is a handle type**: `type Stream& = Slot` declares a named reference type (`Slot` is its
  content). **Every value** of it is a resource of its own (design principles 3.3, 3.5). A handle is made by
  `state::ref` (the `state` module, see the [standard library reference](../stdlib-reference.md)), and `state::get`
  reads its content; `read_id` takes the handle as the anonymous reference type `Slot&`, and `uses s` claims "I touch
  the handle you give me", not "I touch every such reference".

Draw the graph of this program and the `tooltip` of a function node is the resource set the compiler inferred:

```text
            tooltip="(s: Slot&) => int uses s";
            tooltip="() => void uses [var db, var console]";
            tooltip="(var cell: int) => int uses var cell";
```

All three lines say what a call touches: `read_id` touches the handle it is given, `tick` touches the `console` group
(expanded to `db` and `console`), `bump` touches the variable the caller hands it. **That is resource inference**: you need
not write it, and it is visible on the graph; what you write is a promise, and a body that goes beyond it is a compile
error (the errors below).

What a wrong clause looks like (all compile errors):

- a name that is neither a parameter nor a resource: `SemanticDiag::UnknownResource`.
- a variable in a clause (a `var` parameter, a module `var`, a captured variable): `SemanticDiag::VariableInUses` --
  a variable is declared once, and which calls touch it is measured from the body and printed in the derived
  signature.
- `pure` together with `uses` in one signature: `SemanticDiag::PureAndUses` -- `pure` says "never a write",
  `uses` says "these", and only one of the two may be written.
- a body-less declaration (a native operator) whose clause is not the operator's: `SemanticDiag::NativeResourceMismatch`
  -- such a declaration *is* the whole signature of the operator, resources included.
- a body that goes beyond its own `pure`/`uses` promise: `SemanticDiag::UsesPromiseViolated`. `uses` is an upper bound
  and `pure` is no write; the error is at the declaration and the note points at the first use the signature does
  not promise (a `pure` signature with a `var` parameter is reported here too: a `var` parameter is a resource by
  itself).

[`examples/10_uses_beyond.cml`](examples/10_uses_beyond.cml) is one such place: the clause writes `db` and the body
writes the standard output.

<!-- camel-snippet: counter-example: this program is meant not to compile: the body goes beyond the clause, so the text block below is the diagnostic, not output -->

```cml
// A counter-example: `stamp` promises `db`, and its body writes the standard output, which the
// clause does not name. The declaration is refused where it is written, and the resource it left
// out is named.
// Run: camel docs/tutorial/examples/10_uses_beyond.cml

resource db

func stamp() => int uses var db sync {
    println('x')
    return 1
}

func main() sync {
    println(stamp())
}
```

```bash
camel docs/tutorial/examples/10_uses_beyond.cml
```

```text
error[SemanticDiag::UsesPromiseViolated]: '() => int uses var db' does not keep its resource promise: console.
   --> docs/tutorial/examples/10_uses_beyond.cml:8:1
    |
  8 | func stamp(): int uses var db sync {
    | ^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^^
  9 |     println('x')
    |     ^^^^^^^^^^^^
 10 |     return 1
    | ^^^^^^^^
 11 | }
    | ^
note: the body reaches past the promise from here on: this is the first use the signature does not name
   --> docs/tutorial/examples/10_uses_beyond.cml:9:5
    |
  9 |     println('x')
    |     -------
help: A signature is a promise the compiler checks against the resources the function uses. 'uses' is an upper bound, so every resource the body writes must be named there; 'pure' promises no write, and what the body reads keeps that promise. A 'var' parameter is written by the call, and so is a capture. Change the body so that it no longer writes it, or change the signature to name it. When the use is a call through a parameter of function type, what the call reaches is the instantiation's: write 'pure' on the parameter to promise no write, or write there the resources the values it takes write.

camel: 1 error
```

The diagnostic says three things: **which promise** (`'() => int uses var db'`), **what the body reached past it**
(`console`), and **which use crossed it** (the `note` points at the first use the signature does not name). There are
two repairs: the body stops reaching for it, or the clause is widened to name it.

## `pure`: writing nothing, reading anything

`pure` is the promise that a call writes nothing: no `Ref`, no external resource. What it reads is
allowed -- a read is a dependency and not an effect. Written in a **function type** it is a
requirement: whoever passes a function in must pass one whose **inferred** resource set does not go
beyond it -- a function that uses fewer resources fits where more are asked for, and not the other way
round ([design principles 3.3](../design-principles.en.md#33-resources-uses-and-pure)).
**What is written is the promise, and a body that goes beyond it is a compile error**: a named function
is held to the clause it writes (`pure` must come out with no write), and an anonymous function has no clause --
its resources are inferred, so a lambda that writes nothing, or a named function whose body writes
nothing, fits a `pure` parameter. `apply` in
[`examples/10_pure_callback.cml`](examples/10_pure_callback.cml) accepts only a pure function:

```cml
// `pure` in a function type is part of the requirement: what is compared is the resources the
// argument's body infers against what the parameter asks for -- no write -- and `twice` writes nothing.
// Run: camel docs/tutorial/examples/10_pure_callback.cml

func apply(f: (x: int) => int pure, x: int) => int {
    return f(x)
}

func twice(x: int) => int pure {
    return x * 2
}

func main() sync {
    println(apply(twice, 4))
}
```

```bash
camel docs/tutorial/examples/10_pure_callback.cml
```

```text
8
```

Pass a function that touches a resource and the trouble is not a wrong value but a **signature that does
not match**: what is compared is the **resources the argument infers against the resources the parameter
asks for**, and the error is raised at the call
([`examples/10_pure_callback_wrong.cml`](examples/10_pure_callback_wrong.cml)):

<!-- camel-snippet: counter-example: this program deliberately does not compile: the call is a mismatch, so the text block below is the diagnostic, not output -->

```cml
// A counter-example: `noisy` prints, so what its body writes does not fit the promise the
// parameter asks for. The error names the signature that would have matched.
// Run: camel docs/tutorial/examples/10_pure_callback_wrong.cml

func apply(f: (x: int) => int pure, x: int) => int {
    return f(x)
}

func noisy(x: int) => int sync {
    println(x)
    return x * 2
}

func main() sync {
    println(apply(noisy, 4))
}
```

```bash
camel docs/tutorial/examples/10_pure_callback_wrong.cml
```

```text
error[SemanticDiag::NoMatchingFunction]: No matching function found for argument types: <> ((x: int) => int, int).
   --> docs/tutorial/examples/10_pure_callback_wrong.cml:15:18
    |
 15 |     println(apply(noisy, 4))
    |                  ^^^^^^^^^^
help: Check the number and types of arguments to ensure they match one of the available overloaded function signatures. Available overloads, with the reason a candidate does not take the call where known:
          apply: (f: (x: int) => int pure, x: int) => int

camel: 1 error
```

Note the `Available overloads` line of the error: it writes the required signature out
(`(f: (x: int) => int pure, x: int) => int`). `pure` in a function type means exactly that it is part of the type --
not a comment, not a convention, but a matching rule.

## On the graph

Take `twice` of [`examples/10_var_order.cml`](examples/10_var_order.cml) (`camel docs/tutorial/examples/10_var_order.cml std::rgir std::nop` prints its subgraph). A `var` leaves no node of its own on the graph: it is a name, and every write gives the name a new value.

- `var c = 0` builds only the `0`; `c` names it.
- The two `bump(c)` calls are two nodes. Each reads the value `c` names when it runs and gives back the new value of its
  `var` parameter; the call writes that value back, so after the first call `c` names the first call's result and after the
  second, the second call's. **The second call reads the first call's result through a data edge**, and that edge is what
  puts them in order and what makes the first write needed. There is also **a sync edge between them** (dashed,
  `type="CTRL"`): they are written in a sync block, so the second comes after the first.
- `return c` reads the second call's result, which is where the `2` comes from. The first write is not a value nobody
  reads: the second call needs it.
- A `GATE` appears at the end of the sync chain only when the value the function hands out is not already computed from the
  last statement: it reads the value on one side, takes the chain's tail on the other, and passes the value on unchanged
  ([design note: the three kinds of edges](../design/effects/edges.cn.md)).

The graph has three kinds of edges, and this chapter has accounted for the last two:

| Edge | What it does | Where it comes from |
|---|---|---|
| data edge | where a value comes from; a needed node passes "needed" to what it reads | values being passed |
| sync edge | order, and the earlier statement is thereby needed | adjacent statements of a sync block |
| order edge | order only, and it does **not** pass "needed" | effects on the same resource |

**Only data edges and sync edges decide whether something runs**; an order edge only says who is first when both run.
That consequence is worth a lot: an effect that nobody needs and that is not in a sync block may not run at all -- the
`1` at the beginning of this chapter is exactly that.

## Exercise

1. Write `sum_upto(n: int): int sync`: add 1 to `n` with a `var`. Why is `sync` needed here (hint: what about the
   statement inside the loop body)?
2. Write `apply(f: (x: int) => int pure, x: int): int` and use it to square `5`. What do you see if you pass
   `println`?
3. The two functions of [`examples/10_write_nobody_reads.cml`](examples/10_write_nobody_reads.cml) print the same
   number. Make `ordered` a **non**-sync body: does the output change? Why?

The answer is [`examples/10_exercise.cml`](examples/10_exercise.cml):

```cml
// The answer to the exercise of chapter 10: a `var` written inside a sync block, and a callback
// that has to be pure.
// Run: camel docs/tutorial/examples/10_exercise.cml

func sum_upto(n: int) => int sync {
    var total = 0
    loop i = 1 while i <= n do sync {
        total += i
        i + 1
    }
    return total
}

func apply(f: (x: int) => int pure, x: int) => int {
    return f(x)
}

func square(x: int) => int pure {
    return x * x
}

func main() sync {
    println(sum_upto(4))
    println(apply(square, 5))
}
```

```bash
camel docs/tutorial/examples/10_exercise.cml
```

```text
10
25
```

1. The accumulation of `sum_upto` is written in the loop body, and **a loop body is a block of its own**: order there
   needs its own `sync` (`loop ... do sync { ... }`). The outer `sync` does not reach it.
2. `apply(square, 5)` is `25`; with `println` it is `SemanticDiag::NoMatchingFunction`, and the error lists the required
   `(x: int) => int pure`.
3. The output is still `1`: the read still takes the version from before the write. What changes is the **guarantee** --
   the write is no longer inside a sync block, and since nothing reads the variable after it, the value it stores is used
   by nobody, so the whole write does not run and `SemanticDiag::UnusedAssignedValue` is reported.

## Reference

- [Language reference 4.2, Evaluation by dependency](../language/en/04_execution_model.md#42-evaluation-by-dependency)
- [Language reference 4.3, `sync`](../language/en/04_execution_model.md#43-sync)
- [Language reference 4.4, `var` and the order of writes](../language/en/04_execution_model.md#44-var-and-the-order-of-writes)
- [Design principles 3.3, Resources, `uses` and `pure`](../design-principles.en.md#33-resources-uses-and-pure)
- [Design principles 3.4, `sync` blocks](../design-principles.en.md#34-sync-blocks)
- [Design note: the three kinds of edges (data, sync, order)](../design/effects/edges.cn.md)
