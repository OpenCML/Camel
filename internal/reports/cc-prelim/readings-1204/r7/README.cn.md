# RQ1-R7 · 同一次运行里的四类读数（宿主一套 + 工作站一套）

`D-1204-68`(5) 要的四类——`commit`、版本管理（版本存活）、首次执行、程序内的遍——在**同一次运行**里各量一次。
两份读数页：

| 文件 | 机器 | 轮数 |
|---|---|---|
| `four-classes-host.csv` / `.meta.json` | 宿主 `88zjwei`（Linux，共享构建机） | 7 |
| `four-classes-workstation.csv` / `.meta.json` | 工作站（i7-14700K，Windows，28 逻辑核，绑核 `0x0FFF5555` + High 优先级） | 7 |

**两套各自标机、不混算。** 两台机量的不是同一台机器上的同一份时间，只有"相位数与计数器"可以逐项对齐。

- 尖：`3c95c41494`（`80e4eeb93e` 并入了本车道那两个计时点；`d9f438f210` 是 b4：循环状态取自数组本身，不是它的副本）
- 程序与命令（两套相同）：
  `camel benchmarks/cc/paper-data/training-residual-chain.cml std::profile gc_stats=1 std::macro std::opt std::fvm --time-phases=<json>`
- 同一进程出四类：`--time-phases` 的相位、spaces 行（`graph_sweep_ms` 与版本计数器）、`TRAIN` 行，都来自那一次运行；**不跨运行相加**。

## 两套并排（7 轮中位）

| 类 | 工作站 | 占整轮 | 宿主 | 占整轮 |
|---|---|---|---|---|
| 整轮 `total_ns` | **262.659 ms**（258.099–269.740） | — | **350.093 ms**（339.132–392.573） | — |
| ① `commit` | 14 相 **8.009 ms**（7.859–8.199） | 3.05 % | 14 相 **9.423 ms**（9.278–9.905） | 2.69 % |
| ② 版本管理（`graph_sweep_ms`） | **0.119 ms**（0.111–0.127） | 0.05 % | **0.184 ms**（0.176–0.226） | 0.05 % |
| ③ `first_execution` | 2 相 **0.688 ms**（0.668–0.702） | 0.26 % | 2 相 **0.770 ms**（0.760–0.777） | 0.22 % |
| ④ 程序内的遍（5 个 `pass[…]` 之和） | **113.134 ms**（111.415–117.158） | 43.07 % | **146.280 ms**（143.631–150.384） | 41.78 % |
| 相位键数 | 177 / 177 / 177 / 177 / 177 / 177 / 177 | | 同 | |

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

## 计数器：旧尖 → 现尖（`programs_max` 在这台尖上是 **41**，不是 183）

```
旧尖 8ea5191831 / 169b04d46d:  programs_max=183  versions_max=1204  live_max=1331  collections=2  sweep_ms≈15.6
现尖 3c95c41494:                programs_max=41   versions_max=146   live_max=860   collections=1  sweep_ms=0.119（工作站）/ 0.184（宿主）
```

`183` 是**旧尖**的数字：`8ea5191831`（改前）与 `169b04d46d`（改后）两份日志逐字都是 `graph_programs_max=183`。现尖两台都是 **41**，且逐轮相同。**把 183 写进现尖的读数就是串台**，这里以原文对照钉住。

**结论：`collections 2 → 1` —— b4（`d9f438f210`）把整轮里多出来的那一次清扫省掉了。** 这比"清扫变快"更能解释整轮 `852.299 ms → 262.659 ms`：旧尖整轮有两次 graph-space 清扫（合计 `graph_sweep_ms≈15.6 ms`，清扫时 `versions_max=1204`），现尖只有一次（`0.119–0.184 ms`，清扫时 `versions_max=146`）。

## 四类不可加

四类的百分比**不能相加**，原因有两层，都是可从数据直接看出来的：

1. `commit` 与 `first_execution` 是 **depth=1**，落在 `pass[…]` 里面：宿主第 1 轮 `commit` 第 1 个起于 204.319 ms（在 `pass[std::macro]` 197.592–207.668 内），随后 4 个与 293.236–307.497 那 8 个落在 `pass[std::opt]` 208.071–308.357 内；`first_execution` 两个（311.982、317.849）在 `pass[std::fvm]` 308.367–339.848 内。⇒ ①③ 是 ④ 的子集。
2. `② 版本管理` 没有相位，取的是 spaces 行的 `graph_sweep_ms`（整轮合计的清扫时间），不是某个相位的跨度。

## `opt` 单列（论文引用"优化占程序内时间"的唯一来源）

| 项 | 工作站 | 说明 |
|---|---|---|
| `pass [std::opt]` | 第 1 轮 **83.991 ms**；7 轮中位 **80.613 ms**（79.699–83.991）；占整轮 **30.69 %** | **depth=0**，与其余 `pass[…]` 不嵌套 |

工作站第 1 轮程序内的遍逐个（depth 全 0，互不嵌套）：

```
pass [std::profile gc_stats=1]            1.757 ms
pass [std::macro]                         9.864 ms
pass [std::defunctionalize report=false]  0.426 ms
pass [std::opt]                          83.991 ms
pass [std::fvm]                          21.120 ms
合计                                    117.158 ms
```

## 与记录里 `852.299 ms / 2.864%` 的关系

**尖的内容变了（含 b4 `d9f438f210` 等），不是计时点变了。**

- 本份工作站 262.659 ms 比记录的 852.299 ms 少 **3.24 倍**；记录那条 `2.864%` 是**旧尖**上 `(collection 12.199 + macro 11.873) / 852.299`。
- 本份同形状：工作站 `(0.119 + 9.452) / 262.659 = 3.644 %`；宿主 `(0.184 + 10.447) / 350.093 = 3.037 %`。
- 也就是说**占比反而升了**：分子缩了（collection 12.199 → 0.119），分母缩得更多（852.299 → 262.659）。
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