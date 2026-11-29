# 2026-11-30 `task-374` 改法单：`Draft<F>` 重落、`commit_of` 删除、降级按 URI 引用

这张单子只为一件：**`task-539`（`exit` 那一笔）一落，`task-374` 能照着直接开工，不必再从零读一遍**。
本页不写实现、不动代码；所有行号都按 `origin/integration = d70eff9f4d97edd6aac4c8174a3ff9727c43e8b5`
当场 `git show` 核过（不是凭记忆），各节标了核对的 sha。

## 一、现状

### 1. `src/stdlib/graph.cml` 的四个签名（`d70eff9f4d`）

```
:50   export type Draft<F>
:132  export func exit(d: Graph) => Node?
:429  export func open::<F>(f: F) => Draft<F> when is_function::<F>()
:437  export func replace(old: Node, new: Node) => void
:476  export func inline::<G>(at: Node, fn: G) => Node when is_function::<G>()
:550  export func commit::<F>(d: Draft<F>) => F! when is_function::<F>()
:559  export func commit_of::<F>(d: Draft<F>, f: F) => F! when is_function::<F>() {
:566  export func abort(d: Graph) => void
```

### 2. 它们今天各自的语义（原注释，`:540-566`）

- `commit`（`:544-549`）"Checks the edits and makes the changed function: **the same type as the one that was
  opened**, with the values it captured, sharing every graph nothing changed. The draft is over."
  —— 失败是故障值 `GraphConflict` / `GraphInvalid` / `TxnUsed`。
- `commit_of`（`:552-559`）"The commit an **edit block's lowering** calls: the same commit, with **the function the
  draft was opened from as a witness**. The draft already says what it gives (`Draft<F>`), and **the witness is
  what the block's expected type cannot reach into the closure's body for**; design `README.cn.md` 2 gives the
  fallback as `f`'s type, and 5 has the draft remember the function it opened. **Internal: written by the
  compiler, never named by a program.**"
- `open`（`:427-429`）打开草稿；`exit`（`:126-132`）读交出值的那个节点；`replace`（`:435-437`）换出口的值；
  `inline`（`:476`）在 `at` 处接一个值；`abort`（`:566`）丢弃草稿。

### 3. 设计页要求的样子（`docs/design/graph-editing/README.cn.md`，同 sha）

- **目标（仍然有效）**
  - `:92` 块是"类型与静态检查层面的构造，执行时没有特殊对待"：`edit d = f { B }` 编成同一次闭包调用外面套
    故障隔离，闭包体内"依次是 …"，块的工作在块边界完成。
  - `:208`（**在途**，原文）"`commit` 与 `commit_of` 的形参正在变 —— `lane/editview-commit`（`ce14a0e31a`）
    的 8 笔把 `commit` 的形参改成 `Draft<F>`，并把 `src/stdlib/graph.cml#commit_of` 同步过去；**尚未合入**。"
    ⇒ 设计的目标是**`commit(d: Draft<F>) => F!` 自己推出 `F`**，`commit_of` 只是过渡物。
- **已过时（落地时要一起改）**
  - `:202` 的 `commit` 行写着"编译器降级**不**发它（块写的是内部的 `#commit_of` …）"—— 这笔之后反过来。
  - `:209` 写"'查询与编辑算子的签名不变'这句断言**不成立**，应改为'签名随之改变'"—— 这条在 `Draft<F>` 落地后
    应当被"已经是 `Draft<F>`"取代。

## 二、要改的三处（只写签名文本与位置，不写实现）

### 第 1 处 —— 块降级的发射点：`src/compile/src/gct/builder_expr.cpp:282-284`

现状（`git show d70eff9f4d:src/compile/src/gct/builder_expr.cpp`）：

```cpp
        node_ptr_t commit = tree_->makeLink(3);
        *commit << tree_->makeDRef("graph::commit_of") << tree_->makeDRef(headRoot)
                << tree_->makeDRef(overName);
```

改动后（三子 → 两子，证人 `overName` 只留给 `open`）：

```cpp
        node_ptr_t commit = tree_->makeLink(2);
        *commit << <commit 的算子引用> << tree_->makeDRef(headRoot);
```

必须同笔改的相邻三行：`:270-273` 的注释（"the commit is `commit_of(d, f)`"整段要改成 `commit(d)` 的读法）、
`:274-275`（`overName` 的绑定**保留**：块头只求值一次，`open` 还要用它）、`:279-281`（`openCall` 仍在，
但引用方式见下）。

**同笔还要按 `task-374` 的 ② 改引用方式**（`d70eff9f4d` 上实测仍有 3 处限定名）：

```
src/compile/src/gct/builder_expr.cpp:280  *openCall << tree_->makeDRef("graph::open") << …
src/compile/src/gct/builder_expr.cpp:283  *commit << tree_->makeDRef("graph::commit_of") << …
src/compile/src/gct/builder_expr.cpp:346  *rootHandle << tree_->makeDRef("graph::graph_of") << headValue;
```

判据是 `git grep -n '"graph::\(open\|commit\|graph_of\|commit_of\)"' src/compile` 在降级路径里 **0**（`:346`
那一处在 `hasRootParam`（`:309` `!isEdit && …`）分支里、**只在 view 发射**，卡面写明"不许动"，所以目标是
`open`/`commit` 两处改成按算子身份（URI）造，`graph_of` 留名）。

### 第 2 处 —— `src/stdlib/graph.cml:552-563`：删掉 `commit_of`

```diff
-/// The commit an edit block's lowering calls: the same commit, with the function the draft was
-/// opened from as a witness. … (552-558 整段文档与 @example)
-export func commit_of::<F>(d: Draft<F>, f: F) => F! when is_function::<F>() {
-    let _ = f
-    return commit::<F>(d)
-}
```

`commit`（`:550`）的签名**不动**（它已经是 `Draft<F>` → `F!`）；只把 `:544-549` 的文档补一句它现在也是
块降级的那一处调用。删除后 `git grep -n commit_of -- src` 应为 0（今天是：发射处 1 处 `:283`，另有 3 处
**注释**在 `src/compile/src/gir/builder.h:3076`、`builder_resources.cpp:660`、`:747` —— 那些描述的是"草稿与
`commit_of(d, f)` 这两个名字是一个资源"，删除后要改成 `commit(d)` 的读法，不改语义）。

### 第 3 处 —— 因签名变化必须跟着改的调用点

- **降级**：只有上面那一处（今天的 `grep` 全仓只有 `src/compile/src/gct/builder_expr.cpp:283` 发它）。
- **用例侧**：`probe/editview.plan.toml` 里那条 `editview.commit_of_user_visible`（`task-374` 交回的读数：
  "用户直写被拒，成立"）必须**保留为反例** —— 删掉 `export` 之后它从"名字在、但内部"变成"名字不在"，
  期望按新诊断重录，**不许删掉这条**。
- **Camel 面**：`src/stdlib/opt.cml` 的 `merge_hits` / `erased` / `committed` 与 `examples/case-study/edits.cml`
  用的是 `open … commit`（`commit` 签名不变），**不需要改**；这条在 `task-374` 的 ③ 里也只说"降级改调
  `commit(草稿)`"。

## 三、判据清单（改完必须绿 / 不许拿来当判据）

**必须绿（逐名，`d70eff9f4d` 上的清单）**

- `test/plans/probe/editview.plan.toml`（21 条）里这些是这笔的直接对象：
  `editview.edit_value_is_the_function`、`editview.edit_value_is_not_the_body`、
  `editview.edit_value_is_not_the_body_twin`、`editview.body_fault_keeps_function`、`editview.body_return`、
  `editview.head_evaluated_once`、`editview.sec2_fold`、`editview.sec2_count`、`editview.sec12_step`、
  `editview.sec12_escape`、`editview.root_observable_as_graph`、`editview.root_observable_as_function`、
  `editview.root_handle_in_gir`、`editview.view_value_is_the_body`、`editview.view_semantic`、
  `editview.syntax_only`、`editview.syntax_only_semantic`。外加新反例 `editview.commit_of_user_visible`
  （必须**仍然被拒**）。
- `test/plans/feat/compile/edit_view.plan.toml`：`compile.edit_view.edit_value_is_the_function`、
  `compile.edit_view.edit_value_is_the_function_twin`、`compile.edit_view.view_is_its_own_statements`、
  `compile.edit_view.view_head_name_is_a_graph`。
- 相邻块计划：`decorators.plan.toml` 的 `blocks` / `blocks.trees` / `block_mismatch`、
  `return_after.plan.toml` 的 `return_after.nested_blocks`、`graph_read.plan.toml` 的
  `graph_read.draft_agrees_with_frozen`、`stream.plan.toml` 的 `stream.generator_yield_in_block`、
  `namespace_rules.plan.toml` 的 `ns.p29_using_block`。
- **嵌套四条**（`task-374` ④）：存档标签 `archive/lane-blocks-nesting-2638cbac59`（=`2638cbac59`）上的
  `test/cases/probe/editview_b/{edit_wraps_edit,edit_wraps_view,inner_reads_outer_handle,inner_hands_node_to_outer}.cml`
  + 旧计划 `test/plans/probe/blocks_nesting.plan.toml`：取出后**按 `Draft<F>` 的新模型重录期望**再收进
  `test/plans/feat/`，逐条有原文读数。

**已知红，不许当判据**

- `editview.sec2_log` —— 被 ①（块的值类型不带效果位）挡着，见
  `internal/reports/2026-11-30-block-effect-not-in-the-block-type.cn.md`。这笔之后它**仍然是红**，
  它不是本卡的验收项；把它算进来会让这张卡永远不能收。
- `transpose_loop_escape.two_values_of_two_kinds` / `…int_is_a_zero_tangent_space` 与本卡无关（转换交付那一族），
  不列。

## 四、风险与顺序

**顺序（一处一笔，回退点清楚）**

1. **次序修复**（`task-374` ③.1）：原生类型注册与算子登记表的初始化先后 —— 这是 `Draft<F>` 上次撤回的根因。
   单独一笔，交"改前次序 / 改后次序"两条读数 + `Draft<F>` 能声明的证据。回退点：这一笔。
2. **`Draft<F>` 重落 + 降级发 `commit(d)` + URI 化**（本页二·1 与二·3 的降级那半）—— **必须一笔**：
   只改 `graph.cml` 不导出会立刻炸，`task-374` 已有读数
   `Reference 'graph::commit_of' is declared as imported but is not exported`（六条 `edit_*` 同因失败）。
3. **删 `commit_of`**（二·2）+ 三处注释同步。第 2、3 步也可以合成一笔（都在 `graph.cml` 与降级），
   但**不能拆成"先删签名后改调用"**。
4. **嵌套四条入 `feat`**（三·最后一条），单独一笔：它是新期望，混进实现笔会让"红了是不是实现错"看不清。

**风险**

- 值类型与声明的效果位（① 那条）**不会**因这笔而修好：`sec2_log` 继续红，评审时必须先看那张页再判本卡。
- URI 化会动到"草稿与提交这两个名字是不是一个资源"的判定（`gir/builder_resources.cpp:148-152`、`:660`、`:747`
  的注释），资源的先后关系不能因此漂移 —— 落完必须跑 `probe/editview` 的 `sec12_step` / `sec12_escape`
  与 `graph_read.draft_agrees_with_frozen`，它们正是这层顺序的钉子。
- 回退单位是上面 4 笔各自：每笔都能单独 `git revert`，因为第 2 笔之后代码里已经不存在 `commit_of` 这个名字，
  回退第 3 笔也只是把名字加回来，不影响第 2 笔的 `Draft<F>`。

**边界（本页遵守）**：只写页；未改 `src/`、未改计划、未碰 `graph.cml`；行号全部按 `d70eff9f4d` 当场核过。