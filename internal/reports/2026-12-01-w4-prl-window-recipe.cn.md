# W4：`prl` 的 `T_S` / `T_1` / `T_P` 测量配方

这一页只写"窗口一开怎么跑"，不含任何读数：W4 的现状是**缺窗口**，不是缺判据
（`internal/reports/2026-11-30-12h-table-three-columns.cn.md:80`，W4 一行逐条列的 ③）。
照这一页做完，读数就该能直接填进表；填不出来的格子写"待窗口"，不要用别的机器的数。

## 一、三个量

定义照 `docs/design/parallel-scheduling/README.cn.md:40-42` 原文，不另起说法：

| 量 | 定义（原文） | 跑什么 |
|---|---|---|
| `T_S` | "最快的顺序实现所用的时间，即 `std::fvm` 单线程" | `std::fvm`，`-t 1` |
| `T_1` | "`std::prl` 在一个工作线程上的时间" | `std::prl`，`-t 1` |
| `T_P` | "`std::prl` 在 P 个工作线程上的时间" | `std::prl`，`-t P` |

三个量都报，才能算出该节 `:46-50` 的三项：工作开销 `T_1 / T_S`、绝对加速 `T_S / T_P`、
自身扩展 `T_1 / T_P`。只报"比 `nvm` 快"不算数（同一节 `:52`）。

**统计量**：重复若干次取中位数，并记核号与负载
（`docs/design/testing/stable-performance-metrics.cn.md:59` 的口径：
"工作站，进程钉核，窗口里不跑别的……多次取中位数，记核号与负载"）。
重复次数：该页未定数；本页取 **5 次**，若窗口预算不足则 3 次并在读数行写明次数。

**测哪个时间段**：**待决策者定**。今天可用的两个候选，二者不同源、不能混用：
- 整进程墙钟（`Measure-Command` 包住一次 `camel` 调用）：含进程启动、模块加载、JIT 预热；
- `std::profile` 的 `opstats` 表（`docs/cli.md:303` 的 `std::profile` 行）：含逐算子计时，
  不含启动。哪个进论文的 `T_S/T_1/T_P`，请裁一句。

**P 取哪些档**：`README.cn.md:80` 写 "P = 1、2、4、8、16"。本机逻辑核数是多少，
窗口里用 `(Get-CimInstance Win32_ComputerSystem).NumberOfLogicalProcessors` 记下来；
P 超过可用核数的档记为"不可比"，**不要**拿超订读数充数。

## 二、命令原文（可直接粘）

线程数由命令行 `-t` 给，运行时的每个池都从这一个数取大小
（`docs/cli.md:50`；`CAMEL_NUM_THREADS` 已不再读取，见 `docs/design/showcase/README.cn.md:102`）。

```powershell
# 从要量的那棵树跑。<树> 换成本机路径：不要在别的车道的检出里量，那里的 out\latest 不是这个尖。
$tree = '<树>'
$CAMEL_HOME = Join-Path $tree 'out\latest'
$env:CAMEL_HOME = $CAMEL_HOME
$env:PATH = "$CAMEL_HOME\bin;$env:PATH"
$camel = Join-Path $CAMEL_HOME 'bin\camel.exe'

# 三个程序的位置（2026-12-01 按 git ls-files 核过，见第四节）
$merge_sort_pure = Join-Path $tree 'benchmarks\parallel\cases\merge_sort_pure.cml'
$binary_trees    = Join-Path $tree 'benchmarks\classic\binary_trees\main.cml'
$fib             = Join-Path $tree 'benchmarks\parallel\cases\fib.cml'
$case = $fib    # 下面每条命令都把 $case 换成要量的那一个
```

一个档位一次，墙钟：

```powershell
# T_S：顺序引擎，单线程
Measure-Command { & $camel $case std::fvm -t 1 } | Select-Object TotalSeconds

# T_1：并行调度器，一个工作线程
Measure-Command { & $camel $case std::prl -t 1 } | Select-Object TotalSeconds

# T_P：并行调度器，P 个工作线程（P 逐档改）
Measure-Command { & $camel $case std::prl -t 8 } | Select-Object TotalSeconds
```

参数归属：`-t` 是**命令行开关**（`docs/cli.md:50`）；`std::fvm` / `std::prl` 是**pass**，
其自身的 `key=value` 参数（如 `std::prl linear=false`、`std::profile top=24`）属于 pass
参数、写在 pass 之后（`docs/cli.md`"Pass parameters"）。`cores = N` 那种写法属于**测试计划**
（`docs/test-plans.md:416-419`），不是这里的命令行。

探针（不测时间，只确认这一跑切了任务、走了哪条路）：

```powershell
& $camel $case std::prl diag=true std::nop 2>&1 | Select-String 'scope|serial|tasks'
& $camel $case std::profile opstats=true std::nop 2>&1 | Select-Object -Last 40
```

## 三、窗口纪律

窗口里必须做到（做不到的这一档写 `不可比`，原话抄进读数行）：

1. **进程钉核**：把核号写进读数行。钉核用 `Start-Process` + `ProcessorAffinity`：
   ```powershell
   $p = Start-Process $camel -ArgumentList @($case,'std::prl','-t','8') -PassThru -NoNewWindow
   $p.ProcessorAffinity = [IntPtr](0xFF)     # 低 8 个逻辑核；核号按机器实际写
   $p.PriorityClass = 'High'               # HIGH_PRIORITY_CLASS
   $p.WaitForExit()
   ```
   `Measure-Command` 包不住 `Start-Process` 的墙钟时，改用 `$p.StartTime`/`$p.ExitTime` 之差。
2. **高优先级**：`PriorityClass = 'High'`（即 `HIGH_PRIORITY_CLASS`）。
3. **电源计划高性能**：`powercfg /setactive SCHEME_MIN` 之后跑，跑完恢复原计划
   （原计划 GUID 先记下来：`powercfg /getactivescheme`）。
4. **窗口内不跑别的**：同一时刻只跑一次测量；不并行起别的构建或计划。
5. 机器负载记一笔：`(Get-Counter '\System\Processor Queue Length').CounterSamples[0].CookedValue`。

## 四、记录形态

每个 (程序 × 档位) 一行，重复次数写在列头：

| 程序 | 档 | P（`-t`） | 线程池实际线程数 | `T_S` 中位数 (s) | `T_1` 中位数 (s) | `T_P` 中位数 (s) | 次数 | 核号 | 负载 | 不可比？ |
|---|---|---|---|---|---|---|---|---|---|---|
| `merge_sort_pure` | — | 1 |  |  |  |  | 5 |  |  |  |
| `binary_trees` | — | 1 |  |  |  |  | 5 |  |  |  |
| `fib` | — | 1 |  |  |  |  | 5 |  |  |  |
| （同上三行 × P = 2、4、8、16） |  |  |  |  |  |  |  |  |  |  |

三个程序按 `README.cn.md:79`（施工顺序第 1 步）点名：纯 Camel 的归并排序、binary-trees、fib。
名字保持这三个；位置按 `git ls-files` 核过（2026-12-01）——**binary-trees 不在
`benchmarks/parallel/cases/`**，它在 RQ1 的 classic 套里：

| 点名 | 文件 | 备注 |
|---|---|---|
| 纯 Camel 的归并排序 | `benchmarks/parallel/cases/merge_sort_pure.cml` | |
| binary-trees | `benchmarks/classic/binary_trees/main.cml` | 同一套的 C++ 对照是 `benchmarks/classic/binary_trees/main.cpp`（见 `benchmarks/classic/README.md`）；深度 16 写死在程序里，打印节点数与遍历计数两行：`393213` 与 `786423`（`benchmarks/classic/README.md`） |
| fib | `benchmarks/parallel/cases/fib.cml` | |

`benchmarks/parallel/cases/` 下另有 15 个程序（`asian_mc`、`collatz_reduce`、`driver_inner`、`kfold`、
`mandelbrot_rows`、`map_heavy`、`map_light`、`map_medium`、`markov_chain`、`mc_pi`、`merge_sort`、
`monte_carlo`、`serial_math`、`small_calls`、`tensor_train`），**不是这一页点名的**。夜里要换程序，
在这张表里加一行并写明理由，不要临时挑一个。

## 五、判据：什么样的读数是合格的

1. **等价性（先跑、后计时）**：`std::prl` 与 `std::nvm` 的输出**逐字相同**。
   ```powershell
   $a = & $camel $case std::nvm 2>&1 | Out-String
   $b = & $camel $case std::prl -t 8 2>&1 | Out-String
   if ($a -ceq $b) { 'IDENTICAL' } else { 'DIFFERS' }
   ```
   不等价的一档**不进入时间表**（先修等价，别计时）。
   `binary_trees` 的对照串固定是 `393213` 与 `786423` 两行（深 16、三棵树，见 `benchmarks/classic/README.md` 的 result/work 两列）；`fib`、`merge_sort_pure` 的对照串取第一次 `std::nvm` 的 stdout 原样抄进读数行。
2. **退出码 0**；stderr 无诊断（`2>&1` 里没有 `error[`）。
3. 同一档 5 次墙钟的**离散**要记：`(max-min)/median`，超过 10% 在读数行写"离散大"。
4. `T_1 / T_S`、`T_S / T_P`、`T_1 / T_P` 三个比值同轮算出，缺一个不许只报另一个。

## 六、窗口预算

一次完整窗口（三程序 × P ∈ {1,2,4,8,16} × 每档 5 次 × 两次运行 = 150 次运行，
加等价性与探针）估计 **20–30 分钟**，主要取决于 `binary_trees` 的规模。

## 七、还缺什么

- **`T_S/T_1/T_P` 的时间段**（整进程墙钟 vs `opstats`）——**待决策者定**，见第一节；
- **重复次数**：本页取 5（预算不足 3），仓里没有定数；若要定数，请裁一句；
- **P 的上限**：以窗口那台机器的逻辑核数为准；超订档是否也要报，待定。