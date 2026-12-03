# R1 `tiered` 提交成本：在冻结候选 F 的干净 Release 装上重取——10⁵ 只比 10² 贵 16 %，10⁶ 是 10⁵ 的 2.47×

**2026-12-04 07:34–07:47。** 这一页记 R1（一次 `graph::commit` 的成本随程序规模怎么变）的**可引那一列**：`--commit-check tiered`（默认档）在 nvm 上的提交成本，10² … 10⁶ 五个规模，每格 10 次重复。口径按 `D-1204-93(3)`/`D-1204-100`：**在工作站、读数轮内量，同机同轮可比即可，不求净窗、也不称净窗**。

**本页替换 `_g0fdf7459b9_dirty` 那一版**（D-1204-104）：旧版出自一个 `dirty=true`（30 条路径）的构建，数不能从某个提交重造。本页的装是**冻结候选 F 的干净 Release 装**（`_gf555af72e1`，`dirty=false`），由工作站上 `git status --porcelain -uall` = 0 的检出增量构建而来。

**协议与旧页逐项相同**：5 个规模 × 10 rep、`nvm` 一遍 + `fvm` 一遍、`tiered` 只取它原有的那个数法、**未绑核、未提优先级**。绑核是下一版的事，本页不做——这次要换的只有"出处"，量法没动，否则读者说不清差在哪。

仪器是 `benchmarks/cc/paper-data/e8-commit-cost.mjs`：**成本 = 带提交的中位数 − 不带提交的中位数**（首个重复丢弃），所以它扣掉的是"同一个程序跑一遍"的那部分，剩下的是一次提交本身。

## 表

| 规模 | `tiered` nvm 提交成本 | 同机 `fvm` 对照 | fvm/nvm | 该格墙钟 |
|---|---|---|---|---|
| 10² | 309 300 ns | 320 700 ns | 1.04 | 0.05 s |
| 10³ | 316 300 ns | 306 100 ns | 0.97 | 0.07 s |
| 10⁴ | 312 900 ns | 309 800 ns | 0.99 | 0.31 s |
| 10⁵ | 358 700 ns | 364 200 ns | 1.02 | 3.72 s |
| 10⁶ | 884 700 ns | 878 700 ns | 0.99 | 183.66 s |

`fvm` 是**同一台机器、同一程序、同一规模**在同一个窗口里另跑的一遍（`--pass std::fvm`），给的是"同机对照"这一列，不是两个后端谁快谁的结论。**这版装上两后端相差不到 4 %。**

### 旧页的 `fvm` 列（2.1–2.9×）不可复现——已查，不是后端差

旧页那一列是 `745 600 / 730 000 / 664 400 / 781 600 / 2 677 100` ns（对 `tiered` 2.36 / 2.30 / 2.08 / 2.09 / 2.85×）。**在同一枚脏装 `_g0fdf7459b9_dirty` 上重跑**（诊断，非读数；10²、10³ 两格各 5 rep，nvm 与 fvm 相邻跑）：

| 装 | 后端 | 10² tiered | 10³ tiered |
|---|---|---|---|
| 脏装 `_g0fdf7459b9_dirty`（`RelWithDebInfo`） | `std::nvm` | 320 500 ns | 324 650 ns |
| 脏装 `_g0fdf7459b9_dirty`（`RelWithDebInfo`） | `std::fvm` | 325 900 ns | 315 000 ns |
| 干净装 `_gf555af72e1`（`Release`） | `std::fvm` | 310 250 ns | 312 650 ns |

⇒ **同一枚装上、同一窗口里，两个后端差 <2 %**；旧页的 2.1–2.9× 只出现在 05:37–05:47 那一遍里（那一遍的负载序列是 100 % 起、其后 12–35 %，队列 0–36），**不是后端差，是那一遍的窗口**。所以：`fvm` 这列只能用本页的数；旧页那一列**不可引**，任何"`fvm` 的提交成本是 `nvm` 的 2–3 倍"的说法都不成立。

## 形状（这一页唯一要写的结论）

- **10⁵ 只比 10² 贵 1.16×**——程序大 1000 倍，提交只贵 16 %。
- **10⁶ 是 10⁵ 的 2.47×**——程序大 10 倍，提交贵 2.5 倍。

⇒ **提交的代价随"被改的那张图"的大小走，不随程序的大小走。** 因为 `tiered` 只重编码被改的那张图，而在这个仪器里被改的图每一步都是 100 步，程序本身从 10² 长到 10⁶。

## 可重复性

- **同一条命令在构建宿主上跑过两次**（树 `f950c4dcda` 与 `a4fb3f4953`）：`378 056 / 385 990 / 401 019 / 428 352 / 930 676` 对 `362 995 / 375 619 / 376 561 / 419 313 / 878 631`，**两次差 1.6 %–5.9 %**。
- **脏装与这份干净装**：旧 `_g0fdf7459b9_dirty` 是 `316 200 / 316 900 / 319 200 / 373 100 / 937 700`，本页 `309 300 / 316 300 / 312 900 / 358 700 / 884 700`，**比 0.978 / 0.998 / 0.980 / 0.961 / 0.943**——前四格低 0–4 %、10⁶ 低 6 %，**形状一模一样**。这是构建的差别（`RelWithDebInfo` + 30 条 dirty path 对 `Release` 干净树），**不是量法的差别**。
- 工作站这一列仍比宿主低约 15 %（309 300 对 362 995）——安装与配置不同，**两处数不混用**，本页只作工作站这一列。

## 这一版安装的身份

`Camel v0.2.50 (Build 17df7db35fc5_promotion/130_776_gf555af72e1)` ⇒ **`_g` 后是 `f555af72e1`，不带 `_dirty`**。

- 树：`f555af72e116656057da9d51fd55aca1002e489b`（**F_0800**），`Release`，`dirty=false`、`dirtyCount=0`，`builtAt=2026-12-03T23:34:26Z`。
- 装：`D:\Projects\Camel-wt\fc-fetch\out\latest`，`bin\camel.exe` sha256 `92b8a4448a12…`。
- 构建：工作站上的干净检出（`git status --porcelain -uall` = 0，前后都是），在已建到 `a5207ab34a` 的缓存上**增量 0.3 分钟**（构建前本机 cpu 2.9 %）。**构建时长不比**：F 首次构建在宿主上跑，那阵 load 62–82，时长只解释了"别拿编译时间说事"，不进读数。
- 读数时尖为 `5c1e885f19c2`；`f555af72e1..5c1e885f19c2` 之间**没有 `src/` 改动**（fig8 页、readings map 与生成器、两条读数记录），所以不重造装。

## `all` 档：仍然没有数，但这回原因不是装

在这份干净装上，`--commit-check all` 五个规模**全拒**，拒法是旧的那条：

```
graph::commit committed a graph that touches resource 'console', which the edit
block's declaration does not name
name=RuntimeDiag::DeclaredEffectExceeded
```

这是本车道修掉的**假拒**（`bc3078205b`：声明只该给它自己那张图）——**该修不在 F_0800 上**，所以 E8 程序仍为一个它并不触碰的资源被拒。

含修的构建上，五个规模同样全拒，但拒得诚实：

```
graph::commit committed a graph that reaches past the effect its own type declares:
node 4 of graph '__g_65__' (a call), in a graph whose type declares nothing, makes an
access no clause can name (write unknown): the function value it runs publishes no
resource clause (its type promises nothing), so nothing says what it reaches
name=RuntimeDiag::PassEffectBeyondType   code=0x040001B0
```

**定性**：两条路都表明**问全部就拒真实程序，`all` 在这个仪器上没有可用数**；两句话的差别是"哪一句是真的"，那是本车道的发现，不是这一列的数据。旧 dirty 装上 `all` 五个规模都 `ok`（`all/tiered = 0.97/1.00/0.99/0.99/3.65` 与前四格同工）——那正是假拒把 `all` 当成 `tiered` 的证据，不能当 `all` 的数读。

## 10⁶ 那一步变长的归属（按本页的新数）

- `no_edit_ns`（不带提交那一腿）在整个扫描里是平的：11 200 / 10 500 / 10 500 / 10 900 / 10 500 ns ⇒ **增长全在带提交那一腿**。
- 带提交那一腿从 320 500 ns 长到 895 200 ns（**2.79×**），而被改的图一直是 100 步、程序大了 10 000 倍 ⇒ 长的是**提交在被改图周围走的那部分**，不是被改图自己的编码。
- **提交内部各段——未分解。** 这个驱动没有按段的计时，`std::profile commit_check_counts=true` 报的是图的**个数**不是时间；说不出是 commit 的哪一段，本页不猜。
- 顺带一个尺度感：10⁶ 那格的 183.66 s 墙钟是**驱动生成 10⁶ 步程序**占的，提交本身只是其中 884.7 µs。

## 这一页不写什么

- **不写成净机数**：窗口里机器不是空的（nvm 窗口 cpu 12 %→4 %→13 %→14 %，队列 0–2；fvm 窗口 cpu 12 %→1 %→10 %→16 %，队列 0–3），同机同轮可比，不是静机。
- **不与 12-02 的 `tiered` 逐格比**：那是另一版安装、另一轮机器状态。
- **不拿 `fvm/nvm` 说后端快慢**：那一列只是同机对照。

## 复现与文件

```
npm run build                                    # Release，清检出在 f555af72e1
node benchmarks/cc/paper-data/e8-commit-cost.mjs \
    --camel out\latest\bin\camel.exe \
    --sizes 100,1000,10000,100000,1000000 --reps 10 --pass std::nvm --out <out>\runtime-cost.csv
node benchmarks/cc/paper-data/e8-commit-cost.mjs \
    --camel out\latest\bin\camel.exe \
    --sizes 100,1000,10000,100000,1000000 --reps 10 --pass std::fvm --out <out>\runtime-cost.csv
```

- `r1-tiered-workstation.csv`（本目录）：六个列——规模、`tiered` nvm 提交成本、同机 `fvm` 对照、fvm/nvm、墙钟、重复次数。
- `r1-tiered-workstation.meta.json`（本目录）：装的行头（`--version` 原文、`dirty=false`、`bin/camel` sha256、构建 0.3 分钟与本机负载）、读数时尖与"尖上只多文档笔"的交代、机器、两个窗口的起止与负载序列、窗内还跑了什么、协议与旧页逐项相同的交代、`all` 的两组拒原文、原始文件路径与哈希。

## 引用须知（口径）

引本页的数之前先读这几条：

- 「本页的装是 `_gf555af72e1`（`Release`、`dirty=false`、F_0800），不是 `_g0fdf7459b9_dirty`」＋「协议与旧页逐项相同（5 规模 × 10 rep × 两 pass，未绑核、未提优先级；绑核留待下一版）」＋「旧页那版是 `_g0fdf7459b9_dirty`、30 路径，其数在 git 历史里，本页替换它」。
- 「`all` 列没有数」＋「干净装上拒法是 `RuntimeDiag::DeclaredEffectExceeded`（假拒，修 `bc3078205b` 不在 F 上）；含修的构建上拒法是 `RuntimeDiag::PassEffectBeyondType` `0x040001B0`；两条都说明问全部就拒真实程序」。
- 「这一列是工作站、同机同轮，不是净机数；不与宿主那两次逐格混用，也不与 12-02 逐格比」。