# 冻结夜（2026-12-03）执行计划

冻结：12-03 20:00（代码）。论文交稿：12-04 20:00。
本页是**冻结夜照抄执行的那一份**：两处场地、两条线、每条的来源与判据。

## 一、两处场地，不要混

| 场地 | 能做什么 | 不能做什么 |
| --- | --- | --- |
| 工作站（负责人的机器） | **计时**：绑核、进程高优先级、高性能电源、窗口内不跑别的 | 不跑构建机的活 |
| 构建机 `88zjwei`（Linux） | **判对错与条数**；W6 全量；论文数清单里"在构建机跑"的那些 | **不量时间**；**没有 `pwsh`、没有 `dotnet`** ⇒ 8 条 `pwsh -File …` 的命令在这里不能跑 |

⇒ 之前的"W6 全量 + W1-3 重测同一个窗口"只能按**同一夜、两台机器**理解。
W6 在构建机、W1-3 在工作站，可并行，不互相污染。

## 二、工作站计时窗口（约 45 min 排程，实际约 30 min）

设置（每项都要进读数）：核 **2**（掩码 `0x4`，与 12-01 那一行同一颗）、`PriorityClass=High`、
`powercfg /getactivescheme` 先记 GUID → `/setactive 8c5e7fda-…` → 跑完**按 GUID 还原**、
前后各记一次负载（`unit=busy*logical(1.5s)`）。

| 序 | 段 | 命令 | 时长 | 产物 |
| --- | --- | --- | --- | --- |
| 1 | W1-3 重测 | `pwsh -NoProfile -File benchmarks\rq1\matrix\run_cell.ps1 -Id <a1…> -Backend <fvm\|jit\|cpp> -Size bench -Reps 3 -Opt 0 -Cores 2 > <out>\cells-<后端>-reps3.csv`（**三遍**：`-Backend` 是单值；`-Id` 取 `programs.tsv` 首列的 `a1/a2/…` 形状，写数字会 `unknown id`；CSV 是 **stdout 重定向**出来的，没有 `-Out` 参数） | 排 25 min（旧表合计 ≈17 min） | `cells-{fvm,jit,cpp}-reps3.csv`（**新目录，先备份旧 CSV**） |
| 1b | W1 `-Opt 1` 另跑 | 同上换 `-Opt 1` | 与 1 同量级 | `cells-*-opt1.csv`（**与 1 永不合并成一张表**） |
| 2 | H2 行 ×3 遍 | `node scripts/test.js test\plans\perf\rq2_c1.plan.toml --tier slow --jobs 1` + `python benchmarks\rq2\c1_jit_invoke.py --camel … --out … --rounds 4` | ≈2.5 min（一遍 47 s） | 三份 `h2_row.csv`（C2/C3 每遍各一次 ⇒ 中位要三遍） |
| 3 | H2 剖面 13 条 | `pwsh -NoProfile -File internal\tools\rq2-h2-parts.ps1 -Commands -Logs <行>\logs` 逐条跑，再 `-Table -RunnerCsv <a.csv>,<b.csv>,<c.csv> -Profiles <dir>`（**`@(…)` 只能在 pwsh 会话里用**；`pwsh -File` 传进来是一个字面串，`[string[]]` 只得到一项） | ≈30 s | §6.4 五段柱（缺剖面写 `not_measured`、exit 2，绝不写 0） |
| 4 | 收尾 | 还原电源、再记负载、写 `window-<stamp>.json` | — | — |

**为什么 H2 跑三遍**：C2/C3 每遍各只量一次，§6.4 每根柱按段取中位 ⇒ 三遍才够。
**§6.4 要的是按段的时间堆叠**（不是每段的字节/指令数）；**C0–C3 是配置不是核数**。

H2 现状（12-01 02:21 那遍，37 个读数）：C0 16 / C1 16 / C2 4 / C3 1。
缺的是**分段**四处：交接开销 4 配置全空、C3 只有 eval 一个总数（247.473 ms）、
张量算子混在 train 段里、C2 只 1 次无中位。窗口内就是为了补这四处。

## 三、构建机线（判对错与条数，不读时间）

1. **W6 全量**：驱动先合进尖（`lane/paper-numbers-scripts-b1-tool`）；**先 20 个程序自测**，
   自测通过才全量（4603 程序；估计 40–90 min，**估计不是读数**）。
2. **论文数清单**：`internal/reports/2026-12-01-paper-numbers-copyable.cn.md` 里标"在构建机跑"的命令，
   逐条跑，记 **命令原文 | 树 sha | 退出码 | 条数**；Windows/工作站侧的 5 条不在这里跑。
3. **整层读数**：`-Plan test/plans -Tier all -Backends all`（发布格式），与
   `internal/reports/red-baseline.tsv`（**实际 34 行**，每行有 owner；"43 行"是**最新一份全量红表** `2026-12-01-daily-all-126f9065f2-reds.tsv` 的行数，两个数不是一回事）逐名比；**新增的才是新红**。

### 三之一、工作站那一半的两条窗口（脚本已在尖上，窗口里先自检）

| 窗口 | 脚本（冻结提交里的） | 窗口里第一步 | 判据 |
|---|---|---|---|
| **H2**（`DESIGN §6.4` 的分段墙钟） | `internal/tools/rq2-h2-parts.ps1` | `-SelfTest`，把 `SELFTEST_RC` 记进读数 | **只出一张表**（`config,part,ms,share` + `total`）；维度是 **C0–C3 四个配置 × read/scalar/train/eval 四段**，**脚本没有 `-Opt`、H2 也不含这一维**（`D-1201-073 ③` 纠正：`-Opt 0`/`-Opt 1` 分表属 **W1**，那条在 §二 第 1/1b 行由 `benchmarks/rq1/matrix/run_cell.ps1` 跑） |
| **prl**（`T_S`/`T_1`/`T_P` 三条计时判据） | `internal/tools/prl-window.ps1` | `-SelfTest`，把 `SELFTEST_RC` 记进读数 | 90 次 = 3 程序 × 6 档 × 5 次；表里对账 `sum_s` = 列出的 run 之和、`runs` = 真读到的次数 |

**两条共同的硬规矩**（今天踩过）：**缺输入 `exit 2` 且不写文件**——没有二进制、没有日志、页上找不到命令来源，都不许"写一张空表还退 0"（`benchmarks/cc/perf-w` 那三个脚本就是这样无声骗人的，已修）。prl 那条的命令来源只有一处：`internal/reports/2026-12-01-w4-prl-window-recipe.cn.md` 的 `:51/:54/:57` 三种形 + 设计页 `:80` 的 P 阶梯 + `§四 :96-:98` 三个程序；**页上没有就停，不手写命令补上**。

**当天第三次踩同一个坑，所以写成通用判据**：`prl-window.ps1` 的 `-Table` 原来**按文件名正则先过滤**，"名字不合规的日志"根本进不到解析环节 ⇒ 表上 18 行全 `ok`、退 0，**读起来像"干净"**。今天三处（`perf-w` 三个脚本、这条 `-Table`）都是同一形状：**工具没读到它该读的输入，却交出一份合格的产物**。判据因此写成两句：**① 读进来的集合必须先被枚举再被筛选，筛掉的要点名；② 没读到任何东西 ⇒ 非零退出且不写产物。**

**冻结夜前的环境坑（今天实测）**：树里放着**未跟踪**的 `.md` 会让 `-AsMerge` 的 `[provenance] tip` 变成 `(dirty: 1 files)`（树身份丢了），而 `check-doc-links --citations` 会拒**行简写**式引用（`:119`、`…recipe.cn.md:51` 这种），要求全路径。⇒ 窗口里要用的清单**不放进树**（`-Commands` 会现生成），引用一律写全路径。

**第二个量具陷阱（2026-12-01 实测，与 `-Tier` 必须配 `-Plan` 同级）**：**`-Tier all` 不带 `-Backends all`，只跑 `fvm` 一套**。`camel-remote` 的 `-Backends` 不写就传不到 `--backends`，而 runner 的默认是 `backends: ['fvm']`（`test/tools/run-tests.mjs:1242`）；读数上表现为 `back end not selected: 3437`、`total: 14713` 而整层基线是 **`16302`**（2026-12-01 在 `dd4684784e` 上的全量读数；更早的卡上写 `16276`，语料已长过两轮） ⇒ **红数看起来更少（28 < 30）却漏了 3437 条跳**，逐名比会把它们误判成"改名"。
⇒ **冻结夜凡写"整层"的读数，命令行必须同时带 `-Plan test/plans -Tier all -Backends all`**，并在读数里抄下 `total` 与 `back end not selected` 两个数；两者与基线对不上就**不是同一口径，不许比**。

## 四、冻结夜必须成立的四条

1. **每个数都带树**：论文写"截至冻结树 `<sha>`，语料 N 个程序"；任何读数没有 `build-info.json`
   同日期的树，判为无效重取（`D-1201-065` ⑤）。
2. **"不做"的一律不出数字**：清单里判为"不做"的条目，论文里不出现任何数。
3. **两条红如实写**（`internal/work/misc/history.md` 2026-12-01 那条）：
   `grad_captured_var_written.macro.opt` 的 SIGABRT（闭包捕获句柄生命期未被计划表达，已定位未修）、
   以及 `trans.*` 两条慢层红。
4. **闸门在冻结提交上重跑**（**cwd = 树根；四个工具都不在 PATH，必须写 `node scripts/` 前缀**）：
   `node scripts/reports-index.mjs --check`、`node scripts/check-doc-links.mjs --citations`、
   `node scripts/diagnostics-catalog.mjs --verify-doc`、**`node scripts/stdlib-reference.mjs --verify-ops`**
   （`--verify-ops` **不是 `diagnostics-catalog.mjs` 的开关**，它的 usage 里没有这一项，挂错工具会打出 usage 并 exit 2）。
   **顺序**：批里 `-Generate` 重生成页 **必须在这些门之前**（`coverage-table --check` 也在重生成之后）；
   `docsgen/` 的绿有保质期，落地前那一刻重算。
   **合并这一侧还有一条今天用命换来的事实**：`stdlib-reference --verify-doc` 的真实判据是"**`out/latest` 的 stamp
   与这一棵合并树逐字节匹配**"，而合并树 = 当尖 + 该批各车 ⇒ **尖每动一次就要重编一次**（今晚因此被打回三次）。
   ⇒ 冻结夜若那条工具改造（`lane/tools-merge-batch-camel-checks`：把需要 `camel` 的检查挪到"宿主构建合并树之后"、
   `-Generate` 同一次调用把重生成的页送回、折进同一笔合并提交）**已进尖**，由宿主那次构建承担，合并位不必本地构建；
   **若尚未进尖**，合并位必须在**该批的合并树里**建一次（`npm run build`，判据是 `out/latest/build-info.json`
   的 fingerprint 对上这棵树），否则这一批永远过不去。
5. **"Release 那层全绿"不许写成"没有缺陷"**（2026-12-01 实测）：同一棵树、同一批用例，
   **Release 全绿而 Debug 出 5 条红**——`feat/runtime` 快层 `37 / 37 pass / 0 fail` 对 `37 / 36 / 1 fail`
   （`killed by a signal: 1`），`feat/opt` 快层 `1211 / 542 pass / 0 fail` 对 `1211 / 538 / 4 fail`
   （`killed by a signal: 3`）。五条是 `runtime.invariants.node_body_of_a_node_without_one_is_refused`、
   `analysis.parallelism.fvm`、`commit_checks.camel_pass_is_asked_when_the_build_asks`、
   `opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round`。
   Debug 产物 `sha256 86f84ebca56d`（`built 2026-12-01T09:17:10`，构建机 `-Config Debug`，一次 211.4 s），
   同一份产物上 `--tier debug` 三条全绿（`debug.view_escape_aborts` 等，`total: 3, pass: 3`）。
   ⇒ 论文与冻结页凡写"整层绿"的地方，**必须写明是 Release 层**。
   （入口：`--build debug` 是既有开关，`CAMEL_HOME` 指 `out/debug` 不成立——`run-tests.mjs:720` 会覆盖它。）
   **五条的分诊结论（`D-1201-074 ⑤`，冻结前能定的已定）**：**2 条"只在 Release 成立"的钉子**
   （`runtime.invariants.node_body…` 是 `ASSERT` 在 `GUARD` 之上、两种构建都 `abort`；`commit_checks.camel_pass_is_asked…`
   的两条期望互斥），**3 条真缺陷、两个根**：
   · `analysis.parallelism.fvm` ⇒ `common/tree.h(66)` `Node already has a parent`，根在 `src/parse/src/ast/builder_expr.cpp:1726-1734`
     的两个 `for` 把**同一条语句**再 `<<` 进新列表而没有先 `takeAt`（正确惯用法在 `builder_rule.cpp:286-315`）。
     **复现点就在 stdlib 里**：`src/stdlib/analysis.cml:232` 的 `return view d = f { report_of(shape_of(nodes(d))) }`
     —— 该用例 `test/cases/opt/analysis/parallelism_counts.cml` 走这条 stdlib，**abort 发生在解析这一个 `view` 块时**；
     它同时是 41 条 stale golden 里**唯一不在 `test/cases` 的那一条**（⇒ "40 用例 + 1 stdlib"是同一致因的两面）。
     **冻结前不修**：改一次要动 **41 行 golden AST**（`probe/editview/*` 36、`editview_b/*` 2、`blockscope` 1、`graph_pass` 1、
     `src/stdlib/analysis.cml` 1，`ast hashes: 5029 file(s) read, 41 stale`）并改 `data.h:437-440` 的契约；Release 仍全绿
     （`[PASS] analysis.parallelism.fvm`），补丁存 `D:\Temp\ast-balance-takeAt.patch`。
   · `opt.rewrite_application.abandoned_leaves_nothing` 与 `opt.savepoint.rewrite_and_round` ⇒ `runtime/draft_undo.cpp(712)`
     `rollbackTo leaves the draft the mark found`（`mark at 3 / draft at 5`、`mark at 7 / draft at 8`，"a write of that class went round its hook"）

   **这 5 条的分诊结论（2026-12-01，同一份 `86f84ebca56d` 产物上重跑取回 `[FAIL]`+`[INFO]`+`stderr` 全文）：
   两类，不是一类**——凡把它们笼统写成"5 个缺陷"或笼统写成"环境问题"都是错的。

   | # | 用例 | 分类 | 原文 |
   | --- | --- | --- | --- |
   | 1 | `runtime.invariants.node_body_of_a_node_without_one_is_refused` | **只在 Release 成立的钉子** | Debug 吐 `Camel Debug Assertion Failed:` @ `graph.h(1082)`，`Expression : n != nullptr && n->hasPayload()`；条目期望的是 `GUARD` 那三句（`Camel Invariant Violation` / `node body read on a node that carries none` / `has no payload, …`）⇒ 三个 `does not contain` 由此而来。`ASSERT` 在 `GUARD` 之上、`NDEBUG` 下为空、Debug 先 `abort`；两条路径都按设计 `abort`（`SIGABRT`），**不是实现错**。 |
   | 2 | `commit_checks.camel_pass_is_asked_when_the_build_asks` | **只在 Release 成立的钉子**（不是 signal） | `[INFO] output does not contain 'CAMEL_CHECKS build asks=0'` 等四条；`stderr` 只有一行 `Pass 'opt::cse' returned a program whose call site reaches past the type it declares: node 1 of graph '__root__' (a call) declares pure; the graph it runs touches an effect outside th…` ⇒ checks build 自己先问一遍，`asks=0` 那套输出必然不出现。同现象 `debug/camel_pass_commit_checks_asked_by_the_build` 钉的正是 `asks=1`，**两条期望互斥**。 |
   | 3 | `analysis.parallelism.fvm` | **Debug 才看得见的真缺陷**（AST 装载） | `[INFO] expected exit 0, got signal SIGABRT (rc=134)`；`Camel Debug Assertion Failed:` @ `common/tree.h(66)`，`Expression : node->parent_ == nullptr`，`Suggestion : Node already has a parent`。Release 把这条断言编掉 ⇒ 同一个 `Load` 节点被挂两个父亲，**Release 上静默通过**。 |
   | 4 | `opt.rewrite_application.abandoned_leaves_nothing` | **Debug 才看得见的真缺陷**（撤销/回滚） | `[INFO] expected exit 0, got signal SIGABRT (rc=134)`；`Camel Invariant Violation:` @ `runtime/draft_undo.cpp(712)`，`Guarantee : rollbackTo leaves the draft the mark found`，`Reading : the nodes did not come back from the rollback (mark at 3 node(s), draft at 5); a write of that class went round its hook`。 |
   | 5 | `opt.savepoint.rewrite_and_round` | 同上，**同一根因** | 同 `draft_undo.cpp(712)`、同 `Guarantee`，`Reading : … (mark at 7 node(s), draft at 8); a write of that class went round its hook`。 |

   ⇒ **冻结页与论文只准这么写**：Debug 层这 5 条红里 **2 条是"只在 Release 成立的钉子"（用例自己 `desc`
   写着 "in a Release build." / 期望建立在"构建不自问"上），3 条是 Release 看不见的真缺陷，
   归为两个根因（AST 节点被挂两个父亲；`rollbackTo` 之后有写入绕过 undo 钩子）。**
   **不许**把后 3 条写成"环境问题"，也**不许**因为前 2 条是口径问题就说"5 条都是口径问题"。
   **修法（冻结后）**：①②需要计划格式有"按构建限定条目"或"多句之一"字段（`PLAN_FIELDS`
   无此字段，元层）；③④⑤是语义缺陷，`draft_undo.cpp(712)` 与 `tree.h(66)` 各开一项。
   **论文如提"撤销/回滚正确"，必须先读这两条。**

## 五、谁在哪一格

| 活 | 人 |
| --- | --- |
| 计时窗口（W1-3 / H2 / 剖面） | `lane-backend-speed`（脚本必须在冻结提交里） |
| 构建机 W6 全量 | `cap-probe`（先自测 20 个程序） |
| 论文数清单逐条 | `cap-probe`（读数带命令原文与树） |
| 整层读数与红表比 | `seat-merge-1` |
| 冻结点、合并、推 integration | `seat-merge-2` |
| 论文数与页面 | 协调者 |

## 六、`step.elementwise` 这条红：冻结夜怎么写它

这条**不是**"数变了所以改期望"，也不是"指得出某一笔的缺陷"。四种写法的分界如下，冻结夜只准用第 4 种。

| 事实 | 读数 | 树 |
| --- | --- | --- |
| 旧规则集下**期望值是测出来的真值** | `[PASS] step.count`、`[PASS] step.elementwise`、`[SUMMARY] total: 2, pass: 2, fail: 0` | `87415d88af`（11-16） |
| 中间**跑不起来**（红的理由换过一次） | `no derivative rule for operator ':op/access_key' of type 'Block[]'` | `6bace0f534`（11-23） |
| 同上 | `no derivative rule for operator ':op/cast' of type 'f32[16, 16, 32, 16]'` | `b9aa2359a3`（11-23） |
| 现在是**数值错** | `tensor:add 218.00 calls/step, 1 block(s) of 251199 bytes per call`、期望 `495676` | `22aa42ad27`（11-24）起，当尖同值 |

**守恒检查不通过**：旧 `34 × 495676 = 16,852,984 B/step`，新 `218 × 251199 ≈ 54,761,382 B/step`（**3.25×**，调用数 **6.41×**）⇒ 不是重新切块、也不是融合。

**机理（候选，未落成一笔）**：11-22/23 那批"四个结构算子按算子调用"重写 + 成员读反向改为**整块 tangent 聚合**（`tangentAggregateOf` 造 `:op/fill`，其余位置补零），于是每读一个成员就多一组 add ⇒ 次数上升、每次变小、总量上升。**没有任何一笔的正文说"多做这些分配是有意的"**，所以按规矩**不判"对的"**。

⇒ **冻结夜写法**（第四种）：`step.elementwise` 记**红**、写明**已复现**、**区间已知**（`87415d88af` 通过 → `22aa42ad27` 起 218/251199，中间两处拒跑），**不写"优化器变慢了 N 倍"**（那需要时间读数，构建机没有），**不改期望、不加 `known_fail`**。

**论文怎么写这两个数（决策者 `D-1201-072 ⑤`）**：**两个数都写、各带树**——

| 数 | 值 | 树 |
| --- | --- | --- |
| 旧规则集下 `step.elementwise` 的每调用载荷 | `495676 B`、`34` 次/step | `87415d88af`（11-16，`[PASS]`） |
| 今天尖上的 | `251199 B`、`218` 次/step | 冻结树（`22aa42ad27` 起同值） |

每步总量约 **3.25 倍**；机理候选照实写：「**成员读的反向按整块余切聚合，每读一次补零加一次**」。**RQ3 的读数页同样注明这一条**——它影响 RQ3 的残差字节与"梯度/前向"比，别让那两个数看起来像是没变的。**冻结后**的修法也记下：**按成员累加、不为每次成员读物化整块零**（这是设计层面的改，冻结前不动）。

**两处拒跑的原文**（`camel-remote` 的记录里每个 `[stderr]` 行截在 256 字符，所以下面就是记录里存在的部分；完整段落在宿主 scratch，未取——要全段得再跑一次构建，冻结前不占机器）：

```
# 6bace0f534（2026-11-23）  [SUMMARY] total: 2, pass: 0, fail: 2   RUN_EXIT=1
[stderr] (step)/tmp/tmpddm9l1vx/step.cml:114:33: [Error]: An error has occurred: autodiff: no derivative rule for operator ':op/access_key' of type 'Block[]': a differentiated value passes through it, so its gradient cannot be dropped silently. The ...

# b9aa2359a3（2026-11-23）  [SUMMARY] total: 2, pass: 0, fail: 2   RUN_EXIT=1
[stderr] (step)/tmp/tmp8ce6d9lk/step.cml:85:12: [Error]: An error has occurred: autodiff: no derivative rule for operator ':op/cast' of type 'f32[16, 16, 32, 16]': a differentiated value passes through it, so its gradient cannot be dropped silently....
```

同一句 `a differentiated value passes through it, so its gradient cannot be dropped silently` 出现在两处 ⇒ 那段时间里的红**不是"数错了"，是"算不出来"**：**这正好是论文里"优化器会失败"那句话的实证**，写进去比只写"有一条红"有力。
## 2026-12-01 合并工具的第二收益：`builds 0`

批 C 真车读数（`b66894bfeda0`）：`merged 1 / skipped 0 / builds 0 (0.0 s) / reading 1 plan(s), 0 red, 0 new / pushed yes`，`reading` 原文 `the merge adds only pages and records`。
- 旧工具遇"只动计划/记录"的批**也要走一趟构建**；新工具自己判 `the merge adds only pages and records` ⇒ **不构建**。
- ⇒ 冻结夜里**只改计划/期望/记录的小车不吃构建时间**（这类车在冻结夜最多），真正的代码车照旧构建。这是那套改造的第二收益（第一是"合并位不再需要本地安装"）。

## 2026-12-01 分支形状：枝尖不许是"只改生成物/记录"的提交（代价第一次这么具体）

`merge-batch` 的 `noiseCommits` 规则：**只要枝里有一笔整笔都是噪声（`internal/reports/`、`internal/work/`、生成物），整枝跳过**，判词原文：
```
<lane>: it carries commits that change only generated files or records (internal/reports/, internal/work/), which a lane does not commit: <sha> docs: … written by the generator after the rebase
```
实例：`dm/each-syntax` 的 8 笔里 **7 笔是真代码**（`src/parse`、`src/compile/gct`、`src/kernel/diagnostics`，44 个文件），**只有枝尖一笔**是换底后生成器写出的诊断目录页 ⇒ `merged 0 / skipped 1 / builds 0`，整枝被跳。

⇒ **冻结夜最怕的形状**：车看着好、形状不对、整枝被跳，而那时没人有时间 rebase 别人的枝。三条口径：
1. **车道枝尖不许是生成物/记录提交**（规则 31 早已写着，这里是它第一次以"整枝被跳"的形式咬人）；
2. 换底后**生成器写出来的页不要提交**——合并时由 `-Generate` 统一重生成并折进合并提交（今天刚验过这条路真的会落进提交）；
3. 出现这种枝，**改枝的人只能是枝主**；协调者与合并位都不替别人 rebase。

## 2026-12-01 `draft_undo.cpp(712)` 的根因（`task-637`，只读定位，未跑用例）

两条 Debug 红（`opt.rewrite_application.abandoned_leaves_nothing`、`opt.savepoint.rewrite_and_round`）是**同一个根因**，**不是"某类写入绕过钩子"**：

1. **审计比的是什么**：`draft_undo.cpp:702-714` 用标记处拍下的**整份草稿副本**逐槽比（`takeUndoSnapshot` `:182-183` 每个节点槽一条），六类依次 `Nodes / Regions / Scalars / Ports / Types / LowLevel`（`undoMismatch` `:234-275`）。
2. **漏在哪**：`Nodes` 类有**两半**——已有节点的体内改写（`noteOriginalNode` `:346`，有钩子）与**追加节点**（本来无钩子，靠"回滚把计数退回去"补偿）。追加侧 `draft.cpp:1363` `nodesById_.push_back(...)`；补偿侧 `rollbackTo` `:651-661` 调 `eraseNode`，而 `draft.cpp:2069-2070` 只 `nodesById_[id] = nullptr; liveNodeCount_--;` —— **槽留着、表不缩**；`rollbackTo` 也**没有** `nodesById_.resize(mark.nodes)`（同函数里 `staticSlots_`、`lowLevelEdits_`、`lowLevelSeen_` 都截断了，**唯独 `nodesById_` 不截**）。⇒ `sameNodes`（`:73`）第一条 `:74 if (draft.nodeSlotCount() != snapshot.nodes.size()) return false;` 立刻倒（3 槽 vs 5 槽），报 "a write of that class went round its hook"。
3. **契约顶着**：`draft.h:987-992`「The **ids** are not given back: `addNode` never reuses one… the nodes go and the id space keeps them.」⇒ **槽表逐槽相同这条判据比契约严**。
4. **为什么一个月没红**：`test/passes/test/undo_selfcheck.cpp:107-120` 的 `UndoClass::Nodes` 探针只 `setNodeRuntimeFlags(id, old ^ 1u)`（体内改写），**从不追加/删除节点** ⇒ 自检从未走过"数一半"；Release 里 `SelfCheckMode::Off`（`draft.h:1000-1004`）连副本都不拍。

**处置（冻结前不动）**：写侧让表缩回去 = 推翻"id 不复用"契约（三个 `gateIds_/brchIds_/joinIds_` 会指错节点）⇒ **大改**；**小修**是 `sameNodes` 改成比"图"（活节点数 + 标记前每个 id 的体与五张读者表，并要求 `id >= snapshot.nodes.size()` 的槽必须是 `nullptr`，约 10 行）——**但那是判据变化，归决策者裁**。⇒ 两条 Debug 红冻结前保持红，冻结后一次做掉；顺带补一条**会追加节点的 undo 自检探针**（覆盖缺口就在这里）。

## 五、2026-12-01 晚新增：两条**实质红**（不是时钟）+ 一条扫描上限（`D-1201-076` 待选项）

### 5.1 `selfchecks.merge_batch` 与 `selfchecks.host_tokens` 在当尖上是实质红

当尖 `509c6a638f`，`-Plan test/plans/feat/tools/selfchecks.plan.toml -Tier slow`：
```
[FAIL] selfchecks.merge_batch       42.15 s
  [INFO] expected exit 0, got exit 1
  [stdout] merge-batch: the process-trace check could not read lane/a (the seat has no scripts/check-process-traces.mjs); merging it unchecked
  [stdout] merge-batch: 100 checks, 5 failed
[FAIL] selfchecks.host_tokens       83.05 s
  [stdout] selftest: 4 failed
[SUMMARY] total: 48, pass: 32, fail: 2, skip: 14
```
- **这两条都不在 43 行红表里 ⇒ 是新的**。**冻结夜写论文时按"已知红"处理，别当成今天才坏的回归**。
- **别拿上午 09:51 那份的"预算红"来解释**：那份跑在树 `58dc922966`（比当尖落后 51 笔），红在 `used 38800 ms of CPU against a 150000 ms timeout`（3.87×）；**当尖这次红在退出码**，整份输出里**没有** `used … against … timeout` 那一行 ⇒ **两者不可比，抬 `timeout_ms` 也不会让它变绿**（已撤掉那个抬界派工）。
- 线索（未证实）：`scripts/merge-batch.mjs:1087` 要求**每个**合成 seat 都有 `scripts/check-process-traces.mjs`，而 `test/tools/merge-batch.test.mjs:811` 只给其中一个 seat 写了它；最近动这一片的是 `e8b1a0044c` / `89973d900a` / `3a49a2df6b` / `6d48a2115f`。**工具归决策者**，先判归属再改。
- **对冻结夜的影响**：合并工具自己的自检是红的，**合并动作本身照常可用**（这批 `fsh-dev`、批 A/B/C 都正常落地），但"自检绿"这条不能写进论文。

### 5.2 一条扫描上限（不是失败，但会让读数漏看）

合并位报：`[camel-remote] not scanning D:\Temp for hand-made checkouts: 35446 entries, over the 4096 this reading walks; its registered worktrees are still in the list above`。
⇒ **`D:\Temp` 下临时目录已 35446 项**，超过它扫 4096 项的上限，于是它跳过扫描"手搓 checkout"、只认**注册过的 worktree**。这是它自己声明的行为，不是失败；但**若有人（或某条车道）在 `D:\Temp` 里手工建树而没注册，那棵树不会被看见**。冻结夜前后避免在 `D:\Temp` 手搓树；清理 `D:\Temp` 由协调者另办。

### 5.3 那两条红的归属（2026-12-01 晚，`task-651`，只报不改）

- **`selfchecks.merge_batch` 有两种失败形状，取决于起跑点（三种读数都记，别判哪一句作废）**：
  - `509c6a638f` 上（§5.1 那段）是 `[stdout] merge-batch: 100 checks, 5 failed`——**五个检查失败**的形状；
  - `dd4684784e` 上（`task-652` 全量读数）已经不是那个形状：`[INFO] expected exit 0, got exit 1`、`[stdout] (empty)`、`[stderr] Error: exit 2: [INFO] --changed base: 5783dd2d31… -- CAMEL_TEST_BASE` + `[ERROR] --changed: no rule in test/plan-selection.json matches the N changed file(s)`，抛在 `scripts/lib/merge-selection.mjs:28`、拒绝文字在 `scripts/selection-cases.mjs:287`。
  - **成因**：`test/tools/merge-batch.test.mjs:732` 造的是 `test/cases/new_case.cml`（`test/cases` **根**下），而当前规则把 `test/cases/<子系统>/…` 映射到 `test/plans/feat/<子系统>` ⇒ 根上的文件命中不了任何规则，选择器**按设计 exit 2**。
  - **归类仍是"夹具路径假设滞后"**
  - `42997d7ff2` 上（`task-652` 第二次全量读数）：**又回到 `[stdout] merge-batch: 100 checks, 5 failed`**，可见的一条是 `[stdout] FAIL  the regeneration is one merge commit with a Lane-Reading trailer`，其余 4 条在控制台省略的 21 行里；`84d6755c0b`（当天最后一次落尖）同样是 `100 checks, 5 failed`，5 条名字为 `pages and their generated table arrive meanwhile…`、`a page that arrives meanwhile and fails the link check…`、`the file is regenerated once for the batch and its check runs once`、`files that share one command are regenerated and checked by it once`、`the regeneration is one merge commit with a Lane-Reading trailer`。
  - **为什么两种形状并存**：夹具用的 `integration` 基提交随起跑点不同 ⇒ 有时 `--changed` 选不出计划、在 setup 就 `exit 2`，有时进到 100 个检查、5 条失败。⇒ **写论文/写页面时不要判某一句"已过期"**，要写"两种形状都见过，取决于基提交"。（工具没坏、合并动作照常可用），但**"五个检查失败"那句话在当尖上不成立**；§5.1 引用时要带提交名。
- **旧判词留档**：`e8b1a0044c` 那次改完没同步改夹具，5 条红全落在它新改的"生成文件步骤"上——期望调用序列 `write,check` 对实测 `check,write,check,check`，期望提交主题 `generated files regenerated on the merged tree` 对实测多了 `checked and`。那行 `merging it unchecked`（缺 `check-process-traces.mjs`）是工具的**容忍分支**（`merge-batch.mjs:1088-1092`），**不是**失败原因。：`e8b1a0044c`（`scripts/merge-batch.mjs` `+156/−44`、`scripts/generated-files.json`、`camel-remote.ps1`）**没有同步改** `test/tools/merge-batch.test.mjs`，而 5 条红全落在它新改的"生成文件步骤"上——期望调用序列 `write,check` 对**实测 `check,write,check,check`**，期望提交主题 `generated files regenerated on the merged tree` 对**实测多了 `checked and`**。那行 `merging it unchecked`（缺 `check-process-traces.mjs`）是工具的**容忍分支**（`merge-batch.mjs:1088-1092`），**不是**失败原因。
  ⇒ **已修（2026-12-01 晚，冻结前）**：`scripts/merge-batch.mjs` 现在按"**这批是否改了构建输入**"决定宿主生成步带不带 `-NoBuild`——`BUILD_INPUTS = ['src','stdlib','third_party','cmake','CMakeLists.txt','conanfile.txt']`，`git diff --name-only <base> <tip> -- <这些路径>` **非空 ⇒ 不带 `-NoBuild`**（那一步自己建它要用的 install），**为空 ⇒ 逐字不变**。两向读数：代码车 `lane/pass-as-function-census-value` 打 `the batch changes 2 path(s) the build reads … so this run builds the install it generates with`、`took 23.6 s`、`camel-built` 与 `camel-read` 两个记录都写下；读数车打 `with the install this tree was built for (-NoBuild)`、`took 8.4 s`（不建）、`builds` 数不变。⇒ **冻结夜若有代码车，走标准批即可，不必手工绕过。**
**已验证（同日 `bc8327cf81`）**：`lane/pass-as-function-census-value`（改 `tiles.cml` + `census.cpp`）作为**新工具的第一个真用户**走标准批落尖——`merged 1`、`builds 1`（22.8 s）、`reading 13 plan(s) 0 red 0 new`、宿主打 `the batch changes 2 path(s) the build reads (src/stdlib/tiles.cml, src/…` + `took 23.5 s`，`camel-built`/`camel-read` 两个记录都在。⇒ 这条缺口**已在冻结前闭环**，不是"冻结后第一辆"。

**对冻结夜的含义**：**合并动作照常可用**（今天 `fsh-dev`、`misc-prl-poison-stress`、`ssa-residue` 都正常走），红的是"自检的期望"，不是"合并的行为"。
- **`selfchecks.host_tokens` 的 4 个失败 = 读数机制与环境不一致**：判词一致地打印 `pool size=3 … reading=/proc/locks … free=3 held=0 peak=0`——**读不到"被持有"的事实**；这一片最近三笔 `b93f139cd0` / `b95c0cfe09` / `b35ad61d07` 都在动 `/proc/locks` 与 lease 计数。**原因未证**（可能该跑法下 flock 不体现在 `/proc/locks`）。
  ⇒ **已修（2026-12-01 晚，冻结前）**：`scripts/merge-batch.mjs` 现在按"**这批是否改了构建输入**"决定宿主生成步带不带 `-NoBuild`——`BUILD_INPUTS = ['src','stdlib','third_party','cmake','CMakeLists.txt','conanfile.txt']`，`git diff --name-only <base> <tip> -- <这些路径>` **非空 ⇒ 不带 `-NoBuild`**（那一步自己建它要用的 install），**为空 ⇒ 逐字不变**。两向读数：代码车 `lane/pass-as-function-census-value` 打 `the batch changes 2 path(s) the build reads … so this run builds the install it generates with`、`took 23.6 s`、`camel-built` 与 `camel-read` 两个记录都写下；读数车打 `with the install this tree was built for (-NoBuild)`、`took 8.4 s`（不建）、`builds` 数不变。⇒ **冻结夜若有代码车，走标准批即可，不必手工绕过。**
**已验证（同日 `bc8327cf81`）**：`lane/pass-as-function-census-value`（改 `tiles.cml` + `census.cpp`）作为**新工具的第一个真用户**走标准批落尖——`merged 1`、`builds 1`（22.8 s）、`reading 13 plan(s) 0 red 0 new`、宿主打 `the batch changes 2 path(s) the build reads (src/stdlib/tiles.cml, src/…` + `took 23.5 s`，`camel-built`/`camel-read` 两个记录都在。⇒ 这条缺口**已在冻结前闭环**，不是"冻结后第一辆"。

**对冻结夜的含义**：令牌池的**行为**未必坏，坏的是"它对持有量的读数"；论文里写"读数不可用"，不写"令牌池坏了"。
- **两处都归决策者**（合并工具、锁与令牌池）；**协调者不代改**，只在您确认"新调用序列是意图"之后派一条只改夹具的车道。

### 5.4 新增 `.cml` 必须带 `ast_hashes.txt` 那一行——`stress` 层也不例外（2026-12-01 实测）

`lane/misc-prl-poison-stress` 的新用例在合并期被自己的闸拦下（`exit 5`、`pushed no`）：
```
missing  test/cases/stress/handoff_prl_poison.cml  recorded -    now 8cd886b6b955923b ok
ast hashes: 1 file(s) read, 1 stale (0 mismatch, 1 missing, 0 gone)
```
**原因**：`stress` 层**不参与整树读数**，但 `parse.frontend` 的 ast 记录扫描按**"这棵树改过的 `.cml`"**走，**不看 `plan-kinds`**。⇒ **任何新增 `test/cases/**/*.cml` 都要带它的 `ast_hashes.txt` 行**（总行数同样加一），而且**要并进同一笔**（钩子逐笔扫，追加"补 golden"一笔清不掉祖先那笔）。
**冻结夜若还要加用例**：重录用项目里那条重录路径（`check-ast-hashes --update` 或 runner 的 `-UpdateAstHashes`），**不要手抄哈希**。

### 5.5 定量证据：同一 tip 的 Debug 快层有 **127 条 SIGABRT**，Release 上全绿（2026-12-01）

`task-641`（决策者亲批的一次读数）：`[provenance] tip 3ae12cdec4 | binary built 2026-12-01T09:17:10 | sha256 86f84ebca56d`（指纹与预期一致）`| tier fast | jobs 8`
```
[SUMMARY] total: 8494, pass: 4907, fail: 127, skip: 3458, back end not selected: 3437
[TREE] clean: 0 before, 0 after, 1060 directories watched
```
**127 条红全部是 `SIGABRT (rc=134)`**。⇒ **不是"Debug 特有的失败用例"，而是 Release 把断言编掉之后被藏起来的崩溃**。日志在 `D:\Temp\dbg-fast-all\dbgfast.log`（不入仓库）。

**分类（只分类、不修）**
- **口径类 ~33**（`editview` 全族 + `context.*`/`typeof.*`/`body_literal`）：`[INFO] expected exit 1, got signal SIGABRT` —— 用例要"被拒绝并给诊断"，**Debug 在给出诊断前先撞断言** ⇒ 断言先于诊断策略，属口径差异。
- **真缺陷候选 3**：`draft_undo.cpp(712)` 的 `Guarantee: rollbackTo leaves the draft the mark found`（`mark 3/draft 5`、`mark 7/draft 8`）已由 `lane/draft-undo-audit` 处理；`tree.h(66)` 的 `node->parent_ == nullptr`（同一 AST 节点被两次挂父）归冻结后。
- **待定位 ~49**（`stdlib` 21 / `rules` 12 / `limit` 10 / `probe` 5 + `commit_checks…` 那条非 signal 的 `[Error] opt::cse … declares pure`）：只有 `full output:`，需第二遍逐条采 `stderr.txt`。

**已修（2026-12-01 晚，冻结前）**：`scripts/merge-batch.mjs` 现在按"**这批是否改了构建输入**"决定宿主生成步带不带 `-NoBuild`——`BUILD_INPUTS = ['src','stdlib','third_party','cmake','CMakeLists.txt','conanfile.txt']`，`git diff --name-only <base> <tip> -- <这些路径>` **非空 ⇒ 不带 `-NoBuild`**（那一步自己建它要用的 install），**为空 ⇒ 逐字不变**。两向读数：代码车 `lane/pass-as-function-census-value` 打 `the batch changes 2 path(s) the build reads … so this run builds the install it generates with`、`took 23.6 s`、`camel-built` 与 `camel-read` 两个记录都写下；读数车打 `with the install this tree was built for (-NoBuild)`、`took 8.4 s`（不建）、`builds` 数不变。⇒ **冻结夜若有代码车，走标准批即可，不必手工绕过。**
**已验证（同日 `bc8327cf81`）**：`lane/pass-as-function-census-value`（改 `tiles.cml` + `census.cpp`）作为**新工具的第一个真用户**走标准批落尖——`merged 1`、`builds 1`（22.8 s）、`reading 13 plan(s) 0 red 0 new`、宿主打 `the batch changes 2 path(s) the build reads (src/stdlib/tiles.cml, src/…` + `took 23.5 s`，`camel-built`/`camel-read` 两个记录都在。⇒ 这条缺口**已在冻结前闭环**，不是"冻结后第一辆"。

**对冻结夜的含义**：冻结夜只跑 **Release** 层；论文里**只能写"Release 层绿"**，另加一句"Debug 层另有 127 条断言/崩溃，未计入本表"并给这组分布。**"树是绿的"这句话，在本次数据下是不成立的。**

## 6. 冻结夜：论文数字的三批重跑序列（2026-12-01 彩排产出，照抄即可）

**总纲**：**批 A 先跑**（无窗口依赖、10 条）；**批 B 独占一次工作站窗口**（约 30 min）；**批 C 是两次长跑，C1 在前、C2 在后**，C2 之后接 §4-4。**H2 那两行（W1 的 H2 三遍与 H2 剖面）是另一个窗口，不在这三批里。**

### 6.1 批 A —— 不依赖计时窗口（10 条，构建机/工作站皆可）

前置（每条都在它下面照抄）：
```powershell
$T = "<构建树>"; $C = Join-Path $T 'out\latest\bin\camel.exe'
$env:CAMEL_HOME = Join-Path $T 'out\latest'; $env:PATH = "$env:CAMEL_HOME\bin;$env:PATH"; cd $T
```
| # | 命令 | 期望 | 判定看 |
|---|---|---|---|
| A1 | `node benchmarks/cc/perf-w/w8-field-equality.mjs` | p1 45/17、p2 55/25、p3 36/13，都 IDENTICAL；svm 115、spectral_norm 415/208/601 仍在 `rewrite::extract` 内部错 | 打印里 `IDENTICAL` 这个词 + 那三对数字 |
| A2 | 五库计数式：`git ls-files -- <路径> \| Measure-Object -Line` 与逐文件行数求和（`src/stdlib/autodiff`、`quant`、`onnx`、饱和族、vmap 族） | 求导 **39 文件 / 36,168 行**（子树 10 / 6,456）；量化 1/72；ONNX 22/15,822；饱和 25/8,370（C++ 21/6,719 + cml 4/1,651）；vmap 5/1,847；规则 203 / 1 / 77 / 37+6 / 27 | 五组"文件数/行数"与页面**逐位相等** |
| A3 | `node benchmarks/cc/perf-w/w9-module-operators.mjs --bin "$C"` | **455**（math 96、tensor 110、graph 70、json 37、rewrite 18、onnx 5 …） | 总数 455；**不带 `--bin` 且树里没二进制会 exit 2** |
| A4 | `node benchmarks/cc/perf-w/w10-gt10k.mjs --shape literal\|chain --target 10000 --budget 120` | literal 上 `std::stats` 只报 **5 节点**；chain 上 `opt::fold`/`opt::cse` 120 s 内不返回、`std::cxx::inline` 返回但 Δ0 | `5 nodes` / `not returned within 120 s` / `Δ0` |
| A5 | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/opt/budget_bound.plan.toml` | 3 条；有界值 **467 / 1477 / 4043**（界 B+200 = 1224/2248/4296），stdout 都以 8660 结尾 | `[SUMMARY] total: 3, pass: 3, fail: 0` + stdout 里三个值 |
| A6 | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/modules/onnx.plan.toml` | 123 条；`model_run_mlp` 425.24 ms、三跑 154/148/3、五数 stdout 43 B | `[SUMMARY] total: 123`；时间/五数只在 case 的 stdout 里（`[load]` 高时不作数） |
| A7 | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/linear` | 321 条量级（页面 `feat/linear` 884/843/37 是整计划面口径） | `[SUMMARY]` 三元组，**同树比、不跨树比** |
| A8 | `& "$C" showcase/c3-char-transformer/grow/stage8_causal_attn.cml --arg count=200` | exit 0 + 200 步提交段输出 | **只看 exit code**；秒数在构建机不作数 |
| A9 | `& "$C" test/cases/feat/mm/gc/gc_soak.cml 'std::profile top=0 hints=false' --arg rows=20000 --arg reps=2000000 std::fvm` | 算子表 + 阶段表两张百分表 | 两张表都在；**只与本尖自己的读数比** |
| A10 | `git grep -ci 'ssa' -- src` | 1295（`8e76dad555`）→ 1282（`f75a33d86`） | 这个整数，与页面同树那一列比 |

**批 A 钉住**：W8 三对 IDENTICAL、W9-1 五组规模与规则条数、W9-2 的 455、W10-2 三格"取不到"、§3-1 三档、§3-2 的 425.24 ms 与 154/148/3、§4-5 三元组、§4-2 两张百分表、§3-4 的"无边界"列。
**还差**：§3-4 的**词边界 64 与 `residue=0`**（`ssa-residue-recount.ps1`，只能 Windows 侧）、W2/§4-1 的秒数（窗口）、W3/W6（缺脚本，无命令）。

### 6.2 批 B —— 工作站计时窗口（第 1/2/3/6 行，约 30 min）

前置（**每项都要进读数**）：绑核 **核 2、掩码 `0x4`**；进程高优先级；`powercfg /getactivescheme` 记 GUID → `powercfg /setactive 8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c`（跑完按原 GUID 还原）；窗口内不跑别的；前后各记一次负载 `unit=busy*logical(1.5 s)`。
```powershell
pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id a1 -Backend fvm -Reps 3 -Cores 2,3 -WorkRoot D:\Temp\w1-rq1
pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id b4 -Backend fvm -Reps 3 -Cores 2,3 -WorkRoot D:\Temp\w1-rq1
pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id a1 -Backend jit -Reps 3 -Cores 2,3 -WorkRoot D:\Temp\w1-rq1
pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id a1 -Backend cpp -Reps 3 -Cores 2,3 -WorkRoot D:\Temp\w1-rq1
pwsh -File benchmarks/rq1/matrix/run_cell.ps1 -Id a1 -Backend prl -Reps 3 -Cores 2,3 -WorkRoot D:\Temp\w1-rq1
pwsh -File internal/tools/rq1-cell-reps.ps1 -Csv D:\Temp\w1-rq1\cells-prl-reps3.csv
pwsh -File internal/tools/rq1-cell-reps.ps1 -Column frontend_ms
pwsh -File internal/tools/rq1-cell-reps.ps1 -Column startup_ms
pwsh -File internal/tools/rq1-cell-reps.ps1 -Column compile_ms
(Measure-Command { & $C benchmarks/parallel/cases/fib.cml std::fvm -t 1 }).TotalSeconds
(Measure-Command { & $C benchmarks/parallel/cases/fib.cml std::prl -t 1 }).TotalSeconds
(Measure-Command { & $C benchmarks/parallel/cases/fib.cml std::prl -t P }).TotalSeconds
```
**期望**：W1-1 a1 fib fvm **32,692.3** / jit **994.8** / cpp **605.8** ms；b4 sieve fvm **968.6** / cpp **1,882.1** ms（**cpp 列是手编基线、不是 `std::cpp` 产物**，引用必须写明）；W1-2 a1 **40,631** / c4 **65,636** / c1 **45,319** ms（极差 44.04–49.71 s），prl/fvm **1.24 / 2.01**；W1-3 frontend_ms 12.7/13.3/12.5、startup_ms 16.7–17.9（fvm）、compile_ms 1,592（1,474–2,058）；W4 `T_4 = 41.6 ≥ T_1 = 37.2`、`T_1/T_S ≤ 1.1`（taken=8；**绝对秒数在 load>5 时不可比**）。
**收尾**：还原电源、再记一次负载、写 `window-<stamp>.json`。
**还差**：`-Opt 1` 那一档（§二 第 1b 行）、H2 三遍与 H2 剖面（**另一条窗口**，`rq2-h2-parts.ps1 -SelfTest` 先跑、`SELFTEST_RC` 记进读数）。

### 6.3 批 C —— 两条长活（顺序 C1 → C2，C2 之后接 §4-4）

```powershell
# C1（~400 s；Windows 侧 pwsh + 宿主槽；不与 C2 并行，同一棵树锁）
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path "<构建树>" -Check all -Jobs 4 -NoGpuWatch -QueueOnTreeLock -SlotWaitSeconds 5400
# C2（最长的一条）
node scripts/test.js test/plans --tier fast --jobs 8
```
**期望**：C1 = **23 个 checker / 398 s / `checks: 23 run, 4 failed`**、`[load] 40.68→70.6`；C2 = 晋级 **5053 / 5029 / 1**（21 skip、2 known，tip `1eac75ba21`），闸门 **5049 / 5025 / 1**。两次读数是**另一天/另一负载**下的同一命令，不是两条命令。
**C2 之后**：§4-4（`test-time-breakdown.ps1 -Summary <那次 run>/summary.json`）。**§4-1 启动开销缺脚本**（驱动不在仓库）。

### 5.6 冻结夜要用的那份全量基线（2026-12-01 `dd4684784e`，`task-652`）

**这份读数的用途**：它是"**`dd4684784e` 那一刻的整层基线**"，不是"冻结夜的尖端基线"——取数期间尖又走了 25 笔（含 `src/kernel/runtime/draft_undo.cpp`、`test/passes/test/undo_selfcheck.cpp`、新 `stress/handoff_prl_poison` 计划与用例、`ast_hashes.txt`、`test/selection/coverage-table.json`）。**冻结夜必须在冻结提交上按同一条命令重跑**，任何差值只在这 25 笔之内可解释。

```
[provenance] tip dd4684784e220393f6a0f9a4433b678dcafd5954 | binary built 2026-12-01T10:40:08+08:00 | sha256 57e9600827f8 | tier all | jobs 6
[tier] all: 485 plan file(s), 16302 declared test entries, 16302 started
[SUMMARY] total: 16302, pass: 16106, fail: 23, skip: 136, known failures: 37, killed by a signal: 2
[TREE] clean: 0 before, 0 after, 1085 directories watched
开销：transfer 10.4 s / build 14.9 s / plan 1006.5 s / total 1033 s（`-QueueOnTreeLock` 等待 0.0 s）
```
**口径自证（这一条比总数重要）**：`summary.json` 里 `tier=all, jobs=6, build=release, fail=23, skip=136, xfail=37, notoken=0`，**`backendsRead` 12 个**（`fvm, gir, inline_fvm, inline_jit, inline_jit_hot_threshold0, inline_nvm, jit, jit_hot_threshold0, nvm, prl, prl_fanout_all, prl_no_bytecode`）、**`notSelected` 为空** ⇒ 与 §二那个"`-Backends all` 漏传"的假读数（`14713` / `3437`）分得开。

**23 条 `[FAIL]`**（原样，不截）：`catalog.coverage_zero`、`catalog.pinned_coverage`、`fixes_apply`、`progen_check`（41.62 s）、`var_pipelines`（73.93 s）、`runner.backend_matrix`（29.21 s）、`native_state_checkpoints`、`grad_captured_var_written.macro.opt`（**SIGABRT rc=134**）、`resnetbn_train_step_export`（244.05 s）、`ort_core_slice`、`export_loop_for`、`backend_differential.tree`、`capacity.fold_clone_limit`（**SIGSEGV rc=139**）、`registry.docs_complete`、`registry.migrations_stay_migrated`、`step.count`、`step.elementwise`、`load_class.tree`、`tools.autodiff_migration_ledger.ratchet`、`selfchecks.merge_batch`、`selfchecks.host_tokens`、`transpose_loop_escape.two_values_of_two_kinds.nvm`、`runner.exit_reporting_names_the_signal`。

**与红表比对**：对 `red-baseline.tsv`（**34 行**）⇒ `new=1 / fixed=12`，唯一 new 是 `selfchecks.merge_batch`，而它在 `red-baseline.tsv` 里本是**注释掉的 `# retired at 82380b14f2`** 行 ⇒ **是"复活"不是新缺陷**；对最新全量红表 `2026-12-01-daily-all-126f9065f2-reds.tsv`（43 行）⇒ **`new=0 / fixed=20`**，20 条 fixed 逐条验过**不是被跳过**（136 条 `[SKIP]` 里没有它们）。

**两条信号红的处置**：`grad_captured_var_written.macro.opt`（SIGABRT）与 `capacity.fold_clone_limit`（SIGSEGV，`expected exit 1` 却崩）**冻结前不动**，进冻结后的 Debug/断言分诊名单（§5.5 那一族）。

### 5.7 合并工具的一道缺口：改 `src/`/`stdlib/` 的车起不来（2026-12-01 实测，冻结夜前必须知道）

**现象**：`lane/pass-as-function-census-value @ 0088fc3af0`（决策者批的 `census` 交回程序那一格）起批即中止：
```
merge-batch: regenerate on the host (docs/stdlib-reference.md, …), with the build of this batch
merge-batch: regenerate on the host took 16.3 s (exit 4)
merge-batch: the generated-file step on the host failed (exit 4): pwsh … -NoBuild -Generate -Jobs 4 -TokenClass funnel
nothing was read or pushed
[camel-remote] -NoBuild refused: this run sent sources that are newer than out/latest/bin/camel
[camel-remote]   newer: src/stdlib/tiles/src/census.cpp
[camel-remote]   newer: src/stdlib/tiles.cml
```
**根因（两处，都在 `scripts/merge-batch.mjs`）**
1. `regenerateOnHost()` **写死** `-NoBuild`，而文件头注释说这一步是 "**with the build this batch just made**"——**注释与实现不一致**；
2. 时序：`main()` 里 `L1220 tip = regenerateGenerated(baseSha, tip)` **在 `readTip`（构建+读数）之前**，且 `L1328-1331` 明说宿主那步**不在构建后重跑** ⇒ **批内不存在"构建后重生成页面"的路径**。

**为什么"先手工建一次再起批"救不了**：宿主判据是 `find src include modules … -newer "$art_bin"`（`camel-remote.ps1` L3860-3866）⇒ 比的是**合并树上源文件的 mtime**，而批的合并动作**必然重写**这些文件 ⇒ 它们的 mtime 永远是"批开始的那一刻"，**永远比先建的二进制新**。

**两条"能过闸但都该拒绝"的路**：`-AllowStale` 会让这一步**用旧二进制生成页面**（`CAMEL_GATE_STALE_ALLOWED` 写进读数，正是本条红的成因）；`touch -d` 改源文件 mtime 到二进制之前是**伪造时间戳骗闸**。**两条都不许**。

**已修（2026-12-01 晚，冻结前）**：`scripts/merge-batch.mjs` 现在按"**这批是否改了构建输入**"决定宿主生成步带不带 `-NoBuild`——`BUILD_INPUTS = ['src','stdlib','third_party','cmake','CMakeLists.txt','conanfile.txt']`，`git diff --name-only <base> <tip> -- <这些路径>` **非空 ⇒ 不带 `-NoBuild`**（那一步自己建它要用的 install），**为空 ⇒ 逐字不变**。两向读数：代码车 `lane/pass-as-function-census-value` 打 `the batch changes 2 path(s) the build reads … so this run builds the install it generates with`、`took 23.6 s`、`camel-built` 与 `camel-read` 两个记录都写下；读数车打 `with the install this tree was built for (-NoBuild)`、`took 8.4 s`（不建）、`builds` 数不变。⇒ **冻结夜若有代码车，走标准批即可，不必手工绕过。**
**已验证（同日 `bc8327cf81`）**：`lane/pass-as-function-census-value`（改 `tiles.cml` + `census.cpp`）作为**新工具的第一个真用户**走标准批落尖——`merged 1`、`builds 1`（22.8 s）、`reading 13 plan(s) 0 red 0 new`、宿主打 `the batch changes 2 path(s) the build reads (src/stdlib/tiles.cml, src/…` + `took 23.5 s`，`camel-built`/`camel-read` 两个记录都在。⇒ 这条缺口**已在冻结前闭环**，不是"冻结后第一辆"。

**对冻结夜的含义**
- 冻结夜的读数车（计划/用例车）**不受影响**——它们 `builds 0`；
- **凡改 `src/` 或 `stdlib/` 的车，一律按"冻结后第一辆"排队**（现在有 `lane/pass-as-function-census-value`、`lane/opt-inline-vjp-tag`）；
- 论文里**不出现依赖这一格的数**（`tiles` 的 `census` 是报告遍，论文没有数靠它）；
- 工具怎么修（挪到 `readTip` 之后 / 按构建输入判断去掉 `-NoBuild` / 让 `-Generate` 自己先建）**归决策者**，协调者不代改。

**第二份读数（起跑点 `42997d7ff2`，`task-652` 第二次；与上一份逐名相同）**：`[SUMMARY] total: 16302, pass: 16106, fail: 23, skip: 136, known failures: 37, killed by a signal: 2`、`RUN_EXIT=1`；`[provenance] tip 42997d7ff2… | binary built 2026-12-01T11:00:42+08:00 | sha256 e40143eedaf4 | tier all | jobs 6`；`[TREE] clean: 0 before, 0 after, 1087 directories watched`；total 993 s（plan 972.5 s）。口径自证同前：`notSelected = []`、`backendsRead` **12 个**。**与上一份 `dd4684784e` 逐名比 `appeared = 0 / gone = 0`**（23 条红一字不差，只有耗时不同）⇒ 中间那 25 笔没有改动红集。对全量红表 `2026-12-01-daily-all-126f9065f2-reds.tsv`（43 行）仍 **new=0 / fixed=20**。跑完时尖又走了 13 笔，其中 `git diff --stat 42997d7ff2 bdfecaf3c5 -- test/plans test/cases` **为空**（语料未变）⇒ 两份可比。

### 6.2b 批 A 已真跑（2026-12-01，`task-657`，起跑点 `93d1cd4103`）：六条相符、三条须改数、一条不同树

**结论**：A1/A3/A4/A5/A6/A8/A9 **相符可写**；**A2 求导 36,175**（页 36,168）与 **ONNX 15,837**（页 15,822）**行数已漂移**；**A7 `feat/linear` 是 `total: 607, pass: 299, fail: 0, skip: 308`，页的 321 不成立**；**A10 本尖 1286**（页 1282/1295 是两棵旧树）。**A2 的规则条数 `77` 与 `37+6` 无可复现表达式 ⇒ 删格或补路径**。逐条明细见 `2026-12-01-paper-numbers-copyable.cn.md` 的「批 A 实测结果」。
**冻结夜要做的**：这十条在**冻结提交**上再跑一次（命令与判据已在 §6.1），行数类的三条（36,175 / 15,837 / 1286）**必须重算**——它们是"随语料走"的数，不是常数。

### 冻结夜彩排（2026-12-01，树 `87028974c8`）

**同一套表达式、同一台构建机，对论文头条数逐条重跑。结论：与本页 §批 A 的判定一致，另发现一处新漂移。**

| 数字 | 论文/页里的值 | 本次读数（`87028974c8`） | 差 |
|---|---|---|---|
| 求导 文件/行 | 39 / 36,175 | **39 / 36,175**（子树 10 / 6,456） | 0 |
| ONNX 文件/行 | 22 / 15,837 | **22 / 15,837** | 0 |
| `feat/linear` | 321 | **`total: 607, pass: 299, fail: 0, skip: 308`** | **321 不成立**（与 `93d1cd4103` 那次完全同数 ⇒ 不是今天漂的） |
| drop rule `transpose` / `jvp+transpose` / `rules.cml` | 77 / 203 / 37 | **77 / 126+77=203 / 37** | 0 |
| drop rule `+6` | 6 | **跑不出来**：按同一表达式在 `laws.cml` / `opt.cml` / `rewrite.cml` 三处都是 0 | **缺定义**（页面没给 6 条清单） |
| `git grep -ci 'ssa' -- src` | 1286 | **1286**（253 个文件逐文件求和） | 0 |
| ONNX 注册表 `add("` | 77（`3d2cd2625a`） | **80** | **+3（新漂移）** |

**可复现性判定**
- **只在语料变时才漂**：`36,175` / `15,837` / `1,286` 与 `93d1cd4103` 逐位相同（两棵树之间的 `src/stdlib` 语料没动）⇒ 冻结尖若再落 `src/stdlib` 改动，这三个数**会一起漂**，冻结夜必须重算、不许照抄。
- **本来就对不上**：`feat/linear 321`（既不是 `total` 也不是 `pass`）⇒ 论文这一格必须改数或改口径并写明是哪一列。
- **今天已漂**：`add("` **77 → 80**（+3）。这条今天就该改。
- **缺定义**：`+6`（`laws.cml` 里 18 行匹配 "rule" 的全是注释与函数名，没有任何 `rule` 声明）。

**命令原文**（每条都在页 §A 的同一处，未加参数）：求导/ONNX/vmap/饱和 = `git ls-files -- src/stdlib/…` + 逐文件 `(Get-Content -LiteralPath <f> | Measure-Object).Count`；规则 = `Select-String '^\s*(export\s+)?rule\s'`；注册表 = `Select-String 'add\("([^"]+)"' src/stdlib/onnx/lowering.cpp`；`feat/linear` = `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans/feat/linear`。`[provenance] tip 87028974c8… | binary built 2026-12-01T12:40:13 | sha256 038471662a19`。

### 论文三处改数（决策者 `D-1201-082 ③` 已定，照此改）

1. `feat/linear`：**写 `607 total / 299 pass / 308 skip`**，`321` 撤掉（它是旧口径，两次读数都给不出 321）。
2. **ONNX 注册表 `add("`：现在就是 `80`**（`77` 是 `3d2cd2625a` 上的旧值，今天已漂 +3）。
3. **drop rule 去掉 `+6`，只写 `37`**（`+6` 没有可复现定义：`laws.cml`/`opt.cml`/`rewrite.cml` 按同一表达式都是 0）。

### 冻结前最后五件（决策者 `D-1201-084`：由"冻结后做"改判回冻结前做）

**理由（决策者原话的要点）**：那些是他的决定，而"冻结前不动语义面"站不住——**冻结夜本来就在冻结树上重测**。prl（`D-1201-083`）优先占格，其余按此排满；**每件到 12-03 18:00 不绿就单件回退，论文写当时的实状**。

| 件 | 事项 | 做成什么样算绿 |
|---|---|---|
| ① 求导捕获变量 `SIGABRT`（`state/module.cpp(106)` `boxOf`） | `release-abort` | 按"被闭包捕获的句柄活到闭包最后一次调用"修在**内存计划一侧**；`grad_captured_var_written` 四格全过、Release 不再 abort、闭包读盒四后端各 3 次全过、`feat/autodiff` 无新红 |
| ② 求导成员读的反向按成员累加 | `autodiff` | 不为每次成员读物化整块零；`step.elementwise` 每步总分配不高于旧规则集记录值（或给出更高的原因）；梯度与中心差分照旧一致 |
| ③ `opt::fold` / `opt::cse` 一轮内不动点 + 工作列 | `refactor` | 两份实现同改；1 万节点链在预算内返回；W6 语料规范输出逐个不变；`feat/opt` 两侧比对全绿 |
| ④ Debug 三处真缺陷（#3 `Type`→`FunctionType`、#2 出错帧释放顺序、#1 AST 双亲含 41 行 `ast_hashes` 机械重录与 `data.h` 契约） | `debug-reds` | 各自那几条 Debug 红转绿；Release 快层无新红；三处独立可回退 |
| ⑤ 声明了资源的遍当值：通用遍调用入口按声明带 `uses` | `effect-declarations` | `tiles::compile` 能进 `->` 组合当值且类型里带 `uses`；`module-pass-value` 第③条转绿 |

**开工时的一条环境实况**：teammate 上限 16 已满 ⇒ 这五件复用**已交回的空闲车道**接，没有新开成员；分支与工位都按事项编号起。

**已落尖的一辆（同日）**：`lane/tools-merge-batch-check-once`（压成一笔 `c6a47a37ff`）⇒ `integration bad2e432fc → 4ec44f6d7a`；`merged 1 / builds 0`、`-NoBuild` 生成步 11.4 s exit 0、两道 `--check` 绿、逐笔 `trace` 干净。**新的推前门禁（check→regen→check on the tree to be pushed）从下一批起生效。**

**prl 两格同时动**：窗口读数（W4 配方、三条腿 × `P=1/4/8/16` × 5 次、`-Table`、`stats=true` 的 offered/taken、补 `bytecode=false` 档）与代码面定位（默认路径链条、4.3.3 分界提交、"绕过还是退化"的判定、修法候选须说明不放大 `-t 8` 错数缺陷）。**裁 (A)**：在要量的那棵树上（当尖 `4ec44f6d7a`）建 Release 再量，不用 `a160d8b60e` 的旧产物。

## RQ3 的判读口径（2026-12-01 定，冻结夜照此写）

**不写定值。** RQ3 的桶表要连"哪次跑、语料多大、负载区间"一起写。今天这一轮（树 `87028974c8`、13:22:53 起、`-Nodes -CodeLines` 每程序四遍、load 33→87、语料 4591）：

```
identical 2455 | different 21 | refused-same-diagnostic 1942 | timeout 14 | other 159 | total 4591
graph nodes  Lang 409,958   C++ 473,469（3314 program(s) that compiled）
code lines   Lang 232,012   C++ 219,548（4591 program(s) that compiled）
```

**±2 抖动是真的**：同一棵树、同一命令、同一判据，两跑之间 **`identical` −2、`different` +2**，其余四桶一格不差（load 16→42 与 33→87）。⇒ **"分歧 N 条"是会计小幅变动的量**，冻结夜重跑允许 ±2，论文里写成"在哪一次跑上读到 N，重跑在本量级内可动"。

**对负载不敏感的桶可以当锚**：`refused-same-diagnostic`（1942 两跑同）、`timeout`（14，与页同数）、`other`（159 两跑同）。

**页上 `4433` 那张表不能引用**：语料 +158、`refused` +248、`other` −95、节点 +13.7%/+14.8%、代码行 −0.8%/−1.4%；且该树之后尖又落了 `opt`/`cse` 工作列的改动 ⇒ **RQ3 必须在冻结尖重跑**。

**`different` 的条目级名单放在冻结夜那一趟**（带 `-RecordsOut`）：只有在冻结尖上出的名单才有引用意义；今天不补跑。

## 引用要能验证（今天因此整批红过一次）

`scripts/check-doc-links.mjs` 的 `names()` 按 `::` 切分、取最后一段按词匹配 ⇒ 符号引用写成 **`file#Class::member`**，不是 `file#Class.member`。**样本程序（`benchmarks/rq3/capture/lang/*.cml`）里的引用也算引用**：写错一处，`check-doc-links --citations` 就 exit 1，**整批合并**（每棵新树的 `-AsMerge`）都做不成。冻结夜签名前先跑一次 `node scripts/check-doc-links.mjs --citations`。
