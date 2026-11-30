# W10 throughput · the counting side only (build host)

`tip 248bcdc728`（读数在这里取；交付枝基 `origin/integration 3220b4c92c`）· 构建机 · 2026-11-30 · **初步版，只有计数，没有时间**。

口径（照 `docsgen/w10-throughput` 的骨架，不换）：12 格 = `rule_set × size_band`，`rule_set = opt::fold / opt::cse / std::cxx::inline`，`size_band = lt100 / 100_1k / 1k_10k / gt10k`。数据在 `w10-counts.csv`。

## 怎么取的

1. 候选池 `test/cases/modules/**/*.cml` + `benchmarks/rq1/**/*.cml`，按**文件大小**排序，每档取最大 4 个作候选（大小只是节点数的廉价代理）；
2. 每个候选跑一次 `camel <case> std::stats std::nop`，读 `GRAPH_STATS.nodes` 落档，每档取**最接近该档上界**的那个；
3. 对选中的程序与三个遍各跑一次 `camel <case> std::stats <pass> std::stats std::nop`，读两行 `GRAPH_STATS`，`nodes_before−nodes_after` 作为**代理**（页里已写明这是下限，不是匹配次数）。

## 落档与读数

| 档 | 选中的程序 | 进入时 nodes |
|---|---|---|
| lt100 | `test/cases/modules/stdlib/fault_string_index.cml` | 11 |
| 100_1k | `benchmarks/rq1/matrix/a4_permute.cml` | 94 |
| 1k_10k | `test/cases/modules/onnx/ort_core_slice.cml` | 470 |
| gt10k | **无现成用例**：候选池（每档按文件大小前 4）里最大 nodes = 1716，未达 10 000；下表 gt10k 那三行是按池内最大 nodes 的候选（`test/cases/modules/optim/agreement.cml`）记的，**不是 gt10k 的格** | 1716 |

| 档 | 遍 | nodes 前 | nodes 后 | Δ |
|---|---|---|---|---|
| lt100 | `opt::fold` | 11 | 11 | 0 |
| lt100 | `opt::cse` | 11 | 11 | 0 |
| lt100 | `std::cxx::inline` | 11 | 11 | 0 |
| 100_1k | `opt::fold` | 94 | 95 | −1 |
| 100_1k | `opt::cse` | 94 | 89 | +5 |
| 100_1k | `std::cxx::inline` | 94 | 173 | −79 |
| 1k_10k | `opt::fold` | 470 | 470 | 0 |
| 1k_10k | `opt::cse` | 470 | 453 | +17 |
| 1k_10k | `std::cxx::inline` | 470 | 664 | −194 |
| (gt10k 缺) | `opt::fold` | 1716 | 1718 | −2 |
| (gt10k 缺) | `opt::cse` | 1716 | 1511 | +205 |
| (gt10k 缺) | `std::cxx::inline` | 1716 | 7848 | −6132 |

## 留空的列，以及为什么

- **`matches` / `rewrites`**：**无现成出口**。运行器与 `std::stats` 都不报这两个数；不新加计数器（作数的是"遍到底改了多少"，不是"匹配了多少"），所以留空。
- **`elapsed_ms` / 两个每秒列**：**留空**。构建机不量时间（`D-1130-200`）。
- **`opers_before` / `opers_after`**：**留空**。`std::stats` 打出的 `GRAPH_STATS` 里**没有 `operators` 键**（读数里读出来是 `None`），所以这一对不是"没量"，是"没有这个出口"。

**一句**：**这张表只有计数：3 个真格 + gt10k 的缺项，Δnodes 是代理不是匹配次数；时间与 `matches/rewrites` 留空，`opers` 留空是因为出口里没有这个键。**
