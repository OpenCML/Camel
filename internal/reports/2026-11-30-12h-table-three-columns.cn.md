# 12:00 那张表逐项三列（`D-1130-190`）

按负责人的要求，把 `internal/plans/2026-11-30-00-to-12.cn.md` 的八格细拆成小项，每项报三列之一：**① 已合入 integration**（给提交）；**② 已实现、枝上有读数、没合**（给枝、尖、读数、没合的原因）；**③ 没实现**（写做到哪）。

尖：`origin/integration 4644372063`（本页写于 12:3x，此前 `8c6a06cd70`），`origin/develop d4b3458189`。判据原文取自计划页行号；读数一律标出处。

## 格 1 遍即函数

| 小项 | 列 | 证据 |
|---|---|---|
| 调度遍局部执行 | **②** | `lane/scheduler-pass-diagnostic @ e161b11bb0`（16 笔，已换底）。读数：`feat/linear` 0 新红、`feat/modules` 10 红经对照为旧 golden。没合的原因：**没有枝面读数**（`D-1130-181` 口径），且"参数检查"那笔在换底里被上游吞掉、尚未重述 |
| 删七项名单 | **③** | 尖上查不到：`git grep sevenNames/PassRequest src` 空；前置只有 `09d4465062`「passes: what a pass knows about itself, not a table of its names」 |
| `time::timed` | **①（半）** | `7c756dc530`（06:47「a repetition is timed by `time::timed` and not by two clock reads」）已在 integration，`src/stdlib/perf.cml` 有 `time::timed`。**"经 `invoke`"那半没有**：`git grep invoke -- src/stdlib/perf.cml` 空 ⇒ 计时的入口仍是直接调用 |
| `bench::timeit` | **③** | `git grep 'bench::timeit' src` 空；没开工 |

## 格 2 `jit::compile`

| 小项 | 列 | 证据 |
|---|---|---|
| 改写半身 | **②** | `lane/jit-exec-onto-invoke @ cbeade58bb`（ahead 26）。含 `309dc18851`「the `jit` module, its operator and the pass that writes it」、`5ae69f75fb`「`jit:exec` refuses unless the backend has machine code for this version」；该枝带 `test/plans/feat/opt/jit_compile.plan.toml`、`feat/linear/jit_framed|jit_native|jit_without_codegen`、`feat/runtime/jit_refusal`。**没合的原因**：换底串未完成（`lane-parked-rebase`）+ 无枝面读数 |
| 内核接 `invoke` | **②** | 同一枝；尖上 `JitExecHasNoKernel` **只在两页文档里出现**（计划页与 12:00 报告），源码里 0 命中 ⇒ 与负责人核的一致：这一项**在枝上、不在尖上** |

## 格 3 SSA

| 小项 | 列 | 证据 |
|---|---|---|
| `ssa-path` 两笔 | **②** | `lane/ssa-path @ 2d4ef5e38f`（ahead 13）。两红按名存活：`var_read_before_region.default` / `.nvm`（读数 `0 2 \| 0 0 \| …`，机制=loop 携带状态，不是数组元素版本）。没合的原因：**红未修** |
| `ssa-residue` | **②** | `lane/ssa-residue @ 79daf85bf5`（ahead 34）。页已交（`2026-11-30-ssa-residue-what-was-counted-and-why-there-is-none.cn.md`）：词边界 64 行 / 无边界 1295 行、residue=0。没合的原因：该枝仍带上面两红、且落后尖 ≥4 笔未换底 |
| `fannkuch` 默认路径缺陷 | **③（有读数、没修）** | 今天复现：`fannkuch_v1_original` 在**默认降低**上 `n=2/3/4` 首跑与重跑都超时（`n=3/4` 探针上限 240 s），机制名 `DEFECT-nested-loop-array-write-read-stale`。**修正一条今天的误判**：现成缩小件 `test/cases/probe/arr_rmw_nested.cml`（`a[i]=a[i]+1`）在默认路径上是**绿的**（`2`、`3`，nvm/fvm 各一）⇒ 它不是复现件；真形状是 `count_flips` 里**两条独立语句先后落到同一元素**，缩小件正在按这个形状重建 |
| 整层 `--lowering ssa` 逐名比 | **③** | 没有读数。`--lowering` 选项在尖上（与负责人核得一致），但整层比对的 `-Tier all` 读数**没跑**（等宿主窗口；residue 页只给词边界计数，不是逐名比） |

## 格 4 `prl` 第 3 步

| 小项 | 列 | 证据 |
|---|---|---|
| 汇合撤回 | **①** | 在尖上：`gotovm.cpp:110-112` 的 `NEXT()` 今天已是 `if (currFrame->pendingFork() != nullptr) [[unlikely]] { fastVmDrainPendingFork(currFrame); }`（`51f02be5ec`） |
| **drain 条件化（本表原写的落点）** | **①（本来就不需要做）** | **这项没有对象**：原读数说"每条指令边界无条件 drain"是换底前的旧读数。唯一**无条件** drain 在 `label_RETN:339`，跑在"帧即将释放/返回"的边界上（待处理交接值必须此刻落到调用者槽里，否则写后释放）⇒ 门控它是**正确性问题**，不是性能开关。**派工已收回**，`anyForkPending()` 这个符号树里从来没有 |
| `-t 4` 连跑 20 次全过 | **③** | 没读数（20 次独立远程跑，车道上挂着） |
| `T_1/T_S ≤ 1.1` 与"4 线程快于单线程" | **③** | 没读数（工作站测量线）。今天只有**否证**：`T_4=41.6 ≥ T_1=37.2`（`taken=8`）。已改派成"先量 `W`（等待总时长）/`N`（次数）与分布，判'等 vs 并行度不足'"，判词阈值先定死：`W < 0.2×(T_4−T_1)` ⇒ 并行度不足；`W ≥ 0.5×(T_4−T_1)` ⇒ 在等 |

## 格 5 `fvm` 提速

| 小项 | 列 | 证据 |
|---|---|---|
| 帧持有执行计划 | **①** | `FrameLayout::execPlan` / `execPlanOwner`（`frame_layout.h:79/:88`）+ `execPlanAtVersion`（`exec_plan.h:569-577`，注释："第一次问把 store 的那份存进记录、之后是两次 load、不计账"）+ `planOf(frame)` 从帧的记录借（`operator_call.h:92-116`）；fvm 六个 `planOf(*cur)` 读同一条记录 |
| 版本缓存清理改摊还 | **①（更彻底：不再有清理）** | `version_state.cpp:31-48`："**This is the whole lifetime story, and it is why there is no table here any more.** A version that dies takes its state with it" ⇒ 没有表可清；落地 `5a29fd0e7b`（摊还）+ `c19fea9317`（版本状态随版本死） |
| `gc_soak` ×1.8 档 / `graph_space_grad` 首次之后均值 | **③** | 没读数。构建机对错已有：`gc_soak`+`graph_space` **28/28 绿**、红名单空（`bd224e5c18`）。计时已派测量线，与 E8 同一窗口一次排完 |

## 格 6 EACH

| 小项 | 列 | 证据 |
|---|---|---|
| `each` 基本形 | **①** | `src/stdlib/std.cml` 有 `each`；`opt.each_node` 3/3、`comprehension` 28/28（读数在 `31540227e1`，`lane/ssa-residue` 页） |
| W1/W2/W3/W5/W6 收尾合入 | **②/③ 混** | `each_find_value_slot` 计划面改动在 `lane/find-race-lowering`（见下）；其余 W 项的"收尾合入"**没有单一读数**，逐项读数在 `lane-ssa-residue` 的页里，我没法在尖上逐条确认已合 ⇒ 按"没读数"记 |
| W7 `find`/`race` 降级 | **②** | `lane/find-race-lowering @ f57a54d68d`（ahead 27，`src/stdlib/test/each.cpp 9/5` + `feat/opt/each_find_value_slot.plan.toml 29/0`）。今天的形状：`find`/`race` **只到解析**（`err_find_not_implemented.cml:1`）。没合的原因：无枝面读数、未换底 |

## 格 7 C7 与导出

| 小项 | 列 | 证据 |
|---|---|---|
| `model`/`run`/`save` 正例 | **①** | `src/stdlib/onnx.cml`：`model`（:78/:95/:96 三条 `@example`）、`save`（:78）、`run`（:113 `2.0->run<model: m>`，另有 `@example-fragment` 说明为什么不能写成一行）。`model_run_mlp` 在尖上（负责人核得一致），最近一次读数 `[PASS] 425.24 ms`、三跑 `154/148/3`、五数 stdout 43 B |
| 主案例反向导出 | **③** | 没实现：它等 `mrf-width-reduction` 落地后长出"收集"那半；那条枝 `d88756b1c0`（ahead 38）**未合** |
| `export_model` 阶段形式作用在根函数、删请求查找 | **②** | `lane/export-model-one-road` 换底后 `3f273fc088`（ahead 15）；车主手中 **122 个未提交文件**正在按目的分三笔提交。没合的原因：**无枝面读数**（旧尖 `5df79b2090` 那次 105 红已作废）+ 未提交态。附带已核：尖上 `pass_export.py` 的 `PROGRAMS:44` **仍含 `export_branch.cml`**，而车主枝上那份 `pass_export.py` 已有 **77/30** 的收紧 ⇒ 该用例腿的修法在枝上、不在尖上 |

## 格 8 缺陷

| 小项 | 列 | 证据 |
|---|---|---|
| `std::opt` 预算悬崖 | **③** | 改法已裁（`spent + calleeNodes > budget`，预算要同时约束"特化"与"内联"）。尖上只有既有的 `leftForBudget->calleeNodes`（`generic.cpp:2135`，属 11-29 的旧账），**不是这一笔**。读数：`B=1024→2048`，节点 `495→4204`、`0.32 s→51.3 s`。已派 `lane/opt-budget-cliff` |
| 块身份按内容哈希 | **②** | `lane/block-identity-by-content @ ea081a7251`（ahead 2），**已进合并队**；枝面读数 `1002/999/0/3`、**新增红 0** |
| 导出写了文件却返回失败码 | **① 已合入（改正）** | `580663b975`（04:50「导出把模型写到临时名，成功才改名成目标」）是 integration 祖先（`merge-base --is-ancestor` rc=0），`onnx_writer.cpp` 上之后没有更新的提交 ⇒ **没有另一半**。12:00 页上"修法未落"那句指格 8 的**预算悬崖**，不是这一件（该页已在此处更正） |

## 工作站测量线（W1–W4）

| 项 | 列 | 状态 |
|---|---|---|
| W1 RQ1 矩阵的 Camel 列 | ③ | 没读数。`dm/rq1-timing` 在尖上；测量线已开、未出初步版 |
| W2 E8 `heldGraph` 前后对照 | ③ | 没读数（在跑，与 `gc_soak`/`graph_space_grad` 同一窗口）。**一条已交的反向读数**：`lane/commit-walk` 的收窄在 E8（`grow.stage8_causal_attn`，200 步）上改前 3.54–3.65 s、改后 3.56–3.80 s（7.39 s 为负载尖峰），两次都 `[load] WARNING 1m load 32–46 > 8`（树：改前 `81d06b2a59`、改后 `248bcdc728`）⇒ **该判据没有正读数**，按"不劣化"记，另附机制读数（13,367 张被跳过的图里 0 张会变） |
| W3 运行时代价（P1、`fvm:bytecode`、调用阶段开销） | ③ | 没读数 |
| W4 `prl` C 类 `T_S/T_1/T_P` | ③ | 没读数；格 4 的前提（drain 条件化）本来已成立，可直接量今天的尖 |

## 一句话

**① 已合入**：`time::timed`（半）、`model`/`run`/`save`、fvm 两项（帧持有计划、无表可清）、块身份之外的导出退出码、`each` 基本形、`NEXT()` 的 drain 条件化（本来就有）。**② 在枝上**：`jit::compile` 两半、`ssa-path`、`ssa-residue`、`find`/`race` 降级、`export` 一条路、块身份、调度遍局部执行。**③ 没实现**：删七项名单、`bench::timeit`、`fannkuch` 默认路径、整层 SSA 比对、`prl` 20×/`T_*`、fvm 的计时判据、反向导出、预算悬崖、W1/W3/W4。