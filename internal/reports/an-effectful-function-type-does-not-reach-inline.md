# A function type that carries effects does not reach `graph::inline`'s `G`

## The reading

`test/cases/probe/editview/sec2_log.cml`, compiled with `check`:

```
expected exit 0, got exit 1
(sec2_log)…/sec2_log.cml:6:23: [Error]: No matching function found for argument types:
<> (Node?, (y: float) => float uses var console, Node?). Check the number and types of arguments …
    <graph:inline>: (at: Node, fn: G) => Node uses var at
 (name=SemanticDiag::NoMatchingFunction, code=0x0300000F)
```

Line 6, column 23 is the `inline(...)` call:

```camel
let w = inline(out, func (y: float) sync { println(`result = ${y}`); y }, out)
```

The case is design `docs/design/graph-editing/README.cn.md` section 2, example 2, written verbatim;
`test/plans/probe/editview.plan.toml` entry `editview.sec2_log` is the one red of that plan's twenty.

## What the two sides are

- `graph::inline` is `src/stdlib/graph.cml:466`:
  `export func inline::<G>(at: Node, fn: G) => Node when is_function::<G>()`.
- The argument is a function type that carries an effect row: `(y: float) => float uses var console`.
- The condition `is_function::<G>()` is text that a declaration carries; `src/compile/src/gir/builder_tags.cpp:87-93`
  is where a condition is read and the type is matched against it (`foldedType(decl.when).find("is_function::<" + foldedType(type) + ">()")`).
  Whether the fold keeps or drops the `uses var` row on both sides is the next thing to read, and is
  not answered here.

## The question

Should `G`, constrained by `is_function::<G>()`, accept a function type that states an effect
(`uses var console`)?

Two things follow from either answer and neither is free:

- If it should, then a function with effects is a `G`, and `inline` has to carry the effects of the
  function it writes into the graph: the node it makes stands for code that prints, so the effect
  facts of the result would have to say so.
- If it should not, then the design example writes something the type system refuses, and the
  example is where the design states the reading.

## Three candidates, with what each costs

1. **The fold keeps the effect row, on the condition and on the type.** Then the two texts differ
   (`is_function::<(y: float) => float uses var console>()` against the condition the declaration
   substituted into), and the answer is "no" for a reason the text explains. Cost: every user of
   `is_function::<T>()` then needs to know that an effectful function is not one, and the design
   example stays refused unless the example changes too.
2. **The predicate answers about the function's shape, not about its effect row** (the row is
   erased before the comparison). Cost: two functions that differ only in what they may write
   become one `G`, so `inline` accepts a printing function and the graph it returns must record the
   effect; if it does not, the effect facts of that graph under-report, and the commit's ordering
   check is the guard that would be silently bypassed.
3. **The predicate stays as it is and the example is written without an effectful function**
   (print before the call, or wrap the call). Cost: this contradicts the design page's section 2,
   which is the product's statement of what a headed block can do; changing it is a decision about
   the language, not a fix.

No change is proposed here.