# 论文要引的数字：一张可照抄的表

**这一页只做一件事**：把审计页 `2026-12-01-paper-numbers-audit.cn.md` 那 24 行（加两行晋级/闸门的数）压成论文作者能直接抄的形态——**每个数字一行，五格**：论文里怎么引、数、出处、重跑命令、状态。表里的数**只从署名的页里抄**，本页不重算任何一行。

## 怎么用（四行）

1. **抄第 2 格，连括注一起抄**。括注写的是量它的提交或窗口（如 `8e76dad555`、`11-30 16:03–16:25`）；不写括注就不知道数属于哪棵树、哪段负载。
2. **第 4 格能直接粘，但带时间的行要连"构建机不可比"一起抄进正文**。构建机是共用机，每一趟都打 `[load] WARNING … > 8`；论文正文里不许出现构建机的秒数，只许出现它的"对/不对"。
3. **第 5 格不是 `可重跑·对过` 的行，引用时必须带一句限定**（`可重跑·不可比` 要写"工作站窗口内"；`缺脚本` 要写"数出自某页、今天无法复跑"；`不做` 的行**不要引数字**，W11 的前提已被证伪）。
4. **命令在哪台机器上跑，第 4 格括注里写着**：`node …` 形式的**在构建机上直接跑**；以 `pwsh` 开头的**只能在 Windows 侧**（构建机上没有 `pwsh`，`command -v pwsh` 为空，照抄过去只会得到"命令不存在"）。同一个量具两处都写时，先看在不在 `pwsh` 前面。

| 论文里怎么引 | 数（现值；量的提交或窗口） | 出处 | 重跑命令（照抄一行） | 状态 |
|---|---|---|---|---|
| W1-1：RQ1 12 程序 × 3 后端的 `exec_ms` 中位 | a1 fib：fvm **32,692.3** / jit **994.8** / cpp **605.8** ms；b4 sieve：fvm **968.6** / cpp **1,882.1** ms（3 次取中位；工作站窗口 **11-30 16:03:31–16:25:28**；`status` 列可在构建机核；**cpp 那一列是手编基线，不是 `std::cpp` 产物**——`matrix-check.csv` 里 `std::cpp` 对 a1/b4 是 `refused`，正文必须写明，否则读者会当成 `std::cpp` 跑出来的数） | `2026-12-01-paper-numbers-audit.cn.md:35` | `pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id a1 -Backend fvm -Reps 3 -Cores 2,3`（该脚本的 `$here` 是 `$PSScriptRoot`、`:23` 的 `$Camel` 由它算出，**换树不用改**；真正写死的是 `:15` 的 `$WorkRoot = 'D:\Temp\w1-rq1'`，可用 `-WorkRoot` 覆盖；**构建机不可比**；**工作站侧执行**——宿主上的兄弟 `benchmarks/rq1/matrix/run_cell.sh` 经 `matrix.sh` 调报 `Permission denied`、也不吃 `-Id/-Backend` 具名参数，不要改写成 sh 写法） | 可重跑·不可比（**工作站侧**） |
| W1-2：§5a `prl` 12 格中位与 `prl/fvm` 比值 | a1 **40,631**、c4 **65,636**、c1 **45,319** ms（极差 **44.04–49.71 s**）；`prl/fvm` **1.24 / 2.01**；窗口 **16:49:16–17:02:53**（树 `ae852e3c0b`）、`cores=2` | `2026-12-01-paper-numbers-audit.cn.md:36` | `pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id a1 -Backend prl -Reps 3 -Cores 2,3`；汇总用 `internal/tools/rq1-cell-reps.ps1 -Csv <cells-prl-reps3.csv> -Column wall_ms -Reps 3 -ComparedBackend fvm`（量具已在尖上，`-SelfTest` PASS；**它不跑程序**——CSV 是工作站产物；**工作站侧执行**，驱动无宿主等价物） | 可重跑·不可比（**工作站侧**） |
| W1-3：同批其它列（前端 / 启动 / 编译） | `frontend_ms` **12.7 / 13.3 / 12.5**；`startup_ms` **16.7–17.9**（fvm）；`compile_ms` **1,592**（**1,474–2,058**）；窗口 **16:03:31–16:25:28**（树 `ae852e3c0b`） | `2026-12-01-paper-numbers-audit.cn.md:37` | 同 W1-2 的驱动换 `-Backend`；汇总 `internal/tools/rq1-cell-reps.ps1 -Column frontend_ms`（同法换 `startup_ms`、`compile_ms`；量具已在尖上，`-SelfTest` PASS；**工作站侧执行**） | 可重跑·不可比（**工作站侧**） |
| W2：E8 提交段计时，改前 vs 改后（200 步） | 改前 **3.54–3.65 s**、改后 **3.56–3.80 s**（7.39 s 是负载尖峰；两次 `[load] 32–46`）；树：改前 `81d06b2a59`、改后 `248bcdc728` | `2026-12-01-paper-numbers-audit.cn.md:38` | `camel showcase/c3-char-transformer/grow/stage8_causal_attn.cml --arg count=200`（只证"跑得动"；**提交段的取时点缺**，**构建机不可比**） | 可重跑·不可比 |
| W3：P1、`fvm:bytecode`、调用阶段开销 | **没有数字**（探针读数未整篇收口） | `2026-12-01-paper-numbers-audit.cn.md:39` | 无可跑命令 | 缺脚本 |
| W4：`T_S/T_1/T_P` 与 `T_1/T_S ≤ 1.1`、`T_4 = 41.6 ≥ T_1 = 37.2` | 上述比值与 **41.6 / 37.2**（taken=8；142/150 轮 `load > 5` ⇒ 绝对值不可比）；窗口 **04:40:10–04:41:23**（树 `a160d8b60e`） | `2026-12-01-paper-numbers-audit.cn.md:40`；配方 `2026-12-01-w4-prl-window-recipe.cn.md:51-57` | `(Measure-Command { & "$env:CAMEL_HOME\bin\camel.exe" benchmarks/parallel/cases/fib.cml std::fvm -t 1 }).TotalSeconds`（T_S；`-t` 是合法简写 = `--threads`，`docs/cli.md:50`；T_1 把 `std::fvm` 换成 `std::prl`、`-t 1` 不动，T_P 再换 `-t P`，见配方页 `:49-58`）；**缺工作站窗口** | 可重跑·不可比（**Windows 侧**） |
| W5：RQ2 累加消融 C0 fvm / C1 #jit / C2 #gpu / C3 ORT | **没有数字**（C1 顺序取消、C2/C3 未测） | `2026-12-01-paper-numbers-audit.cn.md:41` | 无可跑命令 | 不做 |
| W6：RQ3 表（Lang 遍 vs C++ 版、阶段错误发现、库规模） | **没有读数列**（读数页不在 `internal/reports/`） | `2026-12-01-paper-numbers-audit.cn.md:42` | 无可跑命令（缺读数页） | 缺脚本 |
| W7：fvm 对 CPython、jit 对 Node、cpp 对 g++ | **没有数字**（无枝、未做） | `2026-12-01-paper-numbers-audit.cn.md:43` | 无可跑命令 | 不做 |
| W8：两路重写逐字段 IDENTICAL | p1 **45/17**、p2 **55/25**、p3 **36/13** **IDENTICAL**；`svm **115**`、`spectral_norm **415/208/601**` 仍在 `rewrite::extract` 内部错 | `2026-12-01-paper-numbers-audit.cn.md:44` | `node benchmarks/cc/perf-w/w8-field-equality.mjs`（构建机可跑；比的是逐字段相等，不是时间） | 可重跑·对过 |
| W9-1：库规模五行与规则条数 | 求导 **39 文件 / 36,168 行**（其中 `autodiff/` 子树 **10 / 6,456**）、量化 **1/72**、ONNX **22/15,822**、饱和优化器 **25/8,370**（C++ 21/6,719 + cml 4/1,651）、vmap **5/1,847**；规则 **203 / 1 / 77 / 37+6 / 27**（**五库规模取当尖 `09678ed8e8`**；规则那一行取树 `3d2cd2625a`） | `2026-12-01-paper-numbers-audit.cn.md:45` | 页 `:33-50` 的计数命令（`git ls-files -- src/stdlib/autodiff`、`Select-String '^\s*(export\s+)?rule\s' 等）；**同一套表达式在审计树 `3d2cd2625a` 上逐位相等**（求导 39/35,785、ONNX 22/15,164、饱和 25/8,274、量化 1/72、vmap 5/1,847）⇒ **定义是对的，当尖那三个行数变大是真漂移，文件数一个未变**；**饱和那一行按审计页 §8④ 的清单表达式可照抄**：`git ls-files -- src/stdlib/std/cxx/opt` 去掉 `defun/`、`devirtualize/`、`specialize/` 三个子目录，＋ `opt.cml`、`rules.cml`、`rewrite.cml`、`laws.cml` 四个具名文件；静态计数，`-Backends` 不适用 | 可重跑·对过 |
| W9-2：27 模块运行时算子 455 | **455**（`math 96`、`tensor 110`、`graph 70`、`json 37`、`rewrite 18`、`onnx 5` …；树 `61669c5f82` 的 CSV，在 `09678ed8e8` 上复现且生成物逐字节相同） | `2026-12-01-paper-numbers-audit.cn.md:46` | `node benchmarks/cc/perf-w/w9-module-operators.mjs --bin <构建树>/out/latest/bin/camel`（**把 `--bin` 写全**：不带它时按平台解析，树上没有二进制就 `exit 2` 拒跑） | 可重跑·对过 |
| W10-1：匹配/改写吞吐四档（40 / 400 / 3000 / 6000 节点档） | 四档的 `visited` / `rewrites` / `rounds` 与 `docsgen/w10-throughput/w10-throughput.csv` **逐列相等**；时间列窗口 **18:35:43–18:45:09**（40 档不得引作"与规模无关"） | `2026-12-01-paper-numbers-audit.cn.md:47` | `node benchmarks/w10/gen_w10.mjs --nodes N --out <scratch>`（`--nodes` / `--rounds` / `--out` / `--name` 就是脚本接受的四个参数，见 `benchmarks/w10/gen_w10.mjs:32-46`；写成别的名字会 rc=1 `gen_w10: unknown argument`）；**时间列构建机不可比** | 可重跑·不可比 |
| W10-2：`gt10k` 三格"取不到" | 数组字面量 10 000 元素 `std::stats` 只报 **5** 节点；链式 **10 004** 节点上 `opt::fold`、`opt::cse` 120 s 内不返回，`std::cxx::inline` 返回但 **Δ0** | `2026-12-01-paper-numbers-audit.cn.md:48` | `node benchmarks/cc/perf-w/w10-gt10k.mjs --shape literal --target 10000 --budget 120`（`chain` 同法）；**这条不是干跑：脚本用 `--bin`（默认 `out/latest/bin/camel.real`）真跑，`sizeToBand` 先反复起 camel 直到节点数进档，再为三个 pass 各起一次；`--budget` 只是每个 pass 的秒数上限，`--budget 1` 也只把那三次缩到 1 s，`sizeToBand` 那段没有超时** | 可重跑·对过 |
| W11：训练后量化 | **无数字**（`graph.inline` 拒绝带捕获闭包、`std::defunctionalize` 同样拒绝 ⇒ 前提不成立） | `2026-12-01-paper-numbers-audit.cn.md:49` | 无 | 不做 |
| §3-1：`std::opt` 预算悬崖 B=1024→2048 | 修前节点 **495→4204**、墙钟 **0.32→51.3 s**；尖上有界值 **467 / 1477 / 4043**（界 `B+200` = 1224/2248/4296，stdout 都以 `8660` 结尾） | `2026-12-01-paper-numbers-audit.cn.md:57`；树与计时记录 `2026-12-01-paper-numbers-recount.cn.md` §3 | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/opt/budget_bound.plan.toml`（**在构建机上直接跑**，3 条；要钉后端时那一步才需要 `pwsh -File internal/tools/camel-remote.ps1 -Path <树> -Plan … -Backends fvm`，**Windows 侧**）；**构建机不可比**（条目耗时 0.21 / 0.37 / 1.89 s 只是构建机读数） | 可重跑·不可比 |
| §3-2：`model_run_mlp` 五数与条目耗时 | **425.24 ms**、三跑 **154/148/3**、五数 stdout **43 B**（该次 `[load] 52.7→65.04`） | `2026-12-01-paper-numbers-audit.cn.md:58` | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/modules/onnx.plan.toml`（**在构建机上直接跑**，123 条）；取那次 stdout 的那一步要 Windows 侧 `pwsh -File internal/tools/camel-remote.ps1 -FetchFile pass/modules.onnx/model_run_mlp/stdout.txt -FromThisRun` | 可重跑·对过 |
| §3-3：fannkuch `n=2/3/4` 首跑与重跑都超时 | 三个 n **都超时**（n=3/4 探针上限 **240 s**）——**修前读数，今天重跑给的是"已终止"，不是超时** | `2026-12-01-paper-numbers-audit.cn.md:59` | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/regress/nested_loop_stale_read.plan.toml`（计划**在尖上**，7 条：`nested_loop_counter_in_index` 加 `fannkuch n=2..7`；**在构建机上直接跑**，当尖 `ec6893f897` 上 **7/7 通过**；**这条命令只作对照，不产出论文里的数**） | 修前读数·**今天不可复现**（重跑给"已终止"，不是超时） |
| §3-4：SSA residue：词边界 64、无边界 1295、residue=0 | **64 / 1295**（`8e76dad555`）→ **59 / 1282**（`f75a33d86`）；`residue = 0` 两棵树都是 0（**数随树漂**） | `2026-12-01-paper-numbers-audit.cn.md:60`；两树读数 `2026-12-01-paper-numbers-recount.cn.md` §1 | 三条读数一次给出：`pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev <rev>`（**Windows 侧**；词边界与 residue 没有宿主等价物）；**只有"无边界"那一条有宿主等价物**：`git grep -ci 'ssa' -- src`（构建机上直接跑；`-c` 给的是每个文件的行数，合计即"无边界"行数——当尖读出 **253 个文件 / 1,282 行**） | 可重跑·对过 |
| §4-1：启动开销（下限与分布） | `camel`+`std::nop` 约 **54 ms**（下限）/ **100–137 ms**；`camel.real` **35–38 / 70–100 ms**；采样 **300** 次、**109** 次落在用户代码（load 14–22、18 核） | `2026-12-01-paper-numbers-audit.cn.md:68` | gdb 在 `main` 触发标志文件、0–45 ms 后 SIGINT、45 层回溯 ×300（**驱动不在仓库**）；**工作站 / Linux 容器侧**（构建机没有 gdb 取样这套，`[load]` 本身就是读数的一部分） | 缺脚本 |
| §4-2：`std::profile` 两张百分表 | 算子表与阶段表两个百分表（读数属尖 **`09d981484a`**；**不跨尖比**） | `2026-12-01-paper-numbers-audit.cn.md:69` | `camel test/cases/feat/mm/gc/gc_soak.cml 'std::profile top=0 hints=false' --arg rows=20000 --arg reps=2000000 std::fvm`（`gc_soak` 的 `main(rows, reps)` 要两个 `--arg`，值取 `test/plans/perf/gc.plan.toml:121` 那一档：2 万行 × 200 万步，约 40–100 s；别的用例没有 `--arg`，照 `camel <case> 'std::profile top=0 hints=false' std::fvm` 即可） | 可重跑·对过 |
| §4-3：慢层清查 23 个 checker / 398 s | **23** 个 checker、**398 s**、`checks: 23 run, 4 failed`；`[load]` **40.68→70.6** | `2026-12-01-paper-numbers-audit.cn.md:70` | **在 Windows 侧跑** `pwsh -File internal/tools/camel-remote.ps1 -Check all`（全量 checker 清单只在这个脚本里）；只要 static 层时 `node scripts/release-gate.mjs --only static` 在构建机上也能跑；**忙机读数**（脚本自己打 `[load] WARNING`） | 可重跑·不可比（**Windows 侧**） |
| §4-4：测试时间拆解（槽位合计 vs 墙钟） | `no-child` **5521.5 s**（8 槽合计）÷ 8 = **690 s** ≈ 墙钟 **758.8 s** 的 **91%**；`pre-spawn` **5521.1 s**（**99.99%**） | `2026-12-01-paper-numbers-audit.cn.md:71` | **只能在 Windows 侧执行**（没有宿主等价物）：`$env:CAMEL_HOME="<构建树>\out\latest"; pwsh -NoProfile -File internal/tools/test-time-breakdown.ps1 -Summary <run>\summary.json`（量具已在尖上，`-SelfTest` PASS；它读一次 run 的 `summary.json`，给出 slot / child / no-child / pre-spawn 的合计与占比；那次读数的 `worker.log` 不在仓库，构建机上读到的只是形状，秒数不可比） | 可重跑·不可比（**Windows 侧**） |
| §4-5：计划面读数（`total/pass/fail` 三元组） | `feat/linear` 基 `887ea7f867` **309/0**、枝尖 `aee4931cdb` **298/11**；`feat/linear` **884/843/37**、`feat/consistency` **1205/1193/12** | `2026-12-01-paper-numbers-audit.cn.md:72` | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/linear`（**在构建机上直接跑**，321 条；换 `test/plans/feat/consistency` 415 条） | 可重跑·对过 |
| 晋级 104 与闸门：整棵 `test/plans` 快层通过率（同一条命令的两次读数） | 晋级 **5053 / 5029 / 1**（另 **21** skip、**2** known，tip **`1eac75ba21`**）；闸门 **5049 / 5025 / 1**（21 skip、2 known，唯一红是基线） | 晋级：`internal/reports/2026-12-01-promotion-104.record.json:11-15`、红名 `2026-12-01-promotion-104-reds.tsv`；闸门：`internal/work/commit-check/history.md:222` | `node scripts/test.js test/plans --tier fast --jobs 8 --backends all`（构建机可跑，与晋级位同一层；两次读数是**另一天 / 另一负载**下的同一命令，不是两个命令） | 可重跑·对过 |

## 本页做过的对账（只对页面之间，不重算测量）

- **晋级 104**：`record.json:13` 的 `fail: 1` 与 `2026-12-01-promotion-104-reds.tsv` 的 **1 行**（`transforms / transpose_loop_escape.two_values_of_two_kinds.nvm`）一致。
- **§3-4 两个读数**：审计页写 **64 / 1295**，recount 页在同一命令下另给 **59 / 1282**（`f75a33d86`）。两个都在本页抄着；差 **5 / 13** 行是**树在动**，不是谁算错——引用时必须带树名。
- **`5073` 无出处**：`git grep -n '5073'` 在尖上无命中，本页不写这个数；有出处的整树读数是 `5053/5029/1`（晋级 104）与 `5049/5025/1`（闸门）。
- 其余 24 行**没有重算**：能在构建机上重算的只有构建机产物（`summary.json`、csv），而这批数的产物（`cells-*.csv`、`worker.log`、`matrix-bench.csv`）都不在仓库；本页不把"抄"写成"对过"。
- **两个分母**：本页 **25 行**（`可重跑·对过 9 / 可重跑·不可比 9 / 缺脚本 3 / 不做 4 / 缺定义 0`）；审计页 **24 行**（当尖 `齐 11 / 缺定义 0 / 缺脚本或不可重跑 13`）。两个数不是一回事：审计页把"缺脚本"与"不可比"合成一格，且不抄晋级/闸门两行。引用时写明出自哪一页。


## 这 3 条缺的是读数，不是脚本

本页还剩 3 行读 `缺脚本`：量具在尖上或根本不是量具的事，缺的是**一次读数**（有的还要先定口径）。每条三行：缺什么 / 生成它的命令 / 谁在哪台机器。**本节不写量具。**

**W3（P1、`fvm:bytecode`、调用阶段开销）**

- **缺什么**：三个数的读数与口径都缺。`internal/plans/2026-11-30-cc-data-gaps.cn.md:26` 的原话是"探针已在尖上，但口径没收……要先写定口径再量"：P1 量什么、`fvm:bytecode` 量规模还是量构造时间、调用阶段算哪一段，都还没有定稿页。**先要口径，后要数。**
- **生成它的命令**：P1 用 `phases` 段派生 `mean after the first = (total − first)/(spans − 1)`（现成例子：`test/cases/feat/mm/gc/graph_space_grad.cml`，4000 个版本，见 `2026-11-30-e8-and-p1-remeasurement-skeleton.cn.md` §二）；`--time-phases` 的 JSON 阶段表给各段 ns（`docs/cli.md:387`）。**`fvm:bytecode` 今天没有打印它的计数器**——要么加一个探针（新量具类），要么这一格删掉。
- **谁在哪台机器**：**负责人工作站净场窗口**（每列带 `[load]`）；构建机 `[load] 30–50` 只能证"跑得动"。**口径要决策者先批**，否则量出来的数不能进论文。

**W6（RQ3 表）**

- **缺什么**：**读数页在仓库里**——`internal/reports/cc-eval-w6/2026-11-30/SUMMARY.cn.md`（4433 个程序、逐桶计数），另一份在 `internal/reports/cc-eval-prelim/2026-11-28/`。缺的是**跑出它的驱动脚本**与**定版读数**：那页自称"初步版，不是定版读数"。
- **生成它的命令**：语料 = `test/cases` + `benchmarks` + `examples` + `exemplars` 里全部 `.cml`；每个程序跑两条流水线（Lang 侧 `opt::fold opt::cse opt::dce opt::inline`，C++ 侧 `std::cxx::fold std::cxx::cse std::cxx::dce std::cxx::inline`）到 `std::nvm` 的终稿；节点数取 `std::stats` 的 `GRAPH_STATS.nodes`，代码行数取 `std::cpp` 输出的行数；单程序 20 s 超时。`git grep '4433'` 在 `*.mjs` / `*.js` / `*.ps1` 里无命中 ⇒ **驱动不在仓库**：要么补（新量具类），要么这一格由作者提供或删。
- **谁在哪台机器**：**构建机就能跑**——这一行不量时间，只量节点数 / 逐字节是否相同 / exit code，`[load]` 高低不影响结论。

**§4-1（启动开销的下限与分布）**

- **缺什么**：gdb 取样驱动。方法在 `2026-11-30-startup-profile.cn.md:9` 写着（`main` 断点触发标志文件 → 外部脚本在 0–45 ms 内随机延迟后发 SIGINT → 取 45 层回溯、300 次，109 次落在用户代码），**脚本不在仓库**；下限那几行是另一件：成对测量（`Measure-Command { & "$env:CAMEL_HOME\bin\camel.exe" <case> std::nop }`，`$camel`/`$case` 不是现成变量，别照抄旧片段）＋ `--time-phases`。
- **生成它的命令**：写一个 `internal/tools/startup-sampler.*` 按上述方法取回溯并聚合，跑 `camel`+`std::nop` 与 `camel.real` 两组；下限用 `Measure-Command` 的成对读数。
- **谁在哪台机器**：**Linux 容器 / 工作站**（容器里没有 perf / callgrind / strace，gdb 只当取样器）。**这是新量具类，按纪律要决策者批**；批之前这一格只能写"缺"。

## 页尾

- 本页**只读**：没有改审计页、没有改任何署名的页、没有跑计时、没有推远端；**表里的数一个也没有重算**。
- 状态一栏的含义：`可重跑·对过` = 照第 4 格跑得到同一结论（构建机可核）；`可重跑·不可比` = 能跑，但秒数只在工作站窗口里算数；`缺脚本` = 量具或产物不在尖上（括注里写了缺哪件）；`缺定义` = 数字的定义缺一句（本页现无此行——W9-1 已按审计页 §8④ 的定义与清单重算成 25/8,274，旧值留痕）；`不做` = 不要引数字（W11 前提已证伪、W5/W7 没做、§3-3 是修前读数）。括注里的 `（**工作站侧**）` / `（**Windows 侧**）` 是**在哪台机器上跑**的标签，不是新的状态值；它是照第 4 格抄之前必须先看的一格。
- 三件量具的落点：`internal/tools/rq1-cell-reps.ps1`、`internal/tools/test-time-breakdown.ps1`、`internal/tools/ssa-residue-recount.ps1`——**三件都在尖上**，各有 `-SelfTest`（PASS）。它们只把"读数怎么算"变成可照抄的命令：W1-2、W1-3 的 CSV 与 §4-4 的 `worker.log` 都是工作站产物，构建机上照抄只能得到形状（所以这两行读 `可重跑·不可比`）；§3-4 的两条 `git grep` 与 residue 在裸树上就能重算（`可重跑·对过`，本页在 `8e76dad555` 上重跑得 64 / 1295 / 0）。
## 预演记录：这 21 条命令真跑过没有（2026-12-01）

**这一节只记一件事**：表里"能跑"的那些命令，**今天在构建机上真的执行过一遍了吗**。每条记四格：清单行 | 命令 | 树 sha | 结果。
**判据只有两个**：跑通（退出码 0）与它说会跑多少条；**时间一律不读**——构建机是共用机。

### 一、真跑通的（构建机，`[provenance] tip` 为下表的树 sha）

| 清单行 | 命令 | 树 sha | 退出码 | 条数 / 它产出的数 |
|---|---|---|---|---|
| 行 10（W8） | `node benchmarks/cc/perf-w/w8-field-equality.mjs` | `cd2b271c60` | **0** | 7 行；**七行全是 `not identical … saturating road produced no GRAPH_STATS`**（页上写 `IDENTICAL`——两回事，见"待决策者定"） |
| 行 11（W9-1） | `git ls-files -- src/stdlib/autodiff` | `cd2b271c60` | **0** | **10 个文件、6,456 行**（页上写 39 文件 / 35,785 行） |
| 行 11（W9-1 饱和行） | `git ls-files -- src/stdlib/std/cxx/opt` 去掉 `defun/`、`devirtualize/`、`specialize/` | `cd2b271c60` | **0** | **21** 个 C++ 文件（与页一致） |
| 行 12（W9-2） | `node benchmarks/cc/perf-w/w9-module-operators.mjs` | `cd2b271c60` | **0** | 32 行；`io … spawn-failed`（该行模块在构建机上起不来） |
| 行 19（§3-4） | `git grep -ci ssa -- src \| wc -l` | `cd2b271c60` | **0** | **253**（三读数里只有"无边界"这条有裸命令） |

### 二、干跑（只列不跑）得到的条数

| 清单行 | 命令（干跑形态） | 树 sha | 退出码 | 条数 |
|---|---|---|---|---|
| 行 16（§3-1） | `node test/tools/run-tests.mjs --list-cases test/plans/feat/opt/budget_bound.plan.toml --tier fast` | `cd2b271c60` | **0** | **3** |
| 行 17（§3-2） | `node test/tools/run-tests.mjs --list-cases test/plans/feat/modules/onnx.plan.toml --tier fast` | `cd2b271c60` | **0** | **123** |
| 行 18（§3-3） | `node test/tools/run-tests.mjs --list-cases test/plans/regress/nested_loop_stale_read.plan.toml --tier all` | `cd2b271c60` | **0** | **7** |
| 行 24（§4-5） | `node test/tools/run-tests.mjs --list-cases test/plans/feat/linear --tier fast` | `cd2b271c60` | **0** | **321**（`feat/consistency` **415**） |
| 行 25/26（晋级 104、闸门） | **干跑形态是** `node test/tools/run-tests.mjs --list-cases test/plans --tier fast --backends all`；`node scripts/test.js …` **不支持** `--list-cases` | — | — | 整层条数由上面那条给出；`test.js` 只负责真跑 |

### 三、命令本身有问题、冻结夜前必须先定的

| 清单行 | 问题（原文） | 建议 |
|---|---|---|
| 行 1/2/3 | `benchmarks/rq1/matrix/run_cell.sh` **存在但不可执行**（经 `matrix.sh` 调 → `Permission denied`）；用 `bash` 调 → `run_cell.sh: line 15: $2: unbound variable`（它读位置参数，不认 `-Id/-Backend` 具名参数） | **冻结夜前必须定它的位置参数形式**（或 `chmod +x` 并补 `--help`）；`run_cell.ps1` 与它是否同参数名，需作者核 |
| 行 13（W10-1） | `node benchmarks/w10/gen_w10.mjs` 的解析器（`gen_w10.mjs:32-45`）**收四个参数：`--nodes`、`--rounds`、`--out`、`--name`**；`unknown argument` 只在**别的名字**上抛（例如 `--help`——预演时误传 `--help` 才触发 `unknown argument --help`） | **原命令 `--nodes N --out <scratch>` 本身合法，保留**；格子里补记四个合法参名 |
| 行 14（W10-2） | 参数被接受后会**真去跑 camel**（`w10-gt10k.mjs:93 camel failed with no GRAPH_STATS`），不是"只列不跑"的形态 | 干跑用 `--budget 1` 之类的最小值；真跑留窗口 |
| 行 21（§4-2） | 页上写"`gc_soak` 先给两个 `--arg`"，但**那两个参数没写出来** | 作者补齐 |

### 四、只在 Windows / 工作站侧执行（构建机上**没有 `pwsh`**：`command -v pwsh` → none）

| 清单行 | 命令 | 谁在哪台机器怎么跑 |
|---|---|---|
| 行 1/2/3 | `pwsh -File benchmarks/rq1/matrix/run_cell.ps1 …` | Windows 工作站：`$env:CAMEL_HOME="<树>\out\latest"`，`PATH` 加 `bin`，按页上命令跑；`-Cores 2,3` 需该机有对应核 |
| 行 6（W4） | `Measure-Command { & $camel $case std::fvm -t 1 }` | **工作站净场窗口**；`$camel`、`$case` 要先定义（原文是片段，不是命令） |
| 行 19（§3-4） | `pwsh -NoProfile -File internal/tools/ssa-residue-recount.ps1 -Rev <rev>` | Windows 侧；三读数（词边界 / 无边界 / residue）一次给出 |
| 行 22（§4-3） | `pwsh -File internal/tools/camel-remote.ps1 -Check all` | Windows 侧；构建机上只有 `node scripts/release-gate.mjs --only static` 可作部分等价 |
| 行 23（§4-4） | `pwsh -File internal/tools/test-time-breakdown.ps1 -Summary <run>/summary.json` | Windows 侧；**无宿主等价物** |
| 行 21（§4-2） | `camel <case> 'std::profile top=0 hints=false' std::fvm` | 工作站；`gc_soak` 的两个 `--arg` 见第四节 |

### 五、待决策者定（数要带树，改数不在这节）

- **行 10（W8）**：页写 `IDENTICAL`；今天在树 `cd2b271c60` 上七行全是 `not identical … no GRAPH_STATS`。两边都记着，**不改数**。
- **行 11（W9-1）**：页写求导 39 文件 / 35,785 行；今天在树 `cd2b271c60` 上 `src/stdlib/autodiff` 是 **10 文件 / 6,456 行**。饱和那行 21 文件对得上。**不改数**。
- **行 25/26**：两行是**同一条命令**（`node scripts/test.js test/plans --tier fast --jobs 8 --backends all`），页上当成两个读数；建议并一行并注明"另一次读数=另一天/另一负载"。

### 六、还差什么才能冻结夜照抄执行

1. 宿主上先有一棵**当尖已构建**的树（`[provenance] tip` = 当尖 sha，`binary built` 晚于起跑）；表里那些条数是从**干跑**来的，真跑要用这棵树。
2. 行 1/2/3 的 `run_cell.sh` 位置参数先定死。
3. 五条 `pwsh` 命令排 Windows 侧并写 `CAMEL_HOME`。
4. 行 13 保留原命令、补四个参名；行 25/26 干跑形态改成 `run-tests.mjs --list-cases`。
5. 行 10、行 11 的数由决策者按"数 + 树"一起定，定了再抄进论文。

## 2026-12-01 口径更正：整层命令必须带 `-Backends all`（本页命令已改）

`test/tools/run-tests.mjs:1242` 的默认是 `backends: ['fvm']`，`internal/tools/camel-remote.ps1:2532` 不给 `-Backends` 就**一个字都不传**（`:2540` 也只在给了才打印），两者都是 **2026-11-29 `95054b67a7`** 一起落地的。⇒ **本页那些"整棵 `test/plans`"的命令原来漏了它，今天照抄只会跑 `fvm` 一套**：`[SUMMARY]` 会出现 `back end not selected: 3447`，`total` 停在 8520 而不是 16276 量级，与 `internal/reports/red-baseline.tsv` 的基线**不可直接比**。

已做的更正：`camel-remote` 形态加 `-Backends all`，本地 `scripts/test.js` / `run-tests.mjs` 形态加 `--backends all`（两者都接受 `--backends <list>|all`，`--help` 原文可查）。

**本页记录的历史读数是在没有该参数的口径下读的**（`5053 / 5049 / 5048`、`8520/5048/1` 那一族）：它们仍然是真实读数，但**是 fvm-only 层**；要得到与基线可比的总数，用更正后的命令重跑，并核对 `total` 与 `back end not selected` 两个数。

## 附：照抄会失败的六条（2026-12-01 冻结前彩排，`task-656`）

彩排方式：把本页 25 行命令逐行抽出，在当尖上逐条判"照抄能不能跑"。**下面六条已在本页正文里改掉**，此处留档说明改了什么、为什么。

1. **第 1 行的 `$here` 括注是错的**（已改）：`benchmarks/rq1/matrix/run_cell.ps1:21` 是 `$here = $PSScriptRoot`、`:23` 的 `$Camel` 由它算出 ⇒ **换树不用改那一行**；真正写死的是 `:15` 的 `$WorkRoot = 'D:\Temp\w1-rq1'`（可用 `-WorkRoot` 覆盖）。照旧括注会让人去改一个不需要改的行，或反过来忘了改输出目录。
2. **第 6 行不能用 `\` 续行**（已改成一行）：PowerShell 的续行是反引号，`Measure-Command { … } \` 后面接一行在 pwsh 里是**语法错**；现在写成 `(Measure-Command { … }).TotalSeconds`，复制即用。
3. **第 18 行状态与命令矛盾**（已改）：原写"不做"却给了可跑命令，与本页第 2 条"不做的条目论文里不出现任何数"冲突。现在状态写成**"修前读数·今天不可复现"**，并注明那条命令**只作对照、不产出论文里的数**。
4. **第 19/22/23 行只能在 Windows 侧跑**：构建机**没有 `pwsh`**（本页 §一 自己写了）⇒ 照抄到构建机会 `command not found`。第 22 行还带 `-Check all`（~400 s + 宿主槽），**必须提前占窗口**，不能临时插。
5. **第 12 行要把 `--bin` 写全**（已改）：不带 `--bin` 时按平台解析，树上没有二进制就 `exit 2` 拒跑——照抄的人会以为"脚本坏了"。
6. **`run-tests.mjs --tier fast` 与 `camel-remote -Plan` 的整层口径相反**：前者**不需要** `-Backends all`（第 16/17/24/25 行就是它）；后者要 `-Plan test/plans -Tier all -Backends all` 三件齐，缺 `-Backends all` 会得到 `14713 / back end not selected: 3437` 那种假读数（正确形如 `16276 / 0`）。**这一条请在冻结夜照着敲之前先读一遍。**

**彩排还剩下什么**：25 行里 24 行要真窗口——7 行只能 Windows 侧、4 行要工作站计时窗口（第 1/2/3/6 行）、2 行要长宿主槽（第 22 行 ~400 s、第 25 行整层）。**一晚上补不完**；正确形状是**先跑不依赖计时窗口的那批**（第 10/11/12/14/16/17/24 行与第 4/21 行、第 19 行的宿主等价 `git grep -ci 'ssa' -- src`），再单排一次工作站窗口跑第 1/2/3/6 行，最后第 25/22 行各一次。

## 批 A 实测结果（2026-12-01，起跑点 `93d1cd4103`，`task-657`）

**口径**：`[provenance] tip 93d1cd4103 | binary built 2026-12-01T11:29:15+08:00 | sha256 543e5891b870`；`run-tests.mjs --tier fast` **未加** `-Backends all`；时间数一律不作判定（E8 只判 exit code）；`stress` 层未碰。

| 判定 | 条目 | 实测 |
|---|---|---|
| **相符（可写）** | A1 W8 场相等 | p1 **45/17**、p2 **55/25**、p3 **36/13**，三对都 `IDENTICAL`；svm **115**、spectral_norm **415/208/601** 仍 `rewrite::extract` 内部错（判词已细化为 "sync chain forks"） |
| **相符（可写）** | A3 W9-2 算子总数 | `27 module(s) with a declaration file; run-time operators summed: 455`（graph 70、rewrite 18、onnx 5 逐项对） |
| **相符（可写）** | A4 W10-2 | literal：`unit=5000 nodes=5`/`unit=200000 nodes=5` 后按设计抛 `still reads 5 nodes, short of 10000`；chain：**10004 节点**、`opt::fold`/`opt::cse` **120 s 内没跑完**、`std::cxx::inline 10004 -> 10004 … 0` |
| **相符（可写）** | A5 `budget_bound` | `[SUMMARY] total: 3, pass: 3, fail: 0`；case 输出取到有界 **467** 与界 **1224**（1477/4043/8660 在 case stdout 内，未逐格取；时间不作数） |
| **相符（可写）** | A6 `onnx.plan.toml` | `[SUMMARY] total: 123, pass: 123, fail: 0` |
| **相符（可写）** | A8 / A9 | E8 `exit 0`；`gc_soak 'std::profile'` 两张百分表都在（`pass std::fvm 127.77 s` 不作数） |
| **相符（可写）** | A2 的部分 | **文件数全对**（39/1/22/25/5）；**饱和 25/8,370 = 21/6,719 + 4/1,651 逐位**；vmap 5/1,847；量化 1/72；子树 10/6,456 |
| **不符（须改数）** | A2 求导行数 | **36,175**（页写 36,168，+7 漂移） |
| **不符（须改数）** | A2 ONNX 行数 | **15,837**（页写 15,822，+15 漂移） |
| **不符（须改数）** | A7 `feat/linear` | `[SUMMARY] total: 607, pass: 299, fail: 0, skip: 308`（另有 `back end not selected: 306`、`ran as written … 9`）；**页的 321 既不是 607 也不是 299 ⇒ 这一格按本尖改写** |
| **不可复现（不写）** | A2 规则条数 `77` 与 `37+6` | 本尖按页内表达式数不出可复现的数（ONNX 用 `^\s*(export\s+)?rule\s` 得 0）⇒ **删这一格或补确切路径与表达式** |
| **不同树（按本尖记）** | A10 `git grep -ci 'ssa' -- src` | 本尖 **1286**（253 个文件计数之和）；页上 1295（`8e76dad555`）→1282（`f75a33d86`）是**两棵旧树**的数，**不可直接比** |

**仍需窗口/更强机器（不得写）**：批 B 全部（秒数）、§3-4 词边界 64 与 `residue=0`（脚本只能 Windows 侧）、W2/§4-1 秒数、W3/W6（无脚本）。


---

## 23:40 追加：在当尖 `30f09a1c03` 上重数（本文上表的三个数要改）

**为什么追加**：上表的数取在旧尖，而今晚尖动过三次（`e1886afacb` 撤 `#6` 得 `ca1cfa8c8a` → 记录 `65497fe266` → 晋级 112 记录 `30f09a1c03`）。以下每个数都带命令与原文。

| 指标 | 本文上表 | 当尖 `30f09a1c03` | 判词 |
|---|---|---|---|
| `#op` 声明 | 162 | **162** | 没漂 |
| `export func` 声明 | 333 | **334** | **漂 +1**：唯一差在 `graph`（`+export func bit_pattern(n: Node) => int?`，来自 `d73e885997`）。**正文若写 333，必须同时标树 `61669c5f82`（11-30）。** |
| 27 模块运行时算子 | 456 | **457** | **上表少记 1**：`tiles 11→12`（上表已记）+ **`graph 70→71`（上表未记）**；仓内 CSV 的 455 是 `61669c5f82` 那份，构造上不可能含 12-01 的两个 +1 |
| `OperatorGroup::create` | （不得引用） | **153**（23 文件） | 数成立，但它是**算子组**，不是算子数：一组持一串按声明顺序解析的重载；声明面 162+334、运行时面 457 都与它不同 ⇒ **只可写"导出的算子组 153 个"** |

**运行时算子的重数命令与原文**（构建机，当尖构建；这是计数不是计时）：
```
node benchmarks/cc/perf-w/w9-module-operators.mjs --bin <当尖构建的 camel.exe>
tip 30f09a1c03 | binary Camel v0.2.50 (Build ead0e3079197_archive/bare_integration_20261128_5615_g30f09a1c03)
sha256(16) of out/latest/bin/camel = 682338bb9ebcae21
table: 27 module(s) with a declaration file; run-time operators summed: 457
tiles 12 (run-time 12 / rows 350 / #op 0 / export func 5)
逐模块：tiles 11→12、graph 70→71 / rows 408→409、rewrite rows 426→427（run-time 仍 18），其余模块 run-time 一列没动
```
**声明面的重数**（`w9-module-operators.mjs:66-74` 的两条正则，逐 `src/stdlib/<m>.cml`，28 模块）：`#op` 合计 **162**（27 模块逐个相同）；`export func` 合计 **334**（唯一差在 `graph`）。
**出处两枚仍在**：`git cat-file -t 7b059ae1c0` → `commit`（`bench: the interval of mc_pi and monte_carlo, timed inside the program`）、`git cat-file -t 53c94b0a49` → `commit`（`Merge lane/ast-parent-fix into integration`）；今天三次换尖没丢。
**一处更正**：`2026-12-02-paper-number-provenance.cn.md:311` 把 +1 归给"`tiles` 声明面新增算子"——**不成立**（`tiles.cml` 在 CSV 底与当尖都是 `export func` 5 / `#op` 0，`b0b1267b9e` 只加了一行 `/// @example` 注释）；+1 来自**运行时表行**（`0088fc3af0` 改 `census.cpp` `+10/−3`），而 `graph` 那 +1 与它无关、是 `d73e885997` 的 `bit_pattern`。
