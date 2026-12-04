# slow 层里几条长用例为什么这么长：backend_differential.tree 165 秒、selfchecks.host_tokens 97 秒、selfchecks.promote（读数到了再加）

## 2026-12-04T21:24+08:00 协调者：阶段

立项，当前阶段：设计。

## 2026-12-04 夜（协调者）

- 2026-12-04 21:25（协调者） **来源**：合并位 `seat/gate-anonnext` 那条纯测试读数墙钟 **25.8 分钟**（`[tier] fast,slow: 84 plan file(s), 2380 declared test entries`），超了负责人定的 **15 分钟合并预警线**。决策者 `D-1204-292` ③ 判：**15 分钟不改、也不靠挪层躲开**，要动的是长用例本身，于是立本卡。
- 2026-12-04 21:25（协调者） **已知的三条（读数原文）**：`backend_differential.tree` **164.8 s**、`selfchecks.host_tokens` **96.91 s**、`selfchecks.merge_batch` 30.73 s（同批）；`selfchecks.promote` 那一行还没跑到，读数到了再加进本卡。
- 2026-12-04 21:25（协调者） **同一形状的第二例**：甲① 那轮（`lane/cc-eval-readings-mnist-fs-order`）纯测试也是 **22.5 分钟**，慢的是铺开的单条长用例，不是某个 300 s 超时。⇒ 这不是一次事故，是 slow 层的常态宽度问题。
- 2026-12-04 21:25（协调者） **判法定死**：能拆小的拆小、能提速的提速，目标值要写出来；**把慢用例挪出 slow 层不算修**（那只是让合并读数看不见它），除非能证明“它读的东西别的层已覆盖”；不改 15 分钟阈值（归负责人）；本卡属**元层**（测试计划与运行器），改用例与自检工具、不改语言语义。
- 2026-12-04 21:25（协调者） **顺带记一条基础设施事实**（决策者 `D-292` ④ 让我记）：`D-1202-579` 那条“树里副本与已装版本不同”在这台机上**不成立**——树与已装 `host-tokens.sh` 的 sha256 相同（`a5828dc2c502a49d`），真正原因是 **serve 没在跑**（`serve: none (no lock at …/serve.lock)`），池只剩直接锁文件发牌；合并位从树目录重装并起 serve 后恢复（`size=30 … serve=a5828dc2c502`）。**“serve 没在跑的告警”归决策者加进 oversight，协调者不动元层。**
- 2026-12-04 21:50（协调者） **`selfchecks.promote` 的读数到了（决策者 `D-291` ① 要的那一行，丙 gate 原文）**：`[TIMEOUT] …/test/plans/feat/tools/selfchecks.plan.toml selfchecks.promote killed: 693431 after 300013 ms`、`[FAIL] selfchecks.promote timed out on the first pass and again on re-run（load 42.14 36.87 34.42）`、`[output] both empty`。**同一轮里 `framed.faults.*` 全毫米级**（`isolated.prl 45.38 ms`、`rem/div/depth/index` 全 <100 ms）。
- 2026-12-04 21:50（协调者） **这一条说明它不是甲①的**：丙车（`lane/d271-anon-next`）不动 `internal/tools/**`、不动 selfchecks 的选中面，照样 300 s 被杀、重跑再杀 ⇒ **极可能是尖上既有**；按 `D-292` ② 仍要在尖上点名读一遍才定，但本卡先把它当第四条待查：**`selfchecks.promote` 为什么要 5 分钟以上**（它自己超时 600 s，两次 300 s 都被杀；两次 `output both empty` 说明它连一行解释都没输出——先查它是不是卡在一个不返回的调用上）。
- 2026-12-04 21:50（协调者） **这条也是合并读数 42.2 分钟里的一部分**：两次 300 s 的 promote 加一次重跑已经占约 10 分钟；剩下的 `backend_differential.tree 164.8 s`、`selfchecks.host_tokens 96.91 s` 等铺开的慢用例才是另一半。**判据不变**：查它为什么长、能拆就拆能提速就提速、挪层不算修。
