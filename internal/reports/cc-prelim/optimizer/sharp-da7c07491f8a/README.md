# 尖读数：树 `da7c07491f8a30da8849c8f2122fb70388202faa`

**论文主张原句（第一行）**：改写本身不在前两列里。改写遍在 `main` 之前就跑完了，程序里的 `time::timed` 框不住它（`benchmarks/cc/paper-data/rewrite-eqsat.cn.md:16`）。
**被测程序**：`D:\Temp\cc-eval\optimizer\` 下的 `p1_fib.cml`、`p2_expr.cml`、`p3_call.cml`、`p2h.cml`、`p3h.cml`、`v1_direct.cml`、`v2_helper.cml`、`v3_loop.cml`、`v4_match.cml`、`n3_many.cml`、`n3_inprog/*`。

## 出处（provenance）
| 项 | 值 |
|---|---|
| 树 | `D:\Projects\Camel-wt\read-install`，`da7c07491f8a30da8849c8f2122fb70388202faa` |
| `git status --porcelain -uall` | **0 行 ⇒ clean=yes** |
| 安装 | `D:\Projects\Camel-wt\read-install\out\release-install`（独立于 `out/latest`，不被 profile 覆盖） |
| `camel.exe` | `sha256 49059bff082f781308e3a0880f054df23c31d91dcc56f031f7e891294ed31c5a`，1184768 B |
| 版本/配置 | `Camel v0.2.50 (Build 53093a501f78_promotion/129_141_gda7c07491f)`，`install_config=Release` |
| 负载 | `load_1m=55.55`；告警原文 `[load] WARNING: 1m load 49.91 > 8 -- readings taken now are not comparable to quiet-host readings` ⇒ **同负载可比、非安静宿主读数** |
| 纪律 | `prelim-not-quiet`；时间一律 1+10，报中位与范围；时间通道 `--time-phases`（`cpu_ns=0`，只有 `wall_ns`） |

## (4) L4 阶段拆时（`phases.csv`，ms，1+10 中位 [范围]）

| 程序 | 侧 | load+compile | 遍阶段 | commit | total |
|---|---|---|---|---|---|
| p1_fib | cpp | 14.62 [13.16–18.05] | **74.58** [62.83–106.77] | 0.13 | 91.62 |
| p1_fib | lang | 15.98 [13.76–19.65] | **151.76** [145.75–186.20] | 0.11 | 272.37 |
| p2_expr | cpp | 13.00 [12.27–14.54] | **62.01** [59.88–64.84] | 0.13 | 76.33 |
| p2_expr | lang | 15.51 [14.59–16.79] | **150.06** [148.39–167.30] | 0.15 | 263.86 |
| p3_call | cpp | 13.30 [12.74–14.86] | **64.51** [61.60–70.84] | 0.10 | 79.31 |
| p3_call | lang | 15.11 [13.99–17.39] | **149.95** [144.28–172.92] | 0.13 | 266.09 |

**遍阶段 Lang/C++ 比值：`2.035 / 2.420 / 2.324`（逐程序中位）⇒ 2.0–2.4×**（`load+compile` 两侧同量、`commit` 两侧都 ≈0.1 ms，差额在遍阶段）。

## (4) 规则/模块重装（`L4-rules-reload-raw.csv`，每次运行求和，ms，中位）

| 侧 | `library` 合计 | `gct` 合计 | 说明 |
|---|---|---|---|
| cpp (`std::opt`) | **0**（本构建里没有 `gct [rules]`/`library [rules]` 行） | **0** | 规则库编进二进制，跑时不装 |
| lang（五个 `opt::` 遍） | **~56**（`library [opt]` 每跑 5 次） | **~37**（`gct [opt]`） | 每遍重装一次 `opt` 模块；另 `resolve [opt]` 每跑 6 次 |

⇒ **Lang 侧多出的遍时间就是这里的模块装载**；C++ 侧在这份 Release 构建上不再有同类装载。

## (4) 饱和（`saturation.csv`）

三个程序都在**第 2 轮**到不动点（`k=1` 跑一次 `saturate`+`rewrite::extract` 后，`k=2` 的规范 SHA 与 `k=1` 相同）；两侧**每个程序的规范 SHA 完全相同**：

| 程序 | cpp k=1 | lang k=1 | 规范 SHA（两侧同） |
|---|---|---|---|
| p1_fib | 54.78 ms | 32.27 ms | `5644b5efac07…` |
| p2_expr | 59.29 ms | 40.92 ms | `8060ab36ab38…` |
| p3_call | 58.55 ms | 32.46 ms | `36dc0a8db1cf…` |

## (4) 优化后运行时间（`runtime.csv`，`pass [std::fvm]` 中位，ms，1+10）

| 程序 | 不优化 | Lang 优化 | C++ 优化 | Lang | C++ |
|---|---|---|---|---|---|
| p2h | 114.69 | 69.34 | 67.64 | −39.5% | −41.0% |
| p3h | 123.95 | 52.48 | 53.70 | −57.7% | −56.7% |

两侧在噪声内相同（差 ≤1.7 ms）。

## (5)② 四变体（`variants.csv`，中位，ms，1+10）

| 变体 | 不优化 | 优化（cpp） | 变化 |
|---|---|---|---|
| v1_direct | 51.49 | 38.65 | −24.9% |
| v2_helper | 60.56 | 38.24 | **−36.9%** |
| v3_loop | 211.57 | 196.21 | −7.3% |
| v4_match | 65.62 | 52.90 | −19.4% |

## N3（两张表分开）

**新表 `n3-cli-vs-inprogram-isomorphism.csv`（同一个 Lang 遍：命令行走 vs 程序里用，14 个函数，`compare_form = jgir_canonical + gir-dot isomorphism`）**

| 遍 | 同构/总数 |
|---|---|
| `opt::fold` | **14/14** |
| `opt::cse` | **14/14** |
| `opt::dce` | **14/14** |

`method`：命令行侧 `camel n3_many.cml opt::<pass> std::gir std::nop`（取每函数的簇）；程序里侧 `let g = <fn>-><pass>->gir !! <fn>; println(g(3))`，**必须用会执行的后端 `std::fvm` 收尾** —— `std::nop` 不执行程序，程序里的打印遍不会跑（本轮踩到的坑）。两侧都另出 `std::jgir canonical=true`；同构判定用 `test/tools/gir-dot.mjs#compareGirDotIsomorphic`（**按 jgir canonical 判同构**的口径，裁决 `D-1202-687`）。

**两条观察（写在此处，不作不同构）**
1. **DOT 簇布局不同**：程序里那侧打出来是**扁平 `digraph`、没有 `subgraph cluster_` 块**，命令行侧一图一簇。同一张图（结构指纹 `634c4825f8e0`、6 节点 6 边、`ok:true`，见 `n3-cse-f04-recheck.json`）⇒ **是两条打印路径的差别，不是图的差别**。
2. **规范 SHA 跨两路不可比**：同一张图（`cse/f04`）程序里那侧规范 SHA 为 `83a6716c…`，命令行侧同一功能程序的文档里两个 4 节点图分别是 `54247dbebf…`/`324dac8fb9…`，而 DOT 图 `ok:true` ⇒ **单凭 `jgir canonical` 的 sha 相等判同构会产生假阴性**；所以 verdict 用仓库的比较工具，sha 仍按实测列出。另：`std::jgir canonical=true` **不带图名**，多图文档里无法按名字把某个 sha 归到某个函数（程序里那侧只打一张图，可归属）。
3. **冻后待办（不进本批修）**：两条打印路径对同一张图给出不同的 DOT 布局（扁平 vs 带簇）—— 记一条"冻后待办"。

**旧表 `n3-cxx-vs-lang-isomorphism.csv`（C++ 遍 vs Lang 遍，另有用处，保留）**：`fold 14/14`、`cse 14/14`、`dce 14/14`。
## 出不了的项（口径照旧）
- `time::timed` 包不了"遍"（遍不是可调用函数）⇒ 用 `--time-phases`；其 `cpu_ns=0`，只有墙钟。
- 程序里调用遍取"值"的语法不成立（`let h = g->inline!!` 后接语句被 parser 拒），本轮改走"程序里把遍链到打印遍"的路，已通。
- 本批为**非安静宿主**读数；与安静宿主读数不可混用。