# 性能闸门按基准程序的比值判

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：设计。负责人 2026-11-30 定。

## 2026-11-30 19:5x 协调者：`ratio-gate` 判据=设计/读数类，不起枝（`lane-stdlib-reds` 交回）

- 判据原文：`title="性能闸门按基准程序的比值判"`、`owner="decision-maker"`、`stage="设计"`、`branches=[]`、`criteria=["固定的原生基准程序，读数开头结尾各跑一次", "比值表进仓库", "前后差太多记不可比"]`。
- 读数：`test/plans/perf/**` 计划 **30** 个、用例 **117** 条、声明 `cpu_budget_ms` **81** 条；`test/tools/run-tests.mjs` 里 ratio/baseline 实现 **0 处**（44 处命中全是单词内巧合）⇒ 现状只有绝对毫秒预算一种判据。
- 设计结论（三条判据各落一个物件）：① 原生基准 `test/tools/ratiobase/ratiobase.cpp`（不链 Camel、防优化、提交固定），读数开头结尾各跑一次；② 比值表 `test/plans/perf/ratio_baseline.json`（键=`计划:用例`，值=比值+档位；只由工作站读数更新、单独一笔写依据）；③ 闸门 = `本轮比值/基线比值 > N` 判红、开头结尾基准相对差 `> M` ⇒ 整轮 `不可比`（照存不判红绿）。
- **`N`、`M` 两个数本格给不出**：构建机计时不可比（工具原文 `[load] WARNING: 1m load 15.08 > 8 -- readings taken now are not comparable to quiet-host readings`），只能在绑核高性能独占的工作站上定。
- 后续若要落实现（`run-tests.mjs` 的 `ratio_of`/`ratio_baseline.json` 读法、`summary.json` 记两次基准、`camel-remote` perf 线加首尾基准）——属元层，归决策者；本事项 `owner=decision-maker`，不派开发格。
