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