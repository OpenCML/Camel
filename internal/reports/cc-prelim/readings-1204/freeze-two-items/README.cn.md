# 冻结树上两件：HotSpot 第二步上传 0 B、同步 0；库形 `train_gpu_lib.cml` 不再 `EXIT=1`

**一句话**：`557ebda413` 之后 HotSpot 的 C2 臂**第二步上传 0 B、同步 0**（读数与预期一致，**生效**）；`db6f24daf9` 之后 **`train_gpu_lib.cml` 在 C0/C2 两臂都 `EXIT=0`**，四段读数如下（本页用的是**自建 profile 装**：见下面的装）。

**装与窗**：尖 **`9c211cf5ec`**（含 `b6214999af`/`db6f24daf9`/`557ebda413` 三个修）、自建 **profile**（`npm run profile`，RelWithDebInfo，`CAMEL_PROFILE_BUILD=1`）`bin/camel.exe` sha256 前 16 **`0fd9d06182d682fb`**、`Camel v0.2.50 (Build 15c37d686ecd_promotion/130_1410_g9c211cf5ec)`、`dirty=false`；窗口 `load` **24.7 %**。**时间列来自 RelWithDebInfo，不与 Release 的数并排**；计数只有 profile 装会给。

## 1. HotSpot（`benchmarks/rq2/hotspot/hotspot.cml`，`steps=2 stats=true`，C2 臂）

```
camel --devices 0 benchmarks/rq2/hotspot/hotspot.cml --arg temperature=… --arg power=… \
  --arg steps=2 --arg stats=true --arg output=… \
  std::macro jit::compile tiles::compile std::profile report=true std::fvm
```

| 项 | 本窗（`557ebda413` 之后） | 旧页（修前） |
|---|---|---|
| `device kernels` | **14**（**7.00/步**，max 7） | 14（7/步） |
| `transfers per step` | **0.00（h→d 0 B，d→h 0 B，max 0 B）** | **1 064 976 B h→d/步** |
| `syncs per step` | **0.00（max 0）** | **9/步** |
| `wall per step` | **573.7 µs**（median=mean=min=max，1 步入统） | 1.62 ms |
| `operators per step` | 12 | 12 |
| `device compiles` | 1（78.15 ms） | — |
| `run` | 176.75 ms（含 78.15 ms 编译） | — |

- **判**：**第二步的上传与同步都是 0，与预期一致 ⇒ 修生效**；每步内核仍是 7（这本来就是 7）。
- `wall per step` 与旧页的 `1.62` **不同装**（旧的是 Release），**只作方向对照，不并排**。

## 2. `train_gpu_lib.cml` 四段（`STEPS=200`、`BATCH=100`、`LR=0.05`，`CAMEL_RQ2_STAGE=all`）

| 段 | C0（`--devices cpu`，`std::macro std::fvm`） | C2（`--devices 0`，`std::macro jit::compile tiles::compile std::fvm`） |
|---|---|---|
| `EXIT` | **0** | **0**（**不再 `EXIT=1`**） |
| `read` | 402.64 ms | 423.23 ms |
| `scalar` | 568.87 ms | 511.77 ms |
| `train` | 333.08 ms | **1271.01 ms** |
| `eval` | 28.24 ms | **188.40 ms** |

- 数值一致：`features_sum=(19994.816, 210326.3, 89885.805)` 两臂相同；`loss_first=2.5254541135158117` 两臂相同；`loss_last` C0 **1.5533243668060592** 对 C2 **1.553324371007677**（差 4.2e-9）；`eval loss` 1.6397361383 对 1.6397361430；`logits_sum` **67917.35** 对 **67917.336**。
- **判**：**判据达成——库形不再 `EXIT=1`，C0/C2 四段都取到**；C2 的 `train`/`eval` **更慢**（3.8× / 6.7×），照实写，不解释修法。

**Release 装的对照（同一尖、另一枚装）**：`bin/camel.exe` sha256 前 16 **`5f76e14489080e87`**（`npm run build`，Release），同一输入、`steps=2`、每臂 3 次，取 `--timeit 'std::fvm/1'` 的 `elapsed=` 中位：**C0 22.28 ms、C2 197.56 ms**。**这是"两次整步 + 一次性编译"的总时**（C2 里设备编译约 78 ms 占大头），**不是每步值**，所以**不替换上面的每步读数**，只作"两臂谁慢"的方向对照：**C2 慢约 8.9 倍**。

## 3. 没做的

- **TILES-1 新程序对 PyTorch CUDA**（表 3 GPU 行）：**未取**——`benchmarks/e16gpu/c2_cuda.py` 要先用 `showcase/c2-mlp-mnist/make_data.py` 备标准规模的数据、再跑交替对，本班次停手前不够跑完；**不用旧 TILES-1 数冒充**，留待补。
- `train_gpu_lib` 的 C2 计数（内核/同步/字节）：本页只报四段与 `EXIT`，**计数未取**（`stage=all` 这套跑的 `report=true` 没开）。

## 复跑

```
# HotSpot C2（计数要 profile 装）
camel --devices 0 benchmarks/rq2/hotspot/hotspot.cml --arg temperature=<t.npy> --arg power=<p.npy> \
  --arg steps=2 --arg stats=true --arg output=<o.npy> \
  std::macro jit::compile tiles::compile std::profile report=true std::fvm

# 库形四段
CAMEL_RQ2_STAGE=all CAMEL_RQ2_STEPS=200 CAMEL_RQ2_BATCH=100 CAMEL_RQ2_LR=0.05 \
CAMEL_RQ2_DATA=G:\Temp\mnist\data CAMEL_RQ2_OUT=<新目录> camel --devices 0 benchmarks/rq2/mnist/train_gpu_lib.cml \
  std::macro jit::compile tiles::compile std::fvm
```