# 窗口读数 · 段 7：`rewrite-eqsat` —— 贪心路 vs 饱和路（`rewrite-timed.cml`，**一个程序、单次**）

**两件事先说清**：① **计数两列（`cost_greedy` / `cost_eqsat`）今天"未测"**——它们不是这个驱动产的（见 §四），补它需要对每个程序在贪心路/饱和路各取一次 `GRAPH_STATS` 节点数，**今天没有这份 reading**；② 本表**只有一个程序**（`rewrite-timed.cml`），**不是**论文里那张多程序表；每项**只跑一次，无中位、无离散**。

- 执行：`lane-editview-commit`；窗口：**2026-12-02 06:31:34 → 06:31:39**（3 次 `camel` 调用，5 秒，全程唯一 `camel.exe`）
- 起跑记录：`camel 0`、`_Total 21.7 %`、`tree 0e32202727`、`status 0 行`；收工 `camel 0`；收工后 `_Total` 三采样 **27.0 / 34.9 / 33.7 %**
- **provenance**
  - `# tree 0e32202727057cc1a68fc3a601f3895aa87c06b3 | worktree head at start 0e32202727057cc1a68fc3a601f3895aa87c06b3 | status 0 line(s)`
  - `# binary artefact snapshot camel.exe sha256_16 243c52618bbb34f8 | builtAt 2026/12/1 18:22:18 | revision 0e3220272705… | dirty False`
  - `# mirror: rewrite-eqsat.mjs from origin/integration blob fa79d5780318d4fbad7a0efcdddba90825358c9d, load gauge left blank in the mirror (sha256_16 37d671164c0fb110); rewrite-timed.cml blob bef2fcb57d9dc4623f7173f1f86d2e52b22b1cc0 unmodified (sha256_16 92465a6da2979bef); the tree files are untouched`
  - `# the tree's copy of the load gauge is being unified to an empty column on lane/cc-eval-readings-load-gauge; the reading below is the patched mirror`
- 命令（原样；**与 `--smoke` 同一条**，只是换了 `--out`。`--pass` 默认 `std::nvm`、`--timeout` 默认 300，**都没改**）：
  ```
  node D:\Temp\2026-12-02-window\eqsat\benchmarks\cc\paper-data\rewrite-eqsat.mjs \
    --camel D:\Temp\2026-12-02-window\camel-home\bin\camel.exe \
    --out  D:\Temp\2026-12-02-window\eqsat\eqsat-batch.csv
  ```
- 原始产物：`D:\Temp\2026-12-02-window\eqsat\{eqsat-batch.csv, eqsat-batch.log, eqsat-smoke.csv, eqsat-smoke.log}`

## 一、读数（CSV 原文，3 行）
```
item,value,unit,status,load_pct,note
time_greedy,0.00381190,s,ok,,pipeline std::opt
time_eqsat,0.00356620,s,ok,,pipeline std::cxx::saturate rewrite::extract cost=rules::nodes
time_saturation,0.0949985,s,ok,,profile phase, not a wall clock (取 profile 相位、非墙钟): name=pass detail=std::cxx::saturate depth=0 wall_ns=94998500 (from --time-phases of the saturating run)
```
| item | 值 | 含义（读自哪里） |
|---|---|---|
| `time_greedy` | **3.812 ms** | 程序内 `time::timed` 的 `REWRITE-WORK seconds=`（贪心路 `std::opt` → `std::nvm`） |
| `time_eqsat` | **3.566 ms** | 同一段工作，饱和路 `std::cxx::saturate rewrite::extract cost=rules::nodes` → `std::nvm` |
| `time_saturation` | **95.0 ms** | **取相位桶（`--time-phases`）、Release 快照**：`name=pass detail=std::cxx::saturate depth=0 wall_ns=94998500` |

- **`time_saturation` 的口径**：驱动 `note` 原话 "profile phase, not a wall clock" 保留；但**它不是"profile 构建"的产物**——是 Release 快照 + `--time-phases` 里的 **saturate 那一趟的相位桶 `wall_ns`（depth-0）**，不是进程墙钟。这台工作站禁 `profile` 构建，页里**不写"profile 构建"**。
- **单次、无中位/离散**：驱动每路只跑一次（没有 `reps` 参数）。
- `load_pct` 空列：镜像按裁定删掉 WMI 量具，**由 gate 记录**（见页头三采样）。
- **两列时间的关系不作比值结论**：3.812 ms vs 3.566 ms 是**两个不同的前置处理**（贪心 vs 饱和+抽取）之后的同一段工作，单次测量、无离散 ⇒ **不写成"eqsat 快 7 %"**。

## 二、`--smoke` 的值（**不作读数**，只作"量具通了"的证据）
`--smoke` 那次的三个值 **6.2914 ms / 3.7438 ms / 102.835 ms** —— **不进本表、不进论文**；它证明的是 `PHASE-FILE 13530B n=139 passes=pass/std::cxx::saturate …` 这行能拿到，即**相位桶在这台机的 Release 快照上可取**。真跑与 smoke 的命令**完全相同**（`--smoke` 只置一个布尔、多打一行 `PHASE-FILE`），差别只有窗、`--out`、和那一行。

## 三、计数两列：**未测**（不是本驱动产的）
- `columns.json` 给了 `rewrite-eqsat` 的列：`program, cost_greedy, cost_eqsat, time_greedy, time_eqsat, time_saturation, saturation_s`。
- `paper-data.mjs` 里这两列读的是 **`greedy_nodes` / `saturate_nodes`**（备注原文：`GRAPH_STATS of the greedy road` / `GRAPH_STATS of the saturating road`）——**`rewrite-eqsat.mjs` 只产 3 行时间，不产计数**。
- 现成的 `--rewrite-quality` CSV（`internal/reports/cc-eval-prelim/2026-11-28/B-rewrite-quality.csv`）列是 `rewrite,implementation,case_id,verdict,wall_ms,nodes,graphs,comparison,source`，**没有那两列**。
- ⇒ **补它需要**：对每个程序，在贪心路 `std::opt` 与饱和路 `std::cxx::saturate`（+`rewrite::extract cost=rules::nodes`）上各取一次 `std::stats` 的 `GRAPH_STATS` 节点数，逐程序成行。**今天没有这份 reading，照实标"未测"**（不拿段 4 的 `cost_ns` 顶替——那不是一件事）。
- 另：表里 `program` 列本该是多程序各一行，**本表只有一个程序**，**不伪装成多程序表**。

## 四、这一段怎么引
1. **可引**：`rewrite-timed.cml` 这一个程序上，贪心路/饱和路的工作段各约 3.8 / 3.6 ms（**单次**）；saturate 那一趟的相位桶约 95 ms。
2. **不可引**：① 两列时间的**比值**（单次、无离散，且前置处理不同）；② 把 95 ms 当"进程墙钟"或当"`profile` 构建的读数"；③ 把本表当**多程序**表；④ `cost_greedy`/`cost_eqsat` 用任何别的列替代。
3. 驱动**不绑核**、**不设 `-t`** ⇒ 与绑核段（段 1/2/3/5）不同口径，跨段不可相除。