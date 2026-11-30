# ssa-loop-in-arm

## 2026-11-30T17:05+08:00 立项（从旧枝 `lane/ssa-path` 里捞出来的唯一代码类独有物）

`lane-ssa-residue` 用 `git cherry lane/ssa-default-path lane/ssa-path origin/integration` 逐笔看过旧枝 `lane/ssa-path`：12 笔里 8 笔在 `lane/ssa-default-path` 上无等价补丁，其中**只有 1 笔是代码**——`aad39fe319` 加了 `LoweringClass::LoopInArm`，把"一个写在分支臂里的循环、又写同一个 `var`"这个形状**从内部错误变成具名拒绝**。我枝 `LoopInArm` 出现 0 次（`VarArgument` 23 次、`LoopCarried` 8 次都在）。

它与 `ssa-default-path` 修的那条是**兄弟面**：那条修的是"循环体是流机器自己的工作臂"能跑通（`stream_loop_carried.cml`，`0940361adb`）；这一笔记的是"臂里还有循环、又写同一个 `var`"仍必须被拒，只是要拒得**有名有字**。

**为什么不并进 `lane/ssa-default-path`**：一条分支是一个事项的一份干净交付（r31）；这两件事的验收读数不同（一个是"跑出 3"，一个是"报出哪个拒绝"）。

**落地**：闸降到 40 以下后开 `lane/ssa-loop-in-arm`，从 `aad39fe319` cherry-pick，配一条最小用例（臂里的循环写同一个 var ⇒ 具名拒绝原文），`--changed` 新增红 0。

**旧枝 `lane/ssa-path` 的处置因此改口**：原判"被取代、落地后删"，现在**捞完 `aad39fe319` 再删**——它还有 2 个探针用例（`cut_f_only.cml`、`cut_inc_array_arm.cml`）与 2 个探针计划（`arm_join_region.plan.toml`、`fannkuch.plan.toml`）值得随这一笔一起搬。
