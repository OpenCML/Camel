# 四段训练程序（MNIST 规模）：设备档把 `scalar` 段抬到 23.6 s（44.8 倍），训练段只慢 1.57 倍

**`prelim-not-quiet`**：工作站，Release 装 `fc-fetch/out/latest`（`bin/camel` sha256 前 16 `8df31f87b8d2325e…`，
rev `f555af72e1`，`dirty=false`）；提交次数那节用 profile 装（`out/profile-f555a`，同 rev，`dirty=false`），
**只取计数不取时间**。亲和 `0x0FFF5555` + `High`，每跑前等 `load < 88 %` 且机器上没有别的 `camel`；
实采 `load` 见每张表下。

**程序与版本**：`benchmarks/rq2/mnist/train.cml`（枝 `lane/rq2-mnist-program`）。**四段读数取 `bd83e5f520`；
ONNX 那节与 §5.3 的自核取新程序 `cc590d8018`**——新程序只动三处（删掉 ONNX 单行那段、错误分支改成
打印后非零退出、`onnx_sum` 因此回到整集和），**四段与 §5 的静态图口径不变**。对照档用同枝 `train_gpu.cml`。**四段的定版数在定版尖上用这份程序重取（§2.2）；§2 那张 5 轮表是 `bd83e5f520` 上的旧数、保留作基线；§2.1 是一次 3 轮验证趟。**数据由同枝
`benchmarks/rq2/mnist/make_data.py` 生成（seed 20261130；程序自己不抽随机数），本窗用同一份数据目录。

## 1. 装置：四段、四档

四段各自一个独立进程，段序 `read → scalar → train → eval`，`CAMEL_RQ2_OUT` 每档独立目录；
每段自己 `time::timed` 并打印 `CAMEL_RQ2 <section> ms=<float>`：

```
CAMEL_RQ2_DATA=<数据> CAMEL_RQ2_OUT=<本档目录> CAMEL_RQ2_STEPS=200 CAMEL_RQ2_BATCH=128 \
CAMEL_RQ2_STAGE=<read|scalar|train|eval> camel --devices <cpu|0> benchmarks/rq2/mnist/train.cml <遍序列>
```

| 档 | 遍序列 | 设备 | 程序 |
|---|---|---|---|
| **C0** | `std::macro std::fvm` | `--devices cpu` | `train.cml` |
| **C1** | `std::macro jit::compile std::fvm` | `--devices cpu` | `train.cml` |
| **Rjit** | `std::macro std::jit` | `--devices cpu` | `train.cml` |
| **C2**（对照档） | `std::macro jit::compile tiles::compile std::fvm` | `--devices 0` | `train_gpu.cml` |

**C2 是另一支程序的对照档，不是“同一支程序的第四条腿”**：`train_gpu.cml` 与 `train.cml` 的导数写法不同——前者用 `autodiff` 的 `with_grad` 在调用点、后者用 `vjp` 库的一行宏链在顶层，另外还有 `#gpu` 与 `import` 的差别。读数的量级可以并排看，**但不与三档混算**。

**档位是程序侧判断，不是读数**：训练集 **40 000**、测试集 **60 000**——生成器实测 20 000/40 000/60 000 的
全流程各 **2.40 / 3.33 / 4.50 s**，取“整跑不超过 4 s 的最大档”；测试集按“单行 `onnx::run` 作固定项、
一行到整集的斜率作每样本项”的 5 % 判据算得区间 **56 000–66 000**，取上界（**判据输入取不到、档位按算式定**——
单行那一项在导出上喂不进去，程序侧已把单行那段删掉，见 §6.1；**档位 60 000 不改**）；`bytes per sample = 3136`。

## 2. 四段读数（ms，5 轮交替，中位 + 最小–最大；`load` 0–63 %）

| 档 | `read` | `scalar` | `train` | `eval` | 四段之和 | `train` 每步（÷200） |
|---|---|---|---|---|---|---|
| **C0** | 409.3 (336.9–691.1) | 526.45 (488.3–591.8) | **339.86** (301.0–376.2) | 35.29 (30.5–36.0) | 1302.91 | **1.6993 ms** |
| **C1** | 400.0 (341.2–638.3) | 540.57 (495.1–651.6) | 338.69 (303.5–363.6) | 33.9 (30.4–36.0) | 1299.68 | 1.6934 ms |
| **Rjit** | 356.01 (336.3–489.8) | 535.85 (516.7–627.9) | 366.33 (321.6–384.2) | 35.3 (32.4–36.6) | 1274.56 | 1.8317 ms |
| **C2（对照，非同一基）** | 368.98 (340.4–395.9) | **23589.28** (22626.1–26221.7) | 532.44 (519.8–590.1) | **317.75** (315.2–321.8) | **24891.96** | 2.6622 ms |

逐轮原值（左→右第 1…5 轮）：

| 档 · 段 | 5 次原值 |
|---|---|
| C0 read | 691.1 / 409.3 / 407.6 / 560.2 / 336.9 |
| C0 scalar | 488.3 / 526.5 / 511.6 / 569.3 / 591.8 |
| C0 train | 344.0 / 332.4 / 339.9 / 376.2 / 301.0 |
| C0 eval | 35.3 / 34.7 / 35.4 / 36.0 / 30.5 |
| C1 train | 363.6 / 355.2 / 312.6 / 338.7 / 303.5 |
| Rjit train | 384.2 / 374.1 / 339.1 / 366.3 / 321.6 |
| C2 scalar | 24328.7 / 23589.3 / 22751.4 / 22626.1 / 26221.7 |
| C2 train | 542.2 / 590.1 / 525.8 / 519.8 / 532.4 |
| C2 eval | 320.6 / 316.7 / 317.7 / 315.2 / 321.8 |

> **程序变更不影响这张表**：`cc590d8018` 只动 ONNX 段与退出码，**四段的代码路径未动**；
> 新程序的四段计时在 17:00 后的安静窗口重取，届时有变化另注。
### 2.1 验证趟：新程序上四段还跑得通（3 轮，`prelim-not-quiet`，**不是定版数**）

程序已换成 `cc590d8018`（同一枝，删掉 ONNX 单行段、错误分支改成打印后非零退出）；先做一趟**验证跑**，
只回答三件事：四段还跑得通、C2 那个「`scalar` 巨大」的形状还在不在、训练语义有没有被程序改动碰到。

| 档 | `read` | `scalar` | `train` | `eval` | 四段之和 |
|---|---|---|---|---|---|
| **C0** | 346.11 (341.43–381.54) | 496.92 (478.23–506.75) | **347.74** (309.98–349.94) | 35.51 (33.91–42.25) | **1226.28** |
| **C1** | 403.77 (339.03–509.28) | 549.33 (513.92–587.54) | 323.61 (321.28–355.64) | 42.02 (33.13–46.77) | **1318.73** |
| **Rjit** | 460.63 (432.10–514.32) | 502.66 (480.49–549.12) | 373.83 (341.47–405.21) | 33.24 (32.47–36.30) | **1370.36** |
| **C2（对照，非同一基）** | 388.33 (384.13–421.28) | **32648.74** (24493.93–36321.80) | 572.79 (562.62–601.32) | 331.06 (330.00–340.74) | **33940.92** |

- **48/48 段 `exit=0`**：新程序四段都跑得通，没有新崩。
- **C2 的 `scalar` 仍是那一档的高出量级**：C0 496.92 对 C2 32 648.74，**65.7 倍**（旧程序同口径是 526.45 对
  23 589.28，44.8 倍）。**两次都指向同一件事：逐样本的特征遍丢给设备档，`scalar` 跳一到两个数量级。**
  这一趟 C2 `scalar` 三轮散得很开（**24 493.93 / 36 321.80 / 32 648.74**），**且本趟不是安静窗**，
  **所以 65.7 只当形状、不当读数**。
- **程序改了、训练语义没动**：两档的 loss 两行与旧程序**逐位一致**——C0
  `loss_first=2.5254541135158117 / loss_last=1.548463569490683`，C2
  `loss_first=2.5254541135158117 / loss_last=1.548463566817333`（C2 末位仍是 `…333` 对 C0 的 `…683`）。
  删的是 ONNX 那段与错误兜底，**训练那一支一行没碰**。
- 逐段 `load`（%）：C0 10/17/3 · 31/29/4 · 21/15/9 · 28/29/11；C1 54/22/5 · 46/13/9 · 52/9/8 · 71/17/6；
  Rjit 46/14/7 · 49/44/9 · 52/26/18 · 40/20/7；C2 37/21/17 · **43/7/26** · 40/1/54 · 12/4/32。
  全程无别的 `camel`（runner 跑前等的）。装与 §2 同一枚：`fc-fetch/out/latest`，rev `f555af72e1`，`dirty=false`。

### 2.2 定版趟（**本节待填**）

定版数在定版尖上重取 **5 轮**，条件同 §2（绑核 `0x0FFF5555`、`High`、每段等 `load < 88 %` 且无别的 `camel`），
**用定版尖上的程序文件与同一枚 camel 装**；取到后填进本节，**与 §2.1 并列、不混、不相加**。
§2 那张 5 轮表是 `bd83e5f520` 上的旧数，保留作基线。

**三档彼此**：`C1 − C0`（`train`）= **−1.17 ms**（−0.3 %，区间 303.5–363.6 与 301.0–376.2 **重叠**）；
`Rjit − C0` = **+26.5 ms**（+7.8 %，区间同样重叠）。`read` 段的离散最大（C0 336.9–691.1，两倍），
`scalar` 与 `eval` 三档都在 495–652 与 30–36 内。**所以三档之间的差在噪声内；这一支程序上
`jit::compile` 与 `std::jit` 都没有可分辨的收益。**

## 3. `scalar` 段：`#jit` 逐样本的特征遍 + 全集的标准化

`scalar` 段分两半：前半是**一次一个样本**的 `#jit` 特征遍（每个样本的 mean/std/max，`features_ms`），
后半是训练集的逐特征 mean/std 与两半的标准化并写盘。把两半分开读：

| 档 | `features_ms` | `scalar ms` | 特征遍占比 |
|---|---|---|---|
| **C0**（三次连续跑，未门控） | 188.0 / 206.1 / 193.4 | 526.45（5 轮中位） | ≈ **37 %** |
| **C2**（一次） | **24828.3** | 25228.7 | **98.4 %** |

C2 的特征遍是 C0 的 **≈128 倍**（24.8 s 对 0.19 s）——这一段就是 C2 那个 23.6 s 的来源。
程序作者单次实测的 `features_ms` 是 C0 **307.0**、C2 **22908.5**（他只测一轮、未记窗口与 `load`），
**量级对得上，不作读数**。

## 4. C2 对照档：23.6 s 的 `scalar` 是从哪来的

| 段 | C0 | C2 | C2 / C0 |
|---|---|---|---|
| `read` | 409.3 | 368.98 | 0.90 |
| `scalar` | 526.45 | **23589.28** | **44.8** |
| `train` | 339.86 | 532.44 | 1.57 |
| `eval` | 35.29 | 317.75 | 9.00 |
| 四段之和 | 1302.91 | 24891.96 | **19.1** |

来源就是 §3 那一条：**这条程序的特征遍是一次一个样本的手工遍，设备档把它变成 40 000 次往返**，
于是同一段从 0.53 s 变成 23.6 s；`eval` 的 9 倍是同一类原因（前向一次过全集，但设备上的固定往返
比宿主贵）；**`train` 只慢 1.57 倍**——这一档的批量是 128，一次调用搬的是一批，所以没有被逐样本放大。
**这一列照实留在表里**：它正是“把逐样本的写法丢给设备流水”的代价证据，不是可以挪走的异常值。

**两档的 loss 前 7 位一致、末位不同**：C0 `loss_first=2.5254541135158117 / loss_last=1.548463569490683`，
C2 `loss_first=2.5254541135158117 / loss_last=1.548463566817333`——**不写“相同”**，写“前 7 位一致、末位不同”。

## 5. 宏链对照（本程序）——与 fig8 那份**并列**，不是同一支程序的两档

**并列的两份不是同一支程序**：fig8 那份是 `benchmarks/rq2/four_stage.cml`（**8749 B**，
sha256 `8beb8dcc3af823504217e8d52cd9227d1e13b2c2dbcce2e0c62ecce0c720078a`，引擎形；
它的四问见 `readings-1204/macro-chain` 一页）；本节的这份是 MNIST 规模的四段程序（`bd83e5f520`）。
**并列 = 同一套四问下的两份答案**；两组的图规模、每步时间、转置次数**不可相减、不可互相换算**。

### 5.1 绑定写法决定宏能不能在编译期展开（**这一张是判据，不是读数**）

| 绑定写法 | `graphs` | `nodes` | `opers` | `split_of_jvp_*_forward` | `*_backward` | `with_grad` 图 |
|---|---|---|---|---|---|---|
| `let step_cost = with_grad(cross_entropy)`（只有 `with_grad`） | 37 | 745 | 346 | 2 | 2 | 0 |
| `let cse_loss = …->opt::cse !! …` + `let step_cost = with_grad(cse_loss)`（**拆两行**） | 35 | 642 | 289 | **0** | **0** | **1** |
| `let step_cost = cross_entropy->opt::cse->with_grad !! with_grad(cross_entropy)`（**一行**） | 41 | 873 | 414 | **4** | **4** | 0 |

（三行是同一支程序只改绑定那一处的编译期对照；第三行的 873/414 是**没有**后来那次 ONNX 三次消费的版本，
本页正文用下面 5.2 的 **893/426**。）

**读法**：拆两行时 `with_grad` 的参数不再是函数常量，宏留到运行期，**静态图里一张 split 产物都没有、
多一张 `with_grad` 图**；一行写法把两侧各展开一次，**4 前向 + 4 反向 = 8 张 split 产物、没有 `with_grad` 图**。

### 5.2 静态图（`std::macro → std::stats → std::nop`，`bd83e5f520`）

```
camel --devices cpu benchmarks/rq2/mnist/train.cml std::macro std::stats std::nop
GRAPH_STATS {"graphs":41,"nodes":867,"edges":986,"opers":408,"direct_calls":34,"indirect_calls":7,
             "closures":14,"branches":24,"loops":1,"eaches":0,"bytes":35388, …}
```

（这组数是新程序 `cc590d8018` 的；旧程序 `bd83e5f520` 是 `41 / 893 / 1024 / 426`，**节点少 26、算子少 18**
就是删掉的那段 ONNX 单行：**三次 `timed` 与它们外面两个 `match`**——`graphs=41`、8 张 split、
`with_grad` 图 0 **都没变**。）

`graph_names` 里 **8 条 split 产物，逐条原样**：

```
split_of_jvp_of_cross_entropy__first_with_as_param_forward      ×2
split_of_jvp_of_logits_forward                                  ×2
split_of_jvp_of_cross_entropy__first_with_as_param_backward     ×2
split_of_jvp_of_logits_backward                                 ×2
```

（各两条是因为 `!!` 两侧各写了一次 `with_grad`。）**没有任何含 `with_grad` 的图。**

**这份程序里有没有转置族节点：有 1 个，`transforms:transpose`**——在 jgir 里是一张 16 节点的无名图
（`g39`）中的一个 OPER 节点；`graph_names` 的 8 条 split 图之外，静态图里**只此一个**转置算子。
**规模对照要连着说**：**静态图里这 1 个、运行期是每步 2 次共 400 次**（§5.4）——静态图里那 1 个
不是它运行期做的那 400 次里的“那一次”。
引擎侧那份（`train_gpu.cml`）在同一口径下是 **34 / 671 / 312，split 0+0，`with_grad` 图 0**：
**引擎侧的导数在静态图里根本不出现**——这两句并列，就是 C0 与 C2 对照的另一半。
（C2 再加 `tiles::compile` 后是 **43 / 809 / 378**，多出来的 9 图 / 138 节点 / 66 算子都是驻留块。）

### 5.3 同一行写法在引擎侧不成立（原文）

把 `train_gpu.cml` 的调用点写法改成顶层一行宏链再跑 `std::macro`，**宏拒**：

```
error[RuntimeDiag::MacroEvaluationFailed]: 'autodiff:with_grad' could not be evaluated by
  std::macro: RuntimeError: An error has occurred: autodiff: grad needs a function value.
   --> <prog>:92:42
help: Every argument of this macro call is a constant, so std::macro evaluates it ahead of time. …
```

`autodiff:with_grad` 吃的是**函数值**、不是遍管道，所以引擎侧只能用调用点写法
`let vg = with_grad(cross_entropy)<m>(xb, yb)`；`train_gpu.cml` 与 `train.cml` 因此差四处
（头注释、`import … from autodiff`、`#gpu`、顶层绑定 → 调用点）。**这就是并列里“两份答案不同”的根因，
不是同一支程序的一条腿出了错。**

### 5.4 运行期转置（`--trace transforms`，stdout 与 stderr 分开）

同一支程序、`train` 段、200 步、同一枚装：

| 流 | 行数 | `TRANSPOSE` | 去重 `graph=` | 去重 `function=` |
|---|---|---|---|---|
| `stdout` | 2（130 B） | **0** | 0 | 0 |
| `stderr` | 857 | **800** | **4** | **2** |

**每一步各做 2 次转置、200 步共 400 次，跨步之间没有复用**——`TRANSPOSE` 头行 **400 条**、每步 2 条
（`split_of_jvp_of_cross_entropy__first_with_as_param_backward` 与 `split_of_jvp_of_logits_backward` 各一次），
800 行里另有 **400 条紧随其后的 `TRANSPOSE op` 续行**，所以**行数是转置次数的两倍**。
**这直接否掉了“一次循环只付一次转置”的读法。**

**另有一处只报现象、不作解释**：4 个不同 `graph=` 不是均匀分布——**前 20 步用 `829`/`867`，
之后 180 步换成 `895`/`897`**（20 + 180 = 200），即**图标识在跑到第 20 步附近换过一次**；
`reuse`/`cache`/`once`/`commit` 在这 800 行里**都是 0 处**（`LAW_APPLIED` 出现 32 行）。为什么换、换的是什么，
**本页不解释**。

### 5.5 每步时间

`pass[std::fvm]` 的跨度 ÷ 200：**C0 `train` 339.86 ms → 1.6993 ms/步**（5 轮中位，**不加 trace**）。
带 `--trace transforms` 的同段是 540.31 ms → 2.7015 ms/步——**trace 自己更慢，这个数不当读数**。

**这句要连着说**：每跑是独立进程、段内含该跑的一次性工作，所以这**不是稳态每步**；
**比值里含两枚装各自的一次性工作，若两枚的一次性不同，比值不是纯稳态之比**。

### 5.6 提交次数（profile 装，`[commit-check-count]` **行数**口径）

| 档 | 行数 | 原样 |
|---|---|---|
| **C0** | **2** | `committed_graphs=233 before_graphs=229 encoded=5 asked=5` · `committed_graphs=41 before_graphs=39 encoded=5 asked=5` |
| **C1** | **3** | 上面两行 + `committed_graphs=41 before_graphs=41 encoded=6 asked=6` |
| **C2** | **2** | `committed_graphs=34 before_graphs=31 encoded=10 asked=10` · `committed_graphs=43 before_graphs=34 encoded=27 asked=27` |

口径同 L3 那一页：**次数是 `[commit-check-count]` 的行数，不是 `committed_graphs` 之和**。
**每行的 `encoded` 都等于 `asked`**（C0 5/5、5/5；C1 5/5、5/5、6/6；C2 10/10、27/27）——
即没有出现“要求提交、没有编码”的行，**行数就是成功提交的次数**；本页没有重试计数，故只写这一句。
**必须跑到 `std::fvm`**：`std::profile` 插在遍序列里、`std::fvm` 在最后，程序真跑完才有运行期提交；
换成 `std::nop` 会把运行期那几次去掉（L3 页上有 n4 从 7 掉到 1 的反例）。C2 的第二行
`committed_graphs=43` 与 §5.2 里加 `tiles::compile` 后的 43 张图对得上。

### 5.7 与 fig8 那份的对照：两种形态，不判优劣

| | fig8（`four_stage`，引擎形） | 本页（MNIST，`vjp` 宏形） |
|---|---|---|
| 静态图里的 split 产物 | **0** | **8**（4 前向 + 4 反向） |
| 静态图里的转置族节点 | **0** | **1**（`transforms:transpose`） |
| 运行期转置 | **0 行，两流都 0** | **400 次 = 每步 2 次**，800 行（含 400 条续行） |
| 运行期不同图 | 0 | 4 个 id（20/20/180/180） |

**只说“两种形态不同”，不下“哪个更省”的结论**——那要静态转置合入后才有可比性。

## 6. ONNX / C3：单行那段已从程序删掉，缺陷记录留在 §6.1

### 6.1 缺陷记录（`bd83e5f520` 上发生的事；程序侧已按决策者要求改）

**两条，都出在单行 `onnx::run` 那一段**：

1. **导出把模型输入形状锁死**成 `f32[60000,784]`（导出时喂的是整集 `x_std_test`），**一行喂不进去**；
   实测这次调用返回的原文是
   ```
   { kind: ExportUnsupported, message: onnx: model input 'input' is f32[60000,784],
     the argument is f32[1,784], location: <onnx::run> }
   ```
2. **程序把失败静默换成整集结果**（`case error e => zw`）。痕迹就在它自己的打印里：`onnx_sum` 印
   **136 240.12**，而整集 `sum(zw)` 是 **68120.0625**——**正好两倍**，因为 `sum(zw) + sum(z1)` 里 `z1`
   被换成了 `zw`。

**所以旧程序那 5 轮里的 `onnx_fixed_share`（0.447–0.649）不是固定开销占比**：分子是一次**失败调用**的
耗时，分母是一次成功整集调用的耗时。`onnx_one_ms` / `onnx_one_cold_ms` 同理是**失败调用**的耗时。
**这一列作废，不进任何结论。**

**程序侧已改（`cc590d8018`）**：**单行那段删除**；`onnx_share` 的三个错误分支与 `export_infer` 改成
`println(e)` + `return exit(1)`（**不再吞错**）。程序注释里的删掉理由原文：

```
There is no single-row run: the export fixes the batch to the input it was given, so the only array
the exported model accepts is the whole set.

Every branch that meets an error prints the error and ends the program with a non-zero code.
A benchmark that turned a failed run into a result would report the section's arithmetic as evidence
for a path that never ran.
```

**改后的自核**：C2 档导出被拒时**退出码 1**（不再是 0），打印仍是
`{ kind: ExportUnsupported, message: impure operator 'tiles:download_block' cannot be exported, location: <prog>:207:22 }`；
C0 档 `onnx_sum=68120.06`（= 整集和，不再是两倍）、`onnx_repeat_same=yes`。

### 6.2 `onnx::run` 与 `std::fvm` 一致到什么程度（两次，同一输入同一参数）

用**另一支比较程序**读同一份 `x_std_test.npy`、同一份 `params/*.npy`，前向按 `train.cml` 的 `logits`
原样重写（前向代码在两个程序版本里没有变）：一侧走宿主字节码（`std::fvm`），一侧把同一前向交给
`onnx::run`，逐元素比。

```
ONNX_VS_FVM max_abs_diff=2.622604370e-06 same=yes numel=600000
             sum_fvm=68120.062500 sum_onnx=68120.062500 build_ms=71.7312 onnx_ms=117.916
```

**读法**：600 000 个数里**最大绝对差 2.62e-06**；**不是逐位相同**，差在 f32 的最后几位；
两路的总和到小数点后 6 位一致（`68120.062500` 对 `68120.062500`）。**基准是同一装同一窗、
同一输入同一参数的宿主字节码输出**；另一次重跑 `max_abs_diff` 逐位重现 `2.622604370e-06`。
**不写“完全一致”**——写“**最大绝对差 2.62e-06、总和六位小数一致、非逐位相同**”。

### 6.3 新程序的 ONNX 读数（5 次，`load` 36–64 %）

| 量 | 五次 | 中位 |
|---|---|---|
| `onnx_build_ms` | 43.71 / 49.80 / 45.96 / 50.57 / 47.11 | **47.11** |
| `onnx_ms`（整 60 000 行） | 104.18 / 94.14 / 95.48 / 100.50 / 110.02 | **100.50** |
| `onnx_again_ms` | 92.34 / 90.57 / 87.67 / 106.43 / 103.06 | **92.34** |
| `onnx_repeat_same` | 五次都是 `yes` | — |
| `onnx_sum` | 五次都是 `68120.06`（整集和） | — |

**只有这三项是读数**（`build` / 整集一次 / 整集再来一次）；单行的两项与那个“份额”已随那段代码删除，
**本页不再有 `onnx_one_ms`、`onnx_one_cold_ms`、`onnx_fixed_share`**。

（另有一次 `load ≈ 130` 的形状读数 `62.8 / 273.5 / 235.8`——**只作形状、不当读数**（铁律 22）；
17:00 后安静窗口重取四段时，这三项一并重取。）

**C0 档导出成功**：`CAMEL_RQ2_EXPORT=<path>` 下 `eval` 段打印 `CAMEL_RQ2 eval exported=<path>`，产物 **814 479 B**；
**C2 档不支持导出**（`tiles:download_block` 不纯，原文见 §6.1），**所以 ONNX 那段只在 C0 档**。

### 6.4 梯度对 JAX：**未取到**

要求的是 `max|grad_lang − grad_jax|`。**本机取不到**：本机唯一一个 Python 环境
（`G:\DevEnvs\ml-cu130`）**没有 `jax`、也没有 `jaxlib`**，仓里的 `benchmarks/baselines/jax_runner.py`
依赖它；本道当时不许装包。**一个数都没有，所以页里不写任何差**——**不拿别的基准替代**
（拿 NumPy 解析梯度顶替会把“对 JAX 的差”偷换成“对解析梯度的差”，那是另一条读数）。

**C3 其余部分：`未取到`**（本页只取到 C0 档的导出、`onnx::run` 与 `std::fvm` 的一致性、以及上面这条“未取到”的原因，没有取 C3 的其它读数）。
## 7. 限制

- 非静窗：`load` 0–63 %（逐轮记在 CSV）。四段是程序自己的 `time::timed`，**不含进程启动**
  （`wall` 比段值多 0.4–0.9 s，CSV 里有 `wall_ms`，本页不引用）。
- 每格 5 轮，只给中位与最小–最大，不给区间；三档之间的差在区间重叠范围内。
- C2 是**另一支程序**（`train_gpu.cml`，导数写法与 `#gpu` 都与 `train.cml` 不同）的对照档，
  **不与三档混算**；它的 23.6 s `scalar` 照实保留。
- 程序作者的单次实测（C0 `read 507.1 / scalar 1462.3（features 307.0）/ train 1576.4 / eval 58.7`，
  全流程 5.50 s；C2 `scalar 25116.4（features 22908.5）/ train 811.6 / eval 663.8`）与本页的 5 轮中位**不同**：
  两次的**窗口、`load`、轮次**都不同，且他那一轮 `read`/`scalar` 明显更慢，**故两列不可比**；
  本页只拿它核对量级，不作读数。
- 宏链那一节的每步值与 §2 的表同源（不加 trace）；trace 跑的 2.7015 ms/步**不当读数**。
- §5.1 的三行是**编译期判据**（只改绑定一处），不是运行时读数。

## 8. 复跑

```
# 四段，每段一个进程；四档交替，每档 5 轮
CAMEL_RQ2_DATA=<数据目录> CAMEL_RQ2_OUT=<本档目录> CAMEL_RQ2_STEPS=200 CAMEL_RQ2_BATCH=128 \
CAMEL_RQ2_STAGE=<read|scalar|train|eval> camel --devices <cpu|0> benchmarks/rq2/mnist/train.cml <遍序列>

# 静态图与判据
camel --devices cpu benchmarks/rq2/mnist/train.cml std::macro std::stats std::nop
camel --devices 0   benchmarks/rq2/mnist/train_gpu.cml std::macro jit::compile tiles::compile std::stats std::nop

# 运行期转置（两流分开数）
camel --devices cpu --trace transforms benchmarks/rq2/mnist/train.cml std::macro std::fvm 1>out 2>err

# 提交次数（profile 装）
camel --devices cpu benchmarks/rq2/mnist/train.cml std::macro std::profile commit_check_counts=true std::fvm

# ONNX（只在 C0 档）
CAMEL_RQ2_ONNX=1 … camel --devices cpu benchmarks/rq2/mnist/train.cml std::macro std::fvm
CAMEL_RQ2_EXPORT=<path> … camel --devices cpu benchmarks/rq2/mnist/train.cml std::macro std::fvm
```



