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
- 同一个三参写法还有**一个用例**：`test/cases/probe/editview_b/draft_handle_leaves.cml:18`（`inline(t, nodes(graph_of(subject))[0], answer)`），其计划 `test/plans/probe/editview_b.plan.toml` 也期待 `expect_exit = 0`。这个计划原本把三条 `case` 写成 `../../probe/editview_b/…`，而文件在 `test/cases/probe/editview_b/` 下（`test/probe/` 只剩 `refleak/`），于是运行器**根本没打开文件**；把三条路径改正之后（另一笔，只动这一个计划文件）再跑，三条**都真的打开了文件**，`draft_handle_leaves` **在同一个算子上红**，读数（我实跑，原文）：

  ```
  …/test/cases/probe/editview_b/draft_handle_leaves.cml:18:22: [Error]: No matching function found for argument types: <> (Draft<(a: int, b: int) => int pure>, Node, () => int pure). Check the nu...
      <graph:inline>: (at: Node, fn: G) => Node uses var at
   (name=SemanticDiag::NoMatchingFunction, code=0x0300000F)
  ```

  但这一行**同时错两处**：实参是三个，而 `at` 声明为 `Node`、这里给的是 `Draft<…>`。⇒ 它红在同一个算子上，可是"三参还是两参"这一问**在这一行里不能单独量**。

  同一计划另外两条路径改正之后：`escapes_accepted` 还是红，但原因是**另一件事**（`…/escapes_accepted.cml:24:61` 报 `'is_function' is declared in module 'types', but that name is not imported …`）；`design_view_min`（`kind = "negative"`，期待 exit 1）现在由**真行为**给出那个 1 —— `…/design_view_min.cml:6:57` 报 `WhenPredicateNotImported`（`code=0x030001BF`），不再是"打不开文件"给的那个 1。

  ⇒ 那条假绿是本类缺陷里最危险的一种：`[PASS]` 的 cause 是**"文件打不开给 exit 1"撞上"期待 exit 1"**——`expect_exit` 分不开"程序跑了返回 1"和"根本没跑"。这是量具的洞（另有归属），但它让"引用过期"这一类的**绿也会过期**，而且过期的绿比红更难看见：引用过期在负责人的计数里到此是第 7 例，这是**唯一一条以 `[PASS]` 出现的**。

- 所以可判的红有**两条**：`editview.sec2_log`（纯三参，可直接判）与 `draft_handle_leaves`（同算子，但一行同时错两处，只能判"这里也有问题"）。两者都指向同一个问题：这个算子的实参口径，设计页写的与引擎接受的不一致。
- 库里与测试里所有**跑绿**的 `inline` 调用都是两参（`test/cases/modules/graph_function/inline.cml` 的 `inline(sum, answer)`、`test/cases/modules/graph_function/commit_effect.cml` 的 `inline(at, announce)` 等）；三参只在设计页与从设计页抄下来的两个探针用例里出现。

## 五、一条比这页更大的洞：负向用例天生不可反驳

`design_view_min`（`kind = "negative"`、`expect_exit = 1`）今天通过，而它拿到的那个 1 来自 `is_function` 未导入（`WhenPredicateNotImported`，`code=0x030001BF`）——**不是设计要拒的那件事**。这不是一例，它是负向用例的通用形状：**只声明"必须失败"、不声明"因为哪一条失败"，任何编译错误都能让它绿**，包括"文件跟不上这棵树"（名字没导入、模块没声明、路径过期）。

量（在 `test/plans/` 上按 `[[tests]]` 块计，并把 `[defaults]` 里的 `kind` 与 `expect_stderr*` 继承算进去；`integration` 的 `2d82c98bf0` 树）：**485 个计划文件、1440 个负向用例，其中 335 个只写 `expect_exit = 1`，不写 `expect_diagnostic_name` / `expect_stderr_contains` / `expect_stderr_exact`**（`feat` 下 324、`gpu` 9、`perf` 1、`probe` 1）。这 335 例今天都满足"任一编译错误即通过"。

排查法（对每一例都成立，可复核）：

1. 单独跑该用例所在的计划，用 `-FetchFile pass/<计划>/<用例>/stderr.txt -FromThisRun` 把它取回来——**通过也要取**，运行器只在红的时候把 stderr 打到终端上；
2. 核 `stderr` 末尾的 `(name=…, code=0x……)` 是不是**用例 `desc` 说的那一条**。`WhenPredicateNotImported`（`0x030001BF`）这类"名字没导入/没定义"的码不算；用例没写 `expect_diagnostic_name` 时这条核对**没有对照物**，那就只能记"它失败了"，不能记"设计拒了它"。

⇒ **这条机制适用于全仓所有负向用例**，`design_view_min` 只是被它撞见的一个实例；它的修法在任务执行器与计划格式那一层（负向用例必须点名诊断码），不在这条问题页的裁定范围。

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

**Scope.** Two reds can be judged. One is `editview.sec2_log` in `test/plans/probe/editview.plan.toml`, a direct reading of the question. The other is `test/cases/probe/editview_b/draft_handle_leaves.cml:18` in `test/plans/probe/editview_b.plan.toml`: that plan used to write its three case paths as `../../probe/editview_b/…` while the files live under `test/cases/probe/editview_b/`, so nothing was compiled (`Error: Cannot open file …`); with the three paths corrected (a separate change, plan file only) the three tests really open their files, and `draft_handle_leaves` is red at the same operator -- `No matching function found for argument types: <> (Draft<(a: int, b: int) => int pure>, Node, () => int pure)`, candidate `(at: Node, fn: G) => Node uses var at`, `SemanticDiag::NoMatchingFunction`. That line is wrong twice at once (three arguments, and a `Draft<…>` where `at: Node` is declared), so the count question cannot be measured on it by itself; it says "something is wrong here", not which of the two readings is right.

In the same corrected plan, `escapes_accepted` stays red for another reason (`'is_function' is declared in module 'types', but that name is not imported …`), and `design_view_min`, a `kind = "negative"` test that expects exit 1, now gets that 1 from real behaviour (`WhenPredicateNotImported` at `design_view_min.cml:6:57`) rather than from a missing file. Before the fix it was green because "cannot open file" also exits 1: `expect_exit` cannot tell "the program ran and returned 1" from "it never ran". That is a hole in the measuring tool (told separately, and it is not fixed here), and it makes one class of stale reference expire *green* -- the hardest kind to see. Every `inline` call that is green in the library and the tests uses two arguments.

**A hole bigger than this page: a negative test cannot be refuted.** `design_view_min` passes today, and the 1 it passes on comes from `is_function` not being imported (`WhenPredicateNotImported`, `code=0x030001BF`) -- not from the thing the design is supposed to refuse. That is not one case but the general shape: **a test that only says "this must fail" and never says "because of which diagnostic" is satisfied by any compile error**, including "the file has fallen behind the tree" (a name not imported, a module not declared, a stale path). Measured over `test/plans/` by `[[tests]]` block, with `[defaults]`' `kind` and `expect_stderr*` inherited (tree of `2d82c98bf0`): **485 plan files, 1440 negative tests, and 335 of them write only `expect_exit = 1` with no `expect_diagnostic_name`, `expect_stderr_contains` or `expect_stderr_exact`** (324 under `feat`, 9 under `gpu`, 1 under `perf`, 1 in `probe`) -- any compile error passes all 335. To check one by hand: run its plan, fetch `pass/<plan>/<case>/stderr.txt` with `-FromThisRun` (fetch it even when it passed -- the runner only prints stderr on a failure), and read the `(name=…, code=0x……)` at the end: it must be the diagnostic the case's `desc` names, and a code such as `WhenPredicateNotImported` (`0x030001BF`, "that name is not imported") does not count. A case without `expect_diagnostic_name` has nothing to compare against, so it can only be recorded as "it failed", never as "the design refused it". **This applies to every negative test in the tree**; `design_view_min` is only the instance that was caught here, and the fix belongs to the runner and the plan format, not to this page.

## 答复（决策者，2026-11-29）

选 (A)：`inline` 收 `args…`。设计页四处都写了实参（docs/design/graph-editing/README.cn.md 第 2 节例子、算子表、15.3、16.1），设计文档的效力高于代码；第 14 节标明"尚未裁定、施工不按本节做"，不算数。引擎只收两参是缺口。

修法：实现 `inline(at, fn, args…)`，零参是它的特例；`inline_call(at)` 只保留成 `inline(at, callee(at), 实参…)` 的薄包装，展开机制只有一份。验收：`editview.sec2_log` 退出 0，现有两参调用全绿。

本页第五节指出的洞也一并定：负向用例必须点名诊断，运行器拒收不点名的 `negative` 条目；这件单开一格补齐现有条目。
