# HotSpot（Release 装）：`C1` 的 `jit::compile` 一分钱没赚到；GPU 在 512² 上从头到尾没赢过，到 1024² 才在约 16 步之后翻过来

**`prelim-not-quiet`** · 2026-12-04 10:04–10:32 · 工作站 · **`Release` 装**（`out\latest`，`Camel v0.2.50 (Build 17df7db35fc5_promotion/130_776_gf555af72e1)`、`_gf555af72e1`、`dirty=false`、`bin/camel` sha256 `8df31f87b8d2…`）· 程序 `benchmarks/rq2/hotspot/hotspot.cml`（sha256 `a032d88a67ea…`）+ `window.cml` 经 `measure.py` 的 `stage_source()` 生成的窗口程序（4659 B，`time::timed` 只围住炉栅循环，打印 `HOTSPOT_NS`）。**profile 装没动**、两枚装都留着。

> 另见分段页 [`../hotspot/hotspot.cn.md`](../hotspot/hotspot.cn.md)：那是 **profile 装**的 startup/compile/exec 分段，和本页**不同装、不同量**，两页不共表。

## （a）四档 Total（512²，`steps=2`，各 5 次；单位 ms，`time::timed` 区间）

| 档 | 流水线 | **冷**（首调，含设备编译） | **热**（同进程第二遍） | 一次性成本（冷−热） |
|---|---|---|---|---|
| **C0** | `std::fvm` | 9.94（9.42–11.32） | **9.19**（8.26–9.72） | 1.24 |
| **C1** | `jit::compile std::fvm` | 11.51（9.94–13.47） | **9.07**（8.50–10.18） | 2.16 |
| **C2** | `jit::compile tiles::compile std::fvm`（`--devices 0`） | **81.49**（75.43–88.26） | **5.40**（4.84–5.81） | **76.30** |
| **Rjit** | `std::jit` | 11.46（9.65–12.77） | **10.45**（8.49–10.84） | 1.16 |

**配对比较（每轮同一次里相减，不是两个中位相减）**：
- **`C1 − C0`（热）：** `+0.454 / +0.386 / +0.398 / −0.996 / −0.112`，中位 **+0.39 ms** —— `jit::compile` 在这支程序上**没有可测的收益**，一轮甚至是负的。分段页从另一侧看到同一件事（`pass jit::compile` 自计 0.45 ms）。
- `C2 − C0`（热）：中位 **−3.53 ms**（4 轮负、0 轮正；即 512² 两步时 C2 热态比 C0 快 3.5 ms）；`Rjit − C0`：中位 **+1.07 ms**。

## 五段里只给得出 Total，另四段没做

规格要的是 `Read` / `Scalar` / `Tensor` / `Hand-off` / `Total` 五段。**上限是 Total**：树里没有分别给这四段计时的器具——`window.cml` 只把炉栅循环整体包进 `time::timed`，而一次运行里能点名 read/tensor/transfer 的地方只有 **profile 装**的 `PROFILE` 块（`operators`、`phases`、`transfers`）。Release 不打印它，`READINGS-SPEC.md` 的 RQ2-4 在那些格子里还是 `\mock{?}`。
**所以四段欠奉，一个数都没编。** 两条可行的补法（任选其一，都要另开一笔活）：
1. 写一个窗口变体，用 `time::timed` 分别围住两次 `load_npy`（Read）、索引/系数的前导段（Scalar）、炉栅循环（Tensor）、收尾的 host 读 + `tiles::synchronize()`（Hand-off，`tiles::compile` 的账落在首调里）；
2. 同一批四档改在 **profile 装**上跑，Read 就是 `tensor:load_npy_f32` 行、Tensor 是设备 kernel 行、Hand-off 是 `transfers` 行、设备编译是 `device compiles N (ms)`——这正是已进尖那页读到的东西。

**设备编译单列**：C2 的**成本**给了（一次性 76.3 ms，5 次 70.0–82.6）；**次数没给**——那是 `PROFILE` 行的数，Release 不打印。同一棵树、同一 512² 两步，profile 装读到的是 **5 次、127.04 ms**（见分段页）。两个数不是一回事：76 ms 是首调里一次性部分，127 ms 是器具自己对 `tiles:retain_block` 那次编译的计数，**别放同一格**。

## （b）扫描：`C0` 对 `C2`（512²/1024² × 2/20/200/2000 步，每格 5 次交替，冷热分开）

单位 ms，中位；**每步** = 热 / 步数（`hotspot-sweep.csv` 有 min–max、逐次 load、`one_time_ms`）。

| size | steps | C0 冷 | C0 热 | C0 每步 | C2 冷 | C2 热 | C2 每步 | 热 每步 C0/C2 |
|---|---|---|---|---|---|---|---|---|
| 512 | 2 | 10.00 | 9.26 | **4.631** | 90.90 | 5.25 | **2.623** | 0.57 |
| 512 | 20 | 65.65 | 50.55 | 2.528 | 128.93 | 55.92 | 2.796 | 1.11 |
| 512 | 200 | 514.38 | 512.12 | 2.561 | 563.86 | 481.81 | 2.409 | 0.94 |
| 512 | 2000 | 3740.62 | 4250.60 | **2.125** | 3714.42 | 5144.72 | **2.572** | **1.21** |
| 1024 | 2 | 29.67 | 21.30 | 10.652 | 99.49 | 14.19 | 7.095 | 0.67 |
| 1024 | 20 | 227.22 | 214.14 | 10.707 | 197.20 | 123.47 | 6.174 | 0.58 |
| 1024 | 200 | 2148.59 | 2304.25 | 11.521 | 1217.21 | 1135.53 | 5.678 | 0.49 |
| 1024 | 2000 | 23977.71 | 22584.04 | **11.292** | 9408.72 | 11142.31 | **5.571** | **0.49** |

**交叉点与稳态比值（一句话）：** 交叉是 **1024² 的事**——512² 上 C2 从头到尾没赢过：热态稳态每步 2.1–2.6 ms 对 C0 的 2.1–2.6（2000 步时 C0 反而快，2.125 对 2.572），冷跑还贵 9 倍（90.9 对 10.0）；1024² 上 C2 热态每步 5.6–6.2 ms 对 C0 的 10.7–11.5（稳 **1.7–1.9×**），**冷跑从 20 步起就已经赢**（197.2 对 227.2 ms），75–86 ms 的一次性成本**约 16 步**摊平。

**2000 步跑到了**（两个尺寸、两条流水，一格没跳）；它们也是噪声最大的：512² 上 C0 冷 3740.6 vs 热 4250.6、1024² 上 23977.7 vs 22584.0，冷热差小于五次自身的离散（512² 3.4–6.5 s、1024² 21–24 s），所以**交叉点的判断不靠 2000 那两行**，用 2/20/200 的每步值和一次性成本。1024²×2000 有 **1 次热跑没打出 `HOTSPOT_NS`**（其冷跑保留），已在聚合里剔除。

## 口径与未声称

- 冷/热**都是新进程**：冷 = `warmup=false`（首调含设备编译），热 = `warmup=true`（`timed` 跑第二遍）；进程启动在 wall 列里，不在 `HOTSPOT_NS` 里。
- **没进静窗**：(a) 窗口 43–85 % CPU、 (b) 12–62 %（比 profile 那页的 6–23 % 忙），所以 2000 步那几格只作旁证。
- `device_compiles` / `device_compile_ms` 两列**留空**：Release 装不打印，行内 note 与本节说明原因。
- 不声称更长步数、不声称显存/利用率、不把本页毫秒与 profile 页或 `prl` 页放同一张表。

## 复现

```
set CAMEL_HOME=D:\Projects\Camel-wt\fc-fetch\out\latest
camel                          <window>.cml --arg temperature=<t> --arg power=<p> --arg output=<o> ^
                               --arg steps=<n> --arg warmup=<true|false> --arg cuda=<true|false> std::fvm   # C0
camel --devices 0              ... cuda=true jit::compile tiles::compile std::fvm                            # C2
```
`<window>.cml` = `measure.py` 的 `stage_source(hotspot.cml, target)` 生成物（本页用的那份 4659 B）。输入按 `measure.py` 的整数配方，512² 的 `temperature.npy` sha256 `932b61750b1f…` 与旧页一致；1024² 同配方另存。

**另见** [`../hotspot-parts-profile/hotspot-parts-profile.cn.md`](../hotspot-parts-profile/hotspot-parts-profile.cn.md)：本页留空的 `device_compiles` / `device_compile_ms` 两列，在那页按 **profile 装**单列（`5` / `127.04 ms`），并给出 Read/Scalar/Tensor/Hand-off 四段；那页的 Total 主值反过来取自本页。两页不同装、不同量，不拼表。