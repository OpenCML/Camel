# 全层读数（12-01 第二份，尖 `e1886afacb`）

读数所属尖端：`e1886afacb21b3fa05574ff49e6fcca0ab3b99bd`（`origin/integration`，22:32:45 那一刻；也就是
promotion-111 发布的 `db6b366e65` 之上再落一份 records 合并之后的那一笔）。`[TREE] clean`，运行结束时
`git status --porcelain -u normal` 前后都是 0 行。

本页与 `2026-12-01-daily-all-126f9065f2` 同一选法（`-Plan test/plans -Tier all -Backends all`），
所以**这两份之间可以逐名比出新红**；与 promotion 的红表（`-Tier fast`）不可直接比。

## 一、读数

```
[tier] all: 493 plan file(s), 16559 declared test entries, 16559 started
[SUMMARY] total: 16559, pass: 16329, fail: 27, skip: 166, known failures: 37, killed by a signal: 1
RUN_EXIT=1
[provenance] tip e1886afacb21b3fa05574ff49e6fcca0ab3b99bd | binary built 2026-12-01T22:39:28+08:00 | artefact camel mtime 2026-12-01T22:39:28+08:00 sha256 bf35bf17d168 | tree /home/zjwei/camel-work/merge-seat-2 | tier all | jobs 8
HOST_LOAD_START=13.72   HOST_LOAD_END=20.77     (1m；这一次的输出只有 1m 的这一对，5m/15m 三元组没有打印)
```

命令：`internal/tools/camel-remote.ps1 -Path <merge-seat-2> -Plan test/plans -Tier all -Backends all -Jobs 8 -FetchFile summary.json -FromThisRun`。
一次建（binary built 22:39:28，sha256 `bf35bf17d168`）、一次跑；树是 merge 位自己那份
`/home/zjwei/camel-work/merge-seat-2`，运行本身是唯一写者。

**`-Backends all` 是这份读数的前提**：同一尖上用 `-Plan test/plans -Tier all` 而不给 `-Backends` 跑出来是
`total: 14981, pass: 11306, fail: 21, skip: 3630, back end not selected: 3485`——那 3485 条是"后端没被选"，
不是用例自身的跳过，那一份不能与任何一份全量比较，本页不采用。

**load 两头都在 WARNING 线上**（13.72 → 20.77）：正确性读数可采（红/绿是答案），**时间列一律不可比**，
本页不引用任何时长，也不据此下结论。

逐条名单见 `2026-12-01-daily-all-e1886afacb-reds.tsv`（27 行、27 个计划/用例对）；机器可读的同一份见
`2026-12-01-daily-all-e1886afacb.record.json`。

## 二、比较口径（写死，下一次比较必须照它）

与 `2026-12-01-daily-all-126f9065f2-reds.tsv`（上一份全量，尖 `126f9065f2`，同为
`-Plan test/plans -Tier all`）逐名比：**新增 10 / 消失 26**。两份之间 `integration` 进了 12 辆车（今晚），
下表的分层与点名就是这 12 辆车留下的账。与 `2026-11-30-daily-all-887ea7f867-reds.tsv` 仍**不可比**
（那份含 `perf/**`、`mm.gc_poison_sweep`、`probe.editview`、`parse.frontend`）。

## 三、分层

27 条里 **fast 1 / slow 26**。fast 那一层只有 `transforms/transpose_loop_escape.two_values_of_two_kinds.nvm`，
与 promotion 的表逐字相同 ⇒ **快层新增红 0**。slow 的 26 条按下面四、五两节分成"新红"与"旧红"。

## 四、新红 10 条：全部落在"还给调用者的引用/box 有几个"这一处

逐名（都不在 `internal/reports/red-baseline.tsv`，也都不在上一份全量红表里）：

```
compile.ref                ref.foreach_gives_back.nvm / .fvm / .jit / .prl                (4)
para.core                  closure_capture_gives_its_box_back.nvm / .fvm / .jit / .prl   (4)
linear.ref_handle_capture  ref_handle_capture.runs                                       (1)
tools.plan_refs            plan_refs.closure_holder                                      (1)
```

失败原文（`compile.ref` 计划在当尖上复跑，`-Tier slow`）：

```
[FAIL] ref.foreach_gives_back.fvm
Error: the table gives back three references at the operator: PLAN_REF_MARKED main at 5 node 5 gives 2
```

**不是计时型断言**：表说该还给调用者 3 个引用，读数说给了 2 个。其余三处是同一条线上的三面。

**哪一笔带进来的**：第一父链二分（区间 `126f9065f2` → `e1886afacb`，判据就是
`ref.foreach_gives_back.fvm`）的第一盏坏灯是 `7b9eca0a16`（`Merge lane/autodiff-return-sink into
integration`，12-01 21:38）；它的第一父 `4b363795dca0` 是绿的。`git show --stat 7b9eca0a16` 只有
`src/stdlib/std/exec/exec_plan.cpp | 32 ++++++++++++++++++++++++++++++++`——它动的正是
`passesWhatItReadsOn`（"在 operator 处落不落 give-back 行、packed value 算不算 kept"）那一处。

**对照（A 侧）**：`7b9eca0a16^` = `4b363795dca0` 上跑那 4 份计划
（`feat/compile/ref`、`feat/para/core`、`feat/linear/ref_handle_capture`、`tools/plan_refs`）的
`-Tier slow -Backends all -Jobs 8`：**57/57 PASS，fail 0**，十条逐名全绿
（`ref.foreach_gives_back.fvm/.nvm/.jit/.prl`、`closure_capture_gives_its_box_back.fvm/.nvm/.jit/.prl`、
`ref_handle_capture.runs`、`plan_refs.closure_holder`）。⇒ 这 10 条是那一笔带来的真新红，
不是"红表漏记"，点名 **`autodiff-return-sink`（`7b9eca0a16`）**。

## 五、消失的红 26 条

```
compile.diag_catalog/catalog.pinned_coverage            compile.diag_fixes/fixes_apply
docs.links/docs.snippets_compile                       feat.tools.layer_accounting/runner.tier_declared_against_started
gate.case_ledger/gate.case_ledger                      gate.conformance/gate.conformance_matrix
gate.plan_inventory/gate.plan_inventory                modules.autodiff/grad_captured_var_written.macro.opt
modules.onnx/pass_export_equals_export_model           modules.onnx/resnetbn_train_step_export
modules.stdlib_registry/registry.parameter_types_match modules.stdlib_registry/registry.result_types_match
modules.stdlib_registry/registry.signatures_match      opt.effects_kept/pass_written.inventory.nvm
opt.inline_use/inline_keeps_stdout.drop.nvm            opt.progen/progen_check
opt.rounds_warning/budget.spent_is_not_a_fixpoint      opt.splice_place/perf_fib_smoke.opt.fvm
opt.splice_place/perf_fib_smoke.opt.jit                opt.splice_place/perf_fib_smoke.opt_twice.fvm
opt.splice_place/perf_fib_smoke.opt_twice.jit          step_counts/step.count
step_counts/step.elementwise                           tools.plan_launch/plan_launch.probe_and_selection
trans.cpp/agree_with_fvm                               trans.print_determinism/gir_prints_one_hash
```

对账：27 = 43（上一份）− 26（消失）+ 10（新增）。

## 六、跳过 166 条：集合与两类分法

按层：**fast 23 / slow 112 / milestone 31**。上一份全量是 134 条，**差 +32，但上一份只发布了红表、
没有 skip 名单，所以这 32 条不能断言是"新增跳过"**，只能给这一份的集合。

两类分法（`--tier all` 下 skip 是正常的）：

- **层选择**：fast 层里需要特殊构建/环境的那些（GPU 设备类、需要 Debug 或 profile 构建的），
  它们在 `-Tier all` 下本来就不该跑，跳是对的；
- **用例自身**：用例自己的前置条件不满足（平台、可选后端没编进来等），与层无关。

本页不逐条展开 166 个名字（机器可读的计数与分层在 `.record.json` 的 `reading.skips_by_tier` 里），
需要逐名时从同一次运行的 `summary.json`（`test_timings[*].status == "skip"`）取。

## 七、与 promotion-111 的对照：范围不同，不可直接比

promotion-111 取的是 **fast 层**（7526 条，fail 1 = 那条基线红）；本页是**全层**（16559 条，fail 27）。
两者只在"fast 层的 1 条基线红"上重合，其余数字**不可互推**；本页唯一的快层结论是
"快层新增红 0"。

## 八、处置：这 10 条新红已撤销那一笔

撤销按铁律 5 走 `revert -m 1`，落地**只回退了那 32 行**：

```
revert 提交   83146ae49a4f26153372d825f52cb8df5248cfd8
              Revert: keep a packed value handed to an operator that runs a graph
merge / 新尖  ca1cfa8c8a1d4e3cf492f17ad6ba8fa6af68196b
              Merge revert/exec-plan-give-back into integration   (parents: e1886afacb 83146ae49a)

git diff --stat e1886afacb HEAD
 src/stdlib/std/exec/exec_plan.cpp | 32 --------------------------------
 1 file changed, 32 deletions(-)
```

路径上有一个形状要求：直接推单父的 revert 提交被 pre-push 拒了
（`83146ae49a… is a lane commit that went straight in (it has one parent) every arrival is a merge`），
所以 revert 先落在分支 `revert/exec-plan-give-back`，再由合并工具落地（它自己建尖、自己读）：

```
merge-batch summary
  base      e1886afacb21b3fa05574ff49e6fcca0ab3b99bd
  tip       ca1cfa8c8a1d4e3cf492f17ad6ba8fa6af68196b
  reading   3 plan(s), 0 red, 0 new against 2026-12-01-promotion-111-reds.tsv
  pushed    yes
```

**撤销后的两条验证**（跑在 `83146ae49a`，与合并后的尖同内容）：

```
① 4 份计划 -Tier slow -Backends all -Jobs 8： [SUMMARY] total: 57, pass: 57, fail: 0
② 整层 fast  -Tier fast -Backends all -Jobs 8： [SUMMARY] total: 7526, pass: 7499, fail: 1, skip: 23, known failures: 3
   （唯一红 = transforms/transpose_loop_escape.two_values_of_two_kinds.nvm，基线红；与 promotion-111 逐项相同）
```

**判词**：撤销 `7b9eca0a16` 后 `integration` 尖 `ca1cfa8c8a` 上，那 4 份 slow 计划 57/57、整层 fast 与
promotion-111 逐项相同；`#6` 想解决的那件事（`grad_captured_var_written`）**目前回到未修状态**，
其正确形状待决策者裁定后由 `lane/autodiff-return-sink-narrow` 重做。

## 九、归属

按 `D-1201-065` ③，每日整层红并入晋级红表基线、发布前每条要有归属，归属表由协调者维护在
`internal/reports/red-baseline.tsv`。本页只记读到的名字、它们的来路与处置，不在本页改归属表。