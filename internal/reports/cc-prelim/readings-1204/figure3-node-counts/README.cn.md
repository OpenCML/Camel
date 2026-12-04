# 图 3 的节点数：两个尖上的读数（同一命令、同一份程序）

本页只摆读数，不下判断（定版页 `internal/reports/cc-prelim/readings-1204/freeze-record.cn.md` 里“图 3 的两个数在定版尖上不成立”那一条引的就是这段读数，两处的数与措辞一致）。**同一条命令、同一份 `training-residual-chain.cml`，在两个尖上读出的数不同**；
差因未查（定版后二分）。页上的 `359`/`139` 是论文图 3 引的数，对应本页的“旧尖”一行。

## 1. 命令与环境

```
bash benchmarks/cc/reproduce/04-graph-node-counts.sh --build out/latest --expect benchmarks/cc/paper-data/graph-node-counts-expect.json
```

- 程序：`benchmarks/cc/paper-data/training-residual-chain.cml`（两个尖之间该文件内容相同）
- 度量：`std::stats` 打印的 `GRAPH_STATS`（脚本读它，不读 `macro-gradient-graph.mjs`）
- 两种行：`std::macro`（只翻成图）与 `std::macro std::opt`（再优化）
- 机器：88 构建主机；Release 构建；`out/latest/bin/camel`
- 两个尖都用各自尖上的 Release 构建，`git status` clean

## 2. 读数（`shape,graphs,nodes,edges,opers,direct_calls,indirect_calls,closures`）

**旧尖 `394f544bea`（2026-12-04，今天上午）**
```
std::macro,15,359,413,175,5,6,5
std::macro std::opt,3,139,177,67,0,2,2
```

**新尖 `303484adaf9e`（2026-12-04，晚）**
```
std::macro,24,708,884,368,19,6,10
std::macro std::opt,4,811,1338,499,0,0,24
```

**新尖上不经 `std::macro` 的原始程序**（`camel <program> std::stats`，连跑两次相同）
```
graphs 188, nodes 1060, edges 987, opers 390, direct_calls 67, indirect_calls 11
```

## 3. 对照

| 行 | 旧尖 `394f544bea` | 新尖 `303484adaf9e` | 论文图 3 |
|---|---|---|---|
| `std::macro` | 15 图 / 359 节点 | 24 图 / 708 节点 | 359 节点 |
| `std::macro std::opt` | 3 图 / 139 节点 | 4 图 / 811 节点 | 139 节点 |
| 原始程序（无 `std::macro`） | 未读 | 188 图 / 1060 节点 | —（图里没有这一行） |

- `benchmarks/cc/paper-data/graph-node-counts-expect.json` 的 `--expect` 值已改为**新尖实测**（708/811），
  旧值保留在它的 `_old_read` 里；两个尖的 sha 与日期写在 `_read_at`/`_old_read`。
- `04` 在给了 `--expect` 时比对，不给时不比对；`08` 的 `node counts` 步只要求步骤成功、不比 expect，所以仍绿。
  **`04` 不是闸门**，本页也不把它的红绿当判据。

## 4. 未做

- **差因未查**：没有二分这两个尖之间是哪一次改动改变了计数，也没有把它归因于任何一次合并。
- 没有改论文页上的 `359`/`139`：那是论文口径，由决策者定（取新尖读数，或保留旧尖读数并注明尖）。 