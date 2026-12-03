# RQ1-R7 · 同一次运行里的四类读数（宿主一套 + 工作站一套）

`D-1204-68`(5) 要的四类——`commit`、版本管理（版本存活）、首次执行、程序内的遍——在**同一次运行**里各量一次。
两份读数页：

| 文件 | 机器 | 轮数 |
|---|---|---|
| `four-classes-host.csv` / `.meta.json` | 宿主 `88zjwei`（Linux，共享构建机） | 7 |
| `four-classes-workstation.csv` / `.meta.json` | 工作站（i7-14700K，Windows，28 逻辑核，绑核 `0x0FFF5555` + High 优先级） | 7 |
| `r7-union-host.csv` | 宿主，**R7 并集口径**的逐轮明细（见"R7 按 `D-1204-90`(4) 口径重算"） | 7 |
| `r7-union-workstation.csv` | 工作站，同上 | 7 |

**两套各自标机、不混算。** 两台机量的不是同一台机器上的同一份时间，只有"相位数与计数器"可以逐项对齐。

- 尖：`3c95c41494`（`80e4eeb93e` 并入了本车道那两个计时点；**含** `af74abda3b`；**不含 b4**）
- **b4 与本页无关**：b4 = `a2611d8d5c`（合并 `d9f438f210`）。`git merge-base --is-ancestor a2611d8d5c 3c95c41494` **为假**——它不在尖上；b4 当晚 04:34 才落地，**已决定回退 b4（`D-1204-91`），回退提交落地后本页读数不受影响**（本页读数取自 `3c95c41494`，它不含 b4）。本页早先版本把 b4 写成"尖上含有的那笔"，是**归因错误**，已改（详见"计数器：旧尖 → 现尖"一节）。
- 程序与命令（两套相同）：
  `camel benchmarks/cc/paper-data/training-residual-chain.cml std::profile gc_stats=1 std::macro std::opt std::fvm --time-phases=<json>`
- 同一进程出四类：`--time-phases` 的相位、spaces 行（`graph_sweep_ms` 与版本计数器）、`TRAIN` 行，都来自那一次运行；**不跨运行相加**。
- **这套读数用 profile 构建，是为了相位分解与 `live-version-holders` 计数**（该计数只在 `kProfile` 为真时编译进来），**不是为了时间**——profile 构建带着 Release 没有的插桩，所以**它的时间不与任何 Release 读数相除、不并列成同一张表**；本页所有占比都只在各自那 7 轮里成立。

## 两套并排（7 轮中位）

| 类 | 工作站 | 占整轮 | 宿主 | 占整轮 |
|---|---|---|---|---|
| 整轮 `total_ns` | **262.659 ms**（258.099–269.740） | — | **350.093 ms**（339.132–392.573） | — |
| ① `commit` | 14 相 **8.009 ms**（7.859–8.199） | 3.05 % | 14 相 **9.423 ms**（9.278–9.905） | 2.69 % |
| ② 版本管理（`graph_sweep_ms`） | **0.119 ms**（0.111–0.127） | 0.05 % | **0.184 ms**（0.176–0.226） | 0.05 % |
| ③ `first_execution` | 2 相 **0.688 ms**（0.668–0.702） | 0.26 % | 2 相 **0.770 ms**（0.760–0.777） | 0.22 % |
| ④ **R7 并集**（`commit ∪ first_execution ∪ pass[std::macro]` 的区间并集 + `graph_sweep_ms`） | **16.729 ms**（16.320–17.404） | **6.386 %**（6.257–6.559） | **19.130 ms**（18.591–21.025） | **5.447 %**（5.176–5.919） |
| ④′（**旧口径、已废**）5 个 `pass[…]` 直接相加 | 113.134 ms | ~~43.07 %~~ | 146.280 ms | ~~41.78 %~~ |
| 相位键数 | 177 / 177 / 177 / 177 / 177 / 177 / 177 | | 同 | |

**构造说明**：本页引的 `①②③` 是**中位数之比**（分子 7 轮中位 ÷ 分母 7 轮中位），`④` 与旧尖那条 `2.864 %` 是**逐轮比的中位**（每轮先按同一轮的 `total_ns` 算占比，再取中位）。两者相差 0.01–0.02 pp：`④` 的中位数之比是 `16.729 / 262.659 = 6.369 %`、逐轮比中位是 **6.386 %**；① 是 `8.009 / 262.659 = 3.049 %`、逐轮比中位 3.04 %。**论文写"占整轮 X%"时须指定是哪一种构造。**

**相位数与计数器两台完全一致**（`14 / 2 / 5 / 177`、`146 / 860 / 41`、`collections=1`），只有时间不同——**这是同一台尖（`3c95c41494`）在两台机上各量一次，计数器逐轮完全相同**：

```
commit 相位数      14        两台相同
first_execution    2         两台相同
pass 相位数        5         两台相同
phases 键数        177       两台相同
graph_collections  1         两台相同
versions_max       146       两台逐轮相同
versions_live_max  860       两台逐轮相同
programs_max       41        两台逐轮相同
```

## R7 按 `D-1204-90`(4) 口径重算（并集）—— 这就是第 ④ 类

**规格**：R7 的"程序内的遍"**只算程序自己调用的遍**，即 `pass[std::macro]` 这一段（`loss -> opt::cse -> with_grad` 就在这一段里）。
**分子** = `commit` 各相 + `first_execution` 各相 + `pass[std::macro]` 三者的**时间区间并集**（落在 macro 段里的 `commit` 相不重复计）+ `graph_sweep_ms`（整轮合计、没有相位，加在并集**外**、单列）；**分母** = 同一轮的 `total_ns`；**逐轮算百分比，7 轮取中位**。两套各自标机、不混算。

| 套 | **R7 = …%（并集）** | 逐轮区间 | 分子（中位） | 分母（中位） |
|---|---|---|---|---|
| 工作站 | **6.386 %** | 6.257 – 6.559 % | **16.729 ms** | 262.659 ms |
| 宿主 | **5.447 %** | 5.176 – 5.919 % | **19.130 ms** | 350.093 ms |

工作站逐轮（`r7-union-workstation.csv`）：

| 轮 | total_ms | `macro` | `commit` 并集 | `first_execution` | 并集合计 | `sweep` | R7 分子 | **R7 %** | 14 相里 macro/opt/其它 |
|---|---|---|---|---|---|---|---|---|---|
| 1 | 269.740 | 9.864 | 8.134 | 0.692 | 17.142 | 0.119 | 17.261 | **6.399** | 2/12/0 |
| 2 | 258.099 | 9.139 | 7.859 | 0.702 | 16.193 | 0.127 | 16.320 | **6.323** | 2/12/0 |
| 3 | 258.955 | 9.509 | 8.026 | 0.684 | 16.676 | 0.118 | 16.794 | **6.485** | 2/12/0 |
| 4 | 265.337 | 9.981 | 8.199 | 0.697 | 17.279 | 0.125 | 17.404 | **6.559** | 2/12/0 |
| 5 | 264.297 | 9.452 | 8.009 | 0.675 | 16.607 | 0.123 | 16.729 | **6.330** | 2/12/0 |
| 6 | 262.659 | 9.287 | 7.916 | 0.668 | 16.323 | 0.111 | 16.434 | **6.257** | 2/12/0 |
| 7 | 260.603 | 9.353 | 7.973 | 0.688 | 16.526 | 0.115 | 16.642 | **6.386** | 2/12/0 |

宿主逐轮（`r7-union-host.csv`）：

| 轮 | total_ms | `macro` | `commit` 并集 | `first_execution` | 并集合计 | `sweep` | R7 分子 | **R7 %** | 14 相里 macro/opt/其它 |
|---|---|---|---|---|---|---|---|---|---|
| 1 | 341.307 | 10.076 | 9.281 | 0.761 | 18.415 | 0.176 | 18.591 | **5.447** | 2/12/0 |
| 2 | 339.508 | 11.203 | 9.778 | 0.773 | 19.916 | 0.179 | 20.095 | **5.919** | 2/12/0 |
| 3 | 339.132 | 10.004 | 9.392 | 0.768 | 18.447 | 0.177 | 18.625 | **5.492** | 2/12/0 |
| 4 | 375.281 | 10.751 | 9.423 | 0.770 | 19.200 | 0.226 | 19.426 | **5.176** | 2/12/0 |
| 5 | 392.573 | 12.128 | 9.905 | 0.770 | 20.822 | 0.203 | 21.025 | **5.356** | 2/12/0 |
| 6 | 350.638 | 10.447 | 9.462 | 0.777 | 18.911 | 0.219 | 19.130 | **5.456** | 2/12/0 |
| 7 | 350.093 | 10.170 | 9.278 | 0.760 | 18.471 | 0.184 | 18.655 | **5.329** | 2/12/0 |

**14 个 `commit` 相落在哪个段——逐轮核过，不是从第 1 轮推广**：工作站与宿主的 **7 轮完全相同**，都是 **`pass[std::macro]` 段内 2 个、`pass[std::opt]` 段内 12 个、其余 0 个**（`2/12/0`）；`first_execution` 的 2 个都在 `pass[std::fvm]` 段内、不在 macro 段内。所以并集里 macro 段那 2 个 commit 已被 macro 段覆盖（不重复计），opt 段那 12 个**作为 commit 相仍计入分子**——它们是版本提交，不是"优化耗时"。

**旧口径已废**：早先的"5 个 `pass[…]` 直接相加 = 43.07 % / 41.78 %"把 `std::opt`（编译流水线里的优化）、`std::fvm`、`std::profile gc_stats=1`、`defunctionalize` 都算成了"程序内的遍"，与 `D-1204-90`(4) 的规格不符，本页改为上表；旧数只在并排表里以删除线保留，供对照。

## 计数器：旧尖 → 现尖（`programs_max` 在这台尖上是 **41**，不是 183）

```
旧尖 8ea5191831 / 169b04d46d:  programs_max=183  versions_max=1204  live_max=1331  collections=2  sweep_ms≈15.6
现尖 3c95c41494:                programs_max=41   versions_max=146   live_max=860   collections=1  sweep_ms=0.119（工作站）/ 0.184（宿主）
```

`183` 是**旧尖**的数字：`8ea5191831`（改前）与 `169b04d46d`（改后）两份日志逐字都是 `graph_programs_max=183`。现尖两台都是 **41**，且逐轮相同。**把 183 写进现尖的读数就是串台**，这里以原文对照钉住。

**结论：`collections 2 → 1` 与 `versions_max 1204 → 146` 是尖的内容变了，但"是 b4 省的"这个归因不成立，`af74abda3b` 也不成立。**

- **b4 不在尖上**：b4 = `a2611d8d5c`（合并 `d9f438f210`），`git merge-base --is-ancestor a2611d8d5c 3c95c41494` **为假**；它当晚 04:34 才落地，**已决定回退（`D-1204-91`）**——回退提交落地后本页读数不受影响（本页读数取自 `3c95c41494`，与 b4 无关）。
- **`af74abda3b` 解释不了这个差**：它（"Write nested array elements of a loop state in place"）确实在尖上，但**在 `8ea5191831` 与 `169b04d46d` 两个旧尖里也都在**（`--is-ancestor` 为真）——旧尖已含它，就不能由它解释旧尖 → 现尖的变化。
- **变化落在 `169b04d46d..3c95c41494` 这 126 个提交里**。这段里动"图引用 / 版本存活"的两笔是 `2b49acec4f`（"A graph refers to what its live nodes name, and a profile build counts who holds the live versions"：`draft_session.cpp` 113 行、`program.cpp` +60 行、`macro/rewrite.cpp` 12 行）与 `c2618ddb66`（"macro: the rewrite leaves the graphs the replaced call named"，经合并 `191f122537` 进尖）。**这两笔是候选，未钉死**——**钉死需逐笔构建测量，未做**（本任务"不重测"）。

就量级而言，"清扫次数与清扫时的版本数都变了"比"清扫变快"更能解释整轮 `852.299 ms → 262.659 ms`：旧尖整轮两次清扫（合计 `graph_sweep_ms≈15.6 ms`，清扫时 `versions_max=1204`），现尖一次（`0.119–0.184 ms`，清扫时 `versions_max=146`）。

## 四类不可加

四类的百分比**不能相加**：

1. 按 `D-1204-90`(4) 的 R7 口径，④ **就是** ①③ 与 `pass[std::macro]` 的区间并集再加 `graph_sweep_ms`——①③ 从构造上落在 ④ 里面，再加一遍就是把同一段时间数两次。之所以能这样并，是因为 `commit` 与 `first_execution` 都是 **depth=1**：宿主第 1 轮 `commit` 第 1 个起于 204.319 ms（`pass[std::macro]` 197.592–207.668 内），其余 12 个在 `pass[std::opt]` 208.071–308.357 内，`first_execution` 两个（311.982、317.849）在 `pass[std::fvm]` 308.367–339.848 内；逐轮分布见"R7 重算"一节（7 轮都是 macro 2 / opt 12 / 其它 0）。
2. `② 版本管理` 没有相位，取的是 spaces 行的 `graph_sweep_ms`（整轮合计的清扫时间），所以它只能**加在并集之外**、单独列，不能当作区间的并集成员。
3. `std::opt`（30.69 %）、`std::fvm`、`std::profile gc_stats=1`、`defunctionalize` 都**不属于** R7 的"程序内的遍"，单列，不进分子。

## `opt` 单列（编译流水线里的优化，**不进 R7**）

| 项 | 工作站 | 说明 |
|---|---|---|
| `pass [std::opt]` | 第 1 轮 **83.991 ms**；7 轮中位 **80.613 ms**（79.699–83.991）；占整轮 **30.69 %** | **depth=0**，与其余 `pass[…]` 不嵌套；按决策者口径**单列为"编译流水线里的优化"**，不并入 R7 |

工作站第 1 轮 5 个 `pass[…]` 逐个（depth 全 0，互不嵌套；**只有 `std::macro` 那一段属于 R7**）：

```
pass [std::profile gc_stats=1]            1.757 ms
pass [std::macro]                         9.864 ms
pass [std::defunctionalize report=false]  0.426 ms
pass [std::opt]                          83.991 ms
pass [std::fvm]                          21.120 ms
合计                                    117.158 ms
```

## 与记录里 `852.299 ms / 2.864%` 的关系

**尖的内容变了（含 `af74abda3b`、`2b49acec4f`、`c2618ddb66` 等，但不含 b4），不是计时点变了。**

- 本份工作站 262.659 ms 比记录的 852.299 ms 少 **3.24 倍**；记录那条 `2.864%` 是**旧尖**上**逐轮 `(collection + macro) / whole_ns` 的中位**（10 轮，drop round 1）。注意 `(collection 12.199 + macro 11.873) / 852.299 = 2.824 %` 是**中位数之比**，**不是** 2.864 %——2.864 % 只能按逐轮比的中位得到，两者不可互换。
- 本份同形状的两个数是**中位数之比**：工作站 `(0.119 + 9.452) / 262.659 = 3.644 %`；宿主 `(0.184 + 10.447) / 350.093 = 3.037 %`。若改成"逐轮比的中位"，工作站是 **3.633 %**（逐轮 3.701 / 3.590 / 3.718 / 3.809 / 3.623 / 3.578 / 3.633），宿主是 **3.004 %**（3.004 / 3.352 / 3.002 / 2.925 / 3.141 / 3.042 / 2.957）——方向不变、量级不变。
- 也就是说**占比反而升了**：分子缩了（collection 12.199 → 0.119），分母缩得更多（852.299 → 262.659）。这一句两边各取一种构造（旧尖是逐轮比中位、现尖是中位数之比），换成都用中位数之比是 2.824 % → 3.644 %，结论同样成立。
- 这两套与记录那套**不混算**，只作"旧尖 → 现尖"的说明。

## `contamination_check`（profile 构建往 stderr 吐的那一行）

profile 构建打开 `src/kernel/runtime/program.cpp:641` 的 `reportLiveVersionHolders()`（`if constexpr camel::profile::kProfile`），**每跑一次吐一行**：

```
[camel] live-version-holders: current_programs=1 current_graphs=0 detached_programs=0 detached_graphs=0 pinned_programs=41 pinned_graphs=146 provisional_programs=41 provisional_graphs=146 run_programs=0 run_graphs=0 rooted_graphs=146 marked_graphs=146 marked_graphs_outside_roots=0 marked_programs_outside_roots=0 programs=41
```

- 命中数：**工作站 7/7、宿主 7/7 各 1 行**。
  复现（`grep -c` 等价）：`Select-String -LiteralPath 'D:\Temp\cc-eval\r7\ws-w<1..7>.log' -SimpleMatch 'live-version-holders'`
- **它不污染本读数**：打印点在 `settle` 里、落在那**唯一一次 graph-space 清扫内部**，因此它的开销已经算在 `graph_sweep_ms` 里（本份 0.111–0.127 ms 就含它）；而本套只从输出里取 `graph_sweep_ms=` 与 `TRAIN`，**没有任何一处比 stderr 全文**。
- 旧尖 `8ea5191831`、`169b04d46d` 的同类日志是 **0 行**（那个报告点是后并入尖的）。所以"0 次"只描述那两个尖。

## 没当读数的两件

- 构建那次附带的计划段（`feat/opt -Tier fast`，`pass 549 / fail 16`）：**不当读数**——profile 构建比 stderr。
- `check-doc-links`、`count-library-lines.mjs:9` 的红：**既有红，不认领**。

## 数据与复现

读数页只提交 CSV 与 meta。原始日志不进仓库，路径写在各自的 `.meta.json` 的 `raw` 段：

```
D:\Temp\cc-eval\r7\tip3-w<1..7>.json / .log   宿主 7 轮（外加 tip3-load.tsv、build-tip-b4.log）
D:\Temp\cc-eval\r7\ws-w<1..7>.json / .log     工作站 7 轮（外加 ws-rounds.csv、ws-build-profile.log）
```

- 宿主：`internal/tools/camel-remote.ps1 -Build profile …`，`BUILD_EXIT=0`，`RelWithDebInfo`，`footprint 0effd1ab1ca4_…g3c95c41494`，`load1` 逐轮 **28.88**（不是安静机，仅供同机对照）。
- 工作站：`node ./scripts/profile.js`（`npm install` 不需要：构建脚本只 import node 内置模块），`BUILD_EXIT` 等价为 0，`RelWithDebInfo`，`footprint 0cbaabe70c56_promotion/130_552_g3c95c41494`；测量时绑核 `0x0FFF5555`、`PriorityClass=High`、电源高性能（原本即是）、每轮起跑前 `camel.exe` 进程数 **0**；逐轮的 `PercentProcessorTime` 与 `ProcessorQueueLength` 记在 CSV 的 `cpu_pct` / `queue_length` 列，**不能当 `load1` 用**（瞬时采样；第 2 轮读到 77 % 却是七轮里最快的一轮）。