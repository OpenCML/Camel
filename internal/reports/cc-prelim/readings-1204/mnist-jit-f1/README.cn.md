# 图 10 的 C1 臂：`sample_features` 真的取到机器码，`fvm_jit_entries` 由 0 变 1

**一句话**：在尖 `ace369b0b826` 的工作站自建装（Release）上，`benchmarks/rq2/mnist/train.cml` 三档一并读：**C0（`std::macro` 只有 fvm 臂）`fvm_jit_entries=0`**、**C1（`std::macro jit::compile std::fvm`）`=1`**、**Rjit（`std::macro std::jit`）`=16`**，三档 `fvm_code_bytecodes` 都是 **2762**；C1 上那一行机器码证明是 **`JIT executed code for graph 'sample_features' (551 bytes, pc 119 length 38)`**——**图名就是 `sample_features` 本身**（没有被内联/特化改名）。

## 判据原文（C1 臂）

```
[INFO] <JIT> JIT executed code for graph 'sample_features' (551 bytes, pc 119 length 38):
```

**C0 臂对照（同一份程序、同一次读）**：

```
warning[SemanticDiag::TagHasNoReader]: The tag 'jit' is written, but none of the passes it names (jit::compile) is in the pipeline.
[INFO] <JIT> Entry graph '__root__' not in JIT cache, falling back to interpreter
```

⇒ **C0 上 `jit:exec` 是回退解释器**（`fvm_jit_entries=0`），**C1 上它拿到机器码**（`=1`）。这两行就是"不是静默回放"这句话的原文。

## `fvm_jit_entries` / `fvm_code_bytecodes`（`std::profile gc_stats=1` 打的那两行）

| 臂 | `fvm_code_bytecodes` | `fvm_jit_entries` |
|---|---|---|
| C0 `std::macro std::fvm` | 2762 | **0** |
| C1 `std::macro jit::compile std::fvm` | 2762 | **1** |
| Rjit `std::macro std::jit` | 2762 | **16** |

- 三档**字节码完全相同（2762）**：差别只在"谁被编成了机器码"，不是"跑了另一份程序"。
- Rjit 那 16 个图（各编一次，一次一行原文）：`sample_features`（551B）、`add_features`（613B）、`logits`（461B）、`train_loop`（549B）、`step`（277B）、`prelude::map<int>`（127B）、`prelude::to_array`（651B）、`prelude::to_array`、`vjp::seed_of<float>`（68B）、`transpose_of_split_of_jvp_of_logits_backward`（1954B）、`split_of_jvp_of_cross_entropy__first_with_as_param_forward`（842B）、`transpose_of_split_of_jvp_of_cross_entropy__first_with_as_param_backward`（558B）、`rulesets.transpose::ct_of_a_stated<f32, f32[...], f32[...]>`（2870B）、`rulesets.transpose::ct_of_b_stated<…>`（2534B）、`rulesets.transpose::spread_over<f32>`（125B）、`__g_768__`（380B）、`__g_771__`（516B）。

## 三段标量时间 + 训练段 + 评估段（Release 装、5 次中位）

`CAMEL_RQ2_STAGE=all`（四段一次跑完）、`steps=200 batch=100 lr=0.05`、数据 `G:\Temp\mnist\data`：

| 臂 | `read ms` | `scalar ms` | `features_ms` | `train ms` | `eval ms` |
|---|---|---|---|---|---|
| C0 | 466.7 | **612.8** | 218.2 | 333.3 | 35.8 |
| C1 | 473.8 | **622.0** | 236.8 | 348.7 | 34.2 |
| Rjit | 429.2 | **544.5** | 193.7 | 325.7 | 29.2 |

- 五次数各自的范围：C0 scalar 606.4–653.4、C1 576.3–756.4、Rjit 515.6–608.9（原值见 `mnist-three-arms-runs.csv`）。
- **三档算出的数完全相同**：`loss_first=2.5254541135158117`、`loss_last=1.5533243668060592`、`eval loss=1.6397361383201847`、`logits_sum=67917.35`——**机器码与解释器在这条程序上给出同一批数**。
- **C1 的标量段不比 C0 便宜**（622.0 对 612.8，差在抖动里）：这一档买到的是"`jit:exec` 有机器码"，**不是更快的标量段**；页里不把它写成加速。

## 装与窗口（两套装，分两处用）

| 用途 | 装 | sha256 前 16 | `build configuration` |
|---|---|---|---|
| **时间**（上表） | `Camel v0.2.50 (Build 1455a40851e2_promotion/130_1243_g80909fb4a7)` | `bin/camel.exe` **`62857516a8709799`**、`libs/libcamel.dll` `819ab0a8238e8b65` | **`Release`** |
| **计数**（`fvm_jit_entries`） | 同尖 `npm run profile` 产物（`build-info` 记 `80909fb4a7 (dirty: 1 file(s))`，同 `fingerprint 9ce9f50be52a`） | — | **`RelWithDebInfo`**（profile 构建） |

- 尖：**`80909fb4a7`** = `origin/integration` `ace369b0b826` + 本车道两笔读数页提交（`src/` 无改动，`fingerprint` 与 `ace369b0b826` 同源）。
- **决策者给的是宿主构建 `76f193ee03db59bb`**；本页的时间与计数都是**工作站自建**的两枚，**两套数不混**：宿主的只用来判"跑不跑、数对不对"。
- 窗口：`load` **63 % 起、35 % 收**（第一轮），第二窗 45–53 %；**非静窗**，两窗都记在 CSV 里。
- 机器码那行要 `-vv --log-include JIT`；`fvm_jit_entries` 要 `std::profile gc_stats=1`（`src/stdlib/std/profile/profile.cpp:135` → `mm::enableStatsReport` → `fastvm.cpp:971`）。

## 复现

```
# 时间（Release 装）
camel -vv --log-include JIT benchmarks/rq2/mnist/train.cml std::macro jit::compile std::fvm

# 计数（profile 装）
camel benchmarks/rq2/mnist/train.cml std::macro jit::compile std::profile gc_stats=1 std::fvm
```

- 环境：`CAMEL_RQ2_STAGE=all`、`CAMEL_RQ2_STEPS=200`、`CAMEL_RQ2_BATCH=100`、`CAMEL_RQ2_LR=0.05`、`CAMEL_RQ2_DATA=G:\Temp\mnist\data`、`CAMEL_RQ2_OUT=<fresh dir>`（**目录要先建**，否则 `save_npy` 报 "cannot open file for writing"）。
- 数据：`mnist-three-arms-runs.csv`（15 行原值）、`mnist-three-arms-medians.csv`（3 行中位）。

## 为什么不再改写法（三 `var` 形：在尖上量过，结论是不采用）

元组形与三 `var` 形（`lane/d1204-202-sample-features-vars @ 949a14e674` 那一版，用 `git show 949a14e674:benchmarks/rq2/mnist/train.cml` 取成临时文件、**没改尖上的树**）在同一枚装、同一窗口、各 3 轮中位：

| 形 | batch | C0 `features_ms` / `scalar ms` | C1 `features_ms` / `scalar ms` |
|---|---|---|---|
| 尖上元组形 | 100 | **181.0 / 518.8** | **188.5 / 510.1** |
| 三 `var` 形 | 128 | **2839.5 / 3222.0** | **3007.9 / 3370.0** |
| 三 `var` 形 | 100 | **2968.0 / 3397.5** | **2834.8 / 3152.0** |

- **改写的理由是元组态在旧装上贵**：旧装 `f555a` 上元组形 `alloc_young_mb=1202.1`、`features_ms=11178.4`。**这一版编译器已经把它修好**——尖上元组形 `alloc_young_mb=4.9`、`features_ms` **181.0 ms**，比改写版（2839–2968 ms）**低一个数量级**，所以**改写版不采用，程序保持尖上原样**。
- **换写法本身是 +2600 ms 量级**（181.0 → 2839.5），**与哪条臂无关**（C0、C1 都变慢）。另一条车道那组 3457.2→1383.3 的 **2.50× 在本机没有复现**，页里不写。

## C1 买到了什么：契约兑现，不是加速

- **买到的**：`JIT executed code for graph 'sample_features' (551 bytes, pc 119 length 38)`、`fvm_jit_entries` **0 → 1**（Rjit 16）、三档 `fvm_code_bytecodes` 同为 **2762**。
- **没买到的**：**标量段加速**——C1 `features_ms` **188.5** 对 C0 **181.0**；`scalar ms` 510.1 对 518.8。**页里不写"C1 更快"。**
- 四组裁定与上表用**同一枚装** `ac20eca092b56727`、`load` **29.3 → 22.6 %**、各 **3 轮中位**、**六组全 `EXIT=0`、无 `error[`**；`train ms` **279–357**、`eval ms` **27–41**，各组几乎不动 ⇒ 差全在标量段。