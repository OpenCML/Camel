# `D-1202-659` (4)(5) — 优化器读数（工作站，prelim-not-quiet）

## 出处

| 项 | 值 |
|---|---|
| 二进制 | `D:\Projects\Camel\out\promotion\123\bin\camel.exe` |
| binary `sha256` | `42a03c24b333675c626dbae8a5876dd1a9d9727031361e32a8337e92caa964d5` |
| install | `promotion/123`，`Camel v0.2.50`，rev `8277a0359f39683c971ecdbadad2334e4f6634d3`，Release，built `2026-12-02T12:51:59Z` |
| 宿主 | 工作站 `KOGLER-WORKSTAT`（28 逻辑核），**不是**构建宿 |
| 负载 | 起 `65`、止 `62`（`Win32_Processor.LoadPercentage` 均值）；运行时间段的复测在 `18` |
| 纪律 | `1+10`（1 次预热 + 10 次取样）、中位与范围、`prelim-not-quiet`；每行都是实测，不作废 |
| 时间通道 | `--time-phases=<file>`（`wall_ns`；本平台 `cpu_ns` 为 `0`，没有该记账） |

> 为什么用 `out/promotion/123` 而不是 `out/latest`：`out/latest` 缺 `lib/std`（`Test-Path out/latest/lib/std` = False），跑不起来。`promotion/123` 是完整的上一版安装。

## (5)① 两处调用者的内联增量、指纹、同构

程序 `p3_call.cml`：`f` 被 `g` 调用两次（`f(x) + f(x+1)`）、被 `h` 调用一次（`f(x*2) - 3`），`main` 循环调用 `g` 和 `h`。

| 计数（`std::stats` 的 `GRAPH_STATS`） | 内联前 | 内联后 | 增量 |
|---|---|---|---|
| nodes | 40 | 60 | **+20** |
| edges | 40 | 67 | **+27** |
| opers | 12 | 28 | +16 |
| direct_calls | 5 | 0 | **−5** |
| bytes | 1544 | 2428 | +884 |

按函数簇（GIR DOT 的 `subgraph cluster`，内联会把被调者的图嵌进调用者）：

| graph | nodes 前→后 | 增量 | edges 前→后 | 增量 |
|---|---|---|---|---|
| `g`（两处调用） | 8 → 12 | **+4** | 8 → 14 | **+6** |
| `h`（一处调用） | 8 → 10 | **+2** | 7 → 10 | **+3** |
| `main`（g/h 又被内联进来） | 26 → 40 | +14 | 29 → 47 | +18 |
| `f`（本体） | 6 → 6 | 0 | 6 → 6 | 0 |

- **指纹**（`std::jgir canonical=true` 的 JSON 做 sha256）：前 `12ab74b890b3e78189ed98e7c823d378f1b56ae74bef117f2b97e9acd01a407b`、后 `b0d9a33696d3f897767d4a2ed0b00fb367cd5481233f8c8e3f45b23cc7bdbdfa`，**不等**。
- **同构**（`test/tools/gir-dot.mjs#compareGirDotIsomorphic`）：前 vs 后 **`ok:false`，"node count mismatch: actual=48, expected=68"`** —— 内联本来就该改变形状，所以"内联前后同构"这个问题的答案是**否**。
- **两处复制体本身**：每次复制都带回 `f` 本体的 6 节点 / 6 边（`f` 自己那张图内联后不变），即**两处是同一形状的复制**；`g` 里两次调用、`h` 里一次调用，增量正是 4/6 与 2/3 的倍数关系。

文件：`n3_isomorphism.json`、`n3_per_graph_delta.json`、`n3_before.dot`、`n3_after_inline.dot`、`n3_before.jgir.json`、`n3_after_inline.jgir.json`。

## (5)② 四种写法，优化前后（执行时间 = `pass [std::fvm]` 的墙钟，ms）

| 变体 | 写法 | 优化前（中位，范围） | `std::opt` 后（中位，范围） | 变化 |
|---|---|---|---|---|
| `v1_direct.cml` | 直接表达式 | 51.35 [47.8..66.8] | **41.65** [38.9..62.6] | −19% |
| `v2_helper.cml` | 经辅助函数调用 | 65.78 [60.0..71.5] | **42.85** [39.3..58.9] | −35% |
| `v3_loop.cml` | 包在 `loop` 里 | 243.15 [225.3..279.6] | **216.32** [207.7..239.2] | −11% |
| `v4_match.cml` | `match` 分支 | 64.61 [62.5..71.9] | **53.81** [51.7..62.9] | −17% |

四种写法都会被 `std::opt` 改善；辅助函数写法收益最大（内联）。

## (4) L4：Lang 侧与 C++ 侧的拆时

**Lang 侧** = `opt::inline opt::fold opt::cse opt::algebra opt::dce`（`src/stdlib/opt.cml`，Camel 写）；
**C++ 侧** = `std::opt`（源码注明默认管线就是 C++ 管线）。装载/编译、遍、提交、总（ms，1+10 中位与范围）：

| 程序 | 侧 | 装载/编译 | 遍 | 提交 | 总 |
|---|---|---|---|---|---|
| `p1_fib.cml` | cpp | 13.22 [12.2..15.4] | 61.16 [58.3..70.1] | 0.05 | 75.88 |
| `p1_fib.cml` | lang | 16.52 [14.3..18.1] | **164.22** [151.6..391.4] | 0.05 | 289.29 |
| `p2_expr.cml` | cpp | 14.07 [12.5..19.6] | 70.74 [58.7..96.4] | 0.08 | 86.04 |
| `p2_expr.cml` | lang | 18.57 [15.9..24.1] | **176.70** [146.2..355.3] | 0.14 | 337.01 |
| `p3_call.cml` | cpp | 13.94 [13.3..17.0] | 73.81 [63.7..86.2] | 0.06 | 90.18 |
| `p3_call.cml` | lang | 16.43 [15.0..17.6] | **154.71** [149.4..166.3] | 0.06 | 276.02 |

- **遍的阶段**：Lang 侧 **2.1–2.4×** C++ 侧（154–177 vs 61–74 ms）。差额几乎全在 Lang 侧每遍都要重新装规则库：`--time-phases` 的子树里 `gct [rules]` ≈ 29.5 ms、`library [rules]` 9–11 ms ×2、`parse/gct [graph|math|tensor|rewrite]` 各 0.3–7 ms。
- **装载/编译**：两侧相同量级（13–19 ms），Lang 略高 2–5 ms。
- **提交**：`teardown` 两侧都 ≈0.05–0.14 ms —— 这一版里"提交"只是一次收尾，不是大头。

### 饱和（到 canonical 图不再变化）

工作站上 `opt::saturate` 之后**必须**跟一次 `rewrite::extract cost=rules::nodes`，否则下一遍被拒：
`error[RuntimeDiag::PassNeedsExtraction] Pass 'opt::saturate' cannot take the program: some values of it have several writings.`

每轮 = 饱和遍 + 提取，反复到 `std::jgir canonical=true` 的 sha256 不变：

| 程序 | 侧 | 饱和于 | 第 1 轮 pass 时间 | 第 1、2 轮 sha256 |
|---|---|---|---|---|
| `p1_fib.cml` | cpp | **1 轮**（k=2 与前同） | 58.8 ms | `dca4770b…`（两轮相同） |
| `p1_fib.cml` | lang | **1 轮** | 33.6 ms | `dca4770b…`（两轮相同） |
| `p2_expr.cml` | cpp | **1 轮** | 59.8 ms | `fa9e96ee…` |
| `p2_expr.cml` | lang | **1 轮** | 39.3 ms | `fa9e96ee…` |
| `p3_call.cml` | cpp | **1 轮** | 59.9 ms | `0c7fefbe…` |
| `p3_call.cml` | lang | **1 轮** | 32.2 ms | `0c7fefbe…` |

⇒ **三个程序都在一轮饱和+提取内到达不动点**；同一程序的**两侧给出同一个 canonical 指纹**（Lang 与 C++ 饱和到同一张图），这是"两条路等价"的直接证据。Lang 侧每轮更快（32–39 vs 57–68 ms）。

### 两条路优化后的程序运行时间（同程序、同后端 `std::fvm`）

| 程序 | 不优化 | Lang 侧优化后 | C++ 侧优化后 |
|---|---|---|---|
| `p2h.cml` | 112.88 [107.6..117.8] | 66.61 [63.4..80.8] | **67.09** [65.2..84.1] |
| `p3h.cml` | 119.21 [114.0..142.8] | 52.05 [49.9..54.4] | **51.38** [47.9..62.3] |

⇒ 两侧优化后的运行时间**在噪声内相同**（差 −0.5 / +0.7 ms），相对不优化快 **40–57%**。

## 出不了的项

1. **`time::timed` 没有用于 (4) 的三个阶段**：它度量的是"一次函数调用"，而遍不是程序能调用的函数；改用 CLI 的 `--time-phases`（同一棵树里 `docs/cli.md` 记的是每阶段的 wall + cpu）。若必须用 `time::timed` 包段，需要程序里能对遍取函数值，当前语言做不到。
2. **`--time-phases` 的 `cpu_ns` 全为 `0`**（本平台没有该记账），所以拆时只有墙钟；负载 62–65 的背景下，墙钟会带上别人的时间。
3. **`p2_expr.cml` 在"重复 `std::cxx::saturate`（不提取）"下 6 遍内不收敛**；加上 `rewrite::extract` 后 1 轮即不动点。上表用的是交替版本。
4. **GIR DOT 的簇计数是文本级解析**（`subgraph cluster` + `label=`），不是编译器自己报的每图计数；总量与 `GRAPH_STATS` 对得上（20/27），分图数字按簇归属。

## 文件

`phases.csv`、`saturation.csv`、`runtime.csv`、`variants.csv`、`meta.json`、`n3_isomorphism.json`、`n3_per_graph_delta.json`、
`n3_before.dot`、`n3_after_inline.dot`、`n3_before.jgir.json`、`n3_after_inline.jgir.json`、
程序 `p1_fib.cml` `p2_expr.cml` `p3_call.cml` `p2h.cml` `p3h.cml` `v1_direct.cml` `v2_helper.cml` `v3_loop.cml` `v4_match.cml`、
脚本 `run.ps1`（阶段+首轮饱和+进程级运行时间）、`run2.ps1`（执行时间=调度遍墙钟）、`sat2.ps1`（交替饱和到不动点）、`pergraph.ps1`、`n3.ps1`、`aggregate.ps1`、`isomorphic.mjs`。