# 2026-12-16 daily-all 101 条新红按族归类：查已有卡/来源、给开卡清单

- 读数表：`internal/reports/2026-12-16-daily-all-bd548983a8-reds.tsv` / `2026-12-16-daily-all-bd548983a8.record.json`（本报告简写为 12-16 表）。
- 被测：`bd548983a8b38a34401e04775eb6878b3f85bd20`，`fast,slow` / `whole` / `fvm`，运行 `20261216_161010_57416_bo6c`；189 红 / 75 族。
- 基表：12-11 `internal/reports/2026-12-11-daily-all-74a096d3e7-reds.tsv`（被测 `cc063fc8f8bb8e364054326ea3461f49287f21af`，运行 `20261211_013109_56516_h98g`，108 红）。
- 对比读数：**101 新红 / 20 消失 / 88 仍在**；新红 **45 族**。
- 工作树/枝：`D:\Projects\Camel-wt\stream-value`，`docsgen/daily-all-new-reds-1216`，基于 `origin/integration fac587cd48de555f6308f5267f9faa04e51f2956`；本报告独立提交，最终枝尖见交回。
- 口径：**零构建、零测试重跑、只读**；不改 backlog、用例、代码；不推。来源判断用窗口内 `git log`/`git diff`/`git grep` 与既有失败产物；没有新跑整层。

## 总数与去向

| 项 | 数 |
|---|---:|
| 新红族 | 45 |
| 新红行 | 101 |
| 由既有卡覆盖（含旧卡、已结重开、候选覆盖） | 67 |
| 建议新卡行（N1–N7，共 7 张） | 32 |
| 无卡、需复量/二分 | 2 |

- 67 行含 `C-1210-1074` 的 20 行（该卡已结，建议重开）、`C-1216-25` 的 3 行候选（需慢层复量）、`C-1204-*` 的 6 行旧 GPU 卡（其中有 CUDA 门，见后）。
- 32 行新卡 = N1 6 + N2 3 + N3 2 + N4 16 + N5 3 + N6 1 + N7 1。N1–N7 是本报告给建议新卡的临时标签；backlog 行编号列写 `C-NEXT`，开卡时替换。
- 2 行无卡 = opt.second_pass / opt.writings（计时/调度，先单跑复量；复现再开卡）。
- 来源只到“类/候选”的行，逐行表“来源类”列会注明候选/待二分；这些行仍归既有卡或新卡，不另算入上面的 2 行无卡。

### 任务里点名的数字与口径

- **新 gpu.\* 按表数恰 19 条，不是 20**：`gpu.tiles` 13 + `gpu.tiles_gelu/layer_norm/softmax` 3 + `gpu.range_metadata` 1 + `gpu.transformer` 1 + `gpu.c2` 1。加 `modules.tiles` 2 条共 21 条。若按“20”统计，多是把 `modules.tiles` 其中一条算入或差一；本报告以 19+2 为准。
- **100/101 条新红在旧 plan 中有同名条目**；只有 `docs.snippets_the_standard_library_examples_compile` 是 12-11 之后新增的测试（`a062a8c410`）。旧 `summary.json` 不在本机：旧 run 目录与 `board-archive` 均无（早先扩大搜索也超时放弃），所以不能把其余 100 条分成“旧 PASS / 旧 SKIP”；“旧 plan 有条目”不等于“旧趟执行”。
- **新红 = 12-16 红且不在 12-11 红表**，不保证 12-11 是绿；尤其 CUDA 门与 profile 门的条目，旧趟可能跳过。旧表族名是全下划线，新表是点号；本报告一律按 `plan + test` 匹配。
- 既有卡认定以 backlog 行、backlog 旧 GPU 卡项或既有红卡表为据；`C-1204-242/243/244/248` 是 backlog 12-04 的旧 GPU 卡项（不在现行表行），`C-1210-813/815` 有 backlog 行（旧卡）；认领前按各自行/卡表核。

## 逐族表（45 族）

| 族 | 条数 | 已有卡（状态）/建议新卡 | 最可能来源 | 处置 |
|---|---:|---|---|---|
| `compile.diag_catalog` | 1 | C-1210-598（旧卡） | 开区间诊断 RangeWithoutEnd 被用例引用，registry 未声明 | 附 C-1210-598 |
| `compile.stream` | 2 | C-1210-1235（在做/并枝） | stream.cml loop-space/interval：iterate 返 (T,S)[] 与 ..、interval 返 int.. 与 int | 附 C-1210-1235 |
| `compile.tagged` | 1 | C-1210-1446（已有卡） | PRL frame 池 Guard（SIGABRT） | 附 C-1210-1446（重开/复量） |
| `compile.unused_values` | 1 | C-1210-1074（已结，建议重开） | loop 旧形状（TypeNotIndexable） | 附 C-1210-1074（重开） |
| `consistency.values` | 1 | C-1210-1074（同上） | loop 旧形状（(int, Chain)[]） | 附 C-1210-1074（重开） |
| `docs.links` | 1 | N5（建议新卡） | 新测试 a062a8c410 首读：5/842 stdlib @example 不编译 | 新 N5 |
| `exemplars` | 2 | C-1210-1216（已交回） | GIR 重编号：__g_63__→__g_59__ | 附 C-1210-1216 |
| `gpu.c2` | 1 | N4（建议新卡） | showcase c2：tree_reduce 不再导出 + loop 解构 | 新 N4 |
| `gpu.range_metadata` | 1 | C-1204-248（旧卡） | std:struct/range 无设备程序（旧 GPU range 元数据族） | 附旧卡（复量） |
| `gpu.tiles` | 13 | C-1210-1379→N1（6）；C-1210-1073（3）；C-1210-1074（2）；C-1204-243/244（2） | 设备 loop/last_arr；6 行 GC 大对象槽对齐；2 行旧 GPU 卡 | 6 新 N1；2 附旧卡；5 附既有卡 |
| `gpu.tiles_gelu` | 1 | C-1204-242（旧卡） | 旧 GPU 算子族红（GIR 无 tiles:run_preferred_resident） | 附旧卡（复量；CUDA 门） |
| `gpu.tiles_layer_norm` | 1 | C-1204-242（旧卡） | 旧 GPU 算子族红（GIR 无 tiles:run_preferred_resident） | 附旧卡（复量；CUDA 门） |
| `gpu.tiles_softmax` | 1 | C-1204-242（旧卡） | 旧 GPU 算子族红（GIR 无 tiles:run_preferred_resident） | 附旧卡（复量；CUDA 门） |
| `gpu.transformer` | 1 | C-1210-1073（未派） | 设备侧无 std:struct/len_arr 设备程序 | 附 C-1210-1073（扩范围） |
| `linear.jit_framed` | 1 | C-1210-815（旧卡） | loop 值后 JIT 帧是 helper，非 native rounds | 附 C-1210-815（复量） |
| `linear.order_edges_regions` | 4 | C-1210-1074（已结，建议重开） | loop 序列后 int + int[]（NoMatchingFunction） | 附 C-1210-1074（重开） |
| `mm.capacity` | 3 | N2（建议新卡） | 6d0de60fe4 后单 =，三例期望仍 == | 新 N2 |
| `mm.gc_pacing` | 2 | C-1210-1074（1）；C-1210-813（1，旧卡） | adopted_block 为 loop 旧形状；versions_bounded 只 7 次 collection | 附 C-1210-1074 / C-1210-813 |
| `mm.graph_space` | 3 | C-1210-1379（2，在做）；C-1210-707（1） | 图空间释放后仍增长/持有 15592 KB；fvm 字节码 53075 | 附既有卡（复量/二分） |
| `modules.autodiff` | 1 | C-1210-1091（已有卡；slow 旧红） | loop 数组 TypeNotIndexable（slow 的 .tape 条目） | 附 C-1210-1091 |
| `modules.onnx` | 5 | C-1210-1074（2）；C-1210-1076（3） | export_loop_cond/for 是 loop 旧形状；ORT each/array fold 是导出未降级 | 2 附 C-1210-1074（重开）；3 附 C-1210-1076 |
| `modules.onnx_loop_collect` | 3 | C-1210-1190（开卡） | loop 携带长度不可命名 / append 未降级 | 附 C-1210-1190 |
| `modules.tiles` | 2 | C-1210-1073（1）；N7（1） | last_arr 无设备程序；host_effect 缺 profile.json | 附 C-1210-1073 + 新 N7 |
| `opt.camel_passes` | 1 | C-1210-1309（未派/待派） | DCE 留 mul_l（loop 值迁移后死值；候选） | 附 C-1210-1309（备选 C-1210-1116） |
| `opt.extract_after_saturate` | 3 | C-1210-1309（同上） | loop 值迁移（spectral_norm） | 附 C-1210-1309 |
| `opt.progen` | 2 | C-1210-1309（同上） | loop 旧形状（TypeNotIndexable） | 附 C-1210-1309 |
| `opt.second_pass` | 1 | 无卡（复量） | 待二分：计时比 14.21x > 14x（负载候选） | 复量/二分 |
| `opt.writings` | 1 | 无卡（复量） | 待二分：parallel 两 effect 未重叠（调度/负载候选） | 复量/二分 |
| `para.exec_pred` | 4 | C-1210-1074（已结，建议重开） | loop 旧主张：期望末态标量，实得各轮序列 | 附 C-1210-1074（重开） |
| `reduce_layout_counts` | 1 | C-1210-1074（同上） | loop 旧形状（TypeNotIndexable） | 附 C-1210-1074（重开） |
| `showcase_d4_mcts` | 8 | N4（建议新卡） | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| `showcase_i2_diffusion` | 4 | N4（同上） | showcase 旧 loop/stream 形状（I2 diffusion） | 新 N4 |
| `showcase_s1_stream_fib` | 2 | N4（同上） | showcase 仍用 yield（S1 stream_fib） | 新 N4 |
| `showcase_s2_first_step_gradient` | 1 | N4（同上） | showcase 旧 loop 数组形状（S2 train_curve） | 新 N4 |
| `step_counts` | 2 | C-1210-1087（已有卡） | ->last 后循环无 tape / loop 旧形状 | 附 C-1210-1087 |
| `tools.debugger` | 1 | N6（建议新卡） | debugger 仍未按 loop 值/帧迁移（8/26 checks） | 新 N6 |
| `tools.inspect_reuse` | 2 | N3（建议新卡） | 2198a057b0 给 COPIES 加字段；验证脚本按旧 12 字段 | 新 N3 |
| `tools.selfchecks` | 4 | C-1208-305（1）；C-1208-310（2）；C-1210-1125（1） | 夹具/环境债（缺 components.json / scripts / hook 契约） | 附 4 张既有卡 |
| `trans.canon_order` | 1 | C-1210-1074（已结，建议重开） | loop 旧形状（pair.0 of tuple array） | 附 C-1210-1074（重开） |
| `trans.cml` | 2 | C-1210-552（2）；C-1210-1074（1 条混合） | 打印器不能打印收集数组的 loop；order_edges 旧形状 | 附 C-1210-552 / C-1210-1074 |
| `trans.cpp` | 3 | C-1216-25（候选） | C-1216-25/C-1216-23 常量发射候选；slow 未复量 | 候选覆盖，需复量 |
| `trans.jgir` | 1 | C-1210-1074（同上） | loop 输出类型变为序列（JSON outputType） | 附 C-1210-1074（重开） |
| `trans.port_fill_metadata` | 1 | C-1210-1074（同上） | loop rows 的 value_type 变为序列 | 附 C-1210-1074（重开） |
| `transforms` | 2 | C-1210-1054（已合 12-13） | transpose 无 std:struct/last_arr 规则；->last 后新撞上 | 附 C-1210-1054（按设计或用例迁移） |
| `tutorial.examples` | 2 | N5（建议新卡） | 教程 05_loops/05_exercise 仍旧 loop 形状 | 新 N5 |

## 建议新卡（6 列行，编号写 C-NEXT）

| 编号 | 标题 | 现象/读数 | 判据 | 在做/车道 | 日期 |
|---|---|---|---|---|---|
| C-NEXT | [N1] GC 大对象 kind 未按槽对齐（V2；gpu.tiles 6 条） | gpu.tiles 的 aggregate_outputs / scalar_arithmetic / value_gradient × jit/nvm 6 条：GC heap verification failed before after pass std::jit\|std::nvm；The size a large object kind states is not slot-aligned \| region=auto.large；gc_debug.cpp:195/258。 | 6 条转绿；gpu.tiles 不再出现 GC heap verification；不关校验、不放宽断言；0 构建；porcelain 0。归 C-1210-1379（V2）子项。 | 未派 | 2026-12-16 |
| C-NEXT | [N2] mm.capacity 三例仍钉旧 == 诊断 | 6d0de60fe4 后建议为 raise it with --spaces graph_mb=<megabytes> (it is 1 now)；capacity.graph_limit_diagnostic / meta_limit_diagnostic / perm_limit_diagnostic 仍期望 ==（capacity.plan.toml:130,144,158）。 | 三例按单 = 更新后绿；不改产品文案；失败仅期望漂移；porcelain 0。 | 未派 | 2026-12-16 |
| C-NEXT | [N3] inspect COPIES/reuse 两例字段数过期 | 2198a057b0 给 COPIES 摘要加了 in-place/by-count/declared/copied/undecided；验证脚本仍按旧 12 字段（fields.length === 12），实得 14 字段；inspect.copies_does_not_carry_the_new_reading 与 inspect.reuse_and_copies_together 两红。 | 两例按新字段更新，仍验证 --copies 不泄漏 REUSE、摘要计数等于 update 行；不删断言；porcelain 0。 | 未派 | 2026-12-16 |
| C-NEXT | [N4] showcase 五例仍按 yield/loop 旧形状（16 条） | showcase_d4_mcts 8、showcase_i2_diffusion 4、showcase_s1_stream_fib 2、showcase_s2_first_step_gradient 1、gpu.c2 1；yield 退役 / loop 值迁移后示例未迁：UnresolvedReference、ReturnTypeMismatch、TypeNotIndexable、snapshot。 | 16 条逐条迁成新形状；不删测试、不把期望改回旧形状；showcase 源文件与例子同步；0 构建；porcelain 0。 | 未派 | 2026-12-16 |
| C-NEXT | [N5] stdlib @example 与教程 05 示例 3 条 | docs.links 新测试 a062a8c410：5/842 @example 不编译（prelude.cml:1132 concat 泛型；stream.cml:26/71/104 loop/stream；types.cml:488 is_same 语法）；tutorial.examples 05_loops/05_exercise 仍旧 loop。 | docs 测试 0/842 失败、tutorial 两例转绿；修正示例或实现，逐条给旧→新原文；不删测试；porcelain 0。 | 未派 | 2026-12-16 |
| C-NEXT | [N6] debugger 的 loop 帧（8/26 checks 红） | debugger.loop_frames：loop 值/帧形状迁移后 8/26 检查失败；未找到直接覆盖的既有卡。 | 26/26 检查绿；给出 loop 帧与旧帧的对应；不删检查；0 构建；porcelain 0。 | 未派 | 2026-12-16 |
| C-NEXT | [N7] GPU slow 条目 host_effect_synchronises 缺 profile 构建门 | modules.tiles::gpu_scope.host_effect_synchronises 用 std::profile json=...，plan 无 build=[profile]，release 跑出 profile not recorded，无 profile.json；skip_unless 只查 CUDA。 | 补 build=[profile]（或在无 profile 时按门跳过/去掉 profile 断言）；daily-all 不因环境出红；不把环境红算产品；porcelain 0。 | 未派 | 2026-12-16 |

说明：N1 与 `C-1210-1379`（值表示 V2，在做）同因，可直接作为该卡子项；N4/N5 是测试与示例迁移，不是产品语义新决定；N7 是构建/跳过门，不建议派产品实现车道。

## 既有卡动作清单（不另开新卡的 67 行）

- **`C-1210-1074`（已结，建议重开；20 行 / 12 族）**：`gpu.tiles counted_while_device` / `multi_state_loop_device`、`linear.order_edges_regions` 4、`para.exec_pred` 4、`compile.unused_values`、`consistency.values`、`mm.gc_pacing adopted_block`、`reduce_layout_counts`、`modules.onnx export_loop_cond/for`、`trans.cml`（order_edges 那条混合）、`trans.canon_order`、`trans.jgir`、`trans.port_fill_metadata`。该卡说的“用例侧基本迁完，不再出活”被这 20 行推翻；建议重开并逐族迁完。若流程上不宜重开已结卡，就只开一张“循环旧主张残余”卡接这 20 行。
- **`C-1210-1379`（在做；6 行 N1 另计 + 2 行 `mm.graph_space`）**：N1 的 GC 槽对齐是 V2 的直接产物；`encoded_graph_is_released` / `grad_in_a_loop` 需按 V2/GC 图空间账本复量后再二分，若 V2 卡不收，再把这 2 行单开。
- **`C-1210-1073`（未派；5 行）**：`nested_loop_state`、`static_loop_device`、`nofallback.loop_is_a_segment`、`gpu.transformer one_sgd_update`（`len_arr` 变体）、`modules.tiles gpu_scope.placement_with_a_device`。卡面目前点名 `last_arr`；`len_arr` 与 `nofallback` 的 loop segment 判据要一并扩进卡，或由持卡人明确“各自另开”。
- **`C-1210-1309`（未派/待派；6 行）**：`opt.camel_passes camel_passes.dce.property`、`opt.extract_after_saturate` 3、`opt.progen` 2。该卡原名单写的是 22 条 opt/compile；先核这 6 条是否在它的名单里，尤其 `spectral_norm` 与 `dce.property`，不在就扩卡。
- **`C-1210-1076`（3 行）/ `C-1210-1190`（3 行）**：`ort_array_fold`、`ort_each_map`、`ort_each_map_dynamic` 是导出未降级，随 1076；`loop_collect_*` 3 条随 1190。`export_loop_cond/for` 的实际失败是 `export_loop_node.cml` 的 loop 旧形状（ReturnTypeMismatch），归 `C-1210-1074`，不是 1076；迁完形状后若仍撞导出拒绝，再转 1076。
- **`C-1210-1235`（2 行）**：`compile.stream interval_loop_not_materialised` / `unfold_gir`；与该卡“stream.cml 四处 + 连带用例同枝迁完”同因。
- **`C-1210-1446`（1 行，signal）**：`compile.tagged pipeline.fallible.prl` 的 SIGABRT 正落在 `taskflow_frame_pool.cpp:149` 的 `checkNoActiveFrames`；该卡把 acquire/退役竞态列为独立缺陷在修，而这次 Guard 命中与该读数相矛盾，需持卡人按原判据复量，不要把这 1 行并进别的入卡。
- **`C-1210-1054`（2 行）**：`transforms transpose_unread_state_answers_zero.{jit,prl}`；`->last` 迁移后新用例撞上“transpose 无 `last_arr` 规则”。卡面说“要长度就用 vjp”；先定“按设计拒绝 + 改用例”还是“补 transpose 规则”，不要直接把期望改回旧 shape。
- **`C-1216-25`（3 行，候选）**：`trans.cpp` 三个 slow 窄例；该卡已落 integration，但只在 fast 层量过，没量慢层 `narrow_*`。先复量；若仍红，再按 `C-1210-1074` 或新卡接。
- **`C-1210-1074` 之外的旧卡**：`C-1210-1091`（autodiff slow `.tape`，已有卡）、`C-1210-1087`（step_counts）、`C-1210-815`（jit_framed）、`C-1210-813`（gc_pacing）、`C-1210-552`（cml 打印器）、`C-1210-598`（diag coverage）、`C-1210-1216`（exemplars 图号）、`C-1208-305/310` 与 `C-1210-1125`（selfchecks）逐条附。
- **旧 GPU 卡 `C-1204-242`（3）、`C-1204-243/244`（各 1）、`C-1204-248`（1）**：见下节；可能只是 12-11 旧趟因 CUDA 门未执行，不应先算新回归。

## 特别检查

### 1) `compile.tagged :: pipeline.fallible.prl`（唯一 signal）

唯一 `signal`：`SIGABRT (rc=134)`，stderr 为 `Camel Invariant Violation`，`Location: ../src/stdlib/std/prl/taskflow_frame_pool.cpp(149)`，`Function: TaskflowFramePool::checkNoActiveFrames`，`Guarantee: !isActive(frame)`；与 `C-1210-1446` 的 Guard 同址。旧 12-11 表没有 signal。该卡把 acquire/退役竞态列为独立缺陷在修；这次 Guard 命中至少说明该判路仍可触发，建议持卡人先复量，不把它当 loop 旧期望。

### 2) `compile.diag_catalog :: catalog.coverage_zero`

`coverage 1 problem(s)`：`RuntimeDiag::RangeWithoutEnd` is cited by a test and `src/kernel/diagnostics/registry.tsv` declares no such code；另 `RuntimeDiag::IOError` 作为动态 kind 渲染但未被 registry 声明（这一条单列，不计入 coverage 的 1 problem）。`RangeWithoutEnd` 来自开区间诊断系列（窗口内 `8a1b781e30` / `b83cde827e` 等），旧卡 `C-1210-598` 已覆盖 coverage 检查本身，`C-1210-1258/1283` 覆盖开区间诊断；建议在 `C-1210-598` 下补 registry 条目或按既有约定给测试豁免，不为此再开产品卡。

### 3) `tools.selfchecks` 4 条

- `ast_hashes_base` → `C-1208-305`（夹具复制漏 `scripts` 依赖的既有类）；`push_trace_range` → `C-1208-310`；`hook_checker_contract` → `C-1210-1125`；`oversight_items` 的 `measure.js copied alone` 读 `reading-scope.mjs` 时缺 `cmake/components.json`，按 `C-1208-310` 的夹具债务扩卡。
- 旧 12-11 有 7 条 selfchecks 红（`architecture_guards`、`child_cpu`、`gates_timeout`、`merge_batch_*` 3、`pre_push_tag_fast`），这 20 条消失红里它们已全绿；新 4 条是另一组已知夹具/契约债，不是同一批回归。

### 4) GPU / tiles（19 + 2 条）

- **6 条新 GC 校验（N1，gpu.tiles × jit/nvm × aggregate_outputs/scalar_arithmetic/value_gradient）**：`GC heap verification failed ... The size a large object kind states is not slot-aligned`；不是 CUDA skip 条目，旧表也没有，按值表示 V2 的真实新回归处理。
- **7 条设备/loop**：`C-1210-1073` 5 条（嵌套/静态 loop、nofallback loop segment、transformer `len_arr`、modules.tiles placement `last_arr`）+ `C-1210-1074` 2 条（`counted_while_device` / `multi_state_loop_device` 的旧 ReturnTypeMismatch）；其中多个是 GPU 门条目。
- **6 条旧 GPU 卡**：`gpu.tiles_gelu/layer_norm/softmax` 3 条（`C-1204-242`）、`gpu.tiles loop_boundaries_faults_permissions`（`C-1204-244`）、`returned_loss_pullback`（`C-1204-243`）、`gpu.range_metadata`（`C-1204-248`）。它们有 CUDA skip 或依赖 GPU 算子的旧卡；旧 12-11 表没有它们，可能是旧趟未跑到 GPU，而不是 12-16 新回归。**旧 summary 缺失，不能确认 12-11 是 PASS 还是 SKIP；先按旧卡复量，不新开。**
- **`modules.tiles` 另 2 条**：`gpu_scope.host_effect_synchronises` 是 profile 门/夹具（N7）；`gpu_scope.placement_with_a_device` 是 `C-1210-1073`。
- **`gpu.c2` 的 `c2_training_cpu_cuda` 归 N4（showcase）**：c2 的 `tree_reduce` 已移除/loop 解构未迁；先迁 showcase，不单独开 GPU 卡。

### 5) `para.exec_pred loop.*` 4 条

`loop.nvm`、`loop.prl`、`loop.prl_fanout_all`、`loop.prl_no_bytecode` 都是旧主张“loop 末态是标量”对新形状的错；`C-1210-1074` 已结但漏了这 4 条，归其重开。另 `C-1210-1216` 曾把 `para/exec_pred` 的 `__g_` 钉子改成构造期规范化；本次是语义期望，不是图号钉子，不并到 1216。

### 6) `docs.links` / `tutorial.examples`

- `docs.links` 只有 1 条新红，但背后是**新测试** `docs.snippets_the_standard_library_examples_compile`（`a062a8c410`）：把 842 个 `@example` 纳入编译后 5 个失败：`prelude.cml:1132`（`concat` 泛型 `T[]` 未匹配 int[]）、`stream.cml:26/71/104`（loop/stream `ReturnTypeMismatch`）、`types.cml:488`（`is_same::<lift::<...>>` 解析器报缺 `>`）。这不是 12-11 已有的测试，不能算旧回归；归 N5。
- `tutorial.examples` 两条 `05_loops` / `05_exercise` 是旧 loop/yield 形状的示例快照；与 N5 同卡，不和 `docs.links` 拆成两卡。

### 7) showcase（16 条，N4）

`showcase_d4_mcts` 8、`i2_diffusion` 4、`s1_stream_fib` 2、`s2_first_step_gradient` 1、`gpu.c2` 1；`yield` 退役与 loop 值迁移后，示例文件与测试期望没有跟着迁。归 N4 一张卡，覆盖所有 showcase 例子；不按族拆 5 张。

### 8) `mm.capacity` 与 `tools.inspect_reuse` 是测试期望漂移

- `mm.capacity` 3 条：`6d0de60fe4`（12-12，`mm: the exhaustion advice prints the option spelling once`）把模板从 `==` 改成单 `=`；三条期望仍写 `==`。改期望（N2），不改产品。
- `tools.inspect_reuse` 2 条：`2198a057b0`（12-14）给 `COPIES` 摘要加了 `in-place/by-count/declared/copied/undecided`；验证脚本仍按旧 12 字段，实得 14 字段。注意这不是“REUSE 泄漏到 --copies”的语义失败；修验证脚本字段数（N3），保留“不泄漏 REUSE、摘要计数=update 行”的牙齿。

### 9) 已结的 `C-1210-1074` 残余（总账）

`C-1210-1074` 说“用例侧基本迁完，不再出活”，但本次 20 行、12 族仍是旧 loop 主张（TypeNotIndexable / ReturnTypeMismatch / NoMatchingFunction / JSON 输出类型 / 打印器以外的那条；含 ONNX `export_loop_cond/for` 与 GPU `multi_state_loop_device`）。这说明“按行迁”漏了这些用例族；建议重开并逐族给出“旧断言 → 新断言”，不要再把 `->last` 机械加到需要序列的地方。

## 20 条消失红：没有看错删/改名的

20/20 的测试名仍在当前 `test/plans` 中（用 `name = "<test>"` 精确查），没有一条是删除或改名后“莫名消失”；它们只是 12-16 不再红。逐条：

`compile.stream/stream.interval_loop_cml`；`feat.tools.exit_reporting/runner.exit_reporting_names_the_signal`；`gpu.tiles/nofallback.operator_without_a_program_is_a_compile_error`；`tools.debugger/debugger.dap_session`；`tools.plan_refs/plan_refs.counted_box`、`plan_refs.last_use_column`；`tools.selfchecks/selfchecks.architecture_guards`、`child_cpu`、`gates_timeout`、`merge_batch_build_touch`、`merge_batch_docs_only`、`merge_batch_split`、`pre_push_tag_fast`；`transforms/vjp_api.the_two_tables_are_compared`；`modules.graph_facts/persistence_round_trip`；`modules.stdlib_registry/registry.parameter_types_match`、`result_types_match`、`signatures_match`；`para.exec_pred/linear.predecessors`、`sync_block.predecessors`。

特别看：`gpu.tiles nofallback.operator_without_a_program_is_a_compile_error` 还在 `gpu.tiles.plan.toml` 里且已绿；`tools.debugger debugger.dap_session` 还在 `debugger.plan.toml` 里且已绿；`compile.stream stream.interval_loop_cml` 还在 `stream.plan.toml` 里且已绿，而新红是它的兄弟 `interval_loop_not_materialised`；`para.exec_pred` 的旧 `linear/sync_block.predecessors` 也还在、已绿，新红是 `loop.*` 4 条。没有发现“被删/被改名”的消失红。`C-1210-1047` 的 yield/generator 有意退役不在这 20 条里。

## integration 尖的窄核（只查窗口，不跑整层）

`bd548983a8..fac587cd48` 共 41 个提交。非 `internal/` 的面只有：`C-1216-25`（`5e7764a3b8`，C++ 发射器常量）、`C-1216-29`（`7eee6d7edd`，计划链事实）、`f5a6010974`（oversight 空闲提示/测试），以及若干 docs/spec；其余是 item 记账。没有 loop/stream/showcase/docs 示例/GPU/测试计划的修复提交。

- `C-1216-25` 的已有读数只在 fast：`trans.cpp` fast 53=46 pass/7 红不变、`compile.stream` fast 94=87/7；没有慢层 `narrow_one_program_twenty_times` / `narrow_reductions_*` 的 0 红读数，所以 `trans.cpp` 3 行只能标“候选覆盖，需复量”。
- 交回时 `origin/integration` 已前进到 `e27c8db28d`（`fac587cd48` 之后 34 个提交）。`fac..e27c` 的非 `internal/` 改动只有 `test/plans`、`docs/design/release/reference/streams.cn.md` 与 `test/selection/coverage-table.json`，没有 `src/` 或 `test/cases/`；不改变本报告的来源判断，但 e27c 上没有整层读数，不能替它宣称转绿。卡状态按本枝基 fac 的 backlog。
- 其余新红在 `fac587cd48` 上未看到被覆盖；这不是全树重跑结论，只是窄核。没有构建/测试命令被本报告执行。

## 逐行归属（101 行）

行号按 12-16 表 `# new` 顺序；`首个失败/判据` 取自失败产物或顶层读数；`来源类` 是窗口内最可能的类/候选。

| # | 族 | test | 首个失败/判据（简） | 卡/去向 | 来源类 | 处置 |
|---:|---|---|---|---|---|---|
| 1 | `compile.diag_catalog` | `catalog.coverage_zero` | coverage 1 problem: `RuntimeDiag::RangeWithoutEnd` cited by test, registry declares no such code | C-1210-598 | RangeWithoutEnd 被用例引用但 registry 无码（开区间诊断系列） | 附 C-1210-598 |
| 2 | `compile.stream` | `stream.interval_loop_not_materialised` | ReturnTypeMismatch: loop returns int.., declared int (stdout missing 2000000) | C-1210-1235 | stream.cml loop-space/interval 形状迁移 | 附 C-1210-1235 |
| 3 | `compile.stream` | `stream.unfold_gir` | ReturnTypeMismatch: iterate returns ((int, int)?)[] vs (int, int)?.. | C-1210-1235 | stream.cml loop-space/interval 形状迁移 | 附 C-1210-1235 |
| 4 | `compile.tagged` | `pipeline.fallible.prl` | signal SIGABRT (rc=134); taskflow_frame_pool.cpp:149 checkNoActiveFrames | C-1210-1446 | SIGABRT at taskflow_frame_pool.cpp:149 checkNoActiveFrames | 附 C-1210-1446（重开） |
| 5 | `compile.unused_values` | `unused_values.one_input_one_answer` | TypeNotIndexable / "one input, one answer: PASS" not printed | C-1210-1074 | loop 旧形状（TypeNotIndexable） | 附 C-1210-1074（重开） |
| 6 | `consistency.values` | `value.deep_enum_chain.fvm` | TypeNotIndexable: (int, Chain)[] | C-1210-1074 | loop 旧形状（deep enum chain） | 附 C-1210-1074（重开） |
| 7 | `docs.links` | `docs.snippets_the_standard_library_examples_compile` | 5 of 842 @example sources fail (prelude/stream/types) | N5 | 新测试 a062a8c410 首读：5/842 @example 不编译 | 新 N5 |
| 8 | `exemplars` | `05_effect_order` | golden expects __g_63__; actual __g_59__ | C-1210-1216 | GIR 重新编号：__g_63__→__g_59__（4 个全局图） | 附 C-1210-1216 |
| 9 | `exemplars` | `08_structured_control_flow` | golden expects __g_63__; actual __g_59__ | C-1210-1216 | GIR 重新编号：__g_63__→__g_59__（4 个全局图） | 附 C-1210-1216 |
| 10 | `gpu.c2` | `c2_training_cpu_cuda` | showcase c2 train.cml: tree_reduce not exported + loop destructuring | N4 | showcase c2 迁移漏项（tree_reduce 不再导出 + loop 解构） | 新 N4 |
| 11 | `gpu.range_metadata` | `range_used_only_for_plan` | GpuScopeUnsupported: std:struct/range has no device program; TILES_PLACEMENT gpu_required=5 / gpu=0 | C-1204-248 | 旧 GPU range 元数据族红；std:range/to_range 无设备程序 | 附旧卡（复量） |
| 12 | `gpu.tiles` | `aggregate_outputs.jit` | GC heap verification: large object kind states not slot-aligned (std::jit) | C-1210-1379（新 N1） | Value repr V2：GC 大对象 kind 未槽对齐 | 新 N1 |
| 13 | `gpu.tiles` | `aggregate_outputs.nvm` | GC heap verification: large object kind states not slot-aligned (std::nvm) | C-1210-1379（新 N1） | Value repr V2：GC 大对象 kind 未槽对齐 | 新 N1 |
| 14 | `gpu.tiles` | `counted_while_device` | TypeNotIndexable/ReturnTypeMismatch: counted while loop returns (f32[3], int)[] vs (f32[3], int) | C-1210-1074 | loop 值/test 签名仍旧形状（ReturnTypeMismatch） | 附 C-1210-1074（重开） |
| 15 | `gpu.tiles` | `loop_boundaries_faults_permissions` | missing "neighboring GPU regions preserved PASS" / LOOP CPU boundaries (old GPU card) | C-1204-244 | 旧 GPU 算子族红；CUDA 门可能 12-11 未跑 | 附旧卡（复量） |
| 16 | `gpu.tiles` | `multi_state_loop_device` | ReturnTypeMismatch: multi_state loop returns (float, float)[] vs (float, float) | C-1210-1074 | loop 值/test 签名仍旧形状（ReturnTypeMismatch） | 附 C-1210-1074（重开） |
| 17 | `gpu.tiles` | `nested_loop_state` | tiles:inspect no device program for twice; nonempty recurrence must retain its result | C-1210-1073 | tiles:inspect 要求纯静态 For / 设备无程序 | 附 C-1210-1073 |
| 18 | `gpu.tiles` | `nofallback.loop_is_a_segment` | segments empty; excluded reasons inside_loop / unsupported_loop_form | C-1210-1073 | loop 未成 segment（unsupported loop form） | 附 C-1210-1073 |
| 19 | `gpu.tiles` | `returned_loss_pullback` | verify TypeError reading slice (old GPU card) | C-1204-243 | 旧 GPU 算子族红；CUDA 门可能 12-11 未跑 | 附旧卡（复量） |
| 20 | `gpu.tiles` | `scalar_arithmetic.jit` | GC heap verification: large object kind states not slot-aligned (std::jit) | C-1210-1379（新 N1） | Value repr V2：GC 大对象 kind 未槽对齐 | 新 N1 |
| 21 | `gpu.tiles` | `scalar_arithmetic.nvm` | GC heap verification: large object kind states not slot-aligned (std::nvm) | C-1210-1379（新 N1） | Value repr V2：GC 大对象 kind 未槽对齐 | 新 N1 |
| 22 | `gpu.tiles` | `static_loop_device` | GraphNoDeviceProgram: tiles:source requires a pure static For loop | C-1210-1073 | tiles:source 对 recurrence 无设备程序 | 附 C-1210-1073 |
| 23 | `gpu.tiles` | `value_gradient.jit` | GC heap verification: large object kind states not slot-aligned (std::jit) | C-1210-1379（新 N1） | Value repr V2：GC 大对象 kind 未槽对齐 | 新 N1 |
| 24 | `gpu.tiles` | `value_gradient.nvm` | GC heap verification: large object kind states not slot-aligned (std::nvm) | C-1210-1379（新 N1） | Value repr V2：GC 大对象 kind 未槽对齐 | 新 N1 |
| 25 | `gpu.tiles_gelu` | `gelu_operators` | missing "GELU CPU/CUDA forward and gradient bits passed" | C-1204-242 | 旧 GPU 算子族红；GIR 无 tiles:run_preferred_resident | 附旧卡（复量） |
| 26 | `gpu.tiles_layer_norm` | `layer_norm_operators` | missing "layer norm CPU/CUDA forward and all gradient bits passed" | C-1204-242 | 旧 GPU 算子族红；GIR 无 tiles:run_preferred_resident | 附旧卡（复量） |
| 27 | `gpu.tiles_softmax` | `softmax_operators` | missing "softmax CPU/CUDA boundaries and gradient bits passed" | C-1204-242 | 旧 GPU 算子族红；GIR 无 tiles:run_preferred_resident | 附旧卡（复量） |
| 28 | `gpu.transformer` | `one_sgd_update` | Python verify missing cuBLAS attention/FFN and "both losses and all 16 parameter updates agree" | C-1210-1073（建议扩范围） | 设备侧无 std:struct/len_arr 设备程序 | 附 C-1210-1073 |
| 29 | `linear.jit_framed` | `framed.loops.regions.lowered` | loop rounds reported helper, expected native rounds | C-1210-815 | loop 值迁移后 JIT 帧退为 helper（非 native rounds） | 附 C-1210-815 |
| 30 | `linear.order_edges_regions` | `order_edges_regions.fvm` | unexpected output / exit (NoMatchingFunction int + int[]) | C-1210-1074 | loop 序列后 int + int[]（原 loop 旧形状） | 附 C-1210-1074（重开） |
| 31 | `linear.order_edges_regions` | `order_edges_regions.gir` | empty JSON output (gir failed; NoMatchingFunction int + int[]) | C-1210-1074 | loop 序列后 int + int[]（原 loop 旧形状） | 附 C-1210-1074（重开） |
| 32 | `linear.order_edges_regions` | `order_edges_regions.jit` | unexpected output / exit (NoMatchingFunction int + int[]) | C-1210-1074 | loop 序列后 int + int[]（原 loop 旧形状） | 附 C-1210-1074（重开） |
| 33 | `linear.order_edges_regions` | `order_edges_regions.prl` | unexpected exit 1 (NoMatchingFunction int + int[]) | C-1210-1074 | loop 序列后 int + int[]（原 loop 旧形状） | 附 C-1210-1074（重开） |
| 34 | `mm.capacity` | `capacity.graph_limit_diagnostic` | expects `--spaces graph_mb==`, actual single `=` | N2 | 6d0de60fe4 改成单 =，三例期望仍旧 == | 新 N2 |
| 35 | `mm.capacity` | `capacity.meta_limit_diagnostic` | expects `--spaces meta_mb==`, actual single `=` | N2 | 6d0de60fe4 改成单 =，三例期望仍旧 == | 新 N2 |
| 36 | `mm.capacity` | `capacity.perm_limit_diagnostic` | expects `--spaces perm_mb==`, actual single `=` | N2 | 6d0de60fe4 改成单 =，三例期望仍旧 == | 新 N2 |
| 37 | `mm.gc_pacing` | `gc_pacing.adopted_block` | TypeNotIndexable; no gc_block_adopted result line | C-1210-1074 | loop 旧形状（TypeNotIndexable） | 附 C-1210-1074（重开） |
| 38 | `mm.gc_pacing` | `gc_pacing.versions_bounded_1e4` | only 7 collections in ten times the rounds | C-1210-813 | GC pacing 只 7 次 collection，阈值/步进已变 | 附 C-1210-813（复量） |
| 39 | `mm.graph_space` | `graph_space.encoded_graph_is_released` | GRAPH_RELEASE before=2576 after=648880 (encoded=646560); space grew | C-1210-1379 | V2/GC 图空间 after 仍增长（候选，待二分） | 附 C-1210-1379（复量） |
| 40 | `mm.graph_space` | `graph_space.grad_in_a_loop` | graph_used_kb=15592 / held graph space | C-1210-1379 | 图空间持有 15592 KB（候选 V2/GC，待二分） | 附 C-1210-1379（复量） |
| 41 | `mm.graph_space` | `graph_space.grad_in_a_loop_fvm` | bytecode vector 53075 entries held | C-1210-707 | loop 值后 bytecode vector 53075 条 | 附 C-1210-707 |
| 42 | `modules.autodiff` | `loop_residual_grad.tape` | stdout does not contain 'tape.reverse'; stdout does not contain 'forward.fwd' | C-1210-1091 | loop 值/test 旧形状（TypeNotIndexable；slow 条目） | 附 C-1210-1091 |
| 43 | `modules.onnx` | `export_loop_cond` | ReturnTypeMismatch: export_loop_node.cml halve returns (int, f32[])[] | C-1210-1074 | loop 旧形状：export_loop_node.cml halve 返 (int, f32[])[] | 附 C-1210-1074（重开） |
| 44 | `modules.onnx` | `export_loop_for` | ReturnTypeMismatch: export_loop_node.cml total returns (int, f32[])[] | C-1210-1074 | loop 旧形状：export_loop_node.cml total 返 (int, f32[])[] | 附 C-1210-1074（重开） |
| 45 | `modules.onnx` | `ort_array_fold` | ort array fold: 1 failing (exported error value left unhandled) | C-1210-1076 | ORT array fold: 1 failing（each/array 导出未降级） | 附 C-1210-1076 |
| 46 | `modules.onnx` | `ort_each_map` | ort each map: 1 failing (exported error value left unhandled) | C-1210-1076 | ORT each map: 1 failing（each 导出未降级） | 附 C-1210-1076 |
| 47 | `modules.onnx` | `ort_each_map_dynamic` | ort each map dynamic: 1 failing (exported error value left unhandled) | C-1210-1076 | ORT each map dynamic: 1 failing（each 导出未降级） | 附 C-1210-1076 |
| 48 | `modules.onnx_loop_collect` | `loop_collect_forward_main.ort` | stdout does not contain 'onnx.checker full_check ok'; stdout does not contain 'budget 0.5: rounds camel 2 ort 2'; stdout does not contain 'budget 100.0: rounds camel 6 ort 6' | C-1210-1190 | 导出层：携带值长度不可命名 / append 未降级 | 附 C-1210-1190 |
| 49 | `modules.onnx_loop_collect` | `loop_collect_ort` | stdout does not contain 'camel [4] [1, 2, 3, 4] ort [4] [1, 2, 3, 4]'; stdout does not contain 'camel [6] [10, 20, 30, 40, 50, 60] ort [6] [10, 20, 30…; stdout does not contain 'ort loop co… | C-1210-1190 | 导出层：携带值长度不可命名 / append 未降级 | 附 C-1210-1190 |
| 50 | `modules.onnx_loop_collect` | `loop_collect_while_ort` | stdout does not contain 'camel [10] [0, 10, 20, 30, 40, 50, 60, 70, 80, 90] ort…; stdout does not contain 'camel [4] [0, 10, 20, 30] ort [4] [0, 10, 20, 30]'; stdout does not contain 'ort l… | C-1210-1190 | 导出层：携带值长度不可命名 / append 未降级 | 附 C-1210-1190 |
| 51 | `modules.tiles` | `gpu_scope.host_effect_synchronises` | verification output: Error: ENOENT: no such file or directory, open '/home/zjwe… | N7 | release 跑 std::profile，缺 profile.json（非 loop） | 新 N7（环境/门） |
| 52 | `modules.tiles` | `gpu_scope.placement_with_a_device` | output does not contain 'TILES_PLACEMENT {"body":"gpu-required","body_fact":"gp…; output does not contain 'value 57.0' | C-1210-1073 | std:struct/last_arr 无设备程序 | 附 C-1210-1073 |
| 53 | `opt.camel_passes` | `camel_passes.dce.property` | unused value: std:op/mul_l (g1n11) has no user | C-1210-1309 / C-1210-1116 | DCE 留下 mul_l（loop 值迁移后的死值；候选） | 附 C-1210-1309 |
| 54 | `opt.extract_after_saturate` | `extract_after_saturate.spectral_norm.greedy` | TypeNotIndexable: {v:float,c:int}[] (loop value) | C-1210-1309 | loop 值迁移（int + int[] 等，spectral_norm） | 附 C-1210-1309 |
| 55 | `opt.extract_after_saturate` | `extract_after_saturate.spectral_norm.plain` | TypeNotIndexable: {v:float,c:int}[] (loop value) | C-1210-1309 | loop 值迁移（int + int[] 等，spectral_norm） | 附 C-1210-1309 |
| 56 | `opt.extract_after_saturate` | `extract_after_saturate.spectral_norm.saturated` | TypeNotIndexable: {v:float,c:int}[] (loop value) | C-1210-1309 | loop 值迁移（int + int[] 等，spectral_norm） | 附 C-1210-1309 |
| 57 | `opt.progen` | `progen_fixed` | stdout lacks PASS/0 wrong; output contains FAIL | C-1210-1309 | loop 旧形状（TypeNotIndexable） | 附 C-1210-1309 |
| 58 | `opt.progen` | `progen_seed_4` | stdout lacks PASS/0 wrong; output contains FAIL | C-1210-1309 | loop 旧形状（TypeNotIndexable） | 附 C-1210-1309 |
| 59 | `opt.second_pass` | `second_pass.perf_fib_smoke` | timing ratio 14.21x > max 14x (opt#2 3930 ms) | 无卡（复量） | 待二分：计时比 14.21× > 14×（负载候选） | 复量/二分 |
| 60 | `opt.writings` | `opt.writings.two_effects_wall_clock` | expected free serial 1001 parallel 2002; actual parallel 1001 | 无卡（复量） | 待二分：parallel 两 effect 未重叠（调度/负载候选） | 复量/二分 |
| 61 | `para.exec_pred` | `loop.nvm` | expected loop after 8 / loop done 0; got [3, 4, 8] / [1, 0] | C-1210-1074 | loop 旧主张：期望末态标量，实得各轮序列 | 附 C-1210-1074（重开） |
| 62 | `para.exec_pred` | `loop.prl` | expected loop after 8 / loop done 0; got [3, 4, 8] / [1, 0] | C-1210-1074 | loop 旧主张：期望末态标量，实得各轮序列 | 附 C-1210-1074（重开） |
| 63 | `para.exec_pred` | `loop.prl_fanout_all` | expected loop after 8 / loop done 0; got [3, 4, 8] / [1, 0] | C-1210-1074 | loop 旧主张：期望末态标量，实得各轮序列 | 附 C-1210-1074（重开） |
| 64 | `para.exec_pred` | `loop.prl_no_bytecode` | expected loop after 8 / loop done 0; got [3, 4, 8] / [1, 0] | C-1210-1074 | loop 旧主张：期望末态标量，实得各轮序列 | 附 C-1210-1074（重开） |
| 65 | `reduce_layout_counts` | `reduce_layout.count` | TypeNotIndexable (loop value); "reduce layout counts: PASS" not printed | C-1210-1074 | loop 旧形状（TypeNotIndexable） | 附 C-1210-1074（重开） |
| 66 | `showcase_d4_mcts` | `guard.finished` | verification: "the refusal must say the position is over" | N4 | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| 67 | `showcase_d4_mcts` | `guard.no_playouts` | search.cml: ReturnTypeMismatch/TypeNotIndexable (yield/loop old shape) | N4 | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| 68 | `showcase_d4_mcts` | `guard.unreachable` | verification: "the refusal must say what is wrong" | N4 | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| 69 | `showcase_d4_mcts` | `mcts.selfplay.curve` | no self-play header line on stdout | N4 | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| 70 | `showcase_d4_mcts` | `search.block.fvm` | camel exited 1; expected d4 search output, got empty | N4 | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| 71 | `showcase_d4_mcts` | `search.empty.fvm` | camel exited 1; expected d4 search output, got empty | N4 | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| 72 | `showcase_d4_mcts` | `search.fork.fvm` | camel exited 1; expected d4 search output, got empty | N4 | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| 73 | `showcase_d4_mcts` | `search.win.fvm` | camel exited 1; expected d4 search output, got empty | N4 | showcase 旧 yield/loop 形状（D4 MCTS） | 新 N4 |
| 74 | `showcase_i2_diffusion` | `diffusion_step.seed7.default` | camel exited 1; "three steps, got 0" | N4 | showcase 旧 loop/stream 形状（I2 diffusion） | 新 N4 |
| 75 | `showcase_i2_diffusion` | `diffusion_step.seed7.prl` | camel exited 1; "three steps, got 0" | N4 | showcase 旧 loop/stream 形状（I2 diffusion） | 新 N4 |
| 76 | `showcase_i2_diffusion` | `diffusion_step.seed7.twice` | camel exited 1; got empty output | N4 | showcase 旧 loop/stream 形状（I2 diffusion） | 新 N4 |
| 77 | `showcase_i2_diffusion` | `diffusion_step.seed8.default` | camel exited 1; "three steps, got 0" | N4 | showcase 旧 loop/stream 形状（I2 diffusion） | 新 N4 |
| 78 | `showcase_s1_stream_fib` | `stream_fib.default.nvm` | camel exited 1; printed 1 line, expected 11 | N4 | showcase 仍用 yield（S1 stream_fib） | 新 N4 |
| 79 | `showcase_s1_stream_fib` | `stream_fib.default.prl` | camel exited 1; printed 1 line, expected 11 | N4 | showcase 仍用 yield（S1 stream_fib） | 新 N4 |
| 80 | `showcase_s2_first_step_gradient` | `train.twelve_rounds_library_curve_is_the_engine_curve.nvm` | camel exited 1; expected two curves, found 1 line | N4 | showcase 旧 loop 数组形状（S2 train_curve） | 新 N4 |
| 81 | `step_counts` | `step.count` | TypeNotIndexable / no tape; "step operator counts: PASS" absent | C-1210-1087 | ->last 后循环无 tape / loop 旧形状 | 附 C-1210-1087 |
| 82 | `step_counts` | `step.elementwise` | TypeNotIndexable / no tape; "step elementwise: PASS" absent | C-1210-1087 | ->last 后循环无 tape / loop 旧形状 | 附 C-1210-1087 |
| 83 | `tools.debugger` | `debugger.loop_frames` | 8 of 26 checks failed (loop frames) | N6 | debugger 仍未按 loop 值/帧迁移（8/26 checks） | 新 N6 |
| 84 | `tools.inspect_reuse` | `inspect.copies_does_not_carry_the_new_reading` | COPIES summary now 14 fields; verify counts old 12-field shape | N3 | 2198a057b0 给 COPIES 加字段；验证脚本按旧 12 字段 | 新 N3 |
| 85 | `tools.inspect_reuse` | `inspect.reuse_and_copies_together` | COPIES summary now 14 fields; verify counts old 12-field shape | N3 | 2198a057b0 给 COPIES 加字段；验证脚本按旧 12 字段 | 新 N3 |
| 86 | `tools.selfchecks` | `selfchecks.ast_hashes_base` | stdout does not contain ' checks, 0 failed' | C-1208-305 | 夹具漏 scripts/components.json | 附 C-1208-305 |
| 87 | `tools.selfchecks` | `selfchecks.hook_checker_contract` | stdout does not contain ' checks, 0 failed' | C-1210-1125 | hook 检查器契约 11 检查 1 红 | 附 C-1210-1125 |
| 88 | `tools.selfchecks` | `selfchecks.oversight_items` | stdout does not contain ' checks, 0 failed' | C-1208-310 | measure.js 单拷缺 cmake/components.json（新子项） | 附 C-1208-310（扩） |
| 89 | `tools.selfchecks` | `selfchecks.push_trace_range` | stdout does not contain 'push-trace-range: '; stdout does not contain ' checks, 0 failed' | C-1208-310 | 夹具漏 scripts/check-process-traces.mjs | 附 C-1208-310 |
| 90 | `trans.canon_order` | `unreachable_nodes_have_a_place` | missing canonical-form output (pair.0 on tuple array) | C-1210-1074 | loop 旧形状（pair.0 of tuple array） | 附 C-1210-1074（重开） |
| 91 | `trans.cml` | `print_and_recompile` | std::cml cannot print spin: loop collects arrays | C-1210-552 | std::cml cannot print spin: loop collects arrays | 附 C-1210-552 |
| 92 | `trans.cml` | `print_then_run_agrees_with_the_origin` | 2 differs: through_loop print refusal; order_edges int + int[] | C-1210-552 / C-1210-1074 | through_loop 打印拒绝；order_edges int+int[] | 附 C-1210-552 + C-1210-1074 |
| 93 | `trans.cpp` | `narrow_one_program_twenty_times` | missing "20 of 20: exit 0" | C-1216-25（候选） | C-1216-25 / C-1216-23 常量发射候选；慢层未复量 | 候选覆盖，需复量 |
| 94 | `trans.cpp` | `narrow_reductions_four_backends` | four-backend output differs (narrow tests) | C-1216-25（候选） | C-1216-25 / C-1216-23 常量发射候选；慢层未复量 | 候选覆盖，需复量 |
| 95 | `trans.cpp` | `narrow_reductions_needs_no_runtime` | did not translate: narrow_reductions.cml | C-1216-25（候选） | C-1216-25 / C-1216-23 常量发射候选；慢层未复量 | 候选覆盖，需复量 |
| 96 | `trans.jgir` | `gir_formats_and_json` | GIR formats and JSON v1: PASS absent (outputType sequence) | C-1210-1074 | loop 输出类型变为序列（JSON outputType） | 附 C-1210-1074（重开） |
| 97 | `trans.port_fill_metadata` | `port_names_and_fill_types` | port/fill metadata: PASS absent (value_type sequence) | C-1210-1074 | loop rows 的 value_type 变为序列 | 附 C-1210-1074（重开） |
| 98 | `transforms` | `transpose_unread_state_answers_zero.jit` | missing pullback outputs (transpose/last_arr refusal) | C-1210-1054 | transpose 无 std:struct/last_arr 规则（->last 迁移后新撞上） | 附 C-1210-1054（按设计或用例迁移） |
| 99 | `transforms` | `transpose_unread_state_answers_zero.prl` | missing pullback outputs (transpose/last_arr refusal) | C-1210-1054 | transpose 无 std:struct/last_arr 规则（->last 迁移后新撞上） | 附 C-1210-1054（按设计或用例迁移） |
| 100 | `tutorial.examples` | `tutorial.examples.05_exercise.fvm` | snapshot differs from golden | N5 | 教程示例仍写旧 loop/yield 形状 | 新 N5 |
| 101 | `tutorial.examples` | `tutorial.examples.05_loops.fvm` | output contains [Error]; snapshot differs from golden | N5 | 教程示例仍写旧 loop/yield 形状 | 新 N5 |

## 交付与约束

- 本报告为本任务唯一新增文件；未改 backlog、未改用例、未改代码；未构建、未跑测试、未 push。
- 报告所在枝 `docsgen/daily-all-new-reds-1216` 基于 `fac587cd48de555f6308f5267f9faa04e51f2956`；交回时实测 `git status --porcelain` 为 0 行；最终枝尖 SHA 见交回。
- 方法缺口：旧 12-11 `summary.json` 不在本机（旧 run 目录/board-archive 缺失），旧 100 条的 PASS/SKIP 不能分；CUDA 与 profile 门的新红只标“疑似旧趟跳过”，需持卡人复量后再定性。
