# 算子边记录：61 → 5，最后 5 条的两刀与判词

2026-11-30。`edit` 的提交要判"编辑过的算子输入还站不站得住"，判的方式是读编译器写在这张图上的调用
记录（`GCOperBody::signature`），而不是在提交侧把重载再选一遍。记录由谁维护，是这件事的整个难点。
**结论先说：把记录刷新到"编译器产物"上的两刀都试过 —— 逐入口标记：5 条红不变；按执行栈守卫：4 旧 + 4
新 = 9 条。前者机制在、效果为零，后者把"改写遍里在已发布图上继续改"误算成编译器产物。两刀都已整笔
回退。**

## 读数起点

`feat/modules` 在只有"编译器在构筑调用时写记录"那一版上是 `fail: 61`；补上"编译器在重接输入时重写记录
（`DraftGraphBuilder::link/unlink/retarget`）+ 编译期冻结点刷新 + 内核冻结对'从零建起的图'刷新"之后是
`fail: 5`（`total: 1713, pass: 1703, fail: 5, skip: 4, known failures: 1`，tip `d2eab74ee4`）。

五条全名与一条原文：

```
grad_captured_var_written.default
grad_captured_var_written.macro
loop_residual_grad.runtime.nvm
loop_residual_grad.macro.nvm
export_collect_reverse_refused_by_name

graph 'grad(loss)' node 8 (11): is given ordinary arguments of type
  (((float, (float) => (float, float) pure), var int, var int)) and ':op/access' takes no such arguments
graph 'forward.fwd' node 39 (11): is given ordinary arguments of type ((float[], int, float))
  and ':op/access' takes no such arguments
graph 'build.fwd' node 17 (11): is given ordinary arguments of type ((f32[], ... , P[]))
  and ':op/access' takes no such arguments
```

它们都是**运行期宏展开出来的图**：展开时把 `:op/access` 的 tuple 成员类型改细了（`float` →
`(float, (float) => (float, float) pure)`），而记录还是展开前的样子。不是判定太严，是记录没跟上。

## 第一刀：给"编译器自造"的草稿逐入口标记

`GraphDraft` 加一位来由（`Origin { ProgramEdit, CompilerBuilt }`，**默认 `ProgramEdit`**），冻结时
`baseGraph() == nullptr || builtByCompiler()` 才刷新记录；标记设在 5 处：`GraphDraftGroup::reserve`（规则
实例化的组）、`draft_inline.cpp` 的两处 `GraphDraft::decode`、`stdlib/autodiff/pullback.cpp` 的四处
`GraphTransaction::open`；`draft_outline.cpp:256` **故意不标**（程序 `open` 也走它复图）。

读数：`total: 1713, pass: 1703, fail: 5` —— 五条**逐字相同**。⇒ 那三张图不经过这 5 处入口中的任何一处。

## 第二刀：按执行栈守卫（"pass 就是编译器"）

`CompilerScope`（`thread_local` 深度 + RAII），`GraphDraft` 的来由默认值改由栈决定，
`execute/pass.cpp#applyPassesDetailed` 里 `if (!executes) compilerScope.emplace();` —— 只给"把图交下去"
的遍，不给跑程序的调度遍（第一版给全部遍时，`std::run` 的整个程序执行都在栈里，程序编辑被当成编译器
产物，`graph_function.inline_edge_type_refused` 当场变红）。

读数：`total: 1713, pass: 1699, fail: 9`；`loop_residual_grad.macro.nvm` 转绿（5→4），但**新增 4 条**：

```
rules.extract_keeps_no_unreachable_pure_node
opt_saturate_rhs_from_an_enclosing_region
opt_saturate_loop_with_an_unread_state.nvm
opt_saturate_loop_with_an_unread_state.fvm
opt_saturate_program_importing_str
```

机制解释：改写遍在**已发布的图**上继续改，这一改动被栈守卫算成"编译器产物"，于是冻结点把记录刷新成
"改完后"的样子 —— 那之后的编辑就没有可比的记录了。这正好落在"默认值该落到哪一侧"的错侧。

## 判词（留给后来人）

**记录的刷新点应当由"图被交付那一刻"的 owner 决定，而不是由"当前有没有 pass 在栈上"决定。** 前者把
"谁产完了这张图"与"图什么时候交给下一手"对齐；后者只回答"谁在执行"，而一次 run 一条遍的粒度，与
"编译器什么时候产完一张图"不在同一层。

未做：在图被交付/编码的那一刻设 owner（`encodeDraftGraph` 的调用者交 `produced` 处）这一刀没有动；
逐入口标记里"还有哪些造草稿的入口没设"也没有穷举完。两件事都不要再拿"放宽 `checkOperator`"去替代。

## 这一笔的处置

两刀代码都已整笔回退，枝 `lane/inline-variadic` 停在 `d2eab74ee4`（"编译器写记录、提交侧只读记录"），
`feat/modules` 仍是 `1703/5`，`graph_function` 8/8。不留"机制在但不生效"的代码。