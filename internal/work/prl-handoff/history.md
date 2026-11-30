# prl 交接：被取走的激活在 GC 执行区里写帧

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。十二小时表第 2 格。机理已由读数坐实：worker 走 runFork→callPrepared 全程不在 GC 执行区里，却在写调用者池的帧。修法：执行被取走激活那段整体进执行区（不包取任务与等待）。

## 2026-11-30T14:18+08:00 协调者：读数坐实机理，修法落了一半、判据缺一条

`d17b971744`：执行被取走激活那段整体进 GC 执行区，异常路径也 `leave`（只改 `handoff.cpp`，明写不修 `gc_stress`）。`gc_stress_generational`/`major` 各 3 次 **6/6 红**（今天没复现 `double free` 形态但都没过）。`gave_up` 读数**缺**：`[taskflow] gc:` 由 gate 的 `CAMEL_TF_GC_STATS` 打开（`gc_stats=1` 打的是 `fork:`/`bytecode:`，不是它）。下一窗口先取 `gave_up`，再议「等待即停住」（`joinFork` 自旋前 `leave`、醒来 `enter`）。


## 2026-11-30T16:55+08:00 读数：`std::prl stats=true` 落地并交回

枝 `lane/exit-fork-handoff@996ad41f38`（四笔：fork 记账、work-first join 与故障顺序、region 故障路径、`stats=true`），`prl.stats_on`/`prl.stats_off` 两条用例 PASS（`59.53 ms` / `60.72 ms`），`stats=true` 打一行 `[prl] offered=/taken=/inlined=`、默认关输出逐字节不变；`--changed -ChangedBase 9fe43f9d5325` = `3634 / 3625 / 2`，两条红是 pg96 既有红（`transpose_loop_escape.*`）⇒ 新增红 0。**未完成**：`CAMEL_TF_GC_STATS=1` 的 `[taskflow] gc:` 与同一真交接 case 的 `stats=true` 并列（要非零 `offered/taken`）、`-t 1` 三段剖析（判据 `T_1/T_S ≤ 1.1`）；`gc_stress_*` 的 `double free` 仍未解。

## 2026-11-30T18:05+08:00 拆枝裁决：方案 1（`lane/exit-fork-handoff@996ad41f38` 四笔落在三个事项上）

按铁律 31 拆：① `lane/exit-fork-handoff` 只留事项 A——`5057d4e627`（hand 调用默认开）+ `dacc518b00`（work-first join、故障按程序顺序报）**合成一笔**；② `lane/prl-region-fault`——`d17b971744`（faulted activation 不再把 worker 留在 region，`handoff.cpp:102/200` 两处 `enter/leave`）；③ `lane/prl-stats-param`——`996ad41f38`（`std::prl` 的 `stats` 遍参数，`prl_stats.plan.toml` 是用例本身随它走）。起点 `9fe43f9d5325`，做法是打 `tmp/<名>-pre-split` 标签后在固定起点重建。建议装车顺序 A→C→B（B 与 `gc_stress` 那条红线相关，单独走）。
