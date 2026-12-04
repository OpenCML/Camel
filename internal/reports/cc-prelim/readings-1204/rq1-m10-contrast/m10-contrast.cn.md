# RQ1-M10 对照 · 一次只改一样，按图给节点数

`D-1204-105`(其一)。M10 现页拿 `std::macro std::opt std::run` 对 `std::run`，**一次改了两样**（`std::macro` 与 `std::opt`），
说明不了 `std::opt` 有没有优化梯度图。本页改读三条、同一程序、同一窗口，**按图**给节点数：

| 管线 | 命令 | 改了什么 |
|---|---|---|
| **A** | `std::opt std::run` | 无 `std::macro`（对照组的"无"） |
| **B** | `std::macro std::opt std::run` | 两者都有 |
| **C** | `std::macro std::run` | 只有 `std::macro` |

**B 与 C 只差 `std::opt`** —— 回答"`std::opt` 有没有作用在梯度图上"的就是这一对；A 用来照 `D-1204-105` 说的
"没有 `std::macro` 时反向图在运行时才建"。

## 读数来自哪一枚构建（逐字）

```
revision       550498a39c9f8b0cbe583200fb0fc68bc1e92c05   （F_c2）
config         Release          dirty  false
camel --version Camel v0.2.50 (Build 9900244a8caa_promotion/130_698_g550498a39c)
camel.exe      sha256 2179BED11500221AB9EA9DBF284FB6D12ED573545293C861073F15C2F3381E60
libcamel.dll   sha256 59C242E86A73B893AD5DA1ECAFA09212673BFAB282B98773E68C3BFCBB2F16EB
机器           工作站 i7-14700K（20 物理核 / 28 逻辑核），绑核 0x0FFF5555，High 优先级
窗口           2026-12-04 06:39–06:40（计数与步时同一窗口）
```

**安装说明（照实写，不抹平）**：这是我在工作站上从 `550498a39c` 用 `npm run build` 出的干净 Release 装（`dirty=false`）。
它的 `--version` 尾巴在本机读作 **`_g550498a39c`**，**不是**你给的宿主装那两枚标签（`_g4ee729ab82c6` / `_gf886ae41e65f`）——
同一 revision 在两台机上打出的标签不同，这一点在 meta 里也写明。构建机的装是 ELF，不能在工作站计时。
**计数与机器无关**（图与节点数是同一 `revision` 的属性），**计时必须在 Windows 工作站上取**；本页两者（计数与步时）的装都是本机自建，
`_g` 尾巴 = `revision`。引用计数时请引 `revision`（`550498a39c`），不要引 build stamp。

## 表：三条 ×（前向图节点 / 派生图节点 / step 时间）

| 管线 | ① 前向图 | ② 派生图（`_backward`，即 `lin`；**转置前**） | ③ step 中位（5 次） | 5 次原值 µs |
|---|---|---|---|---|
| **A** `std::opt std::run` | **运行时才有**（静态图里无 forward 图；root 490 节点装的是通用 `opt::merge_rounds` 411 + `loss` 15） | **运行时才有**（同上，无 backward 图） | **184.8 µs** | 237.7 / 193.3 / 184.8 / 178.1 / 184.0 |
| **B** `std::macro std::opt std::run` | **无独立图**：前向被并进 `__root__`（77 节点），故 forward 图为 0 张 | **2 张图 / 62 节点**：`split_of_jvp_of_loss__first_with_as_param_backward` 16 + `split_of_jvp_of_mlp_backward` 46 | **175.6 µs** | 212.2 / 167.3 / 175.6 / 178.9 / 173.2 |
| **C** `std::macro std::run` | **4 张图 / 52 节点**：`…loss…forward` 14 + 14、`…mlp_forward` 22 + 2 | **4 张图 / 59 节点**：`…loss…backward` 22 + 15、`…mlp_backward` 6 + 16 | **195.0 µs** | 236.8 / 190.0 / 184.3 / 211.5 / 195.0 |

**按图，不按整程序**：B 与 C 的图集合分别是 3 张（139 节点）与 15 张（359 节点），A 是 5 张（978 节点）——
这些总数只放在 `m10-contrast-graphs.csv` 里备查，**本页不拿它们当"梯度图"的证据**；`__root__` 也单列，从不顶替前向或反向。

## 一句结论

**`std::opt` 没有把梯度图变小：B 与 C 只差 `std::opt`，派生图（`_backward`，**转置前**）59 → 62 节点（+5%，其中 `mlp_backward` 22 → 46 被内联放大、
`loss…backward` 37 → 16 被合并），前向图则整体并进 `__root__`（4 张 52 节点 → 0 张）——它是"内联与合并"，不是"优化梯度图"；
步时因此只快 9.9%（195.0 → 175.6 µs）。M10 现页那组 1278 → 3208 是整程序合计，正是被这次改动暴露出来的那个误读。**

另外，A（无 `std::macro`）里前向与派生图**都只在运行时才建**，所以 ①② 两栏写"运行时才有"——这是 `D-1204-105` 要求的写实，
没有拿 root 的 490 节点或整程序的 978 节点顶替。

## 方法（用了哪一样，写清）

- `std::stats` **不按图打印节点数**（`stats.cpp` 对 `collectReachableGraphs` 只累计一个合计），它给的是合计 + `graph_names` 名单；
- 按图节点数取自 **`std::jgir canonical=true`**：每张图一个 `nodes` 数组；
- 两者**按索引配对**（同一遍、同一顺序），并做了自检：**每图节点数之和 = 同一次运行的 `GRAPH_STATS` 合计**
  （A 5 图 978、B 3 图 139、C 15 图 359，均相等）。
- 命令：`camel <program> <passes> std::stats std::jgir canonical=true std::nop`。
- 图按**名字**认：前向 = `split_of_jvp_of_*_forward`，**② 栏 = `split_of_jvp_of_*_backward`**。
  这个 `_backward` **不是"反向遍"**，是 `split` 切出的**后一半**（`src/stdlib/transforms/split.cpp:2615-2618` 的
  `group.reserve(base + "_forward"/"_backward")`，`:2629-2630` 注释 "The forward half: the value parameters in,
  (the value the arm yields, the residuals) out."），即 `vjp.cml:131-134` 里 `let (y, lin) = split(jvp(f))<...>`
  的 **`lin`**：**它还要再过一次 `transpose(lin)` 才成为 pullback**。本次运行的同批原文可对上：stderr 的
  `LAW_APPLIED {"transform":"transpose","function":"split_of_jvp_of_loss__first_with_as_param_backward","law":"mul_stated_t"}`
  ——`transpose` 的**输入**正是这张 `_backward` 图。**所以 ② 栏量的是"转置前的线性化"，不是转置后的反向图**；
  `std::opt` 重组的就是这 4 张，重组的对象因此也是转置前的图。

## 三条限定（`criterion_not`）

1. **整程序合计不算证据**：不拿 A1 式总数（1278 → 3208）说梯度图，`__root__` 也不当前向/反向。
2. **取不到就写"运行时才有"**，不借别的数字、不估。
3. **步时是程序自己的 `time::timed` span**，不是整进程墙钟；启动相位不混进来。
4. 计时不在构建机上取。

## 两页并存

本页是新页，**不改** M10 现页（`internal/reports/cc-prelim/readings-1204/m10/`，提交 `c9bfaa6a5d`）。两页互相点名：
现页给的是"macro 建出的图有多大、opt 之后整程序怎么变"，本页给的是"只改 `std::opt` 时，梯度图本身动没动"。两者不可互换引用。

## 第二套装上的补读（`_gf555af72e1`，tangshan88）

同一个程序、同样三条流水线 A/B/C、同样"各 5 次、程序自己的 `time::timed`"口径，在**修后那套装**上补了 5 rep
（`contrast-step-time-f0800.csv`）：装 `/home/zjwei/camel-work/f0800/out/install-Profile-f555a`、
`Camel v0.2.50 (Build fcad783bbe20_archive/bare_integration_20261128_7829_gf555af72e1)`、`dirty=false`；
窗口 `09:48:21`–`09:48:29`，`load1` 12.57 → 11.96，逐次 `load` 在 CSV 里。

| 流水线 | 本页 `_g550498a39c`（工作站，5 次中位） | 补读 `_gf555af72e1`（tangshan88，5 次中位） | 比值 |
|---|---|---|---|
| A `std::opt std::run` | 184 800 ns | 387 332 ns | 2.10 |
| B `std::macro std::opt std::run` | 175 600 ns | 360 269 ns | 2.05 |
| C `std::macro std::run` | 195 000 ns | 394 625 ns | 2.02 |

**这两列不可当"装变慢/变快"读**：补读换了机器（i7-14700K → EPYC 7343），三条流水线的比值一致落在
2.02–2.10，说明差在机器而不在装。**能读的是同装内的相对关系**：两套装上 B 都是最低、C 都是最高，
B 对 A 为 0.950（旧）/ 0.930（新），C 对 A 为 1.055 / 1.019——同一形状，量级一致。
逐值（`pipeline,rep,load1,step_ns`）：A 370 028 / 405 577 / 398 653 / 383 775 / 387 332；
B 355 521 / 360 269 / 368 766 / 362 714 / 345 021；C 388 975 / 389 435 / 394 625 / 400 036 / 415 095。
20 次运行的 `TRAIN steps=…` 载荷行**逐字只有一种**，所以三档比的是同一次计算。

补读的程序 sha256 `12b96efd00e3c7daf5617965564cbaae7f650b0422e24bf329a173a5a86c9408`，
与 `training-residual-chain-timed.cml` 同源（`benchmarks/cc/paper-data/`）。
