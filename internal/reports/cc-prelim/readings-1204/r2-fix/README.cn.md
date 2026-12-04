# 版本回收：表按 id 值撑大、回收触发只看图空间——两处都改了

树 `a2d099a95a`（父 `d6f1d35812`），构建机 `tangshan88`，profile 构建（`camel-remote`，`BUILD_EXIT=0`）。
探针：`/tmp/v1_20k.cml`、`/tmp/v1_100k.cml`（`benchmarks/cc/probes/v1_version_live.cml` 只改 `rounds`），
`/tmp/v1a.cml`（同一探针的短版）、`/tmp/v1b.cml`（同探针去掉 `with_grad`）。
命令：`camel [--gc graph_mb=N] <probe> opt::cse std::profile gc_stats=1 report=false hints=false std::fvm`。

## 一、落点

上一页（`r2-diagnosis`）说"回收了、图空间之外收不回来"。分类计数把这句话拆准了：

- **plan、字节码、三处按图键的缓存都在释放**：事实库 `std.execPlan` 在 5k/10k/20k 轮是 30/31/33 条，
  `CodeLease` 是 20000 建 / 19655 放（活 345），`FreedGraphWatch` 的三个持有者都由 `freeGraph` 通知。
- **一直在涨的是 `Program::byId_`**：它是"按 GraphId 的**值**做下标"的稠密 `vector`，
  `Program::bind` 里 `if (index >= byId_.size()) byId_.resize(index + 1, nullptr);`。
  id 由 `Context::graphIds` 按需发、只增不复用，而 `GraphDraftGroup::encode()` 每轮把编码好的图
  `bindOwn` 进该轮的 satellite Program，于是**每一轮那个 Program 的表就按"轮次"这么大**。
  20k 轮时每张表 ≈16k 槽 ≈128 KB，存活期内的 Program ~400–600 个 ⇒ 实测常驻 76 MB（峰值 87 MB，
  `_M_fill_append` ← `Program::bindOwn` ← `GraphDraftGroup::encode()`）。
- **默认预算下更糟，原因另一条**：触发线只读图空间（涨 64 MB 才收）。20k 轮图峰 37.6 MB 永不到线 ⇒
  **2 万轮只回收 1 次**，存活版本 20045 个，每个 ~98 KB 堆（其中大头正是那张表）。

## 二、改了什么

### 2.1 表：按 id 值的稠密 `vector` → 按 id 有序的 `map`

`byId_`/`own_` 只在"程序持有它的那些 id 上"有行。逐处对齐（语义不变，改的是表示）：

| 处 | 原来 | 现在 |
|---|---|---|
| `graph(id)` | `index < size ? byId_[index] : nullptr` | `map::find`，找不到与 `nullptr` 同义 |
| `owns(id)`（satellite） | `own_[index] != 0` | `own_.find` 非空且非 0 |
| `heldGraph` | 比较单元格 | 查行再比较指针身份 |
| `graphs()` / `implBodies()` | 跳过 `nullptr`，**id 升序** | 遍历 `map`，**仍是 id 升序** |
| `adoptMissing` | 按 index 扫 `other` | 按 id 升序遍历 `other`（同一顺序） |
| `noteAll` / `abandonConstruction` | 按 index 扫 | 按 id 升序遍历 |
| `bind(id, g)` | 写单元格（`g == nullptr` 时留空行） | `g` 非空则写行，空则删行 |
| `bind(id, nullptr)` 在未绑过的 id 上 | 表长到 `id+1` | 表不增长，但 `tableCapacity_` 同样长到 `id+1` |
| `tableSize()` | `byId_.size()` | `tableCapacity_`（**仍是"最大已绑 id + 1"**，`draft_session.cpp` 的 `visited` 仍按它分配） |

`byId_` 的行序是 id 升序，与原来"稠密表跳过空单元格"的顺序逐位相同；`made_` 的键、`count_`、
`version_` 的增减条件都没动。

### 2.2 触发口径：图空间 + 活程序表的字节

`GCGraphManager::noteGrowth/collectIfGrown/noteSwept` 原来只读 `mm::graphSpace().usage().usedBytes`，
现在读 `versionPressureBytes()`：

```
graphSpace().usage().usedBytes + Σ(programs_ 的 Program::tableBytes())
```

`Program::tableBytes() = byId_.size() * kTableRowBytes`（id + 指针 + 有序表一个节点的开销）。
`--gc graph_mb` 的**语义与默认值都没动**：floor 仍是 64 MB，仍按"比上次回收后多这么多"触发。

## 三、读数

### 3.1 20k 轮：修前 → 修后

| 档 | 修前 RSS | 修后 RSS | 修前 图峰 | 修后 图峰 | 回收次数 前→后 | 存活版本 前→后 |
|---|---|---|---|---|---|---|
| 默认 | 2092 MB（同探针） | **245 MB** | 36.7 MB | 39.8 MB | 1 → 1 | 20045 → 20045 |
| `graph_mb=8` | 751 MB | **105 MB** | 8.07 MB | 6.59 MB | 5 → 7 | 4416→2602 / 3334→346 |
| `graph_mb=1` | 171 MB | **83 MB** | 1.07 MB | 0.887 MB | 37 → 49 | 593→390 / 458→298 |
| 对照（去 `with_grad`，默认） | 68.7 MB | **68.9 MB** | 68 KB | 68 KB | 1 → 1 | 45 → 45 |

同探针、同档（`v1a`，`graph_mb=1`）的诊断构建读数：修前 RSS 180 620 KB、`heap_in_use` 106 831 KB、
存活 390；修后 RSS 84 956 KB、`heap_in_use` 38 136 KB、存活 298。

### 3.1b 逐项并排（同一个诊断插桩，同一探针 `v1a`，2×10^4 轮）

```
                            修前                          修后
默认档
  heap_in_use_kb            1 963 787                     64 663        (30× 小)
  maxRSS_kb                 2 143 608                     250 464       (8.6× 小)
  存活版本                  20045                         20045
  回收次数                  1                              1
  graphs noted/released     260045 / 0                    260045 / 0
  graphs freed              20000                         20000
  CodeLease 活             345                           253
  事实库 rows               531                           92（alive 46，std.execPlan 46）
graph_mb=1
  heap_in_use_kb            106 831                       38 136        (2.8× 小)
  maxRSS_kb                 180 620                       84 956        (2.1× 小)
  存活版本                  390                           298
  回收次数                  37                            49（表也计入压力，触发更早）
  CodeLease 活             345                           253
  事实库 rows               531                           388（alive 46，std.execPlan 35）
```

`noted=260045 / released=0 / freed=20000` 修前修后完全相同：**释放路径一条没增没减**，
变的是"每个存活版本带多少东西"。

### 3.2 默认设置 10^5 轮（修后）

```
RSS 340 744 KB   graph_peak_kb=52 255   graph_collections=4
graph_versions_live_max=26 344  graph_versions_live_final=21 180
graph_allocs=400 094   graph_sweep_ms=54 948
```

默认预算在 10^5 轮下**有界**：图空间到 64 MB 的 floor 就收（4 次），峰值 333 MB；
每版本不再带一张按 id 值撑大的表。

## 四、没动的东西

- `GraphDraftGroup::encode()` 那条路一行没改（稀疏化后已达标）。
- `graph_mb` 的语义与默认值、`--spaces graph_mb` 的语义都没改。
- plan、字节码、缓存本来就在释放（见第一节），没有第二条释放路径。
- `src/kernel/runtime/draft.cpp`、`transforms/transpose*`、`transforms/split.cpp`、`src/stdlib/vjp.cml`
  （已另派）都没碰。

## 五、上一页的两处更正

1. `graph_mb=1` 的 171 MB 里 **~112 MB 是三个空间的预留段**（图 64 + perm 32 + meta 16；用掉的只有
   1.09 MB / 861 KB / 57 KB），账外堆是 ~60 MB —— 不是"171 MB 全是账外滞留"。
2. "回收了、图空间之外收不回来" → **"回收链正常；默认预算下回收不触发；回收后剩下的残余是
   `Program::byId_` 这类按 id 值撑大的表"**。