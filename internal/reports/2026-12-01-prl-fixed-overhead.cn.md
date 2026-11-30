# `prl` 在 `binary_trees` 上慢 42% 的机制读数：固定开销，不是工作重复

这一页只报读数、不改实现。程序：`benchmarks/classic/binary_trees/main.cml`（无参），
树：`console-res` @ `235ec3b17a`（`prl`/`fvm` 同一个可执行文件，`out/latest/bin/camel.exe`，
`build-info.json` 标 `a160d8b60e`）。时间**只作方向**，不进论文表；**本页没有开新窗口**——
要不要为这一格再开窗，由决策者定。

## 一、结论（先用读数说，推理在后）

1. **工作没有被重复做**：`prl` 与 `fvm` 的**分配次数完全相等**（`allocations 1572877 calls`，两端逐字相同），
   输出逐字相同（`393213` / `786423`）；
2. **每轮多付 1–2 个算子调用**：同一程序 `fvm` 是 `11 operators per round`、`prl` 是 `12`
   （`main.cml:14:15 - 393210 rounds`），算子的总调用数 `4 325 386`（`fvm`）对 `5 111 826`（`prl -t 1`），
   即 **+786 440 次（+18.2%）**；
3. **`P ≥ 2` 后停在固定台阶的原因不是任务变多，是分配路径被串行化**：同一条程序，
   `allocations … inside the allocators` 从 `fvm` 的 **63.14 ms**、`prl -t 1` 的 **71.02 ms**
   涨到 `prl -t 8` 的 **522.91 ms**（≈ 7.4×），而算子内部时间只从 181.03 ms 到 198.67 ms；
4. **`make` 每次调用都被当成一个任务图**：`[taskflow] graph 'make': 2 scope(s), 1 run as task graphs (3 tasks)`，
   而 `make` 被执行 **3 145 695 次**（`std::fvm stats=` 的 `executed` 计数）——**每次调用组一遍 3 个任务的图**，
   这 3 个任务每个只有 2 个 item。这是"每次调度一轮的成本"那一类固定开销。

## 二、计数原文（同一棵树、同一程序、两个后端）

### `std::prl diag=true`（调度决策，`-t 4`）
```
[taskflow] graph '__root__': 1 scope(s), 0 run as task graphs (0 tasks)
[taskflow] graph 'main' is evaluated node by node: it has a loop
[taskflow] graph 'make': 2 scope(s), 1 run as task graphs (3 tasks)
[taskflow] graph 'check' is evaluated node by node: it has a loop
[taskflow] graph 'prelude::__iter__': 4 scope(s), 0 run as task graphs (0 tasks)
[taskflow] graph '__g_66__': 3 scope(s), 0 run as task graphs (0 tasks)
[taskflow] graph '__g_67__': 3 scope(s), 0 run as task graphs (0 tasks)
[taskflow] graph '__root__' stays on the scheduler: it calls a function value
[taskflow] graph 'main' stays on the scheduler: it calls a function value
[taskflow] graph 'make' stays on the scheduler: an operator has no body
[taskflow] graph 'check' is one sequential run: runs as bytecode (it has a loop and nothing to fork)
[taskflow] graph 'prelude::__iter__' stays on the scheduler: it calls a graph that is not serial
[taskflow] graph '__g_66__' stays on the scheduler: it calls a graph that is not serial
[taskflow] graph '__g_67__' stays on the scheduler: it calls a graph that is not serial
```
`std::prl segments=true` 给出那 3 个任务的形状：
```
[taskflow] segments 'make': 2 segment(s), 3 chain(s), 3 operator(s)
[taskflow] segments 'make' segment 0 (top): 2 item(s), 0 chain(s), inline
[taskflow] segments 'make' segment 1 (arm of #4): 6 item(s), 3 chain(s), as tasks, after segment 0 item 1
[taskflow] segments 'make' segment 1 chain 0: 2 item(s)
[taskflow] segments 'make' segment 1 chain 1: 2 item(s)
[taskflow] segments 'make' segment 1 chain 2: 2 item(s)
```

### `std::fvm stats=<file>`：每个图被执行多少次
```
check                 executed=9830304  ops=23  status=interpreter
make                  executed=3145695  ops=12  status=interpreter
main                  executed=92       ops=35  status=interpreter
prelude::upto_round   executed=52       ops=17  status=interpreter
__g_67__              executed=32       ops=11  status=interpreter
```
⇒ `make` 3 145 695 次（每次一个 3 任务的图），`check` 9 830 304 次（`prl` 上跑字节码）。

### `std::profile opstats=true`：两端逐项（`std::profile` 必须在调度 pass **之前**写）
```
std::fvm  -t 1   算子调用 4 325 386  算子内 150.34 ms 分配 1 572 877 次 分配器内  63.14 ms
                 393210 轮 × 11 operators per round
std::prl  -t 1   算子调用 5 111 826  算子内 181.03 ms 分配 1 572 877 次 分配器内  71.02 ms
                 393210 轮 × 12 operators per round
std::prl  -t 8   算子调用 5 111 826  算子内 198.67 ms 分配 1 572 877 次 分配器内 522.91 ms
                 393210 轮 × 12 operators per round
```
三段原样的 pass 耗时（只作方向）：`pass std::fvm 675.42 ms`、`pass std::prl 928.66 ms`（`-t 1`）、
`pass std::prl 955.62 ms`（`-t 8`）。

## 三、`fib` 那一格是不是同一机制

`fib` 的 `T_1 / T_S = 1.829`（见 `2026-12-01-w4-prl-window-readings.cn.md`）在**单线程**上就已经付出——
与 `binary_trees` 的 `-t 1` 高出 37%（928.66 / 675.42）同型：**一个工作线程的 `prl` 也要过调度器的
每轮成本**，其中这一格里可归到两处读数：
- 每轮多出的算子调用（`12` 对 `11`）；
- `make` 每次调用组一遍 3 任务图（3 145 695 次）。

两份读数合起来支持"`T_1/T_S > 1` 的固定成本在调度器自身，而不是程序多做了活"：
**分配次数两端完全相等（1 572 877）**，输出逐字相同。

## 四、慢在哪一类开销（按读数归类）

| 现象 | 读数 | 归类 |
|---|---|---|
| `prl` 比 `fvm` 多 18.2% 算子调用 | 4 325 386 → 5 111 826 | **每轮固定成本**（`12` vs `11` 个算子/轮） |
| `make` 3 145 695 次调用 | 每次 `1 run as task graphs (3 tasks)`，每任务 2 个 item | **每次调用组图 + 扇出/汇合** |
| `P ≥ 2` 后时间不降反升 | 分配器内 71.02 → 522.91 ms；算子内 181 → 199 ms | **分配路径串行化**（不是工作重复） |
| 工作重复？ | 分配次数完全相等、输出逐字相同 | **否** |

`P ≥ 2` 之后卡在 0.86 s 台阶的那一段（窗口读数）与本页第 3 行读数同向：**并行度加不进去**，
因为能并的只有 `make` 的 3 条各含 2 个 item 的链，而它们在每次调用上都被重组一遍。

## 五、这一页没测到什么（缺什么）

1. **调度器内部的锁等待计数**：`std::prl` 没有 `stats`/`gc_stats` 一类的锁计数参数
   （`docs/cli.md:302` 的 `std::prl` 一行里没有这类参数），所以"分配路径串行化"是用
   **分配器内时间随 P 增长**推出来的，**不是锁计数**。要出锁计数需要新的计数探针（改实现，本格不做）；
2. **任务数/唤醒次数的时间序列**：`diag` 只给每个图的**决策**（多少个任务），不给每轮的唤醒/等待次数；
3. **没有开窗口**：本页所有时间来自工作站上的一次非窗口运行，只作方向。

要不要为这一格开一个窗口（拿钉核 + 高优先级的 `T_1/T_P` 与本页计数对照），**由决策者定**；
若不开口径上就只到"方向"，不进任何表。