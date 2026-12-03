# R1：`tiered` 的提交成本在工作站上量到了——10⁵ 只比 10² 贵 18 %，10⁶ 是 10⁵ 的 2.5×

**2026-12-04 05:28–05:47。** 这一页记 R1（一次 `graph::commit` 的成本随程序规模怎么变）的**可引那一列**：`--commit-check tiered`（默认档）在 nvm 上的提交成本，10² … 10⁶ 五个规模，每格 10 次重复。口径按 `D-1204-93(3)`/`D-1204-100`：**在工作站、读数轮内量，同机同轮可比即可，不求净窗、也不称净窗**。

仪器是 `benchmarks/cc/paper-data/e8-commit-cost.mjs`：**成本 = 带提交的中位数 − 不带提交的中位数**（首个重复丢弃），所以它扣掉的是"同一个程序跑一遍"的那部分，剩下的是一次提交本身。

## 表

| 规模 | `tiered` nvm 提交成本 | 同机 `fvm` 对照 | fvm/nvm | 该格墙钟 |
|---|---|---|---|---|
| 10² | 316 200 ns | 745 600 ns | 2.36 | 0.07 s |
| 10³ | 316 900 ns | 730 000 ns | 2.30 | 0.10 s |
| 10⁴ | 319 200 ns | 664 400 ns | 2.08 | 0.39 s |
| 10⁵ | 373 100 ns | 781 600 ns | 2.09 | 3.98 s |
| 10⁶ | 937 700 ns | 2 677 100 ns | 2.85 | 216.73 s |

`fvm` 是**同一台机器、同一程序、同一规模**在同一个窗口里另跑的一遍（`--pass std::fvm`），给的是"同机对照"这一列，不是两个后端谁快谁的结论。

## 形状（这一页唯一要写的结论）

- **10⁵ 只比 10² 贵 1.18×**——程序大 1000 倍，提交只贵 18 %。
- **10⁶ 是 10⁵ 的 2.51×**——程序大 10 倍，提交贵 2.5 倍。

⇒ **提交的代价随"被改的那张图"的大小走，不随程序的大小走。** 因为 `tiered` 只重编码被改的那张图，而在这个仪器里被改的图每一步都是 100 步，程序本身从 10² 长到 10⁶。

## 可重复性

同一条命令在构建宿主上跑了两次（树 `f950c4dcda` 与 `a4fb3f4953`）：`378 056 / 385 990 / 401 019 / 428 352 / 930 676` 对 `362 995 / 375 619 / 376 561 / 419 313 / 878 631`，**两次差 1.6 %–5.9 %**。

**工作站这一列比宿主低约 13 %**（316 200 对 362 995）——安装与配置不同（工作站是 `RelWithDebInfo` 的 `_g0fdf7459b9`，宿主是 `Release`），所以**两处数不混用**，本页只作工作站这一列。

## 这一版安装的身份（照实写）

`Camel v0.2.50 (Build 47e374eddccc_promotion/129_206_g0fdf7459b9_dirty)`，`camel.exe` sha256 `e634ddb0a3a5…`，`revision=0fdf7459b9`，`RelWithDebInfo`，**`dirty=true`（30 条 dirty path）**，`builtAt=2026-12-03T11:51:21Z`。

**这是旧装 `_g0fdf7459b9`，08:00 轮将重取**；它早于 R1 的两处修（`edeb13fe0b` 与 `bc3078205b`）。`tiered` 这条路径两处修都没动，所以这一列可用；`all` 列不行（下一节）。不假装它干净。

## `all` 档：这一版安装量不出全检查，所以本页没有 `all` 的数

同一台机器、同一程序，`--commit-check all` 在这一版安装上**全部 `ok`**，而它与 `tiered` 的成本比是：

```
all/tiered = 0.97  1.00  0.99  0.99  3.65     (10^2 .. 10^6)
```

前四格落在 1 % 以内 ⇒ **两档问的是同一张图**。这版安装仍带 R1 那个"`all` 只问本次重编码的那张图"的缺陷，所以在它上面量 `all`，量到的不是全检查——12-02 那组 `all` 行（`294 400 / 313 100 / 289 400 / 322 700 / 576 500`）就是这样来的：旧位 `30763e294d` 实测 `tier=all … asked=1`，与 `tiered` 同工。

含修的构建（宿主，树 `a4fb3f4953`，`camel` sha256 `d61370ca7c4e`）上，五个规模**全拒**：

```
graph::commit committed a graph that reaches past the effect its own type declares:
node 4 of graph '__g_65__' (a call), in a graph whose type declares nothing, makes an
access no clause can name (write unknown): the function value it runs publishes no
resource clause (its type promises nothing), so nothing says what it reaches
name=RuntimeDiag::PassEffectBeyondType   code=0x040001B0
```

**定性**：问全部就拒真实程序——`all` 档在这个仪器生成的程序上恒拒，所以 `all` 与 `tiered` 的差**没有可用数**；要在工作站上演示这条恒拒，需要含修的本地安装，而工作站不编译（本车道不做本地构建）。

## 10⁶ 那一步变长的归属

- `no_edit_ns`（不带提交那一腿）在整个扫描里是平的：10 700 / 11 500 / 11 000 / 11 100 / 11 200 ns ⇒ **增长全在带提交那一腿**。
- 带提交那一腿从 326 900 ns 长到 948 900 ns（**2.90×**），而被改的图一直是 100 步、程序大了 10 000 倍 ⇒ 长的是**提交在被改图周围走的那部分**，不是被改图自己的编码。
- **提交内部各段——未分解。** 这个驱动没有按段的计时，`std::profile commit_check_counts=true` 报的是图的**个数**不是时间；说不出是 commit 的哪一段，本页不猜。
- 顺带一个尺度感：10⁶ 那格的 216.73 s 墙钟是**驱动生成 10⁶ 步程序**占的，提交本身只是其中 937.7 µs。

## 这一页不写什么

- **不写成净机数**：窗口里机器不是空的（nvm 窗口起 39 %/队列 0，10⁶ 生成段 100 %/队列 24–57；fvm 窗口起 100 %/队列 36），同机同轮可比，不是静机。
- **不与 12-02 的 `tiered` 逐格比**：那是另一版安装、另一轮机器状态。

## 复现与文件

```
node benchmarks/cc/paper-data/e8-commit-cost.mjs \
    --camel D:\Projects\Camel\out\latest\bin\camel.exe \
    --sizes 100,1000,10000,100000,1000000 --reps 10 --pass std::nvm --out <out>\runtime-cost.csv
```

- `r1-tiered-workstation.csv`（本目录）：六个列——规模、`tiered` nvm 提交成本、同机 `fvm` 对照、fvm/nvm、墙钟、重复次数。
- `r1-tiered-workstation.meta.json`（本目录）：安装身份（含 `--version` 原文与 `dirty=true` 的说明）、机器、窗口起止与负载、窗内还跑了什么、`all` 不可用的两组证据、10⁶ 归属、原始文件路径与 sha256。