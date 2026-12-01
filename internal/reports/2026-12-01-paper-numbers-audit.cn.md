# 论文要引的数字：四列核对（只读审计）

**这份页只做一件事**：把论文要引的每个数字核成四列——**程序/用例路径**、**跑它的脚本或命令原文**、**定义（算什么、单位、窗口条件）**、**可重跑（是 / 否 / 只在工作站）**——然后只给三档判定。不评价论文写法，不改任何报告页，不补写缺着的脚本。

**源清单（本审计读了的）**

- `internal/reports/2026-11-30-12h-table-three-columns.cn.md`（三列表，W1–W11 各行与 §格 1–8）；
- `internal/work/cc-eval-readings/history.md` 的逐条现状段（`:128-139`，W1–W11 十一条）；
- 带具体数值的报告页：`2026-11-30-rq1-camel-column.cn.md`、`2026-11-30-w9-library-table.cn.md`、`2026-11-30-w8-saturation-vs-greedy.cn.md`、`2026-11-30-w5-rq2-ablation-readings.cn.md`、`2026-11-30-w4-take-and-run-readings.cn.md`、`2026-11-30-w11-inline-at-precondition.cn.md`、`2026-11-30-startup-profile.cn.md`、`2026-11-30-profile-two-gauges.cn.md`、`2026-11-30-slow-layer-sweep.cn.md`、`2026-11-30-test-time-breakdown.cn.md`、`2026-11-30-night-readings.cn.md`、`docsgen/w10-throughput/reading-2026-11-30.cn.md`。

**判定三档**

- **齐**：四列都有，且**可重跑 = 是**（在仓库里能按原命令重跑，不需要独占窗口）。
- **缺定义**：数字和程序在，但"算什么 / 单位 / 窗口条件 / 程序路径"至少缺一项，别人照着做会得到不同的东西。
- **缺脚本或不可重跑**：跑它的脚本或命令在本机/仓库里查不到，或只能在工作站上跑，或**根本没有数字**。

**命令在哪台机器上跑（照抄前先看这一条）**：构建机上**没有 `pwsh`**（`command -v pwsh` 为空）。所以本页"命令"一格里**以 `pwsh` 开头的只能在 Windows 侧执行**（工作站或 Windows 构建侧），照抄到构建机上只会得到"命令不存在"；写成 `node …` 的（`node test/tools/run-tests.mjs …`、`node scripts/test.js …`、仓里的 `*.mjs`）在构建机上直接跑。同一件事两处都有时，格子里会注明哪一侧。

---

## 1 汇总（24 行）

| 判定 | 行数 | 行号 |
|---|---|---|
| 齐 | 11 | W1-1、W8、W9-1、W9-2、W10-1、W10-2、§3-2、§3-4、§4-2、§4-3、§4-5 |
| 缺定义 | 0 | —（无） |
| 缺脚本或不可重跑 | 13 | W1-2、W1-3、W2、W3、W4、W5、W6、W7、W11、§3-1、§3-3、§4-1、§4-4 |

三个数是按 §2 的 24 行**逐行数出来的**：脚本读每一行的最后一格（判定），`齐` 含改判 `可重跑` 的 W1-1、W10-1 与 W9-1；不照抄任何别处给的数。**11 + 0 + 13 = 24**，这是 §5 开头那条规则落地、并经 `D-1201-058` ⑧ 最后两笔改判之后的数：W2、§3-1、§3-3 从 `缺定义` 改判 `缺脚本或不可重跑`，§3-2 改判 `齐`，**§3-4 由 `缺定义` 改判 `齐`**（定义与命令已在 `2026-12-01-paper-numbers-recount.cn.md` §1.3 写死、两棵树 `residue=0` 可重算），**W9-1 由 `缺定义` 改判 `可重跑`**（按裁定授权重算：饱和行 `25 / 8 274`，旧记录值 `19 / 8 526` 留痕标注不可复现）。**缺定义归零**，总数仍是 24——两行都移进 `齐`，没有一行消失。

---

## 2 W1–W11（15 行；W1 拆三行，W9/W10 各拆两行）

| # | 论文要引的数字 | 程序 / 用例 | 脚本或命令（原文） | 定义（算什么、单位、窗口） | 可重跑 | 判定 |
|---|---|---|---|---|---|---|
| W1-1 | 36 格 `exec_ms` 中位：a1 fib `fvm 32,692.3` / `jit 994.8` / `cpp 605.8`；b4 sieve `fvm 968.6` / `cpp 1,882.1`（12 程序 × 3 后端） | `benchmarks/rq1/matrix/programs.tsv` 的 bench 尺寸 + `benchmarks/rq1/matrix/*.cml`（a1/a3/a4/b1/b4/c1/c2/c4 在树里） | 页 `2026-11-30-rq1-camel-column.cn.md:13`：「口径复刻自 `benchmarks/rq1/matrix/run_cell.sh`；工作站**没有 bash**，驱动用 PowerShell 写成（`D:\Temp\w1-rq1\run_cell.ps1`），`--time-phases` 的解析仍用仓库的 `phases.mjs`，cpp 列用 `CAMEL_TIME=1` 读 `camel-time exec_ns`」 | `exec_ms` = 进程内执行时间，毫秒；每格 3 次取**中位**并给 min–max；绑核 `2,3`、`High`、高性能电源计划、窗口 **2026-11-30 16:03:31–16:25:28**；`[load]` 72 样本（queue 0–2、cpu 3.6–35.4%） | **部分**（两个驱动现在都在尖上；但 36 格的 `exec_ms` 只能在负责人工作站量——绑核 `2,3`、`High` 优先级、高性能电源计划、独占窗口，构建机一件都做不到，所以**时间列 `不可比`**；`status` 列已在构建机上核过。见 §7「合入之后」） | **可重跑**（仍缺的产物是 `matrix-bench.csv`，见页末「后续更正」） |
| W1-2 | §5a `prl` 12 格中位：a1 `40,631`、c4 `65,636`、c1 `45,319`（极差 44.04–49.71 s）；`prl/fvm` 1.24/2.01 等比值 | 同上 12 程序 | `D:\Temp\w1-rq1\cells-prl-reps3.csv`（原始 36 行，页面引用）；驱动同 W1-1 | `prl` 中位与 3 次极差，ms；**宽度 `cores=2`**；窗口 16:49:16–17:02:53（树 `ae852e3c0b`）；c1 格页内自判**不可比**（10 样本、极差 47.5%） | 只在工作站 | **缺脚本或不可重跑** |
| W1-3 | 同批其它列：`frontend_ms` 12.7/13.3/12.5；`startup_ms` 16.7–17.9（fvm）；`compile_ms` 1,592（1,474–2,058） | 同上 | `cells-{fvm,jit,cpp}-reps3.csv`（同驱动） | `frontend_ms` = parse+compile+encode；`startup_ms` = 执行以外的部分；`compile_ms` = clang++ 编译，ms；窗口 16:03:31–16:25:28（树 `ae852e3c0b`） | 只在工作站 | **缺脚本或不可重跑** |
| W2 | E8 提交段计时：改前 3.54–3.65 s、改后 3.56–3.80 s（200 步；7.39 s 为负载尖峰） | 页只写段名 **`grow.stage8_causal_attn`**；**没有程序路径**（本审计 `git grep stage8 -- benchmarks/rq2 benchmarks/rq3` 无命中） | 页里没有命令原文（只写"与 `gc_soak`/`graph_space_grad` 同一窗口"） | ① **量**：`grow.stage8_causal_attn` 在 200 步训练里**提交段**的墙钟，单位秒；改前 3.54–3.65、改后 3.56–3.80，7.39 是负载尖峰。<br>② **怎么算**：程序在尖上——`showcase/c3-char-transformer/grow/stage8_causal_attn.cml`（头注释 `:23` 的跑法 `camel showcase/c3-char-transformer/grow/stage8_causal_attn.cml`；入口 `main(count: int)`，200 是 `--arg count=200` 给的步数）；**但"提交段"从哪一刻算到哪一刻、以及 `lane/commit-walk` 那次测量的脚本与命令都不在尖上** ⇒ **缺，需补**（补：测量脚本与取时点的定义）。<br>③ **口径与边界**：单位秒；样本是两条列区间、不是中位；窗口与 `gc_soak`/`graph_space_grad` 同一窗口，两次都 `[load] WARNING 1m load 32–46 > 8` ⇒ 页自判**该判据没有正读数**、按"不劣化"记；**构建机不可作计时**，同程序重跑只能复核它跑得动（末行 `causal done steps=200`），不能复核这三个秒数。树：改前 `81d06b2a59`、改后 `248bcdc728`。 | 只在工作站 | **缺脚本或不可重跑**（定义已齐；提交段的取时点与测量脚本不在尖上） |
| W3 | P1、`fvm:bytecode`、调用阶段开销 | 未记 | 无 | 无 | 否 | **缺脚本或不可重跑**（history `:131`「探针读数未整篇收口」） |
| W4 | `T_S/T_1/T_P` 与 `T_1/T_S ≤ 1.1`、`T_4=41.6 ≥ T_1=37.2`（taken=8） | 页内用例（`prl` C 类） | 页内有测量脚本，但 142/150 轮 `load > 5` ⇒ 全页标"**非窗口·配对比值**" | 比值与绝对时间；页内明确"**绝对值不可比**"；窗口 04:40:10–04:41:23（树 `a160d8b60e`） | 只在工作站（要独占窗口） | **缺脚本或不可重跑** |
| W5 | RQ2 累加消融 C0 fvm / C1 #jit / C2 #gpu / C3 ORT | `benchmarks/mlp/model.cml`（页 `:35`） | 窗口口径在页 `:52-61`（8 条），**数字未填**（"读数在窗口里填"） | 五段拆分 + 窗口条件写清 | 否（未做：C1 顺序取消，`lane/c4-ort-comparison` 落后 112+） | **缺脚本或不可重跑**（**没有数字**） |
| W6 | RQ3 表（Lang 遍 vs C++ 版、阶段错误发现、库规模） | `lane/w6-rq3`（已合入尖） | 读数页**在仓库里**：`internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md`（4433 个程序、逐桶计数；另有 `internal/reports/cc-eval-prelim/2026-11-28/`）。缺的是**跑出它的驱动脚本**（`git grep '4433'` 在 `*.mjs` / `*.js` / `*.ps1` 里 0 命中）与**定版读数**（该页自称"初步版，不是定版读数"） | 无 | 否 | **缺脚本或不可重跑**（**缺驱动脚本 + 定版读数**） |
| W7 | fvm 对 CPython、jit 对 Node、cpp 对 g++ | 未记 | 无 | 无 | 否 | **缺脚本或不可重跑**（history `:134`「无枝，未做」） |
| W8 | 两路重写逐字段：p1 `45/17`、p2 `55/25`、p3 `36/13` **IDENTICAL**；`svm 115`、`spectral_norm 415/208/601` 仍在 `rewrite::extract` 内部错 | `benchmarks/rq1/spectral-norm/model.cml`、`internal/reports/w8-instruments/p{1,2,3}_*.cml`、`test/cases/modules/nn/svm.cml` | `node benchmarks/cc/perf-w/w8-field-equality.mjs`（在尖上） | 12 个 `GRAPH_STATS` 字段逐字段比（graphs/nodes/edges/opers/direct_calls/indirect_calls/closures/branches/loops/eaches/bytes/specializations）；两路命令写死在脚本里（贪心 `std::cxx::algebra std::cxx::inline std::cxx::fold std::cxx::cse std::cxx::dce std::fvm`；饱和 `std::cxx::saturate rewrite::extract cost=rules::nodes …`） | **是** | **齐** |
| W9-1 | 库规模五行：求导 `39 文件/35,785 行`、量化 `1/72`、ONNX `22/15,164`、饱和优化器 **`25/8,274`**（旧记录值 `19/8,526`——原文不在仓库、不可复现，见"可重跑"格与 §8）、vmap `5/1,847`；规则条数 `203 / 1 / 67 / 37+6 / 27` | `src/stdlib/**` 的文件集。**文件单位** = `git` 跟踪的单个文件（`git ls-tree -r` 的一行）；**行单位** = `(Get-Content -LiteralPath <f> \| Measure-Object).Count`（每个 `\n` 一行，**含空行、注释、文件末无换行的最后一行**；`Measure-Object -Line` 不数空行，**不用**）。五行的清单生成表达式：求导 = `git ls-files -- src/stdlib/autodiff` ＋ `autodiff.cml`、`vjp.cml`、`rulesets/jvp.cml`、`rulesets/transpose.cml` ＋ `git ls-files -- src/stdlib/transforms` 里匹配 `jvp`、`split`、`transpose` 的（页 `:35-38` 原文）；量化 = `rulesets/int8.cml`；ONNX = `onnx.cml` ＋ `git ls-files -- src/stdlib/onnx`；vmap = `rulesets/vmap.cml` ＋ `transforms/**` 里匹配 `vmap` 的；**饱和 = `git ls-files -- src/stdlib/std/cxx/opt` 去掉 `defun/`、`devirtualize/`、`specialize/` 三个子目录，＋ `opt.cml`、`rules.cml`、`rewrite.cml`、`laws.cml` 四个具名文件**（按 `D-1201-058` ⑧ 授权重算：21 个 C++ 文件 / 6 667 行 ＋ 4 个 cml / 1 607 行 = **25 / 8 274**） | 页 `:33-50`「每列的计数命令」原文：`git ls-files -- src/stdlib/autodiff`、`Get-Content … \| Select-String '^\s*(export\s+)?rule\s'`、`Select-String '^\s*add\("([^"]+)",'`。**`-Backends` 不适用**：这一行是静态计数——不启动 `camel`、不进 plan、不挑后端，所以没有能填 `-Backends` 的命令；凡静态计数行都写"不适用" | 文件数/行数（cml 与 C++ 分列）、`rule` 行数、注册表 `add("…")` 条数；**计数树** `D:\Temp\cap542` @ **`3d2cd2625a`**（`git cat-file -e 3d2cd2625a` rc=0）；**不计启动时间**——没有进程被启动，量的是源码文本，与机器、负载、后端、构建模式全无关，换机器重数必须逐位相同 | **是**（五库全部可重跑：求导/量化/ONNX/vmap 已逐项对上；饱和按上式重算得 **25 / 8 274**，旧记录值 `19 / 8 526` 只留痕、不再作数）

**2026-12-01 在当尖 `09678ed8e8` 上按同一套表达式重算（`D-1201-070 ⑧(b)`）**：**文件数一个未变，三个库的行数长了** ⇒ 页上那三个数是**真漂移**，不是定义没对齐：

| 库 | 文件 | 行（当尖） | 行（页上 / 审计树 `3d2cd2625a`） | 差 |
|---|---|---|---|---|
| 求导（五部分） | 39 | **36,168** | 35,785 | +383 |
| 量化 | 1 | 72 | 72 | 0 |
| ONNX | 22 | **15,822** | 15,164 | +658 |
| 饱和 | 25（C++ 21 + cml 4） | **8,370**（6,719 + 1,651） | 8,274（6,667 + 1,607） | +96 |
| vmap | 5 | 1,847 | 1,847 | 0 |

**同一套表达式在审计树 `3d2cd2625a` 上逐位相等**（39/35,785、10/6,456、1/72、22/15,164、5/1,847、25/8,274）⇒ **定义是对的、可照抄**。**求导那一行两种读法**：五部分 **39 / 36,168**（当尖）vs 只 `autodiff/` 子树 **10 / 6,456**（当尖与审计树同一个数）——**正文用五部分，并把子树并排写在括号里**（只报子树会把规则与变换两翼丢掉）。**正文的数取冻结树那天的重算值**，写法："39 文件 / 36,168 行（其中 `autodiff/` 子树 10 文件 / 6,456 行）"（行数按冻结树更新）。 | **可重跑**（`D-1201-058` ⑧ 授权重算：定义补齐、清单表达式可照抄；旧数 `19 / 8 526` 标注"原文不在仓库，不可复现"） |
| W9-2 | 27 模块运行时算子 **455**；逐模块（`math 96`、`tensor 110`、`graph 70`、`json 37`、`rewrite 18` …）与声明面并列。**2026-12-01 更正**：旧页写 **454**（`graph 69`），而仓库里的 CSV 在 `09678ed8e8` 上复现且**逐字节相同**、求和为 **455**（差的就是 `graph 70`）；CSV 自 `61669c5f82` 落地后未再改 ⇒ 页上的 454 是更早一棵树的读数 | 每模块一个 `import <module>` 程序（脚本生成到临时目录） | `node benchmarks/cc/perf-w/w9-module-operators.mjs`（在尖上；**不带 `--bin` 时按平台解析，没有二进制 `exit 2` 拒跑**） | 计数对象 = `camel inspect --ops` 输出里 `"module":"<m>"` 的行数（运行时注册表），与 `src/stdlib/<m>.cml` 的 `#op`/`export func` 声明面并列；`verify` 按 `D-1130-338 ③` 记 n/a | **是** | **齐** |
| W10-1 | 匹配/改写吞吐四档（40 / 400 / 3000 / 6000 节点档） | `benchmarks/w10/gen_w10.mjs` 生成的程序 | `node benchmarks/w10/gen_w10.mjs --nodes N --out <scratch>`（页 `:22`；**`--nodes` 正是脚本接受的名字**，另三个是 `--rounds` / `--out` / `--name`，见 `benchmarks/w10/gen_w10.mjs:32-46`——写成别的名字会 rc=1 打 `gen_w10: unknown argument`） | 一个 rep = **算子自己量到的跨度**（不是脚本两头读钟）；时间列工作站独占窗口 **18:35:43–18:45:09**；页 `:8-10` 硬约束：**40 档（[load] 中位 17、峰 18）不得引作"与规模无关"**，只有 400/3000/6000 三档可支撑 | **是**（合入后重跑过：尖上 `gen_w10.mjs` 生成的四档在构建机上跑出 `visited` / `rewrites` / `rounds`，与 `docsgen/w10-throughput/w10-throughput.csv` 四档全对；**时间列 `不可比`**——构建机是共用机，`seconds` 只是算子自己的跨度。见 §7「合入之后」） | **可重跑**：按原命令跑 40/400/3000/6000 四档，`visited`/`rewrites`/`rounds` 与 `docsgen/w10-throughput/w10-throughput.csv` 逐列相等 |
| W10-2 | `gt10k` 三格：**取不到**——数组字面量 10 000 元素 `std::stats` 只报 **5** 节点；链式 **10 004** 节点上 `opt::fold`、`opt::cse` 120 s 内不返回，`std::cxx::inline` 返回但 **Δ0** | 脚本生成的 `benchmarks/cc/perf-w/gt10k.cml` / `gt10k-chain.cml` | `node benchmarks/cc/perf-w/w10-gt10k.mjs --shape literal\|chain --target 10000 --budget 120`（在尖上；**这条会真跑 `camel`，不是干跑**：`--bin` 指向的 `camel.real` 先被 `sizeToBand` 反复调用来把节点数拱进档，再为三个 pass 各起一次；`--budget` 只是**每个 pass 的秒数上限**，`--budget 1` 只把那三次缩到 1 s，`sizeToBand` 那段没有超时） | 进档条件 = `std::stats` 的 raw `nodes` ≥ 10 000；每遍 120 s 预算，超时记"not measured: the pass had not finished in 120 s" | **是**（合入后重跑过：literal **5** 节点、chain **10 004** 节点、`std::cxx::inline` 前后同 **10 004** ⇒ Δ0、`opt::cse` 120 s 内不返回；`opt::fold` 首轮超时、复跑在本机是 OOM——数字与判定不动，机制见 §7「合入之后」） | **齐**（读数本身是"取不到"，CSV 在枝上，可重跑） |
| W11 | 无数字（训练后量化：程序自己选时机） | — | — | 前提已证伪（`graph.inline` 拒绝带捕获闭包、`std::defunctionalize` 对同一族同样拒绝）⇒ **判不做，没有数字、也没有可跑之物**：论文不得引用 W11 数字，`std::defunctionalize` 对同一族同样拒绝 ⇒ **前提不成立** | 否 | **缺脚本或不可重跑**（判"不做"；论文不得引用 W11 数字） |

---

## 3 十二小时表里带具体数值的行（4 行）

| # | 数字 | 程序 / 用例 | 命令 | 定义 | 可重跑 | 判定 |
|---|---|---|---|---|---|---|
| §3-1 | `std::opt` 预算悬崖：`B=1024→2048`，节点 `495→4204`、`0.32 s→51.3 s` | 页未给程序路径 | 页未给命令。**本行那次读数的树与计时方式已有一份记录**：`docsgen/paper-numbers-recount` 的 `internal/reports/2026-12-01-paper-numbers-recount.cn.md` §3（未合，合入前在尖上查不到）；同一笔还记下尖上的有界读数：节点 **467 / 1477 / 4043**（界 `B+200` = 1224/2248/4296，三份 stdout 都以 `8660` 结尾）、条目耗时 **205.9→211.0 / 357.3→368.5 ms / 1.89→1.92 s**（构建机、不可比）。命令在尖上：`node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/opt/budget_bound.plan.toml`（**在构建机上直接跑**，3 条；要钉后端那一步才用 `pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan … -Backends fvm`，**Windows 侧**） | ① **量**：`std::opt` 在 `growth_budget=B` 下留下的程序**节点数**（`std::stats` 的 `GRAPH_STATS.nodes`）与同一次运行的**墙钟秒数**；本行是 B=1024→2048 时 495→4204 节点、0.32→51.3 s。<br>② **怎么算**：配方在尖上——`camel test/cases/opt/generic/budget_bound.cml "std::opt growth_budget=B" std::stats std::fvm`，节点数读 `GRAPH_STATS` 的 `nodes`；计划 `test/plans/feat/opt/budget_bound.plan.toml` 的 `budget_bound.1024/2048/4096`（`:14`/`:32`/`:50`）就是 B 取三个值的三条命令，`verify_script` 断 `nodes <= B + 200` 且 stdout 以 `8660` 结尾。**本行那次读数用的树与计时方式（谁掐的表）没有记录** ⇒ 节点数可复按、**墙钟不可复按，缺，需补**。<br>③ **口径与边界**：单位 = 节点（个）与秒；节点数确定性、墙钟不是；495→4204 是**修前**的缺陷读数（记账按轮前尺寸），尖上同三条条目现在**已绿**（`internal/reports/2026-12-01-promotion-104-durations.tsv`：240.5/397.4/1888.7 ms）⇒ 今天按配方重跑给的是**有界值**、不是 495/4204；构建机 `[load]` 高时不可作计时。 | 否 | **缺脚本或不可重跑**（定义已齐；那次读数的树与计时方式没记录） |
| §3-2 | `model_run_mlp`：`[PASS] 425.24 ms`、三跑 `154/148/3`、五数 stdout `43 B` | `test/cases/modules/onnx/model_run_mlp.cml`（用例在 `test/plans/probe/onnx_model_run.plan.toml`） | 页里没有命令原文；可重跑的命令**在构建机上直接跑**：`node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/modules/onnx.plan.toml`（123 条；`probe/onnx_model_run.plan.toml` 是另一条单条目计划，同法换路径） | ① **量**：五个数——direct、run、again、`abs(run−direct)`、`abs(again−run)`（用例按此序打印），与两条判据 `abs(run−direct) / max(1, abs(direct)) ≤ 1e-5`、`again−run == 0`；`425.24 ms` 是同一次计划跑里该条目的**耗时列**、不是判据；`154/148/3` 是同跑计划的 `[SUMMARY] total/pass/fail`（03:47、03:57、04:14 三次都是这一组）。<br>② **怎么算**：`camel-remote.ps1 -Path <树> -Plan test/plans/feat/modules/onnx.plan.toml -Jobs 8`；五数用 `-FetchFile pass/modules.onnx/model_run_mlp/stdout.txt -FromThisRun` 拉回（日志目录用计划的 `id`）；条目在 `test/plans/feat/modules/onnx.plan.toml:3342`（页里引的 `:3231` 在当尖已漂到 `:3342`），判据在 `:3350-3363` 的 `verify_script`。<br>③ **口径与边界**：相对误差的分母是 `max(1, abs(direct))`（`abs(direct) < 1` 时退化为绝对差，不是逐元素取最大）；ms 只属耗时列；`skip_unless` 查 `$CAMEL_HOME/lib/*onnxruntime*`，缺库的机器上条目被跳过、不算绿也不算红；那次 host `[load] 52.7→65.04` ⇒ **425.24 ms 不可作纵向比较**，可比的只有 1e-5 与 0 那两条判据。 | 是（构建机） | **齐**（三问全 yes：量、尖上的命令与条目 `:3342`、口径与退化都写了） |
| §3-3 | `fannkuch_v1_original` 在默认降低上 `n=2/3/4` 首跑与重跑都超时（`n=3/4` 探针上限 240 s） | 页写 `fannkuch_v1_original`，**没给用例路径** | 页未给命令（"探针"未命名）。**补齐的条目在尖上**：`test/plans/regress/nested_loop_stale_read.plan.toml` 共 **7 条**（`nested_loop_counter_in_index` + `fannkuch n=2..7`），其中 `:58/69/80` 是 `fannkuch_n2/n3/n4`，断 `-1/1`、`2/2`、`4/4`，上限 20000/20000/60000 ms；在当尖 `ec6893f897` 上跑 `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/regress/nested_loop_stale_read.plan.toml` ⇒ **7/7 通过**（`[SUMMARY] total: 7, pass: 7, fail: 0`，26.6–159.3 ms）。同笔的读数在 `2026-12-01-paper-numbers-recount.cn.md` §2：`n2` 28.9–36.6 ms、`n3` 31.6–34.5 ms、`n4` 31.5–35.9 ms（构建机、不可比）。**240 s 阈值只在 `review-1127` 上**，尖上没有；今天重跑读的是已修的终止性，不是当年的超时 | ① **量**：用例在**默认降低**上跑 `n=2/3/4` 是否**终止**（单位 = 秒/超时阈值）；本行读数是三个 n 都超时，且**首跑与重跑都超时**。<br>② **怎么算**：`camel test/cases/consistency/new_values/fannkuch_v1_original.cml --arg n=<N> std::nvm`（尖上同形的三条在 `test/plans/regress/nested_loop_stale_read.plan.toml:19/30/41`：`fannkuch_n5/n6/n7`，断 `11/49/228` 与 `Pfannkuchen(N) = 7/10/16`）；**探针条目已在尖上**（`test/plans/regress/nested_loop_stale_read.plan.toml`，7 条，当尖 7/7 通过），**240 s 阈值仍只在 `review-1127` 树上**（补：`fannkuch_n2/n3/n4` 三条条目与阈值）。<br>③ **口径与边界**：超时阈值 240 s；样本 = 首跑 + 重跑（两次都超时才记）；读数时 `load` 40–70 ⇒ 不是负载把大尺寸顶掉；**该缺陷已修**（用例头 `fannkuch_v1_original.cml:5-11` 写"found and fixed"，尖上 n=5/6/7 绿）⇒ **今天重跑不会再超时**，这一行是修前读数，不可当现值。 | 否 | **缺脚本或不可重跑**（定义已齐；`n=2/3/4` 的探针条目与 240 s 阈值只在 `review-1127` 树上） |
| §3-4 | SSA residue：词边界 **64 行**、无边界 **1295 行**，residue=0 | 页 `2026-11-30-ssa-residue-what-was-counted-and-why-there-is-none.cn.md` | 本审计**未在该页核到命令原文**（只核到 12h 表的转述） | ① **量**：`src/**` 里匹配 `ssa` 的**行数**，两种数法：**词边界** 64 行（`passa*`/`neces*` 不算）、**无边界** 1295 行；外加 `residue = 0` 这个结论。<br>② **怎么算**：无边界那条的命令原文在 `internal/reports/2026-11-30-tonight-readings-index.md:150`：`git grep -ci 'ssa' -- src` → 1295 行（差 1231 行是 `passa*`/`neces*` 的误命中）；词边界 64 行同页给出但**命令行原文没写**；`residue = 0` 的判据出自 `2026-11-30-ssa-residue-what-was-counted-and-why-there-is-none.cn.md`，**该页在尖上不存在**（只在提交 `a6836edee1` 上，未合）⇒ **缺，需补**。<br>③ **口径与边界**：单位 = 行；对象 = `src/**` 整行匹配（case 不敏感）；两个数**随树漂**（读数是 `8e76dad555` 那一刻的），今天用同一命令重跑不会得到同一对数，**不可当现值**；`residue=0` 是那次 `-Tier all` 层比对的结论，尖上那条比对未合。 | 只在工作站 | **缺定义** |

---

## 4 其他带数值的报告页（5 行）

| # | 数字 | 程序 / 用例 | 命令 / 脚本 | 定义 | 可重跑 | 判定 |
|---|---|---|---|---|---|---|
| §4-1 | 启动开销：`camel`+`std::nop` 约 54 ms（下限）/ 100–137 ms；`camel.real` 35–38 / 70–100 ms；采样 300 次、109 次落在用户代码 | 三个小用例（页 `:46` 家族） | gdb 在 `main` 断点触发标志文件、外部脚本 0–45 ms 随机延迟后 SIGINT、取 45 层回溯 300 次——**外部脚本未进仓库 ⇒ 缺脚本**（本窗没造：一小时窗口只够两件量具），**且缺工作站**：机器 load 14–22、18 核本身就是读数的一部分，构建机上这套采样没有意义（**Windows 侧 / Linux 容器侧**：宿主上没有等价物。**2026-12-01 复核**：`command -v gdb` = `/usr/bin/gdb`、`command -v perf` = `/usr/bin/perf`，机器 **32 核**（此行原写 18 核）——"工具不在构建机上"那句已过时，缺的只剩**采样脚本**与**≤8 load 的窗口**；脚本已补 `internal/tools/startup-samples.py`，是**新命令**，定义写在文件头） | 下限 = 20–60 次重复的最小值；机器 load 14–22（当日 32 核）⇒ 中位数被抬高 | 只在空闲窗口 | **缺窗口**（脚本已补，窗口未到） |
| §4-2 | `std::profile` 两个百分表（算子表与阶段表） | 页 `:46`：`camel <case> 'std::profile top=0 hints=false' std::fvm`；`gc_soak` 那两个 `--arg` 的具体值是 `--arg rows=20000 --arg reps=2000000`（`main(rows, reps)` 的两个参数，值取 `test/plans/perf/gc.plan.toml:121` 那一档，2 万行 × 200 万步约 40–100 s）⇒ 整行可照抄：`camel test/cases/feat/mm/gc/gc_soak.cml 'std::profile top=0 hints=false' --arg rows=20000 --arg reps=2000000 std::fvm` | 同左（命令在页内） | 读数属尖 **`09d981484a`**（页 `:3-4`：`draft.cpp`/`draft_session.cpp` 之后有改动 ⇒ **不跨尖比**）；百分数为进程内时间占比 | **是** | **齐** |
| §4-3 | 慢层清查：23 个 checker、398 s、`checks: 23 run, 4 failed`；`[load]` 40.68→70.6 | 树 `2653a3f1d7` → 枝尖 `130ee8d7ef` | `internal/tools/camel-remote.ps1 -Check all`（在仓库里；**在 Windows 侧跑**——构建机上没有 `pwsh`，全量 checker 清单只在这个脚本里；只要 static 层时 `node scripts/release-gate.mjs --only static` 在构建机上也能跑） | 计数与秒数；页面自标"忙机读数"（脚本自己打 `WARNING: 1m load … > 8`） | **是** | **齐** |
| §4-4 | 测试时间拆解：`no-child 5521.5 s`（8 槽合计，÷8 = 690 s ≈ 墙钟 758.8 s 的 **91%**）、`pre-spawn 5521.1 s`（99.99%） | `worker.log` 的 `[PASS]/[FAIL]/[XFAIL]/[SKIP]` ms 相加（页 `:29`） | 页 `:29`：「本页脚本只读日志」，**脚本本体不在页内、本审计未在仓库找到**。**本窗补了量具**（**只能在 Windows 侧执行**，没有宿主等价物）：`$env:CAMEL_HOME="<构建树>\out\latest"; pwsh -NoProfile -File internal/tools/test-time-breakdown.ps1 -Summary <run>\summary.json`——读 `slot_timing` 与 `test_timings`，打 `no_child`/`pre_spawn`/`slot` 的合计、÷槽、与墙钟的比；`-SelfTest` PASS，本窗在一次真 run（7 条、16 槽）上跑过：`slot 0.557 s / child 0.368 s / no-child 0.189 s（33.93%）、pre-spawn 100.00%、0.189 s÷16 槽 = 0.039×墙钟`。**本行那次读数的日志不在仓库 ⇒ 读数仍 `不可比`**（缺那份 `worker.log`） | 槽位合计与墙钟的比值；单位秒 | 否 | **缺脚本或不可重跑** |
| §4-5 | 计划面读数：`feat/linear` 基 `887ea7f867` `309/0`、枝尖 `aee4931cdb` `298/11`；`feat/linear 884/843/37`、`feat/consistency 1205/1193/12` | `test/plans/feat/**` | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/linear`（**在构建机上直接跑**，321 条；换 `test/plans/feat/consistency` 415 条） | `total/pass/fail` 三元组；每格跑同一层 | **是** | **齐** |

---

## 5 缺的是哪几类（只分类，不补）

**判定的规则（每行按 §2 定义格的三段判，三段对应三问）：** ① **量说得清吗**（量的定义、单位、算式）；② **怎么算在尖上能跑吗**（命令、脚本或计划条目在尖上存在且能复跑）；③ **口径写清了吗**（样本数、负载/窗口、可不可比、分母与退化情形）。判法：**三问全 yes ⇒ `齐`；① yes 而 ② 缺 ⇒ `缺脚本或不可重跑`；① 不全 ⇒ `缺定义`**。这条规则是 2026-12-01 补完 5 行三段之后立的，§2 的 24 行判定都按它读。

**A 类：数字在、脚本或产物不在仓库（7 行）**——W1-2、W1-3、W2、§3-1、§3-3、§4-1、§4-4。共同点：页面引用的原始表、采样脚本或计时手法仍不在仓库里（W1-2/W1-3 的 `cells-*-reps3.csv`；§4-1 与 §4-4 的 gdb 采样外部脚本；W2 的"提交段"取时点与测量脚本；§3-1 那次读数的树与计时方式；§3-3 的 `n=2/3/4` 探针条目，在 `review-1127` 树上）。**W1-1 已移出本类**：同一份 `run_cell.ps1` 驱动已逐字取回仓库并核过（页末「后续更正」）；**W2、§3-1、§3-3 是改判后进来的**——三段里 ① ③ 都在，② 缺，按规则落这一类。

**B 类：程序路径或命令缺（0 行）——已清零。** 原来两行是 §3-4 与 W9-1，两行都在 2026-12-01 04:4x 按 `D-1201-058` ⑧ 收口：**§3-4** 的定义原文与四条数法已在 `internal/reports/2026-12-01-paper-numbers-recount.cn.md` §1.3 写死（脚本 `internal/tools/ssa-residue-recount.ps1` 在尖上，两棵树 `residue=0`）⇒ 改判 `齐`；**W9-1** 的饱和行按 §8④ 的规则重算（清单表达式可照抄，`25 文件 / 8 274 行`），旧记录值 `19 / 8 526` 留痕标注不可复现 ⇒ 改判 `可重跑`。

**C 类：根本没有数字，但有"没做/不做"的正式理由（5 行）**——W3、W5、W6、W7、W11。这些不是审计发现，是已记录的"未做"：W3 探针未收口、W5 C1 取消、W6 缺读数页、W7 未做、W11 前提不成立。**论文若引用这五项，引到的不会是数字。**

**D 类：已归零（0 行）**——原来的一行是 W10-1（"`benchmarks/w10/gen_w10.mjs` 只存在于提交 `70fbbaa9d9`，页面与 CSV 却在尖上"）。生成器已逐字取回仓库、四档重跑与 `docsgen/w10-throughput/w10-throughput.csv` 逐列相等（页末「后续更正」），所以现在没有任何一行属于这一类。

**E 类：只在工作站、要独占窗口（`缺脚本或不可重跑` 13 行里的 2 行）**——W4、§4-1。它们不是"缺判据"，是"缺窗口"（与 `cc-eval-readings` 里 W1/W2/W3/W4 的"缺窗口"同一类）。W1 的绝对时间列随 W1-1 改判 `可重跑` 移出本类。

**一条纪律（2026-12-01 立，出自 §7 的抽查）：凡"要跑脚本才有数"的行，必须写死四件事——哪台机器、哪条命令、取哪个值（中位 / 单 rep / 哪个 phase）、什么情形写"不可比"。** §7 抽查的 4 行里，W9-1 四问都答得出所以重跑后逐项对上；W10-1、W10-2、W1-1 三行恰恰缺这四句，于是它们在尖上"跑不出来"，而不是"数字错了"。这条纪律比任何补数都值钱：**"可重跑"不是形容词，是一组可以照抄的句子；照抄不出来，就不该判 `齐`。**
**本窗补的量具（只动这 13 行的 ② 与本段；判定列与已有数字一格未动）**

- `internal/tools/rq1-cell-reps.ps1`（覆盖 W1-2、W1-3）：读 `run_cell.ps1` 写的 `cells-*-reps3.csv`，按 `-Reps 3` 取中位、给 min–max、给 `prl/fvm` 比值；`-SelfTest` 在合成表上验过（PASS）。**它不跑程序**：CSV 是工作站产物，构建机上这两行仍是 `不可比`（缺 CSV），不是缺脚本。
- `internal/tools/test-time-breakdown.ps1`（覆盖 §4-4）：读一次 run 的 `summary.json`（`slot_timing` 与 `test_timings`），打 `no_child` / `pre_spawn` / `slot` 的合计、÷槽、与墙钟的比；`-SelfTest` PASS，本窗在一次真 run（7 条、16 槽）上跑过。§4-4 那次 5521.5 s 的日志不在仓库 ⇒ 真读数仍 `不可比`（缺 `worker.log`）。
- 其余 11 行：§3-1、§3-3 的条目与命令已在尖上、或已在 `lane/paper-numbers-recount`（未合）；W2 只有"跑得动"可复跑；W4、§4-1 缺的是工作站窗口（§4-1 还缺 gdb 驱动）；W3/W5/W6/W7/W11 没有数字，缺的是读数本身。

**重数（本段只认这条命令的输出，不照抄别处给的数）**

    $page = Get-Content internal/reports/2026-12-01-paper-numbers-audit.cn.md
    $rows = foreach ($l in $page) {
        if ($l -match '^\|\s*(W\d+(-\d+)?|§\d+-\d+)\s*\|') {
            $c = $l -split '\|'
            [pscustomobject]@{ row = $c[1].Trim(); verdict = ($c[$c.Count - 2].Trim() -replace '^(\*\*[^*]+\*\*).*', '$1') }
        }
    }
    $rows | Group-Object verdict | ForEach-Object { '{0} = {1}: {2}' -f $_.Name, $_.Count, (($_.Group.row) -join '、') }

本窗的数（24 行）：`**齐** = 7`（W8、W9-2、W10-2、§3-2、§4-2、§4-3、§4-5）、`**可重跑** = 2`（W1-1、W10-1）、`**缺定义** = 2`（W9-1、§3-4）、`**缺脚本或不可重跑** = 13`（W1-2、W1-3、W2、W3、W4、W5、W6、W7、W11、§3-1、§3-3、§4-1、§4-4）。补 ② 之前与之后是同一组数——**判定没动，动的是这 13 行的 ②**。

---

## 6 页尾

- 本页**只读**：没有改任何报告页、没有改 `test/`、没有跑计时、没有推远端。
- 每一条"缺脚本"都是**本审计在尖上查不到**的意思，不是"作者没做"；本审计不替它们补脚本（补是另一件事）。
- 尖：`origin/integration 9e37fc68df`（§8 的定义、`D-1201-058` ⑧ 的重算与两行改判写于 2026-12-01 04:4x；§7「合入之后」那一段的重跑写于 04:1x–04:2x；§7 抽查与改判写于 04:0x；前面几节写于 03:2x–03:5x，当时的尖是 `c53d54a412` / `5bd6160004` / `89f18fccc5` / `62e3af9f77`）；上面每个"在尖上/不在尖上"都用 `git cat-file -e origin/integration:<path>` 在本机核过。
---

## 后续更正

**§2 的两行判定写下之后过期了：W10-1 与 W1-1 由「缺脚本或不可重跑」改为「可重跑」。其余 22 行一字未动，已有数字一个未改。**

- **W10-1 → 可重跑。** 当时判"生成器不在尖上"，说的是取回之前的状态。`benchmarks/w10/gen_w10.mjs`、`benchmarks/w10/run_w10.ps1`、`benchmarks/w10/summarize_w10.ps1` 三个文件已逐字取回，blob 与 `70fbbaa9d9` 逐个相等（`dff6d54f6a` / `bcda186c` / `5a0bba42`）；取回那一笔在 `lane/cc-readings-repro`（提交 `dfb61dfd05`），本页写于当尖 `5bd6160004` 时尚未进 `origin/integration`。**证据是重跑**：按原命令 `node benchmarks/w10/gen_w10.mjs --nodes N --out <scratch>` 跑 40 / 400 / 3000 / 6000 四档，`visited`、`rewrites`、`rounds` 三列与尖上 `docsgen/w10-throughput/w10-throughput.csv` **逐列相等**。

- **W1-1 → 可重跑。** bash 驱动 `benchmarks/rq1/matrix/run_cell.sh` 本就在尖上，宿主上跑得动（试跑 6 格，`status` 与 `benchmarks/rq1/matrix/matrix-check.csv` 逐格相同）。计时那份 PowerShell 驱动已从 `D:\Temp\w1-rq1\run_cell.ps1` 按原文逐字取回仓库（`benchmarks/rq1/matrix/run_cell.ps1`，blob `1a29b97112`，在 `lane/cc-readings-repro` 的提交 `41cd70503c`，同上尚未进当尖）。**仍缺的产物是 `benchmarks/rq1/matrix/matrix-bench.csv`**：`bench` 列要工作站独占窗口才出得来，构建机上的 `bench` 列不可作读数，所以这一列没有重跑过；`exec_ms` 是进程内时间，重跑给的就是同一列的数。

- **两条都以合入为前提。** 上面两个文件（`benchmarks/w10/gen_w10.mjs`、`benchmarks/rq1/matrix/run_cell.ps1`）合进 `origin/integration` 之后，"可重跑"在尖上才是字面为真；在那之前，按本页的 §6 口径，它们仍是"在尖上查不到"。

- **计数口径（第一次重数，本笔之前）**：§1 汇总与 §5 的分类都按 §2 的 24 行逐行判定重数过——那时是 **齐 9 / 缺定义 5 / 缺脚本或不可重跑 10**（9 + 5 + 10 = 24）；§5 的 **D 类（"脚本不在尖上"）已归零**，**A 类从 5 行减到 4 行**（W1-2、W1-3、§4-1、§4-4），**E 类从"12 行里的 3 行"改成"10 行里的 2 行"**。**改判之后这三个数变了两次（10 / 1 / 13 → 9 / 2 / 13），见本页最后一条。**

- 尖：`origin/integration 5bd6160004`（本节约写于 2026-12-01 03:45）；三条 `git cat-file -e`、两处 blob 比较与 `git log --all -- <path>` 都在这个尖上核过。

- **重判已完成，判据规则见 §5 开头。** 那 5 行按同一条规则改判完：**W2、§3-1、§3-3 → `缺脚本或不可重跑`**（三段里 ① ③ 都在，② 缺）、**§3-2 → `齐`**（三问全 yes）、**§3-4 仍 `缺定义`**（词边界那 64 行的命令行原文没写，① 不全）。于是 §1 的数是 **齐 10 / 缺定义 1 / 缺脚本或不可重跑 13**（10 + 1 + 13 = 24），§5 的 A 类变成 7 行（W1-2、W1-3、W2、§3-1、§3-3、§4-1、§4-4）、B 类只剩 1 行（§3-4）、E 类是 13 行里的 2 行。**数字、程序与"可重跑"列里的事实性内容一字未动**，改的只有判定格与它带来的计数、分类。

- **§7 抽查之后又改了一行（2026-12-01 04:0x，本页最新一条）：W9-1 由 `齐` 改判 `缺定义`。** 抽查时它在 `3d2cd2625a` 上重算：求导 / 量化 / ONNX / vmap 四库的文件数、行数、cml/其它分列，以及全部 `rule` 条数（1 / 126 / 77 / 27 / 37）、`add()` 条数（67 = 52+6+6+2+1）**逐项相等**；但第五行"等价饱和优化器 19 文件 / 8 526 行"**没写是哪 19 个文件**，两个自然候选分别给出 30 文件 / 10 465 行与 27 文件 / 8 862 行，都对不上 ⇒ ① 不全 ⇒ `缺定义`（不猜文件集）。**补上那 19 个文件之后这一行可恢复为 `齐`。** 于是 §1 现在是 **齐 9 / 缺定义 2 / 缺脚本或不可重跑 13**（9 + 2 + 13 = 24），§5 的 B 类变成 2 行（W9-1、§3-4）；W10-1、W10-2、W1-1 三行判定**不动**（它们的前提已写在 §7 与上一节）。脚本重数的判定：改前 `齐 10 / 缺定义 1 / 缺脚本 13`，改后 `齐 9 / 缺定义 2 / 缺脚本 13`，两次都 `VERDICT: consistent`。

**改数记录（2026-12-01 04:4x，`D-1201-058` ⑧ 授权）：W9-1 的饱和优化器一行由 `19 / 8 526` 改为 `25 / 8 274`。四行照纪律写：**

- **改前数**：饱和优化器 `19 文件 / 8 526 行`（cml 4 / 1 607，C++ 15 / 6 919）——**记录值**：页 `:31` 只写"原文见交回"，交回不在仓库，15 个 C++ 文件的名单无法复现；`8 526` 这个和也反推不出清单。
- **改后数**：饱和优化器 **`25 文件 / 8 274 行`**（cml 4 / 1 607，C++ 21 / 6 667）——清单生成表达式：`git ls-files -- src/stdlib/std/cxx/opt` 去掉 `defun/`、`devirtualize/`、`specialize/` 三个子目录，再并上 `opt.cml`、`rules.cml`、`rewrite.cml`、`laws.cml`；计数树 `3d2cd2625a`。
- **改的理由**：`D-1201-058` ⑧ 认定旧数的原文在仓库外、不可复现，按 §8④ 写死的规则重算；论文只引能重跑的数，旧数留痕供读者看到换过什么。**不是"数错了"**——旧数无法核，只能替换为可核的。
- **授权来源**：决策者 `D-1201-058` ⑧（授权按 §8④ 重算，并把 §3-4 记成 `齐`）。

- **同笔的第二处判定**：§3-4 由 `缺定义` 改判 `齐`——定义原文与数法已在 `internal/reports/2026-12-01-paper-numbers-recount.cn.md` §1.3 写死，脚本 `internal/tools/ssa-residue-recount.ps1` 在尖上，两棵树 `residue=0` 可重算；这是把已核过的事实记成判定，不是新读数。

- **计数口径（第二次重数，本笔之后）**：§1 汇总与 §5 分类按 §2 的 24 行重数得 **齐 11 / 缺定义 0 / 缺脚本或不可重跑 13 = 24**（11 + 0 + 13 = 24）。分摊变化：`齐 9 → 11`（W9-1 由 `缺定义` 移到 `可重跑`、§3-4 由 `缺定义` 移到 `齐`，两行都进"齐"这一格，脚本把 `可重跑` 读作齐）、`缺定义 2 → 0`（两行都移出）、`缺脚本 13 → 13`（未动）；**总数仍是 24，没有一行消失**。§5 的 B 类从 2 行降到 0 行，A/C/D/E 四类行数不变。

- **尖**：`origin/integration 9e37fc68df`（本节与 §8 的收口写于 2026-12-01 04:4x）。

- **依据更正（`D-1201-058` ⑧ 同族 + 负责人批）：§2 的 W6 行原写"缺读数页"，与事实不符——读数页在仓库里**（`internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md`，4433 个程序、逐桶计数；另有 `internal/reports/cc-eval-prelim/2026-11-28/`）。缺的是**跑出它的驱动脚本 + 定版读数**（那页自称"初步版，不是定版读数"；`git grep '4433'` 在 `*.mjs` / `*.js` / `*.ps1` 里 0 命中 ⇒ 驱动不在仓库）。**判定格与数一格未动**（仍 `缺脚本或不可重跑`），改的只是"缺什么"那句与它引的事实。

## §7 抽查记录：`齐` 的 4 行到底能不能重跑（2026-12-01，只读）

从 `齐` 的 10 行里挑 4 行——**W9-1**（全是计数）、**W10-1**（四档计数 + 墙钟）、**W10-2**（"取不到"三格）、**W1-1**（36 格 `exec_ms` 墙钟）——照页里自己写的定义与命令原样重跑。目标不是再念一遍判定，而是看"`齐`"能不能被执行成读数。**本节只记抽查，判定与数字一个未改。**

**结论先说**：**1 行（W9-1）能重跑且数字全对（4 个库 + 全部规则/注册表逐项相等，第 5 个库复算不出）**；**3 行（W10-1、W10-2、W1-1）在尖上跑不出来**——脚本不在尖上、或脚本本身要求在 Windows 工作站上跑，而构建机既跑不了它也不能跑任意脚本。

### W9-1：一致（4/5 库 + 全部规则与注册表）

- **定义（页 `2026-11-30-w9-library-table.cn.md`）**：① 量 = 每库的文件数 / 行数（cml 与 C++ 分列）、`rule` 行数、`add("<uri>", …)` 条数；② 怎么算 = 按库的文件集 `git ls-files` + `Get-Content | Measure-Object`、`Select-String '^\s*(export\s+)?rule\s'`、`Select-String '^\s*add\("([^"]+)",'`；③ 口径 = 计数树 `3d2cd2625a`，行数**含空行**。
- **照抄执行的命令**（在 `pools-red` 里用同一提交的 git 等价物执行：`git ls-tree -r <c> -- <path>` 取文件集、`git show <c>:<path> | Measure-Object` 数行——行数口径与 `(Get-Content … | Measure-Object).Count` 相同）：

```text
求导: $lib = autodiff/** + autodiff.cml + vjp.cml + rulesets/{jvp,transpose}.cml + transforms/** matching jvp|split|transpose
量化: rulesets/int8.cml
ONNX: onnx.cml + onnx/**
vmap: rulesets/vmap.cml + transforms/** matching vmap
规则: Select-String '^\s*(export\s+)?rule\s' on rulesets/{int8,jvp,transpose,vmap}.cml + rules.cml
注册表: Select-String '^\s*add\("([^"]+)",' on onnx/lowering.cpp
```

- **实际读数**（`3d2cd2625a` 上重算）：求导 **39 文件 / 35 785 行**（cml 5 / 4 985，其它 34 / 30 800）；量化 **1 / 72**；ONNX **22 / 15 164**（cml 1 / 117）；vmap **5 / 1 847**（cml 1 / 664）；`rule` **int8 1、jvp 126、transpose 77、vmap 27、rules.cml 37**；`add()` **67**（`tensor:` 52 / `nn:` 6 / `:op/` 6 / `:tangent/` 2 / `math:` 1）。
- **与页里的数**：**一致**——四个库的文件数、行数、cml/其它分列与规则条数、注册表条数及前缀分布全部逐项相等。**例外**：**等价饱和优化器那一行复算不出**（页 19 文件 / 8 526 行，cml 4 / 1 607，C++ 15 / 6 919）；页里没写它的文件集，最自然的两个候选都对不上——`opt.cml + rules.cml + optim.cml + std/cxx/opt/**` = 30 文件 / 10 465 行，只数 `std/cxx/opt/**` = 27 文件 / 8 862 行。**缺的句子**："等价饱和优化器这一行的 19 个文件是哪 19 个"。
- **踩到的坑（写下来省下一次）**：`Measure-Object -Line` 不数空行，`(Get-Content … | Measure-Object).Count` 数——两者在求导一档差 **1 266 行**（34 519 vs 35 785）。页里的口径是后者，重算时必须用 `.Count`。
- **因此 §2 把 W9-1 由 `齐` 改判 `缺定义`**（2026-12-01 裁 1）：四个库对上不等于这一行定义齐——缺的就是"饱和那行的 19 个文件是哪 19 个"。**待补文件集；补上后这一行恢复为 `齐`**（`git cat-file -e 3d2cd2625a` rc=0，计数树在仓库里）。

### W10-1：不可比（脚本不在尖上 + 是 Windows 工作站 harness）

- **定义**：① 量 = 四档（40 / 400 / 3000 / 6000）的 `visited` / `rewrites` / `rounds`，以及每 rep 的墙钟；② 怎么算 = `node benchmarks/w10/gen_w10.mjs --nodes N --out <scratch>` 生成，`run_w10.ps1` 跑四路、`summarize_w10.ps1` 汇总；③ 口径 = 时间列工作站独占窗口 18:35:43–18:45:09，一个 rep 是算子自己量到的跨度。
- **照抄执行的命令**：`node benchmarks/w10/gen_w10.mjs --nodes 40 --out <scratch>`（其余三档同命令换 `--nodes`）。
- **实际读数**：**跑不出来**。`git cat-file -e origin/integration:benchmarks/w10/gen_w10.mjs` → **rc=128**（三个脚本在 `lane/cc-readings-repro @ 41cd70503c` 上，尚未合入——本页 §6 与末节写的"以合入为前提"在尖 `89f18fccc5` 上仍然成立）。且 `run_w10.ps1` 的 README 自陈用 `powercfg`、`Win32_Processor`、`camel.exe`，是 Windows 工作站 harness，构建机跑不了；网关只跑 build / plan / check，也不能跑任意脚本。
- **能核的那部分**：`docsgen/w10-throughput/w10-throughput.csv` 48 行（4 档 × 4 路 × 3 rep）里 `visited = 2 × steps`、`rewrites = steps`、`rounds = 2` **48/48 成立**（0 例外），计数之间自洽——但这只说明 CSV 内部对得上，不等于"重跑相等"。
- **与页里的数**：**不可比**。**缺的句子**："四档的计数读数在哪台机器上用哪条脚本取、取哪个值（中位还是单 rep）"——现在这句话只在 `lane/cc-readings-repro` 上，且那条枝没合。

### W10-2：不可比（没有入口把脚本交给构建机）

- **定义**：① 量 = 三格（literal / chain 的 `opt::fold`、`opt::cse`、`std::cxx::inline`）进入时 `nodes` 与是否在预算内返回；② 怎么算 = `node benchmarks/cc/perf-w/w10-gt10k.mjs --shape literal|chain --target 10000 --budget 120`；③ 口径 = 进档条件 `std::stats` raw `nodes` ≥ 10 000，每遍 120 s 预算，超时记 "not measured: the pass had not finished in 120 s"。
- **照抄执行的命令**：`node benchmarks/cc/perf-w/w10-gt10k.mjs --shape literal --target 10000 --budget 120`；`… --shape chain …`（**这条不是干跑**：脚本用 `--bin` 指向的 `camel.real` 真跑，`sizeToBand` 反复起 camel 把节点数拱进档、再为三个 pass 各起一次；`--budget` 只是每个 pass 的秒数上限，`--budget 1` 也只缩那三次，`sizeToBand` 无超时）。
- **实际读数**：**跑不出来**。脚本在尖上（`cat-file -e` rc=0），但没有 plan 入口点它；网关只跑 build / plan / check，本机不许本地构建 ⇒ 这台机器上没有第二条路。**静态核对**：脚本注释与代码确实用 `GRAPH_STATS` 计数、literal 10 000 常量折叠成 **5 节点**、chain 约 **10 004 节点**、`--budget` 默认 600（页里传 120）。
- **与页里的数**：**不可比**。**缺的句子**："脚本怎么起（哪个 plan 入口或哪条 host 命令）、120 s 预算是哪台机器的、三格各取哪一次"——**"取不到"这个结论本身依赖 120 s 阈值与机器速度**，换一台更快的机器可能就"取得到"，这是论文里最容易被问住的一格。

### W1-1：不可比（墙钟 + 绑核条件都复现不了）

- **定义**：① 量 = 36 格（12 程序 × 3 后端）的 `exec_ms` 中位（a1 fib：fvm 32 692.3 / jit 994.8 / cpp 605.8；b4 sieve：fvm 968.6 / cpp 1 882.1）；② 怎么算 = `benchmarks/rq1/matrix/run_cell.sh` 的口径，计时用 PowerShell 驱动 `run_cell.ps1`，每格 3 次取中位并给 min–max；③ 口径 = 绑核 `2,3`、`High` 优先级、高性能电源计划、窗口 2026-11-30 16:03:31–16:25:28。
- **照抄执行的命令**：`benchmarks/rq1/matrix/run_cell.sh`（原文驱动）；计时那份 `D:\Temp\w1-rq1\run_cell.ps1`。
- **实际读数**：**跑不出来**。`run_cell.sh` 在尖上（rc=0）但需要 bash（工作站没有 bash，驱动只能用 PowerShell），`run_cell.ps1` 不在尖上（`cat-file -e` **rc=128**，只在 `lane/cc-readings-repro`）；绑核 `2,3` / `High` / 电源计划在构建机上做不到。**能核的那部分**：`matrix-check.csv` 120 行 = 12 程序 × 5 backend × 2 opt；a1 与 b4 的 nvm/fvm/jit/prl 全 `same`，cpp 两半 `refused`（`std::cpp` 找不到 `main`）。
- **与页里的数**：**不可比**。**缺的句子**："cpp 那一列的程序从哪里来（手编基线还是 `std::cpp` 产物）"——`matrix-check.csv` 里 `std::cpp` 对 a1/b4 是 refused，而 W1-1 的 cpp 列却有数，读的人会以为那列是 `std::cpp` 跑出来的。

### 合入之后：三行重跑（2026-12-01 04:19–04:28）

三个脚本都已进尖（`benchmarks/w10/gen_w10.mjs`、`run_w10.ps1`、`summarize_w10.ps1`、`benchmarks/rq1/matrix/run_cell.sh`、`run_cell.ps1` 逐个 `git cat-file -e` **rc=0**；`41cd70503c` 是尖的祖先）。**但驱动本身是 Windows harness，构建机跑不了它**——所以"重跑"走另一条路：**把脚本生成的程序原样交给构建机，用 plan 跑一次，读数从程序自己打的 `W10-RUN` / `GRAPH_STATS` 取**。这一笔是**读数用的探针**（`test/plans/probe/w10check.plan.toml` + 6 个生成程序，9 个入口故意 `fail()`，把读到的行打进 verification 输出），跑完即弃，**没进任何报告页、没合任何枝**。

- **W10-1（四档计数）→ 一致。**
  ① 定义：四档的 `visited` / `rewrites` / `rounds`（档位 `steps` = 40 / 400 / 3000 / 6000），与 `docsgen/w10-throughput/w10-throughput.csv` 逐列比。
  ② 命令：`node benchmarks/w10/gen_w10.mjs --nodes N --rounds 1 --out <scratch>`（尖上脚本，逐字照抄），再 `camel w10_N.cml`（默认 `std::run`）。
  ③ 读数（构建机；camel 由探针提交 `51e0afd4a2` 编出）：`40 → visited 80 / rewrites 40 / rounds 2`；`400 → 800 / 400 / 2`；`3000 → 6000 / 3000 / 2`；`6000 → 12000 / 6000 / 2`。
  ④ 一致：CSV 的三条关系 `visited = 2 × steps`、`rewrites = steps`、`rounds = 2` **四档全成立**（此前只静态核过 CSV 的 48 行；这次是真跑出来的）。**时间列不可比**：构建机是共用机（本次 1m 负载 13.8→16.1，日志自带"readings taken now are not comparable to quiet-host readings"），`seconds` 只是算子自己的跨度，只作"能出数"的证据，不作论文读数。

- **W10-2（三格）→ 一致（"取不到"成立），另记一条机制差异。**
  ① 定义：literal（10 000 元素）与 chain 的进档 `nodes`；`opt::fold`、`opt::cse`、`std::cxx::inline` 在 120 s 预算内是否返回、返回后 `nodes` 是否变。
  ② 命令：`camel gt10k_literal.cml std::stats std::nop`；`camel gt10k_chain.cml std::stats opt::fold std::stats std::nop`（`opt::cse` / `std::cxx::inline` 同构），每格 `timeout_ms = 125000`。
  ③ 读数：literal **nodes 5**（页里"只报 5 节点"）；chain **nodes 10 004**（页里"10 004 节点"；本轮用 5 000 步生成，与脚本自长的尺寸一致）；`std::cxx::inline` 返回，前后都是 **10 004** ⇒ **Δ0**；`opt::cse` 两轮都**没返回**（首轮超时、复跑 250 s 超时）；`opt::fold` 首轮 **125 s 超时**，复跑**不是超时而是 OOM**——`Out of memory in pass 'opt::fold': The graph space (runtime graphs) is exhausted while encoding graph 'main': an allocation of 116 KB …`。
  ④ 一致：三个数（5 / 10 004 / Δ0）与"两个 pass 取不到"都对上。**但机制要说清**：页里"120 s 内不返回"在本机只对 `opt::cse` 字面成立；`opt::fold` 在本机是**把图空间耗尽**（一次编 5 001 个 opers 的大图）。数字与判定一个字不动，只记下"取不到"有两种死法——一种是慢，一种是 OOM；论文若要写"120 s 内不返回"，要么注明机器，要么写成"预算内没有返回，本机上是耗尽图空间"。

- **W1-1（36 格）→ 不可比。**
  ① 定义：36 格 `exec_ms` 中位（12 程序 × 3 后端），绑核 `2,3`、`High` 优先级、高性能电源计划、工作站独占窗口。
  ② 命令：`benchmarks/rq1/matrix/run_cell.sh`（在尖上）＋ `run_cell.ps1`（在尖上，blob `1a29b97112`）。
  ③ 读数：**没量**。铁律 22 的四件条件构建机一件都做不到（共用机、不能绑核、没有电源计划、窗口不是它的）；拿构建机的墙钟当 `exec_ms` 就是换一台机器再报数。
  ④ 结论：**不可比**。缺的四件事按 §5 的纪律写死：哪台机器（负责人工作站）、哪条命令（上面两个驱动）、取哪个值（每格 3 次中位 + min–max）、什么情形写不可比（构建机上任何 `exec_ms`）。**能在构建机上核的只有 `status` 列**（`matrix-check.csv` 120 行、`std::cpp` 对 a1/b4 refused），那已经核过。

### 一句话

**`齐` 不是纸上写的：W9-1 重跑后逐项对上（除了"饱和"那一行没有文件集）；但 W10-1、W10-2、W1-1 三行的"可重跑"在尖上不成立——它们要么依赖一条没合的枝，要么依赖 Windows 工作站与绑核条件，页里没有一句话把这些前提写进去。这是本次抽查最值钱的产出：不是"数字错了"，而是"这些数照页里的话拿不到"。**

**开关是合没合。** 把这句话量化一次：W10-1 与 W1-1 的驱动（`benchmarks/w10/gen_w10.mjs`、`benchmarks/rq1/matrix/run_cell.ps1`）在尖 `89f18fccc5` 上 `git cat-file -e` 都是 **rc=128**，只在 `lane/cc-readings-repro @ 41cd70503c` 上；**这三行的"可重跑"成立与否，开关完全在 `cc-readings-repro` 合没合**——合了之后它们要按本节记的门槛（哪台机器、哪条命令、取哪个值）重跑一次，才能把"可重跑"从形容词变成读数；没合之前，按本页 §6 的口径它们仍是"在尖上查不到"。**这是论文要交代的风险点。**

**开关后来合上了（2026-12-01 04:1x，`41cd70503c` 进尖），本页随即按那段门槛重跑了一次**（见上一段）：**W10-1 四档计数全对、W10-2 三格全对（fold 多一条"本机是 OOM"的机制差异）、W1-1 仍 `不可比`——它缺的不是合并，是工作站。** 于是三行里两行的"可重跑"由承诺变成了读数，第三行的"不可比"有了具体的那一句（哪台机器）。

## §8 W9-1 的定义（2026-12-01 04:4x，只补定义，不改判定、不改数字）

这一节只做一件事：把 §2 里 W9-1 那一行的"定义"写到能照着做的程度。**判定列与既有数字一格未动**。

### ① 定义：量什么、单位是什么、什么不算

- **量的对象**：五个库各自的**源码规模**——文件数与行数，cml 与 C++ 分列；外加规则条数（`rule` 行）与 ONNX 注册表条数（`add("<uri>", …)` 行）。
- **"饱和"指哪一个库**：指**等价饱和优化器**这一行（表第 4 行），不是 W8 那次 A/B 读数；它的量是"实现等价饱和（`saturate` + `extract`）与六个遍（`fold`/`cse`/`inline`/`dce`/`algebra`/`saturate`）以及规则书 `rules.cml` 的那批源文件"的规模。
- **文件集**：`git` 跟踪的文件集，**不是**磁盘上的文件、不是构建产物、不是 `.o`/`.cmo`；一行一个文件。
- **计数单位**：行 = `(Get-Content -LiteralPath <f> | Measure-Object).Count`，即每个 `\n` 一行，**含空行、注释、文件末无换行的最后一行**。反例：`Measure-Object -Line` 不数空行，求导一档就少 **1 266 行**（34 519 vs 35 785），**不用它**。
- **算不算启动时间**：**不算，也不可能有**。这一行没有进程被启动、没有 plan、没有后端、没有构建；量的是源码文本。所以它与机器、负载、CPU 频率、Release/Debug 全无关，**换一台机器重数必须逐位相同**。
- **`-Backends`**：**不适用**。后端是"跑程序"才有的轴，这一行不跑程序；行里已经写死"不适用"，不留空。

### ② 可重跑的句子：一条命令 + 清单来路

清单**不是手抄的**，是表达式生成的；生成之后用"文件数 + 行数 + 分列"三样一起核（任一样对不上即 0 分）。

```text
# 四个库的文件集（页 :35-38 原文的等价写法；在计数树 3d2cd2625a 上）
求导   = git ls-files -- src/stdlib/autodiff
       + src/stdlib/autodiff.cml, src/stdlib/vjp.cml,
         src/stdlib/rulesets/jvp.cml, src/stdlib/rulesets/transpose.cml
       + git ls-files -- src/stdlib/transforms | 匹配 jvp|split|transpose
量化   = src/stdlib/rulesets/int8.cml
ONNX   = src/stdlib/onnx.cml + git ls-files -- src/stdlib/onnx
vmap   = src/stdlib/rulesets/vmap.cml + git ls-files -- src/stdlib/transforms | 匹配 vmap
饱和   = 【页里没有；本页 §8 也没能还原，见 ④】

# 每个文件的行数（唯一口径）
(Get-Content -LiteralPath $f | Measure-Object).Count

# 规则条数与注册表条数
Select-String '^\s*(export\s+)?rule\s' on rulesets/{int8,jvp,transpose,vmap}.cml, rules.cml
Select-String '^\s*add\("([^"]+)",' on src/stdlib/onnx/lowering.cpp
```

**清单来路（谁列、怎么核）**：清单由上面这些 `git ls-files` / 具名文件表达式**生成**，不是人工枚举；核法是三样一起对——文件数、总行数、cml 与 C++ 分列，三条都相等才算复现（本页 §7 抽查就是这么核的）。

### ③ 读数（本日重算，`3d2cd2625a`）

| 库 | 文件 / 行 | cml / 其它 | 页里 | 一致 |
|---|---|---|---|---|
| 求导 | **39 / 35 785** | 5 / 4 985、34 / 30 800 | 39 / 35 785 | **是** |
| 量化 | **1 / 72** | 1 / 0 | 1 / 72 | **是** |
| ONNX | **22 / 15 164** | 1 / 117、21 / 15 047 | 22 / 15 164 | **是** |
| vmap | **5 / 1 847** | 1 / 664、4 / 1 183 | 5 / 1 847 | **是** |
| **饱和** | **cml 半边可复现：4 / 1 607**；C++ 半边**复现不出** | — | 19 / 8 526（cml 4 / 1 607，C++ 15 / 6 919） | **cml 精确对上；C++ 对不上** |

`rule` 条数：`int8 1 / jvp 126 / transpose 77 / vmap 27 / rules.cml 37`（五项与页里相等）；`add()` 的旧写法是 **67**（`tensor` 52 / `nn` 6 / `:op/` **6** / `:tangent/` 2 / `math` 1）。

**2026-12-01 更正（数要带树：树 `3d2cd2625a`，命令 `git show 3d2cd2625a:src/stdlib/onnx/lowering.cpp` 再 `Select-String 'add\("([^"]+)"'`）**：同一棵树上 `add("` 实为 **77** 行、77 个名字互不相同 ⇒ `tensor` 52 / `nn` 6 / `math` 1 / `:op/` **16** / `:tangent/` 2。旧写法那 67 与 77 **差 10，全在 `:op/`**：那 10 个是**原地变体**（名字以下划线结尾）——`add_ / div_ / eq_ / ge_ / gt_ / le_ / lt_ / mul_ / neg_ / sub_`；只数非原地形态正好 67（67 就是按这个口径数的，旧文没写明）。**正文用 77，并写"其中 10 个是 `:op/` 的原地变体"**；若要写 67，必须同样写明"只数非原地形态"，否则读的人以为 `:op/` 只有 6 个。

### ④ 一致 / 不一致：差在哪，缺的是哪一句

- **四个库 + 全部规则条数与注册表条数：一致**（逐项相等，见上表）。
- **饱和这一行：cml 4 文件 / 1 607 行与页里相等**——`opt.cml` 598 ＋ `rules.cml` 599 ＋ `rewrite.cml` 252 ＋ `laws.cml` 158 = **1 607**。**但这只是"相容"，不是"定死"**：把 `src/stdlib` 下 56 个 `.cml` 文件取四元组穷举，和等于 1 607 的有 **44 组**，所以**不能由总数反推清单**，cml 半边同样只能按"清单 → 数"这一个方向核。（本条由 12-01 06:0x 穷举纠正：先前写"这个和是唯一的"是错的。）
- **C++ 半边对不上**：页里 **15 文件 / 6 919 行**。按最自然的两条规则算：
  - `src/stdlib/std/cxx/opt/**` 去掉 `defun/`、`devirtualize/`、`specialize/` ⇒ **21 文件 / 6 667 行**（比页里多 6 个文件、少 252 行）；
  - 只留 `generic/` ＋ `inline/` ＋ `opt/` ⇒ **13 文件 / 6 085 行**。
  
  两条都不是 15 / 6 919，也不存在"再多删 6 个文件同时补 252 行"的自然读法。**所以缺的那一句是**："饱和这一行的 15 个 C++ 文件是哪 15 个"。
- **来路查证**：页 `:31` 写"原文见交回"，而**交回不在仓库里**——`git grep -n '8526\|8 526'` 全仓只命中页本身与两页无关的旧读数；`internal/work/cc-eval-readings/history.md:241` 存的是**另一张表**（按模块数的声明面计数），不是这五行。所以这一句不是"作者没写"，是**原文在仓库外**。
- **要不要按新规则重算**：**不自己改**。若授权按"`std/cxx/opt` 去掉 defun/devirtualize/specialize + 四个 cml"重算，饱和行会变成 **25 文件 / 8 274 行**（cml 4 / 1 607，C++ 21 / 6 667）——那是**改数**，属论文层，须另行裁定；本页只把它当候选写在这里。

### 结论（一句话）

**W9-1 的定义已经写到只剩一句**：饱和那行 **15 个 C++ 文件**的名单。补上它（或授权按 §8④ 的规则重算并同步改论文里的数），这一行即可由 `缺定义` 恢复为 `齐`；在此之前判定不动。`D-1201-058` ⑧ 已按后一条裁定（2026-12-01 04:4x）：按 §8④ 的规则重算，饱和行取 **`25 文件 / 8 274 行`**，旧记录值 `19 / 8 526` 留痕标注"原文不在仓库，不可复现"，判定改 `可重跑`；同笔把 §3-4 记成 `齐`。
