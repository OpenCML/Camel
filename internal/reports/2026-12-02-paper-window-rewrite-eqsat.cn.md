# 窗口读数 · 段 7：`rewrite-eqsat` —— 计时三列（表 A）+ 计数两列（表 B，比值；表 C，原始数）

**三张表分开写，因为它们不是一件事**：表 A 是**一个程序**（`rewrite-timed.cml`）的**时间**，单次、无离散；表 B/C 是**五个程序**的**节点计数**，来自树里已有的 `benchmarks/cc/perf-w/w8-field-equality.mjs`（`std::stats` 的 `GRAPH_STATS`），**与表 A 不是同一个读取器**。表 B 用**比值**，因为 `reread-manifest.json:359` 把这两列的单位定义成 **"costs relative to the unoptimized program"**；表 C 放原始节点数供核对。

- 执行：`lane-editview-commit`；二进制快照 `camel.exe` `sha256_16 243c52618bbb34f8`（`builtAt 2026/12/1 18:22:18`，树 `0e3220272705…`）
- **表 A** 窗口：`06:31:34 → 06:31:39`（3 次调用，5 秒）；起 `camel 0` / `_Total 21.7 %` / `status 0 行`；收 `camel 0`；收后 `_Total` 三采样 27.0 / 34.9 / 33.7 %
- **表 B/C** 窗口：`07:09:56 → 07:10:01`（5 程序 × 2 路，5 秒）；起 `camel 0` / `_Total 21.6 %`；收 `camel 0`。分母另取：`07:10:08 → 07:10:09`（5 次 `std::stats std::nop`），起收均 `camel 0`
- **provenance**
  - `# tree 0e32202727057cc1a68fc3a601f3895aa87c06b3 | worktree head at start 0e32202727057cc1a68fc3a601f3895aa87c06b3 | status 0 line(s)`
  - `# mirror: rewrite-eqsat.mjs from origin/integration blob fa79d5780318d4fbad7a0efcdddba90825358c9d, load gauge left blank only (sha256_16 37d671164c0fb110); rewrite-timed.cml blob bef2fcb57d9dc4623f7173f1f86d2e52b22b1cc0 unmodified (sha256_16 92465a6da2979bef)`
  - `# counts reader: benchmarks/cc/perf-w/w8-field-equality.mjs, run with --bin <the snapshot>; its own CSV is tracked and was byte-identical after the run (git status: 0 lines on that path); the numbers below are the run's`
  - `# denominator: camel <program> std::stats std::nop, the unoptimized road's GRAPH_STATS nodes`

## 表 A（主）：时间三列 —— 一个程序 `rewrite-timed.cml`，**单次、无中位/离散**
| item | 值 | 读自哪里 |
|---|---|---|
| `time_greedy` | **3.812 ms** | 程序内 `time::timed` 的 `REWRITE-WORK seconds=`（贪心路 `std::opt` → `std::nvm`） |
| `time_eqsat` | **3.566 ms** | 同一段工作，饱和路 `std::cxx::saturate rewrite::extract cost=rules::nodes` → `std::nvm` |
| `time_saturation` | **95.0 ms** | **取相位桶（`--time-phases`）、Release 快照**：`name=pass detail=std::cxx::saturate depth=0 wall_ns=94998500` |

CSV 原文（`item,value,unit,status,load_pct,note`）：
```
time_greedy,0.00381190,s,ok,,pipeline std::opt
time_eqsat,0.00356620,s,ok,,pipeline std::cxx::saturate rewrite::extract cost=rules::nodes
time_saturation,0.0949985,s,ok,,profile phase, not a wall clock (取 profile 相位、非墙钟): name=pass detail=std::cxx::saturate depth=0 wall_ns=94998500 (from --time-phases of the saturating run)
```
- 驱动 `note` 的原话 **"profile phase, not a wall clock" 保留**；但**不是"profile 构建"的产物**：它是**程序内一次 saturate 通的相位桶 `wall_ns`（depth-0），不是进程墙钟**，在这台机的 Release 快照上就能取到。**页里不写"profile 构建"**（那是本工作站禁的构建）。
- **两列时间不作比值**：3.812 vs 3.566 ms 是两种前置处理之后的同一段工作，单次、无离散 ⇒ 不写"eqsat 快 7 %"。
- `load_pct` 空：镜像删掉了 WMI 量具（`return ''`），**由 gate 记录**。
- `--smoke` 那次的 6.2914 / 3.7438 / 102.835 ms **不作读数**（只证明相位桶取得到），不进任何表。

## 表 B（主）：计数两列 —— **比值**，分母 = 未优化路的 `nodes`
单位按 `reread-manifest.json:359`："costs relative to the unoptimized program"。**分母怎么取的**：`camel <program> std::stats std::nop`，取 `GRAPH_STATS` 的 `nodes`（表 C 第 4 列）。
| program | `cost_greedy` = greedy_nodes / 未优化 | `cost_eqsat` = saturate_nodes / 未优化 |
|---|---|---|
| spectral_norm | **1.995** | **未测（`rewrite::extract` 内部错：`graph 'main': sync chain forks at node 6 (kind 11)`）** |
| p1_matmul_chain | **0.978** | **0.978** |
| p2_mlp_forward | **1.100** | **1.100** |
| p3_elementwise_chain | **0.947** | **0.947** |
| svm | **0.975** | **未测（`rewrite::extract` 内部错：`graph 'svm_train': sync chain forks at node 5 (kind 11)`）** |

## 表 C（附）：原始节点数（供核对比值）
| program | `greedy_graphs` | `greedy_nodes` | `saturate_graphs` | `saturate_nodes` | 未优化 `nodes`（分母） | 两路是否逐项相同 |
|---|---|---|---|---|---|---|
| spectral_norm | 10 | **415** | — | **未测** | 208 | 否（差在十二项全部） |
| p1_matmul_chain | 2 | **45** | 2 | **45** | 46 | 是（十二项全同） |
| p2_mlp_forward | 3 | **55** | 3 | **55** | 50 | 是 |
| p3_elementwise_chain | 2 | **36** | 2 | **36** | 38 | 是 |
| svm | 5 | **115** | — | **未测** | 118 | 否 |

- "逐项相同"比的是 `GRAPH_STATS` 的**十二项**：`graphs / nodes / edges / opers / direct_calls / indirect_calls / closures / branches / loops / eaches / bytes / specializations`，**不只 nodes**。
- 比值由原始数除分母得到，取三位小数；**原始数以表 C 为准**，比值仅作呈现。

## 一句独立结论：饱和再提取回到的是**同一个程序**
**三个程序**（`p1_matmul_chain`、`p2_mlp_forward`、`p3_elementwise_chain`）在 `std::cxx::saturate` 之后经 `rewrite::extract` 取回的图与原程序**十二项计数逐项相同**（`graphs/nodes/edges/opers/direct_calls/indirect_calls/closures/branches/loops/eaches/bytes/specializations`）——**饱和再提取回到的是同一个程序**，不是近似。

依据：`w8-field-equality` 的两侧 CSV 行**逐字节相等**（该行的 `graph_identical_to_other_road` 列读到 **`yes`**，`differing_fields` 为空），不是"数值接近"或"只比了 nodes"。
边界：这句话**只管这三个程序**；`spectral_norm` 与 `svm` 的饱和路**没有跑完**（`rewrite::extract` 内部错，见下一节），它们那两格是"未测"，不参与这句话。

## 两条 saturate 的"未测"是缺陷，不是缺量具
| program | 原文（逐字） | 位置 |
|---|---|---|
| spectral_norm | `error[RuntimeDiag::PassInternalError]: Pass 'rewrite::extract cost=rules::nodes' failed with an internal error: Runtime graph 'main' breaks its edge invariants (2 violation(s)): graph 'main': sync chain forks at node 6 (kind 11): statements 8; 16; 24 follow it; and a block's statements are one chain (docs/design/effects/edges.cn.md 5.3)` | `rewrite::extract` |
| svm | 同上，`graph 'svm_train' … sync chain forks at node 5 (kind 11): statements 7; 10 follow it` | `rewrite::extract` |

**这两格不填 0、不填 —、不用 greedy 的数顶替**；它们与 `rewrite-eqsat.mjs` 无关（那个驱动只产三列时间）。

## 这一段怎么引
1. **可引**：表 A 三列（单次）；表 B 的比值与表 C 的原始数（五个程序，节点计数**不是时间**）；`GRAPH_STATS` 的字段名原样 `nodes`（整图节点数），比值即"该路节点数 ÷ 未优化路节点数"。
2. **不可引**：① 表 A 两列时间的**比值**；② 把表 B/C 与表 A 混成一张表（**不同读取器、不同程序集**）；③ 把 95 ms 当进程墙钟或"profile 构建读数"；④ 用任何别的列顶替那两格"未测"。
3. 驱动**不绑核、不设 `-t`** ⇒ 与绑核段（段 1/2/3/5）不同口径，跨段不可相除。

## 脚注
- `--tier all` **不选** `debug` 层（`test/tools/run-tests.mjs` L1165：`all` 是 everything but `debug`）⇒ 放在 `debug` 层的探针计划不会被普通/`all` 运行选中（本段未使用该层计划，此处仅记规则）。
- 本页**不入枝**（铁律 31），只作读数页。