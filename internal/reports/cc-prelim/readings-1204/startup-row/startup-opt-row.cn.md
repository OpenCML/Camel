# 启动行：`std::opt` 接四个后端的整进程启动（列 A）与 M6 的 `opt1` 参照（列 B）

**一句话**：同一装置、同一装、同一窗组（4 窗 × 6 轮），**`std::opt` 接上一个后端后，整进程启动是 104.87–121.18 ms**；不带 `std::opt` 时四个后端是 **35.66–38.36 ms**，所以**`std::opt` 这一段自身约 66.7–85.5 ms**；PyTorch 侧 **空脚本 39.95 ms、`import torch` 2010.54 ms**，`import` 的开销约 **1970.6 ms**。

> **口径与并列禁令（照抄，不得违反）**：`readings-1204/m6-peers/startup-samewindow-w-034505.meta.json` 的 `comparability.citation_notes` 原文——
> 「它与上面四行不是一个量，不得并成一列。」`gloss`：「"它" 指带 `std::opt` 的那一列（`status=ok-opt-row`）；"上面四行" 指 nvm/fvm/jit/prl 的启动行。」
> 所以本页**列 A 与列 B 各自成列，绝不并成一个数**，也不与 M6 那四行不带 `opt` 的启动行相除。

## 列 A：`std::opt std::<backend>`（本口径：驱动 spawn → 子进程退出的整段墙钟）

| 格 | 命令（原文） | 启动中位 ms | 4 窗中位 | 全 24 轮范围 |
|---|---|---|---|---|
| `std::opt std::nvm` | `camel.exe empty.cml std::opt std::nvm` | **121.18** | 125.96 / 116.40 / 139.19 / 95.80 | 89.72–169.80 |
| `std::opt std::fvm` | `camel.exe empty.cml std::opt std::fvm` | **108.84** | 131.94 / 102.52 / 104.25 / 113.43 | 91.71–169.49 |
| `std::opt std::jit` | `camel.exe empty.cml std::opt std::jit` | **104.87** | 96.15 / 108.12 / 101.61 / 149.84 | 91.72–222.64 |
| `std::opt std::prl` | `camel.exe empty.cml std::opt std::prl` | **114.02** | 122.56 / 108.49 / 97.49 / 119.54 | 95.58–190.17 |

**PyTorch 一格**（同装置、同驱动、同 `High`/同掩码）：

| 格 | 命令（原文） | 中位 ms | 4 窗中位 | 全 24 轮范围 |
|---|---|---|---|---|
| `import torch` 空程序 | `python.exe import-torch.py`（文件内容只有一行 `import torch`） | **2010.54** | 2114.10 / 1906.98 / 3218.70 / 1832.98 | 1692.40–5493.05 |
| 空程序（对照） | `python.exe empty.py`（0 字节） | **39.95** | 89.92 / 40.45 / 39.45 / 35.31 | 33.58–117.76 |

⇒ **`import torch` 的开销 ≈ 1970.6 ms**（2010.54 − 39.95）；这一格是本页最不稳的一格（见「限制」）。

## 同一窗组内的口径对照：不带 `std::opt` 的四行

| 格 | 命令（原文） | 中位 ms | `std::opt` 那一段（列 A − 本行） |
|---|---|---|---|
| `std::nvm` | `camel.exe empty.cml std::nvm` | 35.66 | **85.52** |
| `std::fvm` | `camel.exe empty.cml std::fvm` | 36.31 | **72.53** |
| `std::jit` | `camel.exe empty.cml std::jit` | 38.20 | **66.67** |
| `std::prl` | `camel.exe empty.cml std::prl` | 38.36 | **75.66** |

这四行**不是** `ok-opt-row`，可以与 M6 那四行启动行同列比较（同装同机同掩码）；本页给出它们只是为了让「`std::opt` 那一段」可被扣出来，**不与列 A 并成一个数**。

## 列 B：M6 窗里已经有的 `opt1` 中位（参照，不重测）

| 格 | `opt1` 中位 ms | 与列 A 之差（B − A） |
|---|---|---|
| `nvm` | 165.62 | +44.44 |
| `fvm` | 166.77 | +57.93 |
| `jit` | 165.21 | +60.34 |
| `prl` | 175.05 | +61.03 |

来源：`readings-1204/m6-peers/startup-samewindow-w-034505.meta.json` → `camel.by_backend`（`median_of_cells_median`，12 个矩阵程序 × 10 轮，`startup-camel-window-rows.csv`），窗 03:45:05–03:56:23。**差在"被优化的图有多大"，不在口径**：M6 的 12 个程序带真实图（其 `opt0` 是 42.72–45.63 ms，也普遍高于本页空程序的 35.66–38.36 ms），`std::opt` 的耗时随图规模走。

## 两个定义（都写清，且给出差额）

1. **本页（列 A）**：`启动 = 驱动 spawn 子进程 → 子进程退出的整段墙钟`。被测程序是**空程序**（只有 `func main() sync { print(42); }`），主体近零，所以这个数**几乎全是"把进程拉起来"加上被指定后端/`std::opt` 的固定开销**。
2. **M6**：`startup = 整进程墙钟 − 程序主体区间`（Camel 侧减运行时的调度行，对端减被插桩的主体）。用的是 12 个真实矩阵程序，主体 30–200 ms 被减掉。
3. **差额**：在本页的空程序上，主体就是 `print(42)`，四个 Camel 格的 `cpu_ms` 全在亚毫秒–1 ms 级，所以**两个定义在本行重合到 ≤ 1 ms**；这不是把口径换了，而是把"减主体"这一项压成了零。两者不可互推的那部分是 M6 那 12 个程序的真实主体，已被 M6 自己减掉。

## 装置（照 M6 抄）

| 项 | 值 |
|---|---|
| 宿主 | `KOGLER-WORKSTAT…`，20 物理核 / 28 逻辑核 |
| 亲和 / 优先级 / 电源 | `0x0FFF5555` / `High` / 高性能（`8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c`） |
| 驱动 | 一个 PowerShell 进程，**掩码与优先级设在驱动上，子进程继承**；无逐格 affine 调用 |
| 轮次 | 每格每窗 6 轮，**丢第 1 轮（冷启）取 5 轮中位**；共 4 窗，格值 = 4 窗中位的中位 |
| `load` | 窗前/窗后：34→80、74→77、50→43、37→40（本机同时有别的车道在跑，**逐窗已记，不要跨窗平均**） |
| Camel | `D:\Temp\m45-tip\out\latest`（Release，revision `05e5a36a90`，`camel.exe` sha256 `6a14e64c48a1aeba…`） |
| PyTorch | `G:\DevEnvs\ml-cu130\Scripts\python.exe`，3.12.1 / torch 2.14.1+cu130 |
| 被测程序 | `D:\Temp\d254-startup\empty.cml`（`func main() sync { print(42); }`）、`empty.py`（0 字节）、`import-torch.py`（一行 `import torch`）；原始件 sha256 见 meta |

## 限制

- **本页是本机自取的一窗组，不是工作站静窗**：`load` 34→80，列 A 各格的 4 窗中位因此在 95.80–149.84 之间摆（`std::opt std::jit` 的 149.84 是第 4 窗吃到负载的那一次）。**方向可信、绝对值须在静窗复读**。
- **`import torch` 那格最不稳**（1.69–5.49 s）：torch+cu130 的导入要碰 CUDA 运行库，谁来抢 CPU 都影响它。两个数都给（2010.54 与 39.95），**差值 1970.6 ms 是这一格能说的事**。
- 空程序让「启动」可测，但也意味着**列 A 不含真实程序的图**；要与 M6 的 12 程序列比，用列 B 并读上面的「差在图规模」一句。
- 窗内 4 次 `load` 读数都 > 8，按测量线口径**这组数不是"安静主机"读数**；已逐窗记录，未做跨窗平滑。

## 复跑

```powershell
pwsh -NoProfile -File D:\Temp\d254-startup\driver.ps1 -OutCsv <输出.csv>
```

驱动脚本原文：`D:\Temp\d254-startup\driver.ps1`（掩码、优先级、轮次、格清单都在里面；子进程输出被读入 `stdout` 列，Camel 四格与两格 PyTorch 都必须是 `exit=0`、Camel 行 `stdout=42`，本窗组 240 行全部满足）。
