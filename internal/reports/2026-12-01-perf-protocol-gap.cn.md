# `perf-run.mjs` 的量测协议缺口：四个参数该插在哪，以及不补为什么读数不能横向比

**这一页是提案，不是实现。** 它只回答"缺什么、插在哪、三条做法各要付什么、推荐哪条"。
`scripts/perf-run.mjs` 的实现归决策者（铁律 18），本页**不动任何脚本**，也不改任何判据；
四个参数的语义与两个阈值一样，是"要求什么"，不是"怎么做到"。

## 0 一句话

比值闸门已经有算术（`scripts/lib/perf-ratio.mjs`）、有入口（`scripts/perf-run.mjs`）、有基准程序
（`test/tools/perf-ratio/anchor.c`），但**量测协议的四件（绑核、进程高优先级、高性能电源计划、负载与窗口证据）
一件都没有实现**；缺的不是"读数差一点"，是"窗口里发生了什么没人知道"——
而 `limits.anchorDrift` 唯一的凭据只有开头与结尾两次基准读数。

## 1 现状：入口、函数签名、它今天记了什么

`scripts/perf-run.mjs`（尖上 166 行，函数按行号）：

| 位置 | 签名 / 语句 | 作用 |
|---|---|---|
| `:51` | `function parseArgs(argv)` | 选项对象在 `:52`，逐个 flag 在 `:56-68`，校验在 `:70-71` |
| `:75` | `function buildAnchor(scratch)` | 用 `${CC:-cc} -O2` 编基准（`:78`） |
| `:84` | `function runAnchorOnce(anchor, metric)` | 一次基准读数：`spawnSync(process.execPath, [CHILD_CPU, '--', anchor])`（`:86`），墙钟在两头读（`:85,87`） |
| `:97` | `function readAnchor(anchor, metric, runs)` | `runs` 次取中位（`:99-100`） |
| `:103` | `function main()` | 起跑读数 `:109`、跑 runner `:115-119`、收尾读数 `:121`、比值与判定 `:128-131`、写表 `:133-143`、判红 `:146-163` |
| `:139` | `tableFrom(ratios, { metric, anchorMs, host: \`${os.hostname()} ${os.cpus().length} cpus ${os.release()}\`, limits })` | **唯一一处记录机器状态**：主机名、核数、内核 |
| `:158-160` | `--out` 报告 `{ metric, startMs, endMs, drift, verdict, unread }` | 报告里没有负载、没有窗口起止、没有核号 |
| `:166` | `process.exit(main())` | 三条退出路（0 红／1 红／3 不可比）都在 `main()` 里直接 `return` |

同一个仓库里还有**第二条**性能入口：`scripts/perf-gate.mjs`（1161 行，基线表 `test/perf-baseline.json` 在树上）。
它有一套"负载带"判据（`readLoad()` 在 `:480-492`，读 `/proc/loadavg`，Windows 上直接返回 `null` 并在比较时记
inconclusive），但**也没有绑核、没有优先级、没有电源计划**——它只有"窗口忙不忙"这一个维度。

两条入口的分裂本身也是个缺陷：同一台机器上，`perf-gate.mjs` 会用负载带说"这次不可比"，
`perf-run.mjs` 只会在首尾基准差超过 `anchorDrift` 时说"整轮不可比"，两者的判据不同，读者不知道该信哪一条。

## 2 四个参数：逐条插入点

参照实现是 `benchmarks/e8-commit/run_e8_commit.ps1`——它是尖上**唯一**把四件做全的脚本。

### 2.1 绑核

- **参照**：`:26-27` 参数 `-FirstCore 24 -CoreCount 4`；`:38-39` 算出位掩码
  （`$affinity = $affinity -bor (1 -shl ($FirstCore + $i))`）；`:83` `$process.ProcessorAffinity = [IntPtr]$affinity`。
- **插入点**：`parseArgs` 的选项对象 `:52` 加 `firstCore`/`cores`（flag 在 `:56-68` 里照现有形状加一行）；
  真正"设"的位置不在 spawn 调用上——见下面的技术约束。
- **技术约束**：Node 没有设 affinity 的 API，`child_process` 的选项里也没有。可行的两条：
  ① Windows 用 `cmd /c start /affinity <hex> /wait <exe>` 在**创建时**设（`start` 支持 `/affinity`）；
  ② 让**父进程**先设好，子进程继承（Windows 与 Linux 上 affinity 掩码都随 fork/exec 继承）——
  但 ② 仍需要父进程有能力设，Node 自己做不到，得由外部启动器设。
- **注意**：`runAnchorOnce` `:84` 与 `main()` 的 runner `:115-119` 是两条 spawn 路径，
  若走 ① 则两处都要改；走 ② 则一处都不改，但 `perf-run.mjs` 必须知道自己"已被启动器设好"。

### 2.2 进程高优先级

- **参照**：`run_e8_commit.ps1:82` `$process.PriorityClass = [System.Diagnostics.ProcessPriorityClass]::High`；
  Linux 侧的先例是 `benchmarks/rq2/c1_jit_invoke.py:162`（`subprocess` 的 `HIGH_PRIORITY_CLASS` creationflags）。
- **插入点**：与 2.1 同一处（要么在创建时给，要么父进程设好让子进程继承）。
- **技术约束**：`spawnSync` 是同步阻塞的，等它返回时子进程已经跑完 ⇒ **不能在 `spawnSync` 之后拿 pid 再设优先级**；
  要么在创建时给（creationflags / `start /high`），要么设在父进程上。
  `os.setPriority()` 只作用于能拿到 pid 的活进程，与 `spawnSync` 这条路不搭。

### 2.3 高性能电源计划

- **参照**：`run_e8_commit.ps1:56-57` 先 `powercfg /getactivescheme` 记下原方案，再
  `powercfg /setactive SCHEME_MIN`（"高性能"）；`:113-115` 按原 GUID 恢复。
- **插入点**：`main()` 起点（`:104` 之后、`:109` 第一次基准读数之前）设；
  恢复必须**包住所有退出路**——现在三条退出路（`:110`/`:122` 的 usage 退出、`:137` 的不可比、
  `:162-163` 的判红）都是直接 `return`，`process.exit(main())` 在 `:166`，
  所以要么把 `main()` 的调用包进 `try/finally`，要么在每一条 `return` 前恢复（前者明显更稳）。
- **注意**：`powercfg` 只存在于 Windows；Linux 上对应的是 `cpupower frequency-set -g performance`
  （e8 那套是 Windows 实现，Linux 侧尖上没有对应脚本）。

### 2.4 负载与窗口证据

- **参照**：`run_e8_commit.ps1:44-47` `Get-CimInstance Win32_Processor | Measure-Object -Property LoadPercentage`
  → `:71` 每次 run 前采一次 → `:107` 逐行写 `load_pct`；`:60` 记 `windowStart`（窗口起点）。
- **插入点**：`tableFrom(...)` 的第二个参数（`:139`）里加 `window: { start, end, loadPct: [...] }`，
  以及 `--out` 的报告对象（`:158-160`）同样加。
  表结构的注释定义在 `scripts/lib/perf-ratio.mjs:12-21`（`schema`/`metric`/`limits`/`anchor`/`ratios`），
  **加字段要在那一页同步写**，否则下次读表的人不知道多出来的键是什么。
- **一条额外的读数缺口**：`readAnchor`（`:97-101`）只在**整轮开头与结尾**各量一次基准。
  窗口中间被别的活占用几分钟，首尾两次可能都正常，`anchorDrift` 一点都看不出来。
  `run_e8_commit.ps1` 的做法（每个 run 前采负载、逐行记）才是能把"中间变忙"抓到的形状。

## 3 不补会怎样

**(a) 现在的读数不能横向比。** 四个缺口各自对应一种无法归因的差异：

- 未绑核 ⇒ 进程会被调度器在核间迁移，跨 NUMA 与超线程兄弟，缓存命中率与频率都跟着变；
- 未设优先级 ⇒ 与宿主上别人的构建、别人的计划抢核（本仓库一台宿主同时跑多条车道是常态）；
- 未设电源计划 ⇒ 频率随省电策略与负载变化，同一份代码两次能差几成；
- 未记负载与窗口 ⇒ 两次读数差 30% 时，**无法区分"代码变慢了"与"窗口里进来了别的活"**。

`anchorDrift`（默认占位 `0.2`，`scripts/lib/perf-ratio.mjs:16`）是唯一凭据，而它只是首尾两点之差：
它抓得到"整轮单调变忙"，抓不到"中间被占用"，也抓不到"两个窗口本身安静程度不同"。
所以两个不同机器、不同日期、不同人跑出的读数**互相不可比**；同一台机器上前后两轮也只有"都过了 anchorDrift"这一条弱证据。

**(b) 不能进论文。** `docs/design/testing/README.cn.md:36` 的裁定是：绝对时间只出自工作站，
**把测量进程钉在固定核上、进程高优先级、电源计划设高性能、窗口里不跑别的，核号与负载随读数一起记**；
同页 `:42` 写明"性能读数不进闸门"。四件缺一件，读数就不满足那条口径——它可以当"形状参考"，
不能写进论文、也不能当"快了多少"的依据。

**(c) 两条入口判据分裂，`perf-ratios.json` 也还不在树上。** 现阶段就算补上协议，
没有基线表（`test/selection/perf-ratios.json` 不在尖上）闸门也只能记账不能判红；
而补协议的顺位在它**之前**——先让读数可比，再记基线。

## 4 三条候选做法与代价

| 做法 | 动什么 | 代价 | 判断 |
|---|---|---|---|
| **A. 直接改 `perf-run.mjs`** | 加四个 flag、在 `main()` 设协议、`try/finally` 恢复、证据字段 | 改决策者的文件（铁律 18）；一个原本"只编排、不碰平台"的 166 行脚本会长出 Windows/Linux 平台分支；`spawnSync` 形状与"创建时设属性"不兼容，得引入外部启动器或改写两条 spawn 路径 | 改动最集中，但把平台细节塞进了不该有的地方 |
| **B. 包一层 harness**（新脚本设协议 + 调 `perf-run.mjs` + 恢复） | 新增一个脚本（`scripts/perf-window.ps1` 或 `scripts/perf-run-window.mjs`）；**`perf-run.mjs` 只加一个参数** `--window <json>`：读一份"协议已满足"的证据、原样写进表与报告，缺失或声明不一致就整轮记不可比 | 两处要改（新脚本 + `perf-run.mjs` 的一个参数）；要定一个证据 schema | **推荐**，见下 |
| **C. 只在工作站侧手工包**（不入库） | 无 | 代码量 0，但不可复现、无证据、跨人不可信；`anchor.host` 字段无法验证协议；与"比值表进仓库"的判据冲突 | 只能当过渡，不能当交付 |

### 推荐：B 的最小形状

把"设协议"与"记证据"分开：**harness 负责设与恢复，`perf-run.mjs` 只负责把证据写进表和报告**。

1. 新脚本（PowerShell，与 `benchmarks/e8-commit/run_e8_commit.ps1` 同族、可直接复用它的写法）：
   `powercfg` 设/恢复、`ProcessorAffinity`、`PriorityClass = High`、逐段采 `LoadPercentage`、
   记窗口起止；然后把 `perf-run.mjs` 作为**子进程**启动（子进程继承已设好的 affinity 与优先级）。
2. `perf-run.mjs` 只加**一个**参数 `--window <evidence.json>`：读取并校验（核号在不在、电源计划是不是高性能、
   负载采样是否完整、窗口起止是否覆盖本轮），然后写进 `tableFrom` 的第二个参数（`:139`）与 `--out`（`:158-160`）；
   没有这个参数时行为**完全不变**，不会把既有读数一夜之间判成不可比。
3. 证据字段的 schema 写在 `scripts/lib/perf-ratio.mjs:12-21` 那段注释里，与 `limits`/`anchor` 并列。

**为什么推荐它**：① 决策者的文件只加一个参数、一个校验点，语义单一（"我只记录，不设"）；
② 平台相关代码（`ProcessorAffinity`/`powercfg`/`HIGH_PRIORITY_CLASS`）落在新脚本里，
与 `run_e8_commit.ps1` 同一个族，写法和行号都能照抄；③ 证据进表之后，`anchorDrift` 不再是唯一凭据，
"中间变忙"与"机器状态不同"都能在读表时看出来；④ 可降级：不带 `--window` 就是今天的行为。

**A 的致命点**（不只是"改了决策者的文件"）：`spawnSync` + "创建时设属性"不兼容。
要让 anchor 与 runner 两条 spawn 路径都带上 affinity 与优先级，要么全改成 `start /affinity /high /wait` 的
外包装（`perf-run.mjs` 从此依赖 Windows 的 `start` 行为），要么改写这两条路径的进程创建方式——
这已经不是"加四个参数"了。

## 5 落地顺序（给决策者的一页）

1. 定**证据字段的 schema**（加在 `scripts/lib/perf-ratio.mjs:12-21`，与 `limits` 并列）——这是"要求什么"，归决策者；
2. 实现 harness 一侧 + `perf-run.mjs` 的 `--window` 参数——**另一格**，本页不做；
3. 工作站静窗口里跑一轮 `node scripts/perf-run.mjs --camel <安装>/bin/camel --metric cpu --update-baseline`，
   把生成的 `test/selection/perf-ratios.json` 提交；
4. 用 `test/tools/perf-ratio/ratio-experiment.mjs` 量出两个阈值，替换表里的占位值（现在 `ratio: 1.5`、
   `anchorDrift: 0.2` 只是占位，`perf-ratio.mjs:16` 与 `perf-run.mjs:42-44` 都这么写着）。

## 6 本页没有做的事（边界）

- 没有改 `scripts/perf-run.mjs`、`scripts/lib/perf-ratio.mjs`、`scripts/perf-gate.mjs` 或 `benchmarks/` 下任何文件；
- 没有跑任何性能读数（构建机不量时间，工作站静窗口未申请）；
- 没有替换任何阈值、没有写 `test/selection/perf-ratios.json`；
- 没有裁决 `perf-gate.mjs` 与 `perf-run.mjs` 两条入口该留哪条——那是另一格的事，本页只记录了它们判据分裂这一事实。