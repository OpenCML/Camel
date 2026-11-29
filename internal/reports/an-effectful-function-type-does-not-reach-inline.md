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

## What was read afterwards

The question the section above leaves open is whether the effect row survives the fold the
condition is compared through. It does.

**The type text, before and after folding.** The refusal prints the argument's type as it stands:

```
(y: float) => float uses var console
```

The only fold in the tag path is `foldedType` (`src/compile/src/gir/builder_tags.cpp:58-66`): it
drops whitespace and lowercases, nothing else. Applied to that text it answers
`(y:float)=>floatusesvarconsole` — **the row is still there**, so a function type that states an
effect is not folded into the plain function type, and the condition `is_function::<G>()` does not
see the two as one text.

**But the refusal is not "a function with effects is refused".** The control:

- `test/cases/modules/graph_function/inline.cml:24` declares `func announcing() => string sync`, a
  function whose body prints, and `:258` passes it to `inline(sum, announcing)`.
- `test/plans/feat/modules/graph_function`, on tip `5e0116fecd`: `[SUMMARY] total: 3, pass: 3,
  fail: 0`.

So `G` accepts a function that prints. What the second example has that this one does not is a
function type whose *text* states the effect (`uses var console`) — the type of a closure written in
the body, and the type the same design page writes by hand in the enclosing return type
(`((x: float) => float uses var console)!`). Where that row enters the literal's type is not traced
here.

**Consequence for the three candidates above.** Candidate 1 ("the fold keeps the row, therefore the
answer is no") is right about the fold and too broad about the answer: the row is kept, and an
effectful function still reaches `inline` when its type does not state the row. So the question is
narrower than the first section put it: it is whether a function *type* may state `uses var`, and
whether a value whose type does may be a `G`. The card's three candidates stand as written; none is
withdrawn.
## 更正：拒绝的原因不是效应行，是实参个数

继续追这一行进了哪里时，先核了被拒调用的**形状**，结论把上面两节的题目改了：`sec2_log.cml:6` 的
`inline(out, func (y: float) sync { … }, out)` 给了**三个**实参，而 `graph::inline` 只收**两个**：

- `src/stdlib/graph.cml:466`：`export func inline::<G>(at: Node, fn: G) => Node when is_function::<G>()`，
  且它的文档（`:456-465`）写明 “`fn` takes no arguments, and only a function value that captures no
  variable can be expanded” —— 函数值**不带实参**，实参由 `at` 的调用点给。
- 设计页自己的 API 表写的是另一个签名：`docs/design/graph-editing/README.cn.md:119`
  写作 `inline(at, fn, args...)`（“把函数值 `fn` 的体以 `args` 为实参拼进 `at` 所在的区域”），
  同一页 `:35` 的例 2 就是按这个三实参写法写的。
- 拒绝信息里列出的候选只有一条：`<graph:inline>: (at: Node, fn: G) => Node uses var at` ——
  两个形参，对着三个实参回答 `NoMatchingFunction`。`(y: float) => float uses var console`
  只是**第二个实参的类型打印出来长的样子**，不是被拒的原因。

所以：`uses var` 在折叠后确实保留（上一节），但这条用例的红与它无关；三种候选（“该不该接受带效应的
函数”）问的不是这里出错的那件事。真正的差异是**设计页的 `inline(at, fn, args...)` 与库里的
`inline(at, fn)`（fn 不带参）不一致**：一样叫 `inline`，两处对“实参怎么进体”的说法不同。
这是文档与库的签名不一致，不是类型系统对效应行的判断。三候选因此不撤回但不再是本题的候选。