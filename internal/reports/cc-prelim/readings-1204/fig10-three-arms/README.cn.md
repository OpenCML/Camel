# 图 10 训练段的三档：C1 比 C0 快 2.50×，`sample_features` 真的在跑机器码

本页是图 10 定版要的那张表与它的两句判据。与 `readings-1204/fig10-mnist-scalar/` 并列读：那一页记的是
**`jit::compile` 还没把图交给编译后端时**的状态（"改写发生了、执行没走通"）；本页记的是**契约恢复之后**、
在**本机测量线上本机构建的装**上重新取的数——同一条臂，结论从"没跑机器码"变成"跑了"。

## 0. 读的是什么

- 程序：`benchmarks/rq2/mnist/train.cml`，标量段由 `CAMEL_RQ2_STAGE=scalar` 选；本枝只改这一个文件（+26/−11），
  把每样本的特征从算子版（`take` + `reshape` + `sum` + `max` + 居中）改成**三个 `var` 计数器一遍扫完**，`#jit` 留在函数上。
- 装：本机 `npm run build` 出的 Release，rev **`949a14e674b542d599b0fb197610cc90e5f6c380`**（装 sha 前 16 **`949a14e674b542d5`**），
  footprint `1455a40851e2_promotion/130_1242_g949a14e674`；基/尖 `3320f409b8`（`jit:exec` 契约那笔 `ace369b0b826` 是它的祖先）。
- 口径：工作站测量线，绑核 `0x0FFF5555`、Priority **High**、电源方案 **高性能**，**各 5 轮取中位**（每轮一个独立进程），
  窗口 load **48.3% → 62%**。窗口不算静：**绝对值随负载偏高，比值可用**。

## 1. 三档

| 臂 | `features_ms` 中位（5 轮） | 对 C0 | `scalar ms`（四段里的标量段） | `train ms` | `eval ms` |
|---|---|---|---|---|---|
| **C0** `std::fvm` | **3457.2** | 1.00× | 4417.1 | 368.8 | 32.8 |
| **C1** `std::macro jit::compile std::fvm` | **1383.3** | **2.50×** | 2050.8 | 374.1 | 32.0 |
| **Rjit** `std::jit` | **1296.2** | **2.67×** | — | — | — |

各轮原值：C0 `3457.2 / 3475.8 / 3214.1 / 3247.6 / 3476.8`；C1 `1376.3 / 1416.6 / 1383.3 / 1348.8 / 1499.7`；
Rjit `1387.3 / 1220.3 / 1238.6 / 1296.2 / 1326.4`（见 `c1-jit-machine-code.txt` §3）。

**一句要写清的口径**：**Rjit 臂只取了标量单段**（五轮中位 1296.2 ms），**四段未单跑**，表里的 `—` 是"没取"，
不是 0、也不是漏项。四段的 `scalar ms` / `train ms` / `eval ms` 两列来自 C0 与 C1 各**一次**四段全跑（`CAMEL_RQ2_STAGE=all`），
不是五轮中位，页里不要写成"中位"。

## 2. 机器码：`sample_features` 在执行机器码

C1 臂，`camel -vv --log-include JIT <programme> std::macro jit::compile std::fvm`：

```
[INFO] <JIT> JIT executed code for graph 'sample_features' (1246 bytes, pc 119 length 56):
```

同臂的 `std::profile gc_stats=1 … std::macro jit::compile std::fvm` 打印 `fvm_code_bytecodes=2774`、**`fvm_jit_entries=1`**；
C0 臂同命令打印 **`fvm_jit_entries=0`**。⇒ **`sample_features` 的图确实被编译并执行（1246 字节），入口计数由 0 变 1。**
（十六进制字节码前十六行见 `c1-jit-machine-code.txt` §1。）

## 3. 四段与数值：没变

C0：`read 491.1` / `scalar 4417.1`（其中 `features` 3956.3）/ `train 368.8` / `eval 32.8`
C1：`read 516.5` / `scalar 2050.8`（其中 `features` 1537.0）/ `train 374.1` / `eval 32.0`

两臂、以及与本枝之前的所有版本，逐位相同：

```
features_sum=(19994.822, 210326.3, 89885.805)
loss_first=2.5254541135158117   loss_last=1.548463569490683
eval loss=1.6348611985954384    logits_sum=68120.06
```

## 4. 为什么改写法：元组状态 vs 三个 `var`

| 同一支程序的标量特征段 | 旧写法（元组状态） | 新写法（三个 `var`） |
|---|---|---|
| `features_ms` | **11178.4** | **3457.2** |
| `alloc_young_mb` | **1202.1** | **4.9** |

旧行取自 `f555af72e1` 装、与旧写法**同窗口**的对照；新写法在**同一枚 `f555af72e1`、同一窗口**上是 **4433.7**，
所以**同装同窗口的新旧比是 2.52×**，`alloc_young_mb` 1202.1 → 4.9（245×）。
**本页 §1 的 3457.2 是本页自己那枚装上的数，不要与 2.52× 混算**：页里两处都标来源即可。

这一行是页里"为什么改写法"的答案：**慢的不是算术，是每轮新造一个元组**——三个 f32 只有 12 B，却花了 ≈38 B/轮
（31.36 M 轮 ⇒ 1202.1 MB），换成三个名字后是 0.16 B/轮。

## 5. 哪些数能当性能数，哪些只作旁证

- **可作性能数**：§1 的 C0 3457.2 / C1 1383.3 / Rjit 1296.2 ms（5 轮中位）、**C1 2.50×、Rjit 2.67×**、
  C0 与 C1 的 `scalar ms`、`train ms`、`eval ms`、`alloc_young_mb=4.9`、`GRAPH_STATS`（本页这枚装上：
  `graphs=50 nodes=1248 edges=1497 opers=612 loops=2 bytes=51756`）。全部来自本机构建装、工作站测量线、绑核/High/高性能、
  各 5 轮中位、记了 load。
- **只作"能跑、数对"的旁证**：`f555af72e1`（`features_ms` 3268.6、`alloc_young_mb` 4.9、图 `41-899-1026-419`）与
  `fbf7d977b6`（3901.4 / 3849.2 / 1412.0、图 `50-1248-1497-612`）——**这两枚是宿主出的装，时间不是性能数**；
  它们只证明"程序能跑、数对"。**图数不跨装并列**：`41-899-1026-419` 与 `50-1248-1497-612` 的差是**编译器侧隔了一批合并**，
  不是程序改了。跨装唯一可并列的是数值四行（上 §3）与 `alloc_young_mb=4.9`。

## 6. 复现命令

```
camel <programme> std::fvm                                                  # C0
camel <programme> std::macro jit::compile std::fvm                          # C1
camel <programme> std::jit                                                  # Rjit
camel -vv --log-include JIT <programme> std::macro jit::compile std::fvm    # 机器码那一行
camel <programme> std::profile gc_stats=1 hints=false report=false std::macro jit::compile std::fvm   # fvm_jit_entries
CAMEL_RQ2_STAGE=all CAMEL_RQ2_STEPS=200 CAMEL_RQ2_BATCH=128 camel <programme> std::fvm               # 四段
camel <programme> std::macro std::stats std::nop                            # GRAPH_STATS
```

数据由 `CAMEL_RQ2_DATA` 指向：训练 40000、测试 60000、784 特征、10 类、batch 128、200 步、seed 20261130。