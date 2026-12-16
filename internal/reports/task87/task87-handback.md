# task-87 交接：316 个 finite value while 候选的 A–E 逐条判读

- 树：`D:\Projects\Camel-wt\base-check-491`；HEAD `ffda1f1a8baa0b47a093db13951362bfe73beb9a`；枝 `lane/test-corpus-audit-e-while-candidates`；porcelain **0**。
- 范围：只读判读；零构建、零测试执行、不写仓库、不提交；TSV/交接只落 `D:\Temp`。
- 输入：`D:\Temp\corpus-audit\cat1-main.tsv`（316 行 = header + 316）、`cat1-1412.tsv`（146）、`plans-merged.jsonl`（计划条目映射）；报告 `internal/reports/2026-12-16-test-corpus-audit.cn.md` §1.2/§2.2/§2.3/§7。
- 1412 的“批 3 的 14 len”经负责人确认为 **1412 自己批 3 清单**，不是本审计语料；C 只按现有 146 判。

## 1. 计数（A–E 每个候选恰好一类，合计 316）

- **A=185，B=42，C=0，D=62，E=27**；A+B=227。
- 按范围：

| 范围 | 候选行 | 文件 | A | B | C | D | E | 备注 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| test/cases | 245 | 139 | 185 | 40 | 0 | 9 | 11 |  |
| benchmarks | 65 | 46 | 0 | 0 | 0 | 53 | 12 |  |
| src/stdlib | 6 | 4 | 0 | 2 | 0 | 0 | 4 |  |
| test/probe | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 316 主清单无候选；报告单独尾账 8（非本 316） |
| docs | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 316 主清单无候选；报告单独尾账 1（有限值示例 05_loops.cml:14） |
| showcase | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 316 主清单无候选；报告单独尾账 25 value（24 finite）、1 discarded |
| root examples | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 316 主清单无候选；报告单独尾账 1 有限值 |

- 316 主清单只有 `test/cases` 245（139 文件）、`benchmarks` 65（46）、`src/stdlib` 6（4）；`test/probe`、`docs`、`showcase` 主清单为 0，报告 §2.3 的单独尾账（probe 8、docs 1、showcase 25 value/24 finite/1 discarded）不混入 316。
- 报告 §2.1 的 146（75 test + 63 bench + 8 src）与本 316 的 exact 重叠为 **0**；`C=0`（14 len 按负责人说明不属本清单）。

### 1.1 D=62 口径（已与 lead 校准）

`D` 里除 53 条 benchmark 非复合、`test/cases/modules/tensor/gemm_canonical_shapes.cml` + `gemm_threads_curve.cml` 6 行外，还有 3 行是 `test/plans/perf/training_steps.plan.toml` 的 `kind = "benchmark"` 计时用例，我按“benchmark 计时/读数型 = D”归 D：

- `test/cases/modules/autodiff/dependency_chain.cml:25`
- `test/cases/modules/autodiff/mlp_step.cml:55`
- `test/cases/modules/autodiff/transformer_step.cml:93`

lead 已确认以这组为准：**A=185、B=42、C=0、D=62、E=27，A+B=227**。若按 D=59 口径，这 3 行只能改为 A（A=188、D=59、A+B=230），但该口径与 D 定义冲突，已弃用。

## 2. A=185（保留；被测语义就是 loop 值/流/状态/效应或其专用分析）

A 的逐条理由见 TSV 的 `reason` 列。按主题计数（前缀聚合，非逐文件）：

| 主题 | A行 |
| --- | --- |
| test/cases/linear | 71 |
| test/cases/compile | 44 |
| test/cases/modules/autodiff | 19 |
| test/cases/trans | 19 |
| test/cases/opt | 12 |
| test/cases/runtime | 7 |
| test/cases/modules/tiles | 4 |
| test/cases/parse | 3 |
| test/cases/modules/onnx | 2 |
| test/cases/modules/nn | 1 |
| test/cases/modules/rules | 1 |
| test/cases/para | 1 |
| test/cases/tools | 1 |


代表性：`test/cases/linear/loops/*`（70，含 `captures.cml` 报告 §2.3 例 5）、`modules/autodiff` 的 loop 梯度测试、`compile/transforms` 的 loop gradient、`trans/cpp/loop_state_in_place*`、`compile/stream`、`compile/var`（非复合行）、`opt/analysis`、`opt/inline_cycle` 仅 E 行、`tools/facts/tensors_and_loops`（while 每轮重读条件被明确钉住）、`para/core/loop_shared_state`、`trans/profile/alloc_step`（每轮一块的 profile 读数是被测对象）。

## 3. B=42（形状不是被测语义；迁移候选）

- **42 行 / 34 文件**：test/cases 40 行 / 32 文件；src/stdlib 2 行 / 2 文件。
- 目标形状（逐条见 `target_shape` 列）全部是“真实有限空间上的 `for`/`fold`/`each` + 状态累积”，保持原输出/断言；不机械改成 `->last`。涉及 loop 值语义的既有断言/计划期望不弱化。
- 注意：`test/cases/modules/autodiff/train_curve.cml:53` 归 B（12 轮训练夹具、被测是 library vs engine 曲线）；`test/cases/modules/nn/lr.cml:49` 归 A（screens 计划点名 training loop 的 carried state 是绕过 closure-capture 写入的语义路径）。

### 3.1 B 行清单（file:line → reason / target shape）

| 候选 | 判定依据 | target shape / 改法 |
| --- | --- | --- |
| src/stdlib/re.cml:59 | 库内实现；被测语义是 API 搜索/切分结果，非 loop 值语义；库 owner 复核 | find_all: for/each 带 (found,next) 状态，按 match 跳位；库 owner 复核 |
| src/stdlib/str.cml:108 | 库内实现；被测语义是 API 搜索/切分结果，非 loop 值语义；库 owner 复核 | cut: for 带 (parts,start,i) 状态，按分隔符跳位；库 owner 复核 |
| test/cases/compile/err_let_unpack_arity.cml:2 | 被测语义是 let 解构 arity，loop 仅提供最后一轮四状态值；可 for 带状态 | for a in 1 .. 2（carry (a,b,c,d)）→last；同一 let 解构 arity 负例 |
| test/cases/compile/native/hash_declaration_import.cml:12 | 被测语义是 hash 声明/多轮结果，loop 是轮次夹具 | sha256_rounds: for 0 .. rounds 带 digest 状态/fold；保持 rounds=0 与输出 |
| test/cases/compile/static_expansion/match_type_case_locals.cml:15 | 被测语义是未被选 case 的局部名收集；loop 仅提供 loop 状态名 | for i in 0 .. 3（state/digest）→last；未选 case 的 loop 状态名仍被绑定 |
| test/cases/consistency/comprehension/each_over_stream.cml:14 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/find_fault_propagates.cml:14 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_counts_the_rounds_it_starts.cml:18 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_error_value_is_a_value.cml:18 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_fastest_takes_the_fast_arm.cml:20 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_non_null_arm_wins.cml:15 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_reports_a_fault_before_the_winner.cml:7 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_reports_the_fault_before_the_winner_not_the_lowest_round.cml:17 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_reports_the_fault_before_the_winner_not_the_lowest_round.cml:35 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_with_a_function_value_arm_answers_every_call.cml:19 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_with_a_function_value_arm_stays_an_each.cml:15 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/comprehension/race_with_direct_arms_answers_every_call.cml:9 | 被测语义是 each/find/race 的轮次/故障/计数，loop 只提供空间 | burn/生成轮: for i in 0 .. n 带状态累积；each over stream 用 for 产出流；轮数/输出不变 |
| test/cases/consistency/values/deep_enum_chain.cml:10 | 被测语义是深递归 enum 打印/相等，loop 只构造链 | for 0 .. n 带 (i,Chain/Nest) 状态累积；同百万节点构造与 snapshot |
| test/cases/consistency/values/deep_enum_chain.cml:11 | 被测语义是深递归 enum 打印/相等，loop 只构造链 | for 0 .. n 带 (i,Chain/Nest) 状态累积；同百万节点构造与 snapshot |
| test/cases/consistency/values/deep_nested_enum.cml:9 | 被测语义是深递归 enum 打印/相等，loop 只构造链 | for 0 .. n 带 (i,Chain/Nest) 状态累积；同百万节点构造与 snapshot |
| test/cases/consistency/values/deep_nested_enum.cml:11 | 被测语义是深递归 enum 打印/相等，loop 只构造链 | for 0 .. n 带 (i,Chain/Nest) 状态累积；同百万节点构造与 snapshot |
| test/cases/mm/gc/gc_block_adopted.cml:11 | 被测语义是 GC/内存块计数，loop 是增长夹具 | churn/主循环: for 0 .. rounds/grow 带状态累积；同 GC pacing 与输出 |
| test/cases/mm/gc/gc_block_adopted.cml:20 | 被测语义是 GC/内存块计数，loop 是增长夹具 | churn/主循环: for 0 .. rounds/grow 带状态累积；同 GC pacing 与输出 |
| test/cases/mm/mem_blocks.cml:10 | 被测语义是 GC/内存块计数，loop 是增长夹具 | make: for 0 .. n-1 带 xs 状态累积；同 blocks 差值与输出 |
| test/cases/modules/autodiff/train_curve.cml:53 | 被测语义是 library vs engine 训练曲线，loop 是 12 轮训练夹具 | for round in 0 .. 12 带 6 个 carried states；同 12 轮 library/engine 曲线 |
| test/cases/modules/graph_pass/fold_constants.cml:49 | 被测语义是 graph pass 常量折叠，loop 只造长字符串 | churn: for 0 .. rounds 带 acc 状态/std 字符串累积；同 graph pass 断言 |
| test/cases/modules/graph_pass/typed_constants.cml:15 | 被测语义是 graph pass 常量折叠，loop 只造长字符串 | churn: for 0 .. rounds 带 acc 状态/std 字符串累积；同 graph pass 断言 |
| test/cases/modules/nn/adam_update_bits.cml:40 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带 (m,s) 状态累积；同 adam bits 输出 |
| test/cases/modules/onnx/cc/trained_mlp.cml:48 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | train: for k in 0 .. 3 带 q 状态累积；同 export/ORT 断言 |
| test/cases/modules/optim/agreement.cml:145 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带全部 carried states（p/r/s/out/seen 等）状态累积；同 optimizer 读数 |
| test/cases/modules/optim/agreement.cml:162 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带全部 carried states（p/r/s/out/seen 等）状态累积；同 optimizer 读数 |
| test/cases/modules/optim/agreement.cml:179 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带全部 carried states（p/r/s/out/seen 等）状态累积；同 optimizer 读数 |
| test/cases/modules/optim/agreement.cml:196 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带全部 carried states（p/r/s/out/seen 等）状态累积；同 optimizer 读数 |
| test/cases/modules/optim/agreement.cml:215 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带全部 carried states（p/r/s/out/seen 等）状态累积；同 optimizer 读数 |
| test/cases/modules/optim/training.cml:83 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带全部 carried states（p/r/s/out/seen 等）状态累积；同 optimizer 读数 |
| test/cases/modules/rename/hash_new.cml:10 | 被测语义是 hash 声明/多轮结果，loop 是轮次夹具 | sha256_rounds: for 0 .. rounds 带 digest 状态/fold；保持 rounds=0 与输出 |
| test/cases/modules/std/hash/basic.cml:11 | 被测语义是 hash 声明/多轮结果，loop 是轮次夹具 | sha256_rounds: for 0 .. rounds 带 digest 状态/fold；保持 rounds=0 与输出 |
| test/cases/modules/tensor/fusion_group_none.cml:25 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带 (m,opt,done) 状态累积；同 fusion group 输出/profile |
| test/cases/modules/tensor/fusion_group_step.cml:23 | 被测语义是 optimizer/模型训练或 fusion 结果，loop 是有限步训练夹具 | for step in 0 .. steps 带 (m,opt,done) 状态累积；同 fusion group 输出/profile |
| test/cases/para/core/file_chunk_hash.cml:20 | 被测语义是 hash 声明/多轮结果，loop 是轮次夹具 | sha256_rounds: for 0 .. rounds 带 digest 状态/fold；保持 rounds=0 与输出 |
| test/cases/para/core/plan_counts.cml:9 | 被测语义是执行计划 asks 不随调用次数增长，loop 是调用夹具 | for i in 1 .. n 带 total 状态；去掉外层 var i；同 asks/calls 读数 |
| test/cases/runtime/held_graphs/held_graphs_survive_the_commit.cml:43 | 被测语义是 held graphs 保留/运行，loop 只是求和的夹具 | for i in 0 .. len(row) 带 sum 状态/fold；同 held graphs/186.0 断言 |


### 3.2 B 的迁移预算（已认；等 1412 批 3 落点后另批，当前不实施）

- **Release 构建 = 1 次**（`camel-remote`，host `tangshan88`；迁移批一锅；0 debug 构建）。若要求跑 `fusion_group.profile` 的完整 profile 读数，另需 **+1 profile 构建**；若 src 两行单独交库 owner 批，Release 各 1 次。
- **直接点名计划 20 个**（test/cases B 的 40 行）：
  - `test/plans/feat/compile/lambda_tuple_param.plan.toml`（1 行）
  - `test/plans/feat/compile/native_declarations.plan.toml`（1 行）
  - `test/plans/feat/compile/static_expansion.plan.toml`（1 行）
  - `test/plans/feat/consistency/comprehension.plan.toml`（12 行）
  - `test/plans/feat/consistency/values.plan.toml`（4 行）
  - `test/plans/feat/mm/gc_pacing.plan.toml`（2 行）
  - `test/plans/feat/mm/mem_blocks.plan.toml`（1 行）
  - `test/plans/feat/modules/fusion_group.plan.toml`（2 行）
  - `test/plans/feat/modules/graph.plan.toml`（2 行）
  - `test/plans/feat/modules/nn.plan.toml`（1 行）
  - `test/plans/feat/modules/onnx_c7_in_program.plan.toml`（1 行）
  - `test/plans/feat/modules/optim.plan.toml`（6 行）
  - `test/plans/feat/modules/rename.plan.toml`（1 行）
  - `test/plans/feat/modules/std.plan.toml`（1 行）
  - `test/plans/feat/para/core.plan.toml`（1 行）
  - `test/plans/feat/para/plan_counts.plan.toml`（1 行）
  - `test/plans/feat/runtime/held_graphs.plan.toml`（1 行）
  - `test/plans/feat/showcase_s2.plan.toml`（1 行）
  - `test/plans/feat/tools/inspect_copies.plan.toml`（1 行）
  - `test/plans/feat/trans/cpp.plan.toml`（2 行）
- **另加**：`test/plans/feat/parse/frontend.plan.toml`（CML 改动后 `frontend.ast_record_changed`/`ast_hashes.txt`；需按迁移批另批更新 AST hash）；`test/plans/feat/modules/stdlib_values.plan.toml`、`test/plans/feat/modules/std.plan.toml` 等由 **src 库 owner 点名**（`re.cml`/`str.cml` 2 行无直接 case 计划映射）。
- `test/plans/feat/modules/onnx_c7_in_program.plan.toml` 需要 onnxruntime/Python 环境；属既有环境前提；若宿主缺件按环境缺件处理，不算新增红（参考 C-1201-08）。
- 先决条件：等 1412 批 3（benchmarks 63 + docs/showcase + 14 len）落点后，从落点后的尖切迁移枝并 rebase；迁移批另行批准，本任务不实施。
- 迁移批判据建议：20 个点名计划 + `frontend.ast_record_changed` 转绿/保持；受影响层无新红；不按名称特例；loop 语义/断言不变。

## 4. E=27（复合条件，全部待裁；逐条倾向）

- 分布：benchmarks 12 + src/stdlib 4 + test/cases 11。
- 倾向：**保留 11**（全部 test：loop 状态/预算收集/生成 seed 的形状就是被测对象或复现对象）；**待裁 16**（12 benchmark + 4 src）。
- 其中 12 条 benchmark 为收敛/搜索/合并/逃逸/episode 终止条件；4 条 src 为库搜索 loop（库 owner）。2 条 `merge_sort`、residual chain、mandelbrot、reinforce 等属报告 §2.3 所说不能套“有限空间”直接改的种类。

| 候选 | 条件 | 倾向 |
| --- | --- | --- |
| benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-progress.cml:34 | l > 0.05 && i < 50 | 待裁（收敛迭代+上限；报告 §2.3 倾向保留/不套有限空间） |
| benchmarks/cc/neighbours/mnist-pipeline/lang/residual-chain-threshold-0.5.cml:34 | l > 0.5 && i < 50 | 待裁（收敛迭代+上限；报告 §2.3 倾向保留/不套有限空间） |
| benchmarks/cc/paper-data/training-residual-chain-inproc.cml:31 | l > 0.05 && i < 50 | 待裁（收敛迭代+上限；报告 §2.3 倾向保留/不套有限空间） |
| benchmarks/cc/paper-data/training-residual-chain-timed.cml:60 | l > 0.05 && i < 20 | 待裁（收敛迭代+上限；报告 §2.3 倾向保留/不套有限空间） |
| benchmarks/cc/paper-data/training-residual-chain-timed.cml:72 | l > 0.05 && i < 50 | 待裁（收敛迭代+上限；报告 §2.3 倾向保留/不套有限空间） |
| benchmarks/cc/paper-data/training-residual-chain.cml:31 | l > 0.05 && i < 50 | 待裁（收敛迭代+上限；报告 §2.3 倾向保留/不套有限空间） |
| benchmarks/parallel/cases/merge_sort_blocks_jit.cml:18 | i < na \|\| j < nb | 待裁（双指针合并；benchmark 读数敏感） |
| benchmarks/parallel/cases/merge_sort_pure.cml:46 | i < na \|\| j < nb | 待裁（双指针合并；benchmark 读数敏感） |
| benchmarks/rq1/mandelbrot/model.cml:15 | i < max_iter && tr + ti <= 4.0 | 待裁（逃逸收敛+上限；benchmark 读数敏感） |
| benchmarks/rq1/matrix/b1_mandelbrot.cml:12 | esc == 0 && z < 50 | 待裁（逃逸收敛+上限；benchmark 读数敏感） |
| benchmarks/rq1/matrix/c2_mandelbrot_rows.cml:10 | esc == 0 && z < 50 | 待裁（逃逸收敛+上限；benchmark 读数敏感） |
| benchmarks/rq3/capture/lang/reinforce_episode.cml:52 | t < 10000 && done == 0 | 待裁（episode 终止条件；benchmark 读数敏感） |
| src/stdlib/array.cml:107 | i < len ( xs ) && ! pred ( xs [ i ] ) | 待裁（库 owner；有限搜索 loop，候选 each/fold） |
| src/stdlib/rulesets/transpose.cml:2003 | i < n && perm [ i ] != value | 待裁（库 owner；有限搜索 loop，候选 each/fold） |
| src/stdlib/str.cml:67 | i + n <= len ( s ) && s [ i .. i + n ] != sub | 待裁（库 owner；有限搜索 loop，候选 each/fold） |
| src/stdlib/str.cml:160 | i < len ( s ) && is_space ( s [ i ] ) | 待裁（库 owner；有限搜索 loop，候选 each/fold） |
| test/cases/compile/var/loop_state_starts_from_the_last_write.cml:22 | ( ( c < 2 ) && on ) | 保留（loop 状态初值/条件语义即被测对象） |
| test/cases/compile/var/loop_state_starts_from_the_last_write.cml:29 | ( ( c < 2 ) && off ) | 保留（loop 状态初值/条件语义即被测对象） |
| test/cases/modules/autodiff/loop_residual_grad.cml:40 | j < 6 && total < budget [ 0 ] | 保留（loop 收集/反向自动微分即被测对象） |
| test/cases/modules/onnx/cc/backward_collect.cml:32 | k < 6 && total < budget [ 0 ] | 保留（loop 收集/反向即被测对象） |
| test/cases/modules/onnx/loop_collect/forward_collect.cml:33 | k < 6 && total < budget [ 0 ] | 保留（while+预算收集/导出即被测对象） |
| test/cases/opt/inline_cycle/seed23_fold_inline.cml:61 | ( ( c14 < 2 ) && ( true && false ) ) | 保留（生成 seed；loop 形状是优化器复现对象） |
| test/cases/opt/inline_cycle/seed23_fold_inline.cml:67 | ( ( c23 < 0 ) && true ) | 保留（生成 seed；loop 形状是优化器复现对象） |
| test/cases/opt/inline_cycle/seed23_fold_inline.cml:67 | ( ( c21 < 5 ) && ( match c21 { case 2 => true case 3 => true case 10 => false case _ => tr | 保留（生成 seed；loop 形状是优化器复现对象） |
| test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml:85 | ( ( c14 < 2 ) && ( true && false ) ) | 保留（生成 seed；loop 形状是优化器复现对象） |
| test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml:95 | ( ( c21 < 5 ) && ( match c21 { case 2 => true case 3 => true case 10 => false case _ => tr | 保留（生成 seed；loop 形状是优化器复现对象） |
| test/cases/opt/inline_cycle/seed23_fold_inline_within_call.cml:102 | ( ( c23 < 0 ) && true ) | 保留（生成 seed；loop 形状是优化器复现对象） |


## 5. C=0 与 1412 重叠文件

- 与 1412 的 146 条：**exact `file:line` 重叠 = 0**。本 316 自身有 2 组同 `file:line` 的嵌套 loop：`test/cases/linear/loops/captures.cml:14`（2 条）与 `test/cases/opt/inline_cycle/seed23_fold_inline.cml:67`（2 条）；按报告 §2.2 保留，不是重复行。
- 文件级重叠 = **10**（6 benchmark + 4 test）；这 10 个文件里本 316 的行全是 A/D/E，**没有 B 迁移行**。6 个 benchmark 文件属 1412 批 3 的 benchmarks 63；4 个 test 文件属 1412 批 2 的 test 75（已在其枝上；不在批 3 范围）。

| 文件 | 本审计行 | 1412行 | 1412批次 | 备注 |
| --- | --- | --- | --- | --- |
| benchmarks/parallel/cases/merge_sort_blocks_jit.cml | 18:E | 45 | batch 3 benchmark（146 的 benchmarks 63） | 无 B 迁移行 |
| benchmarks/parallel/cases/merge_sort_pure.cml | 46:E | 26 | batch 3 benchmark（146 的 benchmarks 63） | 无 B 迁移行 |
| benchmarks/rq1/mandelbrot/model.cml | 15:E | 28 | batch 3 benchmark（146 的 benchmarks 63） | 无 B 迁移行 |
| benchmarks/rq1/matrix/b4_sieve.cml | 19:D,24:D,30:D | 10,12 | batch 3 benchmark（146 的 benchmarks 63） | 无 B 迁移行 |
| benchmarks/rq1/nbody/model.cml | 50:D,97:D,101:D,102:D | 64,65,85,118 | batch 3 benchmark（146 的 benchmarks 63） | 无 B 迁移行 |
| benchmarks/rq1/spectral-norm/model.cml | 23:D,24:D,33:D,34:D,55:D,56:D | 47 | batch 3 benchmark（146 的 benchmarks 63） | 无 B 迁移行 |
| test/cases/compile/ssa_residue/extract_cycle_wait_closure.cml | 39:A,40:A,50:A,51:A,71:A,72:A | 63 | batch 2 test/cases（146 的 test 75） | 无 B 迁移行 |
| test/cases/linear/loops/let_loop_then_statement.cml | 20:A,28:A,37:A,40:A,56:A,63:A | 48 | batch 2 test/cases（146 的 test 75） | 无 B 迁移行 |
| test/cases/opt/inline/var_array_loop_then_write.cml | 20:A | 22 | batch 2 test/cases（146 的 test 75） | 无 B 迁移行 |
| test/cases/runtime/jit_native_rounds.cml | 10:A,11:A,31:A | 20,21 | batch 2 test/cases（146 的 test 75） | 无 B 迁移行 |


- 迁移批 B 的 34 个文件与 1412 的 146 文件级**不相交**；因此 1412 批 3 落点后 rebase 仍要做（树/期望/AST 记录可能变化），但 B 迁移文件不会直接撞 146；若 1412 批 3 的 “14 len” 另有文件触及 B 文件，落点后再对一次。

## 6. 各文件小结

- `D:\Temp\corpus-audit\task87-by-file.tsv`：189 个候选文件逐文件 A–E 行数、`line:label` 清单、计划映射；`D:\Temp\corpus-audit\task87-scope-summary.tsv`：五个范围 + src/stdlib 的汇总。
- 按范围主小结见 §1 表。`test/probe`、`docs`、`showcase` 在 316 中为 0；报告 §2.3 的尾账（probe 8、docs 1、showcase 25 value/24 finite/1 discarded、root examples 1 finite）不纳入本 316，不在本任务判读。
- 需要说明：`test/cases/trans/profile/alloc_step.cml:9` 归 A（profile 计划、每轮一块分配读数）；`test/cases/modules/onnx/loop_collect/ort_while_collect.cml:15` 与 `while_collect.cml:13` 归 A；`modules/onnx/cc/trained_mlp.cml:48` 归 B；`test/cases/compile/stream/interval_loop_not_materialised.cml:12` 归 A（perf 计划只为成本界，行为断言是“不物化”）。

## 7. 判读边界（建议负责人/复核时看）

- `test/cases/modules/nn/lr.cml:49`：A，因为 screens 计划明确钉住 loop carried state 作为 closure-capture 写入的路径；若只按“循环值语义”而不管该计划，它可被视为 B。
- `test/cases/compile/err_let_unpack_arity.cml:2`、`compile/static_expansion/match_type_case_locals.cml:15`：B；若你认为负例/名字收集里 loop 形态本身也要保留，可改 A。
- `test/cases/modules/autodiff/train_curve.cml:53`：B；`dependency_chain.cml:25`、`mlp_step.cml:55`、`transformer_step.cml:93`：D（perf benchmark）；`modules/autodiff` 其余 loop 梯度/库循环为 A。
- `test/cases/para/core/file_chunk_hash.cml:20`、`plan_counts.cml:9`：B；`loop_shared_state.cml:13`：A。
- `src/stdlib/re.cml:59`、`str.cml:108`：B，但均为库内搜索/切分实现，可能需比普通测试更谨慎的 `for` 状态迁移或先交库 owner；`array.cml:107`、`str.cml:67/160`、`rulesets/transpose.cml:2003`：E 待裁（owner 判 each/first/fold）。
- `test/cases/opt/e9/rc16_seed153.cml:2`、`opt/progen/findings/inline_jit_arm_value_float.cml:29`：A（生成 seed/复现形状，保留）；`opt/inline_cycle` 6 行按你口径全部 E（倾向保留）。

## 8. 交付文件

- `D:\Temp\corpus-audit\task87-classification.tsv`
- `D:\Temp\corpus-audit\task87-by-file.tsv`
- `D:\Temp\corpus-audit\task87-scope-summary.tsv`
- `D:\Temp\corpus-audit\task87-1412-overlap-files.tsv`
- `D:\Temp\task87\task87-handback.md`

## 9. 状态

- 只读审计完成；未构建、未跑测试、未改仓库、未提交。`git status --porcelain` 保持 0（仅 D:\Temp 落盘）。
- task-87 仍 `in_progress`（等本次交付确认/迁移另批）；task-81 仍等 ⑧ B2 落点，不在此动。
