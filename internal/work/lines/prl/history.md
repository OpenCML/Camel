# 多线程执行（prl 线）记录

## 2026-12-24T13:12+08:00 开 P7/P8 五张卡（D-1224-90）
- 规格 `internal/work/release-0-3-0/prl-single-path-spec.cn.md` P7、P8；Taskflow 在 `src/` 已 0 命中，前置删除已完成。**开工前一次只读核对：P4–P6 还欠的判据列进本 history，欠的另开卡，不混进这五张**（lane-p6-audit 只读，在办）。
- 卡：**C-1216-579**（P7a，机器码从线程上下文寄存器取帧池、进程锁串行编译、入口与额外字原子发布、宽松原子调用计数；判据 `std::jit` 快层 new=0、`para` 一组 TSan 无报告）、**C-1216-580**（P7b after P7a，`std::prl jit=true`、含分叉图只编带帧代码、P>1 在分叉处退驱动；判据 jit 快层在 `prl jit=true` 上加跑 new=0）、**C-1216-581**（P8a，流图切段、段间有界队列、单线程逐元素推进；判据流用例在 `prl -t1` 与 nvm 一致、提前停先跑 ≤ 队列上限且无效应）、**C-1216-582**（P8b after P8a，段交空闲线程、只可自由安排的生产者先跑；判据 `-t16` 与 nvm 效应顺序逐字节相同、先跑计数 0）、**C-1216-583**（P8c after P8b，纯流两消费者共享生产者每元素一次、落后超上限脱离后结果对）。
- 速度目标不在构建机量，留工作站统一读。P7 与 P8 文件不重叠可两车道并行；**P7a 首发 lane-reds-448（C-1216-579）、P8a 首发 lane-p6-audit（C-1216-581），记在 prl 线名下，两条常驻、不因修红调走**。architecture 线照 C-1216-569 顺序，C-1216-509 与 C-557 一落就派。
- 顺带清“合过待关”：lane-fmt 只读核对 21 张（D-1224-90 时 26 张 − 1224-19 已关 5 张：C-562/561/540/558/559）的 done 判据，判据齐的关、缺读数写明缺哪一项。
- 卡面字数校：`node scripts/lines.mjs check` 曾报 10 张 over 200（含本轮前开的 569/572/576/563/571/574/575/570/544/578），已缩到 ≤200（过程移本 history 与各自 history），check 0。
## 2026-12-24T13:22+08:00 P4–P6 只读核对（D-1224-90；lane-p6-audit；读 origin/integration e11ba27b0f、源 ead41a3a25；未改文件）
**已满足**：P4 L428 `concurrent_recursion.prl` 8/8（`para/core.plan.toml`；C-340/C-553）；P4 L431 逐节点入口 0（P6 已删，无对象）；P4 L423 内容面（`graphIsHeavy`/`boundedLight`/`runEachInBlocks`/`Join::First/Fastest` 0 命中；`openRegion` 只剩 FVM）；P4 L432 已知红清单（C-340 10 条分级、EACH 11 条归 P5/C-366，D-1221-69 已裁）；P5 L443 嵌套 EACH 被拿走非零（`handoff.plan.toml#grain.each_nested_range` profile `each_taken>0`）；P5 L444 已知红修回（C-366 pin `4049a07aef` 0 新红；C-553 5/5）；P6 L452 代码量（C-435 pin `e33101640a` 净减 3,483）；P6 L453 Taskflow 0 命中（fast 234=205/11/18 new=0）；P6 L454 `Join::First/Fastest` 已删；P6 L455 测试去向（`internal/reports/2026-12-24-p6-audit.cn.md` 231 条/118 文件，归档 TSV `Camel-Archive cc697ab65c`）。
**欠（另开卡，不混 P7/P8）**：
- **C-1216-584**：P4/P5 速度（工作站统一读）：L426 `T_1/T_S` 全表、L427 加速矩阵（fib -t16≥6、merge_sort≥2、mc_pi≥2.23、asian_mc≥4.05、各段成本与三类时间）、P5 L440 `map_heavy -t16 T_S/T_P≥8`、L441 `merge_sort 1e8≥5×fvm -t1`、L445 `map_light -t1≤1.10`；C-444 只有单线程（1.03–1.05），`-t16` 现 0.59–0.63（C-461 锁修中）。
- **C-1216-585**：P4 L429b TSan 无报告（`para` 组与 `std::prl`；现仅 `work_pool/tsan_stress.cpp`）。
- **C-1216-586**：P4 L430 每线程 own/help/idle 与 CPU ≤1.1×(own+help)（现 `[prl] threads:` 只 busy/idle）。
- **C-1216-587**：P4 L429a `para -t16` 整组×20 输出相同（现只 3 条代表×20）。
- **C-1216-588**：P5 L442 EACH 四汇合/早停/最小故障在 `-t16` 全绿 + `prl-map-fault-order -t4×20` 同形用例。
- **C-1216-589**：P5 L443 可切 LOOP 运行用例（结果按下标、被拿走计数非零；现只有 plan_print `can_split=1`）。
- **挂现有卡**：P4 L429c `fanout_all=true` 全绿 → C-1216-345；**C-1204-258** 关账（机制已删，P6）→ backlog 已记；P6 L454 “删后重读不回退”依 584/585/586/587/588 补。
- P8a 起枝：lane-p6-audit 正在自 `e11ba27b0f` 起 `lane/C-1216-581-stream-segments`（树 `small-ints`，detached `851715a713` clean）。
## 2026-12-24T13:30+08:00 C-1216-461 归位（D-1224-93）
- **C-1216-461 已开进 prl 线**（`lines.mjs add`）：工作池交接不经共享锁（D-1223-17 七条）；剩 t2 CPU 1.40/1.42× 后续刀。**C-584 改 after C-461（等落地后工作站读一次、不提前读）并删去过期数字；C-586 排 461 后紧接**。
- **归属与尖（已落）**：首刀 `lane/C-1216-461-workpool-handoff` @ `637a783d23`（`3f9480438b`+`637a783d23`，105p 落，merge `c295f618b9`）；`lane/C-1216-461-plan-tables` @ `233cdc2354`（落 `b1270e227d`）；`lane/C-1216-461-position-list` @ `ec172abc8ffc`（落 `6a27dee9e1`）；C-465 落 105q（merge `998189e5d7`）。当前无在研枝。
- **七条改法 7/7 已做并随 637a783d23 落**：① 删 `wakeMutex_`/`wakeCv_`/`epoch_` 与 500 µs 轮询、原子停车位+parked 位图/searching；② 压记号；③ `JoinGroup` 单原子字；④ 空队列 `overflowCount`；⑤ per-worker 计数；⑥ 起 P−1 线程；⑦ `ChainTask`/fork 复用。落点读数：fib T1 .478/T16 .237、map_heavy .902/.409（CPU 2.797/5.500、忙 73.8%/84.0%），t1 不变慢；D-1223-29：bench 7 ns 放行、t2 CPU 1.40/1.42× 未达留后续刀。
- **更正**：P4–P6 审计引的「-t16 0.59–0.63」是 C-444 落前读数，不是现在；C-461 落点 -t16 已快于 -t1（2.0×/2.2×）。
- **派回 lane-exec-unify**（原车道，等 C-544 pin 期间空闲）：先按 C-444 同法重读当前尖 `-t1/2/4/8/16`（fib/map 墙钟+CPU），再按 06:19 采样（top2=callBorrowed+faultSkipAtPc；fork 共享元数据/帧池 42–52%；WorkPool pushToken+popIf 1–4%）报改法+前两名给决策者过目（D-1223-38），改法定了再动码；之后接 C-586（own/help/idle + CPU ≤1.1×(own+help)）。P8a 不停；P7a 继续（lane-reds-448）。
## 2026-12-24T14:10+08:00 C-461 起枝（lane-exec-unify）
树 `D:\Projects\Camel-wt\refcount-base`（原 clean @ `2cefd0f1bf`；从 `c92be01991` 起枝 `lane/C-1216-461-t2-cpu`，未跟踪、tree clean，已自绑 dev/item C-1216-461/card C-1216-461）。正在工作站按 C-444 同法重读 fib/map_heavy `-t1/2/4/8/16` 墙钟+CPU（绑大核/不绑分开），并只读核 `callBorrowed`+`faultSkipAtPc` 与 fork 共享元数据/帧池两处，**只报改法+前两名给决策者（D-1223-38），不改码**；C-544 pin 到即报并优先切回 C-547。
## 2026-12-24T14:05+08:00 C-1216-461 批复（D-1224-97）
A1（inline `faultSkipAtPc` 快路）、B2（`FramePool::acquireImpl` 的 `activityTable` 先 relaxed load、值变才 store）**批准**；B1（FORK flags 位带 `forkSharedMarks` 非空标志→`onFork` 不调 `markSharedValues/planOf`）**批准但先只读探针核 fib/map 共享标记表是否空**：空走 flags 跳过；不空走“ChainScope 按 epoch 缓存计划”。**三样各一笔、分开读数**。`onFork` 不压 token 一轮不批（省这一次分叉但空出的线程只能等更深更小叉点、-t16 更差、改规格；A1/B1/B2 读完还不够再谈）。**决策者先要的读数**：按递归深度数 t16 被偷的链（profile 计数、不看时间，构建机可跑），查是否大量偷在叶子附近、偷的是不是队列旧端、帮忙线程是否把队列偷空；这一步先于 A1/B1/B2 读数报（读数排工作站空下来后）。已发 lane-exec-unify（`lane/C-1216-461-t2-cpu` @ c92be，未改码）。
## 2026-12-24T14:12+08:00 C-1216-581（P8a）交回
枝 `lane/C-1216-581-stream-segments` @ `b442d8c08b`（基 `4db9db6f9e`，2 笔 `dcab077425` feat + `b442d8c08b` handover 修复；8 files +280/−1，不加线程；P8b/C-1216-582、P8c/C-1216-583 未动）。改动：`exec_plan.h:257-262` `ExecLoop::producerMayRunFirst`（仅 delivers 循环填，不打印）；`exec_plan.cpp:900-906` 对 `loop.delivers` 调 `nodeIsFreelyArrangeable` 填事实；`stream_runtime.h:6-79` `kStreamSegmentQueueLimit=4`、`ResidentStreamActivity`（有界环形队列/running 原子/协议转发）/`ProducerActivityWrapper`/线程局部安装；`stream_runtime.cpp:14-150` 线程局部槽、`RunningMark`、`pullOne`、`resume`（队列空才按需拉 1 个；无 P=1 预取路径）、`done/delivered/fault/endedWith/handover`；`stream_activity_impl.h:16,276` 仅 Region/Join 生产者活动交 `wrapProducerActivity`（Sequence/Queue/Try 壳不动）；新 `prl/resident_stream.{h,cpp}` `ResidentStreamScope`；`prl_sched.cpp:9,476-478` 安装。读数：`-t1` `-Tier all -Backends nvm,prl` 119×2=**238/238**（stream 110/111 可运行 .cml + `fuse_take_effects`；`prelude_caller.cml` 无 main；慢例 pass；逐例 exit+stdout 一致）；早停结构性先跑元素数 0、带效应先跑 0；`fuse_take_effects` 精确 `m2\nm3\nm4\n[2,5,9]\n0\n`；changed `20261224_135234_17872_o37x`（基 4db9；`-Tier fast -Backends all`）1605/1566/14/25，11/14 表内，3 表外=2 count_mode→C-578 + `rules.from_functions`→C-390 新行；P8a 新红 0；表内 5 条转绿（`entry.error_json.{jit,prl}`、`loops.collect.shapes.{jit,prl}`、`hof_compact_element_view.jit`）；规则 29 未改期望；规则 30 不适用；ast-hashes/plan-fields/plan-dir-markers/diagnostics-catalog/camel-for-ai/headers/doc-links 0，traces 2 commits 0，guards 0。**进 1224-20 候选**（已发 seat-2 预演）；选择规则缺口（`src/stdlib/std/exec/` 未选 compile.stream/stream_fuse）记 backlog 报决策者、未动。
## 2026-12-24T14:15+08:00 C-1216-570 交回（换底两次后）
枝 `lane/C-1216-570-held-function-values` @ `34fa7f5307`（基 `b175287367`，2 笔：`f255fa7e07` 表绑定修 + `34fa7f5307` 测试选择；5 files +125/−102；树净；未推；range-diff 两笔 `=`）。changed `20261224_135619_58392_7d7d`（tip 34fa、base 6b94、release、fast、all）：7517/7379/101/36（known 1；timeout 2 已重跑 0 绿）；101 红对 343 表（115 行）**无主 new=0**，8 条新名全有卡：`compile.var` 4→C-592、`mm.graph_space` 2→C-578、`mm.writings/rules.from_functions`→C-390、`modules.graph/node_kinds_match_the_graph`→C-590；343 表另 22 条已不在红；`runtime.held_function_values` 10/10 pass。规则 29：未改 expect 串；`keepconst.cpp` 判据“旧 target/made 必须活”→“副本 graph 与表必须活”（S4 `environment-table.cn.md:150-151`；旧 `table=none read=0` 为 D7 缺边缺陷），只改 plan 说明/注释。guards 0 above/0 over cap exit 0；`check-process-traces-commits` 2 commits/0 traces；`check-doc-links --citations` 1249/1249；`check-plan-fields` baseline 0 delta +0；changed `ast-hashes`/`plan-fields` exit 0。**pin 已发 seat-2 → 1224-20 候选第 7 条（只等 C-578）**。
## 2026-12-24T15:10+08:00 C-1216-461 B1 交回（lane-exec-unify）
枝 `lane/C-1216-461-b1-flags` @ `cfc64f4946`（自 c92be，单笔；6 文件 +23/−7，树净）。做法：编译期把 `plan.forkSharedMarks[chain]` 是否非空写进 FORK 的 `BytecodeHeader::kForkShares`；`onFork` 仅位=1 时调 `markSharedValues`/`planOf`，位=0 整段跳过；位=1 仍走原 mark 路径（探针空，不写 epoch 缓存回退；fib/map 不触发）。探针：fib t16 calls=1,346,268 nonempty=0 entries=0；map t16 calls=2,684,112 nonempty=0 entries=0（run `20261224_143122_48448_tfus` / `20261224_143826_18556_sk5v`）。
读数（Release 本地；clean cfc64f4946 sha `b2a994b355dd8132`；before 为 c92be 本地安装 sha `40631a17137c23c0`；pin 0-15、runs=7 正反序各一趟、A/B 同机；load 高，两趟 verdict 均“不可比”——正序 begin 8.1/mid 23.4/end 10.0、反序 12.4/7.3/16.9；fvm 对照同两构建也有 ±6% 漂移）：两序一致的是 t16 墙钟/CPU 均降（fib −7.4~−12.0% / −9.8~−14.0%；map −6.2~−11.3% / −5.4~−6.5%）；t1 在噪声内（正序 map +8.5%、同窗 fvm +6.4%；反序 +1.6%）；t2 方向不稳；t2/t1 CPU 1.38–1.50（未到 1.2×）。判读：B1 对高 P 每叉开销有量级收益，但不单独解决 t2 比值；按纪律不等干净窗、照实记 load。checks：guards 0 above/0 over cap、AST 0、traces 0（1 commit 0 trace）、规则 29 无（未动期望/说明/计划/AST/用例）、规则 30：FORK 是否 mark 由编译期 plan 表一处决定、host 只读位；位=1 旧 mark 路径保留。原始：`D:\Temp\c461-b1-ab2-pin-{fwd,rev}.{json,md}`、`D:\Temp\c461-b1-ab-pin-{fwd,rev}.{json,md}`。**顺序：B1 已交 → A1（`41718ea`）→ B2（`FramePool::acquireImpl` activityTable relaxed load、值变才 store）**；B2 后整卡齐。
## 2026-12-24T15:45+08:00 C-1216-587 交回与裁定（lane-prl-each；para 组 ×20）
- 枝 `lane/C-1216-587-para-t16-twenty-runs` @ `4ee235cb96`（无提交、树净；未推/未合）；主 run `20261224_150709_31692_tqls`（Release、tangshan88、plan 1304 s、load 66.8→45.2、复用 retained merge-seat-2、`BUILD_SECONDS=0`、工具 4ee）。
- **组实际 148 条**（不是卡面 112）：Release 跑 **132**、按 build 跳过 **16**（3 debug + 13 profile，未跑）。每轮 `total: 148, pass: 132, fail: 0, skip: 16, skipped by build: 16`；20 轮一致；132×20 = **2640 次全 exit 0**、无 signal/timeout；每例 20/20 pass。
- **stdout**：原字节 118/132 同、14 不同；掩码计时行（整行匹配 `/(second|duration|elapsed|\btook\b|\bms\b|: *[0-9.]+ *s\b)/i` 或 `[camel] live-version-holders:` 开头 → `<dynamic>`）后 122/132 同、**10 条不同**：`feat.para.work_pool/checks`（benchmark 计时数字，verify 只正则）、`para.core/console_file_whole_writes.prl`（并发输出行序，verify 按集合）、`para.core/frame_leaf_arenas.prl`（plan 明文按值不按位置）、`para.core/println_whole_lines.prl`（行序任意）、`para.wait/wait.no_early.prl_t1.prl`、`wait.sleep_held.prl_t1.prl`（stdout wall/cpu 计时，verify 只查阈值）、`plan_chains/prl.plan_chains_are_runs.prl`、`...which_nodes_moved.prl`（plan 明文程序自身并发行序）、`prl_stats/prl.stats_off`、`.stats_on`（println_whole_lines 行序）。**全部 20/20 pass、plan verify 全过，未发现意外漂移或崩溃**。仅计时行差异 4 条：`bootstrap_medians.{fvm,nvm,prl}`、`each_timing.prl`。
- **stderr（单列）**：129/132 同、3 不同（`concurrent_alloc.prl_rounds`、`console_file_whole_writes.prl`、`prl_handoff_functional/prl.gc_stress_major`；并发 stderr 行序 / `wall_ms`、`busy_ms` / GC 计数值），verify 全过。
- **`-t16`×20 代表 4 条**：`concurrent_recursion` 20/20 同 31B、`scalar_recursion_inline` 20/20 同 9B、`merge_sort_small` 20/20 同 282B（**0 SIGSEGV**；P4-A 时 16/20 + 4 SIGSEGV——仅观察，不宣称 V5 已修）、`fib` 20/20 同 7B；全 exit 0。
- **裁定**：① 口径按 **plan verify 允许的变动**记，**不写“输出全同”**（卡 done 照改）；10 条与 stderr 3 条逐条列名与类别。② 16 条 build-skip 本轮**不另跑**（记“未跑（build 跳过）”，不谎报）。③ 探针**不做常驻测试**（副本 `D:\Temp\c587-probes`，临时 plan/脚本已移出树；将来要常驻另立卡）。
- **卡面冲突照实**：卡写“`para` 在 `-t16`”，实际 args 为 `-t1/-t4/-t8/-t16/--threads 16`；按裁定 A 未改 args，整组按原 args×20，`-t16` 仅 4 条代表；卡面“112”实测 148——已报决策者。
- checks（run `20261224_153416_60324_nakv`）：guards 0 above baseline/0 over cap/0 unreadable/0 unbaselined（13 guards；internal 288 files/80,861 lines 低于 300/85,000）；AST exit 0；traces report-only exit 1 为既有 2,101 处（2,100 comments + 1 tip commit message），本段新增 0；doc-links 0。规则 29/30：无改期望、无 `src/compile`。
## 2026-12-24T15:42+08:00 C-1216-588 交回（lane-loop-delivery）
- 枝 `lane/C-1216-588-each-joins-t16` @ `cafac5c0f5`（基 `4ee235cb96`，2 笔 `4858a6ac8b` + `cafac5c0f5`；4 文件 +263/−0：`test/plans/feat/para/core.plan.toml` +28、`test/plans/feat/consistency/comprehension.plan.toml` +124、`test/plans/feat/para/handoff.plan.toml` +48、新 `test/cases/para/handoff/fault_after_caught_twenty.mjs` +63；树净；未推；C-345 ref 仍 `f53f9942a2`）。**进 1224-22**。
- 读数（提交树 cafac，Release，`-Tier all`，只点名 13 条）run `20261224_152844_41664_xmgf`：13/13 PASS；`[SUMMARY] total: 108, pass: 13, fail: 0, skip: 95`，reds 0；provenance binary built 14:31:59、sha256 `1f9190012312`、tier all、jobs 8；TREE_STATE=clean。
- EACH 四汇合/早停/最小故障 -t16 条目：`para.core/map_result_order.prl_sixteen_threads`（slow）、`para.core/keep_keeps_every_round.sixteen_threads`、`consistency.comprehension/find.early_stop_is_counted.sixteen_threads.prl`、`…/race.early_stop_is_counted.sixteen_threads.prl`、`…/each.race_the_lowest_fault_wins.parallel_sixteen_threads.prl`、`…/first.arrived_array.parallel_sixteen_threads.prl`、`…/each.race_fastest_takes_the_fast_arm.sixteen_threads.prl`、`…/each.arrived_completion_order.sixteen_threads.prl`、`para.handoff/fault_slow_earliest.width_16.{prl,fvm}`、`para.handoff/fault_after_caught.width_16.{prl,fvm}`。
- `prl-map-fault-order` 同形：`para.handoff/fault_after_caught.twenty_runs`（新 node driver，`-t 4` 连跑 20，slow）PASS；每趟 exit 1、`RuntimeDiag::IndexOutOfRange`、`Index 105 is out of range`，20/20 同最小下标，driver 打印 `same minimal index in 20/20 runs: Index 105` / `PASS`。
- 规则 29：全为新增条目/新文件，无旧期望或说明改动；规则 30：未碰 `src/compile`，不适用。
- checks：host run `20261224_153923_49868_p2l3`（tip cafac，5 run/0 failed/1 report-only）：ast-hashes 0、plan-fields 0、plan-dir-markers 0、check-doc-links 0；process-traces exit 1 report-only baseline `guard-count: check-process-traces 2160`（与前次同，非本枝）；本地 guards 0 above baseline/0 over cap；traces 2 commits 0 traces；无 `.cml` 改动、AST 未重录。
## 2026-12-24T15:42+08:00 关卡 C-1216-587（bf42cd713a）：交回 2026-12-24：Release 132×20 全 pass（148 中 16 条 build 跳过）；stdout 掩码后 122/132 同、10 条 plan 允许差异逐条列；stderr 3 条同类；-t16 代表 4 条×20 同（merge_sort 0 SIGSEGV）；口径按 plan verify 记（prl history）。

## 2026-12-24T15:42+08:00 关卡 C-1216-588（9e6f253e40）：交回 2026-12-24：cafac5c0f5（基 4ee235cb96，2 笔）；13 条 -t16/同形条目全绿（run 20261224_152844_41664_xmgf，total 108/13 pass/0 fail）；fault_after_caught 20 跑同最小下标 Index 105；新 node driver；规则 29 无改旧期望；guards/AST 0；进 1224-22。

## 2026-12-24T15:58+08:00 C-1216-582 交回（lane-p6-audit，P8b）
- 枝 `lane/C-1216-582-stream-segments-threads` @ `f1f8e0e528`（未推/未合）；9 源文件 + 2 计划文件 +871/−90。
- 机制：记号 `src/stdlib/std/exec/include/camel/execute/stream_runtime.h:31 ResidentStreamPrefetcher`、`:73 beginPrefetch`；`stream_runtime.cpp:146/230/292`；仅当 `producerMayRunFirst && prefetcher && available()`（P>1 且计划事实为可自由安排）才启用队列/预取；`resume` 每次取走元素后压 W=4 记号；`pull_order` 等带效应生产者事实 false、不压记号；`resident_stream.cpp:20/108/133/175`、`prl_sched.cpp:537`（`setChainPool` 后 attach，`ResidentStreamScope` 先于 `ChainPool` 析构）、`handoff.cpp:42/45/47`、`handoff.h:93/113`、`fastvm.h`/`gotovm.cpp`；worker 用独立 region/safepoints/fault isolation，队列与已交付元素由段外部 root 追踪（`stream_runtime.cpp:102`）；严格单线程（running mark + `ProducerMark`，结束/异常/故障先清 running 再回答排队元素）。
- 读数（host tangshan88，负载 22–97 时间不可比静机）：`-t16` 全量流探针 run `20261224_153938_24176_xnfc` **264/264**（132 项×nvm/prl）；`-t1` 同 run `20261224_154950_57236_zkjj` **264/264**；changed Release run `20261224_154122_55500_zl1o` **999 tests / 971 pass / 7 fail / 21 skip**（19 skipped by build）、65 plans、构建 75.6 s、测试 60.8 s，7 红全为 344 红表已有行（`loops.hof_compact_element_view.{nvm,fvm}`、`loops.discrete_loop_state`、`loops.collect.shapes.{nvm,fvm}`、`trans.cpp::narrow_argmax`、`runtime.block_scheduler.the_block_answers_through_a_scheduler`），**newReds=0**，gone 3 为本次未选中的 jit/prl 副本；定向 run `20261224_154826_57660_ly5m` `stream_fuse.take_effects.backends_threads` 四后端 **4/4**；checks 7 项 exit 0（headers 仅 report-only 既有 8 非规范+2 未定）；guards 0 above/0 over/0 unreadable；traces 1 commit/0 traces。
- 规则 29（新增 5 条，无改旧期望/描述）：`test/plans/feat/compile/stream.plan.toml` 的 `stream.while_effects_prl_threads`、`stream.pull_order_prl_threads`、`stream.fanout_effects_prl_threads`、`stream.take_terminates_prl_threads`（`-t16`、nvm/prl、精确输出同对应旧条目；据 spec §2.3 L256-260、§2.6 L273-279）；`test/plans/feat/opt/stream_fuse.plan.toml` 的 `stream_fuse.take_effects.backends_threads`（`-t16` 四后端；据 §2.3/§2.6 与 P8 判据 L474-479）。规则 30 不适用。
- “带 println 生产者先跑计数=0”：未加永久计数；由 `-t16` 带效应生产者逐字节输出、`pull_order`/`while_effects` 读取顺序、只有可自由安排事实才压记号 共同证明；`yield_after_effects` 一类在 changed/流探针中照旧。
- 排 **1224-22**；卡收。
## 2026-12-24T15:58+08:00 关卡 C-1216-582（324a65c651）：交回 2026-12-24：f1f8e0e528（9 源 + 2 计划 +871/−90）；-t16 264/264、-t1 264/264、changed 999/971/7 红全为 344 表已有/newReds=0、定向四后端 4/4；规则 29 新增 5 条、无改旧期望；guards 0、traces 0；排 1224-22。

## 2026-12-24T16:10+08:00 C-1216-461 B2 交回（lane-exec-unify；A1 撤、onFork 不批）
- B2 枝 `lane/C-1216-461-b2-activity` @ `b8ee583a7a`（父 `c92be`）：`src/kernel/include/camel/core/context/frame.h` +5/−3；只改 `FramePool::acquireImpl`：`activityTable.load(relaxed)`，值变才 `store(release)`；`FramePool::acquire`/`EachFramePool::acquire` 两处冷写不动；进 **1224-22**。
- 写次数（D-1224-105，用写次数；临时探针已撤净）：fib(30) t1 base 2,692,539 → B2 实际 store 3；map_heavy t1 base 5,368,356 → 6（run `20261224_155353_12908_kupb`，原文 `[prl] activity: try=... store=...`）。
- 墙钟/CPU（pin 0-15、runs=7、正反序、同机；load 正序 8.67/10.12/6.74、反序 8.14/7.05/6.67，均“不可比”）：t2 起墙钟两序降；t16 CPU fib −50%/−47%、map −51%/−57%；t1 不变慢（fib −1.7%/−2.3%、map +0.1%/+1.0%，CPU 在噪声内）；t2/t1 CPU fib 1.19/1.23、map 1.39/1.33；fvm 对照基本不动；等价 fib=same、map=same。
- 检查：guards 0/0；AST exit 0；traces 0；规则 29 无改；规则 30 `activityTable` 仍单点发布。TSan/changed 不另跑（落点后晋级整层核）。A1 `41718ea69b` 留档不进批（指令数 fib −17,341 −0.00019%、map +91,318 +0.00051%，无稳定下降）；onFork 不批。
## 2026-12-24T16:38+08:00 关卡 C-1216-581（b442d8c08b）：lane/C-1216-581-stream-segments @ b442d8c08b；changed 20261224_135234_17872_o37x（基 4db9，-Tier fast -Backends all）1605/1566/14/25，11/14 表内、3 表外有卡（C-578/C-390）、P8a 新红 0；规则 29 未改期望；guards/traces 0

## 2026-12-24T17:50+08:00 C-579 TSan 归因 → C-1216-585（para 组 TSan 24 红）
- 枝 \ca108cdb55\ run \20261224_162030_58476_stvb\ 与基 e11 run \20261224_172350_57896_jmz9\：各 148 例 108/24/16/1 超时，两侧各 24 红；对称差=基 \prl.nested_depth_three\、枝 \para.handoff/fault_after_caught.prl\。
- 站点（按含该站点的用例数）：applyRefActions(exec_plan.cpp) 22、giveBackTracedCount(rtdata::Object) 18–19、retainTracedCount(rtdata::Object) 15–16、markSlotHandedOver/handed_over 1–2；均不在 C-579 13 文件内。
- 最可能来源=refcount 持有者规则改动 \6e1f32a7ab\（12-24 05:17），线索、非定论；C-579 其余判据（changed new=0、7 份 jit 35/0/2、指令数 −0.2949%/−0.0272%、guards/doc-links/traces 0）全达。

## 2026-12-24T17:50+08:00 C-1216-588 落点
- 快车道落点 `d93d7b679a`（17:50:27，base `88b4dc5f31`；p1 `fb4dda968b Merge lane/C-1216-588-each-joins-t16 into integration`、p2 `704c729eaf` 生成物；`cafac5c0f5e6` in-tip）；no compile、builds 0、5 文件 +1014/−750（4 test 文件 + coverage-table.json 重生成）；guards 全 0；关卡见 15:42 行。
## 2026-12-24T18:14+08:00 关卡 C-1216-579（ca108cdb55）：1224-24 落点 99c0be4740（18:10:56；C-579 ca108cdb55→合点 b8d89370a2，与 C-566 同批）；compile 25/26、BUILD_EXIT=0/RUN_EXIT=0、build 337.8 s、regen 532.7 s；345 表无此红；347 对 346 表复核。

## 2026-12-24T18:10+08:00 C-1216-579 落点（1224-24）
- 枝 `lane/C-1216-579-prl-jit-framepool` @ `ca108cdb55` → 合点 `b8d89370a2` → 落点 `99c0be4740`（18:10:56，pin `d93d7b679a`；与 C-566 同批装两枝）。
- compile 25/26 进构建；BUILD_EXIT=0/RUN_EXIT=0；build 337.8 s；regen 532.7 s；total 1192.2 s；skipped=[]。
- 卡销：C-1216-579（在 origin）；345/346 表无此红；347 对 346 表复核。

## 2026-12-24T19:48+08:00 C-1216-565 交回（待裁→D-1224-135）与 host 断
- 枝 `lane/C-1216-565-graphir-pass-function-value` @ `e84fb3f99f`（基 `ce7d630a93`，217 文件 974+/1250-，153 个测试文件迁移，无 .cml/.plan.toml；只 `camel_pass_applier` 等 4 文件与 C-551 重叠）。读数 run `20261224_185131_16616_rfss`：8408 total / 5417 pass / 73 fail / 2917 skip；`[NEW]=12` = 10 条基红/C-616·617（defun 6、compile.tagged、tiles 2、impl_body_effect）+ jvp_of_a_transpose.fvm（C-622 卡）+ **jgir_canonical_from_a_call（本枝唯一新红）**。规则 30：结果函数与闭包重接集中 `pass.cpp:2668-2730`；旧 Program 返回接口、applier 抽 Program、operator 按 subjectId 查图等旧路已删（grep 0）。规则 29 无期望改动；guards 0 above、traces 0、ast-hashes/doc-links exit 0。
- jgir 差异：call 路线 `f->std::jgir`（f=twice）曾印整程序 368 行（golden，`entry: g1`、`twice` 与整程序多图）；C-565 后印 twice 闭包 85 行、`entry: null`、单图 g0。golden `test/plans/feat/compile/golden/pass_call/jgir_canonical_from_a_call.txt` 由 `jgir_canonical_from_a_call` 与 `jgir_canonical_from_the_word` 两个条目共用（规则 29 草稿 `D:\Temp\c565-jgir-rule29.md`）。
- **D-1224-135 裁**：图内容按新语义（原则 10.1：遍施加在根图上，对单函数施加遍就是普通调用 `loss->simplify`；call 路线以 twice 为根，root 写 g0，旧整程序输出才是错的）；**删 `entry` 字段**（不是 (a)/(b)）：entry 由根图出口反推“它调用了谁”（`gir_canonical.cpp#entryGraphJson`），根为普通函数时出口是调用会误报入口，信息图上已可读，root 已说明；删 `entryGraphJson` 及引用，`docs/technical/gir-interchange.md:116,151` 附近同步删且不留“以前有”；两条路线各用各 golden（call 用闭包文档，word 保留原 golden 去 entry 行），改用例头注释与计划里“同一份文本”说法；`test/tools/std-pass-cache.test.mjs` 与 `h4-n3-driver.mjs` 同 .cml 一并核；放 C-565 枝单独一笔，host 通后补点名/`-Changed`/guards/AST/traces，过了交回。
- C-565 与 C-551 在 `camel_pass_applier.cpp`/`rewrite/module.cpp` 两序皆冲突 → 不同批；先入批者留，另一换底重放。

### 2026-12-24T20:24 C-600（prl handoff）交回（loop-delivery，`lane/C-1216-600-handoff-join` @ `36d8cb1ffd`，基 130c，1 commit 8 文件 +49/−90）
- `-Changed` run `20261224_194726_51364_999y`（tree 36d8cb1ffd，base 130c，`-NoBuild -Backends all -Changed -Tier fast`）：`[SUMMARY] total: 1627, pass: 1591, fail: 11, skip: 25, skipped by build: 23`；11 红全在 345 表（`loops.hof_compact_element_view.{nvm,fvm}`、`loops.discrete_loop_state`、`loops.collect.shapes.{nvm,fvm}`、`entry.error_json.{nvm,fvm}`、`graph_draft_ledger.never_rises`、`block_scheduler.the_block_answers_through_a_scheduler`、`block_identity.a_body_names_its_content`、`narrow_argmax`）；`[NEW] 0 new red(s) against promotion 345, 0 more owned by a standing card`（host 输出流被 ssh 断在 summary，lane 用同一 `newRedLines` 对 run 的 11 红重放，非手判；卡表核对 11 名全在 345 表）。
- C-345 六条点名 `20261224_181816_23716_mod4` 8/8 pass（para.core 5 条 + each 两例）；480 次（8 例×t4/t8×30，5514 安装）0 fail/0 assert/0 crash；ASan `20261224_182345_41592_s5to` 8/8 pass 无内存报告（5514 旧基，未重跑）。
- 机制：`waitForFrame`/`frame_return.h` 钩子删净；正常归还处只在 `FastVmChainHook::frameReturn` 断言；仅错误展开保留 drain；`runEach` 的 `inlineChains.drain()` 保留。探针读数 0/0/0（`PLANPROBE`/`PLANDRAIN`/`PLANJOINMISS`）。
- checks：guards 0 above；ast-hashes+doc-links run `20261224_201956_16480_mfwf` exit 0；traces base 130c 0；规则 29 无期望改动。
- 卡待落点后关；**C-345 待 C-600 落点后关（--commit 36d8cb1ffd）**。

### 2026-12-24T20:46 C-565（prl-each）：修 5 条 `opt.stream_fuse` verify_script、amend 重底退枝后
- 20:22 Release `-Changed`（`38864/lu9w`，尖 `02efc7f313`，基 `6c0989f7a7`）total 8556/5545/68/2942，`[NEW]` 5 条 = `opt.stream_fuse` 的 `.graph` 测试（`valued.graph`、`valued_empty.graph`、`not_applied.graph`、`take_effects.graph`、`through_call.graph`），因 5 个 verify_script 仍读已删字段 `doc.entry`（D-1224-135）→ `undefined`。已按“根图出口 call 反推 main 图”改 5 处 + desc 1 条“entry graph”→“main graph”；**amend 进第二笔、重底 `2e7bc2560a`，尖 `a8503263fb`（父 `94cd2facb3`）**；AST 两行不变；重发 Release `-Changed -Check ast-hashes` 排 348 后；交回规则 29 单列这 5+1 处。
### 2026-12-24T20:46 C-600：D-140 改挂与 ASan 调查（loop-delivery）
- batch_norm 偶发 SIGABRT 改挂 C-600（prl 交还/等待）；**348 之后**先做 ASan 调查（C-600 枝 `36d8cb1ffd` 与集成尖 `2e7bc2560a` 各一遍，prl `-t4`/`-t8` 各 20 次，报第一条 UAF 三段栈），再 C-589 两条+AST；348 再现则按栈开卡。

### 2026-12-24T21:06 C-565 交回接受（1224-26）；C-600 待 ASan
- C-565 尖 `a8503263fb` 基 2e7：`z3wv` 8556/5551/62/2942、`[NEW] 0 new red(s) against promotion 345, 1 more owned by a standing card`（62 红：61 在 344 表、1=`impl_body_effect` 卡红）；5 条 `opt.stream_fuse` 全绿、jgir 2 PASS、`frontend.ast_record_changed` PASS；AST 两行（jgir_canonical_from_a_call、canonical_opt_static_slot）、guards 0、traces 2/0、doc-links exit 0；规则 29＝`stream_fuse.plan.toml` 5 verify+1 desc（旧 `doc.entry` 筛主图→根图出口 CALL 反推主图；断言计数全保留、5/5 绿）；规则 30＝`pass.cpp:2668-2730` 一处；`h4-n3-driver.mjs` 陈旧、不在任何计划 → 单列后续。**1224-26 批（346 表离线比 NEW=0）**。
- C-600（D-140）ASan 调查排 348 后；348 中 batch_norm 未再现 → 不开卡；loop-delivery 等开跑令。

## 2026-12-24T21:19+08:00 关卡 C-1216-600（ed98007abc）：1224-26 批落 177ab30b5a；读数为 [NEW] 0；D-140 ASan 那遍另留 C-1216-627（prl 线）不随本卡消失

### 2026-12-24T21:18 1224-26 批落 177ab30b5a
- C-600（ed98007abc0b）、C-565（9418b107b240）、C-611（078a7c015e46）落。C-600 已关（D-140 ASan 那遍另留 **C-1216-627**，仍开，不随 C-600 消失；loop-delivery 跑 36d8 vs 707bbe4b9b）。C-565 已关。

### 2026-12-24T21:46 C-627 交回：batch_norm prl ASan 40×2 两树皆 0/40
- 36d8（C-600 枝）ASan 构建 `20261224_211001_59504_ily0` exit 0、build 229.5 s、`36d8cb1ffd (clean)`；直跑 `-t4` 20/20、`-t8` 20/20，四组检索（heap-use-after-free / ERROR: AddressSanitizer / still unjoined / unaligned fastbin|malloc_consolidate）无文件。
- 707b（集成尖，起跑时固定；21:19 起跑前尖已到 177ab30b5a 含 C-600，按令钉落点前 `707bbe4b9b`）ASan 构建 `20261224_211916_38672_1y1z` exit 0、build 341.9 s、`707bbe4b9b (clean)`；`-t4` 20/20、`-t8` 20/20、同四组无文件。
- 两树同用 `/home/zjwei/retained/outline-id-free-3548655410/sanitize-address`；`--version` 36d8=`…145_11433_g36d8cb1ffd`、707b=`…145_11465_g707bbe4b9b`；ldd 无 libasan、strings 有 `__asan_report_*`（静态链接）；ASAN_OPTIONS=`detect_leaks=0:symbolize=1:halt_on_error=1`。
- 结论：348 未再现 ＋ 两树 ASan 40×2 皆 0 → D-140 的 ASan 那遍完结、无真崩不开卡；C-627 关（记录提交 6c21… 后的 docs 落点）。C-629（ChainScope 计数+drain 分路，2d44b08766）继续。

## 2026-12-24T21:34+08:00 关卡 C-1216-627（f423102416）：D-140 ASan 那遍完结：36d8（C-600 枝）与 707b（C-600 落点前尖）两树 ASan -t4/-t8 各 20+20 全 0/40，无 UAF/断言/fastbin；ASan 静态链接 --version 两戳齐；读数落 history f423102416。无真崩不开卡。

### 2026-12-24T21:50 C-627 关（f423102416）；C-631 开（D-149 四）；C-627 结论改记

### 2026-12-24T22:20 C-631 结果：300 次 4 崩（rc=134）；开 C-1216-633；C-627 由“没有复现”改为“复现了”

- C-631（loop-delivery，D-149 四）：Release 安装 `/home/zjwei/retained/merge-seat-2-2708786034/latest`（`Camel v0.2.52 (Build f14989905c59_promotion/145_11484_g9418b107b2)`，源码指纹同 `980ad437fb`；9418→980ad 仅 test/docs/work），`batch_norm_train_both_legs.prl`、`prl -t 4`、`MALLOC_CHECK_=3 MALLOC_PERTURB_=165`、300 次 8 路并行，22:08:38→22:09:15，load 起前 25.07（1m），跑后 30.05/32.90/50.35。**4/300 崩**（run 126/130/235/296，rc=134，296/300 rc=0）。
- 四条同栈（仅 ASLR）：首行 `malloc_consolidate(): unaligned fastbin chunk detected`，`[crash backtrace] signal=SIGABRT`；libc `free+0x73` → `camel::compile::gir::Builder::ProgramState::~ProgramState()+0x89` → `Builder::~Builder()+0x9fd` → `core::context::Context::~Context()+0x2b7` → `_Sp_counted_ptr<Context>::_M_dispose()+0x12` → main。4 条 `.out` 均 1085 字节、正常打印到末行 `batch_norm_train both_legs ok=true`，崩在退出期析构。原文 `D:\Temp\c631-tip980ad-crash\run-126.err` 等 4 份。
- 判：**C-627 的“没有复现”被推翻：Release 下 4/300 复现，是真实堆损坏**（`MALLOC_CHECK_` 抓到；ASan 在池/时序下没见，不等于没有）。**新卡 C-1216-633**（prl 线）：找写坏堆的源并修；300 次 0 崩为准。C-631 卡关（`--commit`=本节落点）。
## 2026-12-24T22:16+08:00 关卡 C-1216-631（f3143ba3aa）：300 次 4 崩（rc=134；malloc_consolidate unaligned fastbin chunk；free→~ProgramState→~Builder→~Context→main）；C-627 由“没有复现”改复现；新卡 C-1216-633

## 2026-12-25T02:33+08:00 C-461 旧交回判定（等 12.1 h、落后 145 笔，不按它合）
- 枝 `lane/C-1216-461-t2-cpu` 尖 `41718ea69b`（`perf(fvm): answer the no-fault fault-skip check inline`），基远在 12 小时前；卡 C-461 的 do 剩 D-1223-29 的 t2 CPU 1.40/1.42× 后续刀，done 要 “t2 CPU ≤1.2× 或未达根因；-t2 各档墙钟不退、t1 不变慢；-t1/2/4/8/16 墙钟+CPU 全报；TSan 绿；changed new=0”。
- 判定：**旧读数在旧基上，已失效，不按旧交回合**；卡不关。**交 lane-prl-each 在 C-580 交回之后接手**：换底 `41718ea69b` 到当前尖（先核枝名/HEAD 没被占用）、补完 t2 CPU 后续、重跑各档墙钟+CPU、`-Changed` NEW=0、TSan、guards/AST/traces 后交回。枝与卡都留，不存档不删。
## 2026-12-25T03:20+08:00 C-633 崩溃分类（D-1225-35 二；lane-loop-delivery，未改修法）
- Release 600 的 33 次崩全部同一栈：`malloc_consolidate(): unaligned fastbin chunk detected` → `free` → `Builder::ProgramState::~ProgramState`（`src/compile/src/gir/program.cpp:214` `unitBuilders_.clear()`）→ `Builder::~Builder` → `Context::~Context` → main；对象=编译器内部 `Builder`（0xcf0 unit builder），非 `rtdata::Object`、无 `count_`，崩时 count_ N/A；该 free 是检测到此前堆元数据被踩。count_ 原子后 Release 600 = 598/600 rc0、2 rc=134（run 128、558）。TSan 10 族按两方向：② count_ 读写（单线程计数模式）Tuple::set 95、applyRefActions 66、markHandedOver 21、markSlotHandedOver 5、giveBackTracedCount 1（188）；① 原地改写+未计数借用 EnvTable::updateRefs 59、Program::updateRefs 23、EnvTableSet::updateRefs 23、tableForGraph 20（125）；sumTo 60 另列。等 TSan post-count，等 DM 定修法。
## 2026-12-25T03:44+08:00 关卡 C-1216-580（1224-34 批，ba66c1d068）
- 枝 `lane/C-1216-580-prl-jit` @`00516d5d085a9071021c65f55442feba3f9b287d`（基 89823fe355；3 笔 0ac06e59f6/ff77407d7f/00516d5d08）。读数：jit 快层 7 份点名计划全后端 `total 46 / pass 44 / fail 0 / skip 2` reds 0（run 20261225_031149_13660_nwwi，基线 C-579 的 37/35/0/2）；新 para jit 四条 4/4 PASS（run …_iglo）；AST 0 stale（run …_muvy）；guards/traces/doc-links 0；规则 29 无既有 expect 改动，只 desc/后端表（+prl_jit）与新增用例；规则 30 不适用；全层未跑（rule 27）速度读数留 C-584。
## 2026-12-25T03:38+08:00 关卡 C-1216-580（ba66c1d068）：prl jit=true: 7 jit fast plans 46/44/0/2 reds 0; new para jit 4/4; AST 0 stale; guards/traces 0; rule 29 only desc/backend table + new tests; -Changed not required (no autodiff/transforms); speed readings leave to C-584

## 2026-12-25T03:42+08:00 C-461 结论（D-1225-46 三）：不并 C-518
- graph-fuse 核：C-518 只动 GC/引用计数（gen.cpp/base.h/release.cpp/program.cpp + ref 测试），与 C-461 的 t2 CPU 工作池无依赖、无补丁要求它；**不并进 C-518**。C-461 旧尖 41718ea69b 已被 lane-prl-each 接手换底重做（现 `lane/C-1216-461-t2-cpu` 在 prl-each 树、新尖待交回），今天内交回；交不回则存档关。
## 2026-12-25T04:14+08:00 C-697 开卡（C-580 抽查两点；D-1225-49 三）
- ①`hosted.cpp` build/appendGraph 写字节码范围进版本状态+清旧机器码与 `std::fvm` apply 三处同段→收成一个函数；②appendGraph 别线程跑时 `codeLease.reset()`/`jitEntry` 置零的同图版机器码释放安全，需说明保证或补保证 + jit=true 运行中追加图用例。不挡晋级。
## 2026-12-25T04:24+08:00 C-699 开卡（D-1225-51 五 2；C-686 后续）
- 图里造流的节点交运行时辅助，图的其余部分照常编，不因一个流节点拒整幅图；判据：`stream.consumer_compiled.jit` 本案 main 能编成、拒编只剩交出流的图自身；排 C-548、C-633 之后；归 lane-rule-engine-b（C-686/687 交回后做）。C-686 done 同步改为“按现状拒编 main/count、编成 collect、描述同步”，C-687 按“内层 2+外层 3=5”计数核对后改。
## 2026-12-25T04:38+08:00 C-693 stress 基线（0f4157，frontend-typing）：13 PASS / 17 SIGSEGV；第二条崩路
- 20×4000 + 10×1000 轮 `-t 4 std::prl`：13 pass / 17 SIGSEGV（原 `~GraphDraft` system_error 路），且 `4000_01` 为**另一条**：`runEachRange → callBorrowedEachRange → execPlanAtVersion → execPlanOf(GCGraph) → Store::obtainValue/getValue/find/versionsOfLocked/closureVersionsLocked → GCGraphManager::programOf`（facts::Store 锁内经 GCGraphManager::programOf 摸到已释放 Graph/program）。stderr 在 `D:\Temp\c693-stress-1000_02-stderr.txt`、`D:\Temp\c693-stress-4000_01-stderr.txt`。两条都归 C-693（同一探针）；先判是否同一根（草稿图释放后 Store/GCGraphManager 仍够着），否则两处各写因分别修/归因。