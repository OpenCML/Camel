# `inline` 是三个参数还是两个？—— 用例逐字照抄设计页的三参写法，引擎只有两参

`test/cases/probe/editview/sec2_log.cml:6` 的三参调用写自设计页第 2 节的例子（用例第 1 行注释自己这么写），而引擎里 `inline` 只声明了两个参数。于是这条探针在语义检查处红，`check` 退出 1，计划 `test/plans/probe/editview.plan.toml` 的 `editview.sec2_log` 期待 `expect_exit = 0`。**要裁的是：设计页那一行是意图（引擎是缺口），还是设计页该改成两参（用例照抄了错的页）。**

## 一、两处读数原文

用例 `test/cases/probe/editview/sec2_log.cml`（`:3`–`:9`）：

```camel
export func log_result(f: (x: float) => float) => ((x: float) => float uses var console)! {
    return edit d = f {             // 结果类型取自函数的返回类型
        let out = exit(d)
        let w = inline(out, func (y: float) sync { println(`result = ${y}`); y }, out)
        replace(out, w)
    }
}
```

设计页 `docs/design/graph-editing/README.cn.md` 的四处三参写法：

- `:35`，第 2 节例 2 —— 与上面用例那一行**逐字相同**；
- `:119`，算子表 —— `| \`inline(at, fn, args...)\` | 把函数值 \`fn\` 的体以 \`args\` 为实参拼进 \`at\` 所在的区域，交出结果节点 | **新增**。新节点只能由已类型检查的 Camel 代码产生，不提供"按算子名直接造节点" |`
- `:320`，15.3 编辑操作表 —— `| \`inline(at, g, args…)\` | 把函数值 \`g\` 以 \`args\` 为实参展开进 \`at\` 的区域；\`at\` 是链上的语句时接过它的位置，是纯节点时只选区域 |`
- `:369`，15.4 规则例子 —— `rule unfold(g: (int) => int, x: int) { { let c = g(x); c } => edit { inline(c, g, x) } }`

同一个设计页在 `:258`（14.1，明写"讨论到一半、尚未裁定"）用的是**两参**：`replace(root, inline(root, () => 0))`。

引擎 `src/stdlib/graph.cml`：

- `src/stdlib/graph.cml#inline`（`:466`）—— `export func inline::<G>(at: Node, fn: G) => Node when is_function::<G>()`。文档（`:456`–`:462`）写明 `fn` **不收参数**、且只收**不捕获变量**的函数值；例子是 `inline(n, func () { 0 })`（`:465`）。
- `src/stdlib/graph.cml#inline_call`（`:480`）—— `export func inline_call(at: Node) => Node`：把一次**调用节点**原地展开，调用点的实参成为体的形参。参数化的那一半由它承担。

编译读数（`lane-witness` 的实跑原文，逐字）：

```
NoMatchingFunction found for argument types: <> (Node?, (y: float) => float uses var console, Node?)
```

这条消息在引擎里的模板是 `No matching function found for argument types: {0}.`（`src/kernel/diagnostics/registry.tsv` 的 `NoMatchingFunction` 行；`src/kernel/core/error/diagnostics/messages/semantic.cpp`），诊断名 `NoMatchingFunction`。`{0}` 由 `src/compile/src/gir/builder_call.cpp` 里 `argTypesStr` 的 `"<{}> ({})"` 填成「尖括号里写的类型实参 + 归一化后的实参类型表」——三参调用没写类型实参，于是正好是 `<> (Node?, (y: float) => float uses var console, Node?)`。

它**不是"曾经绿过"的假绿**：这个文件在树里只有两笔历史（`f6c7bea6a4` 引入、`c2a688381a` 照抄设计页），`test/plans/probe/editview.plan.toml` 的 `editview.sec2_log` 从未带 `known_fail`；前端 AST 记录是 `ok`（`test/plans/feat/parse/golden/ast_hashes.txt`）⇒ **它解析得过，红在语义检查那一步**。

## 二、两种可能

**(A) 设计页是意图，引擎是缺口。** `inline` 应有第三个参数 `args…`，把实参接成展开后体的形参；那么这条红是缺陷，用例与设计页都不该动。支持它的读数：2026-11-18 那条对 `inline` 的裁定（`e55cd6157`，`internal/reviews/2026-11-18-the-at-of-inline-says-a-region-not-a-place.cn.md`）在写实现要求时，把「`args` 的读边从调用点接过来」当成既有事实，并且用 `replace(call, inline(call, …))` 作为"原处展开"的形状；它点名的第 2 节 `log_result` 例子也是三参。

**(B) 引擎是对的，设计页是旧的。** `inline(at, fn)` 只展开零参、不捕获的函数值，带实参的展开写 `inline_call(at)`（调用点自己带实参，这是今天的实现与全部绿用例的写法）。那么设计页四处（`:35`、`:119`、`:320`、`:369`）与探针用例都该改写，这条红是"用例照抄了错的页"，而不是缺陷。

两种读法各自要改的东西**正好相反**：一种是补引擎、不碰页与用例；一种是改页与用例、不碰引擎。所以没法"顺手"选一个 —— 选错会把一条真缺陷记录成"页写错了"。

## 三、默认（在作者回答前）

**按 (A) 处理：设计页当意图、引擎当缺口。** 即**不改用例、不改设计页、不改 `src/stdlib/graph.cml`**；这条红如实留着，等裁决。理由：`inline` 的 `at` 语义在 2026-11-18 已经被裁过一轮，那条裁定里 `args` 是作为约定被使用的（不是暂定），而引擎文档把 `fn` 限定成"不收参数、不捕获"，是同一件事的**收窄**；收窄要么是缺口，要么该由作者写进页里当作新口径。在作者说哪一边之前，把"页说三参"当意图记录，比把红线抹平安全。

**需要作者裁的只有一句：`inline` 收不收 `args…`？**

## 四、影响面

- 计划 `test/plans/probe/editview.plan.toml` 上这是**一条红**（`editview.sec2_log`），不是一族；同一计划的另外两个第 2 节例子（`sec2_fold`、`sec2_count`）与这一行无关。
- 同一个三参写法还有**一个用例**：`test/cases/probe/editview_b/draft_handle_leaves.cml:18`（`inline(t, nodes(graph_of(subject))[0], answer)`），其计划 `test/plans/probe/editview_b.plan.toml` 也期待 `expect_exit = 0`。**它确实红了，但红的原因不是三参**：那个计划的 `case` 写的是 `../../probe/editview_b/…`，而这三个文件在 `test/cases/probe/editview_b/` 下（`test/probe/` 只剩 `refleak/`），于是运行器**根本没有打开文件**，`inline` 那一行没进语义检查：

  ```
  [FAIL] probe.editview_b.draft_handle_leaves
      [INFO] expected exit 0, got exit 1
      [stderr] Error: Cannot open file …/test/probe/editview_b/draft_handle_leaves.cml
  [FAIL] probe.editview_b.escapes_accepted      （同一原因）
  [PASS] probe.editview_b.design_view_min       ← 它期待 exit 1，"打不开文件"也给 1
  [SUMMARY] total: 3, pass: 1, fail: 2
  ```

  ⇒ 这个计划是**两条因旧路径而红的用例 + 一条因同一原因而假绿的用例**，是另一件事（计划自己的 `case` 引用过期）；**三参问题在那里仍然没有被量到**。所以本页的影响面仍是**一条可判的红**（`editview.sec2_log`），那两条红另记。
- 库里与测试里所有**跑绿**的 `inline` 调用都是两参（`test/cases/modules/graph_function/inline.cml` 的 `inline(sum, answer)`、`test/cases/modules/graph_function/commit_effect.cml` 的 `inline(at, announce)` 等）；三参只在设计页与从设计页抄下来的两个探针用例里出现。

## English

`test/cases/probe/editview/sec2_log.cml:6` calls `inline` with three arguments, copied verbatim (its own first line says so) from the design page's section 2 example, while the engine declares `inline` with two. The probe therefore stops at the semantic check, `check` exits 1, and `editview.sec2_log` in `test/plans/probe/editview.plan.toml` expects `expect_exit = 0`.

**The question: is the design page's `args…` the intent, with the engine as the gap -- or is the page out of date and the two-argument form the real one?**

**Readings.** The design page writes the three-argument form in four places -- the example line at `:35` (identical to the case), the operator table at `:119`, the 15.3 editing table at `:320`, and the 15.4 rule example at `:369` -- while its own 14.1 section (explicitly "half-discussed, not decided") writes `inline(root, () => 0)` with two. The engine's `src/stdlib/graph.cml#inline` takes `(at: Node, fn: G)`, documents that `fn` takes no arguments and captures nothing, and the argument-carrying form is `src/stdlib/graph.cml#inline_call`, which expands a call node and takes the call's own arguments as the body's parameters. Compiling the case gives, verbatim from the lane's run:

```
NoMatchingFunction found for argument types: <> (Node?, (y: float) => float uses var console, Node?)
```

whose message template is `No matching function found for argument types: {0}.` (`NoMatchingFunction` in `src/kernel/diagnostics/registry.tsv`), `{0}` filled by `argTypesStr` (`"<{}> ({})"` in `src/compile/src/gir/builder_call.cpp`). The file has exactly two commits in the tree (`f6c7bea6a4` added it, `c2a688381a` copied the page's examples), it was never a `known_fail`, and its front-end AST record is `ok` -- it parses, and the red is in the semantic check.

**Two possibilities.** (A) The page is the intent and the engine is the gap: `inline` should take `args…` and splice them as the body's parameters -- the 2026-11-18 ruling on `inline`'s `at` (`e55cd6157`) already uses `args` as a settled fact and names this very section 2 example, so this red is a defect. (B) The engine is right and the page is stale: `inline` expands only a no-argument, non-capturing function value, `inline_call` covers the argument case, and the page's four spots plus the two probe cases should be rewritten -- then this red is a case copied from a wrong page. The two readings change opposite things, so neither can be chosen "while passing".

**Default until the author answers: (A).** Treat the page as the intent and the engine as the gap: do not change the case, the page or `src/stdlib/graph.cml`; leave the red visible and wait. The single question to answer is whether `inline` takes `args…`.

**Scope.** One red that can be judged in `test/plans/probe/editview.plan.toml` (`editview.sec2_log`), not a family. The same three-argument spelling also appears in one more probe, `test/cases/probe/editview_b/draft_handle_leaves.cml:18`, whose plan also expects `expect_exit = 0` -- and that one is red too, but for a different reason: the plan writes `case = "../../probe/editview_b/…"` while the three files live under `test/cases/probe/editview_b/` (`test/probe/` holds only `refleak/`), so the runner never opens the file (`Error: Cannot open file …/test/probe/editview_b/draft_handle_leaves.cml`) and the `inline` line never reaches the semantic check. That plan's run reads `[SUMMARY] total: 3, pass: 1, fail: 2`: two reds from the stale path, and `design_view_min` green only because "cannot open file" exits 1, which is what it expects. That is another defect (a plan's own case paths), recorded separately; the question on this page stays one judgeable red. Every `inline` call that is green in the library and the tests uses two arguments.