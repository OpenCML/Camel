# 一条诊断为什么不带位置：`RuntimeDiag::ExitTypeMismatch` 的 `():?:?`

**类型**：只读判断（**不改 `src/`、plan、golden、registry**）。对象是
`2026-11-29-promotion-91-reds.tsv` 的第 40 行，`stated_extents.stated_mean_axis_answered_by_the_engine.nvm`
（前页 `2026-11-29-position-drift-across-promotion-91.cn.md` §3 把它列为"险入真缺陷"的一条，
理由正是"位置是 `?:?`"）。

## 0 一句话

发它的是 `src/kernel/runtime/graph_edges.cpp:331-368`（`EdgeChecker::checkReturnValueType`），
它交给异常的位置参数是 **`graph_.nodeOrigin(graph_.returnNodeRef())`**（`:332` 取值、`:367` 传入），
这一处读到的是 **`0`**（`camel::source::kInvalidOriginId`；`graph.h:716-717` "0 when unknown"），
因为那个节点是**变换建出来的**（`split_of_jvp_of_through_library_backward` 是 split/jvp 造的图），
而重写建的节点不记源位置；上报处 `src/kernel/execute/pass.cpp:2121-2125` 见 `kInvalidOriginId`
就**不调** `atOrigin` ⇒ 诊断没有位置。判定：**记录红**（三处文档写明的例外），不是诊断机制的缺陷。

## 1 逐字读数

```
run          20261129_111716_46744_xlf1
plan         test/plans/feat/compile/stated_extents.plan.toml
[provenance] tip (dirty: 2 files) | binary built 2026-11-29T11:17:25+08:00 | tree /home/zjwei/camel-work/each-ports-tree | tier fast | jobs 8
[SUMMARY]    total: 23, pass: 20, fail: 1, known failures: 2
```

`[INFO]` 三行（逐字）：

```
[INFO] expected exit 0, got exit 1
[INFO] output does not contain 'value=2.5 engine dL/dw=[0.25, 0.25, 0.25, 0.25] library dL/dx=[0.25, 0.25, 0.25, 0.25]'
[stdout] (empty)
```

stderr 全文（966 字节；runner 的显示端截在 200 字，正文用
`-FetchFile fail/stated_extents/stated_mean_axis_answered_by_the_engine.nvm/stderr.txt -FromThisRun`
从该 run 自己的目录取回）：

```text
():?:?: [Error]: The value the graph 'split_of_jvp_of_through_library_backward' hands on has type 'float[...]', and the graph declares 'float'; the value is node 7. A return is a position with an expected type: what a function hands on is of the type the function declares, and nothing is converted on the way (design principles 5.1) -- an int is not read as a float, and a float[] is not read as a float. The graph is the function, so the declaration is the type to match: hand on a value of the declared type, or declare the type the value has. A return a rewrite rule replaced takes the type of the rule's right side, so a rule whose right side is of another type than its left is the place to look. The message names the value by its node and, when it has one, by its source name: a node a rewrite built carries no source position of its own, and that is why this report can stand without a line of its own. (name=RuntimeDiag::ExitTypeMismatch, code=0x040001AE)
```

## 2 谁发的、位置参数是哪个值

- **发**：`src/kernel/runtime/graph_edges.cpp:331` `checkReturnValueType()`（`EdgeChecker`，
  在 `validateRuntimeGraphEdges` 里、图冻结时跑），在 `:362-367` 组出异常：

  ```cpp
  exitTypeMismatch_.emplace(
      std::string(graph_.name()),
      std::move(where),
      actual->toString(),
      declared->toString(),
      graph_.nodeOrigin(returned));      // ← 最后一个实参就是位置
  ```

  其中 `const gc_node_ref_t returned = graph_.returnNodeRef();`（`:332`）—— 即"这张图交出的值所在的那个节点"，
  L40 里是 **`node 7`**；`graph_.name()` 是 `split_of_jvp_of_through_library_backward`。
- **位置的契约**：`src/kernel/include/camel/runtime/graph.h:716-717` ——
  "Source origin (`camel::source::origin_id_t`) of node `ref`, **0 when unknown**"；
  `graph.h:22-23` 同（每个节点一个 32-bit origin id，**没有就是 0**）；
  `src/kernel/include/camel/core/source/ids.h:16`：`kInvalidOriginId = 0`。
- **上报**：`src/kernel/execute/pass.cpp:2106-2136` `reportPassFailure`，`:2118-2130`：

  ```cpp
  if (const auto *mismatch = dynamic_cast<const camel::runtime::GraphExitTypeMismatch *>(&e)) {
      auto diag = ctx->rtmDiags()->of(RuntimeDiag::ExitTypeMismatch);
      if (mismatch->origin() != camel::source::kInvalidOriginId) {
          diag.atOrigin(mismatch->origin());      // ← 0 的时候不执行
      }
      diag.commit(mismatch->graphName(), mismatch->valueType(), mismatch->declaredType(), mismatch->whereInGraph());
  }
  ```

  ⇒ 读到 `0` 就跳过 `atOrigin`，诊断以"无位置"commit，runner 打 `():?:?:`（文件名空、行列 `?:?`）。
- **消息与目录**：模板 `src/kernel/core/error/diagnostics/messages/runtime.cpp:105-108`；
  目录行 `src/kernel/diagnostics/registry.tsv:497`（`runtime	ExitTypeMismatch	0x0001AE`）；
  示例 `src/kernel/diagnostics/examples.tsv:19`。

## 3 为什么是空的

`graph_.nodeOrigin(node 7)` 答 **0**，因为那个节点**不是解析器建的**：`split_of_jvp_of_through_library_backward`
是 `jvp`/split 那一步重写建出来的图，重写建的节点不记源位置。三处文档都写着这件事：

1. `src/kernel/diagnostics/registry.tsv:497` 的说明原文：*"… The message names the value by its node and,
   when it has one, by its source name: **a node a rewrite built carries no source position of its own,
   and that is why this report can stand without a line of its own.**"* —— 这句话在 L40 的 stderr 里
  是**逐字**打出来的最后一段。
2. `src/kernel/include/camel/runtime/graph_exit_type.h:22-26`：*"… both types, and the value's source
   origin when the node records one -- **a node a rewrite built records none, which is why this report
   can stand without a position**."*
3. `src/kernel/runtime/graph_edges.cpp:326-330`：冻结的图没有能把 origin id 解析成 file/line 的源上下文，
   所以报告改用"节点号 + 值的源名"指认（"enough to find it under `std::gir`"）。

## 4 判定

- **就"这条诊断缺位置"这件事：记录红（写明的例外），不是缺陷。**
  它不是漏传位置——传进去的就是 `0`，而"0 就不带位置"是三处文档写明的形状；消息本身还带了
  图名、节点号、值名与一句解释，够定位。
- **若 `r15` 要按字面执行（诊断必须带位置）**，那这就是"写在文档里的例外被 r15 判死"，
  修法**不在这个调用点**：`GraphExitTypeMismatch` 只带"值节点"的 origin（`graph_exit_type.h:33-40`），
  连"图自己的 origin / 调用的位置"都没有带出来；要让它有位置，得让异常多带一个候选位置
  （图或调用点），再让 `pass.cpp:2121` 在该候选有效时回退用它。**这是 `src/` 的改动，不在我这条边界内**，
  报给你派。
- **顺带一句（这条红真正的内容）**：L40 的红不是缺位置，是
  `split_of_jvp_of_through_library_backward` 这张图把 `float[...]` 交给声明 `float` 的签名（`node 7`）——
  变换建出的图 exit 类型不对。缺位置只是让这条红更难查。

## 5 这一件没改什么

`src/`、`test/`（含 plan 与 golden）、`registry` 一行未动；fetch 落在 `.gitignore` 覆盖的
`test/results/fetched/`（`test/.gitignore:1: results/`），树里只有本页。