> 本页并入旧页 `baseline-74.md`（旧名保留，供检索）。

**原文页与行数**：`collab/references/baseline-reds.md`（187 行，其中正文 186 行） + `collab/baseline-74.md`（56 行，其中正文 55 行） = 243 行；本页 252 行 = 各旧页正文照搬 241 行 + 结构 11 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 基线红清单：没人认领的缺陷，不是"已知可接受"


> **读一张红表之前，先问三层：哪个尖、哪一层、哪一类红（断言 / 余量 / 环境）。三问没答完，别谈"多出来的是不是甲"。**（三条教训见下面「读数口径」一节。）

## 权威红表在哪（2026-11-30 补：这四段先看）

### ① 读数落在哪：不在仓库里，在 git common dir 的 `camel-read/`

`merge-batch` 每读一遍整层写**两个**文件：

- `<git common dir>/camel-read/<sha>`：五行文本 —— `plans=…` / `reds=…` / `baseline=…` / `tier=…` / `new=…`；
- `<git common dir>/camel-read/<sha>.summary.json`：**约 11 MB** 的逐例结果 —— `summary` 块给 `pass / fail / skip / xfail / timedOut / crashed`，`test_timings[]` 给每条用例的 `plan`、`test`、`status`（`pass` / `fail` / `skip` / `xfail`）、`cpu_ms` 等。

这两样**不进仓库**、不随提交走，所以引用它们要**连路径与 sha 一起写**（如 `camel-read/9cde503bab…`），否则下一个人只能再来问一次。`internal/collab/references/` 里没有任何红表（本目录只有 6 个 md）。

### ② 对照表是什么：`2026-11-28-promotion-90-reds.tsv` 是**上界**，不是"当前红数"

`internal/reports/2026-11-28-promotion-90-reds.tsv` 是 promotion **90** 那次量出来的红名**并集**：**129 个名字**（它的 `2026-11-28-promotion-90.record.json` 写着 `red_table_rows: 129`、`measured_tip`/`develop_after = 54039c1c0bf5`、`next_promotion_compares_against: internal/reports/2026-11-28-promotion-90-reds.tsv (129 names)`）。一行 `plan<TAB>case`，plan 写运行器原样的 id。

今天的红是它的**子集**：所以 `merge-batch` 的判词写 `reds=4` 且 `new=0`，即 **4 red, 0 not in 2026-11-28-promotion-90-reds.tsv**。**把 129 当成"当前红数"就错了一层**——它是比对的基准并集，不是读数本身。

### ③ 当前 4 条（引自 `camel-read/9cde503bab…`，本页不改它）

`<git common dir>/camel-read/9cde503babbf297897917d0b9d6e1bf46e626386` 原文五行：

```
plans=test/plans
reds=4
baseline=2026-11-28-promotion-90-reds.tsv
tier=fast
new=0
```

与它同名的 `9cde503babbf297897917d0b9d6e1bf46e626386.summary.json`（11280277 B）里，`summary` 是 **`pass 7358 / fail 4 / skip 22 / xfail 3`**，`test_timings[]` 里 `status=fail` 正好这四条：

| plan | 用例 |
|---|---|
| `stated_extents` | `stated_mean_axis_answered_by_the_engine.nvm` |
| `transforms` | `transpose_loop_escape.two_values_of_two_kinds.nvm` |
| `transforms` | `transpose_loop_escape.int_is_a_zero_tangent_space.nvm` |
| `probe.editview` | `editview.sec2_log` |

（同一份 `summary` 的 `xfail` 三条是 `modules.onnx / ort_loop_values_dynamic`、`compositions / compositions.grad_vmap_f.nvm`、`compositions / compositions.grad_vmap_f.fvm`；`skip` 22 条是各机器的 `skip_unless`。）

### ④ "快层 7387 例"是一次运行的 total，不是树的属性

那个 7387 就是上面这份 `summary` 四个桶之和：`7358 + 4 + 22 + 3 = 7387`。**总数随分档与选择变化**，抄它当"树有多少例"会误导：今晚 `feat/opt` 在三个尖上读出 **1501 / 1503 / 877**，就是现成的反例。要写例数，写"某次运行的 total"，并带上那次运行的 sha 与 `tier`。

### ⑤ 仓库里还留着哪些红表（对照用，不是当前读数）

| 表（都在 `internal/reports/`） | 行数 | 量的尖 / 性质 |
|---|---|---|
| `2026-11-29-full-layer-a8d6a3062994-reds.tsv` | 79 | 尖 `a8d6a3062994`，全层 |
| `2026-11-29-full-layer-9ac769731dc5-reds.tsv` | 68 | 尖 `9ac769731dc5`，全层 |
| `2026-11-29-position-drift-across-promotion-91.tsv` | 56 | promotion 91 前后**位移表**（不是某一尖的完整红表） |
| `2026-11-29-slow-layer-reds.tsv` / `-feat.tsv` | 13 / 138 | 慢层 |
| `2026-11-28-promotion-90-reds.tsv` | 129 个名字（表格 133 行） | 尖 `54039c1c0bf5`，promotion 90 的红名并集（见 ②） |

## 读数口径：先问三层（今晚三条实测，2026-11-30）

一张红表到手，**先答三问**：**哪个尖**（`camel-read/<sha>` 的 sha / `record.json` 的 `measured_tip`）、**哪一层**（`tier`）、**哪一类红**（断言 / 余量 / 环境）。三问没答完，别把"多出来的名字"记成回归。

### ① 点名 plan 文件会整份跑，`--tier` 不作数 —— 那是**跨层比**

实测：`test/plans/feat/parse/frontend.plan.toml` 的 `tier = "fast"`（:3），里面 `frontend.ast_record` 自己写着 `tier = "slow"`（:21）；而一次 `tier=fast` 的读数里它确实跑过并且 `pass`（`camel-read/04dc1c2b4224`，`total 10009`，`parse.frontend / frontend.ast_record`，`cpu_ms 1740`）。

判据（原文，`scripts/merge-batch.mjs:469-472`）：

> A plan file named as a target runs every case in it, whatever the tier asked for, while the table is measured on one tier. Only the cases of that tier are compared; a row that says nothing about its tier is compared, because a red that cannot be placed must not be dropped.

也就是说跨层比有两种走法：拿 fast 的读数去对 slow 的表（自己比错）；或者**那条红没有记 `tier`**（`row.tier === undefined`）——合位照样把它拿去比，于是慢层的红会被当成快层的甲。另一处同义表述见 `docs/test-plans.md`「Naming a plan **file** as the target runs all its tests, whatever `--tier` says」。

**但这两个名字不是同一类事，别混**：`frontend.ast_snapshot`（`frontend.plan.toml:36`，**没写 `tier` ⇒ 继承 `:3` 的 `fast`**）是**快层**用例；它若红、而 `2026-11-28-promotion-90-reds.tsv` 里没有它，那是「**既有红而表未列**」（那张表是 promotion 90 那次的并集，比今天旧），**不是跨层比**。跨层比只适用于 `frontend.ast_record` 这类自带 `tier = "slow"` 的用例（同一个文件里还有 `frontend.fuzz_lossless_tree`，:79）。判词要分开写：一个是**表旧了**，一个是**层错了**。

### ② "判红"不一定是"行为红"：余量规则也会判红

`test/tools/run-tests.mjs:929-941` 的 `timeoutMarginVerdict`：**`cpuMs * 4 > timeoutMs` 就红**（`TIMEOUT_MARGIN = 4`，:844），失败句是

> `used <n> ms of CPU against a <m> ms timeout, below the 4x margin: the bound is the work's own time, not a bound`

用例自己 exit 0、断言全过，照样能红。两个现成的形状：`selfchecks.golden_scope`（`tier = "slow"`，`timeout_ms = 180000`，断言 `golden-scope: … checks, 0 failed`）与 `load_class.shared_place`（断言 `load-class self-test ok`，`timeout_ms = 120000`）——它们打印的都是"全过"的话，却可能败在余量上（协调者今晚的读数：`62300 ms` 对 `180000 ms`，门槛 45000 ms）。

读法：打开 `failures[]` 先分类 —— `expected …` / `stdout does not contain` 一类是**行为红**；`used … below the 4x margin` 是**负载红**；`ENOENT`、路径不对是**环境红**。三类混在同一张 `fail` 里，不先分开就分不清谁是甲。

### ③ 一条没有位置的失败会伪装成多个红：先按环境读

一条红若是 `ENOENT … <path>`，**它的落点就是判据**：那是环境/契约问题，不是代码回归。实测的栈是 `at file:///…/internal/tools/red-table.mjs:236:10` + `statSync` —— `red-table.mjs` 在 **`:236` 先 `statSync` 那个 run 目录**（`statSync(join(root, id))`），`:238` 的 `if (!existsSync(runJson)) continue` 是"目录在、但没有 `run.json`"那条分支，**这次没轮到**。被 stat 的目录名来自**运行名**，所以这一类与 test-load 的 serve/run-name 契约同族：名字与那台机器上真有的 run 对不上，就是 `ENOENT`。看到它先核运行名与那个目录在不在，别把它记成用例的行为回归。（机制上别写成"`--tsv` 写出时抛错"：抛出发生在读入口，`--tsv` 只是走到那里的一个参数。）

（`selfchecks.red_table_context` 正是这样一条自检：`tier = "slow"`，`case = internal/tools/red-table-context.test.mjs`，断言 `red-table-context: … checks passed`。）

## 判据：层基线是 (尖, 层) 的函数

同一个用例集在两个尖上条数不同，**是基线本身不同，不是回归**。今晚的实例：`feat/opt` 在三个尖上读出 **1501 / 1503 / 877** —— 三个尖三个数，跨尖比条数只会得出假红。

所以：
1. **按名字比**（差集），不比条数；
2. **同尖对跑**：要判"新增红"，得在同一个尖上跑两层再比（本枝合并后的尖跑一遍，与同尖的基线表比）；
3. 比之前先确认两张表各自量的是哪个尖（`record.json` 的 `measured_tip` / 文件名里的尖；`camel-read/<sha>` 里的 sha 就是那次读的尖）。

口径（协调者 2026-11-27 定，`lane-editview-commit` 交回时写入）：
- 基线红 = 在某个尖端上**已经红着**的用例。它们是**没人认领的缺陷**，不是"已接受的现状"。
- 任何"新增红 0"的读数，都只在**同一个尖端**上才成立（见 `pitfalls.md`「同一个绿还必须在同一个尖端上」）。
- 本页只做分组登记，供派卡时挑；分组来自各车道的逐名读数，附 `[provenance] tip`。

## `feat/linear` 两条基线红（`[provenance] tip 41e5fcb805`，`-Tier all -Backends all`，2026-12-01 实测）

同尖对跑确认：**尖上就有、不是任何一枝引入的**。`var_pipelines` 约 90 s（`92.95 s` / `89.02 s` 两次），`backend_differential.tree` 0.7–0.9 s（`682.90 ms` / `916.56 ms` 两次）。两条都在 `test/plans/feat/linear`；`feat/trans` 122/122、`feat/para` 102 全绿，所以"`--changed` 选路把它带出来"时只看这两条即可，别把它俩记成回归。

`backend_differential.tree` 尤其要在改 `src/stdlib/std/fvm/` 任何指令时重读一次：它比的是三个后端的结果，`LEN` 那次就是靠它先亮的（详见 `lane/jit-array-inline` 的交回）。

## `feat/opt` 9 条 —— **历史读数，不是今天的基线**（`[provenance] tip d41b67101f` 内容对照，`371f202832` 上逐名相同）

| 组 | 用例 |
|---|---|
| 该做而拒了（3） | `loop_wait_after_inline.non_contiguous_loop.refused`、`loop_wait_after_inline.two_loops_interleaved.refused`、`commit_refusal.loop_body_read` |
| 顺序/纯度（1） | `order_edge_on_a_pure_node_is_refused` |
| 常量折叠诊断（1） | `fold_cast.failing_fails_at_run_time` |
| writing/fusion（2） | `opt.writings.greedy_fusion_reads_no_writing`、`opt.writings.two_effects_wall_clock` |
| 环境/数据（2） | `progen_seed_4`、`nn.mnist` —— **这两条要单独确认原因，不许默认忽略** |

## `feat/compile` 16 条 —— **历史读数，不是今天的基线**（同上两个尖端，逐名相同，`known failures: 3`）

| 组 | 用例 |
|---|---|
| `sync.*`（4） | 一组四条 |
| 单条（4） | `passes_never_run_json`、`stream.interval_loop_not_materialised`、`region_roots.writing_freedom_of_two_writes`、`cml_var_holding_a_lambda` |
| `transpose` 族（8，全 `.nvm`） | `transpose_loop_escape.*` 六条 + `transpose_runs_a_loop_rounds_backwards.nvm` + `stated_mean_axis_answered_by_the_engine.nvm` |

注：`transpose` 那 8 条即 `task-325`（C4 挡路的那条）要处理的对象。

## 慢层四条基线红（`[provenance] tip a238be3135`，`-Tier all`，2026-12-01 实测）

**这四条是慢层（`tier = "slow"`）的基线红，不是任何一枝引入的。** 快层**按设计看不到**它们：`tier=fast`
的选择根本不运行 `tier = "slow"` 的用例，所以 promotion 的 `no new red` 与它们同时红着并不矛盾 ——
**不要再在快层读数里找这四条的影子**；要判它们，按本页上面的三层口径在同一个尖上用 `-Tier all` 读。

读法：`camel-remote.ps1 -Path <seat> -Tier all -Plan <plan>`（用例本身快，`fixes_apply` 约 1 s，
`progen_check` 60–165 s；慢层用例在 `camel-remote` 默认的 `fast` 档下会被判成
`this run selected no test at all`，那不是红）。

| plan | 用例 | 尖上的失败句（原文） | 转红的点 / 归属 |
|---|---|---|---|
| `feat/compile` | `catalog.coverage_zero` | `diagnostics coverage: 1 problem(s); the registry declares 341 code(s), the tests cite 334 name(s) and 22 number(s)` + `- 0x030000D2 SemanticDiag::CaptureAfterRecursiveCall is declared and no test mentions it` | `a160d8b60e`（02:08）**绿**；`9c5839bf52`（02:20，合 `lane/editview-p3-m1`）起红，当时是 `RuntimeDiag::DeclaredSignatureMismatch` / `RuntimeDiag::DeclaredEffectExceeded` 两条无测试；那两条后来补上，今天只剩 `CaptureAfterRecursiveCall` 一条，它失去唯一断言是 `b59dcd8fea`（删了 `compile.module_load/load.recursive_late_var`） |
| `feat/compile` | `catalog.pinned_coverage` | `diagnostic codes a case asserts by code: 320 of 341 (3 named exception(s), 18 with no assertion)` | 门槛是 `scripts/diagnostics-catalog.mjs:1503` 的 `PINNED_COVERAGE_RECORDED = 16`，`:1544` 的 `missing.length > 16` 判红。`e34d40b718`（11-30 22:56）是 **16（绿）**；`188595dd8e`（23:00）加入 `RuntimeDiag::JitExecHasNoKernel` 无断言 ⇒ 17（该 code 后来补上）；`b59dcd8fea`（06:30）让 `SemanticDiag::CaptureAfterRecursiveCall` 与 `SemanticDiag::IgnoredSideEffect` 同时失去唯一断言 ⇒ 18 |
| `feat/compile` | `fixes_apply` | `FAIL leading-zero-09: the text format names the fix in a help: line` 与 `FAIL every code marked 'edit' has a case that produces a fix and removes the diagnostic (16 code(s)): no case proves: SemanticDiag::EditBlockTypeNotAFunction, SemanticDiag::TopLevelVarMutable` | 文本格式那条是**慢性红**：`d86ae11d6e9c`（11-28 21:13）与 `7f5445f9f1d0`（11-30 14:59）上已经是这条失败 —— JSON 的 `data.fixes` 在（"applying it removes the diagnostic" 过），只有 `--diag-format text` 不出 `help:` 行。两个 `edit` code 无 `expectFix` 是今天两笔：`4541384f36`（05:43，`SemanticDiag::EditBlockTypeNotAFunction` 0x000225）与 `b59dcd8fea`（06:30，`SemanticDiag::TopLevelVarMutable` 0x000224，registry 第 710 / 712 行把两行标成 `edit`） |
| `feat/opt` | `progen_check` | `17 wrong`（25 programs × 41 pipelines = 1025 cells），每一格同一类：`REFUSED_UNLOCATED: Pass 'std::opt' failed with an internal error: Runtime graph 'w34$spec19' breaks its edge invariants (1 violation(s)):` + `graph 'w34$spec19' node 3 (10): passes a string as ordinary argument 0 of 'r1$spec40', which takes a int.` | **真缺陷、≥3 天**：`d86ae11d6e9c`（11-28 21:13）读 **35 wrong**，`7f5445f9f1d0`（11-30 14:59）、`e34d40b718`、`10c6195f4ff0`（promotion-110 尖）、今天全是 17 wrong。`std::opt` 造出 `string→int` 的调用边，被 `src/kernel/runtime/graph_edges.cpp:1061`（`checkCall`）的不变量挡下并当成 pass 的内部错误 |

注：`catalog.*` 与 `progen_check` 的失败**条数会随代码变动**（`progen_check` 从 35 → 17，`pinned_coverage`
从 16 → 17 → 18），所以判它们要比**名字与那句失败**，不比条数；上表的条数是 `a238be3135` 这一个尖的读数。

## 命名口径

红表里写 `poison:<plan>:<case>`，磁盘上的用例名是 `poison_<plan>_<case>`。**条数对不上时先核这两套写法，别先怀疑回归。**
## 临时口径：`attempt.depth*.prl` / `attempt.compiled.prl` 的 SIGSEGV 间歇（2026-11-30 19:35，决策者 `D-1130-309` 定）

- **写法定死了：`SIGSEGV 间歇，归 prl-handoff`**。**不是** accepted、**不进**已接受现状。
- **到期**：`prl-handoff` 那一车落进 integration 起，**这条临时口径立刻撤销**；撤销后若再出现，按新红处理。
- 读数（`lane-backend-speed`，构建机 `-Plan test/plans/feat/consistency/attempt.plan.toml -Backends all -Tier all -Jobs 8`）：
  - `1ad9196154` **单独** 4 次：`attempt.depth.prl` SIGSEGV(rc=139)／绿／`attempt.depth.limit.prl` SIGSEGV／绿 ⇒ **1/4**
  - `1ad9196154` + `lane/iv-block-commit@68178d9c7c` 4 次：绿／绿／`attempt.depth.limit.prl` SIGSEGV／`attempt.compiled.prl` 红 ⇒ **2/4**（与单独档统计上分不开 ⇒ **`iv-block` 洗清**）
  - 崩点都在 128–135 ms、`stdout` 只到第 1 行；**诊断构建（`CAMEL_STACK_TRACE=ON`）4/4 全绿** ⇒ 时序一挪就不崩 ⇒ 判为**线程间数据竞争**，栈不可靠。
- **正在查**：`-fsanitize=thread` 独立构建（`lane-backend-speed`，决策者 `D-1130-309` ②）+ `ef38147064` 前后的二分（是否由 `16bf483346` 的 fork 记账三处修引入）。
- **处置**：出现即"记 flaky + 重跑那一页"（连崩两次才报），**不 revert、不判某辆车的新红**；晋级整层读到同样处理。

## 只在 `all`（slow）层可见的四条红：不是任何一辆车引入的（2026-12-01，`seat-merge-2` 二分，尖 `a238be3135`）

fast 层**按设计永远看不到**这四条 ⇒ 晋级 106–110 的"无新红"与它们同时成立，不矛盾；**下次看到它们不要二分到最近一天的车**。

| 红 | 首次出现 | 根因 | 归属 |
| --- | --- | --- | --- |
| `catalog.coverage_zero` | 现在只剩 `SemanticDiag::CaptureAfterRecursiveCall` 无测试 | 它唯一引用它的用例 `compile.module_load/load.recursive_late_var` 被 `b59dcd8fea`（12-01 06:30）删掉 | **测试侧补断言**（`lane-misc`） |
| `catalog.pinned_coverage` | 底线 `PINNED_COVERAGE_RECORDED = 16`（`scripts/diagnostics-catalog.mjs:1503`），`188595dd8e`（11-30 23:00）由 16 越到 17，现 18 | 超出的两个 = `CaptureAfterRecursiveCall` + `SemanticDiag::IgnoredSideEffect`，都因 `b59dcd8fea` 删掉唯一断言（后者在 `linear.captured_writes/captured_write_graph.warnings` 里） | 同上 |
| `fixes_apply` | `TopLevelVarMutable`（`b59dcd8fea`）、`EditBlockTypeNotAFunction`（`4541384f36`，12-01 05:43）无 `expectFix`；`leading-zero-09` 的文本格式 `help:` 行缺失是**慢性红**（11-28 21:13 就有） | 前者测试缺、后者文本渲染缺（JSON 里有） | **测试侧补**（`lane-misc`）；文本那条只记录 |
| `progen_check`（17 wrong / 1025 格） | **≥3 天**：`10c6195f4f`、`e34d40b718`、`9509834e75e7` 同为 17；`d86ae11d6e9c`（11-28）是 35 | `std::opt` 造出 `string→int` 的调用边（`Runtime graph 'w34$specNN' breaks its edge invariants … passes a string as ordinary argument 0 of 'r1$specMM', which takes a int`） | **真缺陷**，优化器车道（与 `a3` 的 `PassEffectOrder` 同族） |

- 两条处置已定：`catalog` 两条**补断言、不退役注册表行**（退役是决策者的决定）；`progen_check` **不 revert 任何近一天的提交**（已证 `git revert -m 1` 表达不了；涉事提交都不是合并）。
- **元层**："慢层要有自己的红集（或周期性整层晋级步）"，否则这四条会一直无声累积 —— 归决策者，已报。

## 更正（2026-12-01 17:1x，覆盖上面两处关于 `fixes_apply` 的写法）

**`fixes_apply` 的 `leading-zero-09` 不是"慢性渲染缺"，是"用例读错了流"——一行测试侧缺陷，已定修。**

- 宿主上直接跑（同一构建 `revision d86ae11d6e9c`、`builtAt` 宿主 16:49:46、`dirty false`）：`camel test/cases/compile/diag_fixes/leading_zero_09.cml --diag-format text --color never` 输出**第 7 行就是** `help: write the number without its leading zero`，**整行不换行**（`COLUMNS=30` 亦然）。
- **分流跑**：`2>/dev/null`（stdout）**一行都没有**；`2>&1 >/dev/null`（stderr）**就是那 12 行**。
- 于是 `test/cases/compile/diag_fixes/proof.mjs:191` 的 `const lines = shown.stdout.split('\n')` **永远拿空串** ⇒ 12+ 条 `the text format names the fix in a help: line` 一直在判红（`missing-comma`、`missing-then`、`extra-semicolon`、`stray-closer`、`missing-paren`、`missing-token`、`unclosed-string`、`illegal-character`、`comparison-needs-space`、`angle-close-after-space`、`line-starts-with-operator`、`unterminated-comment` 等）；**计划日志里只看到 `leading-zero-09` 一条，是因为运行器把 stdout 尾部截断了**。
- 修法：`const lines = (shown.stdout + shown.stderr).split('\n')`。宿主已验证：**改前 15 checks failed → 改后 1**（只剩两个缺 `expectFix` 的 code）。归 `lane-misc`，与两个 `expectFix` 同一笔。
- **教训**：读数说"只在某一条上红"时，先核**这一条读的是哪个流**，以及**日志有没有被截断**——两样都能把 12 条红伪装成 1 条。

## 基线 74：73 表 141 名 —— 旧页 `collab/baseline-74.md`（56 行，下文原文照搬）
某一次晋级当时对的是哪张表、怎么读、哪一条要特别读；红表本身的读法在本页前面的几节。


**74 的基线 = 73 表 141 名。** 73 已放行（`develop` 由 `0967afd6159a` 快进到 `cca900c61189`），所以下一轮晋级（74）逐名对它比；比较方式是 `plan_id` + 用例名，逐名，不拿总数相减。甲/乙/丙 三个词的定义在 `coordinator.md`「基线口径」一节，本页只管"哪张表、怎么读、哪一条要特别读"。

## 是哪一张表

| 项 | 值 |
|---|---|
| 红表 | `internal/reports/2026-11-28-promotion-73-reds.tsv` |
| 行数 | **141**（两列：`plan_id`，然后是用例名；按 runner 写 `test_timings[]` 的原样，两侧 trimmed） |
| 计划数 | **40** 个 `plan_id`（同一张表里既有带点的计划 id，也有 `examples`、`transforms`、`stated_extents` 这类裸名） |
| 所测 tip | `cca900c6118944e569789671f12a86703ea88afc` |
| binary | built `2026-11-28T11:37:45+08:00`，`tier fast`、`jobs 2`，起跑 load 1m 48.30 |
| 那一层的读数 | `total 9919 / pass 9718 / fail 141 / skip 27 / known 33 / timedOut 0 / rerun 0` |
| 与上一张比（72 表 141 名） | **甲 ∅ / 乙 ∅ / 丙 141** —— 逐名是**同一个集合**（record 的 `arithmetic`："the two sets are the same set name for name"） |
| 放行 | `develop` 快进 `0967afd6159a → cca900c61189`，35 笔进 develop、其中 5 笔碰 `src/` |
| record | `internal/reports/2026-11-28-promotion-73.record.json`（`red_table_rows` 与 `next_promotion_compares_against` 都指向这张表） |

两条容易读错的附注，都是 record 的原话：

- **pass 比 72 多 1、skip 少 1，与红集无关**：`gpu.profile | device_region.nvm` 由 skip 变 pass，其余条目状态未变（`comparison.notes` 第一句）。⇒ 这两个数不是"修好了两条"，也不是"少了一条红"。
- **这张表不覆盖它读数期间到达的那批**：`landing_tip` 写明读数期间到了 30 笔、其中 25 笔碰 build 路径（5 个 merge：`lane/call-candidates`、`lane/std-run`、`wip/selfchecks-flaky`、`wip/baseline-73`，以及 `bd6d6d7de20a` 上那批），**这层一个都不覆盖**；也不覆盖 `argp d3287fd4f4` 与 `tensor-pow-law a8925c2cd2`（不在被量的 tip 的祖先里）。⇒ 别把它读成"那批合完以后的红集"。

## 怎么用它

- **甲/乙/丙 只用 `coordinator.md` 的定义**：甲 = 旧表无、新表有；乙 = 旧表有、新表无；丙 = 两边都有。写"甲"时逐个名字先去**旧表**里查一遍。
- **别名当同一计划读**：`transforms` ↔ `compile.transforms`、`stated_extents` ↔ `compile.stated_extents`（73 的 record 的 `comparison.method` 里写明；并注明这张表写的是裸名，所以别名在这一对表之间是**空操作**）。
- **表里的名字不是"绿"，是"这张表量的那一刻不红"**。要断言某条绿，得在同一 tip 上跑那一条；要断言它没变，得拿同一 tip 的两张表比。
- **跨 tip 的两张表不能直接逐名比**：先当"base 的差"处理（`references/pitfalls.md`「同一个"绿"还必须在同一个尖端上」）。
- **引用写法**：交回里写"对 73 表 141 名（`2026-11-28-promotion-73-reds.tsv`，tip `cca900c611`）"，不要写"对上一版"。

## 逐名比时最容易漏的一处：属主列写裸名

表的属主列（`plan_id`）有两族写的是**裸名**，而计划文件在 `test/plans/feat/compile/`：

| 表里写的 | 行数 | 计划文件 | 按目录拼的写法 |
|---|---|---|---|
| `transforms` | **8** | `test/plans/feat/compile/transforms.plan.toml` | `compile.transforms` |
| `stated_extents` | **1** | `test/plans/feat/compile/stated_extents.plan.toml` | `compile.stated_extents` |

- 66–73 这几张表**都**写裸名（逐张核过：`transforms` 各 8 行、`stated_extents` 各 1 行；`compile.transforms` / `compile.stated_extents` 在表里 **0 行**）。73 的 record 明说这张表 "writes the bare names transforms (8 rows) and stated_extents (1 row), the same spelling the seventy-second table holds"；merge 位的逐名比较把两种写法当**同一计划**（`comparison.method`）。
- ⇒ 按 `^(compile\.|modules\.)` 之类**前缀过滤属主列**，会**正好漏掉这 9 行**，分母少 9。
- **实例（今天真发生）**：`task-404` 换底后把本层目录内的表行数算成 **31**、实际 **40** —— 31 = `compile.*` 4 行 + `modules.*` 27 行；40 = 31 + 那 9 行裸名。于是写出"31/31 仍红"这种**既对又误导**的话（它自己的 `甲 0` 与"40 条全在表里"本来就互证分母是 40）。
- **判法**：先按"本层跑到的目录"取表行数，**再套别名**，然后只问一句"这些行是不是全部仍红"——**不去数未跑目录**（数了就会把"没跑"读成"转绿"）。

## 71→72 的那条"乙"：73 表里仍是绿的，按过渡重钉读，不是修复

`modules.onnx.export_loop_carried_array_field` 是 71 表里有、72 表里没有的那一条；**73 表里仍然没有**（record 的 `comparison.notes`："export_loop_carried_array_field stayed green, so the seventy-second reading's one green was not a one-off"）。它**不是被修好的**：

- 它断言的前提已被撤回。`D-1128-39` 推翻"ONNX 侧无法携带变化形状"的结论：ONNX 的 `Loop` **可以**携带 sequence（`SequenceEmpty`/`SequenceInsert`/`SequenceAt`/`ConcatFromSequence`）或长度逐轮变化的张量 + `Concat`；"scan 输出形状固定"只约束 scan 输出，**不约束携带量**。所以 "a Loop carries a state whose shape is the same on every round" 不再是事实；这个导出器**还不会**把收集循环降成序列，那是实现缺口，`task-383` 在补。
- 它离开红表是因为**位置被改钉**：`ba4d1ec233`（`onnx tests: the carried-array refusal's column follows the call it now names`）只改了一行 —— `expect_diagnostic_column = 81` → `9`，把早已存在的拒绝钉到新的调用位置（`walk(x, { xs: [0], k: 0 })`，行 22 列 9）。消息、诊断名、code、"不写模型文件"全未改。
- 而 `verify_script` 断言的句子仍是那句已撤回的前提（`test/plans/feat/modules/onnx.plan.toml` 的 `export_loop_carried_array_field` 条目，verify 里那句"…and a Loop carries a state whose shape is the same on every round"）。按 `D-1128-52`：这条要改成正向用例（导出成功、模型里有 `Loop` 且携带量是 `sequence` 或长度逐轮变化的张量、ORT 与 `nvm` 逐值相同），**降级落地前照旧红**；改它的是 `task-383` 那条车道。

⇒ 引用 72 表/73 表时：**不许**把这条写成"修复"。写法只有两种 —— "过渡（钉位置 / 钉文本，前提待撤回方向落地）"或"仍红"。它在口径上算 `乙`（72 那次的口径），但**这个乙不代表缺陷少了一条**：`72.record.json` 的 `comparison.notes` 写成 "the loop-tape-values work `ba4d1ec233` is what repaired it"，那句话在这个前提下要按过渡读；73 表里它继续绿，同样按过渡读。

> 本页由上一轮同一位置的那张 73 基线页改名而来（`git log --follow` 可追到改名前的最后版本）；更早几轮的逐项事实留在 `internal/reports/` 的 record 里。这里只保留"今天拿哪张表"以及那条要特别读的用例。

