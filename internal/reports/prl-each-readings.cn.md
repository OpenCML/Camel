> 本页并入旧页 `2026-12-07-prl-each-carry-order.cn.md`、`2026-12-08-prl-each-two-spellings-inventory.cn.md`（旧名保留，供检索）。

**原文页与行数**：`reports/2026-12-07-prl-each-carry-order.cn.md`（42 行，其中正文 41 行） + `reports/2026-12-08-prl-each-two-spellings-inventory.cn.md`（68 行，其中正文 67 行） = 110 行；本页 122 行 = 各旧页正文照搬 108 行 + 结构 14 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# prl-each 的读数

## prl-each：EACH 携带顺序，写下的词不再回退（交回） —— 旧页 `reports/2026-12-07-prl-each-carry-order.cn.md`（42 行，下文原文照搬）
携带顺序那一笔改完后的交回读数：写下的词不再回退。


枝 `lane/prl-each-no-fallback`，基点 `4eeced5db0`（= `origin/integration` 尖）。**整枝合，不许只合前一笔**：

| 提交 | 内容 | 读数 |
|---|---|---|
| `33bc5fdc5a` | 写下的 `each`/`find`/`race` 不再回退成有序 LOOP；删 `EachFallbackToOrderedLoop`、`eachBodyWrite`、`EachRef/EachBody::unordered` 及其全部读者；`std::cml` 一律印词形 | 25 文件 `+130 −349` |
| `bb93caef54` | EACH 改判"替它的区域站着"（`CarriesOrder::WithRegion`）：`is_chain_statement`、`nodeStandsForItsRegion` 两处、`takesNoOrder`、`writings_deletion` 同一答案；新增"写不被 DCE 拿走"的用例 | 8 文件 `+94 −51` |

**为什么不能拆**：第一笔撤掉了 commit 对 EACH body 里写的拒绝，第二笔才有意义——中间态里 pass 能看到"带身体写的 EACH"，而图模型仍把它当值（DCE/重排可能丢写），那是个真窗口。第二笔的提交消息里逐条写了"为什么这样就丢不了写"。

本车道**未构建、未起 `camel-remote`、未推**；全部结论来自静态检查（grep 每个读者、`diagnostics-catalog --check/--verify-doc`、`scripts/format.js` 只格式化改动行、`toml-lite` 解析）。

## 下一批要跑的

- 新用例三条（`test/cases/opt/effects/each_round_effect_kept.cml`）：`opt.effects_kept` 的 `each_round_effect_kept.reference` / `.opt` / `.shape`
- `opt/each_node`、`opt/each_find_value_slot`
- `feat/linear` 的 `order_edges`、`order_edges_regions`、`sync_order`、`effects_model_edges`
- `opt/edges`、`opt/sync_chain`

## 同问题未动

两处问的是同一个问题（"这个节点在顺序里有没有位置"），都只认 BRCH/LOOP，本笔没改，**因为答错的后果是"拒一条合法边"，不是丢写**：

- `src/stdlib/std/cxx/opt/generic/generic.cpp` `:1567`（跳过 LOOP 作为不能接 wait 的端）与 `:1580`（不该等的一端列了 Brch/Loop/Gate）
- `src/stdlib/tiles/src/region_outline.cpp` `:183`（outline 编码器保区域所有者的 order）

**不在前端直出的图里跑**：两处都只在某个 pass 自己改写过的草稿上被问到，前端直接产出的图不经过；要动它们应跟对应 pass 的用例一起改。

## 已转给别的车道

`test/plans/feat/consistency/comprehension.plan.toml` 的 `:306-316 each.effect_joins_follow_the_word`、`:322-332 each.range_rounds_are_walked`，以及用例 `each_effect_joins.cml`、`range_rounds.cml` 的 doc 注释，钉的是"写下的词回退成 LOOP、按轮序打印"这条已废行为；文件属 `task-20` 车道，已由负责人转给它按"期望过期"处理。

## 合并位注意

- `test/selection/coverage-table.json`：它的 `plans` 摘要覆盖本笔改过的 plan，须在**合并后的树**上重生成；本车道没烘（本树重生成会连带丢掉只存在于主树的 `internal/tools/token-pool/SPEC.cn.md`，files 9430→9429，属无关漂移）。
- `docs/reference/camel-for-ai-diagnostics.md`：由 `scripts/camel-for-ai.mjs` 在宿主连构建重生成；`EachFallbackToOrderedLoop` 在该页 0 命中（`grep -c` 核过）。

## 其他

- `benchmarks/parallel/cases/each_vs_map_timed.cml:8-11` 的 `call` 形读数失效（写下的 `each` 不再回退成有序循环），要整宽票重测；本车道按令未改 benchmark。
- `scripts/diagnostics-catalog.mjs:1576-1578` 是历史叙述（那晚 19 码），按令保留。

## two-spellings（B7 ④）依赖清单：`unordered_foreach`、`unordered_reduce`、`:mark/*_arr` —— 旧页 `reports/2026-12-08-prl-each-two-spellings-inventory.cn.md`（68 行，下文原文照搬）
同一主题的第二份：两种拼写各自的依赖清单，只做清单、不删任何东西。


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

