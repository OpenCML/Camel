# `RQ1-M6` cpp 两格 —— 窗内要跑什么（**已就绪，未执行**）

状态：**要跑**。窗未到（`lane-arrangeable` 540 格在跑，01:25 起，约 02:25 完；对端最终批 2–4 分钟后轮到我，15 分钟）。
本页写的就是到点要敲的那一条命令与它将发出的每一行子命令；**没有执行任何一条计时命令**。

## 1. 一条命令（窗到即跑）

```powershell
pwsh -NoProfile -File D:\Temp\rq1m6\run-window.ps1 `
  -Camel D:\Temp\rq12-release-9e62d629\bin\camel.exe `
  -Repo  D:\Projects\Camel-wt\vmap-arms `
  -Rounds 10 -Out D:\Temp\rq1m6\out
```

`run-window.ps1` 依次做：①有 `camel.exe` 在跑就**拒绝**（exit 3，不杀外来进程）；②记二进制 sha256、树 sha、dirty、前后负载采样；③以掩码 **`0x0FFF5555`**、优先级 **`High`** 启动收集器（子进程继承）；④等完打印 summary 路径。

它自己**不测任何东西**：数字来自 `collect-startup.mjs --list cpp`，后者驱动 `benchmarks/cc/paper-data/cpp-three-part.mjs`。

## 2. 协议（写死在收集器里）

- **轮次**：10 轮，**第 1 轮记录但丢弃**，2..10 入统计；每轮调一次 `cpp-three-part.mjs --mode both`（一轮覆盖 opt0 与 opt1）。
- **三段分列 + 和**：`translate_ms`、`compile_ms`、`outside_main_ms`、`sum_ms`；每列报 median/min/**n（=9 轮 × 12 行）**。
- **拒出即空**：任一重复失败（translate 非 0、phase 文件缺失、`CAMEL_MAIN_BODY_NS` 缺失、`sum_ms` 空）⇒ 该列 `not_measured` + 原因，**不进中位**。
- **口径**：`start-up = translate + clang compile + (executable wall − main 体)`，三段分列；`std::cpp` 只翻译不执行，所以没有 `-t` 绑定的对象——见 §4。

## 3. 将发出的子命令（原文）

### 3.1 翻译（每行每模式，共 12×2 = 24 次）

`<camel> <file> [std::opt] std::cpp std::nop <check_args> --time-phases=<work>/<id>.<mode>.translate.json`

| 行 | plain（−opt） | opt（+opt，插入 `std::opt`） |
|---|---|---|
| a1 | `camel benchmarks/rq1/matrix/a1_fib.cml std::cpp std::nop n=20 --time-phases=<work>/a1.plain.translate.json` | `camel benchmarks/rq1/matrix/a1_fib.cml std::opt std::cpp std::nop n=20 --time-phases=<work>/a1.opt.translate.json` |
| a2 | `camel benchmarks/rq1/binary-trees/model.cml std::cpp std::nop max_depth=10 --time-phases=<work>/a2.plain.translate.json` | `camel benchmarks/rq1/binary-trees/model.cml std::opt std::cpp std::nop max_depth=10 --time-phases=<work>/a2.opt.translate.json` |
| a3 | `camel benchmarks/rq1/matrix/a3_queens.cml std::cpp std::nop n=8 --time-phases=<work>/a3.plain.translate.json` | `camel benchmarks/rq1/matrix/a3_queens.cml std::opt std::cpp std::nop n=8 --time-phases=<work>/a3.opt.translate.json` |
| a4 | `camel benchmarks/rq1/matrix/a4_permute.cml std::cpp std::nop n=6 --time-phases=<work>/a4.plain.translate.json` | `camel benchmarks/rq1/matrix/a4_permute.cml std::opt std::cpp std::nop n=6 --time-phases=<work>/a4.opt.translate.json` |
| b1 | `camel benchmarks/rq1/matrix/b1_mandelbrot.cml std::cpp std::nop size=500 --time-phases=<work>/b1.plain.translate.json` | `camel benchmarks/rq1/matrix/b1_mandelbrot.cml std::opt std::cpp std::nop size=500 --time-phases=<work>/b1.opt.translate.json` |
| b2 | `camel benchmarks/rq1/nbody/model.cml std::cpp std::nop steps=1000 --time-phases=<work>/b2.plain.translate.json` | `camel benchmarks/rq1/nbody/model.cml std::opt std::cpp std::nop steps=1000 --time-phases=<work>/b2.opt.translate.json` |
| b3 | `camel benchmarks/rq1/spectral-norm/model.cml std::cpp std::nop n=100 --time-phases=<work>/b3.plain.translate.json` | `camel benchmarks/rq1/spectral-norm/model.cml std::opt std::cpp std::nop n=100 --time-phases=<work>/b3.opt.translate.json` |
| b4 | `camel benchmarks/rq1/matrix/b4_sieve.cml std::cpp std::nop size=5000 rounds=10 --time-phases=<work>/b4.plain.translate.json` | `camel benchmarks/rq1/matrix/b4_sieve.cml std::opt std::cpp std::nop size=5000 rounds=10 --time-phases=<work>/b4.opt.translate.json` |
| c0 | `camel benchmarks/parallel/cases/markov_chain.cml std::cpp std::nop states=16 steps=50 --time-phases=<work>/c0.plain.translate.json` | `camel benchmarks/parallel/cases/markov_chain.cml std::opt std::cpp std::nop states=16 steps=50 --time-phases=<work>/c0.opt.translate.json` |
| c1 | `camel benchmarks/rq1/matrix/c1_monte_carlo.cml std::cpp std::nop streams=4 m=1000 --time-phases=<work>/c1.plain.translate.json` | `camel benchmarks/rq1/matrix/c1_monte_carlo.cml std::opt std::cpp std::nop streams=4 m=1000 --time-phases=<work>/c1.opt.translate.json` |
| c2 | `camel benchmarks/rq1/matrix/c2_mandelbrot_rows.cml std::cpp std::nop size=500 --time-phases=<work>/c2.plain.translate.json` | `camel benchmarks/rq1/matrix/c2_mandelbrot_rows.cml std::opt std::cpp std::nop size=500 --time-phases=<work>/c2.opt.translate.json` |
| c4 | `camel benchmarks/rq1/matrix/c4_pfib.cml std::cpp std::nop n=20 cutoff=10 --time-phases=<work>/c4.plain.translate.json` | `camel benchmarks/rq1/matrix/c4_pfib.cml std::opt std::cpp std::nop n=20 cutoff=10 --time-phases=<work>/c4.opt.translate.json` |

行集 = `programs.tsv` 的 12 行（**无 c3、无 d1–d3**：该表只有 a1–c4 这 12 行）；参数取 **`check_args`** 列（驱动规定：这一格跑 check_args，`run_cell.sh` 跑 bench_args，两者不可同列而语）。

### 3.2 编译（每行每模式 2 次：明文 + 插桩副本）

```
<cxx> -std=c++20 -O2 -ffp-contract=off -w -I<stdlib>/include ... <source> -o <exe>
```
> 驱动内部 `compileFor`（L299–303）用的就是这行；它 `--dry-run` 的**打印串**写的是 `-std=c++17`（L263，旧字样），**以实际调用为准**。这是驱动的打印缺陷，不是测量的缺陷，先记下、不改树。

### 3.3 执行（插桩副本，每行每模式 1 次）

```
<work>/<id>.<mode>.instrumented.exe <check_args>      # 从 stderr 读 CAMEL_MAIN_BODY_NS=<ns>
```
`outside_main_ms = 该进程墙钟 − CAMEL_MAIN_BODY_NS/1e6`。

## 4. 掩码、优先级与 `-t 20`（如实）

- 掩码 **`0x0FFF5555`**（20 位、每物理核一逻辑线程；已核：置位位数 = 20），优先级 **`High`**：设在**收集器进程**上，`camel`/编译器/可执行体是它的子进程，继承两者。
- **`-t 20` 在这两格没有落点**：cpp 行里 `camel` 只做**翻译**（把程序打印成 C++ 源），程序由编译出的可执行体跑，而可执行体是单线程。`cpp-three-part.mjs` 也没有 `-t`/`--threads` 选项（`-t` 命中 0）。因此 meta 里**逐字**记（收集器 `protocol_notes` 自动写出）：

> `` `-t 20` is not applicable to the cpp cells: camel only translates there and the program runs in the compiled executable, single-threaded; the scheduling mask and High priority are set on the collector and inherited by its children ``

即「`-t 20` 不适用于 cpp 格；掩码 `0x0FFF5555` 与 `High` 已施加于收集器、由子进程继承」。**不假装发过 `-t`**，**也不为让它出现去改驱动**（改树今晚不做）。

meta 同时记一行驱动打印缺陷：

> `` the driver's dry-run text prints -std=c++17 (cpp-three-part.mjs L263) while it calls -std=c++20 (L299-303); this batch follows the call ``

并记 `mask` / `priority` 两个字段与前后负载采样。

## 5. 另三列：`not_measured`，逐列理由（不写“没跑”）

| 列 | cell | 理由（原文，直接进表） |
|---|---|---|
| CPython | `not_measured` | 量具不存在（`drivers-cpp-timed`）：本树没有测 CPython 对端启动的驱动，`benchmarks/rq1/crosslang/compare.mjs` 只比对输出 |
| Node | `not_measured` | 量具不存在（`drivers-cpp-timed`）：同上，Node 对端 |
| clang | `not_measured` | 量具不存在（`drivers-cpp-timed`）：同上，clang 对端 |
| tensor peer | `not_measured` | 量具不存在（`drivers-cpp-timed`）：张量对端驱动只计工作段（`perf_counter` 包训练循环），不计启动 |

每格都带同一行**升级路径**（meta `protocol_notes` 亦记）：
> `` upgrade path for the four columns left empty here: startup-peers.mjs@2267275b52, once it lands on the tip, is read in a separate batch ``
即「`startup-peers.mjs@2267275b52` 落尖后另批」，**不写成“没跑”**。

**升级路径**：对端量具已在另一条车道写好——`startup-peers.mjs`，提交 `2267275b52`（"the start-up of the reference implementations is read with the body subtracted"，12 格可测），**尚未进 `origin/integration` 尖**（本树 `benchmarks/cc/paper-data/` 下查无此文件）。等它落尖并真跑出数，上面三列（+张量列）从 `not_measured` 升级为「**有数但要另批**」，仍不并入本次 cpp 批。

## 6. 落页口径（只改两格）

- 窗内跑成：`perf-startup.csv` 的 `cpp` / `cpp_opt` 两行写 **`final`**（三段 + 和 + median/min/n=9 轮×12 行）。
- 其余四列保持 `not_measured`（理由见 §5）；**整行状态仍 `prelim`**，不写 final —— 一整行 final 得有五列都有数。
- 若窗内某列被拒（§2 拒出规则），该列就落 `not_measured` + 原因，并把原因带回报点。

## 7. 成本与就绪度

- 估：编译 ≈48 s/轮（12 行×2 模式，取自既有矩阵中位）× 10 轮 ≈ 8 分钟，加 24 次翻译与 24 次执行（亚秒级）⇒ **≈10–15 分钟**，与排给的 15 分钟相符。
- 干跑已验（`--list cpp --rounds 10`，exit 0）：仅打印「cpp rows 2 / 四列 not_measured / would run，once per round」，**零执行、零写盘**。
- 窗的先决：`Get-Process camel` 为空；当前有 `camel.exe` pid 35728（01:25 起，`lane-arrangeable`），**不是我的、不碰**；等它退出后再跑 `run-window.ps1`（脚本自己会再查一次并拒绝）。

**要跑。**