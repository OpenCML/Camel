# 整棵树，一次读数：固定 sha 上的全量读（2026-11-29 17:26）

这一份把 `--tier all` 的整棵计划树在**一个固定提交**上读了一遍。它存在的理由不是"看今天多绿"，
而是**给明天的晋级一个可比点**：同一棵树、同一层、同一 `-Jobs 8`，
所以它和 `2026-11-29-full-layer-a8d6a3062994-reds.tsv`（尖 `a8d6a3062994`，16:27）**同口径**，可以逐名比。

读数挂在 **`9ac769731dc5`** 上，不是清空车队列后的尖：量的时候 `origin/integration` 已到 `444ad2d8492a`，
差的那一笔是成本红进表（`internal/reports/2026-11-28-promotion-90-reds.tsv` +1 行），不碰代码。这一点页里照实写。

## ① 五个数（层名写死：all 层）

```
[SUMMARY] total: 16 336, pass: 16 068, fail: 68, skip: 164, known failures: 36, re-run: 1, re-run passed: 0
```

- **总数 16 336**：整棵计划树 481 个计划文件声明、启动的就是这么多例（`all` 层 = fast + slow + milestone 的并集）。
- **红 68 条，落在 41 个计划里**；按层拆：**fast 9 / slow 29 / milestone 30**。
- **绿 16 068 / 跳 164 / 挂标记 36**。

★ **口径**：`all 16 336` 与 `fast 10009` **不是一个口径**，两个数不能放在一句里比。
★ **59 条红在 fast 之外**（slow 29 + milestone 30）：任何只看 fast 层的晋级表都看不见它们。

## ② 这份读数属于哪棵树（原文）

```
[provenance] tip 9ac769731dc55101761a75f9248b43c49cea8f64 | binary built 2026-11-29T17:26:04+08:00 | tree /home/zjwei/camel-work/merge-seat-2 | tier all | jobs 8
[TREE] clean: the run left nothing under the checkout (git status --porcelain -u normal: 0 before, 0 after, 1002 directories watched)
[TREE] 152 paths appeared in the checkout and were gone again by the end of the run: planted-page-2109560-e9bd7a2f.md -- first seen 94.6 s into the run, while this test was running
[load] 27.77 40.38 45.96 (1m/5m/15m) before run
[load] 36.64 42.72 47.77 (1m/5m/15m) after run
[load] WARNING: 1m load 27.77 > 8 -- readings taken now are not comparable to quiet-host readings
```

- `run.json`：`revision = 9ac769731dc55101761a75f9248b43c49cea8f64`、`tier = all`、`jobs = 8`、`targets = ["test/plans"]`、`started_at = 2026-11-29T09:26:07.839Z`、`dirty = false`。
- 用时 **2584.2 s**（17:26:07 → 18:09 前后），构建单独计时。
- `HOST_JOBS=8`、`host-tokens: running at 8 of 8 worker(s)` —— **没有被压到 1**，与 15:44 那次同宽。

★ `[load] 1m` 全程 27–38，远大于 8 ⇒ **这份读数里的秒数一律不用于比时长**，只用于"这条红是不是预算形状"。
★ `[TREE]` 那 152 条**是本套件自己种的探针**（`planted-page-*.md`、`.provenance-probe-*.tmp`），跑完就没了：**树是干净的**。

## ③ 红名单：68 条，按计划分组（每条一行首句）

完整机读表：`2026-11-29-full-layer-9ac769731dc5-reds.tsv`（68 行，`plan<TAB>case`）。下面是同一批名字，带每条的第一句（取自宿主 `fail/<plan>/<case>/meta.json` 的 `failures[0]`，必要时补 `stderr.txt` 的第一条错误）。

### compile.collections（1）

- `collfuzz.quick` [slow] — expected exit 0, got exit 1

### compile.diag_fixes（1）

- `fixes_apply` [slow] — expected exit 0, got exit 1

### compile.type_identity（1）

- `type_identity.corpus` [slow] — expected exit 0, got exit 1

### compositions（2）

- `compositions.grad_vmap_f.fvm` [fast] — expected exit 0, got exit 1 -- (grad_vmap_f)/home/zjwei/camel-work/merge-seat-2/test/cases/transforms/compositions/grad_vmap_f.cml:24:20: [Error]: An error has occurred: autodiff: cannot differentiate through this call of a function value: which function it ca
- `compositions.grad_vmap_f.nvm` [fast] — expected exit 0, got exit 1 -- (grad_vmap_f)/home/zjwei/camel-work/merge-seat-2/test/cases/transforms/compositions/grad_vmap_f.cml:24:20: [Error]: An error has occurred: autodiff: cannot differentiate through this call of a function value: which function it ca

### consistency.runner（1）

- `runner.backend_matrix` [slow] — expected exit 0, got exit 1 -- sweep source: the copy's red does not name the plan file that wrote the case (run exit 0; expected "[INFO] source plan test/tools/selftest/sweep_source/source/boom.plan.toml" under [FAIL] poison:selftest.sweep_source.source:boom,

### docs.links（1）

- `docs.snippets_compile` [slow] — expected exit 0, got exit 1

### feat.tools.exit_reporting（1）

- `runner.exit_reporting_names_the_signal` [slow] — expected exit 0, got exit 1

### gate.case_ledger（1）

- `gate.case_ledger` [slow] — expected exit 0, got exit 1 -- plan-inventory: test/plans/feat/compile/enum.plan.toml: 1 slow test(s) but the fast layer runs only its fast tests and SLOW_PLANS does not name it; those tests are UNKNOWN, not green

### gate.conformance（1）

- `gate.conformance_matrix` [slow] — expected exit 0, got exit 1

### gate.plan_inventory（1）

- `gate.plan_inventory` [slow] — expected exit 0, got exit 1 -- plan-inventory: test/plans/feat/compile/enum.plan.toml: 1 slow test(s) but the fast layer runs only its fast tests and SLOW_PLANS does not name it; those tests are UNKNOWN, not green

### linear.backend_differential（1）

- `backend_differential.tree` [slow] — expected exit 0, got exit 1 -- TypeError [ERR_INVALID_ARG_TYPE]: The "paths[1]" argument must be of type string. Received undefined

### linear.var_reference（1）

- `var_pipelines` [slow] — expected exit 0, got exit 1

### mm.gc_collections（1）

- `gc.collfuzz` [milestone] — expected exit 0, got exit 1

### mm.gc_poison_sweep（5）

- `poison:modules.rename_identity:rename.env_graph_identity` [fast] — verification exited 1
- `poison:modules.rename_identity:rename.process_graph_identity` [milestone] — verification exited 1
- `poison:modules.rules:rules.every_exported_rule_enters_the_check` [milestone] — used 307280 ms of CPU against a 1200000 ms timeout, below the 4x margin: the bound is the work's own time, not a bound (raise it with a stated reason, or make the test do less). The wall clock read 333787 ms, which on a shared host is the neighbours'
- `poison:stated_extents:stated_mean_axis_answered_by_the_engine.nvm` [milestone] — expected exit 0, got exit 1 -- ():?:?: [Error]: The value the graph 'split_of_jvp_of_through_library_backward' hands on has type 'float[...]', and the graph declares 'float'; the value is node 7. A return is a position with an expected type: what a function ha
- `poison:transforms:transpose_loop_escape.int_is_a_zero_tangent_space.nvm` [milestone] — expected exit 0, got exit 1 -- READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}

### modules.checkpoints（1）

- `native_state_checkpoints` [slow] — expected exit 0, got exit 1 -- AssertionError [ERR_ASSERTION]: { kind: IOError, message: /home/zjwei/camel-work/merge-seat-2/tmp/test/run-1855173/modules.checkpoints/native_state_checkpoints/camel-checkpoint-Rv2MzU/failure-parent/ckpt: cannot create the checkp

### modules.onnx（4）

- `export_loop_for` [slow] — expected exit 0, got exit 1 -- camel failed (sweep):
- `ort_core_slice` [slow] — expected exit 0, got exit 1
- `pass_export_equals_export_model` [slow] — expected exit 0, got exit 1 -- export_fold.cml: export_model run failed:
- `resnetbn_train_step_export` [slow] — (no fail directory was kept for this case)

### modules.rename_identity（2）

- `rename.env_graph_identity` [fast] — verification exited 1
- `rename.process_graph_identity` [fast] — verification exited 1

### modules.stdlib_registry（1）

- `registry.docs_complete` [slow] — expected exit 0, got exit 1

### opt.control（1）

- `control.pipeline_contract` [slow] — expected exit 0, got exit 1 -- raise JSONDecodeError("Extra data", s, end)

### opt.effects_kept（1）

- `pass_written.inventory.nvm` [slow] — expected exit 0, got exit 1 -- throw new Error(`camel ${file} std::opt std::jgir std::nop exited ${run.status}: ${run.stderr}`)

### opt.progen（1）

- `progen_check` [milestone] — expected exit 0, got exit 1

### perf.collections_fuzz（4）

- `collfuzz.gc` [milestone] — expected exit 0, got exit 1
- `collfuzz.gc_large` [milestone] — expected exit 0, got exit 1
- `collfuzz.large` [milestone] — expected exit 0, got exit 1
- `collfuzz.many_small` [milestone] — expected exit 0, got exit 1

### perf.fib（2）

- `inline_nvm_timeit` [milestone] — used 12.20 s of CPU against a cpu_budget_ms of 9.00 s: the test's own work grew (its wall clock read 12.27 s, which is not the bound on this host)
- `nvm_timeit` [milestone] — used 11.96 s of CPU against a cpu_budget_ms of 9.00 s: the test's own work grew (its wall clock read 12.07 s, which is not the bound on this host)

### perf.gc（6）

- `gc_live_gb.generational` [milestone] — used 10.39 s of CPU against a cpu_budget_ms of 9.00 s: the test's own work grew (its wall clock read 10.82 s, which is not the bound on this host)
- `gc_live_gb.mark_sweep` [milestone] — used 13.20 s of CPU against a cpu_budget_ms of 13.00 s: the test's own work grew (its wall clock read 13.65 s, which is not the bound on this host)
- `gc_soak_long.generational` [milestone] — used 144.94 s of CPU against a cpu_budget_ms of 70.00 s: the test's own work grew (its wall clock read 149.86 s, which is not the bound on this host)
- `gc_soak_long.mark_sweep` [milestone] — used 218.53 s of CPU against a cpu_budget_ms of 171.00 s: the test's own work grew (its wall clock read 226.12 s, which is not the bound on this host)
- `gc_timeit_cycles.generational` [milestone] — used 6.74 s of CPU against a cpu_budget_ms of 6.00 s: the test's own work grew (its wall clock read 7.07 s, which is not the bound on this host)
- `gc_timeit_cycles.mark_sweep` [milestone] — used 8.58 s of CPU against a cpu_budget_ms of 8.00 s: the test's own work grew (its wall clock read 8.94 s, which is not the bound on this host)

### perf.gc_tools（1）

- `gc_tools.gcbench_workloads` [milestone] — output contains 'FAILED'

### perf.showcase_c2_mlp_mnist（1）

- `implementations` [milestone] — expected exit 0, got exit 1 -- Verifies the allocator's heap and fails with the issues it finds.

### perf.showcase_c3_char_transformer（3）

- `grow.probe_layer_norm_float` [milestone] — stdout does not contain 'is used as a value here, but it names an operator'
- `probes` [milestone] — expected exit 0, got exit 1
- `train.stops_at_the_wall` [milestone] — stdout does not contain 'c3 config steps=2 mode=train lr=0.0020 seed=7'

### perf.showcase_d4_mcts（1）

- `small` [milestone] — used 9.38 s of CPU against a cpu_budget_ms of 6.00 s: the test's own work grew (its wall clock read 11.53 s, which is not the bound on this host)

### perf.startup（1）

- `startup.cost` [milestone] — expected exit 0, got exit 1

### perf.step_budget（1）

- `step.budget` [milestone] — expected exit 0, got exit 1 -- train_step.cml changed shape: ' if bench && i >= warmup then {\n `naive bench step=${i} ms=${elapsed * 1000.0:.6f}`->println\n }\n' not found once

### perf.step_counts（2）

- `step.count` [slow] — expected exit 0, got exit 1 -- train_step.cml changed: the timed body is not the expected one
- `step.elementwise` [slow] — expected exit 0, got exit 1

### perf.training_steps（4）

- `mlp_step.fvm` [milestone] — expected exit 0, got exit 1
- `mlp_step.nvm` [milestone] — expected exit 0, got exit 1
- `transformer_step.nvm` [milestone] — expected exit 0, got exit 1
- `transformer_step.profile` [milestone] — expected exit 0, got exit 1 -- (transformer_step)/home/zjwei/camel-work/merge-seat-2/test/cases/perf/transformer_step.cml:91:24: [Error]: No matching function found for argument types: <> ({ g1: f32[8], g2: f32[8], wq: f32[8, 8], wk: f32[8, 8], wv: f32[8, 8], 

### probe.editview（1）

- `editview.sec2_log` [fast] — expected exit 0, got exit 1 -- (sec2_log)/home/zjwei/camel-work/merge-seat-2/test/cases/probe/editview/sec2_log.cml:6:23: [Error]: No matching function found for argument types: <> (Node?, (y: float) => float uses var console, Node?). Check the number and type

### stated_extents（1）

- `stated_mean_axis_answered_by_the_engine.nvm` [fast] — expected exit 0, got exit 1 -- ():?:?: [Error]: The value the graph 'split_of_jvp_of_through_library_backward' hands on has type 'float[...]', and the graph declares 'float'; the value is node 7. A return is a position with an expected type: what a function ha

### tools.arrangeable（1）

- `facts.arrangeable_every_operator_answers` [slow] — stdout does not contain 'every node the sweep read was answered by the fact'

### tools.autodiff_migration_ledger（1）

- `tools.autodiff_migration_ledger.ratchet` [slow] — expected exit 0, got exit 1

### tools.load_class（1）

- `load_class.tree` [slow] — expected exit 0, got exit 1

### tools.member_init（1）

- `tools.member_init.sweep` [slow] — expected exit 0, got exit 1

### trans.cml（2）

- `print_and_recompile` [slow] — expected exit 0, got exit 1 -- assert original_run == printed_run, (
- `print_then_run_agrees_with_the_origin` [slow] — expected exit 0, got exit 1

### trans.cpp（2）

- `agree_with_fvm` [slow] — expected exit 0, got exit 1
- `every_fault_program_says_what_fvm_says` [slow] — expected exit 0, got exit 1

### transforms（2）

- `transpose_loop_escape.int_is_a_zero_tangent_space.nvm` [fast] — expected exit 0, got exit 1 -- READING_REFUSAL {"transform":"jvp","function":"int_escape","cause":"loop"}
- `transpose_loop_escape.two_values_of_two_kinds.nvm` [fast] — expected exit 0, got exit 1 -- (transpose_loop_escape_reads_outer)/home/zjwei/camel-work/merge-seat-2/test/cases/compile/transforms/transpose_loop_escape_reads_outer.cml:24:16: [Error]: An error has occurred: transforms: transpose has no transpose for this fun

## ④ 与上一份逐名比（同口径：all 层、`-Jobs 8`、16336 例）

上一份：`2026-11-29-full-layer-a8d6a3062994-reds.tsv`，**79 条**，尖 `a8d6a3062994`，2026-11-29 16:27，`wall 2558.8 s`。
这一份：**68 条**，尖 `9ac769731dc5`，2026-11-29 17:26，`wall 2584.2 s`。

**新增 3 条**（今天新出现在表里的，才叫"甲"）：

- `mm.gc_poison_sweep/poison:modules.rules:rules.every_exported_rule_enters_the_check` [milestone] — used 307280 ms of CPU against a 1200000 ms timeout, below the 4x margin: the bound is the work's own time, not a bound (raise it with a stated reason, or make the test do less). The wall clock read 333787 ms, which on a shared host is the neighbours'
  - **归类：COST**。`used 307280 ms of CPU against a 1200000 ms timeout, below the 4x margin`（wall 333787 ms）：**同样的成本形状** —— 它没过的是"余量"这一关，不是断言
- `perf.gc/gc_live_gb.mark_sweep` [milestone] — used 13.20 s of CPU against a cpu_budget_ms of 13.00 s: the test's own work grew (its wall clock read 13.65 s, which is not the bound on this host)
  - **归类：COST**。`cpu_budget_ms = 13.00 s`，实测 13.20 s（wall 13.65 s）：**超 1.5%**。计划与用例在这 105 笔里都没改 ⇒ 这是**成本红**，不是断言红；1.5% 在 `[load]` 1m 27–38 的宿主上不能当"今天变慢了"
- `tools.arrangeable/facts.arrangeable_every_operator_answers` [slow] — stdout does not contain 'every node the sweep read was answered by the fact'
- **归类：TOOL-TRUNCATED（不是用例红，但它今天仍是第 68 条红）**。单跑两次（18:17、18:18，宿主 `merge-seat-2`、尖 `9ac769731dc5`）：
  **stdout 到文件 109 651 B / 走管道 109 639 B，都 `EXIT=0`、都打印收尾句、都 `skipped=1249`**；
  而套件里那份只有 **80 199 B**、收尾句**不在**、`skipped=906` —— **少了 29 452 B，而最后一行停在 `ARRANGEABLE_SKIPPED …`**。
  脚本 `scripts/check-arrangeable.mjs:458-465` 里那句只在 `red === false` 时打印，**紧接着就是 `process.exit(red ? 1 : 0)`**：
  `console.log` 之后立刻 `process.exit()`，管道里还没被读走的字节被直接丢弃 —— 并行套件里 8 个子进程共用管道、缓冲最深，于是尾巴被吃掉，而**收尾判词恰好是最后打印的那一行**。
  单跑之所以不丢：写文件是同步的，`| cat` 的读者也够快。

**消失 14 条**。**这 14 条逐条查过归因**（判据：`git log` 看这 105 笔有没有动过它的计划文件或输入文件，`git blame` `-L` 读出"标记"与"比对文本"各是哪天落的）：

- **修好 9 条**（计划与用例都没改，是实现改好了）：
  - `tools.debugger/debugger.dap_frames` —— 计划与用例在这 105 笔里都没改；debugger 车（`1caed9580e`、`487849fca1`）改的是实现 —— **修好**
  - `tools.debugger/debugger.dap_fusion_group` —— 同上，debugger 车改实现 —— **修好**
  - `tools.debugger/debugger.dap_protocol` —— 同上，debugger 车改实现 —— **修好**
  - `tools.debugger/debugger.dap_session` —— 同上，debugger 车改实现 —— **修好**
  - `tools.debugger/debugger.dap_stepping` —— 同上，debugger 车改实现 —— **修好**
  - `opt.inline_use/inline_keeps_stdout.drop.nvm` —— `inline_use.plan.toml` 与它的 case 在这 105 笔里都没改 —— **修好**
  - `transforms/cml_var_holding_a_lambda` —— `transforms.plan.toml` 与它的 case 在这 105 笔里都没改 —— **修好**
  - `mm.gc_poison_sweep/poison:transforms:cml_var_holding_a_lambda` —— 源用例同上（毒化扫描的是 `transforms` 的同一条），计划与用例都没改 —— **修好**
  - `trans.spelling/canonical_pairing` —— `trans/spelling.plan.toml` 与它的 `.py` 在这 105 笔里都没改 —— **修好**
- **尺子变了 5 条**（"消失的红"里最危险的一类：**标记没变、代码没变，只有量它的那句话变了**）：
  - `compile.region_roots/region_roots.writing_freedom_of_two_writes` —— `b006a73ca9` 改了这条的期望串：`expect_stdout_contains` 里的 `"[graph] seed_first same_graph"` 换成 `"[graph] seed_first identical"`，并新写了两个 case 文件 —— **红是随期望串走的，不是编译器变好了**
  - `compile.stream/stream.interval_loop_not_materialised` —— `2ef1f90bfc` 给它加了 `cpu_budget_ms = 10000`（由三次运行 6.05 / 6.02 / 6.06 s CPU 读出来）；加之前它按 20000 ms 超时的 4x 余量（5000 ms）判，6180 ms 就红 —— **尺子从 5 s 挪到 10 s**
  - `opt.gate_value/covered_value.graph.false` —— `6435815356` + `1db3d8363f` 把这两条重写（`gate_value.plan.toml` +36/−6：改成"判一个可能为空的集合，并说出变红意味着什么"）—— **断言重写**
  - `opt.gate_value/covered_value.graph.true` —— 同上，`6435815356` + `1db3d8363f` 重写 —— **断言重写**
  - `trans.cpp/every_expect_program_links_no_runtime` —— `ed7fe6e472` 改了它的输入表 `test/tools/cppexec/expect.txt`（11 行、删 4）："the expect list does not name a program the front end now refuses" —— **输入集合缩了一条**，不是链接性质被修好
- **挂标记 0 条**（把红改成 known-fail，标记不是修好）。这一份里**一条也没有**：14 条消失的红今天全是 `pass`，没有一条落到 `xfail` 或 `skip`。

★ 三类的分法就是这条判据：**"消失"只说明名字不在表里了，说明不了它好了**。

## ⑤ 跳过的 164 条，单列（跳过不是绿）

这一份的 164 条 skip 由两句解释构成，**加起来正好 164**：

- **119 条**：`[INFO] no idle CUDA device: all 8 cards on this host are held by another process (memory.used >= 1024 MiB each)` —— GPU 面**根本没有跑**，与 15:44 那份的 119 条**同数同因**；
- **45 条**：`[INFO] precondition not met (…)` —— 前置条件不成立，其中就包括 `tools.grammar/grammar.{files,tables}`（本树 `git ls-files editors/` = 0，编辑器扩展是独立的包）。

★ 上一份里 `grammar.files`/`grammar.tables` 是**红的**，这一份里是**跳过的**：因为**量它的那棵树带了 `editors/vscode`，这一棵不带**。**"红 → skip"不是变好，是换了一棵树。**
★ 119 条 GPU skip 里没有一条是绿的：**它们今天不可测**，不计入 16 068 的绿，也不计入 68 的红。

## ⑥ 这份读数能回答什么、不能回答什么

**能回答**：
- 这棵树上**哪 68 条名字是红的**，每条的第一句是什么；
- 与 16:27 那份相比，**甲的 3 条**与**消失的 14 条**分别是哪些名字，以及消失的每一条属于"修好 / 挂标记 / 尺子变了"的哪一类；
- **fast 层现在是 9 条红**（16:27 那份是 13 条）：4 条消失、0 条新增 —— 但看第 ④ 节，**消失的 4 条里 3 条是尺子变了**，所以"fast 从 13 降到 9"不能读成"编译器好了 4 处"。

**不能回答**：
- **时长**：`[load] 1m` 27–38，比不了；任何"今天更快/更慢"的结论都不成立（只有"是不是预算形状"这一件事可读）；
- **GPU 面**：119 条 skip，今天没有读数；
- **"新红是不是回归"**：两条成本红是预算形状（第 ④ 节）；第三条 `tools.arrangeable` 单跑两次都绿 ⇒ **不是用例红，是输出被截断**（第 ⑦ 节）；
- **红是不是同一个人造成的**：这份读数只给名字与首句，归属要看第 ④ 节那几笔提交。


## ⑦ 一条工具缺陷：以判词收尾的输出会被截断（这条比那 68 条红更值得记）

这份读数的第 68 条红 `tools.arrangeable/facts.arrangeable_every_operator_answers` 最后查明**不是用例红**：
它在单独环境下两次都绿、都 `EXIT=0`、都打印了那句收尾判词；只有**在 8 并发套件里**，
它那份被保存下来的 stdout 少了 29 452 B，而少的正好是**尾巴**。

```
单独跑（stdout 到文件）  18:17:23 → 18:18:11   EXIT=0   109 651 B   收尾句在   skipped=1249
单独跑（stdout 到管道）  18:18:55 → 18:19:34   EXIT=0   109 639 B   收尾句在   skipped=1249
套件里（8 并发，共用管道）                        EXIT=0    80 199 B   收尾句不在 skipped=906
```

成因在脚本的收尾方式（`scripts/check-arrangeable.mjs:458-465`）：

```js
if (!red) {
    console.log(`every node the sweep read was answered by the fact: …`)
}
process.exit(red ? 1 : 0)          // ← 不等管道排空
```

`console.log` 之后立刻 `process.exit()`：管道里尚未被父进程读走的字节随进程一起消失。
单跑到文件不丢（同步写），`| cat` 也几乎不丢（读者够快），**只有"输出多 + 读者忙"的并行套件会丢**。
这一条今天是 109 KB 的输出（语料长到 4706 个程序、1249 条 skip），**它越长，丢得越多**。

**两条候选修法（只记录，不实现：`scripts/` 是工具层，归 owner 定）**：

1. 把 `process.exit(red ? 1 : 0)` 换成 `process.exitCode = red ? 1 : 0`，让事件循环自然排空后再退出；
2. 收尾判词在退出前**同步写 fd 1**（`fs.writeSync(1, line)`），不走 `console.log` 的异步队列。

**这条的影响不止一条用例**：

- **凡是"最后一行是判词"的工具，在 8 并发套件里都可能被读成 FAIL** —— 工具越安静越安全，越啰嗦越危险；
- 它让**"套件读数是绿的"这件事本身不可全信**：真绿可以变红（今天这条），**真红也可能少一行证据**（尾巴被吃掉的那份 stdout 读不出病因）；
- 这是今晚**第二条"量具说谎"**，比第一条（`172.7 in use`）更危险：第一条是把没跑的读成跑的，这一条是**把读到的吃掉**。

★ 以后引用"套件里某条红的 stdout 末尾那行"之前，先问一句：**那行是不是被截断吃掉的**。

---

量在 `9ac769731dc5`；落库时 `origin/integration` 已到 `444ad2d8492a`（差的一笔是成本红进表，不动代码）。

