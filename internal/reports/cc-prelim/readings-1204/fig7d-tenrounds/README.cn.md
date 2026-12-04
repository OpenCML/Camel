# 图 10 与图 7(d) 的新组：十轮轮流排、单线程钉 P 核

**一句话**：本目录是 `D-230`/`D-234` 之后**唯一**在用的那一组读数。尖 `c97323d5b7`（含 `da01878ebe` 的 `jit:exec` 修法 + `2c9060732a` 的 `var` 标量形程序）、工作站自建 **Release** 装 `bin/camel.exe` sha256 前 16 **`c08b1d4a926fa7ee`**、`Camel v0.2.50 (Build 6b698951eed1_promotion/130_1324_gc97323d5b7)`、`build configuration: Release`、`dirty=false`。

**测法（本组统一口径）**：单线程（`-t 1`）钉 **P 核掩码 `0x5555`**（0,2,…,14 八个逻辑核）+ **High 优先级**（`cmd /c start /affinity 5555 /high /wait /b`）、**三档轮流排**（`C0,C1,Rjit,C0,C1,Rjit,…`，`train_gpu` 的 C0/C2 同轮交替）、**10 轮**、batch **100**；窗口 `load` **39.5 → 31.3 %**；**本窗口 P 核归本车道**，其他车道已让到 E 核。

## 图 10：三档 `scalar` 段（图 10 的 C1 取本行）

| 臂 | `scalar ms` 中位 | 十轮极值 | `features_ms` 中位 |
|---|---|---|---|
| `C0`（baseline） | **3493.8** | 3152.5 – 4949.3 | 3128.8 |
| `C1`（`+jit::compile`） | **1666.6** | 1593.2 – 2593.9 | 1295.2 |
| `Rjit`（`std::jit`） | **1632.0** | 1579.9 – 2400.3 | 1259.7 |

- **中位比 3493.8 / 1666.6 = 2.10×**；**逐轮配对的比（同一轮里 C1/C0）**：0.608 / 0.480 / 0.533 / 0.376 / 0.441 / 0.486 / 0.501 / 0.456 / 0.512 / 0.509，**10 轮平均 0.49**。
- **`Rjit` 与 `C1` 逐轮同档**（Rjit/C0：0.650 / 0.468 / 0.472 / 0.389 / 0.420 / 0.479 / 0.484 / 0.452 / 0.488 / 0.518）⇒ **赢的是"循环被编成机器码"，不是某条臂的独门开关**。这一句比 2.10× 更重要。

## 图 7(d)：五档，每档 read / scalar / features / train / eval

| 档 | `read` | `scalar` | `features` | `train` | `eval` |
|---|---|---|---|---|---|
| baseline | 439.9 | **3493.8** | 3128.8 | 310.6 | 31.4 |
| `+jit::compile` | 394.0 | **1666.6** | 1295.2 | 310.5 | 29.9 |
| `std::jit` | 389.2 | **1632.0** | 1259.7 | 315.1 | 31.6 |
| `+onnx::run`（build / run / again） | — | — | — | — | **build 45.9 / run 92.2 / again 85.1**（C0）、46.1 / 96.6 / 90.0（C1）、47.3 / 98.3 / 90.3（Rjit） |
| `+tiles::compile`（`train_gpu` C0 / C2） | 363.7 / 378.8 | 535.5 / 522.8 | — | **144.8 / 468.2** | **29.6 / 140.8** |

- **`train` 段三档只差 1.5 %**：**310.6 / 310.5 / 315.1** ⇒ 旧 5 轮组那次"约 19 %"的跳动，在轮流排的设计里**没有出现**。**旧组的成因未归因**（不写核类型——已验证不成立；也不给它一个噪声量级），只作为旧组的一件事记一句。
- **训练段不碰机器码**：`C1` 与 `Rjit` 的训练段与 baseline 同值，`JIT executed code` 只有 `sample_features` 一行（见 `D-222` 组的机器码一节）——给审稿人的护栏。
- **`onnx::run` 那一档与臂无关**（45.9–47.3 / 92.2–98.3 / 85.1–90.3）：它走 ORT，本仓哪条臂都不影响它。
- **`train_gpu` 设备档更慢，照实写**：`train` **144.8 → 468.2 ms**（3.2×）、`eval` **29.6 → 140.8 ms**（4.8×）。**不解释成"融合导致"**：设备档走的是另一条路径（放置 + 每步上载），这个规模撑不住它的开销。

## 掩码验证（为什么可以钉 P 核）

同一枚装、`C0`、两种掩码交替各 10 次：只 P 核 `train ms` **322.1–351.0**（中位 337.2，max/min 1.09）；P+E `0x0FFF5555` **311.8–349.2**（中位 342.5，1.12）。两组区间几乎重合 ⇒ **旧组的 270/335 两簇在本窗口两种掩码下都未再现，"核类型"不足以解释它**；本组读数因此只钉 P 核、并靠轮流排消除窗口内漂移。原值见 `affinity-validation.csv`。

## 文件与口径

- `five-arms-sections.csv`：列固定为 **`arm,section,median_ms,lo,hi`**；`lo`/`hi` = **10 轮极值**（最小/最大），CSV 首行有同样说明；`+onnx::run` 与 `train_gpu` 两档在同一张表里，段名分别是 `build`/`run`/`again` 与 `read`/`scalar`/`train`/`eval`。
- `ten-round-runs.csv`：三档 × 10 轮的原值（含 ONNX 三项）；`tiles-arm-runs.csv`：`train_gpu` C0/C2 × 10 轮原值。
- **superseded**：`readings-1204/fig10-var-scalar-final/` 的 5 轮组整组标 `superseded`（保留不删），数一律用本目录。
- 复跑（三档轮流，钉 P 核）：
```
cmd /c start /affinity 5555 /high /wait /b camel.exe --devices 0 benchmarks/rq2/mnist/train.cml std::macro jit::compile std::fvm
```
- 环境：`CAMEL_RQ2_STAGE=all`、`STEPS=200`、`BATCH=100`、`LR=0.05`、`DATA=G:\Temp\mnist\data`、`OUT=<新建目录>`、`ONNX=1`（要 onnx 行时）。