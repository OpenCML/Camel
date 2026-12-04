# 图 10 的 C1 定版读数（`D-222`）：`var` 标量形上 2.26×，张量形上没有可赢之处

**一句话**：这是 `D-222` 的定版组，**单独成目录**、带 meta、**本组 `batch = 100`**（三档页用 128，两页不并排）。尖 `c97323d5b7`（含 `da01878ebe` 的 `jit:exec` 调用约定修法 + `2c9060732a` 的 `var` 标量形程序）、工作站自建 Release 装 `bin/camel.exe` sha256 前 16 **`c08b1d4a926fa7ee`**、`Camel v0.2.50 (Build 6b698951eed1_promotion/130_1324_gc97323d5b7)`、`build configuration: Release`、窗口 `load` **35.1 → 27.5 %**、各 **5 轮**。

**结论**：**机器码路径本身没问题**；**在无循环的张量形函数体上它没有可赢之处**，**在有循环的 `var` 标量形上赢 2.26×**。

## 主表：`var` 标量形三臂（5 轮中位）

| 臂 | `scalar ms`（5 轮原值） | 中位 | `features_ms` 中位 | `train ms` | `eval ms` |
|---|---|---|---|---|---|
| C0 `std::macro std::fvm` | 3914.5 / 3771.9 / 3441.5 / 3123.0 / 3074.5 | **3441.5** | **3022.4** | 335.4 | 29.9 |
| C1 `… jit::compile std::fvm` | 1514.9 / 1524.9 / 1524.1 / 1577.4 / 1585.8 | **1524.9** | **1206.1** | 270.6 | 28.0 |
| Rjit `std::macro std::jit` | 1506.9 / 1540.3 / 1546.5 / 1550.7 / 1561.8 | **1546.5** | **1214.6** | 314.1 | 29.7 |

- **C1 / C0 = 0.443 ⇒ 2.26×**（标量段）；`features_ms` 3022.4 → 1206.1 = **2.51×**。**Rjit 与 C1 同档**（1546.5 对 1524.9），说明赢的是"这段循环被编成机器码"，不是某一条臂的独门。
- **15 次全部 `EXIT=0`**；`train`/`eval` 段基本不动（335→271→314 / 29.9→28.0→29.7），差全在标量段。

## 机器码原文与计数（计数取同尖的 profile 装，`c97323d5b7 (dirty: 3 file(s))`、`fingerprint 660e97108fa4`）

```
C1 : [INFO] <JIT> JIT executed code for graph 'sample_features' (1137 bytes, pc 119 length 56):
Rjit: [INFO] <JIT> JIT executed code for graph 'sample_features' (1246 bytes, pc 119 length 56):
```

| 臂 | `fvm_jit_entries` | `fvm_code_bytecodes` | JIT 执行的图数 |
|---|---|---|---|
| C0 | **0** | 2776 | 0（`Entry graph '__root__' not in JIT cache, falling back to interpreter`） |
| C1 | **1** | 2774 | **1**（就是 `sample_features`） |
| Rjit | 16（行数） | — | **16** |

- **1137 字节 / `pc 119` / `length 56` 是修后新的数**（修前是 `551 bytes, pc 119, length 38`）——字节数变大正是"循环体真被编进去"的样子，`length` 也一样。

## 逐位一致（三臂互比）

| 量 | 三臂的值（完全相同） |
|---|---|
| `features_sum` | `19994.822, 210326.3, 89885.805` |
| `loss_first` | `2.5254541135158117` |
| `loss_last` | `1.5533243668060592` |
| `logits_sum` | `67917.35` |

## 张量形那组（只作证据，不作结果）

尖上张量算子形（未改写法）在同一装上的修前/修后对照，来自甲.1 的读数：**修前 C0 182.3 / C1 208.6**，**修后 C0 184.2 / C1 187.2** —— **两臂在噪声内相等**。这一组进页只作"为什么那里没有可赢之处"的证据：张量形函数体是一串 784 元素核，机器码省的只是解释派发，**赢不了**。

## 与前三组的关系（四组一表：装、含不含两处修、C1 有没有真编译）

| 组 | 装（sha 前 16 / 树） | 含 `ace369b0b8`（`jit:exec` 契约） | 含 `da01878ebe`（每次调用重开 run 的修法） | C1 臂有没有 `JIT executed code` / `fvm_jit_entries` | C0 / C1（标量段，ms） |
|---|---|---|---|---|---|
| `fig10-mnist-scalar` | `11a8f079c5`（树 `11a8f079c5`） | **不含** | **不含** | **无**；日志是 `Entry graph '__root__' not in JIT cache, falling back to interpreter` | **≈ 相等**（C1 没有更快的原因在此） |
| `D-216` 裁定那组 | **`ac20eca092b56727`**（树 `fbf7d977b6` = `9c2d5f35a7` + 一笔文档） | **不含** | **不含** | **无**（同一句 `falling back to interpreter`） | **2839.5 / 3007.9** |
| `fig10-three-arms`（`949a14e674`） | 树 `949a14e674` | **含** | **不含** | **有**（契约落地后 C1 才真编译；但每次调用仍重开 run） | **3457.2 / 1383.3** |
| **本组（修后）** | **`c08b1d4a926fa7ee`**（树 `c97323d5b7`） | **含** | **含** | **有**：`[INFO] <JIT> JIT executed code for graph 'sample_features' (1137 bytes, pc 119 length 56):`，`fvm_jit_entries` **0 / 1 / 16**（C0/C1/Rjit） | **3441.5 / 1524.9**（5 轮中位；`features` 3022.4 / 1206.1） |

- 第二组的判断是按 `git merge-base --is-ancestor` 逐条查的：`ace369b0b8` 与 `da01878ebe` 都**不是** `fbf7d977b6` 的祖先；`949a14e674` 只含前者；本组装 `c97323d5b7` 两者都含。**第 2 组不是"未记录"——它能追到二进制**（`ac20eca092b56727` 就是本车道在 `fbf7d977b6` 上的自建 Release）。
- **第 4 组用 5 轮中位**（`C0 3441.5` / `C1 1524.9`）；早先的 `2773 / 1217` 是**另一枚装、单窗口快读**，同向，**已被本行取代（`superseded`）**。
- **本组里 `fvm_jit_entries` 的 0/1/16 与 `fvm_code_bytecodes` 2776/2774 一起读**：C0 一个图都没编（0 条目）、C1 只编 `sample_features` 这一支、Rjit 把 16 支都编了。

## 训练与评估段（五轮区间；中位差是窗口噪声，不读成"C1 训练更快"）

| 臂 | `train ms` 五轮区间 | `eval ms` 五轮区间 |
|---|---|---|
| C0 | **270.4–337.6** | 26.0–33.3 |
| C1 | **264.7–341.0** | 27.1–30.1 |
| Rjit | **290.2–338.2** | 28.5–32.4 |

- **三档都有约 270 与约 335 两簇**：中位 335.4 / 270.6 / 314.1 的差落在簇间跳动的量级上 —— **不要读成 C1 训练更快**，训练段在三条臂上是一样的。
- **护栏（给审稿人的一句）**：C1 的 `fvm_jit_entries` 是 **1**，`JIT executed code` **只有 `sample_features` 这一行** ⇒ **C1 不碰训练段**：训练段照旧走解释路径，机器码只覆盖那一个被 `#jit` 标出的标量循环。
- **评估段加 `onnx::run`（图 7(d) 要的四段之一）**：C0 **build 40.6 / run 87.0 / again 81.1 ms**（五轮 40.4–42.6 / 81.4–98.1 / 77.9–84.7），三臂同值 `onnx_sum=67917.35`、`onnx_repeat_same=yes`；C1 45.0 / 94.2 / 82.8、Rjit 73.2 / 115.3 / 94.7 —— **ONNX 那一趟与臂无关的量级差是窗口噪声**（`onnx::run` 走 ORT，与本仓哪条臂无关）。
- 本组 **batch = 100**；三档页（`fig10-…`，`D-228` 乙）用的是 **128**，两页数字不并排。

### 调用开销那处修法值多少（量级，别把它当 2.26× 的原因）

- 修法把**每次调用从 `0.26 µs` 降到 `0.09 µs`**（每调用省 **≈0.17 µs**）。
- 这一组的调用次数：`section_scalar` 的循环是 `i = 0 .. n`（`n = 40000` 张训练图），**每轮调 `add_features` 一次、其中调 `sample_features` 一次** ⇒ **40 000 次调用**。
- 总省量 **≈ 0.17 µs × 40 000 ≈ 6.8 ms**，相对本组省下的 **1916.6 ms** 只占 **≈0.35 %**。
- ⇒ **2.26× 不是调用开销修法带来的**：`#jit` 体里那段 `features` 循环被编成机器码才是主因；调用修法的可观察作用是把 `5750 → 551 → 1137` 这一路字节数变化兑现成"能真进去执行"。

- `mnist-jit-f1/` 里那组：尖上元组形的三档（C0 612.8 / C1 622.0 / Rjit 544.5 标量段），装 `62857516a8709799`、`load` 63→35 %、5 轮 —— **superseded**，程序形与装都不同，不并排。
- 另一车道那组 3457.2 → 1383.3（2.50×）**已撤**（本车道复测：三 `var` 形 C0 就 2839–2968 ms，见 `mnist-jit-f1/` 的"为什么不再改写法"一节）。

## 复跑

```
# 时间（Release 装）
camel --devices 0 -vv --log-include JIT benchmarks/rq2/mnist/train.cml std::macro jit::compile std::fvm
# 计数（profile 装）
camel --devices 0 benchmarks/rq2/mnist/train.cml std::macro jit::compile std::profile gc_stats=1 std::fvm
```

- 环境：`CAMEL_RQ2_STAGE=all`、`STEPS=200`、`BATCH=100`、`LR=0.05`、`DATA=G:\Temp\mnist\data`、`OUT=<fresh dir>`（**目录要先建**）。
- 数据：`fig10-var-scalar-runs.csv`（15 行原值）、`fig10-var-scalar-medians.csv`（3 行中位）。

