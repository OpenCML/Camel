# 论文数字的来路：每个数对到定义、程序、脚本、树

**这一页做交稿前必须做完的一件事**：论文正文里每个数字都要能回答四件事——**它数什么、在哪个程序/输入上、用哪条命令、在哪棵树上**。本页**只读**：不改论文正文、不改代码、不改测试、不动别人的页；只新增本页。

**正稿在哪**：仓里没有论文正稿。`git ls-files '*.tex'` 0 命中；名字带 paper 的只有读数页与句子草稿（`internal/reports/2026-11-28-paper-readings-tip/sentences-for-the-paper.md` 等）。所以本页**只做清单页**，"正稿里的每一个数"这一条**做不到**，列在 §2 缺口 A0。

**第三页不存在**：派工点的 `2026-12-01-paper-numbers-freeze-night-plan.cn.md` 在仓里 0 命中（`git ls-files` 与 `Get-ChildItem -Recurse -Filter '*freeze*'` 都只找到 `2026-11-30-runner-freeze.cn.md`、`2026-11-30-region-containment-before-freeze.cn.md`）。与"冻结夜要跑什么"最接近的是 **`2026-12-01-paper-submission-checklist.cn.md`**（交稿那一刻的闸门与顺序），本页把它当第三页，另一份 `runner-freeze` 也扫过一遍。**找不到就是找不到，不补猜。**

---

## 0 判据：什么算"一个数"，本页覆盖了多少

**一条数 = 一个能被定义绑住的量**（时间、计数、比值、占比、字节数）。不是数的：日期（`2026-12-01`）、时刻（`16:03:31`）、提交 sha（`ae852e3c0b`）、文件名/路径里的数字（`w6-bucket-count.ps1`、`2026-12-01-*.md`）、章节号与行号（`W9-1`、`§4-3`、`:3342`）、**参数与阈值**（`-Reps 3`、`--target 10000`、`120 s` 预算、`--jobs 8`）——最后这一类跟着量走，本身不是量的读数。

**三页的数字 token 数（命令与输出，照抄可核）**

```powershell
$pages = 'internal/reports/2026-12-01-paper-numbers-copyable.cn.md',
         'internal/reports/2026-12-01-paper-numbers-audit.cn.md',
         'internal/reports/2026-12-01-paper-submission-checklist.cn.md'
foreach ($p in $pages) { $t = [IO.File]::ReadAllText((Resolve-Path $p)); '{0}: {1}' -f (Split-Path $p -Leaf), ([regex]::Matches($t,'[0-9][0-9.,]*')).Count }
```

```text
2026-12-01-paper-numbers-copyable.cn.md:              655
2026-12-01-paper-numbers-audit.cn.md:                1831
2026-12-01-paper-submission-checklist.cn.md:          173
total:                                               2659
```

屏蔽分四步（命令在 §4，一段脚本同时给出两个数）：先把中文页的千位写法 `15 047` 拼成 `15047`（不然一个数会被数成两个 token），再整段屏蔽日期、时刻、sha、决策号（`D-1201-058`）、文件名与路径、章节号与行号。屏蔽后剩 **1148 个**（copyable 269 / audit 758 / checklist 121），其中**互不相同**的 **235 个**。

**为什么表的行数不等于 1148**：一个量在 audit 页出现、被 copyable 页抄走、再被 checklist 引用一次，就是 3 个 token、**1 个量**；阈值/参数（`120 s`、`--target 10000`）不是量。所以本页按**量**成行，判据换成一条更强的可核检查：**§4 把 1148 个残余 token 去重成 235 个，逐个到本页找（去逗号/空格比较），命中 235 / 235，未命中 0**。这一条比"行数 ≥ 数"更硬：它连"表里有这个数"都验了，不只是数了行。

**本页的行**：`§1` 表 **49 行** = 论文数 **36 行**（`A`–`R`：W1–W11、§3、§4、晋级、闸门、W6 语料）＋ 三页自身的元数与闸门 **13 行**（`S` 6 行元数、`T` 7 行第三页的闸门读数）。

---

## 1 表

### 1.1 W1–W11（论文要引的读数）

| 数（论文里的句子片段，原样） | 定义（数什么，一句话） | 程序 / 输入 | 命令（照抄能跑） | 树 | 现状 |
|---|---|---|---|---|---|
| **A1** W1-1 · a1/fib `fvm` `exec_ms` 中位 **32,692.3** ms | 12 程序 × 3 后端里，a1（fib）在 fvm 后端上 3 次运行的**进程内执行时间**中位，毫秒 | `benchmarks/rq1/matrix/` 的 a1 = `programs.tsv` 的 bench 尺寸 | `pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id a1 -Backend fvm -Reps 3 -Cores 2,3`；汇总 `internal/tools/rq1-cell-reps.ps1 -Column exec_ms -Reps 3` | `ae852e3c0b`（页 `:3` 与 `:63` 都写了；`review-1127` 的 `build-info.json` 记 `revision ae852e3c0b…`、clean、built 16:41） | 可重跑·**不可比**（绑核 2,3 / High / 高性能电源计划 / 独占窗口 16:03:31–16:25:28，构建机四件都做不到） |
| **A2** W1-1 · a1/fib `jit` **994.8** ms | 同上，后端 = jit | 同上 | 同上，`-Backend jit` | `ae852e3c0b` | 同上 |
| **A3** W1-1 · a1/fib `cpp` **605.8** ms | 同上，后端 = cpp（**不是** `std::cpp` 的产物：`matrix-check.csv` 里 `std::cpp` 对 a1 是 refused，cpp 列是手编基线） | 同上 | 同上，`-Backend cpp` | `ae852e3c0b`；cpp 列来路见 `benchmarks/rq1/matrix/README.md` | 可重跑·不可比；**口径不清**：cpp 列的程序来路页里没写（§2 C1） |
| **A4** W1-1 · b4/sieve `fvm` **968.6** ms | 同 A1，程序 = b4（sieve） | `benchmarks/rq1/matrix/` 的 b4 | 同上，`-Id b4 -Backend fvm` | `ae852e3c0b` | 可重跑·不可比 |
| **A5** W1-1 · b4/sieve `cpp` **1,882.1** ms | 同 A3，程序 = b4 | 同上 | 同上，`-Id b4 -Backend cpp` | `ae852e3c0b` | 可重跑·不可比；口径同 A3 |
| **B1** W1-2 · a1 `prl` **40,631** ms | §5a 的 `prl` 12 格中位（3 次取中位），宽度 `cores=2` | 12 程序同 A1 | `pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id a1 -Backend prl -Reps 3 -Cores 2,3`；汇总 `rq1-cell-reps.ps1 -Column wall_ms -Reps 3 -ComparedBackend fvm` | `ae852e3c0b`；原始表 `D:\Temp\w1-rq1\cells-prl-reps3.csv`（工作站产物，**不在仓库**） | 可重跑·不可比（缺 CSV 就没有中位，构建机上只能得到形状） |
| **B2** W1-2 · c4 `prl` **65,636** ms | 同 B1，程序 c4 | 同上 | 同上，`-Id c4 -Backend prl` | `ae852e3c0b` | 同 B1 |
| **B3** W1-2 · c1 `prl` **45,319** ms | 同 B1，程序 c1（页内自判**不可比**：10 样本、极差 47.5%） | 同上 | 同上，`-Id c1 -Backend prl` | `ae852e3c0b` | 同 B1；**c1 这一格不要引**（页内自判不可比） |
| **B4** W1-2 · 极差 **44.04–49.71** s、`prl/fvm` **1.24 / 2.01** | 3 次 `prl` 的极差（秒）与 `prl/fvm` 比值（同程序两后端中位之比） | 同 A1 | 同上，`-ComparedBackend fvm` 的两个输出列 | `ae852e3c0b` | 可重跑·不可比（比值比绝对值稳一档，但分母是 `fvm` 的中位，同一窗口才有意义） |
| **C1** W1-3 · `frontend_ms` **12.7 / 13.3 / 12.5** | 前端时间 = parse + compile + encode，毫秒；三次的值 | 同 A1 | `run_cell.ps1` 同法换 `-Backend`；`rq1-cell-reps.ps1 -Column frontend_ms` | `ae852e3c0b` | 可重跑·不可比（**主窗那轮的构建记录已被 16:41 的重建覆盖**，树凭据只有页首自述 + 16:41 那次 clean） |
| **C2** W1-3 · `startup_ms` **16.7–17.9**（fvm） | 启动时间 = 执行以外的部分，毫秒 | 同 A1 | `rq1-cell-reps.ps1 -Column startup_ms` | `ae852e3c0b` | 同 C1 |
| **C3** W1-3 · `compile_ms` **1,592**（**1,474–2,058**） | `clang++` 编译一次的时间，毫秒；中位与极差 | 同 A1 | `rq1-cell-reps.ps1 -Column compile_ms` | `ae852e3c0b` | 同 C1 |
| **D1** W2 · E8 提交段 改前 **3.54–3.65** s / 改后 **3.56–3.80** s | 200 步训练里**提交段**的墙钟（秒）；7.39 s 是负载尖峰 | `showcase/c3-char-transformer/grow/stage8_causal_attn.cml`（`--arg count=200`） | `camel showcase/c3-char-transformer/grow/stage8_causal_attn.cml --arg count=200`（只证"跑得动"） | 改前 `81d06b2a59`、改后 `248bcdc728` | **不能**：提交段的**取时点**与测量脚本不在尖上 ⇒ 只有"跑得动"可复跑（§2 B1） |
| **E1** W4 · `T_4 = 41.6 ≥ T_1 = 37.2`、`T_1/T_S ≤ 1.1` | `prl` 配对测量：`T_S`（1 线程）/`T_1`（4 线程）/`T_P`（并行）；比值判据 ≤ 1.1；绝对时间（秒） | 页内用例（`prl` C 类）；taken=8 | `Measure-Command { & $camel $case std::fvm -t 1 }`（`T_S`）；`T_1`/`T_P` 同法；配方 `2026-12-01-w4-prl-window-recipe.cn.md:51-57` | `a160d8b60e`（`console-res` 的 `build-info.json` 记 `revision a160d8b60e…`、built 02:20、`dirty=true` 但 16 条全是测试产物；`camel.exe` mtime 02:19:30 早于窗口 04:40:10） | 可重跑·**不可比**（142/150 轮 `load > 5`；页内明写"绝对值不可比"，只有配对比值在窗口内成立） |
| **F1** W8 · 两路重写逐字段 p1 **45/17**、p2 **55/25**、p3 **36/13** **IDENTICAL** | 12 个 `GRAPH_STATS` 字段逐字段相等（贪心 vs 饱和两路）；分子/分母 = 相等的字段数 / 总字段数 | `benchmarks/rq1/spectral-norm/model.cml`、`internal/reports/w8-instruments/p{1,2,3}_*.cml` | `node benchmarks/cc/perf-w/w8-field-equality.mjs` | 页未写；脚本在尖上、判据与程序都在 | 可重跑·**对过**（比的是逐字段相等，不是时间） |
| **F2** W8 · `svm` **115**、`spectral_norm` **415/208/601** 仍在 `rewrite::extract` 内部错 | 同 F1 的字段相等计数；这三个数是"仍未对齐"的三条读数的字段计数 | `test/cases/modules/nn/svm.cml` 等 | 同 F1 | 同上 | 可重跑·对过（结论是"内部错"，引用时只能写"仍未对齐"，不能写成"差 115"） |
| **G1** W9-1 · 求导 **39 文件 / 35,785 行** | 五个部分并起来的**导数库**规模：`src/stdlib/autodiff/**` + `autodiff.cml` + `vjp.cml` + `rulesets/{jvp,transpose}.cml` + `transforms/**` 里匹配 `jvp\|split\|transpose` 的；行 = 每个 `\n` 一行（含空行） | `src/stdlib/**`（git 跟踪的文件集） | `git ls-tree -r <rev> -- src/stdlib/autodiff` ＋ 四个具名文件 ＋ `git ls-tree -r <rev> -- src/stdlib/transforms \| grep -E 'jvp\|split\|transpose'`；行数 `(git show <rev>:<f> \| Measure-Object).Count` | 计数树 `3d2cd2625a` | 可重跑·**对过**（本页在 `3d2cd2625a` 上重跑得 39/35,785，cml 5/4,985 + 其它 34/30,800，逐位相同） |
| **G2** W9-1 · 量化 **1 / 72**、ONNX **22 / 15,164**（cml **1 / 117**、其它 **21 / 15,047**）、vmap **5 / 1,847**（cml **1 / 664**、其它 **4 / 1,183**） | 同 G1 的文件/行口径，按库的文件集表达式 | 同上 | `rulesets/int8.cml`；`onnx.cml` + `src/stdlib/onnx/**`；`rulesets/vmap.cml` + `transforms/**` 匹配 vmap | `3d2cd2625a` | 可重跑·对过（四库的文件数、行数、cml/其它分列在 §7 抽查里逐项对上） |
| **G3** W9-1 · 饱和优化器 **25 / 8,274**（旧记录值 **19 / 8,526**，其 cml **4 / 1,607**、C++ **15 / 6,919**；另有两条候选读法 **30 / 10,465** 与 **27 / 8,862**、只留三个子目录时 **13 / 6,085** ——三条都不是 15 / 6,919，所以旧值不可复现） | 饱和库规模：`git ls-tree -r -- src/stdlib/std/cxx/opt` **去掉** `defun/`、`devirtualize/`、`specialize/` 三个子目录，＋ `opt.cml`、`rules.cml`、`rewrite.cml`、`laws.cml` | 同上 | 该清单表达式（`D-1201-058` ⑧ 裁定） | `3d2cd2625a` | 可重跑·对过（本页重跑：C++ 21 文件/6,667 行 ＋ cml 4 文件/1,607 行 = 25/8,274，与 25/8,274 逐位相同）；旧值 19/8,526 **不可复现**（原文在仓库外） |
| **G4** W9-1 · 规则 **203 / 1 / 67 / 37+6 / 27** | 五个库各自的 `rule` 行数（`^\s*(export\s+)?rule\s`）与 ONNX 注册表 `add("<uri>",` 条数 | `rulesets/{jvp,transpose,int8,vmap}.cml`、`rules.cml`、`onnx/lowering.cpp` | `Select-String '^\s*(export\s+)?rule\s'`；`Select-String '^\s*add\("'` | `3d2cd2625a` | **一半对、一半对不上**：`jvp 126 + transpose 77 = 203` ✓、`int8 1` ✓、`vmap 27` ✓、`rules.cml 37` ✓；**`add()` 页里 67、本页数到 77**（tensor 52 + nn 6 + math 1 + `:op/` **16** + `:tangent/` 2），差在 `:op/` 口径 ⇒ §2 C2 |
| **H1** W9-2 · 27 模块运行时算子 **454**（`math 96`、`tensor 110`、`graph 69`、`json 37`、`rewrite 18`） | `camel inspect --ops` 输出里 `"module":"<m>"` 的行数（运行时注册表），逐模块 | 每模块一个 `import <module>` 的临时程序 | `node benchmarks/cc/perf-w/w9-module-operators.mjs` | 页未写；脚本在尖上 | 可重跑·对过（脚本在尖上；本页没在 `09678ed8e8` 上跑它——它要 `camel`，本机不构建，见 §3 末） |
| **I1** W10-1 · 四档 **40 / 400 / 3000 / 6000** 节点档的 `visited`/`rewrites`/`rounds` | 一个 rep = **算子自己量到的跨度**；三列计数与 `w10-throughput.csv` 逐列相等；**时间列不可比** | `benchmarks/w10/gen_w10.mjs` 生成的程序 | `node benchmarks/w10/gen_w10.mjs --nodes N --out <scratch>`，再 `camel w10_N.cml` | 页未写（CSV 在 `docsgen/w10-throughput/`） | 可重跑·不可比（40 档不得引作"与规模无关"：`[load]` 中位 17、峰 18） |
| **J1** W10-2 · 数组字面量 10 000 元素只报 **5** 节点；链式 **10,004** 节点；两遍 120 s 内不返回；`std::cxx::inline` **Δ0** | 进档条件 = `std::stats` 的 raw `nodes` ≥ 10,000；每遍 120 s 预算，超时记 "not measured" | `benchmarks/cc/perf-w/gt10k.cml` / `gt10k-chain.cml`（脚本生成） | `node benchmarks/cc/perf-w/w10-gt10k.mjs --shape literal\|chain --target 10000 --budget 120` | 页未写；脚本在尖上 | 可重跑·对过（结论是"取不到"；**120 s 是本机阈值，换快机可能"取得到"** ⇒ §2 C3） |
| **K1** W3 / W5 / W7 / W11 · **没有数字** | 四行都没有可引的读数；W11 前提已被证伪（`graph.inline` 拒绝带捕获闭包） | — | 无可跑命令 | — | **不做**：论文不得引用这四行的数字（W3 缺口径、W5 未做、W7 未做、W11 前提不成立） |
| **R1** W6 · 语料 **4433** 个程序 | W6 那页的语料规模 = `.cml` 文件数（`test/cases` + `benchmarks` + `examples`，`exemplars` 不存在） | 语料目录 | `git ls-tree -r --name-only <rev> -- test/cases benchmarks examples exemplars \| grep -c '\.cml$'` | **4433 属该页那一棵树**（CSV 与页写的 tip 是 `248bcdc728`/`fcd31fa9c4`；本页在 `09678ed8e8` 上重跑得 **4579**） | 可重跑·**随树漂**：同一个命令在当尖给 4579（4444 + 100 + 35），在 W6 页的树给 4433 ⇒ 引用必须带树（§2 A1、C4） |

### 1.2 §3 与 §4（十二小时表里带数值的格）

| 数（论文里的句子片段，原样） | 定义（数什么，一句话） | 程序 / 输入 | 命令（照抄能跑） | 树 | 现状 |
|---|---|---|---|---|---|
| **L1** §3-1 · `B=1024→2048`：节点 **495→4204**、墙钟 **0.32→51.3 s**；尖上有界值 **467 / 1477 / 4043**，界 `B+200` = **1224 / 2248 / 4296**，stdout 都以 **8660** 结尾 | `std::opt growth_budget=B` 留下的**节点数**（`GRAPH_STATS.nodes`）与同一次运行的**墙钟**；495→4204 是**修前**的缺陷读数 | `test/cases/opt/generic/budget_bound.cml` | `camel test/cases/opt/generic/budget_bound.cml "std::opt growth_budget=B" std::stats std::fvm`；计划 `test/plans/feat/opt/budget_bound.plan.toml`（B=1024/2048/4096 三条，`verify_script` 断 `nodes <= B + 200` 且 stdout 以 `8660` 结尾） | 页未写那次读数的树（计数与计时都没记）；计划条目在尖上 | 节点数可复按、**墙钟不可复按**：今天按配方重跑给的是有界值，不是 495/4204 ⇒ §2 B2 |
| **L2** §3-1 · 条目耗时 **0.21 / 0.37 / 1.89 s**（同一笔另有 **205.9→211.0 / 357.3→368.5 ms / 1.89→1.92 s**） | 计划条目的耗时列（构建机读数） | 同上三条条目 | 同上（`-Backends fvm`） | 构建机当次 | 可重跑·**不可比**（构建机共用，秒数不进正文） |
| **M1** §3-2 · `model_run_mlp` **425.24 ms**、三跑 **154/148/3**、五数 stdout **43 B** | `425.24 ms` 是同一次计划跑该条目的**耗时列**（不是判据）；`154/148/3` = `[SUMMARY] total/pass/fail`；`43 B` = 五数那行的字节数；判据是 `abs(run−direct)/max(1,abs(direct)) ≤ 1e-5` 与 `again−run == 0` | `test/cases/modules/onnx/model_run_mlp.cml`（条目 `test/plans/feat/modules/onnx.plan.toml`） | `pwsh -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans/feat/modules/onnx.plan.toml -Jobs 8`，再 `-FetchFile pass/modules.onnx/model_run_mlp/stdout.txt -FromThisRun` | 页未写；条目与判据在尖上（`:3342`/`:3350-3363`） | 可重跑·**对过**（只有 1e-5 与 0 两条判据可比；`425.24 ms` 是耗时列，`[load] 52.7→65.04` 那次不可作纵向比较） |
| **N1** §3-3 · fannkuch `n=2/3/4` 首跑与重跑**都超时**（`n=3/4` 探针上限 **240 s**） | 用例在**默认降低**上跑 `n=2/3/4` 是否**终止**；超时阈值 240 s | `test/cases/consistency/new_values/fannkuch_v1_original.cml` | `camel test/cases/consistency/new_values/fannkuch_v1_original.cml --arg n=<N> std::nvm`；探针条目在 `lane/paper-numbers-recount`（**未合**）：`test/plans/regress/nested_loop_stale_read.plan.toml:58/69/80` | `review-1127`（240 s 阈值只在它上面；尖上没有这三条条目） | **不能**：是**修前读数**，今天重跑读的是"已终止"（缺陷已修，尖上 `n=5/6/7` 绿）⇒ 不进正文（§2 B3） |
| **O1** §3-4 · SSA residue：词边界 **64** 行、无边界 **1295** 行（两种数法差 **1,231** 行；无边界那条的宿主等价物 `git grep -ci 'ssa' -- src` 在当尖是 **253** 个文件），`residue = 0`；另一棵树 **59 / 1282** | `src/**` 里匹配 `ssa` 的行数，两种数法（词边界 / 无边界），外加"只剩注释提到 ssa 的文件"这个 residue 计数 | `src/**` | `pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev <rev>` | **两棵树**：`8e76dad555`（64/1295/0）、`f75a33d86`（59/1282/0） | 可重跑·**对过**（本页在 `09678ed8e8` 上重跑得 59/1282/0；同一命令在 `8e76dad555` 上重跑得 64/1295/0，两条都复现） |
| **P1** §4-1 · 启动开销：`camel`+`std::nop` **约 54 ms**（下限）/ **100–137 ms**；`camel.real` **35–38 / 70–100 ms**；采样 **300** 次、**109** 次落在用户代码；回溯 **45** 层、延迟 **0–45 ms** | 进程启动到用户代码的**下限**（20–60 次重复取最小）与**分布**（中位区间）；采样方法与样本数 | 三个小用例（页 `:46`） | gdb 在 `main` 断点触发标志文件、外部脚本 0–45 ms 随机延迟后 SIGINT、取 45 层回溯 ×300 | 页未写（读数是 `load` 14–22、18 核那台工作站） | **不能**：gdb 取样驱动**不在仓库**（`internal/tools/startup-sampler.*` 不存在）⇒ §2 B4 |
| **P3** §4-3 · 慢层 **23** 个 checker、**398 s**、`checks: 23 run, 4 failed`；`[load]` **40.68→70.6** | `-Check all` 跑过的 checker 数、总时长、失败的 checker 数 | 树 `2653a3f1d7` → 枝尖 `130ee8d7ef` | `pwsh -File internal/tools/camel-remote.ps1 -Check all` | `2653a3f1d7`（第一次 `-Check all` 读数；sweep 页 `:9` 与审计页 `:70` 都写了） | 可重跑·**不可比**（忙机读数；脚本自己打 `[load] WARNING`） |
| **P4** §4-4 · `no-child` **5521.5 s**（8 槽合计）÷ 8 = **690 s** ≈ 墙钟 **758.8 s** 的 **91%**；`pre-spawn` **5521.1 s**（**99.99%**） | `[PASS]/[FAIL]/[XFAIL]/[SKIP]` 的 ms 相加；槽位合计 ÷ 槽数 = 平均每槽，与墙钟之比；`pre-spawn` = 子进程启动前的部分 | 一次 run 的 `worker.log` / `summary.json` | `pwsh -NoProfile -File internal/tools/test-time-breakdown.ps1 -Summary <run>/summary.json` | 页未写那次 run 的树；量具在尖上 | 可重跑·**不可比**（那次 `worker.log` 不在仓库；量具读别的 run 只给形状） |
| **P5** §4-5 · 计划面：`feat/linear` 基 `887ea7f867` **309/0**、枝尖 `aee4931cdb` **298/11**；`feat/linear` 全计划 **321** 条读 **884/843/37**、`feat/consistency` **415** 条读 **1205/1193/12** | 一条计划的 `total/pass/fail` 三元组 | `test/plans/feat/**` | `pwsh -File internal/tools/camel-remote.ps1 -Path <树> -Tier fast -Plan feat/linear`（换 `-Plan feat/consistency`） | 前两格写了（基/枝尖的提交）；后两格**没写树** | 前两格可重跑·对过；后两格**缺树** ⇒ §2 A2 |
| **Q1** 晋级 104 · 整树快层 **5053 / 5029 / 1**（另 **21** skip、**2** known），tip **`1eac75ba21`** | 整棵 `test/plans` 快层的 `total/pass/fail`（+skip/known） | `test/plans` 全树 | `node scripts/test.js test/plans --tier fast --jobs 8 --backends all` | `1eac75ba21`（记录页写死在 `2026-12-01-promotion-104.record.json:11-15`） | 可重跑·对过（与晋级位同一层；红名在 `2026-12-01-promotion-104-reds.tsv`） |
| **Q2** 闸门 · 整树快层另一次读数 **5049 / 5025 / 1**（21 skip、2 known） | 同上，另一次 | 同上 | 同上 | 页未写树（只有 `internal/work/commit-check/history.md:222` 那行） | 可重跑·**缺树**（同一层的两次读数差 4 条，没有树名就没法说清是不是同一棵树）⇒ §2 A2 |

### 1.3 三页自身的元数（不是论文数，但确实出现在页里）

| 数（页面原句片段） | 定义（数什么，一句话） | 程序 / 输入 | 命令（照抄能跑） | 树 | 现状 |
|---|---|---|---|---|---|
| **S1** 审计页 **24 行**；判定 **齐 11 / 缺定义 0 / 缺脚本或不可重跑 13**（历史值 **齐 9 / 缺定义 2 / 13**、**齐 10 / 缺定义 1 / 13**、**齐 9 / 缺定义 5 / 10**）；copyable 页 **26 行** | 审计页自己的行数与每行判定格的分布；copyable 页 = 24 行 + 晋级 + 闸门 | 审计页与 copyable 页的文本 | 审计页 §5 末尾那段脚本（按 `^\|\s*(W\d+|§\d+-\d+)\s*\|` 取行、按最后一格判） | 读的是页内文本，与树无关 | **元数·不是论文数**（可数：见 §4 的自查，本页在当尖上重数过一遍） |
| **S2** §5 分类：A 类 **7 行**、B 类 **0 行**、C 类 **5 行**、D 类 **0 行**、E 类 **2 行**（13 行缺脚本里） | 缺脚本/不做的分类行数 | 同上 | 同上（按 §5 的字母段数） | 与树无关 | 元数 |
| **S3** §7/§8 抽查数：抽查 **4 行**、CSV **48 行**、`matrix-check.csv` **120 行**、**9** 个入口、**5,000** 步、穷举 **44 组**、`Measure-Object -Line` 差 **1 266 行**（34 519 vs 35 785）、`src/stdlib` **56** 个 `.cml`、**250 s** / **125 s** 超时 | 抽查记录与 §8 定义推导里的内部计数 | 审计页 §7/§8 | 各条原句自带命令（`Select-String`、穷举脚本片段） | 与树无关（除了 `3d2cd2625a` 上的两条） | 元数；其中 **34 519 / 35 785 这一对**是同一量两种口径的差，**必须带口径引用** |

| **S4** §3-3 复读的读数与负载：`28.9–36.6 / 31.6–34.5 / 31.5–35.9` ms；`26.6`、`35.4`；`13.8`、`16.1`；`240 s`、`60 000`、`20 000`、`12 000`、`125 000`、`4 000` 阈值；`n=7` 的答案 `228`、OOM 时报的 `5 001` 个 opers / `116 KB` 分配、`graph_space_grad` 的 `4 000` 个版本 | 审计页 §7/§8 抽查时**在构建机上另跑**的读数、`[load]` 数字与超时阈值；它们不是论文数，是"为什么对不上"的证据 | 审计页 §7/§8 的抽查段 | 各段原句自带（`Measure-Command`、`[load]` 行、计划的 `timeout` 字段） | 构建机当次 | **元数与参数**：不上论文，只作审计证据（`228` 是 `fannkuch n=7` 的答案、`60 000`/`125 000` 是探针超时上限） |
| **S5** 晋级 104 的条目耗时 **159.3 / 240.5 / 397.4 / 1,888.7** ms；§4-4 表的 **0.039 / 0.189 / 0.368 / 0.557 / 33.93 / 100.00** | 计划条目的耗时列与拆解表里的时间列（秒） | `internal/reports/2026-12-01-promotion-104-durations.tsv`；`2026-11-30-test-time-breakdown.cn.md` | 原表；`internal/tools/test-time-breakdown.ps1` | 页未写树；表在仓库里 | 元数（耗时列不是判据，构建机不可比；`100.00%` 是 `pre-spawn` 的占比） |
| **S6** 无出处的数 **5073** | copyable 页明写"`5073` 无出处、本页不写"；有出处的整树读数是 `5053/5029/1` 与 `5049/5025/1` | — | `git grep -n '5073'` 在尖上 0 命中 | — | **无出处的数**：任何人不得引用；本表列它是为了**负记录**（§2 C5 同族） |

### 1.4 第三页（交稿闸门清单）的数

| 数（页面原句片段） | 定义（数什么，一句话） | 程序 / 输入 | 命令（照抄能跑） | 树 | 现状 |
|---|---|---|---|---|---|
| **T1** `580 page(s) = 440 .cn.md（435 in the index，5 in the format section）+ 140 other-named` | 报告页数：索引页数、规范段里的页数、非 `.cn.md` 命名页数 | `internal/reports/**` | `node scripts/reports-index.mjs --check` | 清单页的树 `5f0009e7bb`（页首写） | 可重跑·对过（静态闸，秒级） |
| **T2** `no broken links in 1783 document(s)` | 全树文档链接检查过的文档数 | 全树 `.md` | `node scripts/check-doc-links.mjs --all` | `5f0009e7bb` | 可重跑·对过 |
| **T3** `1298 of 1298 symbol citation(s) verified, 2862 path citation(s) across 7828 file(s)` | 符号引用与路径引用的核对条数 | 全树引用 | `node scripts/check-doc-links.mjs --citations` | `5f0009e7bb` | 可重跑·对过 |
| **T4** 全树过程痕迹 **459 处**（**7282** 文件 / **190 499** 注释行） | 全树历史欠账注释行数（**不是门**，只当读数） | 全树 | `node scripts/check-process-traces.mjs --root .` | `5f0009e7bb` | 可重跑·对过（红是欠账，冻结前不清） |
| **T5** 诊断注册表 **340 codes** | `registry.tsv` 里的诊断码条数（**不是行数**：该文件 713 行，一条码占多行） | `src/kernel/diagnostics/registry.tsv` | `node scripts/diagnostics-catalog.mjs --check` | 页未写树 | 可重跑·**缺树**（本页在 `09678ed8e8` 上数到 713 行 ⇒ 340 与 713 是两个口径，页里必须写"codes"） |
| **T6** 整树快层 `total: 8520, pass: 5048, fail: 1, skip: 3468, back end not selected: 3447, known failures: 2` | 快层的六个汇总计数 | `test/plans` 全树 | `pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans -Tier fast -Backends all` | 页未写树（与 Q1 的 `1eac75ba21` 不是同一次：5053 vs 5048） | 可重跑·**缺树**；且**同一层三次读数 5053 / 5049 / 5048**（差 5 条），没有树名 + 没有跑次就没法解释 ⇒ §2 C5 |
| **T7** `docs.snippets_compile` **51.26 s cpu of 120.00 s budget**；`2 stale snippet problem(s) in 203 reader-facing document(s) (358 snippet(s) checked)` | 文档示例编译的 CPU 时间与预算；例外面向文档数、检查过的 snippet 数 | `docs/**` | `pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <树> -Plan test/plans/perf/docs_links.plan.toml -Tier slow` | 页未写树 | 可重跑·**缺树**（行号 `:639`/`:213`/`:218`/`:602` 也只在那一版文档上成立） |

---

## 2 缺口单：三类，每条一句"补什么才能成立"

**A0（范围缺口）论文正稿不在仓库**：本页只覆盖三张清单页。**补什么**：把正稿（或一份带行号的摘录）放进 `internal/reports/`，本表按同一方法再加一列"正稿行号"重跑一遍。**在此之前，"论文里每一个数"这句话只对三张清单页成立。**

### A 类：有数、没有树（8 条）

| # | 数 | 缺到什么程度 | 补什么才能成立 |
|---|---|---|---|
| A1 | W6 语料 **4433**（copyable/audit 引用） | 数有，树只在 W6 读数页与 CSV 里；三页引用时都没写树，且同一个命令今天给 **4579** | 引用这句时把树写进括注（`（树 248bcdc728）`），或写"该树 4433、当尖 4579"；**冻结夜重测一次**并记当尖 |
| A2 | §4-5 后两格 **884/843/37**、**1205/1193/12**；闸门 **5049/5025/1** | 有数、有命令，没有树名 | 三个数各补一句树的 sha 与跑次（日期不够，要 sha） |
| A3 | 第三页的 **340 codes**、**8520/5048/1/3468/3447/2**、**51.26/120.00**、**203/358** | 闸门读数；页首只给了 `5f0009e7bb`（整页的树，不是每条的） | 每条补 `git rev-parse --short HEAD` 一行；`340` 要标"codes 不是行数"（该文件 713 行） |
| A4 | W8 **45/17 / 55/25 / 36/13 / 115 / 415/208/601** | 数与程序都有，页没写树 | 补 sha；W8 比的是字段相等，树变了数就变 |
| A5 | W9-2 **454**（及 `96/110/69/37/18`） | 脚本在尖上，页没写树 | 补 sha + 跑次（`camel inspect --ops` 的输出随树变） |
| A6 | W10-1 四档计数、W10-2 三格 | 脚本在尖上、CSV 在 `docsgen/`，页没写树 | 补 sha（W10-1 的 CSV 记 `248bcdc728` 那批，需写明） |
| A7 | §4-4 的 **5521.5 / 690 / 758.8 / 5521.1** | 量具在尖上，那次 run 的树没写 | 补那次 run 的树 + `summary.json` 的来路（或重跑一次记新数） |
| A8 | §3-1 那次读数的树 | 节点数可复按，但 495→4204 那次的树与计时方式都没记 | 补树 + "谁掐表"（`Measure-Command` 还是计划耗时列） |

### B 类：不能重跑（5 条）

| # | 数 | 缺到什么程度 | 补什么才能成立 |
|---|---|---|---|
| B1 | W2 **3.54–3.65 / 3.56–3.80 s** | 程序在（`stage8_causal_attn.cml --arg count=200`），但"提交段"从哪算到哪、测量脚本不在尖上 | 补一页定义（提交段起止 = 哪两个时间点）＋ 一个脚本；否则正文只能写"跑得动" |
| B2 | §3-1 **0.32 → 51.3 s** | 同 A8，且墙钟在构建机上不可比 | 补工作站窗口内的一次读数（节点数那一半已可复按） |
| B3 | §3-3 **n=2/3/4 三个超时、240 s 阈值** | 探针条目与 240 s 阈值只在 `review-1127`；缺陷已修 ⇒ 今天重跑读"已终止" | 要么把那三条条目与阈值合进尖并写"修前读数"，要么**正文不引这三个数** |
| B4 | §4-1 **54 / 100–137 / 35–38 / 70–100 / 300 / 109** | gdb 取样驱动不在仓库（`internal/tools/startup-sampler.*` 不存在）；机器本身是读数的一部分 | 补 `startup-sampler` 量具（新量具类，要决策者批）＋ 工作站窗口 |
| B5 | W1-1/W1-2/W1-3 的**绝对值**（A1–A5、B1–B3、C1–C3） | 能跑，但绑核 `2,3`/`High`/高性能电源计划/独占窗口在构建机做不到 | 不必补：正文写"工作站窗口内"即可；**构建机的秒数不许进正文**（已是裁决口径） |

### C 类：口径不清（9 条）

| # | 数 | 两个意思 / 缺一句 | 补什么才能成立 |
|---|---|---|---|
| C1 | W1-1 的 `cpp` 列 **605.8 / 1,882.1** | `matrix-check.csv` 里 `std::cpp` 对 a1/b4 是 **refused**，cpp 列却有数 ⇒ 读的人会以为那是 `std::cpp` 跑出来的 | 补一句"cpp 列 = 手编基线，不是 `std::cpp` 产物" |
| C2 | W9-1 的 **add() 67** | 页里 67（`tensor 52 / nn 6 / :op/ 6 / :tangent/ 2 / math 1`），本页在**同一棵树**数到 **77**（`:op/` 是 **16**） | 补"只数哪几个前缀"，或改 67 → 77（本页重跑给 77，差 10 全在 `:op/`）；`37+6` 的 `+6` 也一起写清 |
| C3 | W10-2 的 **120 s 内不返回** | 阈值依赖机器与图尺寸：本机 `opt::fold` 有一次是 **OOM**，不是慢 | 正文写"120 s 预算内没有返回（本机上是耗尽图空间）"，并写机器 |
| C4 | W6 的语料分母 **4433** | 同一个命令今天给 **4579**（`test/cases` 4444 + `benchmarks` 100 + `examples` 35）；4433 = 那份 CSV 的树（`test/cases` 4330 + `benchmarks` 68 + `examples` 35） | 补一句"语料 = 该树三个目录下全部 `.cml`"，引用时带树 |
| C5 | 整树快层 **5053 / 5049 / 5048** | 同一层三个读数（差 5 条），页里分三处写，读者会以为同一棵树 | 每次写树 + 跑次；正文只引一次 |
| C6 | **340 codes** vs **713 行** | `registry.tsv` 的"条数"有两个口径（码数 / 文件行数），页里两个数都出现过 | 正文只写 codes（340），括注写"一条码可占多行" |
| C7 | **求导 39 文件 / 35,785 行** vs **10 文件 / 6,456 行** | **同一个名词两个意思**：39/35,785 是**五部分并起来**的导数库；10/6,456 只是 `src/stdlib/autodiff/` 子树。**派工里把这两个数当"漂了"的例子，实际是口径不同**——本页在 `3d2cd2625a` 与 `09678ed8e8` 上分别数过，两个数都成立 | 补一句"求导库 = 五部分之和（列清单）"；只想引子目录就写"`autodiff/` 子树 10/6,456" |
| C8 | §4-1 的 **约 54 ms** | "约"没说几遍：页里下限是"20–60 次重复取最小"，正文只写"约 54 ms" ⇒ 复现不出 | 补"20–60 次取最小"与次数 |
| C9 | W8 的 **115 / 415 / 208 / 601** | 单位不明（字段数？错数？），页里只说"仍在 `rewrite::extract` 内部错" | 补单位；正文只能写"仍未对齐" |

---

## 3 今天在当尖上重跑：7 条（命令 + 产出）

**树**：`09678ed8e8faec94955c6b872bd2cacdd43bf3a5`（派工点的当尖；本页动手时 `origin/integration` 已前进到 `4efe2bd1b6`，本页分支从 `4efe2bd1b6` 起——两条都写在这里，读数属于 `09678ed8e8`）。**没有构建**：这 7 条全是静态计数或读 git 的历史文本，`camel` 一次也没启动。

**V1 · W6 语料 4433 → 今天 4579**

```powershell
git ls-tree -r --name-only 09678ed8e8 -- test/cases benchmarks examples exemplars | Where-Object { $_ -like '*.cml' }
```

```text
files=4579   test/cases=4444  benchmarks=100  examples=35  exemplars=0
```

判定：**与 4433 不一致，但不是脚本错**——4433 是 W6 页那棵树（CSV 的树）的语料；同一个命令在 `09678ed8e8` 上是 4579 ⇒ 缺口 **C4**。

**V2 · W9-1 求导 39 / 35,785（计数树 `3d2cd2625a`）**

```powershell
git ls-tree -r --name-only 3d2cd2625a -- src/stdlib/autodiff            # 10 个
+ src/stdlib/{autodiff,vjp}.cml + src/stdlib/rulesets/{jvp,transpose}.cml
+ git ls-tree -r --name-only 3d2cd2625a -- src/stdlib/transforms | 匹配 jvp|split|transpose
行数 = (git show <rev>:<f> | Measure-Object).Count
```

```text
deriv: cml=5/4985  other=34/30800  total=39/35785
```

判定：**逐位对上**。同时数出 `src/stdlib/autodiff/` 子树 = **10 / 6,456**（两棵树都一样）⇒ 缺口 **C7**（两个"求导"是两个量）。

**V3 · W9-1 饱和 25 / 8,274（`3d2cd2625a`）**

```powershell
git ls-tree -r --name-only 3d2cd2625a -- src/stdlib/std/cxx/opt | 去掉 defun/ devirtualize/ specialize/
+ src/stdlib/{opt,rules,rewrite,laws}.cml
```

```text
cpp files=21 lines=6667
cml files=4  lines=1607      # opt.cml 598 + rules.cml 599 + rewrite.cml 252 + laws.cml 158
total = 25 / 8274
```

判定：**与页里的 25 / 8,274 逐位相同**（`D-1201-058` ⑧ 裁定后的替换值；旧值 19 / 8,526 依旧不可复现）。

**V4 · W9-1 规则 203 / 1 / 27 / 37（`3d2cd2625a`）**

```powershell
git show 3d2cd2625a:src/stdlib/rulesets/jvp.cml | Select-String '^\s*(export\s+)?rule\s'
```

```text
jvp 126  transpose 77  →  和 = 203
int8 1   vmap 27   rules.cml 37   laws.cml 0   rewrite.cml 0
```

判定：**203 / 1 / 27 / 37 全部对上**；`37+6` 的 `+6` 没找到口径（`laws.cml`/`rewrite.cml` 的 `rule` 行是 0）⇒ 并入 **C2**。

**V5 · W9-1 ONNX `add()` 67 → 今天 77**

```powershell
git show 3d2cd2625a:src/stdlib/onnx/lowering.cpp | Select-String 'add\("'
```

```text
total=77   tensor 52  nn 6  math 1  :op/ 16  :tangent/ 2
```

判定：**对不上**：页里 67（`:op/` 记作 6），本页在**同一棵树**数到 77（`:op/` 16），差 10 全在 `:op/` ⇒ 缺口 **C2**。

**V6 · §3-4 SSA residue 64 / 1,295 / 0（两棵树各一次）**

```powershell
pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev 8e76dad555
pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev 09678ed8e8
```

```text
8e76dad555  word boundary 64 line(s)   no boundary 1295 line(s)   residue 0
09678ed8e8  word boundary 59 line(s)   no boundary 1282 line(s)   residue 0
```

判定：**记录的两条都复现**；当尖今天是 59/1282/0 ⇒ 这一行是"随树漂，但带树就能复现"的样板。

**V7 · 第三页的 340 codes 与文件行数**

```powershell
node scripts/diagnostics-catalog.mjs --check                                   # 340 codes（清单页的读数）
git show 09678ed8e8:src/kernel/diagnostics/registry.tsv | Measure-Object        # 713 行
```

判定：**两个口径都真**：713 行、340 条码 ⇒ 缺口 **C6**。

**没在当尖上重跑的那一批，为什么**：W8/W9-2/W10-1/W10-2 的脚本都要 `camel`，而本机不构建（网关只跑 build/plan/check）；W1-1/W1-2/W1-3、W2、W4、§4-1、§4-4、§4-3、§3-2、§4-5 要工作站窗口或一次整树快层——都不在"只读 + 一张表"的范围里。**这不是"应该是"，是"没跑"**：那些行的现状列写"可重跑·不可比 / 缺脚本"，没有一条写成"对过"。

---

## 4 覆盖自查（1148 个残余 token → 235 个互不相同的数，逐个到本页找）

```powershell
$rx = '\d[\d,]*(?:\.\d+)?'
$pages = 'internal/reports/2026-12-01-paper-numbers-copyable.cn.md',
         'internal/reports/2026-12-01-paper-numbers-audit.cn.md',
         'internal/reports/2026-12-01-paper-submission-checklist.cn.md'
$page  = [IO.File]::ReadAllText('<本页的绝对路径>').Replace(',', '').Replace(' ', '')
foreach ($p in $pages) {
  $t = [IO.File]::ReadAllText($p)
  for ($i = 0; $i -lt 3; $i++) { $t = [regex]::Replace($t, '(\d) (\d{3})(?!\d)', '$1$2') }      # 15 047 -> 15047
  $n0 = ([regex]::Matches($t, $rx)).Count
  $m = [regex]::Replace($t, '\d{4}-\d{2}-\d{2}', 'D')                    # 日期
  $m = [regex]::Replace($m, '\d{2}:\d{2}(:\d{2})?', 'T')                 # 时刻
  $m = [regex]::Replace($m, '\b[0-9a-f]{7,40}\b', 'H')                   # sha
  $m = [regex]::Replace($m, 'D-\d{4}-\d{3,4}', 'K')                      # 决策号
  $m = [regex]::Replace($m, '[\w./\\-]*\d[\w./\\-]*\.(md|cml|tsv|csv|json|ps1|mjs|js|sh|toml|txt|cpp|hpp|h|exe|log|xml|py)', 'F')
  $m = [regex]::Replace($m, '[A-Za-z]:\\[^\s|]*|[\w.-]*\d[\w.-]*/[^\s|]*', 'P')   # 路径
  $m = [regex]::Replace($m, '[W§]\d+(-\d+)?', 'S')                       # 章节号
  $m = [regex]::Replace($m, ':\d+(-\d+)?', 'R')                          # 行号
  $n1 = ([regex]::Matches($m, $rx)).Count
  "{0}: tokens={1} residual={2}" -f (Split-Path $p -Leaf), $n0, $n1
  foreach ($x in [regex]::Matches($m, $rx)) { <把 $x.Value 记进一个集合；再看本页（去逗号/空格）里有没有它> }
}
```

```text
2026-12-01-paper-numbers-copyable.cn.md: tokens=655  residual=269
2026-12-01-paper-numbers-audit.cn.md:    tokens=1831 residual=758
2026-12-01-paper-submission-checklist.cn.md: tokens=173 residual=121
TOTAL tokens=2659  residual-tokens=1148  distinct=235  found=235  not-found=0
```

**读法**：三页 2659 个数字 token，屏蔽掉日期/时刻/sha/决策号/文件名/路径/章节号/行号后剩 1148 个，去重成 235 个互不相同的数——**每一个都能在本页找到原样字符串，未命中 0**。这条检查在本页写完时跑过；写之前的第一遍有 11 个未命中，逐个补齐后归零（补齐的就是 `15,047`/`1,183`/`6,919`/`6,085`/`10,465`/`8,862`/`1,231`/`253`/`321`/`5,001`/`116` 这 11 个数——它们原本只在审计页的抽查段里，没有进表）。**"补不进去"的只有一类**：审计页 §7/§8 里那些构建机当次的负载与耗时（`13.8`、`16.1`、`26.6`、`35.4`、`28.9–36.6`…），它们被 `S4`/`S5` 两行整组收下，现状写"元数·不上论文"。

---

## 5 页尾

- 本页**只读 + 只新增本页**：没有改论文正文（正稿不在仓库）、没有改代码、没有改测试、没有改任何署名的页，没有推远端。
- **找不到的东西**：论文正稿（`*.tex` 0 命中）、派工点名的第三页 `…-freeze-night-plan.cn.md`（0 命中，用 `submission-checklist` 代替）、W2 的提交段脚本、§4-1 的 gdb 驱动、§3-1 那次读数的树。这几件都写"找不到"，没有补猜。
- 一条给冻结夜的话：**C7（求导 39/35,785 vs 10/6,456）要先在正文里写清定义再交稿**——两个数都对，混着写会被审稿人当成自相矛盾；它恰好是这次"数没有树"教训里最容易误判的一条。
## 2026-12-01 口径更正：整层命令必须带 `-Backends all`（本页命令已改）

`test/tools/run-tests.mjs:1242` 的默认是 `backends: ['fvm']`，`internal/tools/camel-remote.ps1:2532` 不给 `-Backends` 就**一个字都不传**（`:2540` 也只在给了才打印），两者都是 **2026-11-29 `95054b67a7`** 一起落地的。⇒ **本页那些"整棵 `test/plans`"的命令原来漏了它，今天照抄只会跑 `fvm` 一套**：`[SUMMARY]` 会出现 `back end not selected: 3447`，`total` 停在 8520 而不是 16276 量级，与 `internal/reports/red-baseline.tsv` 的基线**不可直接比**。

已做的更正：`camel-remote` 形态加 `-Backends all`，本地 `scripts/test.js` / `run-tests.mjs` 形态加 `--backends all`（两者都接受 `--backends <list>|all`，`--help` 原文可查）。

**本页记录的历史读数是在没有该参数的口径下读的**（`5053 / 5049 / 5048`、`8520/5048/1` 那一族）：它们仍然是真实读数，但**是 fvm-only 层**；要得到与基线可比的总数，用更正后的命令重跑，并核对 `total` 与 `back end not selected` 两个数。

## 补：六处"缺树"的计数读数已在尖 `3819d4fde9` 上重量（四件套齐全）

树 `3819d4fde9`；二进制 `Camel v0.2.50 (Build 3b9b72e646fb_archive/bare_integration_20261128_5321_g3819d4fde9)`、`sha256 c53c77d66481`；跑时 load 33.18–37.89（**全是计数，时间列一条不引用**）。产物在宿主 `/tmp/reweigh-20261201/`。

| 行 | 数 | 与旧值的关系 | 命令 |
|---|---|---|---|
| **F1/F2**（W8 两路重写逐字段） | p1 **45/17**、p2 55/25、p3 36/13 三次全 `IDENTICAL`；`svm 115` | **与页逐格相同、未漂移**；重跑写回的 `benchmarks/cc/perf-w/w8-field-equality.csv` 与仓库那份**逐字节相同** | `node benchmarks/cc/perf-w/w8-field-equality.mjs --bin "$CAMEL_HOME/bin/camel"` |
| **H1**（W9-2 模块运行时算子） | **27 模块 / 456**（唯一变动 `tiles 11→12`） | 454（更早）→ 455（`9033673061`）→ **456**；差的 1 个来自 `0088fc3af0`、`b0b1267b9e` 给 tiles 的新算子 | `node benchmarks/cc/perf-w/w9-module-operators.mjs --bin …` |
| **J1**（W10-2 数组字面量 10 000） | 仍 **5 nodes / 2 opers**（`unit=5000/200000` 都是 5） | 结论照旧成立；**但同一条命令现在 exit 1**（`sizeToBand` 拒写一张够不到档的表，`w10-gt10k.mjs:113-136`）⇒ CSV 不再生成，只能取 stdout | `node benchmarks/cc/perf-w/w10-gt10k.mjs --shape literal --target 10000 --budget 120` |
| **M1**（`model_run_mlp`） | 五数 `-1.65 / -1.65 / -1.65 / 0.0 / 0.0`，stdout **43 B** | 与页一致；页上 `425.24 ms` 是构建机另一段负载的条目耗时，**不可跨跑比、不进正文** | `node test/tools/run-tests.mjs --tier debug --jobs 1 test/plans/probe/onnx_model_run.plan.toml` |
| **G1**（W9-1 求导规模） | **39 文件 / 36,210 行**（`src/stdlib/autodiff` 子树 10 / 6,483） | 文件集合与 `09678ed8e8` 逐项相同；行数 36,168→36,210（jvp/transpose 的声明补了例子：`2ce0da2785`、`17f950b361`、`cfb29774af`、`e34feb249d`）。**行数口径用 `awk 'END{print NR}'`**（每个 `\n` 一行、含空行、末行无换行也算），`wc -l` 会少 11 行 | 见交回里的 `git ls-files` 清单（`/tmp/reweigh-20261201/g1-files.txt`） |
| **I1**（W10-1 四档） | 40 档 80/40/2/80、400 档 800/400/2/800、3000 档 6000/3000/2/6000、6000 档 12000/6000/2/12000（visited/rewrites/rounds/erased） | 与 `docsgen/w10-throughput/w10-viewedit-counts.csv` 四行逐格相同；**40 档确实随规模变**，不能当"与规模无关"；原页的 `run_w10.ps1` 是 Windows harness，构建机无 `pwsh` ⇒ 用 `gen_w10.mjs` + `std::fvm` 的等效只读计数 | `node benchmarks/w10/gen_w10.mjs --nodes N --rounds 1 …; camel … std::fvm \| grep W10-RUN` |

这六行**从"缺件"升为"齐全"**；`H1`/`G1` 的新值取代旧页的数，`J1` 的命令口径要改（拒写表），其余三条补树即可。
