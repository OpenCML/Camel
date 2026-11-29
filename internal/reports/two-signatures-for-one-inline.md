# The design page's `inline(at, fn, args...)` and the library's `inline(at, fn)` are two signatures

## The three texts, side by side

**The design page's API table** (`docs/design/graph-editing/README.cn.md`, section 2's table, the
`inline` row) writes the call with the function's arguments:

```
inline(at, fn, args...)
```

and says what they are for: the body of `fn` is spliced into the region `at` is in **with `args` as
its arguments**.

**The same page's example 2** (`docs/design/graph-editing/README.cn.md`, section 2) is written to
that signature — the case `test/cases/probe/editview/sec2_log.cml` carries it verbatim:

```camel
let w = inline(out, func (y: float) sync { println(`result = ${y}`); y }, out)
```

Three arguments: the node, the function, and the argument the function's parameter takes. The
function is declared `(y: float)`, so the third argument is what `y` would receive.

**The library** (`src/stdlib/graph.cml`, the `inline` declaration) writes two parameters:

```camel
export func inline::<G>(at: Node, fn: G) => Node when is_function::<G>()
```

and its own doc comment, directly above that declaration, says the function value takes none:
"`fn` takes no arguments, and only a function value that captures no variable can be expanded."

## What that costs today

The design page's own example does not compile. `test/plans/probe/editview.plan.toml`, entry
`editview.sec2_log`, is the one red of that plan's twenty:

```
expected exit 0, got exit 1
No matching function found for argument types: <> (Node?, (y: float) => float uses var console, Node?) …
    <graph:inline>: (at: Node, fn: G) => Node uses var at
 (name=SemanticDiag::NoMatchingFunction, code=0x0300000F)
```

The candidate list holds exactly one `graph:inline`, with two parameters, against a call with three
arguments. The `uses var console` in the message is how the second argument's type printed; it is
not what was refused (the page `an-effectful-function-type-does-not-reach-inline.md` reads that
question and corrects itself).

## The question

Which side is ahead of which: is the design page's `args...` the shape `inline` is meant to have
(the library has not caught up), or is the two-parameter library right and the page's table and
example are the ones to bring down?

The two sides' versions are the author's to say. Nothing is proposed here.

## What each answer costs

**If the library grows `args...`**, three things have to be defined that the two-parameter form does
not have:

- how an argument enters the body: as a parameter of the spliced function's own parameters, or as a
  node the body reads?
- where in the body they land, and — since a body may hold several accesses and the splice has to
  keep its place in the chain and on the order edges — in what order they are evaluated;
- how a captured variable binds when the body also takes arguments: the two-parameter form refuses a
  function value that captures, and a form that takes arguments has to say whether the same refusal
  still holds.

**If the design page comes down to the library**, the example and the API table move together: the
example's third argument has to become a `let` in the block or a node the body reads, and the table
row has to say "`fn` takes no arguments" the way the declaration's comment does. Two pages of the
design change, and the example stops being the verbatim text the probe case carries.

No change is proposed here.
## Why the probe reads this as a probe-side debt, and why that is the wrong reading

The case has been red for a while, and the plan carried a `known_fail` mark for it whose text said
the same thing this page says: the design declares `inline(at, fn, args...)`
(`docs/design/graph-editing/README.cn.md:119`) and the module declares two parameters
(`src/stdlib/graph.cml#inline`), so the example that passes three arguments is refused. That mark was
removed by `202db467e8` with the message "the case is green now" — and nothing about the case or the
declaration had changed to make it green: the declaration is `export func inline::<G>(at: Node,
fn: G) => Node when is_function::<G>()` on that commit (`src/stdlib/graph.cml`, the same two
parameters) and today, and the case is byte-for-byte the same as it was then (`git diff` between
`202db467e8` and today's branch on the case is empty).

So the red is neither "the probe did not follow an API that changed" nor "the signature changed on
the product side". It is the mark that was removed without a reading: a known red turned into an
unknown one. The two sides of the question are unchanged, and they are the two this page has already
compared.

A reading of it, taken today on the branch this page was written on: `test/plans/probe/editview.plan.toml`
runs 20 entries and answers `19 pass, 1 fail`, the failure being `editview.sec2_log` with
`No matching function found for argument types: <> (Node?, (y: float) => float uses var console, Node?)`
and the single candidate `<graph:inline>: (at: Node, fn: G) => Node uses var at`.