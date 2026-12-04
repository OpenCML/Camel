# RQ1-M10 重读：MNIST 尺度上的宏链，转置图在宏时刻建好，循环里 0 次转置

**一句话**：在尖 `9c2d5f35a7`（含 B 与 F1 修复）上重跑 MNIST 程序的宏链，**`TRANSPOSE` 只剩 4 行、全在 staging 阶段，200 步循环里一次转置都没有**；旧读数是每一步 2 次、共 400 次（stderr 800 行）。这条与 `READINGS-LIST` 队列 #6 的预期一致。

## 0. 身份

| 项 | 值 |
|---|---|
| 树/分支 | `D:\Projects\Camel-wt\cond-262`，`lane/d1204-208-numeric-readings` |
| 尖 | `a4cc158c02b5afa17533d6e0be71dfee5c644f91`（基 = `9c2d5f35a7` = `origin/integration`，本支只多 2 个读数页提交，无源码差异） |
| 构建机 | `tangshan88`，`/home/zjwei/camel-work/cond-262/out/latest` |
| 装 | sha256 前 16 **`3055838cbbb6`**；`build-info.json`：**`"config": "Release"`**、`revision a4cc158c02…`、`builtAt 2026-12-04T15:37:47+08:00` |
| 构建 | `-Plan test/plans/smoke/core.plan.toml -Tier fast -Build release -Jobs 2` → `total: 3, pass: 3, fail: 0`（外层 exit 1 仅 `check-doc-links`） |
| 数据 | `benchmarks/rq2/mnist/make_data.py`（构建机上跑，`seed 20261130, train 40000, test 60000`，8 个 `.npy`） |
| 程序 | `benchmarks/rq2/mnist/train.cml`，`CAMEL_RQ2_STEPS=200`、`CAMEL_RQ2_BATCH=128`、`CAMEL_RQ2_STAGE` 不设（`all`） |

## 1. 运行期转置：0

```
CAMEL_RQ2_DATA=$tree/benchmarks/artifacts/rq2/mnist CAMEL_RQ2_OUT=/tmp/m10reread-out \
CAMEL_RQ2_STEPS=200 CAMEL_RQ2_BATCH=128 \
  camel --devices cpu --trace transforms benchmarks/rq2/mnist/train.cml std::macro std::fvm
EXIT=0
```

| 流 | 行数 | `TRANSPOSE` | 去重 `graph=` | 去重 `function=` |
|---|---|---|---|---|
| `stdout` | 8 | **0** | 0 | 0 |
| `stderr` | 60 | **4** | **4**（`835`/`873`/`908`/`910`） | **2** |

四行原文（都在 `REINTERP`/`LAW_APPLIED` 的 staging 段里，程序开始训练之前）：

```
TRANSPOSE function=split_of_jvp_of_cross_entropy__first_with_as_param_backward graph=835 type=(float) => (Net, f32[...], f32[...]) nodes=18 arms=0 rhs=dtod_t,sum_stated_t,mul_stated_t
TRANSPOSE function=split_of_jvp_of_logits_backward graph=873 type=(f32[...]) => (f32[...], Net) nodes=63 arms=0 rhs=add_stated_t,matmul_stated_t,mul_stated_t
TRANSPOSE function=split_of_jvp_of_cross_entropy__first_with_as_param_backward graph=908 type=(float) => (Net, f32[...], f32[...]) nodes=18 arms=0 rhs=dtod_t,sum_stated_t,mul_stated_t
TRANSPOSE function=split_of_jvp_of_logits_backward graph=910 type=(f32[...]) => (f32[...], Net) nodes=63 arms=0 rhs=add_stated_t,matmul_stated_t,mul_stated_t
```

**2 臂 × 2 图 = 4 次**（`!!` 两侧各写了一次 `with_grad`，见静态图里各两张 split 产物），每次只做一次，**没有每步重复**。stderr 60 行里除了这 4 行还有 `LAW_APPLIED` 32 行、`REINTERP` 20 行、1 条既有 `jit` 标签 warning —— 与"800 行"的旧读数完全不是一个量级。

**与旧读数的对照**（旧：同一支程序、`std::macro std::fvm` 的库形态、`readings-1204/mnist-training/mnist-transposes.csv`）：

| | 旧（B 之前） | 本页（含 B） |
|---|---|---|
| stderr `TRANSPOSE` 行 | **800**（400 次 + 400 条 `TRANSPOSE op` 续行） | **4** |
| 每步转置次数 | 2（共 400 次 / 200 步） | **0**（4 次全在 staging） |
| 去重 `graph=` | 4（前 20 步 `829`/`867`，之后 `895`/`897`） | 4（`835`/`873`/`908`/`910`） |
| 去重 `function=` | 2 | 2（同两个反向半） |

## 2. 静态图：转置图现在在宏时刻就存在

```
camel --devices cpu benchmarks/rq2/mnist/train.cml std::macro std::stats std::nop
GRAPH_STATS {"graphs":50,"nodes":1216,"edges":1457,"opers":601,"direct_calls":48,"indirect_calls":7,
             "closures":19,"branches":52,"loops":1,"eaches":0,"bytes":50508, …}
```

`graph_names` 里**四张转置图**（正是上面 staging 的四个 `graph=`）：

```
transpose_of_split_of_jvp_of_logits_backward                             ×2
transpose_of_split_of_jvp_of_cross_entropy__first_with_as_param_backward  ×2
```

对照旧读数（`cc590d8018`，B 之前）：`41 / 867 / 986 / 408`，静态图里**只有 1 个 `transforms:transpose` 算子**（jgir 里一张 16 节点的无名图），运行期才现转。现在 **50 / 1216 / 1457 / 601**，多出来的 9 张图 / 349 节点里，主要就是这 4 张转置图与它们的算子。**"转置图在宏时刻建好"这条从图名上直接看得见。**

## 3. 程序本身跑了

```
CAMEL_RQ2 read train=40000 test=60000 features=784 classes=10 w1=200704 w2=2560
CAMEL_RQ2 train steps=200 batch=128 lr=0.05 loss_first=2.5254541135158117 loss_last=1.548463569490683
CAMEL_RQ2 eval samples=60000 classes=10 loss=1.6348611985954384 logits_sum=68120.06
```

## 4. 限制

1. **时间不采信**：stdout 里带着 `read ms=438.96`、`scalar ms=1568.69`、`train ms=997.73`、`eval ms=44.89`，但构建机上同时有别车道的活，非安静宿主 ⇒ 本页**不引这些数**，只引转置行数与静态计数。
2. 程序带的 `jit` 标签 warning 是尖上既有现象（`The tag 'jit' is written, but none of the passes it names (jit::compile) is in the pipeline.`），与本条无关。
3. 数据在构建机上生成（仓库不存 `.npy`），`CAMEL_RQ2_OUT` 用 `/tmp` 下的临时目录，没有写回仓库。
4. 本页**只重读了宏链的转置腿**；旧页 `readings-1204/macro-chain/` 与 `mnist-training/` 的其余数（step 时间、图规模对比）不在本条范围内，未改。

## 5. 文件

| 文件 | 内容 |
|---|---|
| `m10-reread.stdout.txt` | 8 行 stdout 原文（含 `train steps=200 …`） |
| `m10-reread.stderr.txt` | 60 行 stderr 原文（含 4 行 `TRANSPOSE`、32 行 `LAW_APPLIED`、20 行 `REINTERP`） |
| `rq1-m10-reread.meta.json` | 本页元数据 |