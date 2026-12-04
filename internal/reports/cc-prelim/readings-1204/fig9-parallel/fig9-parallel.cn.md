# 图 9：M9 的 3.85 倍、C1 的并行拿不到手、以及 8→16 线程慢在哪、C4 的 t=4 低谷

**`prelim-not-quiet`**：工作站，Release 装 `fc-fetch/out/latest`（`bin/camel` sha256 前 16 `8df31f87b8d2325e…`，
rev `f555af72e1`，`dirty=false`）；`PyTorch 2.14.1+cu130`（`G:\DevEnvs\ml-cu130\Scripts\python.exe`）。
亲和 `0x0FFF5555` + `High`；实采 `load` 在每张表下写明。本页两块：(a) M9 的 PyTorch/Lang 同基读数，
(b) C1 的并行扩展、8→16 线程为何变慢、C4 的 t=4 低谷。

## 1. (a) M9：两边计的本来就是同一段，3.85×

### 1.1 两边的计时段，原文

PyTorch（`benchmarks/cc/paper-data/mlp-e-size.pytorch.py`）：`train_ns` 的起止就在 8000 步循环的前后两行——

```python
start = time.perf_counter_ns()
for i in range(STEPS):
    ...
nanoseconds = time.perf_counter_ns() - start
```

它的模块说明写的是：`times the same segment -- all 8000 steps with forward, backward and the parameter update inside, everything else outside`。
**不含 `import torch`、进程启动、张量构造**（eager 模式，也没有编译段）。

Lang（`benchmarks/cc/paper-data/mlp-e-size.cml`）：一次 `time::timed` 框住全部 8000 步—

```camel
timed(func (steps: int) => (float, float) {
    run(m, x, 0, steps, rate, 0.0, 0.0)
}, total)
```

说明写的是 `one time::timed call around all 8000 steps: forward, backward and the parameter update`。
**同样不含进程启动**。

所以“PyTorch 那 1.31 s 是不是含冷启动”这个问题在**脚本层面可以排除**：两边都以“8000 步循环”为起止，
**本来就是同基**，不需要为同基再重读一遍。

### 1.2 同一窗口的 n=32 读数（秒，3 次中位，`load` 12–51 %）

| 侧 | 时基 | 三次 | 中位 |
|---|---|---|---|
| Lang `std::fvm` | 程序自己的 `time::timed` | 0.326 / 0.356 / 0.300 | **0.326** |
| Lang `std::nvm` | 同上 | 0.340 / 0.336 / 0.334 | 0.336 |
| Lang `std::jit` | 同上 | 0.312 / 0.305 / 0.300 | 0.305 |
| PyTorch eager | 循环前后的 `perf_counter_ns` | 1.353 / 1.256 / 1.257 | **1.257** |

**`PyTorch / Lang(std::fvm) = 1.257 / 0.326 = 3.85×`**（Lang 三种后端里取最快的也还是 3.85 起）。
旧的一对 **1.31 s / 0.32 s** 被复现（0.32 → 0.326、1.31 → 1.257），差在 4 % 以内。

### 1.3 “按进程墙钟会多算多少”（**不是读数，是口径说明**）

同一批运行里也记了进程墙钟：

| 侧 | `train_ns` | 进程墙钟 | 差值（启动 + 解释器 + 导入） |
|---|---|---|---|
| Lang `std::fvm` | 0.326 s | 0.344–0.410 s | **0.018–0.084 s** |
| PyTorch eager | 1.257 s | 2.695–2.966 s | **1.44–1.71 s** |

也就是说：**若按进程墙钟比，PyTorch 会多背约 1.5 s 的 `import torch` 与解释器启动，比值会从 3.85 掉到约 7.9**。
两侧的 `train_ns` 才是同基的那个数，本页的 3.85 只在这个口径下成立。

## 2. (b) C1 Monte Carlo：串行与并行的形状，原文

程序（`benchmarks/rq1/matrix/c1_monte_carlo.cml`）自己把形状写清了：

- 流之间：`The "streams" streams are a comprehension over keys split from one key ("fold(k, s)" is the s-th derived key), so every stream has its own random numbers and no stream waits for another`
- 流内：`A draw is the pair of floats of two keys folded from the stream's key, so the m draws of a stream are independent too`
- `benchmarks/parallel/cases/monte_carlo.cml` 那份写得更直白：`The streams are a comprehension (nothing orders one against another); the draws inside one stream are a loop (each draw depends on the previous one).`

**串行/并行 = 8 个流（`EACH` 体，各自一条 key，没有共享 RNG 状态）／每个流内部是一条依赖前一次的 LCG 循环。**
这条形状本身**适合并行**：8 个独立单元，没有共享状态、没有顺序依赖。

### 2.1 但并行拿不到手（`streams=8 m=4000`，ms，3 次中位，`load` 6–41 %）

| 腿 | 中位 | 对 `fvm -t1` |
|---|---|---|
| `fvm -t1` | **181**（180.7 / 181 / 205.0） | 1.00 |
| `prl -t1` | 264.5（240.5 / 264.5 / 279.0） | **0.68** |
| `prl -t2` | 213.3 | 0.85 |
| `prl -t4` | 191.9 | 0.94 |
| `prl -t8` | 219.8 | **0.82** |
| `prl -t16` | 232.1 | **0.78** |

旧页（`readings-1204/prl-threads`，两个窗口）在同一程序上读到的是 `prl -t1` **0.68 / 0.63**、
`-t8` **0.79 / 1.32**、`-t16` **0.63 / 1.07**——**同一个量级、同一个方向**，本页的 0.68/0.82/0.78 落在它的区间里。

### 2.2 不是“调度开销吃掉了收益”

把每个流的工作量放大 10 倍（`m=40000`，ms，3 次中位）：

| 腿 | m=4000 | m=40000 | 对同窗 `fvm -t1`（m=40000） |
|---|---|---|---|
| `fvm -t1` | 182.1 | 1187.3 | 1.00 |
| `prl -t1` | 248.0 | 1737.8 | 0.68 |
| `prl -t8` | 207.3 | 1406.5 | **0.84** |
| `prl -t16` | 222.1 | 1629.6 | 0.73 |

工作放大 10 倍到 1.2 s 的规模，`-t8` 仍然 0.84——**所以“单元太小、启动开销吃掉收益”这条解释不成立**。

### 2.3 也不是“根本没并行”：CPU 账说明相反

`m=40000`，进程 CPU 时间（`TotalProcessorTime`）对墙钟：

| 腿 | 墙钟 | CPU | **CPU / 墙钟** |
|---|---|---|---|
| `fvm -t1` | 1177.2 ms | 1140.6 ms | **0.97** |
| `prl -t1` | 1753.6 ms | 1734.4 ms | 0.99 |
| `prl -t8` | 1472.3 ms | **10578.1 ms** | **7.18** |
| `prl -t16` | 1586.0 ms | **18140.6 ms** | **11.44** |

**`prl -t8` 的确有约 7 个核在忙**（CPU 是 `fvm` 的 **9.3 倍**），但墙钟没降——**多出来的核在忙，活没分成 8 份**。
是“自旋等锁”还是“同一份活被重算”，这一次没有证到；**本页只报现象与 CPU/墙钟这两个数，不点名机制**。

所以 (b) 这一问的判据是：**程序形状不是限制（8 个独立流、无共享 RNG），也不是单元太小；限制在 `prl`
把这条推导式分下去之后的执行里——7 个核在忙，墙钟 0.82–0.84 倍。**

## 3. 8 → 16 线程为什么更慢：核号证据

### 3.1 掩码 `0x0FFF5555` 解出的是什么

`0x0FFF5555` = `0x00005555 | 0x0FFF0000`：低半 `0x5555` 置位的是**逻辑 0、2、4、6、8、10、12、14**
——8 个 P 核（每核只留一个线程，SMT 兄弟 1、3、…、15 不在掩码里）；高半 `0x0FFF0000` 置位的是
**逻辑 16–27**——12 个 E 核。全掩码 20 个逻辑处理器。**`-t16` 的第 9–16 个 worker 只能落在 16–27 上。**

### 3.2 同一程序、同一宽度，只换掩码（C1 `m=4000`，ms，3 次中位，`load` 11–43 %）

| 掩码 | 腿 | 三次 | 中位 |
|---|---|---|---|
| **`0x5555`（只有 8 个 P 核）** | `prl -t8` | 196.8 / 202.1 / 202.3 | **202.1** |
| `0x5555`（只有 8 个 P 核） | `prl -t16` | 225.8 / 205.1 / 201.8 | **205.1** |
| **`0x0FFF0000`（只有 12 个 E 核）** | `prl -t8` | 286.3 / 273.8 / 282.6 | **282.6** |
| `0x0FFF0000`（只有 12 个 E 核） | `prl -t4` | 293.9 / 300.5 / 307.9 | 300.5 |

**同样 8 个 worker：P 核 202.1 ms，E 核 282.6 ms——E 核慢 1.40×。**
而 **P 核上 `-t16` 与 `-t8` 持平（205.1 对 202.1）**：多加 8 个 worker **本身**不贵，
贵的是它们落在 E 核上。

### 3.3 结论

**8→16 变慢（219.8 → 232.1 ms，+5.6 %；CPU/墙钟 7.18 → 11.44）的核号证据 = 逻辑 16–27 那 12 个 E 核**：
第 9–16 个 worker 只能去那里，而那里每个 worker 只有 P 核 0.71 倍的吞吐（1/1.40）。
**这不是“线程多了就慢”的一般现象**——把同样的 16 个 worker 都压在 8 个 P 核上，墙钟与 8 个 worker 持平。


## 4. C4 的 t=4 低谷：不是"4 特殊"，是分裂深度上限在 `workers` 不是 2 的幂时并档

`benchmarks/parallel/cases/fib.cml`，ms，3 次中位（`load` 3–35 %）：

| 腿 | 三次 | 中位 | 对 `fvm -t1` |
|---|---|---|---|
| `fvm -t1` | 145.8 / 189.8 / 137.1 | 145.8 | 1.00 |
| `prl -t1` | 131.8 / 126.1 / 128.7 | **128.7** | 1.13 |
| `prl -t2` | 123.1 / 132.6 / 123.8 | 123.8 | 1.18 |
| **`prl -t4`** | **198.7 / 227.1 / 255.8** | **227.1** | **0.64** |
| `prl -t8` | 131.8 / 144.3 / 124.6 | 131.8 | 1.10 |
| `prl -t16` | 126.9 / 123.5 / 127.0 | 126.9 | 1.15 |

**t=4 比 t=1 慢 1.76×，三次一致**；旧页（`prl-threads`）在两个窗口读到 219.7 / 406.1 对 99.9 / 186.9（1.8–2.2×），
同一现象。

### 4.1 根因：分裂深度上限的取整在 `workers` 非 2 的幂处把两档并成一档

`src/stdlib/std/prl/taskflow.cpp:1659-1668` 里上限是这么取的：

```cpp
const size_t workers = executor_.num_workers();
uint32_t ceiling = 0;
if (workers > 1) {
    ceiling = 2;
    for (size_t lanes = 2; lanes < workers; lanes <<= 1) ++ceiling;
}
forkDepthCeiling_ = ceiling;
```

也就是 `ceiling = 2 + floor(log2 workers)`（`workers > 1`）。`lanes` 每翻一倍加一级，所以**没有"恰好等于 workers"这一档**：

| workers | ceiling |
|---|---|
| 1 | 0（不分叉） |
| 2 | 2 |
| **3** | **3** |
| **4** | **3** |
| 5–8 | 4 |
| 9–16 | 5 |

**t=3 与 t=4 拿到同一个上限 3**。上一节的扫描点只有 1 / 2 / 4 / 8 / 16，所以在那个扫描里**只有 t=4 看见坑**——t=3 根本没被扫。

### 4.2 补扫 t=1..8：修前 t=3 与 t=4 是同一个坑，修后高台消失

同一程序、同一窗口、3 次中位（`load` 3–35 %）。**两行是同一张表的两次读数**：修前是并档还在的样子，修后是"被拒的 offer 让 subtree 收起 hook"进了尖之后（尖 `61ab0b6105`）重读的样子。

| t | 修前中位 (ms) | 修后中位 (ms) | `fork_ceiling`（4.1 的公式） | `offered` 修前 | `offered` 修后 |
|---|---|---|---|---|---|
| 1 | 132.1 | 144.2 | 0 | 0 | 0 |
| 2 | 126.1 | **133.0** | 2 | 1 | 1 |
| **3** | **233.5** | 134.2 | **3** | **2692537** | **4** |
| **4** | **230.4** | **133.0** | **3** | **2692537** | **11** |
| 5 | 175.2 | 137.2 | 4 | 15 | 15 |
| 6 | 196.3 | 126.2 | 4 | 15 | 15 |
| 7 | 134.2 | 134.3 | 4 | 15 | 15 |
| 8 | 149.4 | 139.4 | 4 | 17 | 17 |

- **修前：t=3 与 t=4 的 `offered` 是同一个数 `2692537`**（两档并档、分叉深度也一样），墙钟也落在同一处（233.5 / 230.4）；t=5–7 的 `offered` 掉到 15、t=8 是 17 ⇒ **"只有 t=4 掉下去"其实是"只有 t=3 和 t=4 在同一个档上"**。
- **修后：`offered` 从 269 万掉到 4（t=3）和 11（t=4）**，墙钟从 233.5 / 230.4 回到 134.2 / 133.0 —— **高台整段消失**，八个点落在 126.2–144.2 ms 这一带。
- **判据写成这一条（不逐点单调）**：`t=4 ≥ t=2`（133.0 对 133.0）**且高台消失**。八点本身**不要求随 t 单调**——t=5 的 137.2 高于 t=2 的 133.0、t=8 的 139.4 高于 t=7 的 134.3，这些是负载与调度的抖动（每点 3 次、非静窗），不是又一处结构性低谷。
- 本页不把 `offered` 当时间用：它是"这一档一共提议了多少次分叉"的计数，用来说明并档与并档消失，不用来说明快慢。
- **未取的两列**：`taken` 与 `busy(拒)` 这一轮没有采（这枚装不打印这两个计数），**不补造**；要它们就得先在 `taskflow.cpp` 的 handoff 处加计数。

### 4.3 结论与修法

**C4 的 t=4 低谷 = 分裂深度上限在非 2 的幂处并档**：修前 `t=3` 与 `t=4` 同为 `ceiling=3`，于是两档都落在"分叉深度比 worker 数低一级"的位置上，offered 次数一致地暴涨，墙钟一起掉到 230 ms 一档。**不是"4 线程有特例"，也不是"线程多了就慢"**——原始扫描点只有 1 / 2 / 4 / 8 / 16，所以在那个扫描里只有 t=4 看见坑，t=3 根本没被扫。

**修法不是调大上限**，而是**被拒的 offer 让那个 subtree 收起 hook**（粒度规则见 §3.6）：上限是为"每 worker 两片叶子"定的，调大会把分叉预算铺到没有收益的深度。这条已进尖（`61ab0b6105`），§4.2 的修后那一行就是它在同一张表上的样子。

**可复跑**：`camel -t <t> --devices cpu benchmarks/parallel/cases/fib.cml std::prl`，t=1..8 各 3 次；
上限可在 `src/stdlib/std/prl/taskflow.cpp:1659` 读出来，不需要仪器。

## 5. 限制

- 非静窗：每张表下写了实采 `load` 区间；所有比值都在同窗口同轮内配对，**不跨窗口拼绝对毫秒**。
- 每格 3 次（M9、C1、fib 相同）；3 次不给区间，只给三次原值与中位。
- (a) 的 3.85× 只在 `train_ns` 口径下成立；按进程墙钟是约 7.9（第 1.3 节），**后者不是读数**。
- (b) 的 CPU/墙钟是 `TotalProcessorTime` 对墙钟，含子进程的启动开销；它的用途只是判“核有没有在忙”。
- 8→16 的结论只对**这条程序 + 这枚掩码**成立；换程序或换掩码（比如只给 P 核）读数会变。

## 6. 复跑

```
# (a) n=32，同一窗口交替
camel --arg n=32 benchmarks/cc/paper-data/mlp-e-size.cml std::fvm
G:\DevEnvs\ml-cu130\Scripts\python.exe benchmarks/cc/paper-data/mlp-e-size.pytorch.py --n 32   # OMP/MKL_NUM_THREADS=1

# (b) C1：fvm -t1 与 prl -t1/2/4/8/16，同程序同参数
camel -t <P> --devices cpu --arg streams=8 --arg m=4000 benchmarks/rq1/matrix/c1_monte_carlo.cml std::prl
#    换掩码：进程亲和设 0x5555（P 核）或 0x0FFF0000（E 核），子进程继承
#    C4：camel -t <P> --devices cpu benchmarks/parallel/cases/fib.cml std::prl
```
