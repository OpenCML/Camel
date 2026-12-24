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