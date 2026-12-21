# 测试语料审计（2026-12-16）

- 审计对象：`test/cases`、`benchmarks`、`src/stdlib`、`docs` 示例（测试语料主口径）；为判读 ②④⑤ 另读 `test/plans` 字段。
- 树：`D:\Projects\Camel-wt\base-1438`；分支 `docsgen/test-corpus-audit`；审计尖端 `8a4b3446899cffd6e803257370ceddd5a01dedd5`。
- 状态：只读、零构建、零测试执行；除本报告外不改任何文件。本报告先交清单供审，修改另派。所有路径相对树根。
- 机械数据与扫描脚本在树外临时目录，不在本树提交；复现命令与中间件见附录 A。

## 0. 计数摘要

| 类 | 口径 | 数量 | 备注 |
|---|---|---:|---|
| ① | 有限、值被使用的 while-only 机械候选 | **316** | 314 个 `文件:行`（2 个同一行的嵌套 loop）；112 带写、64 有 len/下标界；27 个 `&&/||` 复合条件需人工分 |
| ① | 值被丢弃、归 1412 | **146** | test/cases 75 + benchmarks 63 + src/stdlib 8；docs 示例 1、root showcase 1、test/probe 8 另列 |
| ② | 实现细节 pin 的机械候选 | **102 条目 / 39 计划** | 分类重叠：gir_snapshot 26、scheduler_shape 29、stats_counter 28、gir_text 11、nodes_assert 10、bytecode 6、ordinal 2；计划级 `order` 515 个不是断言，未计 |
| ③ | 旧 find/race | **57 处代码 / 30 文件** | 落入 43 个计划条目 / 3 个计划；docs 代码块 5 处 / 3 文件；另有 4 处注释、10 处计划文字（不另计） |
| ③ | 旧 loop 值 / 旧 step | **1 确认 + 10 待核** | 确认：`loops.effects` 的 desc；待核：old-loop 5（static loop 2、library 描述 1、2 处用例注释）、step function 5。root showcase 另有 1 处 `yield` 单列 |
| ④ | 严格不可能红 | **0 确认** | 未找到恒真断言，也未找到接受集合包含其声称拒绝的值；另有 32 条 Release 跳过统计断言的边界候选（归 ⑤/待核） |
| ⑤ | desc 与实查不符 | **10 确认** | 5 条“漏”、4 条 Release 条件跳过、1 条旧语义/反；另有 1 条判据藏在用例退出码、不按缺陷计 |
| ⑥ | 重复/近重复组 | **精确 71 组 / 160 文件；benchmarks 近重复 35 组 / 91 对** | 真重复候选 A 6 组 / 13 文件；CC paper-data 近重复组 2 个 |

六类主条目刻度合计 **817**（①462 + ②102 + ③105 + ④32 + ⑤10 + ⑥106）；该数混合了机械候选、边界候选、确认项和组，且 ③ 的旧 loop/step、① 的文档示例与 1412 之外的补充未计入，**只作工作量刻度，不是“确认缺陷 817 条”**。

待人工逐条：① 316、② 102、④ 32（外部 verify 另 2）、③ 10、⑥ 108 个 shape-normalized 组（见 §8）；合计约 **568**；另有 docs Markdown 示例与 test/cases 近重复未全量枚举。

## 1. 范围与方法

### 1.1 读到的文件
- `test/cases`：4904 个 `.cml`；`benchmarks`：239 个 `.cml`；`src/stdlib`：58 个 `.cml`；`docs`：67 个 `.cml` 示例 + 288 个 `.md`。
- 补充（不在主口径，用于对账/标注）：`test/probe` 8 个 `.cml`、`showcase` 47 个 `.cml`、根 `examples` 35 个 `.cml`。
- `test/plans`：576 个计划、8295 个条目（合并 defaults 后）；kind 分布：behavior 6261、negative 1531、snapshot 406、differential 64、benchmark 22、positive 11。
- 计划解析用官方宽容解析器 `test/tools/toml-lite.mjs`（`parseTomlFile`）；严格 `tomllib` 因 81 个计划的未转义反斜杠失败，已弃用。

### 1.2 口径扩展与边界
- ②④⑤ 的判据在计划字段里，原始范围未列 `test/plans`；本报告显式把**计划字段读取**加入范围，但不改计划。计划条目的行号用 `文件:行` 的 `name` 定位。
- `order` 是运行器给计划排序的数值键（`docs/test-plans.md:1178-1179`），不是测试断言；515 个计划有 `order`，不列为 ② 的 finding。
- ① 的值扫描与 1412 车道的 TSV 已对账：本报告使用其 2026-12-16 复核后的 while-only 570 行；146 经其确认。值被丢弃的 146 只标“归 1412”，不在本报告重提修改。
- ② 只做机械候选抽取；⑥ 只做程序文本归一化/相似度；两者都不等价于人工确认。机械候选里有大量有意测试（loop/调度语义、CC 读数、路径夹具），**不能直接批量改**。

### 1.3 机械 vs 人工
- 机械：while/loop 词法扫描（并集修正）；旧 `find for`/`race for` 正则（去注释）；计划字段正则与 JSON 解析；程序去注释/空白/数字-字符串占位后的重复与相似度。
- 人工读：① 5 个代表，② 6 个代表，③ 的旧语法代表与全部 docs 冲突行，④ 的恒真/接受集候选，⑤ 全部 10 条确认，⑥ 全部 A 组与 CC 组，及 1412 对账。
- 未做：任何构建、任何测试执行、任何对测试/计划/文档的修改；未逐条人工读 ①316、②102、④32、⑥108 个 shape 组。

## 2. ① 命令式 while

### 2.1 归 1412 的 146 处（值丢弃）
计数：test/cases **75**、benchmarks **63**、src/stdlib **8**，合计 **146**。1412 复核的有限/带写分布：129 / 14 / 3。与旧数 152 的差额：docs 示例 1、root showcase 1、旧 src 3、1 条 test/probe；不再把 152 当作当前丢弃数。
- docs 示例 1：`docs/tutorial/examples/10_exercise.cml:7`；root showcase 1：`showcase/d4-mcts/search.cml:335`；test/probe 8（`refleak/*`，不在主口径）。
- 以下 146 条全部归 1412；本报告只列位置与机械标记，不做修改建议以外的处置。

- `benchmarks/cc/paper-data/bounds/kfold-timed.cml:43` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/kfold-timed.cml:53` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/mandelbrot_rows-timed.cml:27` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/mandelbrot_rows-timed.cml:42` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/markov_chain-timed.cml:21` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/markov_chain-timed.cml:33` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/markov_chain-timed.cml:35` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/markov_chain-timed.cml:45` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/markov_chain-timed.cml:55` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/markov_chain-timed.cml:59` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/markov_chain-timed.cml:64` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/paper-data/bounds/monte_carlo-timed.cml:23` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/programs/fig5/mnist_train_instrumented.cml:149` — 归 1412（值丢弃；finite=true，writes=false）
- `benchmarks/cc/programs/w8/p1_matmul_chain.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/programs/w8/p2_mlp_forward.cml:15` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/programs/w8/p3_elementwise_chain.cml:7` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/readings/lib-compare/redo/big_grad_n256.cml:55` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/cc/readings/lib-compare/redo/big_grad_n64.cml:55` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/kfold.cml:33` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/kfold.cml:43` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/mandelbrot_rows.cml:14` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/mandelbrot_rows.cml:29` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/markov_chain.cml:15` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/markov_chain.cml:27` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/markov_chain.cml:29` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/markov_chain.cml:39` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/markov_chain.cml:49` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/markov_chain.cml:53` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/markov_chain.cml:58` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/merge_sort_blocks_jit.cml:45` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/merge_sort_pure.cml:26` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/monte_carlo.cml:13` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/parallel/cases/monte_carlo_timed.cml:21` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/fannkuch-redux/model.cml:23` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/fannkuch-redux/model.cml:46` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/fannkuch-redux/model.cml:59` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/mandelbrot/model.cml:28` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/b4_sieve.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/b4_sieve.cml:12` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/a1_drv.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/a2_drv.cml:12` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/a3_drv.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/a4_drv.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/b1_drv.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/b2_drv.cml:15` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/b3_drv.cml:15` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/b4_drv.cml:12` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/c0_drv.cml:14` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/c1_drv.cml:12` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/c2_drv.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/c3_drv.cml:12` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/matrix/drivers/c4_drv.cml:12` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/nbody/model.cml:64` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/nbody/model.cml:65` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/nbody/model.cml:85` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq1/nbody/model.cml:118` — 归 1412（值丢弃；finite=true，writes=false）
- `benchmarks/rq1/spectral-norm/model.cml:47` — 归 1412（值丢弃；finite=true，writes=false）
- `benchmarks/rq2/mnist/train.cml:138` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq2/mnist/train.cml:164` — 归 1412（值丢弃；finite=true，writes=false）
- `benchmarks/rq2/mnist/train_gpu.cml:146` — 归 1412（值丢弃；finite=true，writes=false）
- `benchmarks/rq2/mnist/train_gpu_lib.cml:151` — 归 1412（值丢弃；finite=true，writes=false）
- `benchmarks/rq3/capture/lang/mingpt_generate.cml:35` — 归 1412（值丢弃；finite=true，writes=true）
- `benchmarks/rq3/capture/lang/mingpt_generate.cml:47` — 归 1412（值丢弃；finite=true，writes=true）
- `src/stdlib/analysis.cml:149` — 归 1412（值丢弃；finite=true，writes=true）
- `src/stdlib/opt.cml:103` — 归 1412（值丢弃；finite=true，writes=true）
- `src/stdlib/opt.cml:127` — 归 1412（值丢弃；finite=true，writes=true）
- `src/stdlib/opt.cml:207` — 归 1412（值丢弃；finite=true，writes=true）
- `src/stdlib/opt.cml:230` — 归 1412（值丢弃；finite=true，writes=true）
- `src/stdlib/opt.cml:240` — 归 1412（值丢弃；finite=true，writes=true）
- `src/stdlib/opt.cml:270` — 归 1412（值丢弃；finite=true，writes=true）
- `src/stdlib/opt.cml:274` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/enum/gc_stress.cml:33` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/enum/gc_stress.cml:40` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/semantic/recursive_struct_array.cml:17` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/semantic/recursive_struct_array_gc.cml:12` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/semantic/recursive_struct_array_gc.cml:47` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/ssa_lowering/arm_loop_dispatch.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/ssa_lowering/closure_value.cml:16` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/ssa_lowering/inplace_append/arm_last_use.cml:3` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/ssa_lowering/ssa_path_write/loop_carried_plain.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/ssa_lowering/var_parameters.cml:52` — 归 1412（值丢弃；finite=true，writes=false）
- `test/cases/compile/ssa_residue/extract_cycle_wait_closure.cml:63` — 归 1412（值丢弃；finite=true，writes=false）
- `test/cases/compile/var/append_after_the_copy.cml:25` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/append_in_arm.cml:17` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_append_copies.cml:19` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_branch_write.cml:21` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_compound_write.cml:20` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_in_arm_carries_var.cml:9` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_in_arm_carries_var.cml:11` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_nested.cml:14` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_nested.cml:15` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_phi_two_sources.cml:20` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_two_states.cml:19` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_var.cml:19` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_write_outside_read.cml:20` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/loop_write_then_read.cml:18` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/compile/var/write_in_loop.cml:16` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/faults/fault_in_foreach_closure.cml:10` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/fannkuch_v1_original.cml:34` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/fannkuch_v1_original.cml:56` — 归 1412（值丢弃；finite=false，writes=true）
- `test/cases/consistency/new_values/fannkuch_v1_original.cml:58` — 归 1412（值丢弃；finite=false，writes=true）
- `test/cases/consistency/new_values/fannkuch_v1_original.cml:63` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/fannkuch_v1_original.cml:77` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/loop_carried_counter.cml:22` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/peek_loop.cml:23` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/rebinding_loop.cml:24` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/rebinding_loop.cml:32` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/rebinding_loop.cml:42` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/rebinding_loop.cml:53` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/snapshot_state.cml:13` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/consistency/new_values/snapshot_state.cml:24` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/backend_agree/fault_in_callee.cml:14` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/backend_agree/ordered_effects.cml:13` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/byref/path_assigned_allocs.cml:71` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/byref/path_assigned_allocs.cml:91` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/dropped_effect.cml:4` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/let_loop_then_statement.cml:48` — 归 1412（值丢弃；finite=true，writes=false）
- `test/cases/linear/loops/nested_loop_counter_in_index.cml:19` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/nested_loop_counter_in_index.cml:21` — 归 1412（值丢弃；finite=false，writes=true）
- `test/cases/linear/loops/outer_ref.cml:16` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/outer_ref.cml:25` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/outer_ref.cml:35` — 归 1412（值丢弃；finite=true，writes=false）
- `test/cases/linear/loops/outer_ref.cml:44` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/outer_ref.cml:45` — 归 1412（值丢弃；finite=true，writes=false）
- `test/cases/linear/loops/outer_ref.cml:56` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/state_nested_in_place.cml:15` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/state_nested_in_place.cml:26` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/state_nested_in_place.cml:38` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/state_nested_in_place.cml:50` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/state_nested_in_place.cml:62` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/state_nested_in_place.cml:74` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/loops/state_nested_in_place.cml:88` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/runtime/second_name_in_round.cml:15` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/runtime/second_name_in_round_scalar.cml:15` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/runtime/var_read_before_region.cml:20` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/runtime/var_read_before_region.cml:53` — 归 1412（值丢弃；finite=true，writes=false）
- `test/cases/linear/runtime/var_read_before_region.cml:63` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/linear/runtime/var_read_before_write.cml:76` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/opt/camel_inline/fs_copies_order.cml:118` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/opt/camel_inline/fs_copies_order.cml:144` — 归 1412（值丢弃；finite=true，writes=false）
- `test/cases/opt/commit_checks/loop_body_read.cml:20` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/opt/inline/var_array_loop_then_write.cml:22` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/runtime/jit_native_rounds.cml:20` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/runtime/jit_native_rounds.cml:21` — 归 1412（值丢弃；finite=true，writes=true）
- `test/cases/trans/cml/unused_loop.cml:18` — 归 1412（值丢弃；finite=true，writes=false）
- `test/cases/trans/cpp/recursive_struct_shapes.cml:13` — 归 1412（值丢弃；finite=true，writes=true）

### 2.2 316 个有限、值被使用的机械候选
筛选：while-only（不含 for+while）、`finite=true`、值被使用；来自 test/cases（245）、benchmarks（65）、src/stdlib（6）。其中 112 条带写，64 条条件含 `len`/`.length`/`.size`，27 条条件含 `&&`/`||`；2 个同 `文件:行` 是两个嵌套 loop，不是重复扫描。
**性质**：这些是机械候选，不是 316 个确认缺陷。测试 loop 值语义的案例（如 `linear/loops/*`）、计时/读数型 benchmark、CC 读数来源需要各自判定；`src/stdlib` 的改动还要库 owner 复核。下列每条的处置都是“待裁：若 loop 形状不是被测语义，改真实空间 `for`/`fold`/`each`；否则保留并在计划/注释说明”。

- `benchmarks/cc/hot/a3_queens_hotstages.cml:8` — `r < n`；writes=true，len-bound=false
- `benchmarks/cc/hot/a3_queens_hotstages_timed.cml:16` — `r < n`；writes=true，len-bound=false
- `benchmarks/cc/hot/a3_queens_timed.cml:15` — `r < n`；writes=true，len-bound=false
- `benchmarks/cc/hot/a5_collatz_hotstages.cml:18` — `i <= lim`；writes=false，len-bound=false
- `benchmarks/cc/hot/a5_collatz_hotstages_timed.cml:25` — `i <= lim`；writes=false，len-bound=false
- `benchmarks/cc/hot/a5_collatz_indirect.cml:17` — `i <= lim`；writes=false，len-bound=false
- `benchmarks/cc/hot/a5_collatz_plain.cml:16` — `i <= lim`；writes=false，len-bound=false
- `benchmarks/cc/hot/a5_collatz_timed.cml:23` — `i <= lim`；writes=false，len-bound=false
- `benchmarks/cc/hot/a5_collatz_whole.cml:15` — `i <= lim`；writes=false，len-bound=false
- `benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-progress.cml:34` — `l > 0.05 && i < 50`；writes=true，len-bound=false
- `benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-threshold-0.5.cml:34` — `l > 0.5 && i < 50`；writes=false，len-bound=false
- `benchmarks/cc/paper-data/macro-reads-config.cml:20` — `i < len ( row )`；writes=false，len-bound=true [CC 读数来源]
- `benchmarks/cc/paper-data/startup-timed-main.cml:30` — `i < n`；writes=false，len-bound=false [CC 读数来源]
- `benchmarks/cc/paper-data/training-residual-chain-inproc.cml:31` — `l > 0.05 && i < 50`；writes=false，len-bound=false [CC 读数来源]
- `benchmarks/cc/paper-data/training-residual-chain-timed.cml:60` — `l > 0.05 && i < 20`；writes=false，len-bound=false [CC 读数来源]
- `benchmarks/cc/paper-data/training-residual-chain-timed.cml:72` — `l > 0.05 && i < 50`；writes=false，len-bound=false [CC 读数来源]
- `benchmarks/cc/paper-data/training-residual-chain.cml:31` — `l > 0.05 && i < 50`；writes=false，len-bound=false [CC 读数来源]
- `benchmarks/cc/programs/optimizer/p1_fib.cml:6` — `i < 20`；writes=false，len-bound=false
- `benchmarks/cc/programs/optimizer/p2_expr.cml:8` — `i < 200000`；writes=false，len-bound=false
- `benchmarks/cc/programs/optimizer/p3_call.cml:14` — `i < 100000`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p1_fib.cml:6` — `i < 20`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p2_expr.cml:8` — `i < 200000`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p2h.cml:8` — `i < 2000000`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p3_call.cml:14` — `i < 100000`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p3h.cml:14` — `i < 1000000`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/v1_direct.cml:6` — `i < 1000000`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/v2_helper.cml:10` — `i < 1000000`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/v3_loop.cml:2` — `i < 1`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/v3_loop.cml:7` — `i < 1000000`；writes=false，len-bound=false
- `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/v4_match.cml:9` — `i < 1000000`；writes=false，len-bound=false
- `benchmarks/cc/readings/tiles-c2-standard-b100-20261203-225936/c2_timed.cml:113` — `step < end`；writes=true，len-bound=false
- `benchmarks/parallel/cases/merge_sort_blocks_jit.cml:18` — `i < na || j < nb`；writes=true，len-bound=false
- `benchmarks/parallel/cases/merge_sort_pure.cml:46` — `i < na || j < nb`；writes=true，len-bound=false
- `benchmarks/rq1/binary-trees/model.cml:28` — `i < n`；writes=false，len-bound=false
- `benchmarks/rq1/binary-trees/model.cml:34` — `i < iterations`；writes=false，len-bound=false
- `benchmarks/rq1/mandelbrot/model.cml:15` — `i < max_iter && tr + ti <= 4.0`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/a3_queens.cml:11` — `r < n`；writes=true，len-bound=false
- `benchmarks/rq1/matrix/b1_mandelbrot.cml:12` — `esc == 0 && z < 50`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/b1_mandelbrot.cml:25` — `x < size`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/b1_mandelbrot.cml:37` — `y < size`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/b1_mandelbrot.cml:43` — `y < size`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/b4_sieve.cml:19` — `p <= size`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/b4_sieve.cml:24` — `k < rounds`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/b4_sieve.cml:30` — `k < rounds`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/c2_mandelbrot_rows.cml:10` — `esc == 0 && z < 50`；writes=false，len-bound=false
- `benchmarks/rq1/matrix/c2_mandelbrot_rows.cml:22` — `x < size`；writes=false，len-bound=false
- `benchmarks/rq1/nbody/model.cml:50` — `i < n`；writes=false，len-bound=false
- `benchmarks/rq1/nbody/model.cml:97` — `i < n`；writes=false，len-bound=false
- `benchmarks/rq1/nbody/model.cml:101` — `i < n`；writes=false，len-bound=false
- `benchmarks/rq1/nbody/model.cml:102` — `j < n`；writes=false，len-bound=false
- `benchmarks/rq1/spectral-norm/model.cml:23` — `i < n`；writes=true，len-bound=false
- `benchmarks/rq1/spectral-norm/model.cml:24` — `j < n`；writes=false，len-bound=false
- `benchmarks/rq1/spectral-norm/model.cml:33` — `i < n`；writes=true，len-bound=false
- `benchmarks/rq1/spectral-norm/model.cml:34` — `j < n`；writes=false，len-bound=false
- `benchmarks/rq1/spectral-norm/model.cml:55` — `i < n`；writes=false，len-bound=false
- `benchmarks/rq1/spectral-norm/model.cml:56` — `i < n`；writes=false，len-bound=false
- `benchmarks/rq2/hotspot/hotspot.cml:67` — `i < steps`；writes=false，len-bound=false
- `benchmarks/rq2/opt_local.cml:33` — `i < steps`；writes=false，len-bound=false
- `benchmarks/rq2/opt_local.cml:39` — `i < steps`；writes=false，len-bound=false
- `benchmarks/rq3/autodiff/rnn_residual.cml:67` — `i < 2`；writes=false，len-bound=false
- `benchmarks/rq3/capture/lang/odeint_adaptive.cml:34` — `t < t1`；writes=false，len-bound=false
- `benchmarks/rq3/capture/lang/reinforce_episode.cml:52` — `t < 10000 && done == 0`；writes=false，len-bound=false
- `benchmarks/rq3/capture/lang/reinforce_episode.cml:64` — `k < count`；writes=false，len-bound=false
- `benchmarks/rq3/n2/n2_loop_constant_count.cml:8` — `i < 3`；writes=false，len-bound=false
- `benchmarks/rq3/n2/n2_loop_count_from_row.cml:8` — `i < int ( x )`；writes=false，len-bound=false
- `src/stdlib/array.cml:107` — `i < len ( xs ) && ! pred ( xs [ i ] )`；writes=false，len-bound=true
- `src/stdlib/re.cml:59` — `next <= len ( text )`；writes=true，len-bound=true
- `src/stdlib/rulesets/transpose.cml:2003` — `i < n && perm [ i ] != value`；writes=false，len-bound=false
- `src/stdlib/str.cml:67` — `i + n <= len ( s ) && s [ i .. i + n ] != sub`；writes=false，len-bound=true
- `src/stdlib/str.cml:108` — `i + n <= len ( s )`；writes=false，len-bound=true
- `src/stdlib/str.cml:160` — `i < len ( s ) && is_space ( s [ i ] )`；writes=false，len-bound=true
- `test/cases/compile/err_let_unpack_arity.cml:2` — `a < 2`；writes=false，len-bound=false
- `test/cases/compile/expected_type_loop/err_state_types_partial.cml:7` — `a < 3`；writes=false，len-bound=false
- `test/cases/compile/expected_type_loop/loop_parts.cml:17` — `float ( i ) < c + 1.0`；writes=false，len-bound=false
- `test/cases/compile/expected_type_loop/loop_state_from_a_return.cml:6` — `len ( acc ) < n`；writes=true，len-bound=true
- `test/cases/compile/expected_type_loop/stated_state.cml:18` — `i < n`；writes=false，len-bound=false
- `test/cases/compile/literals/context_loop_state.cml:19` — `s < 3.0`；writes=false，len-bound=false
- `test/cases/compile/literals/context_loop_state.cml:29` — `s < 5.0`；writes=false，len-bound=false
- `test/cases/compile/literals/context_loop_state.cml:41` — `s < 3.0`；writes=false，len-bound=false
- `test/cases/compile/literals/context_loop_state_variable.cml:14` — `s < 3.0`；writes=false，len-bound=false
- `test/cases/compile/native/hash_declaration_import.cml:12` — `done < rounds`；writes=false，len-bound=false
- `test/cases/compile/spread_literal/err_array_spread_stream.cml:7` — `i < 2`；writes=false，len-bound=false
- `test/cases/compile/ssa_residue/extract_cycle_wait_closure.cml:39` — `i < n`；writes=true，len-bound=false
- `test/cases/compile/ssa_residue/extract_cycle_wait_closure.cml:40` — `j < n`；writes=false，len-bound=false
- `test/cases/compile/ssa_residue/extract_cycle_wait_closure.cml:50` — `i < n`；writes=true，len-bound=false
- `test/cases/compile/ssa_residue/extract_cycle_wait_closure.cml:51` — `j < n`；writes=false，len-bound=false
- `test/cases/compile/ssa_residue/extract_cycle_wait_closure.cml:71` — `i < n`；writes=false，len-bound=false
- `test/cases/compile/ssa_residue/extract_cycle_wait_closure.cml:72` — `i < n`；writes=false，len-bound=false
- `test/cases/compile/state_escape/ok_capture_within.cml:14` — `s . 0 < x`；writes=false，len-bound=false
- `test/cases/compile/static_expansion/match_type_case_locals.cml:15` — `i < 3`；writes=false，len-bound=false
- `test/cases/compile/stream/consumed_in_loop.cml:20` — `acc < 2`；writes=true，len-bound=false
- `test/cases/compile/stream/delivering_loop_not_run.cml:10` — `i < n`；writes=true，len-bound=false
- `test/cases/compile/stream/delivering_loop_positions.cml:12` — `i < 3`；writes=false，len-bound=false
- `test/cases/compile/stream/interval_loop_not_materialised.cml:12` — `i < n`；writes=false，len-bound=false
- `test/cases/compile/stream/loop_value_states.cml:17` — `i < 3`；writes=false，len-bound=false
- `test/cases/compile/stream/loop_value_states.cml:21` — `i < 0`；writes=false，len-bound=false
- `test/cases/compile/stream/loop_value_stream.cml:10` — `i < 3`；writes=false，len-bound=false
- `test/cases/compile/stream/operator_for_not_a_plain_function.cml:14` — `i < 109`；writes=false，len-bound=false
- `test/cases/compile/transforms/loop_array_append_gradient.cml:13` — `j < n`；writes=true，len-bound=false
- `test/cases/compile/transforms/loop_array_append_gradient.cml:21` — `j < n`；writes=true，len-bound=false
- `test/cases/compile/transforms/loop_struct_weight_gradient.cml:17` — `s < limit`；writes=false，len-bound=false
- `test/cases/compile/transforms/loop_struct_weight_gradient.cml:22` — `s < limit`；writes=false，len-bound=false
- `test/cases/compile/transforms/loop_two_states_gradient.cml:15` — `i <= m`；writes=false，len-bound=false
- `test/cases/compile/transforms/loop_two_states_gradient.cml:20` — `i <= m`；writes=false，len-bound=false
- `test/cases/compile/transforms/loop_two_tangent_states_gradient.cml:15` — `i <= m`；writes=false，len-bound=false
- `test/cases/compile/transforms/loop_two_tangent_states_gradient.cml:20` — `i <= m`；writes=false，len-bound=false
- `test/cases/compile/transforms/loop_with_effect_gradient.cml:22` — `p < 2.0`；writes=false，len-bound=false
- `test/cases/compile/transforms/loop_with_effect_gradient.cml:29` — `p < 2.0`；writes=true，len-bound=false
- `test/cases/compile/transforms/mixed_loop_answer_gradient.cml:12` — `j < n`；writes=false，len-bound=false
- `test/cases/compile/transforms/vmap_loop_count_from_row.cml:20` — `i < int ( x )`；writes=false，len-bound=false
- `test/cases/compile/unused_values/effect_loop_body_do_sync.cml:8` — `i < 3`；writes=true，len-bound=false
- `test/cases/compile/unused_values/effect_loop_body_dropped.cml:13` — `i < 3`；writes=true，len-bound=false
- `test/cases/compile/unused_values/effect_sync_statement_in_a_loop_body.cml:12` — `i < 3`；writes=true，len-bound=false
- `test/cases/compile/var/append_after_a_snapshot.cml:24` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/compile/var/loop_let.cml:17` — `i < n`；writes=false，len-bound=false
- `test/cases/compile/var/loop_state_starts_from_the_last_write.cml:22` — `( ( c < 2 ) && on )`；writes=true，len-bound=false
- `test/cases/compile/var/loop_state_starts_from_the_last_write.cml:29` — `( ( c < 2 ) && off )`；writes=true，len-bound=false
- `test/cases/compile/var/loop_write_outside_read_let.cml:13` — `i < 3`；writes=false，len-bound=false
- `test/cases/compile/var/while_body_value_type.cml:5` — `i < 3`；writes=true，len-bound=false
- `test/cases/compile/var_closure/ok_closure_in_loop_body.cml:11` — `i < 3`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/each_over_stream.cml:14` — `i < 3`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/find_fault_propagates.cml:14` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_counts_the_rounds_it_starts.cml:18` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_error_value_is_a_value.cml:18` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_fastest_takes_the_fast_arm.cml:20` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_non_null_arm_wins.cml:15` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_reports_a_fault_before_the_winner.cml:7` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_reports_the_fault_before_the_winner_not_the_lowest_round.cml:17` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_reports_the_fault_before_the_winner_not_the_lowest_round.cml:35` — `i < 839`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_with_a_function_value_arm_answers_every_call.cml:19` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_with_a_function_value_arm_stays_an_each.cml:15` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/comprehension/race_with_direct_arms_answers_every_call.cml:9` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/values/deep_enum_chain.cml:10` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/values/deep_enum_chain.cml:11` — `j < n`；writes=false，len-bound=false
- `test/cases/consistency/values/deep_nested_enum.cml:9` — `i < n`；writes=false，len-bound=false
- `test/cases/consistency/values/deep_nested_enum.cml:11` — `j < n`；writes=false，len-bound=false
- `test/cases/linear/loops/arm_loops.cml:20` — `i < n`；writes=false，len-bound=false
- `test/cases/linear/loops/arm_loops.cml:25` — `i <= n`；writes=false，len-bound=false
- `test/cases/linear/loops/arm_loops.cml:55` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/captures.cml:9` — `i < limit`；writes=false，len-bound=false
- `test/cases/linear/loops/captures.cml:14` — `r <= 3`；writes=true，len-bound=false
- `test/cases/linear/loops/captures.cml:14` — `j <= r`；writes=false，len-bound=false
- `test/cases/linear/loops/collection.cml:7` — `i < 4`；writes=false，len-bound=false
- `test/cases/linear/loops/collection_in_place.cml:10` — `len ( ys ) < 5`；writes=true，len-bound=true
- `test/cases/linear/loops/collection_large.cml:7` — `i < 100000`；writes=false，len-bound=false
- `test/cases/linear/loops/collection_oom.cml:4` — `i < 2000000`；writes=false，len-bound=false
- `test/cases/linear/loops/compiled.cml:35` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/compiled.cml:70` — `i < n`；writes=false，len-bound=false
- `test/cases/linear/loops/compiled_churn.cml:9` — `total < n`；writes=false，len-bound=false
- `test/cases/linear/loops/compiled_native.cml:10` — `i < n`；writes=false，len-bound=false
- `test/cases/linear/loops/compiled_native.cml:17` — `i < 0`；writes=false，len-bound=false
- `test/cases/linear/loops/compiled_native.cml:23` — `i < n`；writes=false，len-bound=false
- `test/cases/linear/loops/compiled_native.cml:30` — `i < n`；writes=false，len-bound=false
- `test/cases/linear/loops/discrete_loop_state.cml:21` — `len ( ns ) < 2`；writes=true，len-bound=true
- `test/cases/linear/loops/edges.cml:9` — `k < n`；writes=false，len-bound=false
- `test/cases/linear/loops/edges.cml:15` — `i < 0`；writes=false，len-bound=false
- `test/cases/linear/loops/edges.cml:16` — `i < 1000000`；writes=false，len-bound=false
- `test/cases/linear/loops/let_loop_then_statement.cml:20` — `k < 2`；writes=false，len-bound=false
- `test/cases/linear/loops/let_loop_then_statement.cml:28` — `k < 2`；writes=false，len-bound=false
- `test/cases/linear/loops/let_loop_then_statement.cml:37` — `k < 2`；writes=false，len-bound=false
- `test/cases/linear/loops/let_loop_then_statement.cml:40` — `k < 3`；writes=false，len-bound=false
- `test/cases/linear/loops/let_loop_then_statement.cml:56` — `k < 2`；writes=false，len-bound=false
- `test/cases/linear/loops/let_loop_then_statement.cml:63` — `k < 2`；writes=false，len-bound=false
- `test/cases/linear/loops/loop_collect_multi.cml:8` — `len ( xs ) < 3`；writes=true，len-bound=true
- `test/cases/linear/loops/loop_value_with_a_constant_element.cml:13` — `c < n`；writes=false，len-bound=false
- `test/cases/linear/loops/loop_value_with_a_constant_element.cml:18` — `c < n`；writes=false，len-bound=false
- `test/cases/linear/loops/loop_value_with_a_constant_element.cml:23` — `c < n`；writes=false，len-bound=false
- `test/cases/linear/loops/loop_value_with_a_constant_element.cml:33` — `c < n`；writes=false，len-bound=false
- `test/cases/linear/loops/loop_value_with_a_constant_element.cml:38` — `( match c { case 0 => true case _ => c < n } )`；writes=false，len-bound=false
- `test/cases/linear/loops/loop_value_with_a_constant_element.cml:51` — `k < n`；writes=true，len-bound=false
- `test/cases/linear/loops/macro.cml:5` — `i <= n`；writes=false，len-bound=false
- `test/cases/linear/loops/native_callback.cml:20` — `s < 20`；writes=false，len-bound=false
- `test/cases/linear/loops/onnx_exported.cml:12` — `k < 3`；writes=false，len-bound=false
- `test/cases/linear/loops/reduce_view.cml:61` — `i < len ( xs )`；writes=false，len-bound=true
- `test/cases/linear/loops/shapes.cml:10` — `i <= n`；writes=false，len-bound=false
- `test/cases/linear/loops/state_in_place.cml:21` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:25` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:33` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:38` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:43` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:48` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:53` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:58` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:68` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:76` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place.cml:89` — `len ( xs ) < n`；writes=false，len-bound=true
- `test/cases/linear/loops/state_in_place_block.cml:16` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_block.cml:20` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_block.cml:27` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_block.cml:35` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_block.cml:39` — `rounds < n`；writes=true，len-bound=false
- `test/cases/linear/loops/state_in_place_block.cml:43` — `rounds < n`；writes=true，len-bound=false
- `test/cases/linear/loops/state_in_place_block.cml:48` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:26` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:31` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:36` — `len ( s . xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:42` — `len ( ps ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:47` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:51` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:56` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:63` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:68` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_in_place_multi.cml:73` — `len ( a ) < n`；writes=true，len-bound=true
- `test/cases/linear/loops/state_sequence_struct.cml:19` — `s . n < 4`；writes=true，len-bound=false
- `test/cases/linear/loops/while_var_round_value.cml:6` — `i < 3`；writes=true，len-bound=false
- `test/cases/linear/loops/while_var_round_value.cml:15` — `i < 3`；writes=true，len-bound=false
- `test/cases/linear/runtime/order_edges_regions.cml:46` — `k < 2`；writes=true，len-bound=false
- `test/cases/mm/gc/gc_block_adopted.cml:11` — `i < rounds`；writes=false，len-bound=false
- `test/cases/mm/gc/gc_block_adopted.cml:20` — `j < grow`；writes=true，len-bound=false
- `test/cases/mm/mem_blocks.cml:10` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/modules/autodiff/dependency_chain.cml:25` — `step < rounds`；writes=false，len-bound=false
- `test/cases/modules/autodiff/library_int_array_state_last.cml:21` — `i <= 3`；writes=false，len-bound=false
- `test/cases/modules/autodiff/library_loop_branch.cml:15` — `s < 40.0`；writes=false，len-bound=false
- `test/cases/modules/autodiff/library_loop_in_place.cml:25` — `len ( xs ) < 3`；writes=true，len-bound=true
- `test/cases/modules/autodiff/library_loop_in_place.cml:34` — `len ( xs ) < 3`；writes=true，len-bound=true
- `test/cases/modules/autodiff/library_refuses_write_in_loop.cml:18` — `i < 3`；writes=false，len-bound=false
- `test/cases/modules/autodiff/library_struct_discrete_member.cml:33` — `i <= 3`；writes=false，len-bound=false
- `test/cases/modules/autodiff/library_two_loops.cml:25` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/modules/autodiff/loop_grad_composite_read.cml:17` — `i < n`；writes=false，len-bound=false
- `test/cases/modules/autodiff/loop_grad_composite_read.cml:28` — `len ( xs ) < 3`；writes=true，len-bound=true
- `test/cases/modules/autodiff/loop_grad_in_place.cml:15` — `len ( xs ) < 3`；writes=true，len-bound=true
- `test/cases/modules/autodiff/loop_grad_in_place.cml:21` — `len ( xs ) < 3`；writes=true，len-bound=true
- `test/cases/modules/autodiff/loop_grad_iterable_length.cml:12` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/modules/autodiff/loop_grad_struct_state.cml:119` — `q . n < 3`；writes=true，len-bound=false
- `test/cases/modules/autodiff/loop_grad_struct_state.cml:125` — `q . n < 3`；writes=true，len-bound=false
- `test/cases/modules/autodiff/loop_grad_tuple_state.cml:11` — `i <= 3`；writes=false，len-bound=false
- `test/cases/modules/autodiff/loop_grad_tuple_state.cml:16` — `i <= 3`；writes=false，len-bound=false
- `test/cases/modules/autodiff/loop_residual_grad.cml:40` — `j < 6 && total < budget [ 0 ]`；writes=true，len-bound=false
- `test/cases/modules/autodiff/loop_residual_grad.cml:59` — `i < 4`；writes=true，len-bound=false
- `test/cases/modules/autodiff/loop_residual_grad.cml:85` — `j < 4`；writes=true，len-bound=false
- `test/cases/modules/autodiff/loop_residual_grad.cml:90` — `j < 4`；writes=false，len-bound=false
- `test/cases/modules/autodiff/mlp_step.cml:55` — `step < steps`；writes=false，len-bound=false
- `test/cases/modules/autodiff/train_curve.cml:53` — `round < 12`；writes=true，len-bound=false
- `test/cases/modules/autodiff/transformer_step.cml:93` — `step < steps`；writes=false，len-bound=false
- `test/cases/modules/graph_pass/fold_constants.cml:49` — `i < rounds`；writes=false，len-bound=false
- `test/cases/modules/graph_pass/typed_constants.cml:15` — `i < rounds`；writes=false，len-bound=false
- `test/cases/modules/nn/adam_update_bits.cml:40` — `step < steps`；writes=false，len-bound=false
- `test/cases/modules/nn/lr.cml:49` — `i < its`；writes=true，len-bound=false
- `test/cases/modules/onnx/cc/backward_collect.cml:32` — `k < 6 && total < budget [ 0 ]`；writes=true，len-bound=false
- `test/cases/modules/onnx/cc/trained_mlp.cml:48` — `k < 3`；writes=false，len-bound=false
- `test/cases/modules/onnx/loop_collect/forward_collect.cml:33` — `k < 6 && total < budget [ 0 ]`；writes=true，len-bound=false
- `test/cases/modules/onnx/loop_collect/ort_while_collect.cml:15` — `k < int ( sum ( x ) )`；writes=true，len-bound=false
- `test/cases/modules/onnx/loop_collect/while_collect.cml:13` — `k < int ( sum ( x ) )`；writes=true，len-bound=false
- `test/cases/modules/optim/agreement.cml:145` — `step < steps`；writes=true，len-bound=false
- `test/cases/modules/optim/agreement.cml:162` — `step < steps`；writes=true，len-bound=false
- `test/cases/modules/optim/agreement.cml:179` — `step < steps`；writes=true，len-bound=false
- `test/cases/modules/optim/agreement.cml:196` — `step < steps`；writes=true，len-bound=false
- `test/cases/modules/optim/agreement.cml:215` — `step < steps`；writes=true，len-bound=false
- `test/cases/modules/optim/training.cml:83` — `step < steps`；writes=true，len-bound=false
- `test/cases/modules/rename/hash_new.cml:10` — `done < rounds`；writes=false，len-bound=false
- `test/cases/modules/rules/saturate_loop_unread_state.cml:10` — `b < n`；writes=false，len-bound=false
- `test/cases/modules/std/hash/basic.cml:11` — `done < rounds`；writes=false，len-bound=false
- `test/cases/modules/tensor/fusion_group_none.cml:25` — `step < steps`；writes=false，len-bound=false
- `test/cases/modules/tensor/fusion_group_step.cml:23` — `step < steps`；writes=false，len-bound=false
- `test/cases/modules/tensor/gemm_canonical_shapes.cml:42` — `i < reps`；writes=false，len-bound=false
- `test/cases/modules/tensor/gemm_canonical_shapes.cml:64` — `i < reps`；writes=false，len-bound=false
- `test/cases/modules/tensor/gemm_canonical_shapes.cml:91` — `round < rounds`；writes=false，len-bound=false
- `test/cases/modules/tensor/gemm_threads_curve.cml:66` — `i < reps`；writes=false，len-bound=false
- `test/cases/modules/tensor/gemm_threads_curve.cml:83` — `i < reps`；writes=false，len-bound=false
- `test/cases/modules/tensor/gemm_threads_curve.cml:138` — `round < rounds`；writes=false，len-bound=false
- `test/cases/modules/tiles/counted_while_device.cml:5` — `round < limit`；writes=false，len-bound=false
- `test/cases/modules/tiles/loop_boundaries.cml:31` — `s < 3.0`；writes=false，len-bound=false
- `test/cases/modules/tiles/loop_inspect_closure.cml:10` — `n < 2`；writes=false，len-bound=false
- `test/cases/modules/tiles/ordinary_adam_loop.cml:33` — `i < rounds`；writes=true，len-bound=false
- `test/cases/opt/analysis/parallelism_counts.cml:30` — `i < 10`；writes=false，len-bound=false
- `test/cases/opt/analysis/parallelism_counts.cml:36` — `i <= 10`；writes=false，len-bound=false
- `test/cases/opt/analysis/parallelism_counts.cml:42` — `i < n`；writes=false，len-bound=false
- `test/cases/opt/analysis/parallelism_counts.cml:48` — `i < 10`；writes=false，len-bound=false
- `test/cases/opt/defun/stream_pull.cml:20` — `i < 3`；writes=false，len-bound=false
- `test/cases/opt/e9/rc16_seed153.cml:2` — `( c9 < 2 )`；writes=false，len-bound=false
- `test/cases/opt/inline/loop_wait_after_inline.cml:28` — `( c14 < 0 )`；writes=false，len-bound=false
- `test/cases/opt/inline/var_array_loop_then_write.cml:20` — `k < 3`；writes=true，len-bound=false
- `test/cases/opt/inline_cycle/seed23_fold_inline.cml:61` — `( ( c14 < 2 ) && ( true && false ) )`；writes=false，len-bound=false
- `test/cases/opt/inline_cycle/seed23_fold_inline.cml:67` — `( ( c23 < 0 ) && true )`；writes=false，len-bound=false
- `test/cases/opt/inline_cycle/seed23_fold_inline.cml:67` — `( ( c21 < 5 ) && ( match c21 { case 2 => true case 3 => true case 10 => false case _ => tr`；writes=false，len-bound=false
- `test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml:85` — `( ( c14 < 2 ) && ( true && false ) )`；writes=false，len-bound=false
- `test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml:95` — `( ( c21 < 5 ) && ( match c21 { case 2 => true case 3 => true case 10 => false case _ => tr`；writes=false，len-bound=false
- `test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml:102` — `( ( c23 < 0 ) && true )`；writes=false，len-bound=false
- `test/cases/opt/loop_collect/loop_collect_twice.cml:15` — `k < 3`；writes=true，len-bound=false
- `test/cases/opt/loop_collect/loop_collect_two_loops.cml:12` — `k < 3`；writes=true，len-bound=false
- `test/cases/opt/loop_collect/loop_collect_two_loops.cml:16` — `k < 3`；writes=true，len-bound=false
- `test/cases/opt/progen/findings/inline_jit_arm_value_float.cml:29` — `st . 1 < 4`；writes=false，len-bound=false
- `test/cases/para/core/file_chunk_hash.cml:20` — `done < rounds`；writes=false，len-bound=false
- `test/cases/para/core/loop_shared_state.cml:13` — `i < 4`；writes=true，len-bound=false
- `test/cases/para/core/plan_counts.cml:9` — `i < n`；writes=true，len-bound=false
- `test/cases/parse/rulings/count_until.cml:9` — `i * i < 1000`；writes=false，len-bound=false
- `test/cases/parse/rulings/count_until.cml:10` — `total <= 100`；writes=false，len-bound=false
- `test/cases/parse/rulings/loop_forms.cml:10` — `i <= n`；writes=false，len-bound=false
- `test/cases/runtime/attempt_in_loop.cml:30` — `i < 4`；writes=false，len-bound=false
- `test/cases/runtime/held_graphs/held_graphs_survive_the_commit.cml:43` — `i < len ( row )`；writes=false，len-bound=true
- `test/cases/runtime/jit_direct_call.cml:17` — `i < n`；writes=false，len-bound=false
- `test/cases/runtime/jit_direct_call.cml:18` — `j < n`；writes=false，len-bound=false
- `test/cases/runtime/jit_direct_call.cml:25` — `i < n`；writes=false，len-bound=false
- `test/cases/runtime/jit_native_rounds.cml:10` — `i < n`；writes=false，len-bound=false
- `test/cases/runtime/jit_native_rounds.cml:11` — `j <= i`；writes=false，len-bound=false
- `test/cases/runtime/jit_native_rounds.cml:31` — `i < n`；writes=false，len-bound=false
- `test/cases/tools/facts/tensors_and_loops.cml:20` — `i < n`；writes=false，len-bound=false
- `test/cases/trans/cml/loop.cml:12` — `i <= n`；writes=false，len-bound=false
- `test/cases/trans/cpp/loop_state_in_place.cml:9` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place.cml:21` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place.cml:25` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place.cml:29` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place.cml:33` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:6` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:10` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:14` — `len ( s . xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:23` — `len ( ps ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:32` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:37` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:41` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:46` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:50` — `len ( xs ) < n`；writes=true，len-bound=true
- `test/cases/trans/cpp/loop_state_in_place_multi.cml:54` — `len ( a ) < n`；writes=true，len-bound=true
- `test/cases/trans/jgir_loop_state_port.cml:17` — `s < n`；writes=false，len-bound=false
- `test/cases/trans/macro/round_budget.cml:7` — `i <= n`；writes=false，len-bound=false
- `test/cases/trans/profile/alloc_step.cml:9` — `i < 8`；writes=false，len-bound=false

### 2.3 五类代表（含应豁免/待核的例子）
1. `src/stdlib/array.cml:107` — `i < len(xs) && !pred(xs[i])`，索引检索、值使用；库内可读性候选，交库 owner 判是否改 `each`+取首/`fold`。
2. `benchmarks/cc/paper-data/macro-reads-config.cml:20` — `i < len(row)`，索引走数组；**CC 读数来源**；若改要重取读数或保留并标注。
3. `benchmarks/rq1/spectral-norm/model.cml:23` — `i < n` 且写外层变量；数值内核、计时敏感；候选但需先确认读数/性能不被迁移改变。
4. `benchmarks/cc/paper-data/training-residual-chain.cml:31` — `l > 0.05 && i < 50`，收敛+上限而非单纯计数器；**待核**，不应套“有限空间”直接改。
5. `test/cases/linear/loops/captures.cml:14` — 嵌套 loop 值测试；**应豁免**，loop 形状就是被测语义。

补充：docs `.cml` 示例另有 `docs/tutorial/examples/05_loops.cml:14`（`i <= 4`，finite value）与 `:10`（`n > 1`，value 但非有限）；root `showcase` 有 25 个 value while（24 个 finite），1 个 discarded；根 `examples` 1 个 finite value。它们不混入 316。

## 3. ② 实现细节 pin

机械候选 **102 条目 / 39 个计划**。分类可重叠，计数为：gir_snapshot 26、scheduler_shape 29、stats_counter 28、gir_text 11、nodes_assert 10、bytecode 6、ordinal 2。`origin` 字符串在 16 个 verify 条目中出现（含调度器 origin，并不全是 GIR 节点）；它们分散在上述候选里。
plan 级 `order` 是运行器排序键，515 个计划有它，未发现把它当断言的地方，故不计入 finding。候选的通用建议：把“精确节点数/计数/渲染文本/调度块形状”改为语义或关系断言；如果必须保留为回归快照，则在 plan/verify 里标明是快照而不是语义。逐条尚未人工裁。

**代表（人工读过的 6 个）**
1. `test/plans/feat/opt/generic.plan.toml:936` `specialize_dim_name_recursion.bounded` — 断言 `stats.nodes === 50`，注释“50, not 48”；节点计数随常量节点/形态变化，属于实现细节。
2. `test/plans/feat/compile/module_imports.plan.toml:539` `imports.d6_rgir_port_names` — `expect_stdout_contains` 钉 `origin=`、`span="2:11-2:17"`、port 元数据；结构/渲染细节。
3. `test/plans/feat/trans/cpp.plan.toml:90` `named_struct_types` — 钉 C++ 输出里的 `lit::record_3`；C++ 变量/字号命名是后端实现细节。
4. `test/plans/feat/opt/defun.plan.toml:7` `defun.fixed_before_opt` — `indirect_calls === 0`、`closures === 0` 是统计字段断言；是否可换成“无值调用”的语义性质，待裁。
5. `test/plans/feat/compile/atomic.plan.toml:234` `atomic.prl_evaluates_the_block_where_it_takes_the_locks` — 钉调度器诊断/文本 `evaluated node by node: it has a loop`（:240）；调度实现细节。
6. `test/plans/feat/mm/graph_space.plan.toml:38` `graph_space.grad_in_a_loop_fvm` — 断言 `fvm_code_bytecodes < 40000`；是预算约束而非精确值，仍属 instruction/bytecode 计数候选。

**全部 102 条（机械）**

- `test/plans/feat/benchmarks/smoke.plan.toml:140` — `benchmarks.rq3.rnn_residual`；bytecode/slot/指令计数
- `test/plans/feat/benchmarks/smoke.plan.toml:149` — `benchmarks.rq3.rnn_residual_one_round`；bytecode/slot/指令计数
- `test/plans/feat/compile/function_value_positions.plan.toml:93` — `partial_application_span`；GIR 文本精确行/片段
- `test/plans/feat/compile/module_imports.plan.toml:539` — `imports.d6_rgir_port_names`；GIR 文本精确行/片段
- `test/plans/feat/compile/numeric_permissions.plan.toml:24` — `graph`；GIR 文本精确行/片段
- `test/plans/feat/compile/numeric_permissions.plan.toml:52` — `graph.inline`；GIR 文本精确行/片段
- `test/plans/feat/compile/pass_call.plan.toml:57` — `jgir_canonical_from_the_word`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/compile/tagged.plan.toml:1391` — `nullable_positions.default_is_a_null_constant`；GIR 文本精确行/片段
- `test/plans/feat/compile/tags.plan.toml:63` — `graph.attrs`；GIR 文本精确行/片段
- `test/plans/feat/compile/tags.plan.toml:269` — `placement.graph`；GIR 文本精确行/片段
- `test/plans/feat/compile/transforms.plan.toml:1034` — `transpose_loop_escape.names_the_value_one_read`；GIR 文本精确行/片段
- `test/plans/feat/compile/transforms.plan.toml:1092` — `transpose_loop_escape.one_value_read_twice_is_one_capture`；GIR 文本精确行/片段
- `test/plans/feat/compile/transforms.plan.toml:3474` — `transpose_loop_condition_reads_state`；GIR 文本精确行/片段
- `test/plans/feat/consistency/comprehension.plan.toml:71` — `comprehension.graph_comprehension`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/comprehension.plan.toml:80` — `comprehension.graph_written_out`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/entering.plan.toml:204` — `entering.graph_implicit`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/entering.plan.toml:214` — `entering.graph_explicit`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/generic_values.plan.toml:62` — `generic_values.graph`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/if_without_else.plan.toml:60` — `if_without_else.graph`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/logical_branch.plan.toml:70` — `logical_branch.graph`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/logical_branch.plan.toml:81` — `logical_branch.graph_is_if`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/narrowing.plan.toml:52` — `narrowing.graph`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/narrowing.plan.toml:63` — `narrowing.graph_is_match`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/consistency/partial_application.plan.toml:73` — `partial_application.graph`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/mm/graph_space.plan.toml:38` — `graph_space.grad_in_a_loop_fvm`；bytecode/slot/指令计数
- `test/plans/feat/modules/module_cache_ownership.plan.toml:7` — `two_units.ownership`；精确节点/结构计数
- `test/plans/feat/modules/module_cache_ownership.plan.toml:91` — `generic_instance.ownership`；精确节点/结构计数
- `test/plans/feat/modules/rename_identity.plan.toml:38` — `rename.env_graph_identity`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/modules/rename_identity.plan.toml:45` — `rename.process_graph_identity`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/modules/tiles.plan.toml:2067` — `placement.shared_callee_is_one_device_unit`；精确节点/结构计数
- `test/plans/feat/opt/algebra_rules.plan.toml:85` — `algebra_rules.agreement.by_cpp`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/algebra_rules.plan.toml:174` — `algebra_rules.divergence.by_cpp`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/budget_bound.plan.toml:14` — `budget_bound.1024`；精确节点/结构计数；计数器精确值
- `test/plans/feat/opt/budget_bound.plan.toml:32` — `budget_bound.2048`；精确节点/结构计数；计数器精确值
- `test/plans/feat/opt/budget_bound.plan.toml:50` — `budget_bound.4096`；精确节点/结构计数；计数器精确值
- `test/plans/feat/opt/camel_passes.plan.toml:42` — `camel_passes.cse.by_cpp`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/camel_passes.plan.toml:87` — `camel_passes.cse_written_variable.by_cpp`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/camel_passes.plan.toml:155` — `camel_passes.dce.by_cpp`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/camel_passes.plan.toml:216` — `camel_passes.fold.by_cpp`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/camel_passes.plan.toml:305` — `camel_passes.fold_fault.by_cpp`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/camel_passes.plan.toml:385` — `camel_passes.fold.constant_budget.by_camel`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/camel_passes.plan.toml:394` — `camel_passes.fold.constant_budget.by_cpp`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/opt/defun.plan.toml:7` — `defun.fixed_before_opt`；计数器精确值；调度器块/轮次/顺序读数
- `test/plans/feat/opt/defun.plan.toml:41` — `defun.higher_order.plain`；调度器块/轮次/顺序读数
- `test/plans/feat/opt/defun.plan.toml:56` — `defun.higher_order.lowered`；计数器精确值；调度器块/轮次/顺序读数
- `test/plans/feat/opt/defun.plan.toml:86` — `defun.captured.lowered`；计数器精确值
- `test/plans/feat/opt/defun.plan.toml:126` — `defun.pipeline_order_free`；调度器块/轮次/顺序读数
- `test/plans/feat/opt/defun.plan.toml:137` — `defun.native_map.kept`；计数器精确值
- `test/plans/feat/opt/defun.plan.toml:160` — `defun.value_tag.plain`；计数器精确值
- `test/plans/feat/opt/defun.plan.toml:179` — `defun.value_tag.tag`；计数器精确值
- `test/plans/feat/opt/defun.plan.toml:212` — `defun.family_shape.by_structure`；计数器精确值
- `test/plans/feat/opt/defun.plan.toml:246` — `defun.closure_dispatch.lowered`；计数器精确值
- `test/plans/feat/opt/defun.plan.toml:282` — `defun.fold_and_dispatch.folded`；计数器精确值
- `test/plans/feat/opt/defun.plan.toml:435` — `defun.stream.pull_lowered`；计数器精确值
- `test/plans/feat/opt/defun.plan.toml:458` — `defun.stream.pull_through_opt`；计数器精确值
- `test/plans/feat/opt/e9.plan.toml:1399` — `reduced.rc04_seed72_within_call_no_pass`；计数器精确值
- `test/plans/feat/opt/e9.plan.toml:1421` — `reduced.rc04_seed72_within_call_inline`；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:834` — `specialize_growing_shape.fold_specialize.bounded`；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:854` — `specialize_growing_shape.more_levels.bounded`；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:936` — `specialize_dim_name_recursion.bounded`；精确节点/结构计数；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:1003` — `specialize_dim_name_grow.no_instance`；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:1128` — `simplify_growth_budget.calls_remain`；精确节点/结构计数；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:1148` — `simplify_growth_budget.parameter_zero`；精确节点/结构计数；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:1166` — `simplify_growth_budget.environment_ignored`；精确节点/结构计数；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:1759` — `simplify_growth_budget.table_is_not_an_owner`；计数器精确值
- `test/plans/feat/opt/generic.plan.toml:1783` — `specialization_survives_the_round.copy_is_reused_in_a_later_round`；计数器精确值
- `test/plans/feat/opt/inline_cycle.plan.toml:112` — `inline_cycle.within_call_no_pass`；计数器精确值
- `test/plans/feat/opt/inline_cycle.plan.toml:131` — `inline_cycle.within_call_fold_then_inline`；计数器精确值
- `test/plans/feat/opt/savepoint.plan.toml:38` — `opt.savepoint.rewrite_and_round`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:537` — `scalar_recursion_inline.prl`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:563` — `scalar_recursion_inline.prl_one_thread`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:586` — `scalar_recursion_inline.prl_eight_threads`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:610` — `scalar_recursion_inline.prl_fanout_all`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:656` — `concurrent_alloc.prl_rounds`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:723` — `concurrent_alloc_fanout.prl`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:773` — `ordered_operators_inline.prl`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:844` — `independent_pair_fork.prl_four_threads`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:878` — `independent_pair_fork.prl_one_thread`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:925` — `map_chunks.prl`；调度器块/轮次/顺序读数
- `test/plans/feat/para/core.plan.toml:951` — `map_chunks.prl_one_worker`；调度器块/轮次/顺序读数
- `test/plans/feat/para/handoff.plan.toml:34` — `shapes.prl_counts`；bytecode/slot/指令计数
- `test/plans/feat/para/handoff.plan.toml:56` — `shapes.prl_off`；bytecode/slot/指令计数
- `test/plans/feat/para/handoff.plan.toml:372` — `grain.one_thread`；调度器块/轮次/顺序读数
- `test/plans/feat/para/handoff.plan.toml:410` — `grain.mask_is_the_process_own`；调度器块/轮次/顺序读数
- `test/plans/feat/para/handoff.plan.toml:440` — `grain.handoff_off`；bytecode/slot/指令计数；调度器块/轮次/顺序读数
- `test/plans/feat/para/prl_handoff_functional.plan.toml:10` — `prl.four_threads_shapes`；调度器块/轮次/顺序读数
- `test/plans/feat/para/prl_stats.plan.toml:4` — `prl.stats_on`；调度器块/轮次/顺序读数
- `test/plans/feat/para/prl_stats.plan.toml:28` — `prl.stats_off`；调度器块/轮次/顺序读数
- `test/plans/feat/runtime/cost_probes.plan.toml:136` — `cost_probes.commit_counts_when_asked`；调度器块/轮次/顺序读数
- `test/plans/feat/runtime/cost_probes_profile.plan.toml:40` — `cost_probes.commit_counts_all_asks_the_whole_program`；调度器块/轮次/顺序读数
- `test/plans/feat/runtime/cost_probes_profile.plan.toml:67` — `cost_probes.commit_counts_tiered_asks_fewer`；调度器块/轮次/顺序读数
- `test/plans/feat/runtime/draft_origin_identity.plan.toml:19` — `runtime.draft_origin_identity.two_drafts_one_number`；GIR 文本精确行/片段
- `test/plans/feat/trans/annotated_dump.plan.toml:7` — `boundaries.agir`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/trans/annotated_dump.plan.toml:25` — `boundaries.argir`；GIR 快照（节点/边/属性形状）
- `test/plans/feat/trans/cpp.plan.toml:90` — `named_struct_types`；C++ 序号/字面量命名
- `test/plans/feat/trans/cpp.plan.toml:642` — `tensor_half`；C++ 序号/字面量命名
- `test/plans/feat/trans/macro.plan.toml:491` — `grad_wrapper_graph`；计数器精确值
- `test/plans/feat/tutorial_examples.plan.toml:334` — `tutorial.examples.13_graph_rgir`；GIR 快照（节点/边/属性形状）
- `test/plans/stress/mm/gc_elder_exhaustion.plan.toml:233` — `gc_elder_exhaustion.nested_map_tf_stress`；调度器块/轮次/顺序读数
- `test/plans/stress/mm/gc_elder_exhaustion.plan.toml:264` — `gc_elder_exhaustion.nested_filter_tf_stress`；调度器块/轮次/顺序读数
- `test/plans/stress/mm/gc_elder_exhaustion.plan.toml:295` — `gc_elder_exhaustion.nested_reduce_tf_stress`；调度器块/轮次/顺序读数
- `test/plans/stress/mm/gc_elder_exhaustion.plan.toml:326` — `gc_elder_exhaustion.nested_foreach_tf_stress`；调度器块/轮次/顺序读数

## 4. ③ 已被取代的语义

依据：`docs/design-principles-log.cn.md:966-970`（12-09 裁决：loop 的值是各轮状态的序列，最终状态用 `fold` 或 `->last`；`yield` 退役；`find`/`race` 退役；loop 序列不含初始状态）。裁决立即生效；`docs/design/release/README.cn.md:9` 说明 release 文档中的未评审稿不推翻已生效裁决。

### 4.1 旧 `find for` / `race for`（确认）
- **57 处代码**，30 个 `test/cases` 文件（find 29、race 28）；加 4 处注释后的 raw 计数为 61（raw 不另计）。落在 **43 个计划条目 / 3 个计划**（comprehension 41、compile/atomic 1、format/core 1）。
- docs 代码块 **5 处 / 3 文件**（见 §4.3）。
- 旧形式仍被计划钉住，包括 plan 名字已改成 `each.*` 的条目；`test/cases/format/each_family.cml` 是 formatter 快照，也仍以旧语法为输入。建议：语法退役后随批次迁移为 `each arrived for ...`/`->first`，并同步计划。

**旧语法 30 文件 / 57 处**
- `test/cases/consistency/comprehension/each_effect_joins.cml:13` — `find for`
- `test/cases/consistency/comprehension/each_effect_joins.cml:14` — `race for`
- `test/cases/consistency/comprehension/find_counts_the_rounds_it_starts.cml:9` — `find for`
- `test/cases/consistency/comprehension/find_early_stop_and_full_walk.cml:13` — `find for`
- `test/cases/consistency/comprehension/find_early_stop_and_full_walk.cml:14` — `find for`
- `test/cases/consistency/comprehension/find_fault_propagates.cml:21` — `find for`
- `test/cases/consistency/comprehension/find_for_one_or_none.cml:4` — `find for`
- `test/cases/consistency/comprehension/find_for_one_or_none.cml:5` — `find for`
- `test/cases/consistency/comprehension/find_over_a_round_that_prints_and_marks.cml:8` — `find for`
- `test/cases/consistency/comprehension/find_over_map.cml:4` — `find for`
- `test/cases/consistency/comprehension/find_over_map.cml:5` — `find for`
- `test/cases/consistency/comprehension/find_over_map.cml:6` — `find for`
- `test/cases/consistency/comprehension/find_over_nested_each.cml:8` — `find for`
- `test/cases/consistency/comprehension/find_over_string.cml:4` — `find for`
- `test/cases/consistency/comprehension/find_over_string.cml:5` — `find for`
- `test/cases/consistency/comprehension/find_over_string.cml:6` — `find for`
- `test/cases/consistency/comprehension/find_round_runs_its_nested_each.cml:9` — `find for`
- `test/cases/consistency/comprehension/find_runs_every_round.cml:9` — `find for`
- `test/cases/consistency/comprehension/find_zero_is_a_value.cml:9` — `find for`
- `test/cases/consistency/comprehension/find_zero_is_a_value.cml:11` — `find for`
- `test/cases/consistency/comprehension/find_zero_is_a_value.cml:13` — `find for`
- `test/cases/consistency/comprehension/find_zero_is_a_value.cml:16` — `find for`
- `test/cases/consistency/comprehension/find_zero_is_a_value.cml:19` — `find for`
- `test/cases/consistency/comprehension/find_zero_is_a_value.cml:22` — `race for`
- `test/cases/consistency/comprehension/find_zero_is_a_value.cml:24` — `find for`
- `test/cases/consistency/comprehension/race_counts_the_rounds_it_starts.cml:10` — `race for`
- `test/cases/consistency/comprehension/race_early_stop_and_full_walk.cml:5` — `race for`
- `test/cases/consistency/comprehension/race_early_stop_and_full_walk.cml:7` — `race for`
- `test/cases/consistency/comprehension/race_error_value_is_a_value.cml:29` — `race for`
- `test/cases/consistency/comprehension/race_error_value_is_a_value.cml:30` — `race for`
- `test/cases/consistency/comprehension/race_fastest_takes_the_fast_arm.cml:25` — `race for`
- `test/cases/consistency/comprehension/race_for_fastest_node.cml:4` — `race for`
- `test/cases/consistency/comprehension/race_non_null_arm_wins.cml:20` — `find for`
- `test/cases/consistency/comprehension/race_non_null_arm_wins.cml:24` — `find for`
- `test/cases/consistency/comprehension/race_non_null_arm_wins.cml:28` — `race for`
- `test/cases/consistency/comprehension/race_non_null_arm_wins.cml:29` — `race for`
- `test/cases/consistency/comprehension/race_non_null_arm_wins.cml:30` — `race for`
- `test/cases/consistency/comprehension/race_over_map.cml:12` — `race for`
- `test/cases/consistency/comprehension/race_over_map.cml:13` — `race for`
- `test/cases/consistency/comprehension/race_over_map.cml:14` — `race for`
- `test/cases/consistency/comprehension/race_over_string.cml:13` — `race for`
- `test/cases/consistency/comprehension/race_over_string.cml:14` — `race for`
- `test/cases/consistency/comprehension/race_over_string.cml:15` — `race for`
- `test/cases/consistency/comprehension/race_reports_a_fault_before_the_winner.cml:26` — `race for`
- `test/cases/consistency/comprehension/race_reports_the_fault_before_the_winner_not_the_lowest_round.cml:22` — `race for`
- `test/cases/consistency/comprehension/race_settlement.cml:24` — `race for`
- `test/cases/consistency/comprehension/race_settlement.cml:25` — `race for`
- `test/cases/consistency/comprehension/race_settlement.cml:26` — `race for`
- `test/cases/consistency/comprehension/race_with_a_function_value_arm_answers_every_call.cml:28` — `race for`
- `test/cases/consistency/comprehension/race_with_a_function_value_arm_stays_an_each.cml:24` — `race for`
- `test/cases/consistency/comprehension/race_with_a_recursive_arm_is_an_each.cml:19` — `race for`
- `test/cases/consistency/comprehension/race_with_direct_arms_answers_every_call.cml:18` — `race for`
- `test/cases/consistency/comprehension/range_rounds.cml:13` — `find for`
- `test/cases/effects/err_atomic_unknown_footprint.cml:4` — `find for`
- `test/cases/format/each_family.cml:3` — `find for`
- `test/cases/format/each_family.cml:4` — `race for`
- `test/cases/format/each_family.cml:6` — `find for`

**引用旧语法用例的 43 个计划条目**
- `test/plans/feat/compile/atomic.plan.toml:153` — `atomic.unknown_footprint_is_refused`（`test/cases/effects/err_atomic_unknown_footprint.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:248` — `each.find_gives_one_or_none`（`test/cases/consistency/comprehension/find_for_one_or_none.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:258` — `each.find_gives_one_or_none.fvm`（`test/cases/consistency/comprehension/find_for_one_or_none.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:268` — `each.race_is_one_each_with_the_fastest_join`（`test/cases/consistency/comprehension/race_for_fastest_node.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:278` — `each.race_reports_a_fault_before_the_winner`（`test/cases/consistency/comprehension/race_reports_a_fault_before_the_winner.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:290` — `each.race_reports_a_fault_before_the_winner.fvm`（`test/cases/consistency/comprehension/race_reports_a_fault_before_the_winner.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:303` — `each.race_reports_the_fault_before_the_winner_not_the_lowest_round.parallel`（`test/cases/consistency/comprehension/race_reports_the_fault_before_the_winner_not_the_lowest_round.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:476` — `each.a_zero_is_a_value`（`test/cases/consistency/comprehension/find_zero_is_a_value.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:492` — `each.effectful_rounds_value_follows_the_join`（`test/cases/consistency/comprehension/each_effect_joins.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:534` — `each.range_rounds_are_walked`（`test/cases/consistency/comprehension/range_rounds.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:571` — `each.race_fastest_takes_the_fast_arm`（`test/cases/consistency/comprehension/race_fastest_takes_the_fast_arm.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:595` — `each.race_fastest_falls_back_to_first_on_one_thread`（`test/cases/consistency/comprehension/race_fastest_takes_the_fast_arm.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:621` — `each.race_with_a_recursive_arm_is_an_each`（`test/cases/consistency/comprehension/race_with_a_recursive_arm_is_an_each.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:637` — `each.race_with_a_recursive_arm_takes_the_fast_arm_at_eight_threads`（`test/cases/consistency/comprehension/race_with_a_recursive_arm_is_an_each.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:660` — `each.race_with_a_recursive_arm_falls_back_to_first_on_one_thread`（`test/cases/consistency/comprehension/race_with_a_recursive_arm_is_an_each.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:684` — `each.race_with_a_function_value_arm_stays_an_each`（`test/cases/consistency/comprehension/race_with_a_function_value_arm_stays_an_each.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:698` — `each.race_with_a_function_value_arm_takes_one_of_the_arms`（`test/cases/consistency/comprehension/race_with_a_function_value_arm_stays_an_each.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:722` — `each.race_answers_the_non_null_arm`（`test/cases/consistency/comprehension/race_non_null_arm_wins.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:876` — `find.over_string`（`test/cases/consistency/comprehension/find_over_string.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:893` — `find.over_map`（`test/cases/consistency/comprehension/find_over_map.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:907` — `race.over_map`（`test/cases/consistency/comprehension/race_over_map.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:926` — `race.over_string`（`test/cases/consistency/comprehension/race_over_string.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:944` — `race.settlement`（`test/cases/consistency/comprehension/race_settlement.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:959` — `find.fault_propagates`（`test/cases/consistency/comprehension/find_fault_propagates.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:974` — `find.early_stop_is_counted`（`test/cases/consistency/comprehension/find_early_stop_and_full_walk.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1031` — `race.early_stop_is_counted`（`test/cases/consistency/comprehension/race_early_stop_and_full_walk.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1134` — `each.race_an_error_value_is_a_value`（`test/cases/consistency/comprehension/race_error_value_is_a_value.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1148` — `each.race_an_error_value_is_a_value.parallel`（`test/cases/consistency/comprehension/race_error_value_is_a_value.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1188` — `each.find_counts_the_rounds_it_starts`（`test/cases/consistency/comprehension/find_counts_the_rounds_it_starts.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1202` — `each.find_counts_the_rounds_it_starts.parallel`（`test/cases/consistency/comprehension/find_counts_the_rounds_it_starts.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1244` — `each.race_counts_the_rounds_it_starts`（`test/cases/consistency/comprehension/race_counts_the_rounds_it_starts.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1258` — `each.race_counts_the_rounds_it_starts.parallel`（`test/cases/consistency/comprehension/race_counts_the_rounds_it_starts.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1303` — `each.find_runs_every_round`（`test/cases/consistency/comprehension/find_runs_every_round.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1344` — `each.linear_way_on_one_worker`（`test/cases/consistency/comprehension/find_counts_the_rounds_it_starts.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1374` — `each.race_with_a_function_value_arm_answers_every_call`（`test/cases/consistency/comprehension/race_with_a_function_value_arm_answers_every_call.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1397` — `each.race_with_a_function_value_arm_answers_on_one_thread`（`test/cases/consistency/comprehension/race_with_a_function_value_arm_answers_every_call.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1419` — `each.race_with_direct_arms_answers_every_call`（`test/cases/consistency/comprehension/race_with_direct_arms_answers_every_call.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1470` — `each.nested_repetition_in_a_find_round`（`test/cases/consistency/comprehension/find_round_runs_its_nested_each.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1483` — `each.nested_repetition_in_a_find_round.one_thread`（`test/cases/consistency/comprehension/find_round_runs_its_nested_each.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1495` — `each.nested_repetition_in_a_find_round.graph`（`test/cases/consistency/comprehension/find_round_runs_its_nested_each.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1549` — `each.find_around_a_round_that_prints_and_marks`（`test/cases/consistency/comprehension/find_over_a_round_that_prints_and_marks.cml`）
- `test/plans/feat/consistency/comprehension.plan.toml:1572` — `each.find_around_a_round_that_repeats`（`test/cases/consistency/comprehension/find_over_nested_each.cml`）
- `test/plans/feat/format/core.plan.toml:351` — `format.each_family_snapshot`（`test/cases/format/each_family.cml`）

**代表**
1. `test/cases/consistency/comprehension/find_zero_is_a_value.cml` — 7 处旧 `find for`；计划 `test/plans/feat/consistency/comprehension.plan.toml:476` 已是 `each.a_zero_is_a_value`，测试内容仍在钉旧语法。
2. `test/cases/consistency/comprehension/race_non_null_arm_wins.cml` — 5 处旧 `race for`；计划 `comprehension.plan.toml:722`。
3. `test/cases/format/each_family.cml` — 3 处旧语法，formatter 快照；计划 `test/plans/feat/format/core.plan.toml:351`。
4. `test/cases/effects/err_atomic_unknown_footprint.cml` — 旧 `find for` 在 atomic 错误用例中；计划 `test/plans/feat/compile/atomic.plan.toml:153`。
5. `docs/diagnostics.md:9555` — 旧 `find for round in [0] do atomic` 示例；文档示例也须随迁移更新。

### 4.2 旧 loop 值 / 旧 step / yield
- **loop 值**：确认 1 处 old 说法：`test/plans/feat/linear/loops.plan.toml:190` `loops.effects` 的 desc 说“sync 函数里 loop 返回 last state”。
  - 待核 5 处：`test/cases/parse/constructs/static_loop.cml:5`、`test/cases/compile/static_expansion/static_loop.cml:4` 的 static loop “value is the last state”（compile-time 展开是否仍按此语义，需语言 owner 定）；`test/plans/feat/modules/autodiff_library_reverse.plan.toml:847` 的“its last state, the sequence it leaves read by `->last`”措辞（实际已承认 sequence，疑似旧措辞）；`test/cases/modules/autodiff/loop_grad_closure_in_body.cml:11` 注释“loop’s value is 6”与 `test/cases/linear/loops/compiled_native.cml:14` 注释“value is the first state”（两处用例代码已用 `->last`/`len(states)`，但措辞是否只指末值需确认）。
- **yield**：test/cases/benchmarks/src/stdlib/docs `.cml` 的代码为 0；root `showcase/s1-stream-fib/fib.cml:18` 仍在真实代码使用 `yield`（注释 :4-8 也描述旧语义），超出主口径但需处理。thunk 代码为 0。
- **旧 step 协议**：代码 0 处；5 个计划 desc 提到“step function”（`stream.plan.toml:770,813,1157`、`transforms.plan.toml:1259`、`fvm_nvm_agree.plan.toml:112`），均待核，未确认仍钉旧协议。
- 说明：`yield`、`thunk` 作为普通英文动词/概念出现在计划 desc 里，不等于旧语法；本报告只计代码与旧协议表述。

### 4.3 文档冲突（不是测试 pin；应单独走文档批）
- 设计原则：`docs/design-principles.cn.md:220`（旧 `find for`/`race for` 语义）、`:227`（`find`/`first_of`）、`:293`（“整个循环的值是最终状态”）、`:307`（LOOP 输出“最终状态”）。
- 重复/图模型：`docs/design/release/structures/README.cn.md:24`（loop 值是最终状态）、`docs/design/release/graph-model/model.cn.md:98`（LOOP 输出最终状态）；`docs/design/release/structures/repetition.cn.md:59-60` 仍是旧 `find/race` 代码，而同文件 :81 已写新 loop 序列语义，文件内部不一致。
- 语言/说明文档：`docs/language/02_lexical.md:107-108` 仍列 `find for`/`race for` 关键字；`docs/design/repetition/README.cn.md:62-63` 仍是旧代码；`docs/diagnostics.md:9555` 旧示例。
- docs 代码块旧 `find/race` 5 处：
  - `docs/diagnostics.md:9555` — `find for`（`find for round in [0] do atomic {`）
  - `docs/design/repetition/README.cn.md:62` — `find for`（`let hit  = find for x in xs if p(x) do x`）
  - `docs/design/repetition/README.cn.md:63` — `race for`（`let fast = race for m in models do ask(m, q)`）
  - `docs/design/release/structures/repetition.cn.md:59` — `find for`（`let hit  = find for x in xs if p(x)`）
  - `docs/design/release/structures/repetition.cn.md:60` — `race for`（`let fast = race for m in models do ask(m, q)`）
- 建议：以 `design-principles-log` 为准更新设计原则/重复/图模型/语言参考/诊断文档；教程/文档示例中的旧语义与 `showcase` 的 `yield` 单列。不要把旧文档当作迁移参考。

## 5. ④ 不可能红

严格结论：**0 条确认**。检查了：
- 字面恒真/自我比较/恒真 lambda/`len>=0` 等模式：没有命中；`PASS` 型工具用例的 PASS 由被调 selftest 生成，不能据此判恒真。
- 接受集合：所有含 `allowed` 的 verify 集合逐个看过，当前 `each.race_*` 的允许值是两个合法胜者（函数值臂/数字臂）或单个预期值，没有“声称拒绝却在允许集里”的值；相关条目已有单线程/八线程和调度行检查，本轮复读未见允许集问题。
- 反例/边界：`handoff.shapes`、`independent_pair_fork`、`plan_counts`、`fusion_group.profile`、`impl.*` 等在 verify 中 `if (!counted) return` / `if (refused) return`；在 Release 上统计行不存在时，desc 声称的计数/调度断言被跳过。它们仍会检查输出/退出码，**不是整条恒真**，故列为“④ 边界（32 条，descs 提到 profile/stats/计数且未限制 build）”。另有 2 条 `grain.four_threads`/`grain.eight_threads` 用外部 verify 同样 `if (!counted) return`，不在这 32 条机械口径内。
- 结论：无严格 ④ 缺陷；改动建议是把这 32 条里真正要钉计数的条目加 `build=["profile"]`（或 desc 明写“Release 不查计数”），否则不要把它们当 Release 覆盖。

**④ 边界 32 条（待核；与 ⑤ 有 5 条重叠）**
- `test/plans/feat/compile/impl.plan.toml:156` — `impl.agreement.paths`；In the run that printed equal values, `std::profile` counts four calls of the kernel's `test_support:op/impl_agreement_a
- `test/plans/feat/compile/impl.plan.toml:272` — `impl.cross_module.paths`；The direct cross-module call runs the kernel once and the retained body zero times: `std::profile` counts one `std:op/ad
- `test/plans/feat/compile/impl.plan.toml:329` — `impl.cross_module.disagreement.paths`；The profile of the cross-module disagreement: the wrong kernel runs once, on the direct call, and the body path reached 
- `test/plans/feat/compile/impl.plan.toml:388` — `impl.disagreement.paths`；The same profile check applied to the wrong kernel: one `test_support:op/impl_disagreement_compile_sub_l` call is the ke
- `test/plans/feat/compile/impl.plan.toml:603` — `impl.generic_executor.paths`；In that run `std::profile` counts the kernel path and the body path of `add` apart: one `std:op/add_l` (the `int` instan
- `test/plans/feat/compile/impl.plan.toml:651` — `impl.kernel_arms.paths`；The same run under `std::profile`: which executor each instance chose is the counts. One `test_support:op/impl_kernel_ar
- `test/plans/feat/compile/impl.plan.toml:767` — `impl.when_arms_disjoint.paths`；The same run under `std::profile`: each arm is the executor of its own element type and of no other. `test_support:op/wh
- `test/plans/feat/linear/var_reference.plan.toml:3448` — `inplace_write_then_read`；An element write on a var whose value is a program constant, and a read after it: nothing that can keep the value reads 
- `test/plans/feat/modules/array_merge_kernels.plan.toml:21` — `array_merge_kernels.paths`；In that run `std::profile` counts each element type's own kernel apart: `merge_sorted` runs the kernel of `i32` six time
- `test/plans/feat/modules/fusion_group.plan.toml:72` — `fusion_group.profile.fused`；The node VM ran the group as one pass: the operator table has the forward divide and neither the multiply nor the neg of
- `test/plans/feat/modules/fusion_group.plan.toml:128` — `fusion_group.profile.shared`；When the numerator is differentiated the three-node group declines (the gradient struct reads the divide's result) but t
- `test/plans/feat/modules/fusion_group.plan.toml:155` — `fusion_group.profile.shared.fallback`；The bytecode VM has no kernel for the group, so the same declared nodes run as the program says: the operator table show
- `test/plans/feat/para/core.plan.toml:537` — `scalar_recursion_inline.prl`；A scalar recursion is not a special case: `fib` and the mutual `ways`/`steps` make two calls with no path between them a
- `test/plans/feat/para/core.plan.toml:563` — `scalar_recursion_inline.prl_one_thread`；The same program with one worker: no task graph is built at all, because a reservation asks for a worker that is not the
- `test/plans/feat/para/core.plan.toml:586` — `scalar_recursion_inline.prl_eight_threads`；The same program with eight workers: the rule asks the pool and the pool answers 8, so the count of task graphs is posit
- `test/plans/feat/para/core.plan.toml:656` — `concurrent_alloc.prl_rounds`；A repetition's rounds are its own work: the twelve rounds of the `each` are handed to the pool in more than one block, s
- `test/plans/feat/para/core.plan.toml:773` — `ordered_operators_inline.prl`；reduce over 2000 elements and foreach over 5 are ordered: step i waits for step i - 1, so the steps do not overlap. This
- `test/plans/feat/para/core.plan.toml:844` — `independent_pair_fork.prl_four_threads`；fib(20) + fib(21) in one expression: two calls with no value between them, so the plan puts them in different chains and
- `test/plans/feat/para/core.plan.toml:878` — `independent_pair_fork.prl_one_thread`；The same two independent calls with one worker: the plan is unchanged and the work is still independent, but no worker i
- `test/plans/feat/para/handoff.plan.toml:34` — `shapes.prl_counts`；Under std::prl the serial graphs of the program did run as bytecode, on more than one thread: the statistics line of the
- `test/plans/feat/para/handoff.plan.toml:372` — `grain.one_thread`；The same reading at one worker. A pool of one has no thread that is not the caller, so the reservation can never hold: e
- `test/plans/feat/para/handoff.plan.toml:410` — `grain.mask_is_the_process_own`；The width reading is the case's own, taken from the process rather than inferred from outside it. The entry declares `co
- `test/plans/feat/para/plan_counts.plan.toml:10` — `asks_stay_flat.tiny`；Checks an operator called 10 times costs the same number of execution-plan asks as one called 1000 times, and prints bot
- `test/plans/feat/para/plan_counts.plan.toml:39` — `asks_stay_flat.large`；Checks the same program at 1000 calls asks the store for the plan the same number of times as at 10, and prints both cou
- `test/plans/feat/para/prl_handoff_functional.plan.toml:10` — `prl.four_threads_shapes`；The handoff shapes on four threads, with the run's own account of the granularity rule: `std::prl stats=true` writes one
- `test/plans/feat/para/prl_stats.plan.toml:4` — `prl.stats_on`；`std::prl stats=true` says, on one line of stderr, how many scopes of the run reached the granularity question, how many
- `test/plans/feat/runtime/cost_probes.plan.toml:65` — `cost_probes.timer_rows_fvm`；Under std::fvm the report has a phases line for the plans computed and one for the graph versions compiled to bytecode, 
- `test/plans/feat/runtime/cost_probes.plan.toml:91` — `cost_probes.timer_rows_nvm`；Under std::nvm the plan phase is there and the bytecode phase is not: the node interpreter compiles nothing.
- `test/plans/stress/mm/gc_elder_exhaustion.plan.toml:233` — `gc_elder_exhaustion.nested_map_tf_stress`；A table built by a map inside a map element, 48 times over, with a verified major collection at every safepoint the sche
- `test/plans/stress/mm/gc_elder_exhaustion.plan.toml:264` — `gc_elder_exhaustion.nested_filter_tf_stress`；filter nested with map both ways, the element functions building rows, 12 times over, with a verified major collection a
- `test/plans/stress/mm/gc_elder_exhaustion.plan.toml:295` — `gc_elder_exhaustion.nested_reduce_tf_stress`；reduce nested with map both ways, one accumulator being an array rebuilt at every step, 12 times over, with a verified m
- `test/plans/stress/mm/gc_elder_exhaustion.plan.toml:326` — `gc_elder_exhaustion.nested_foreach_tf_stress`；foreach nested with map both ways, the bodies building rows and appending to captured variables, 12 times over, with a v

**代表（边界，不是确认 ④）**
1. `test/plans/feat/para/handoff.plan.toml:34` `shapes.prl_counts` — profile 统计被跳过。
2. `test/plans/feat/para/core.plan.toml:844` `independent_pair_fork.prl_four_threads` — `taken/task_graphs` 仅在 counted 时查。
3. `test/plans/feat/para/plan_counts.plan.toml:10` `asks_stay_flat.tiny` — counted 才查 asks/hits。
4. `test/plans/feat/modules/fusion_group.plan.toml:72` `fusion_group.profile.fused` — 名字带 profile，但无 `build`，Release 静默跳过。
5. `test/plans/feat/compile/impl.plan.toml:156` `impl.agreement.paths` — `std::profile` 计数断言，无 build 限制。

## 6. ⑤ desc 与实际检查不符

确认 **10 条**（另 1 条判据藏在用例退出码，不按缺陷计）。

| 位置 | 条目 | 问题 |
|---|---|---|
| `test/plans/feat/para/core.plan.toml:420` | `arm_reads_outer_value.opt_prl_t1` | desc 说单 worker 的任务顺序与线性序不同；verify 只断言输出 1010 与 9，未读顺序/调度读数 |
| `test/plans/feat/para/core.plan.toml:513` | `recursion_too_deep.prl_evaluator` | desc 说 depth(1000) 之后什么都没有；expect_stdout_contains 只查含 1000，未查无后续输出 |
| `test/plans/feat/para/core.plan.toml:1233` | `map_effects_reach_every_round.four_threads` | desc 说轮次分块、无固定顺序；断言仅 exact stdout，未查调度顺序/块 |
| `test/plans/feat/para/plan_counts.plan.toml:10` | `asks_stay_flat.tiny` | desc 说与 1000 次比较、打印两数；本条目只断言 asks<=2、hits>=10，无跨条目比较 |
| `test/plans/feat/para/plan_counts.plan.toml:39` | `asks_stay_flat.large` | desc 说与 10 次相同；单条只 asks<=2，失败语还写“loop did not run 1000 rounds”而判据是 hits>10 |
| `test/plans/feat/linear/loops.plan.toml:190` | `loops.effects` | desc 说 loop 在 sync 函数返回 last state；用例实际用 ->last 取序列最后一项（新语义） |
| `test/plans/feat/para/handoff.plan.toml:34` | `shapes.prl_counts` | desc 说统计行显示 graphs/bytecodes/calls/interpreters；verify 在 refused 时 return，Release 不写统计行⇒计数断言跳过；无 build=["profile"] |
| `test/plans/feat/para/handoff.plan.toml:56` | `shapes.prl_off` | desc 说 off 统计行与输出相同；verify 只查 off 与 refused 二选一，Release 时返回前只留一项；无 build=["profile"] |
| `test/plans/feat/para/core.plan.toml:844` | `independent_pair_fork.prl_four_threads` | desc 说 taken>=1、task_graphs>=1；verify 在 !counted 时 return；Release 跳过；无 build=["profile"] |
| `test/plans/feat/para/core.plan.toml:878` | `independent_pair_fork.prl_one_thread` | desc 说 taken=0、in_place=asked；verify 在 !counted 时 return；Release 跳过；无 build=["profile"] |

- 代表：`arm_reads_outer_value.opt_prl_t1`（desc 说顺序不同，verify 只看两个输出值）；`recursion_too_deep.prl_evaluator`（desc 说“nothing after”，只查 contains 1000）；`map_effects_reach_every_round.four_threads`（desc 说调度块/无固定顺序，断言只有 exact stdout）；`asks_stay_flat.tiny/.large`（desc 说跨 10/1000 次相等，两个条目各只查自己的阈值，无跨条目比较）；`loops.effects`（desc 还是旧最后状态，实际用 `->last`）。
- Release 条件跳过 4 条（`handoff.shapes.prl_counts/.prl_off`、`independent_pair_fork.*`）的 desc 没有 profile/Release 限制；建议按 ④ 的做法加 build 或在 desc 说明。
- 读到但**不计**为 ⑤ 的项：`keep_keeps_every_round` 的 count 被折进 `total` 的高位，已由用例/计划语义覆盖（上一轮已撤回）；`unordered_foreach_timing.prl` 的 1.4 s 阈值由用例退出码 0/1 检查，plan 看不见但不是漏检，建议在 desc 说明；`test/plans/feat/compile/copy_identity.plan.toml` 的 desc 已如实说“不声称名字组/未解析组的存在”；`concurrent_recursion.prl`/`sync_order_with_tasks.prl` 的 desc 与断言（含 8/8、met=2）相符。
- 还有一处待核：`test/plans/feat/modules/autodiff_library_reverse.plan.toml:847` 的“last state, the sequence”措辞，见 §4.2。

## 7. ⑥ 重复 / 近重复程序

方法：去注释、空白后做精确文本组；对 benchmarks 239 个 `.cml` 再把数字/字符串替换为占位符、按 token 序列相似度 ≥0.82 聚类（91 对，35 组）。精确组扫描 5350 个 `.cml`（含 docs/examples/showcase 补充）；若只算主口径+docs（去掉 examples/showcase）则为 70 组。近重复只扫 benchmarks，未扫 test/cases（待核）。

分类与建议：**A** 真重复/可合并候选（6 组/13 文件）：删除或参数化副本，或选一份 canonical；**B-CC读数来源** 保留并标 CC 读数来源；**B-CC读数** 保留（读数快照）；**B-变体** 有意变体/探针，保留并注明；**B-跨源** 保留并说明跨源；**C-路径夹具** 路径就是输入，保留；**D-教程副本** 可保留/合并并注明；**E-生成副本** 若钉不同 pass 保留，否则清理；**F-小夹具** ≤7 行最小程序，保留。

### 7.1 真重复候选 A（6 组 / 13 文件）
- `benchmarks/gru/model.cml` = `benchmarks/gru_big/model.cml` — 完全相同（142 行）；建议保留一份，用计划 args 区分规模，或删除 `_big` 副本。
- `benchmarks/lenet/model.cml` = `benchmarks/lenet_big/model.cml` — 完全相同（122 行）。
- `benchmarks/mlp/model.cml` = `benchmarks/mlp_big/model.cml` — 完全相同（111 行）。
- `benchmarks/transformer4/model.cml`、`benchmarks/transformer/model.cml`、`benchmarks/transformer_big/model.cml` — 近重复最佳 1.0；建议确认是否仅规模参数不同，合并为一份或注明。（复核：`transformer`/`transformer_big` 只差 `heads=4`/`8`，要参数化；`transformer4` 是四 block 独立模型，保留）
- `src/stdlib/autodiff.cml` = `src/stdlib/para.cml` — 59 行完全相同；两份 stdlib 模块同文很可疑，需库 owner 确认是共享实现还是重复源文件，不能由测试审计直接合并。（复核：**误报**——两份去注释后都是空模块，只含注释；都留、不并，`autodiff` 被 537 个文件 import）
- `test/cases/consistency/comprehension/race_with_a_function_value_arm_answers_every_call.cml` = `..._stays_an_each.cml` — 同一程序用于两条计划（32 行）；计划区别在配置，建议共享一个 case 或明确第二个只为不同核对。

**复核（task-63 只读清单）**：G1–G3 两份同字节（gru/gru_big 157 行、lenet/lenet_big 135、mlp/mlp_big 124；删 _big 源目录需 enchmarks/common/configs.py 的 name→canonical 映射，enchmarks/common/models.py 的 GRU_BIG 权重/尺寸不随源合并走）；G4 不是三合一（见上）；G5 是误报（见上）；**G6 实为 4 条计划条目**（1 线程/8 线程两对都在 comprehension.plan.toml），canonical=..._stays_an_each，删 ..._answers_every_call，4 条条目全留、只把 :1377/:1400 的 case 指到 canonical，docsgen 两处引用保留。批 D（task-73）据此做 G6+G1–G4，待 1412 批 3 落尖。

### 7.2 精确组（71 组 / 160 文件，按类）
- **F-小夹具** — `test/cases/effects/err_inferred_not_pure.cml`；`docs/tutorial/examples/10_pure_callback_wrong.cml`
- **F-小夹具** — `test/cases/mm/blocks.cml`；`test/cases/compile/type_array/selftest.cml`；`test/cases/runtime/draft_erase_unread/refusal_keeps_the_set.cml`；`test/cases/runtime/draft_node_owner/owner_after_the_graph.cml`；`test/cases/runtime/draft_origin_identity/two_drafts_one_number.cml`；`test/cases/runtime/edit_record/a_program.cml`
- **F-小夹具** — `test/cases/para/prl_scheduler.cml`；`test/cases/mm/gc/gc_prl_scheduler.cml`
- **F-小夹具** — `test/cases/parse/fib10_pipeline.cml`；`test/cases/mm/gc/gc_fib10.cml`
- **F-小夹具** — `test/cases/runtime/imports_nothing.cml`；`test/cases/feat/exec/work_pool.cml`；`test/cases/modules/graph_pass/typed_target.cml`
- **F-小夹具** — `test/cases/compile/check/lexical_error.cml`；`test/cases/compile/diag_render/lexical_illegal_character.cml`
- **F-小夹具** — `test/cases/compile/diag_json/div_zero.cml`；`test/cases/compile/diag_render/runtime_division.cml`
- **F-小夹具** — `test/cases/compile/diag_options/warning.cml`；`test/cases/compile/var/unused_assigned_value.cml`
- **F-小夹具** — `test/cases/compile/diag_render/syntax_missing_initializer.cml`；`test/cases/parse/syntax/missing_initializer.cml`
- **F-小夹具** — `test/cases/compile/fstring/empty_comment_interpolation.cml`；`test/cases/compile/fstring/empty_interpolation.cml`
- **F-小夹具** — `test/cases/compile/generics/err_head_param_twice.cml`；`test/cases/compile/generic_head/err_duplicate_head_param.cml`
- **F-小夹具** — `test/cases/compile/module_cache_readback/lib.cml`；`test/cases/modules/module_cache/lib.cml`
- **F-小夹具** — `test/cases/compile/module_cache_readback/main.cml`；`test/cases/modules/module_cache/main.cml`
- **C-路径夹具** — `test/cases/compile/module_operators/alias_gen.cml`；`test/cases/compile/module_operators/anon_gen.cml`；`test/cases/compile/module_operators/pair_gen.cml`；`test/cases/compile/module_operators/two_gen.cml`
- **F-小夹具** — `test/cases/compile/rulesets/declared_rules_are_indexed_plain.cml`；`test/cases/compile/rulesets/rulesets.declared_rules_are_indexed.cml`
- **F-小夹具** — `test/cases/compile/rulesets/rulesets_signature_interned.cml`；`test/cases/compile/rulesets/rule_heads_twice_is_idempotent.cml`
- **B-跨源** — `test/cases/compile/transforms/vmap_n2_batch_vs_loop.cml`；`benchmarks/rq3/n2/n2_branch_arms_differ.cml`
- **F-小夹具** — `test/cases/compile/unused_values/pure_sync.cml`；`test/cases/consistency/new_values/unused_operator.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/importer_scope/graph.cml`；`test/cases/compile/module_imports/import_order/stdlib_shadow/graph.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/import_order/entry/main_deep.cml`；`test/cases/compile/module_imports/import_order/entry/main_deep_include.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/import_order/entry/main_lib.cml`；`test/cases/compile/module_imports/import_order/relative_name/main_lib.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/import_order/entry/deep/helper.cml`；`test/cases/compile/module_imports/import_order/entry/sub/helper.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/import_order/roots_trap/roots/one/pkg/helper.cml`；`test/cases/compile/module_imports/import_order/roots_trap/roots/two/pkg/helper.cml`；`test/cases/compile/module_imports/import_order/two/a/one.cml`；`test/cases/compile/module_imports/import_order/two/b/one.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/import_order/roots_trap/roots/one/pkg/lib.cml`；`test/cases/compile/module_imports/import_order/two/a/lib.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/import_order/roots_trap/roots/two/pkg/lib.cml`；`test/cases/compile/module_imports/import_order/two/b/lib.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/include_path/prog/local_wins.cml`；`test/cases/compile/module_imports/include_path/prog_root/root_wins.cml`
- **C-路径夹具** — `test/cases/compile/module_imports/include_path/roots/one/alpha.cml`；`test/cases/compile/module_imports/include_path/roots/one/order.cml`
- **A** — `test/cases/consistency/comprehension/race_with_a_function_value_arm_answers_every_call.cml`；`test/cases/consistency/comprehension/race_with_a_function_value_arm_stays_an_each.cml`
- **F-小夹具** — `test/cases/consistency/values/effect_not_used.cml`；`docs/tutorial/examples/06_callee_decides.cml`
- **F-小夹具** — `test/cases/format/tags/tag_above_doc_comment.cml`；`test/cases/format/tags/tag_below_doc_comment.cml`
- **F-小夹具** — `test/cases/gpu/nofallback/supported.cml`；`test/cases/modules/tiles/scope_calls_once.cml`
- **F-小夹具** — `test/cases/linear/loops/macro.cml`；`test/cases/trans/macro/round_budget.cml`
- **F-小夹具** — `test/cases/linear/loops/space_several_sequences.cml`；`test/cases/parse/constructs/loop_for_a_tuple_pattern.cml`
- **F-小夹具** — `test/cases/linear/nvm/hello.cml`；`docs/tutorial/examples/01_hello.cml`
- **F-小夹具** — `test/cases/mm/gc/contexts.cml`；`test/cases/mm/gc/context_lifetime.cml`
- **F-小夹具** — `test/cases/mm/writings/empty.cml`；`test/cases/modules/install_diag/hello.cml`
- **B-跨源** — `test/cases/modules/autodiff/library_local_tensor_start.cml`；`benchmarks/rq3/autodiff/local_tensor_literal_argument.cml`
- **F-小夹具** — `test/cases/modules/definitions/check.cml`；`test/cases/modules/definitions/identity.cml`
- **F-小夹具** — `test/cases/modules/dpack/dpack_old_rank.cml`；`test/cases/modules/dpack5/dpack3_rank.cml`
- **F-小夹具** — `test/cases/modules/graph_pass/unparsable_pass.cml`；`test/cases/modules/graph_pass/unparsable_pass_lib.cml`
- **F-小夹具** — `test/cases/modules/module_cache_unit_root/fn_only_lib.cml`；`test/cases/modules/std/env/unicode/helper.cml`
- **F-小夹具** — `test/cases/modules/pass_not_found/main.cml`；`test/cases/modules/stage_module_root/step.cml`；`test/cases/modules/pass_not_found/shadowed_rules/main.cml`
- **F-小夹具** — `test/cases/modules/selected_protection/cli-last.cml`；`test/cases/modules/selected_protection/effect.cml`
- **F-小夹具** — `test/cases/modules/selected_protection/cli-retained.cml`；`test/cases/modules/selected_protection/io.cml`
- **F-小夹具** — `test/cases/modules/module_resolution/only_cml_and_cmo/cmo_beside_cml/main.cml`；`test/cases/modules/module_resolution/only_cml_and_cmo/markdown_only/main.cml`；`test/cases/modules/module_resolution/only_cml_and_cmo/md_and_cml/main.cml`；`test/cases/modules/module_resolution/only_cml_and_cmo/py_beside_cml/main.cml`；`test/cases/modules/module_resolution/only_cml_and_cmo/py_only/main.cml`；`test/cases/modules/module_resolution/only_cml_and_cmo/txt_only/main.cml`
- **F-小夹具** — `test/cases/modules/module_resolution/only_cml_and_cmo/cmo_beside_cml/thing.cml`；`test/cases/modules/module_resolution/only_cml_and_cmo/md_and_cml/thing.cml`；`test/cases/modules/module_resolution/only_cml_and_cmo/py_beside_cml/thing.cml`
- **F-小夹具** — `test/cases/modules/onnx/refusals/bad_path.cml`；`test/cases/modules/onnx/refusals/bad_target.cml`；`test/cases/modules/onnx/refusals/no_out.cml`
- **F-小夹具** — `test/cases/modules/onnx/with_forms/all_defaults.cml`；`test/cases/modules/onnx/with_forms/only_target.cml`
- **E-生成副本** — `test/cases/opt/adb67e081/rc00_seed27.cml`；`test/cases/opt/e9/rc00_seed27.cml`
- **E-生成副本** — `test/cases/opt/adb67e081/rc03_seed30.cml`；`test/cases/opt/e9/rc03_seed30.cml`
- **E-生成副本** — `test/cases/opt/adb67e081/rc04_seed72.cml`；`test/cases/opt/e9/rc04_seed72.cml`
- **F-小夹具** — `test/cases/opt/effects/fold_keeps_arm_effect.cml`；`test/cases/opt/effects/statement_before_branch_is_ordered.cml`
- **C-路径夹具** — `test/cases/opt/pass_function/lib.cml`；`test/cases/opt/pass_function/nest/lib.cml`
- **C-路径夹具** — `test/cases/opt/pass_function/plain.cml`；`test/cases/opt/pass_op_lookup/plain.cml`；`test/cases/opt/pass_op_lookup_noop/plain.cml`
- **F-小夹具** — `test/cases/opt/camel_optimize/pass_rules_call/plain.cml`；`test/cases/opt/camel_optimize/pass_rules_empty/plain.cml`；`test/cases/opt/camel_optimize/pass_rules_rule_value/plain.cml`
- **A** — `benchmarks/gru/model.cml`；`benchmarks/gru_big/model.cml`
- **A** — `benchmarks/lenet/model.cml`；`benchmarks/lenet_big/model.cml`
- **A** — `benchmarks/mlp/model.cml`；`benchmarks/mlp_big/model.cml`
- **B-变体** — `benchmarks/cc/hot/a5_collatz_plain.cml`；`benchmarks/cc/hot/a5_collatz_whole.cml`
- **B-CC读数** — `benchmarks/cc/programs/optimizer/p1_fib.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p1_fib.cml`
- **B-CC读数** — `benchmarks/cc/programs/optimizer/p2_expr.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p2_expr.cml`
- **B-CC读数** — `benchmarks/cc/programs/optimizer/p3_call.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p3_call.cml`
- **B-变体** — `benchmarks/rq3/autodiff/probes/cs_lib.cml`；`examples/case-study/train.cml`
- **B-变体** — `benchmarks/rq3/autodiff/probes/t5_rank.cml`；`benchmarks/rq3/autodiff/probes/t5_stated.cml`
- **A** — `src/stdlib/autodiff.cml`；`src/stdlib/para.cml`
- **D-教程副本** — `docs/tutorial/examples/06_sync_block.cml`；`docs/tutorial/examples/10_sync_body.cml`
- **D-教程副本** — `docs/tutorial/examples/06_unused_effect.cml`；`docs/tutorial/examples/10_unused_effect.cml`
- **D-教程副本** — `docs/tutorial/examples/07_errors.cml`；`docs/tutorial/examples/09_errors.cml`
- **D-教程副本** — `docs/tutorial/examples/07_fault.cml`；`docs/tutorial/examples/09_fault.cml`
- **D-教程副本** — `docs/tutorial/examples/07_nullable.cml`；`docs/tutorial/examples/10_nullable.cml`
- **D-教程副本** — `docs/tutorial/examples/geometry.cml`；`docs/tutorial/examples/shapes.cml`

### 7.3 benchmarks 近重复组（35 组 / 91 对，best≥0.82）
- **B-变体**（best=0.886） — `benchmarks/e10_first.cml`；`benchmarks/e10_second.cml`；`benchmarks/e10_wrap.cml`
- **B-变体**（best=0.873） — `benchmarks/cc/q_a1_inline_capture.cml`；`benchmarks/cc/q_a2_add_constant.cml`；`benchmarks/cc/q_a3_inline_literal.cml`
- **B-变体**（best=0.844） — `benchmarks/cc/q_e_ctl.cml`；`benchmarks/cc/q_e_pass.cml`
- **B-变体**（best=0.821） — `benchmarks/e13/l2c_branch_expert.cml`；`benchmarks/e13/l2x2_tensor_arms_probe.cml`
- **A**（best=1.000） — `benchmarks/gru/model.cml`；`benchmarks/gru_big/model.cml`
- **A**（best=1.000） — `benchmarks/lenet/model.cml`；`benchmarks/lenet_big/model.cml`
- **A**（best=1.000） — `benchmarks/mlp/model.cml`；`benchmarks/mlp_big/model.cml`
- **B-变体**（best=0.999） — `benchmarks/rq2/four_stage.cml`；`benchmarks/rq2/four_stage_gpu.cml`
- **A**（best=1.000） — `benchmarks/transformer4/model.cml`；`benchmarks/transformer/model.cml`；`benchmarks/transformer_big/model.cml`
- **B-变体**（best=0.935） — `benchmarks/cc/hot/a1_fib_hotstages.cml`；`benchmarks/parallel/cases/fib.cml`；`benchmarks/rq1/matrix/a1_fib.cml`
- **B-变体**（best=0.825） — `benchmarks/cc/hot/a3_queens_hotstages.cml`；`benchmarks/cc/hot/a3_queens_timed.cml`
- **B-变体**（best=0.924） — `benchmarks/cc/hot/a5_collatz_hotstages.cml`；`benchmarks/cc/hot/a5_collatz_indirect.cml`
- **B-变体**（best=1.000） — `benchmarks/cc/hot/a5_collatz_plain.cml`；`benchmarks/cc/hot/a5_collatz_whole.cml`
- **B-CC读数来源**（best=1.000） — `benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-progress.cml`；`benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-threshold-0.5.cml`；`benchmarks/cc/paper-data/training-residual-chain.cml`
- **B-变体**（best=0.935） — `benchmarks/cc/probes/v1_version_live.cml`；`benchmarks/cc/probes/v1_version_live_vjp.cml`
- **B-CC读数来源**（best=0.852） — `benchmarks/cc/paper-data/bounds/markov_chain-timed.cml`；`benchmarks/parallel/cases/markov_chain.cml`
- **B-CC读数**（best=0.827） — `benchmarks/cc/programs/fig5/v3_no_declared_effect.cml`；`benchmarks/cc/programs/fig5/v3_pure_target.cml`
- **B-CC读数**（best=1.000） — `benchmarks/cc/programs/optimizer/p1_fib.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p1_fib.cml`
- **B-CC读数**（best=1.000） — `benchmarks/cc/programs/optimizer/p2_expr.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p2_expr.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p2h.cml`
- **B-CC读数**（best=1.000） — `benchmarks/cc/programs/optimizer/p3_call.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p3_call.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/p3h.cml`
- **B-CC读数**（best=1.000） — `benchmarks/cc/readings/lib-compare/redo/big_grad_n256.cml`；`benchmarks/cc/readings/lib-compare/redo/big_grad_n64.cml`
- **B-CC读数**（best=0.893） — `benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/v1_direct.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/v2_helper.cml`；`benchmarks/cc/readings/optimizer/sharp-da7c07491f8a/v4_match.cml`
- **B-变体**（best=0.942） — `benchmarks/parallel/cases/merge_sort.cml`；`benchmarks/parallel/cases/merge_sort_blocks.cml`；`benchmarks/parallel/cases/merge_sort_blocks_timed.cml`
- **B-变体**（best=0.888） — `benchmarks/rq1/matrix/drivers/a1_drv.cml`；`benchmarks/rq1/matrix/drivers/a3_drv.cml`；`benchmarks/rq1/matrix/drivers/a4_drv.cml`；`benchmarks/rq1/matrix/drivers/b1_drv.cml`；`benchmarks/rq1/matrix/drivers/c2_drv.cml`
- **B-变体**（best=0.845） — `benchmarks/rq1/matrix/drivers/a2_drv.cml`；`benchmarks/rq1/matrix/drivers/b4_drv.cml`；`benchmarks/rq1/matrix/drivers/c4_drv.cml`
- **B-变体**（best=0.989） — `benchmarks/rq2/mnist/train_gpu.cml`；`benchmarks/rq2/mnist/train_gpu_lib.cml`
- **B-变体**（best=0.964） — `benchmarks/rq3/autodiff/nested_if_recursion.cml`；`benchmarks/rq3/autodiff/or_in_stop_condition.cml`
- **B-变体**（best=0.995） — `benchmarks/rq3/n2/n2_branch_arms_differ.cml`；`benchmarks/rq3/n2/n2_branch_constant_arm.cml`；`benchmarks/rq3/n2/n2_elementwise.cml`；`benchmarks/rq3/n2/n2_function_value.cml`；`benchmarks/rq3/n2/n2_loop_constant_count.cml`；`benchmarks/rq3/n2/n2_loop_count_from_row.cml`；`benchmarks/rq3/n2/n2_relu_constant_else.cml`
- **B-变体**（best=0.994） — `benchmarks/rq3/autodiff/probes/cs_eng.cml`；`benchmarks/rq3/autodiff/probes/cs_lib.cml`
- **B-变体**（best=0.837） — `benchmarks/rq3/autodiff/probes/t11.cml`；`benchmarks/rq3/autodiff/probes/t11b.cml`
- **B-变体**（best=0.981） — `benchmarks/rq3/autodiff/probes/t3.cml`；`benchmarks/rq3/autodiff/probes/t3s.cml`
- **B-变体**（best=0.991） — `benchmarks/rq3/autodiff/probes/t3_conv.cml`；`benchmarks/rq3/autodiff/probes/t3_dyn.cml`；`benchmarks/rq3/autodiff/probes/t3_dyns.cml`；`benchmarks/rq3/autodiff/probes/t3_fixed3.cml`；`benchmarks/rq3/autodiff/probes/t3b.cml`；`benchmarks/rq3/autodiff/probes/t3bs.cml`
- **B-变体**（best=1.000） — `benchmarks/rq3/autodiff/probes/t5_open.cml`；`benchmarks/rq3/autodiff/probes/t5_rank.cml`；`benchmarks/rq3/autodiff/probes/t5_stated.cml`
- **B-变体**（best=0.988） — `benchmarks/rq3/autodiff/probes/t6_call.cml`；`benchmarks/rq3/autodiff/probes/t6_relu.cml`；`benchmarks/rq3/autodiff/probes/t6_sq.cml`
- **B-变体**（best=0.977） — `benchmarks/rq3/autodiff/probes/t7_f32.cml`；`benchmarks/rq3/autodiff/probes/t7_f64.cml`；`benchmarks/rq3/autodiff/probes/t8_f32.cml`；`benchmarks/rq3/autodiff/probes/t8_f64.cml`

CC 来源：`benchmarks/cc/paper-data` **18 个文件**；本轮 ① 候选 **6 行**；⑥ 近重复组 **2 个**（`training-residual-chain.cml` 与 `neighbours/...`；`bounds/markov_chain-timed.cml` 与 `parallel/cases/markov_chain.cml`）；无精确重复组，本轮清单未发现 ②③④⑤ 条目。全部按“CC 读数来源”保留/标注；若改这些程序需重取读数。

## 8. 待核与限制

- **①**：316 个 finite value 候选未逐条裁；27 个复合条件（收敛/搜索/合并类）需人工分；316 里含测试 loop 语义的用例（如 `linear/loops`），不可一律改。docs Markdown 代码块未逐条枚举（旧 semantics/old find-race 已列主要冲突）；root showcase/根 examples 仅作补充统计。
- **②**：102 条实现细节候选未逐条人工读；`order` 515 个仅是计划元数据，已排除；`origin` 16 个 verify 条目分散在候选中，需按“图节点 origin vs 调度器 origin”分。
- **③**：old-loop 5 处（static loop 2、library 描述 1、2 处用例注释）与旧 step 5 处待核；showcase `yield` 需 showcase 负责人处理；yield/thunk 的计划文字不是代码，未按语法缺陷计。docs 旧语义/旧语法是文档债。
- **④**：无严格确认；32 条边界 + 2 条外部 verify 待核。
- **⑤**：10 条确认；1 条阈值藏在退出码的说明待改；Release 条件跳过的 4 条与 ④ 边界重叠。
- **⑥**：精确组 71、benchmarks 近重复 35；另有 shape-normalized 108 组 / 275 文件是“数字/字符串占位后相同”的全量候选，未逐组人工分类；test/cases 的近重复未扫。

## 9. 交回摘要

- 报告：`internal/reports/2026-12-16-test-corpus-audit.cn.md`（本文件）。
- 六类数量：① 316 候选 + 146 归 1412；② 102 候选；③ 57 代码/43 计划/5 docs（另旧 loop/step 1 确认 + 10 待核）；④ 0 确认 + 32 边界；⑤ 10 确认；⑥ 精确 71 组、近重复 35 组（A 6 组）。
- 总数：六类主条目刻度 **817**（口径见表；不是确认缺陷总数）。
- 1412：**146**（test/cases 75 + benchmarks 63 + src/stdlib 8）；docs 示例 1、root showcase 1、test/probe 8 单列；旧 152 的差额见 §2.1。
- CC 来源：**18 个文件**；① 6 行、⑥ 2 个近重复组；按“CC 读数来源”标注。
- 待核：约 **568**（①316 + ②102 + ④32 + ③10 + ⑥108 shape 组）；另 docs Markdown 与 test/cases 近重复未全量枚举。
- 方法一句话：官方解析器读 576 计划/8295 条目，词法/正则/相似度机械抽取 + 代表人工读，零构建零执行。
- 树/分支：`D:\Projects\Camel-wt\base-1438` / `docsgen/test-corpus-audit`（审计尖端 `8a4b3446899cffd6e803257370ceddd5a01dedd5`）；本报告是唯一改动。

## 附录 A：口径与可复现命令

树外中间件目录为 `D:\Temp\corpus-audit\`（不进仓库）；正文的数字由这些文件与 `test/plans` 现场读数汇总。

```powershell
# 文件数
(Get-ChildItem test/cases -Recurse -Filter *.cml).Count
(Get-ChildItem benchmarks -Recurse -Filter *.cml).Count
(Get-ChildItem src/stdlib -Recurse -Filter *.cml).Count
(Get-ChildItem test/plans -Recurse -Filter *.plan.toml).Count

# 官方宽容解析器读计划，合并 defaults（576 计划 / 8295 条目）
node D:\Temp\corpus-audit\parse_plans_merged.mjs

# ① 初始词法扫描（最终 146 以 1412 复核 TSV 为准，本报告的 cat1-1412.tsv）
python D:\Temp\corpus-audit\loop_scan.py

# ③ 旧 find/race 的原始命中（含注释；报告的 57 是去注释、仅 test/cases 的代码命中）
rg -n '\b(?:find|race)\s+for\b' test/cases benchmarks src/stdlib docs showcase examples
```

已落盘清单：`cat1-main.tsv`（316）、`cat1-1412.tsv`（146）、`cat2-final.tsv`（102）、`cat3-oldsyntax.tsv`（57）、`cat3-plans.tsv`（43）、`cat3-doc-codefences.tsv`（5）、`cat4-boundary.tsv`（32）、`cat5-final.tsv`（10）、`cat6-exact-classified.json`（71 组）、`cat6-near-classified.json`（35 组）；另 `dup-exact-groups.json`、`dup-shape-groups.json`、`bench-near-groups.json` 为聚类原始输出。`loop_scan.py` 是初始词法器；`parse_plans_merged.mjs` 只做计划解析与默认值合并。

②④⑤⑥ 的筛选规则是本次会话内的临时脚本，未另落独立脚本；其机械口径已逐节写明，逐条结果以上述 TSV/JSON 与正文清单为准。⑥ 精确组用去注释/空白的文本哈希，近重复用 benchmarks 的“数字/字符串占位 token 序列 + 相似度 ≥0.82”。① 的 316 与 1412 的 146 曾用两条独立扫描并对账，差额与修正见 §1.2、§2.1。

