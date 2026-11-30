# 合并吞吐：已换底的车成批进车、构建机 fetch 故障

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。

## 2026-11-30T16:40+08:00 协调者：晋级 97 已落

`develop` 从 `429661ff1f` 前进到 **`3353f7585b`**（2 号位按 `D-1130-243` 起的晋级 97，起点含 `dm/autodiff-a7` 与 `dm/work-items` 两车 + 我的文档批）。`origin/integration` 现 `5da01ece1d`（我的绑定表批）。
下一轮晋级 98 的条件由决策者定：`case-threads` 一进 integration 就当轮起（它还在解推前钩子的过程痕迹）。

## 2026-11-30T18:05+08:00 读数：两枝定稿（铁律 31 自查过）

`lane/case-threads@89a6a1302f` **三笔**（`b3c500749f` 外部池宽度=持有令牌数、`a2cb06c1dd` 三个计划声明 `cores`、`89a6a1302f` 注释清理）；自有文件只有 `test/tools/run-tests.mjs` + `test/plans/feat/para/core.plan.toml` + `test/plans/feat/modules/json_value.plan.toml`。对 `3353f7585b` 报 126 changed files 是"尖上已有文档批、而枝基底更老"的**单侧缺失**，`merge-base..HEAD` 只有那 3 个文件。D-1130-241 的证据（枝上提交原文）：`mm.blocks :: dlpack_complex_numpy` **1040 ms CPU vs 209 ms wall（4.97×）而只持一个令牌**、`python_binding.boundary` **4.24×**、`grad_function_values.reference` **4.17×**、**8 条超 2×**；修法是运行器把 `OMP/MKL/OPENBLAS_NUM_THREADS` 设成令牌数、且**只对非 `camel` 的工具设**（对全部工具设会让 `pools.cli_*` 四条红）；修后超 2× 从 8 → **0**、最高 4.97 → **1.90**，`[SLOT] slots held 15.95/16, concurrency 1.42`，`[SPLIT] build 15.0 s / test 315.3 s`（换前 615.9 s）。

`lane/docs-examples-self-contained@91ef3a9fe4` **九笔**（9 条不同文档主线，非中间态，保留）。

## 2026-11-30T16:03+08:00 `pre-push` 的 trace 判据：两个并存的原因（一次实测）

`seat-merge-2` 单装 `function-value-signature` 时推被拒两次，原文 `process traces in comments: 2 in the lines added by b3af8b88f74c..227d1ff21ae7 (scanned 54 files, 655 comment lines)`，两行在 `internal/tools/camel-oversight/items.js:240-241`——**那是已在尖上的 `ef7979fbda`（`dm/work-items`）写的，不是这条枝改的**。

**原因一（钩子侧，归决策者修）**：`judge_range` 用一个边界做 `base..tip` 的整体 diff，会把这段区间里**已经合入的别人的改动**算成"本次推送新加"。决策者已派子代理改成"只读本次推送新带来的提交各自的 diff"（`dm/trace-range`，`D-1130-261`）。

**原因二（合并位侧，归我们）**：`judge_range` 的区间是 `git rev-list --boundary <tip> --not --remotes`，**树里 `origin/integration` 一过期**，已合入的提交在 `--not --remotes` 眼里就"不在任何远端 ref 上"，于是整个集合变大、把别人的文件扫进来。`seat-merge-2` 那次树的 `origin/integration` 停在 `b3af8b88` 就是实例。

**合并位动作（已写进口径）**：**每次起车、每次重推之前先 `git fetch origin`**，并核 `git rev-list --count origin/integration..<tip>` 是 0 或只含本次合并；`-Cancel` 报 `no run in progress` 但推被拒时，先查树里 ref 是否过期，再谈钩子。

**同日的处置**：`items.js:240-241` 那两行注释由决策者确认改法（不含分支名的说法），单独一笔 `06f8d0de73` 随车进了尖，**不回退**。
