# two-spellings（B7 ④）依赖清单：`unordered_foreach`、`unordered_reduce`、`:mark/*_arr`

本文只做清单，不删任何东西。删除须有 `D-1201-087` 的授权；本页按判据④要求列出"谁依赖、改写成什么"，以及每步该跑哪些 plan 拿"改写前后读数"。

读数口径：枝条源码 + 宿主构建（`camel-remote.ps1`），不认本地旧安装。

## A 组：`unordered_foreach` / `unordered_reduce`（`para` 模块的两个函数）

产品侧三处：

| 位置 | 依赖什么 | 改写成什么 |
|---|---|---|
| `src/stdlib/para.cml:26/28/36/44` | `unordered_foreach` 两个重载（`T[]` 与 `Range`）与 `unordered_reduce`（`T[]`）的声明与体；`para` 模块另外还导出 `rendezvous` | 整段删；`rendezvous` 与模块头注释保留，注释里"两者都是 Camel 写的"那段随函数一起删 |
| `src/kernel/include/camel/core/index_semantics.h:383` | `Unordered` 枚举值注释以 `unordered_reduce` 作例 | 换举例（`each`/`map` 的树形重结合），语义说明不动 |
| `src/stdlib/std/cml/cml.cpp:4898` | 注释："`:mark/...` 是 `unordered_reduce` 的实现处、`para` 是它被写的地方" | 随删除改指 A 组已删、B 组另议 |

用例侧：

| 用例 | 依赖什么 | 处置 |
|---|---|---|
| `test/cases/compile/native/para_declaration_import.cml` | `import { unordered_foreach, unordered_reduce } from para`，钉导入与调用 | **整条作废**（函数没了，无对象）；`test/plans/feat/compile/native_declarations.plan.toml` 对应条目同删 |
| `test/cases/compile/native/para_unordered_arity.cml` | 钉 `unordered_foreach` 只有一个普通参数 | 整条作废 |
| `test/cases/compile/native/para_unordered_pure_result.cml` | 钉"体的结果被丢弃"这条声明规则 | 整条作废；同一规则若仍要钉，改用 `each` 的对应诊断（`err_each_body_gives_no_value` 已有） |
| `test/cases/compile/native/para_unordered_reduce_callback_arity.cml` | 钉回调元数 | 整条作废 |
| `test/cases/compile/native/para_unordered_type.cml` | 钉参数须是数组 | 整条作废 |
| `test/cases/para/core/unordered_foreach_smoke.cml`（`para/core.plan.toml` 3 条） | 解析 + 各调度器执行 | 改写成 `each for x in xs do { … }`，保留"三后端同答"的断言 |
| `test/cases/para/core/unordered_foreach_timing.cml`（1 条 + `benchmarks/pipeline/exclusions.json:78` 的排除行） | 扇出计时 | 改写为 `each` 的计时；排除行随之删或改指向新文件名 |
| `test/cases/para/core/unordered_reduce_sum.cml`（3 条） | 树形 reduce 求和 | 改写成 `reduce`（有序）；若要保留"树形重结合"的读数，改写后须另说明 |
| `test/cases/para/core/map_chunks.cml`（4 条） | 其中两处调用 `unordered_foreach` | 只把那两处换成 `each`，`map`/`filter` 部分不动 |
| `test/cases/consistency/attempt/lowest_index.cml:48` | `(0 .. 64)->unordered_foreach<show>` 用来造"最低下标错误" | 改写成 `each for i in 0 .. 64 do { show(i) }`：带效应的轮一律跑完、丢结果（正是本事项判据里那条） |
| `docs/reference/camel-for-ai-stdlib-signatures.md`、`docs/stdlib-reference.md` | 生成的签名/参考页 | 宿主重生成，不手改 |
| `docs/design/repetition/README.cn.md`、`docs/design/parallel-scheduling/README.cn.md`、`docs/design/graph-model/README.cn.md`、`docs/stdlib-reference.md` 等 | 正文提到这两者 | 随删除改文字；`parallel-scheduling` 里 `map_heavy` 3.37× 那条注脚（`:mark/map_arr` 扇出）属 B 组 |

## B 组：`:mark/*_arr`（`map_arr` / `reduce_arr` / `filter_arr` / `foreach_arr`）

这一组**不能跟 A 组同一笔删**：它不是"两个库函数"，而是标记算子族，被断言与诊断原文钉住。

实现/识别点：

| 位置 | 角色 |
|---|---|
| `src/kernel/core/context/frame.h:212` | `evalMarkedOperator_map_arr` 族：算子自己填帧 |
| `src/stdlib/std/macro/eval.cpp:1157` | 宏求值里认这一族（"A marked operator… its family"） |
| `src/stdlib/std/builtin/executors/builtin_semantics.cpp` | 算子表的 `callsGraphs` 行（`:mark/isolate` 同表；`*_arr` 行随删） |
| `src/stdlib/transforms/split_internal.h:158` | 按 URI 认出 `:mark/reduce_arr` 做特定处理 |
| `src/stdlib/transforms/jvp.cpp:3868` | 注释引 `:mark/reduce_arr` 作"按名拒绝"的例子 |

硬依赖（删了会红或失去意义的用例与断言）：

| 位置 | 依赖什么 | 处置 |
|---|---|---|
| `test/plans/feat/modules/array_reduction_kernels.plan.toml:66` | `assert(calls[':mark/reduce_arr'] === 50)` | 断言要换计数来源（若 reduce 内核不再以该 URI 出现），否则整条作废——**会丢掉"reduce 内核跑了几次"的读数**，需先定替代口径 |
| 同文件 `:138` | `assert(calls[':mark/reduce_arr'] === 1)` | 同上 |
| `test/cases/opt/progen/judgement/macro_builtin_refused.cml` | 钉"宏执行里 `:mark/reduce_arr` 不可用"的诊断原文 | 删算子后该诊断消失：整条作废，或换成另一不可用算子的同形例（需授权） |
| `test/cases/opt/effects/inline_reduce_in_folded_arm.cml` + `test/plans/feat/opt/effects_kept.plan.toml:309` | 期望里有 `effect node 36 (':mark/reduce_arr')` | 随算子改名/删除重生成期望 |
| `test/cases/modules/autodiff/library_reduce_loop.cml:6` | 用例注释引引擎拒绝原文 `no derivative rule for operator ':mark/reduce_arr'` | 改注释；若引擎拒绝对象随删，行为断言重测 |
| `test/cases/modules/stdlib/array_reduction_complex_reduce.cml:9` | 注释与行为依赖 `c64` 累加的 `:mark/reduce_arr` | 行为断言随新形状重测 |
| `test/cases/compile/range_shared_names/range_versions.cml:2` | 注释提到 `:mark/map_arr` | 只改注释 |
| `test/plans/feat/parse/golden/ast_hashes.txt` | 上述用例的 AST 哈希行 | 删/改用例后重生成 |

## 建议的两步与读数

- **④a（A 组）**：面小、无产品断言依赖，先做。改完跑：`test/plans/feat/compile/native_declarations.plan.toml`、`test/plans/feat/para/core.plan.toml`、`test/plans/feat/consistency/attempt.plan.toml`、`test/plans/feat/parse`（AST 哈希重生成），并按判据④逐条给"改写前后"读数。
- **④b（B 组）**：等 `array_reduction_kernels` 的计数口径定下来再做；涉及 autodiff/宏两条诊断原文，属跨项协调，不建议与 ④a 合并成一笔。

## 前提

判据④原文还挂着"待 ①-③ 落地且 `each` 覆盖其用法之后"。当前 `each` 已覆盖：数组、`Range`、字符串、map（`each.over_string`/`each.over_map`/`each.range_rounds_are_walked` 均绿），因此"覆盖其用法"这一条已满足；①-③ 的冻结状态由决策者裁定，删除仍须 `D-1201-087` 授权。