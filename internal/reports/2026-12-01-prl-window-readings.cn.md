# prl 窗口读数（2026-12-01，工作站，当尖 `4ec44f6d7a`）

**这一页回答决策者 `D-1201-083` 的第 (1) 步：默认 `std::prl` 在负责人那三个程序上到底还加不加速。答案是"仍加速，但上限只有 2–3×"，而并行度上不去的直接读数是 `offered=0`。**

## 口径

```
树       : console-res --detach 4ec44f6d7a3598b3a44864742875e0d019718c26；git status --porcelain -uall = 0 行
产物     : 本机 npm run build（Release）；build-info.json = {revision 4ec44f6d7a…, dirty=false, dirtyCount=0, builtAt 2026-12-01T04:56:50Z}
被覆盖的旧产物：revision a160d8b60e / dirty=true / dirtyCount=16 / builtAt 2026-11-30T18:20:18.743Z（未备份，先记四字段）
机器     : Windows 工作站，28 逻辑核 / 20 物理核；窗口内 powercfg 切 SCHEME_MIN，结束后恢复 381b4222-f694-41f0-9685-ff5bb260df2e
窗口纪律 : 绑核 0..15（affinity=0xFFFF）、priority=High、一次一跑、每配置 5 次取中位数；第一轮被外部 clang++ 满载污染，整轮作废后重跑
读数     : D:\Temp\prl-w03\logs2\（90 份）、logs2-bc\（60 份）、table2.csv
```

## ① 主表（中位数，秒；`ts` = `std::fvm -t 1`，其余 `std::prl -t P`）

| 程序 | ts | t1 | tp2 | tp4 | tp8 | tp16 | ts/tp8 | ts/tp16 |
|---|---|---|---|---|---|---|---|---|
| `merge_sort` | 1.3838 | 1.3961 | 1.3321 | 1.1481 | **1.0994** | **1.1524** | 1.26× | 1.20× |
| `mc_pi` | 0.1748 | 0.1815 | 0.1216 | 0.0894 | **0.0757** | **0.0750** | 2.31× | 2.33× |
| `monte_carlo`（README 默认 `seeds=8 m=20000`） | 0.0694 | 0.0678 | 0.0645 | 0.0631 | **0.0620** | **0.0621** | 1.12× | 1.12× |
| `monte_carlo`（真尺寸 `seeds=16 m=200000`） | 0.3349 | 0.3264 | — | — | **0.1466** | **0.1145** | 2.28× | 2.93× |

## ② `std::prl bytecode=false`（工具不生成这一档，按同一测量体补；P=1/4/8/16 × 5 次）

| 程序 | bc1 | bc4 | bc8 | bc16 |
|---|---|---|---|---|
| `merge_sort` | 1.4296 | 1.1611 | 1.1503 | 1.1372 |
| `mc_pi` | 0.1723 | 0.0850 | 0.0779 | 0.0750 |
| `monte_carlo`（8/20000） | 0.1915 | 0.1010 | 0.1080 | 0.0994 |
| `monte_carlo`（16/200000） | — | — | **1.088** | **1.4727** |

**默认快于或等于 `bytecode=false`**：`monte_carlo` 真尺寸 P=8 快 7.4×、P=16 快 12.9×；`merge_sort` P=8 快 4.4%、P=16 打平；`mc_pi` 打平。⇒ 问题不在"默认有没有走字节码交接"，交接本身是快的那条。

## ③ `stats=true`：`offered=0 taken=0`

三程序 × {默认、`bytecode=false`} 共 6 次探针，**每一次**都是 `[prl] offered=0 taken=0 inlined=0`。`diag=true` 原文（`mc_pi -t 8`）：

```
[taskflow] graph 'main': 1 scope(s), 0 run as task graphs (0 tasks)          ← stays on the scheduler: an operator has no body
[taskflow] graph 'prelude::map<int>': … 0 run as task graphs (0 tasks)       ← stays on the scheduler: it has a higher-order operator
[taskflow] graph '__g_61__' is serial: runs as bytecode
```

`merge_sort -t 8` 是唯一有任务的：`graph 'mergesort': 3 scope(s), 1 run as task graphs (5 tasks)`，但 `offered` 仍是 0。`monte_carlo -t 8`：`graph 'main' is evaluated node by node: it has a loop`。

**判读：现在能拿到的并行来自字节码交接内部，不是任务切分；"节点求值器 → 任务"这条路一次都没有被 offer。**

## ④ 利用率（cpu/wall，同一绑核与优先级；>1 才是真并行）

| 配置 | wall | cpu | cpu/wall |
|---|---|---|---|
| `monte_carlo` 真尺寸 tp8 | 0.143 | 0.656 | **4.60** |
| `monte_carlo` 真尺寸 tp16 | 0.112 | 0.781 | **7.00** |
| `monte_carlo` 真尺寸 bc=false tp16 | 1.437 | 12.031 | 8.37（占 8.4 核但在忙等，比串行慢 4.5×） |
| `mc_pi` tp8 / tp16 | 0.078 / 0.077 | 0.156 / 0.219 | 2.01 / **2.85** |
| `merge_sort` tp8 / tp16 | 1.135 / 1.223 | 1.531 / 1.625 | 1.35 / **1.33** |

`monte_carlo` 占到 7 核只换 2.8× 墙钟；`merge_sort` 几乎串行（1.33 核）。`bytecode=false` 那一行是"把 LOOP 图踢回逐节点"那条路的反面样本：**8 核忙等、比串行慢 4.5×**。

## ⑤ 三条实施事实

- **工具页点名的程序与决策者点名的不同**：`prl-window.ps1 -Commands` 从 `internal/reports/2026-12-01-w4-prl-window-recipe.cn.md:103-105` 取的是 `merge_sort_pure` / `binary_trees` / `fib`；决策者点的是 `merge_sort` / `mc_pi` / `monte_carlo`。读数用工具自带的 `-Programs` 覆盖生成，**结论以决策者那三个为准**。
- **`monte_carlo` 必须给尺寸**：不给 `--arg seeds --arg m` 直接 `error[RuntimeDiag::EntryArgumentMissing]`（exit 1，0.05 s）；`benchmarks/parallel/README.md:46` 自己写默认尺寸"不是测量尺寸"。
- **第一轮窗口作废**：12:57 起跑时 12:58 起本机出现 8 个 `clang++` 满载（load 100%、queue 50–83），按纪律不动别人的程序、整轮作废，等 load≤15、queue≤5 连续三次（210 s）后重跑。

## 口径注：`taken` 不等于分块

**一句话**：`std::prl` 的 `[prl] offered/taken/inlined` 数的是 **handoff 的 hosted 片段呼叫**，不是"高阶算子的元素有没有分块"；判"分块还是线性"不能看 `taken`。

原文（另一条车道的诊断，2026-12-01，树 `f4eb960813`，构建机/工作站 `load 26–47`，**属"不可比（窗口不静）"，只作机制证据，不作结论数**）：

> `std::prl` 的 `[prl] offered/taken/inlined` 数的是 **handoff 的 hosted 片段呼叫**（`src/stdlib/std/prl/handoff.cpp` 的 fork 钩子，`handoff.cpp:29`），不是"高阶算子的元素有没有分块"。元素分块走的是**自助分块**那条路：`TaskflowExecSchedPass::runElements`（`src/stdlib/std/prl/taskflow.cpp:3292`），调用线程先自己跑，`kProbeNs = 20'000`（20 µs）后按测得的节奏决定要不要叫帮手，`kChunkNs = 50'000`（50 µs）是目标块长，`kSpawnNs = 200'000`（200 µs）是"剩下的活还值得叫帮手"的门槛（`taskflow.cpp:3284-3288`）。所以判"分块还是线性"**不能看 `taken`**：今日 `mc_pi_timed` 在 `prl -t 8` 上 **4.85×**（区间 0.2024 → 0.0417 s），它的 `fork: calls=0 taken=0 busy=0 workers=8` 与 1.3× 的 `monte_carlo_timed` **一模一样**；`monte_carlo_timed` 的 `[taskflow] run: task_graphs=1 workers=8`、`bytecode: graphs=2 bytecodes=110 calls=17 interpreters=9` 也说明块是真分出去的（9 个解释器 = 8 worker + 主线程）。要看分块，看区间随 `-t` 的缩放：`monte_carlo` `prl` t1 **0.356** → t4 **0.273** → t8 **0.251** → t16 **0.246**，把每轮工作加十倍（`m=2000000`）仍只有 t1 **3.536** → t16 **2.674** = **1.32×**。

**这条口径注的用处**：先前有一轮把一个 1.2–1.5× 的读数归因到"`runNodesInRange` 把含重复区域的 EACH 退回线性"；按上面两条 diag 读数（`task_graphs=1`、`interpreters=9`、`offered/taken=0` 在 4.85× 的程序上同样为 0）**那条归因站不住**，改动已撤回，未动调度器。
