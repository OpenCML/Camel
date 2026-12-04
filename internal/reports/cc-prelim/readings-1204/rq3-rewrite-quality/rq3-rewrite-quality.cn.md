# RQ3-O2/O4 改写质量：初步读数（`prelim-not-quiet`）

**这一页是 prelim 读数，不是静窗读数。** 负责人要求不等静窗、现在量：三格时间是在 38 秒里、机器上别的车道同时在跑的情况下取的，负载样本在下面如实列出。**表中没有读数的格一律留空**，每一格为什么空写在 `rq3-rewrite-quality.meta.json#cells`，不补猜。

## 一、装的是哪一份

| 项 | 值 |
|---|---|
| 安装标签 | **`_gf555af72e1`**（树上已有的两份安装，本轮没有构建） |
| 树 | `f555af72e1`（`Merge the docs branch: the retirement correction`），宿主 `/home/zjwei/camel-work/f0800` |
| Release | `out/install-Release-f555a`，footprint `257a01ced6cd_archive/bare_integration_20261128_7829_gf555af72e1`，`dirty=false`，camel `sha256 fce4ff099816…` |
| Profile | `out/install-Profile-f555a`，footprint `fcad783bbe20_archive/bare_integration_20261128_7829_gf555af72e1`，`dirty=false`，camel `sha256 e3986880c75b…` |
| 宿主 | `88zjwei`（Linux 构建宿主），`node v20.20.2` |

## 二、量出来的三格（`rewrite-eqsat.csv`）

驱动是 `benchmarks/cc/paper-data/rewrite-eqsat.mjs`，被测程序 `rewrite-timed.cml`；**每份安装各 11 次，第 1 次丢弃，格子里是后 10 次的中位**。

| 格 | 值 | 范围（10 次） | 仪器 |
|---|---|---|---|
| `time_greedy` | **0.00381845 s** | 0.003721–0.008197 | 程序内 `time::timed` 的 `REWRITE-WORK` 段，`std::opt` 那条管线 |
| `time_eqsat` | **0.00402474 s** | 0.003647–0.011302 | 同一段，`std::cxx::saturate rewrite::extract cost=rules::nodes` 那条管线 |
| `time_saturation` | **0.153 s** | 0.135267–0.201402 | profile 构建 `--time-phases` 里 `name=pass detail=std::cxx::saturate depth=0` 的 `wall_ns`（不是墙钟） |

命令原文（两条、各 11 次）：

```
cd /home/zjwei/camel-work/f0800 && node benchmarks/cc/paper-data/rewrite-eqsat.mjs \
  --camel /home/zjwei/camel-work/f0800/out/install-Release-f555a/bin/camel  --out /tmp/rq3-runs/rel-$i.csv
cd /home/zjwei/camel-work/f0800 && node benchmarks/cc/paper-data/rewrite-eqsat.mjs \
  --camel /home/zjwei/camel-work/f0800/out/install-Profile-f555a/bin/camel --out /tmp/rq3-runs/prof-$i.csv
```

窗口 `2026-12-04T09:18:48+08:00 … 09:19:26+08:00`（38 s，22 次调用）；`load1` 从 **40.84** 涨到 **70.70**（样本 43.41 / 46.74 / 50.13 / 53.16 / 63.80 / 70.70，每次运行后各读一次）。**涨的不是这 22 次调用本身**（它们只用了 38 s 墙），是别的车道同时落地。

三格的空邻格：`cost_greedy` / `cost_eqsat`（树的驱动只测 `rewrite-timed.cml`，没有 D1/D2/D3 的成本读数；唯一有两条路节点数的是 `w8-saturation-readings-2026-11-30.csv`，另一棵树、另一组程序、两条路里两条被拒）与 `saturation_s`（页说 `time_saturation` 就是论文的 `saturation_s`，但列规格里两列并存且 mock 里数值不同——契约得先说清论文打印哪一列）。

## 三、能先算的两列（`rq3-rewrite-quality-raw.csv`）

### 3.1 `time_ratio`：**整条管线**的 Lang/C++ 遍阶段时间，不是逐 stage

公式：`time_ratio = passes_ms(lang) / passes_ms(cpp)`，两侧各取 `phases.csv` 里该程序 11 次运行的**中位**（该文件自己的 `--time-phases` 读数，树 `da7c07491f8a`，它的元数据写 `load_1m=55.55`）。

| 程序 | `passes_ms` Lang（原值） | `passes_ms` C++（原值） | `time_ratio` |
|---|---|---|---|
| `p1_fib.cml` | 151.756 | 74.579 | **2.035** |
| `p2_expr.cml` | 150.055 | 62.009 | **2.420** |
| `p3_call.cml` | 149.946 | 64.511 | **2.324** |

⇒ **2.0–2.4×**。**为什么不能逐 stage**：`phases.csv` 的 Lang 侧 `passes_detail` 是逐遍的（`opt::inline / opt::fold / opt::cse / opt::algebra / opt::dce`，各有 ms），C++ 侧只有**一条合起来的 `std::opt` 行**（`std::defunctionalize; std::opt; std::nop`）——**没有成对的 stage 两侧原值**，逐 stage 的 `time_ratio` 在这份文件里做不出来。要逐 stage 就得先有 C++ 侧的逐遍拆时，这是仪器缺口，不是窗口缺口。

### 3.2 `run_ratio`：程序级，Lang 优化后 / C++ 优化后的运行时间

公式：`run_ratio = exec_ms(lang-opt) / exec_ms(cpp-opt)`，同树 `runtime.csv`，各 11 次中位（`pass std::fvm`）。

| 程序 | Lang 优化后 | C++ 优化后 | `run_ratio` |
|---|---|---|---|
| `p2h.cml` | 69.34 ms | 67.635 ms | **1.025** |
| `p3h.cml` | 52.48 ms | 53.695 ms | **0.977** |

⇒ 两侧在 **±2.5%** 内相同——这是 `rewrite-native` 想说的那件事，但它同样是**程序级、不是 stage 级**，且不在 `_gf555af72e1` 这份安装上（在 `da7c07491f8a` 的读数里）。

## 四、还缺什么（都写进 meta 的 `what_is_missing_and_who_owns_it`）

1. **C++ 侧逐遍的拆时**：没有它 `time_ratio` 永远只能到管线级。
2. **契约对 `same_graph_pct` 单位的选择**（按函数 14/14 还是按文档）；以及"一个 stage 是哪个文件组"——`paper-data.mjs` 自己就把 `lines_lang/lines_cxx/same_graph_pct/time_ratio/run_ratio` 这五列对这张表声明为 unreadable，本轮没有推翻它。
3. **`rewrite-eqsat` 的 D1/D2/D3 程序**：树的驱动只带 `rewrite-timed.cml`。
4. **`saturation_s` 与 `time_saturation` 的分工**。

## 五、引用时要带的三句话

1. 三格时间是 **prelim-not-quiet**：38 s 的窗口里 `load1` 从 40.84 涨到 70.70，绝对值带这个前提；同一窗口内的比较（greedy vs eqsat）受负载的偏置是同向的。
2. `time_ratio` / `run_ratio` 是**管线级 / 程序级**，不是论文表的 **stage 级**；两者都来自 **`da7c07491f8a`** 树的已有读数，不是 `_gf555af72e1` 这份安装。
3. 表里空着的格是**没有读数**，不是 0、不是"待静窗"——每一格的缺席理由在 meta 的 `cells` 里。