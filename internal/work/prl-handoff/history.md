# prl 交接：被取走的激活在 GC 执行区里写帧

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。十二小时表第 2 格。机理已由读数坐实：worker 走 runFork→callPrepared 全程不在 GC 执行区里，却在写调用者池的帧。修法：执行被取走激活那段整体进执行区（不包取任务与等待）。

## 2026-11-30T14:18+08:00 协调者：读数坐实机理，修法落了一半、判据缺一条

`d17b971744`：执行被取走激活那段整体进 GC 执行区，异常路径也 `leave`（只改 `handoff.cpp`，明写不修 `gc_stress`）。`gc_stress_generational`/`major` 各 3 次 **6/6 红**（今天没复现 `double free` 形态但都没过）。`gave_up` 读数**缺**：`[taskflow] gc:` 由 gate 的 `CAMEL_TF_GC_STATS` 打开（`gc_stats=1` 打的是 `fork:`/`bytecode:`，不是它）。下一窗口先取 `gave_up`，再议「等待即停住」（`joinFork` 自旋前 `leave`、醒来 `enter`）。
