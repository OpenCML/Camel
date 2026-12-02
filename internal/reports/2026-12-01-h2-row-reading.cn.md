# RQ2 的 H2 行：四段墙与 `#jit` 的第一次调用（20261201 窗口）

**这一行是一个窗口里的一台机器上的一次交替跑，C0 与 C1 逐轮成对。**

## 一、这一跑在哪、什么时候、什么条件

| 项 | 值 |
|---|---|
| 枝 / 提交 | `9d9c4b88e6` — benchmarks: the C1 reading measured as the H2 row in one window |
| 树 | `D:\Projects\Camel-wt\hdr-channel`；跑前 `git status --porcelain -uall` = **空（干净）** |
| 机器 | `KOGLER-WORKSTAT`（负责人工作站，铁律 22 允许在此计时）：Intel Core i7-14700K，20 核 / 28 线程 |
| 绑核 | **逻辑 CPU 2（i7-14700K 的 P 核）**，掩码 `0x4`；包装进程自身绑定，node / python / camel 全部继承 |
| 优先级 | **High**（包装进程设 `PriorityClass=High`，camel 子进程以 `HIGH_PRIORITY_CLASS` 创建） |
| 电源计划 | 跑前 `电源方案 GUID: 381b4222-f694-41f0-9685-ff5bb260df2e  (平衡)` → 窗口内切 **高性能**（GUID `8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c`）→ 跑后恢复 `电源方案 GUID: 381b4222-f694-41f0-9685-ff5bb260df2e  (平衡)` |
| 窗口内不跑别的 | 跑前进程数 **606**、负载 **32%**；跑后 **596** / **27%**（包装侧读数，不是仪器的读数） |
| 跑的时刻 | `2026-12-01T02:20:58+0800` → `2026-12-01T02:21:45+0800` |
| 仪器绑定自述 | `core=2 taskset=no (affinity one core (inherited)) nice=no (children created HIGH_PRIORITY_CLASS)` |

## 二、窗口判定（这一行成立的前提）

| 量 | 值 | 阈 |
|---|---|---|
| 起/止负载 | 6.99 → 7.83 | — |
| 起止差 | **0.83** | `> 4.0` ⇒ void |
| 采样峰值 | **10.19** | `> 25` ⇒ void |
| 采样点数 | 30（起、每段前后、每轮前后、止） | — |
| 量 | `unit=busy*logical(1.5s)` | — |
| **判定** | **`verdict=ok`** | |

`unit` 是这件事的一部分。Linux 上这个量是内核的 1 分钟负载（`unit=loadavg1m`）；这台工作站上**没有 `/proc/loadavg`**，所以按同一定义另测：**1.5 s 内忙碌比例 × 逻辑处理器数**（“有几个处理器的活在跑”，`unit=busy*logical(1.5s)`），这是 Windows 上的**等价量**，不是同一个测量。**阈值 4.0 / 25 一个字没动**，也没有按平台放宽。**本页所有窗口 `unit=busy*logical(1.5s)`**；换过单位的窗口不与 Linux 窗口的数直接比较——本页的每个对照都在同一台工作站、同一个单位下做。

## 三、四段墙（毫秒，同一窗口、每轮独立输出目录）

### C0 `std::fvm`

| 轮 | `read` | `scalar` | `train` | `eval` |
|---|---|---|---|---|
| 1 | 59.0 | 57.7 | 82.2 | 57.1 |
| 2 | 60.1 | 57.5 | 88.0 | 63.1 |
| 3 | 65.7 | 66.0 | 93.3 | 66.3 |
| 4 | 69.3 | 68.8 | 92.1 | 67.7 |

- `read` 读了什么：`samples=256 features=16 x_sum=2215.0764 y_sum=198.0`
- `train` 读了什么：`steps=200 loss_last=0.29990962848831626`
- `eval` 读了什么：`samples=256 loss=0.29990962848831626 logits_sum=-192.71596`

### C1 `#jit` on `section_scalar`

| 轮 | `read` | `scalar` | `train` | `eval` |
|---|---|---|---|---|
| 1 | 130.4 | 59.4 | 83.0 | 59.6 |
| 2 | 66.3 | 88.9 | 103.2 | 66.2 |
| 3 | 70.9 | 69.0 | 88.9 | 60.1 |
| 4 | 66.6 | 63.7 | 88.1 | 64.3 |

- **轮 1 的 `read` 是冷启动**：130.4 ms，其余几轮中位数 66.6 ms —— 这一格不与后面几轮当同一个测量读。
- `read` 读了什么：`samples=256 features=16 x_sum=2215.0764 y_sum=198.0`
- `train` 读了什么：`steps=200 loss_last=0.29990962848831626`
- `eval` 读了什么：`samples=256 loss=0.29990962848831626 logits_sum=-192.71596`

## 四、每一轮的两个读数：值一致、编译真的走到了 `invoke`

| 轮 | params 对 C0 | params max abs | logits 对 C0 | logits max abs | `reuse` | `refused` | `jit_exec` |
|---|---|---|---|---|---|---|---|
| 1 | `same` | 0.0e+00 | `same` | 0.0e+00 | 1 | 0 | yes |
| 2 | `same` | 0.0e+00 | `same` | 0.0e+00 | 1 | 0 | yes |
| 3 | `same` | 0.0e+00 | `same` | 0.0e+00 | 1 | 0 | yes |
| 4 | `same` | 0.0e+00 | `same` | 0.0e+00 | 1 | 0 | yes |

`reuse>=1` 是硬判据：一轮编译成功却一次都没读回准备好的状态，不算便宜，算**没走到**。`jit_exec` 取自 `std::jgir` 的图（`jit:exec` 在图上），不取 `-vv` 的日志。

## 五、C2 与 C3（同一个窗口、同一个进程）

- C2（`#gpu` 在 `logits` 上 + `tiles::compile`）：`read` 71.9 ms，`scalar` 69.5 ms，`train` 90.6 ms，`eval` 67.0 ms。
- 与同窗 C0 逐值一致：params `same`（max abs 0.0e+00）、logits `same`（max abs 0.0e+00）。
- C3（eval 段导 ONNX、ONNX Runtime 跑）：**247.5 ms**，`logits_vs_C0=same max_abs_diff=0.000e+00`，`status=ok`。

C2 与 C3 与 C0/C1 **同一个 entry、同一个进程、同一对 loadavg 括号**：它们的柱子要与**同一个 C0** 比，做成独立 entry 就会跨窗，而不同窗口的 C0 不能拿来比。

## 六、仪器自检（不是读数）

- 工作站上 4 轮全量跑通一次（正式窗口之前做的准备工作）：`[PASS]`、`C1_SUMMARY rounds=4 stage_rows=32 problems=0`、窗口判定可行；**那一跑的墙不进本页**，因为它不在正式窗口里、也没有完整的跑前跑后记录。
- 构建机上小输入跑通一次：`[SUMMARY] total 1, pass 1`（同样只是仪器自检）。
- 早先探针的墙不在本页，也不在任何读数页。

## 七、判词

**这是一个读数。** 窗口没有移动（起止差与峰值都在阈内），四轮 C0/C1 逐值一致，`reuse>=1`、`refused=0`、`jit_exec=yes`，C2/C3 与同窗 C0 逐值一致。

## 八、复现

```
D:\Projects\Camel-wt\hdr-channel> npm run build
D:\Projects\Camel-wt\hdr-channel> pwsh -NoProfile -File D:\Temp\c1\run-window.ps1
```

包装脚本做的是：记跑前状态 → 切高性能 → 钉 CPU 2 + High → 跑 `node scripts/test.js test/plans/perf/rq2_c1.plan.toml --tier slow --jobs 1` → 再以持久路径重跑一遍同一脚本取 `h2_row.json`（计划里的 `--out` 是临时目录，跑完被删）→ 记跑后状态 → 恢复原电源计划。

跑日志：`D:\Temp\c1\logs\window-20261201_022001.log`；读数日志：`D:\Temp\c1\logs\reading-20261201_022001.log`；行文件：`D:\Temp\c1\h2-20261201_022001`。

## 九、这一页不写什么

- **构建机上的秒数**：`tangshan88` 只判对错。同一脚本在那台上量到的墙（各段 60–75 ms、C3 200–670 ms）**不进这一页**，因为它们不是工作站读数；那台的贡献只有“C0/C1/C2/C3 跑得通、逐值一致、`reuse=1`、`refused=0`、`jit_exec=yes`”。
- **早先探针的墙**：不在这一页，也不在任何读数页。
