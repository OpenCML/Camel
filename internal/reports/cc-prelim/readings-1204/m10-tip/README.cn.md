# `RQ1-M10`：一步时间「有 `std::macro` 1.76 ms 对无 2.83 ms」，`std::opt` 那格取不到（判词照贴）

**一句话**：本页是 `RQ1-M10` 的两半。**一步时间**（`CAMEL_RQ2_STEPS=1`、batch 100）：有 `std::macro` 的 `train ms` 中位 **1.76**，无 `std::macro` **2.83**（比值 0.62）；**`std::macro std::opt` 后的图/节点数取不到**——`std::opt` 在这支程序上直接给 `PassInternalError`，**加不加 `std::macro` 都是同一句**，判词原样贴在下面。

**装与窗**：尖 `17be39a16b`、工作站自建 **Release** `bin/camel.exe` sha256 前 16 **`ac68482a1209b105`**、`Camel v0.2.50 (Build a89d22c57ca8_promotion/130_1379_g17be39a16b)`、`dirty=false`；单线程钉 **P 核 `0x5555`** + **High**；窗口 `load` **18.9 %**（开测时）。

## 一、一步时间（`train.cml`，`STEPS=1`、batch 100、5 轮、两档轮流）

| 档 | 管线 | `train ms` 中位 | 5 轮极值 | `read` | `scalar` | `eval` |
|---|---|---|---|---|---|---|
| 有 `std::macro` | `std::macro std::fvm` | **1.76** | 1.62 – 1.99 | 419.52 | 3169.98 | 27.81 |
| 无 `std::macro` | `std::fvm` | **2.83** | 2.44 – 3.03 | 429.01 | 3154.67 | 28.96 |

- **比值 1.76 / 2.83 = 0.62**：一步 0.2 s 级的段里，**宏链把一刀切成图后省掉的是每步的解释派发**，所以更快；**这是在"一步"这个尺度上量到的，不是 200 步的总量**（200 步那组见 `fig7d-tenrounds/`，`train` 段 310.6 ms）。
- `read`/`scalar`/`eval` 两档相同（差在窗口内），**差只在校验的 `train` 段**。

## 二、`std::macro std::opt` 后的图/节点数：**取不到**

两档命令都 `EXIT=1`，判词**一字不差**：

```
error[RuntimeDiag::PassInternalError]: Pass 'std::opt' failed with an internal error: the effects on 'fs' are not in the order the program wrote them: the program wrote 'time:timed' at origin 103252 (graph 420, position 19) before 'tensor:load_npy_f32' at origin 103287 (graph 420, position 32), and this pass leaves 'tensor:load_npy_f32' at origin 103287 (graph 431, position 253) before 'time:timed' ...
```

- **`std::macro std::opt std::stats std::nop`** 与 **`std::opt std::stats std::nop`** 报的是**同一条**（`origin 103252` / `103287`、`graph 420`→`431`）⇒ **这不是宏链独有的问题，`std::opt` 单独也过不去这支程序**；页里不写"宏链让 opt 失败"。
- 按判据分类：**`未取`（缺陷挡住）**，不编数；这条是**编译器缺陷**（`help` 自己写"which is a defect of the compiler rather than of the program"），**不是读数问题**，已报给决策者那条线。

## 三、能取到的那格：`std::macro std::stats`（`EXIT=0`）

```
GRAPH_STATS {"graphs":50,"nodes":1248,"edges":1497,"opers":612,"direct_calls":48,"indirect_calls":7,"closures":19,"branches":53,"loops":2,"eaches":0,"bytes":51756,"specializations":0,...}
```

| `graphs` | `nodes` | `edges` | `opers` | `direct_calls` | `indirect_calls` | `closures` | `branches` | `loops` | `bytes` |
|---|---|---|---|---|---|---|---|---|---|
| 50 | 1248 | 1497 | **612** | 48 | 7 | 19 | 53 | 2 | 51 756 |

- 这一格是**展开后、未优化**的规模（`std::macro` 之后、`std::opt` 之前），与本页标题要的"`std::macro std::opt` 之后"**不是同一格**，所以单列、不冒充。
- 与 `macro-chain/` 那页的 `21 / 386 / 179` 不并排：那页量的是 `four_stage.cml`（8749 B），本页是 `train.cml`（整支带 read/scalar/train/eval 四段），**程序不同**。

## 复跑

```
cmd /c start /affinity 5555 /high /wait /b camel.exe --devices 0 benchmarks/rq2/mnist/train.cml std::macro std::fvm
camel benchmarks/rq2/mnist/train.cml std::macro std::stats std::nop
camel benchmarks/rq2/mnist/train.cml std::macro std::opt std::stats std::nop   # 现为 EXIT=1，判词见上
```

- 环境：`CAMEL_RQ2_STAGE=all`、`STEPS=1`（一步时间）或 `200`、`BATCH=100`、`LR=0.05`、`DATA=G:\Temp\mnist\data`、`OUT=<新建目录>`。