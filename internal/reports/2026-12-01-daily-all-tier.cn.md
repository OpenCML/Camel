> 来源：合并位在构建机上跑的全量层（`--tier all`），原文页由协调者从 `Camel-wt\_logs\` 取来落在此处；增量红按"对上一份全量读数逐名比、新出现的才算甲"的规矩算。
# 全量层 35 小时后的第一次：45 条红里 11 条是同一处 `replace`

2026-12-01 · 尖 `96db47a27a26` · `--tier all` · 构建机 `merge-seat-1`

## 读数

| 项 | 原文 |
|---|---|
| 汇总 | `[SUMMARY] total: 16511, pass: 16263, fail: 45, skip: 166, known failures: 37, killed by a signal: 2` |
| 窗口 | 起 `2026-12-01 15:45:58`，止 `2026-12-01 16:02:19`（`plan 957.0 s`，整次 `total 978 s`） |
| 跑前 load | `23.61 24.25 28.23 (1m/5m/15m)` |
| 跑后 load | `47.18 39.80 34.47 (1m/5m/15m)` |
| 环境判词 | `[load] WARNING: 1m load 23.61 > 8 -- readings taken now are not comparable to quiet-host readings` |
| 宿主机叠跑 | `overlapping start [112176-…:plan, 118204-…:plan, 124436-…:plan, 125476-…:plan] end [124436-…:plan, 125476-…:plan]` —— 起跑时另有 4 个 plan 作业在跑，结束时还剩 2 个（其中一个从 13:56 起） |
| 工作树 | `[TREE] clean: … 0 before, 0 after, 1090 directories watched`；另有 225 条 `.partial` 路径在跑动中出现又消失（729.9 s 时，8 个用例在跑） |

所以这一份**条数与名字可用，时长不可当安静机读数**（load 23→47，且与另外两个 plan 作业叠跑）。

## 增量红：相对 10:38 那份全量（`2026-12-01-daily-all-126f9065f2-reds.tsv`，43 行）

按名字取差集：**新增 22 条、本次未现 20 条**（老红 23 条两边都在）。新增的 22 条：

| 组 | 用例 | 判 |
|---|---|---|
| cse（11） | `camel_passes.cse_written_variable.by_camel`、`…program_still_runs.{nvm,fvm,jit,prl}`、`camel_passes.cse.after_inline.{by_camel,by_camel_jgir,reaches_the_shape}`、`…still_runs.{nvm,fvm,jit}` | **甲，已复现** |
| AST 记录（2） | `frontend.ast_record`、`frontend.ast_snapshot` | **金行缺一行**，见下 |
| 同源待确认（6） | `figure1_pipeline.{cse,algebra,algebra.by_cpp_inline,algebra.by_camel_inline}`、`loop_collect_copy.{fvm_and_full_pipeline,two_loops_lang_cse}` | 可疑同源 CSE |
| 待二分（3） | `docs.links.questions_index`、`commit_checks.camel_pass_is_asked_when_the_build_asks`、`poison_prl` | 见下 |

本次未现的 20 条（上一份红、这次绿）：`agree_with_fvm`、`budget.spent_is_not_a_fixpoint`、`docs.snippets_compile`、`gate.conformance_matrix`、`gir_prints_one_hash`、`inline_keeps_stdout.drop.nvm`、`pass_export_equals_export_model`、`pass_written.inventory.nvm`、`perf_fib_smoke.opt{,_twice}.{fvm,jit}`（4）、`plan_launch.probe_and_selection`、`registry.{signatures_match,result_types_match,parameter_types_match}`、`resnetbn_train_step_export`、`runner.tier_declared_against_started`、`step.{count,elementwise}`。它们与"叠跑/负载/选择"三类都相容，**没有一条是这棵树修好的证据**。

## 一、真甲：11 条 cse 是同一处 `replace`（已在尖上复现）

在尖 `96db47a27a26` 上单独重跑 `test/plans/feat/opt/camel_passes.plan.toml`（`-Tier all -Backends all -Jobs 4`，构建 15.0 s）：

```
[FAIL] camel_passes.cse_written_variable.by_camel            138.87 ms
[FAIL] camel_passes.cse_written_variable.program_still_runs.nvm 147.31 ms
…（同族共 11 条）
[SUMMARY] total: 55, pass: 44, fail: 11
[stderr] (opt)…/out/latest/stdlib/opt.cml:266:13: [Error]: Invalid argument of 'graph.replace':
         the node anchors its graph and hands out no one value to point at
[INFO] expected exit 0, got exit 1
[INFO] differential field mismatch: exit_code / stdout_normalized
```

同一计划里 `camel_passes.cse.after_inline.by_cpp` / `by_cpp_jgir` **全绿**（C++ 侧 CSE 没事），**只有 `by_camel` 红** ⇒ 红在 Camel 侧的 `opt::cse`，也就是 `src/stdlib/opt.cml` 那次重写。

- 落点：`src/stdlib/opt.cml:266`，`func apply_plan(g, plan)` 里 `replace(ns[i], ns[to ?? i])`；
- 形状：图里那个**锚定整张图、不交出单个值**的节点（图的 exit / 输出值）也在 `keep` 里，于是被拿去 `replace`；语言侧拒绝，抛 `Invalid argument of 'graph.replace'`；
- 同一文件 `:382` 的注释自己写着 "`replace` refuses a node that anchors its graph" —— **作者知道这条限制，`apply_plan` 没照它做**；
- 引入面：`opt.cml` 在 10:38 那份全量里没红过，此后只有 `opt-cse-map` 这一车改过它（`e9d4e4e5ad` → 尖 `9520fcadd7`，`+173/−79`）。

**给车道的判据**：修 `apply_plan`（跳过锚定图的节点，或在算计划时就不把这类节点放进 `keep`），并补一条用例把"图 exit 在 keep 里"这种形状钉住；不要改期望、不要动 `known_fail`。

## 二、AST 记录两条：缺的是新用例那一行（已修）

`test/plans/feat/parse/golden/ast_hashes.txt` 里没有 `benchmarks/parallel/cases/merge_sort_blocks_timed.cml` 这一行（`frontend.ast_record` 与 `frontend.ast_snapshot` 都读它）—— 而 `merge_sort_blocks_timed.cml` 是 `c2ba8bc44b` 那车新带进来的用例。

**这辆补金行的车在本次全量之后已经落了**（`lane/ast-record-tip @ 9392cff441` → 尖 `30b6aa861f92`，`1 plan, 0 red, 0 new`）⇒ 这两条按"表对齐尖"解释，下一次全量应当消失。

## 三、可疑同源：figure1 / loop_collect 共 6 条

`figure1_pipeline.{cse,algebra,algebra.by_cpp_inline,algebra.by_camel_inline}` 与 `loop_collect_copy.{fvm_and_full_pipeline,two_loops_lang_cse}` 都是"跑 cse/inline 之后看形状"的用例，而 `loop_collect_copy.two_loops_lang_cse` 的 stderr 是 `An error value reached…`（与本页第一节同一族的失败形状）。**我没有单跑它们**，判"很可能同源、待确认"，别把它们算成第二处甲。

## 四、待二分三条

| 用例 | 原文 | 线索 |
|---|---|---|
| `poison_prl` | `[INFO] expect_stdout_exact differs: first difference at offset 2 (expected 9 chars, got 9 chars): expected "15729940\n", got "15638483\n"` | 它所在的用例与计划条目正是 `lane/debug-reds-fixes`（今日落 `d98da2bb`）改过的；期望与输出差一个数，要么是重记漏了一处，要么是负载下计数漂移 ⇒ 先在同一尖上单跑 3 次再判 |
| `docs.links.questions_index` | 待取（本次失败输出未落本地） | 文档页脚注表；今天的文档批进得多，先核是不是"页里引用了不存在的条目" |
| `commit_checks.camel_pass_is_asked_when_the_build_asks` | 待取 | 自检类；与 `selfchecks.*` 同族，先看是不是"仓库内自检读到的东西变了" |

## 结论

1. **一条真甲、11 个名字**：`opt::cse` 的 `apply_plan` 在锚定图的节点上调 `replace`；引入面是 `opt-cse-map` 那一车；**修的是实现，不是期望**。
2. **两条红是金行缺一行**，补行那车已落，下一次全量应自愈。
3. **其余 6 条同源待确认、3 条待二分**；另有 20 条上一份的红这次没出现，与叠跑/负载相容，不记为"修好"。
4. 这一份的**时长不可引**：load 23→47、起跑时 4 个作业叠跑（其中一个从 13:56 起）；下次挑窗口请先看 `[load]` 与 `overlapping start` 两行。

## 处置（协调者，2026-12-01 16:2x）

| 类 | 条数 | 怎么处置 |
|---|---|---|
| **甲：同一处 `replace`** | 11 | 归 `opt` 那条车道：`src/stdlib/opt.cml:266` 的 `apply_plan` 把锚定整张图的 exit 节点也拿去 `replace`（同文件 `:382` 的注释自己写着 `replace refuses a node that anchors its graph`）。修法 = 算计划时不放锚定节点进 `keep`（或在 `replace` 前滤掉）+ 补一条"exit 在 `keep` 里"的用例；**改实现、不改期望**；与它原本那套（`apply_plan` 只答 `Map<int,int>`）同一辆车交。**12-03 18:00 不绿单件回退。** |
| **金行** | 2 | 缺 `merge_sort_blocks_timed.cml` 那行 ⇒ `ast-record-tip @ 9392cff441` 已落（尖 `30b6aa861f92`），**已自愈**。 |
| **同源待确认** | 6 | `figure1_pipeline.*`(4) 与 `loop_collect_copy.*`(2) 都在 `opt` 侧，等上面那处修好后**在同一尖上复核**，先不单独派。 |
| **待二分** | 3 | `poison_prl`（`expected 15729940 got 15638483`，正是 `debug-reds-fixes` 改过的用例）、`docs.links.questions_index`、`commit_checks.camel_pass_is_asked_when_the_build_asks` ⇒ **先各单跑 3 次**再判"负载下计数漂移"还是真红；`poison_prl` 三次不同数即计数漂移，**记缺陷、不改期望**。 |
| **本次未现** | 20 | 上一份红、这次绿 ⇒ **不记为修好**（与叠跑/负载相容），下次全量再核。 |
| **老红** | 23 | 两边都在，不动。 |

**口径**：这次跑与另 4 个 plan 作业叠跑（`124436-…` 自 13:56、`125476-…` 自 15:39），跑后 `1m load 47.18` ⇒ **名字与条数可用，时长一律不可引**。
