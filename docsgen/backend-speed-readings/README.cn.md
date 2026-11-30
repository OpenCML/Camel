# 后端提速：要量什么、怎么量、现在缺什么

这一页是**读数计划**，不是读数：里面没有一个从构建机上取来的时间。
它回答四件事——仓库现在有哪些东西能量后端、铁律 22 的三件（绑核、进程高优先级、高性能电源计划）
分别落在哪个工具里、后端提速到底要回答哪些问题、以及这一格还差什么才能出数。

> 口径（`docs/design/testing/README.cn.md:31-45`）：性能**不按绝对时间判**。
> 回归闸门按比值判（同一窗口里跑 `test/tools/perf-ratio/anchor.c` 作分母）；
> 论文与对比用的绝对时间只出自工作站，绑核、高优先级、高性能电源计划、窗口里不跑别的，核号与负载随读数一起记。
> **构建机只判对错**，它的墙钟不进任何表。

## 1. 现状：尖上有什么、能量什么

### 1.1 性能计划（`test/plans/perf/**`，31 个计划文件）

`tier = "slow"`：`perf/**` 不被改动选中（`test/plan-selection.json`），也不进合并闸门。
与后端直接相关的几个：

| 计划 | 判什么 |
|---|---|
| `test/plans/perf/linear/backend_differential.plan.toml` | 同一批程序在 `std::nvm` 与 `std::fvm` 上跑一遍并比对结果；判据是 CPU 预算 `cpu_budget_ms`（用例自己的注释记着一次既有的 3,558 个程序 / 1,901 s CPU / 252 s wall），墙钟超时只作活性界 |
| `test/plans/perf/fib.plan.toml`、`test/plans/perf/startup.plan.toml` | 解释执行一个递归程序的时间、启动段用时 |
| `test/plans/perf/para_speedup.plan.toml`、`test/plans/perf/para.plan.toml` | 并行后端的加速比 |
| `test/plans/perf/instruction_counts*.plan.toml` | 用户态指令数（有硬件计数器时作补充，不作主路线） |
| `test/plans/perf/showcase_*.plan.toml`、`test/plans/perf/rq2_c1.plan.toml` | 论文展示用的那几个程序的运行段 |

### 1.2 比值闸门的入口（有，但缺一张表）

```
scripts/perf-run.mjs                     一轮读数的入口：开头量基准、跑 perf 层、结尾再量一次，算比值
scripts/lib/perf-ratio.mjs               比值、首尾差、判定的算术（不依赖机器）
test/tools/perf-ratio/anchor.c           固定的原生基准程序（编译一次就不再随 Camel 变）
test/tools/perf-ratio/ratio-experiment.mjs  定两个阈值的实验脚本（工作站）
test/tools/child-cpu.mjs                 子进程树的 CPU 时间（--metric cpu 用）
```

`perf-run.mjs` 的用法与退出码（见该文件头部注释：`--metric`、`--jobs`、`--update-baseline`）：`--metric cpu|wall`、`--jobs 1`、
首尾基准相对差超过表的 `anchorDrift` 时整轮记"不可比"（退出码 3），红是 1，用法错是没有读数是 2。

**缺一件关键的**：基线比值表 `test/selection/perf-ratios.json` **不在尖上**
（`git cat-file -e origin/integration:test/selection/perf-ratios.json` 失败）。
没有它，`perf-run.mjs` 只能 `--update-baseline` 记一轮账，判不了红——也就是说闸门现在是"能跑、不能判"。

### 1.3 后端矩阵（`benchmarks/rq1/matrix/`）

12 个程序（`programs.tsv`：递归 fib、binary-trees、Queens、Permute、Mandelbrot、NBody、
spectral-norm、Sieve、Markov 链、Monte Carlo、行并行 Mandelbrot、并行 fib）×
5 个后端（`nvm`、`fvm`、`jit`、`prl`、`cpp`）× `std::opt` 开/关，一格一行 CSV：

```
program,backend,opt,size,status,exec_ms,frontend_ms,passes_ms,startup_ms,wall_ms,translate_ms,compile_ms,detail
```

- `matrix.sh` 铺满整张矩阵；`run_cell.sh` 跑一格并从 `camel --time-phases`（或 `CAMEL_TIME=1` 的
  `camel-time exec_ns=` 行）里取相位，`status` 与 `expected/<id>-<size>.txt` 的参考输出比。
- 它量的是**"哪个后端跑哪类负载"**，是这一格最贴手的量具。
- 它的短板：**不绑核、不设进程优先级、不设电源计划**，`run_cell.sh` 里的墙钟只是进程两头的 `date +%s%N`；
  文件头也写明"Times … exec_ms is the in-process execution"，即相位来自程序自己读钟。
  ⇒ 它在构建机上跑出来的表只能比**对错与形状**，时间列不能进任何"快了多少"的结论。

### 1.4 卡片里点到名的三件：两件缺、一件在别的枝上

| 名字 | 尖上的状态 |
|---|---|
| `benchmarks/w10/run_w10.ps1` | **尖上没有**（`git ls-tree -r --name-only origin/integration -- benchmarks/w10` 为空）。它只存在于未合入 integration 的历史提交里（`git log --all --name-only -- '*run_w10.ps1'` 可查）。W10 留在尖上的是 `benchmarks/cc/perf-w/w10-gt10k.mjs` 与同目录的 CSV——那是**计数页**的程序（`gt10k` 档），不是计时器 |
| `benchmarks/w10/summarize_w10.ps1` | **尖上没有**，同上 |
| `benchmarks/rq1/matrix/run_cell.ps1` | **尖上没有**：尖上只有 `run_cell.sh`。`.ps1` 那份（Windows 单元格驱动器）只出现在未合入的提交里，所在分支不是 integration |

结论：**"W10 的 Windows 计时脚本"这一套今天在尖上不存在**；后端矩阵只有 Linux 的 `.sh` 一份。

### 1.5 铁律 22 三件在尖上的唯一完整实现

`benchmarks/e8-commit/run_e8_commit.ps1` 是仓库里**唯一一处把三件做全**的脚本，可以直接当模板：

| 项 | 行 | 做法 |
|---|---|---|
| 高性能电源计划 | `powercfg /getactivescheme`、`powercfg /setactive` | 先 `powercfg /getactivescheme` 记下原方案，`powercfg /setactive SCHEME_MIN`（即"高性能"）跑，结束按原 GUID 恢复 |
| 进程高优先级 | `$process.PriorityClass` | `$process.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High` |
| 绑核 | `-FirstCore` / `-CoreCount`、`$process.ProcessorAffinity` | `-FirstCore 24 -CoreCount 4` 算出掩码，`$process.ProcessorAffinity = [IntPtr]$affinity`（核号是参数，读数里带着） |
| 窗口证据 | `Get-CimInstance Win32_Processor`、`windowStart` | `Get-CimInstance Win32_Processor` 取 `LoadPercentage` 逐行记 `load_pct`，`windowStart` 记窗口起点；同一个窗口里 before/after 交替跑，漂移落在两侧 |
| 时间取法 | 程序自己的 `time::timed` 行 | 不读进程墙钟当读数：用程序自己的 `time::timed` 行，第一个 rep 当预热单列，其余取均值 |

另有零散落点：`benchmarks/compile/bench.py`（Linux `taskset -c --cpu`）、
`benchmarks/rq2/c1_jit_invoke.py`（`HIGH_PRIORITY_CLASS` creationflags）、
`benchmarks/e5_rerun.py`（绑核核数与 `--threads` 不一致就报错）。

**逐项对照 `scripts/perf-run.mjs`**：三件**都没有**。它起子进程时不设 affinity、不设优先级、
不碰电源计划、不采负载，只把 `hostname + cpu 数 + 内核版本` 记进表（`scripts/perf-run.mjs`）。
所以"按铁律 22 量一轮性能层"今天**只能手工拼**，或者照 §1.5 的写法补进 `perf-run.mjs`。

## 2. 要量什么（后端提速的四个问题）

1. **同一程序、同一参数，四个后端差多少。** `nvm` / `fvm` / `jit` / `prl` 的 `exec_ms` 与 CPU 时间，
   `std::opt` 前、后各一次（矩阵的 `opt` 列）。这是"提速"最主要的读数。
2. **启动段。** `startup_ms`（矩阵列）与 `test/plans/perf/startup.plan.toml`；提速的收益要能分成
   "启动少花了多少"与"跑起来之后少花了多少"两段，不能合成一个墙钟。
3. **编译/翻译段。** `frontend_ms`、`passes_ms`、`translate_ms`，以及 `std::opt` 那几遍的
   `cpu_budget_ms`（`test/plans/perf/linear/backend_differential.plan.toml` 的既有写法）。
4. **并行后端的加速比。** `prl` 对 `fvm` 的比值随核数、粒度的变化（`para_speedup`、`para` 两个计划）。

**与谁比**：① 后端之间（同一窗口交替跑，互为对照）；② 与 `anchor.c`（比值闸门的分母）；
③ 与旧构建（两份安装、同一窗口、before/after 交替，`run_e8_commit.ps1` 的顺序）。

**时间取哪种**：优先 `--metric cpu`（`test/tools/child-cpu.mjs` 读进程树 CPU），
`wall` 只作旁证——超线程的兄弟线程、频率、共享缓存都会改 CPU 时间，所以最终仍按**比值**判，
不按绝对毫秒判（同 `docs/design/testing/README.cn.md:33-36`）。

## 3. 必须在工作站量、必须写"不可比"的情形

- **量时间的读数只出自工作站**：绑核（核号写进读数）、`HIGH_PRIORITY_CLASS`（或 `PriorityClass=High`）、
  高性能电源计划、窗口里不跑别的。四件缺一件，这一轮就只作"形状参考"，不进表、不与别的读数相比。
- **必须写"不可比"**：
  - 首尾基准相对差超过表的 `anchorDrift`（`perf-run.mjs` 的默认占位是 `0.2`，见 `scripts/lib/perf-ratio.mjs`）——
    说明窗口里负载变了，整轮不可比（退出码 3），不是红；
  - 没绑核/没设优先级/没设电源计划；
  - 同一窗口里还在跑别的（构建机侧的 `[load] 1m > 8` 告警行就是这件事的签名）。
- **构建机上的时间一律不进表**：`camel` 在构建机上也会打 `seconds` 字段，那不是读数；
  构建机只判对错（同 `docs/design/testing/README.cn.md:42`）。

## 4. 现在缺什么（按"差哪一步就能出数"排）

| 缺 | 补它的最小动作 |
|---|---|
| 铁律 22 三件不在闸门入口 | 给 `scripts/perf-run.mjs` 加 `--first-core`/`--cores`/`--priority`/`--power-plan` 四个参数，写法照 `benchmarks/e8-commit/run_e8_commit.ps1`；没有参数时照旧跑，但报告里标"未绑核 = 不可比" |
| 基线比值表不在尖上 | 在工作站静窗口跑一轮 `node scripts/perf-run.mjs --camel <装>/bin/camel --metric cpu --update-baseline`，把生成的 `test/selection/perf-ratios.json` 提交；两个阈值（`limits.ratio`、`limits.anchorDrift`）先用 `test/tools/perf-ratio/ratio-experiment.mjs` 定，不用占位值 |
| 后端矩阵没有 Windows 侧驱动、也不绑核 | 把 `benchmarks/rq1/matrix/run_cell.sh` 的协议搬到工作站：同一格子改成"绑核 + 高优先级 + 高性能电源计划 + 记 `load`"，或者照 `run_e8_commit.ps1` 写一个 `run_cell.ps1`（`load` 与窗口起点逐行记） |
| W10 的 Windows 计时脚本不在尖上 | 若要重跑 W10 的时间列，先把它从历史提交里取回，或照现有 `benchmarks/cc/perf-w/w10-gt10k.mjs` 的生成方式重写；**这一项不影响后端提速的主读数**（W10 问的是匹配/改写，不是后端） |

## 5. 冻结之后的第一件

**一句可执行的下一步**：在工作站静窗口里，先补 `scripts/perf-run.mjs` 的四个铁律 22 参数，
再用一轮可比的读数生成 `test/selection/perf-ratios.json`——这一轮既是闸门的第一张基线表，
也是"后端提速"第一次可比较的读数。

> 本页有意不含任何时间数字：能查到的既有记录都在各自的文件里（本页 §1.1、§1.5 已给出路径与行号），
> 谁要引用那些数，请引原文件，不要从这一页转引。