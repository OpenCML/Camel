# 合并吞吐：已换底的车成批进车、构建机 fetch 故障

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。

## 2026-11-30T16:40+08:00 协调者：晋级 97 已落

`develop` 从 `429661ff1f` 前进到 **`3353f7585b`**（2 号位按 `D-1130-243` 起的晋级 97，起点含 `dm/autodiff-a7` 与 `dm/work-items` 两车 + 我的文档批）。`origin/integration` 现 `5da01ece1d`（我的绑定表批）。
下一轮晋级 98 的条件由决策者定：`case-threads` 一进 integration 就当轮起（它还在解推前钩子的过程痕迹）。

## 2026-11-30T18:05+08:00 读数：两枝定稿（铁律 31 自查过）

`lane/case-threads@89a6a1302f` **三笔**（`b3c500749f` 外部池宽度=持有令牌数、`a2cb06c1dd` 三个计划声明 `cores`、`89a6a1302f` 注释清理）；自有文件只有 `test/tools/run-tests.mjs` + `test/plans/feat/para/core.plan.toml` + `test/plans/feat/modules/json_value.plan.toml`。对 `3353f7585b` 报 126 changed files 是"尖上已有文档批、而枝基底更老"的**单侧缺失**，`merge-base..HEAD` 只有那 3 个文件。D-1130-241 的证据（枝上提交原文）：`mm.blocks :: dlpack_complex_numpy` **1040 ms CPU vs 209 ms wall（4.97×）而只持一个令牌**、`python_binding.boundary` **4.24×**、`grad_function_values.reference` **4.17×**、**8 条超 2×**；修法是运行器把 `OMP/MKL/OPENBLAS_NUM_THREADS` 设成令牌数、且**只对非 `camel` 的工具设**（对全部工具设会让 `pools.cli_*` 四条红）；修后超 2× 从 8 → **0**、最高 4.97 → **1.90**，`[SLOT] slots held 15.95/16, concurrency 1.42`，`[SPLIT] build 15.0 s / test 315.3 s`（换前 615.9 s）。

`lane/docs-examples-self-contained@91ef3a9fe4` **九笔**（9 条不同文档主线，非中间态，保留）。
