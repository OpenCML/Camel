# 图 10 的 C1 定版读数（`D-222`）：`var` 标量形上 2.26×，张量形上没有可赢之处

**一句话**：这是 `D-222` 的定版组，**单独成目录**、带 meta。尖 `c97323d5b7`（含 `da01878ebe` 的 `jit:exec` 调用约定修法 + `2c9060732a` 的 `var` 标量形程序）、工作站自建 Release 装 `bin/camel.exe` sha256 前 16 **`c08b1d4a926fa7ee`**、`Camel v0.2.50 (Build 6b698951eed1_promotion/130_1324_gc97323d5b7)`、`build configuration: Release`、窗口 `load` **35.1 → 27.5 %**、各 **5 轮**。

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

## 旧数（保留，标 `superseded`）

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