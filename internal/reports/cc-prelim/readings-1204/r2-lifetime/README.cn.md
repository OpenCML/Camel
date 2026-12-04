# `RQ1-R2`（`115-4`）· 版本寿命：`10^5` 轮后的存活版本最大值（初读，构建机，不计时）

**一句话**：把图空间挤到 `graph_mb=1`（逼它回收）跑 `10^5` 轮后，存活版本最大值是 **593**、退出时 **528**，峰值 **1095 KB**，共 **183 次回收**；同一程序用默认预算跑 `10^5` 轮则在 28 分钟里长到 **18.2 GB 常驻仍未结束**，没有读数——两个预算不是一个量级，不能拼成一条增长曲线。

## 读数

程序 `benchmarks/cc/probes/v1_version_live.cml`，只改一个字面量 `let rounds = 10000;` → `100000`（副本 `v1_100k.cml` 在本目录），命令：

```
camel --gc graph_mb=1 /tmp/v1_100k.cml opt::cse std::profile gc_stats=1 report=false hints=false std::fvm
```

`exit 0`，stdout `v1 rounds=100000 total=575000.000000`，stderr 原文：

```
[camel] spaces: graph_used_kb=0 graph_peak_kb=1095 graph_reserved_mb=64 graph_segments=1 graph_allocs=400094 graph_limit_mb=256 graph_collections=183 graph_sweep_ms=1796.84 graph_programs_max=5 graph_programs_final=5 graph_versions_max=46 graph_versions_final=46 graph_versions_live_max=593 graph_versions_live_final=528 …
```

| 字段 | 值 |
|---|---|
| **存活版本最大值** `graph_versions_live_max` | **593** |
| 退出时存活 `graph_versions_live_final` | 528 |
| 构造版本最大值 `graph_versions_max` | 46 |
| **峰值内存** `graph_peak_kb` | **1095 KB（1.07 MB）** |
| 回收次数 `graph_collections` | 183（`major=182 requested=182 by_other=182`） |
| 清扫耗时 `graph_sweep_ms` | 1796.84 |
| 程序数 `graph_programs_max` | 5 |
| 分配次数 `graph_allocs` | 400094 |
| 空间上限 `graph_limit_mb` | 256 |

逐轮一行的 CSV 在 `v1-100000-rounds.csv`（两行：这一行 + 被终止的默认预算那一行，后者的 `status=stopped`）。

## 同一程序 `10^4` 轮的旁证

`internal/reports/cc-prelim/readings-rq1-r3.md:69-73`：默认预算下 `10^4` 轮 `graph_versions_live_max=10 006`、`graph_peak_kb=18 757`（18.3 MB）。**那一行没有回收**（`collections` 未触发），本页那一行是**挤到 1 MB 的回收态**——两者是两种制度，不是"涨了 10 倍还是涨了 100 倍"的同一根曲线。

## 默认预算为什么没有读数

同一程序、同样的 `10^5` 轮、不带 `--gc`：跑了 28 分钟、常驻到 **18.2 GB**、一次回收都没有，`[camel] spaces:` 一行也没打出来，人工终止（PID 当日记录在交回里）。**这说明默认预算在 `10^5` 轮上既不回收也不封顶**——按"没取到"记，不写数。

## 口径与限制

- 这是**初读**（prelim）：共享构建机、起跑时 `loadAtStart: 37.25 36.14 28.73`、与别的车道共用令牌池（`CAMEL_RUN 88b7913d6`），**不计时**，只读计数器。
- 读数树 `camel-work/merge-seat-1`，`23a9ca7c9c`（Release、`dirty=false`、`Camel v0.2.50 (Build 257a01ced6cd_promotion/129_900_g23a9ca7c9c)`）；取值时尖是 `0a00617d73`，该树是它的祖先、差 56 笔——**这是初读，差 56 笔这件事写着、不当成没有**。
- 每个预算各跑一次，没有重复；判据按派工：程序跑完 `exit 0`、给出"存活版本最大值"与"峰值内存"两个原文数——挤到 1 MB 的那次两者都有，默认预算那次两者都没有（见上）。