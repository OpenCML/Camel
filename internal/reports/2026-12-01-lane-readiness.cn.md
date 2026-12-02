# 未合 `lane/` 枝再装一次要花多少钱：26 条的三档

**所读**：`origin/integration` = `cfe907a613`（`git fetch` 之后），`lane/*` 里 `origin/integration..<branch>` 非空的 **26** 条。
**判据**：`D:\Projects\Camel\.git\camel-read\<枝尖全 sha>.lane`——宿主跑出来的记录，**读它不算构建**。本页只读：没有改枝、没有 rebase、没有构建、没有跑闸、没有推送。
**基线红（现尖 `cfe907a613` 上整层的唯一红）**：`transforms / transpose_loop_escape.two_values_of_two_kinds.nvm`。它由现尖的一份记录直接钉住（`lane/native-decl-unloaded-badalloc` 的记录，`base=cfe907a613…`、`lag=0`、`total=4809 / pass=4789 / fail=1`，`red=` 只有这一条）——所以本页把"红只有这一条"算作基线内。
**逐字口径**：`mode=`、`base=`、`dirty=`、`total/pass/fail`、`red=` 一律照抄记录（`red=` 行在文件里以 **Tab** 分隔四段、行尾带一个 Tab，下面把它写成三列加全路径，不改字）。`base` 为空记 `named`。

## 一、表（26 条，按枝名排序）

| 枝 | 枝尖 | 记录 | `mode` | `base`（落后笔数） | `dirty` | `total/pass/fail` | `red=`（逐字） | 档 | 要花什么 |
|---|---|---|---|---|---|---|---|---|---|
| `lane/block-identity` | `c3dd025d40` | 有 | `merge` | `bedb834871`（**299**） | `0` | 47/47/0 | — | **B** | 1 次构建 + 计划 |
| `lane/cc-capture-table` | `3ab93c1a45` | **无** | — | — | — | — | — | **C** | 先查为什么：这枝没跑过 `-AsMerge`，先跑一次拿 `.lane` |
| `lane/cc-coverage-table` | `feec66c358` | 有 | `merge` | `94b0ad237e`（131） | `0` | 132/128/4 | `benchmarks.smoke` / `benchmarks.rq3.refusal_helper_call_in_recursion` / `/home/zjwei/camel-work/coverage-table/test/plans/feat/benchmarks/smoke.plan.toml`；`benchmarks.rq3.refusal_loop_output_times_weight`、`benchmarks.rq3.refusal_or_in_stop_condition`、`benchmarks.rq3.refusal_tuple_state_while_loop`（同 plan、同树） | **C** | 先查为什么：4 条红都在基线之外 |
| `lane/cc-eval-readings-c1` | `1adf2da21a` | 有 | `merge` | `7ee2fcbae3`（36） | `0` | 23/23/0 | — | **B** | 1 次构建 + 计划 |
| `lane/devices-warning` | `f9227995dd` | 有 | `merge` | `6bc484a2e4`（**310**） | `0` | 199/192/0 | — | **B** | 1 次构建 + 计划 |
| `lane/e8-heldgraph` | `a565a527ce` | **无** | — | — | — | — | — | **C** | 先查为什么：无 `.lane` |
| `lane/edit-block-g` | `3d2cd2625a` | 有 | `merge` | `6c973be4d8`（246） | `0` | 2577/2574/3 | `transforms` / `transpose_loop_escape.two_values_of_two_kinds.nvm` / `/home/zjwei/camel-work/cap542/test/plans/feat/compile/transforms.plan.toml`（**基线红**）；`probe.editview` / `editview.sec2_log` / `/home/zjwei/camel-work/cap542/test/plans/probe/editview.plan.toml`；`probe.editview` / `editview.sec2_log_effect_exceeds_declared` / 同上 | **C** | 先查为什么：两条 `probe.editview` 红在基线之外 |
| `lane/exec-plan-counters` | `2cb1e05888` | 有 | `merge` | `a067b27f1c`（221） | `0` | 357/355/0 | — | **B** | 1 次构建 + 计划 |
| `lane/export-model-one-road` | `9663f7e56e` | **无** | — | — | — | — | — | **C** | 先查为什么：无 `.lane`（这枝 146 文件，先确认它自己那份计划的选择） |
| `lane/find-race-lowering` | `9913d54682` | 有 | `merge` | `9c5839bf52`（55） | `0` | 4857/4837/1 | `transforms` / `transpose_loop_escape.two_values_of_two_kinds.nvm` / `/home/zjwei/camel-work/w5/test/plans/feat/compile/transforms.plan.toml`（**基线红**） | **B** | 1 次构建 + 计划 |
| `lane/misc-cmake-verify-deps` | `77573b7315` | **无** | — | — | — | — | — | **C** | 先查为什么：无 `.lane` |
| `lane/module-ref` | `48c771fa1d` | 有 | `merge` | `6c973be4d8`（246） | `0` | 119/119/0 | — | **B** | 1 次构建 + 计划 |
| `lane/native-decl-unloaded-badalloc` | `f2ccadedce` | 有 | `merge` | `cfe907a613`（**0**） | `0` | 4809/4789/1 | `transforms` / `transpose_loop_escape.two_values_of_two_kinds.nvm` / `/home/zjwei/camel-work/rq3-tip-read/test/plans/feat/compile/transforms.plan.toml`（**基线红**） | **A** | **0 构建** |
| `lane/opt-inline-effect-chain` | `ffe2cb907c` | 有 | `merge` | `6c1b2c3a06`（207） | `0` | 752/750/0 | — | **B** | 1 次构建 + 计划 |
| `lane/opt-inline-vjp-tag` | `fd433c0794` | 有 | `merge` | `4631530821`（**13**） | `0` | 4714/4707/1 | `transforms` / `transpose_loop_escape.two_values_of_two_kinds.nvm` / `/home/zjwei/camel-work/dap-fusion/test/plans/feat/compile/transforms.plan.toml`（**基线红**） | **B** | 1 次构建 + 计划 |
| `lane/pass-as-function-jit-with-arguments` | `1a29dc7485` | 有 | `merge` | `ab089c1fff`（148） | `0` | 1388/1384/0 | — | **B** | 1 次构建 + 计划 |
| `lane/pass-as-function-tangent-arr` | `e241f09cef` | 有 | `merge` | `ff45eecfda`（**275**） | `0` | 988/986/0 | — | **B** | 1 次构建 + 计划 |
| `lane/ssa-branch-carry-tuple` | `558fc4a6e8` | 有 | `merge` | `74913ea420`（90） | `0` | 2556/2555/1 | `transforms` / `transpose_loop_escape.two_values_of_two_kinds.nvm` / `/home/zjwei/camel-work/cond-262/test/plans/feat/compile/transforms.plan.toml`（**基线红**） | **B** | 1 次构建 + 计划 |
| `lane/ssa-branch-carry-tuple-d` | `221add1707` | **无** | — | — | — | — | — | **C** | 先查为什么：无 `.lane`（这是原枝换底的那份，原枝的记录不能当它的） |
| `lane/ssa-loop-carried` | `e64032ac9b` | **无** | — | — | — | — | — | **C** | 先查为什么：无 `.lane` |
| `lane/ssa-residue` | `5364dbcb40` | **无** | — | — | — | — | — | **C** | 先查为什么：无 `.lane` |
| `lane/tools-bench-selection` | `df9e853505` | 有 | `merge` | `7ee2fcbae3`（36） | `0` | 6/6/0 | — | **B** | 1 次构建 + 计划 |
| `lane/var-paths-field-root` | `d5c8b3d1d2` | 有 | `merge` | `6d50e38e47`（253） | `0` | 2438/2437/1 | `transforms` / `transpose_loop_escape.two_values_of_two_kinds.nvm` / `/home/zjwei/camel-work/inline-use-gate/test/plans/feat/compile/transforms.plan.toml`（**基线红**） | **B** | 1 次构建 + 计划 |
| `lane/var-paths-top-level-var` | `3d2f5e9cda` | 有 | `merge` | `efbfc4889a`（77） | `0` | 4792/4768/5 | 四条 `benchmarks.smoke` / `benchmarks.rq3.refusal_helper_call_in_recursion`、`refusal_loop_output_times_weight`、`refusal_or_in_stop_condition`、`refusal_tuple_state_while_loop` / `/home/zjwei/camel-work/var-paths/test/plans/feat/benchmarks/smoke.plan.toml`；一条基线红 `transforms` / `transpose_loop_escape.two_values_of_two_kinds.nvm` / `/home/zjwei/camel-work/var-paths/test/plans/feat/compile/transforms.plan.toml` | **C** | 先查为什么：4 条 `rq3` 红在基线之外 |
| `lane/varpaths-m1` | `7556ace998` | **无** | — | — | — | — | — | **C** | 先查为什么：无 `.lane`（且它与 `var-paths-top-level-var` 同源，见上一张表） |
| `lane/w7-crosslang` | `87e86a17f7` | **无** | — | — | — | — | — | **C** | 先查为什么：无 `.lane` |

**`red=` 的逐字形态**：记录里是 `red=<plan 段>␉<test 段>␉<plan 文件全路径>␉`（四段，Tab 分隔，行尾有 Tab）。上表把每条拆成"plan / test / 路径"三段照抄，没有改字；`benchmarks.smoke` 那几条的 test 段分别是 `benchmarks.rq3.refusal_helper_call_in_recursion`、`benchmarks.rq3.refusal_loop_output_times_weight`、`benchmarks.rq3.refusal_or_in_stop_condition`、`benchmarks.rq3.refusal_tuple_state_while_loop`。

**"记录的树不是本仓"这一条**：上面每一条 `red=` 的路径都指向 `/home/zjwei/camel-work/<某个工作树>/`，其中 `cap542` 是当前工作树，其余是同一**仓库**的别的**工作树**（`coverage-table`、`w5`、`dap-fusion`、`cond-262`、`inline-use-gate`、`var-paths`、`rq3-tip-read`）。它们共享同一个 `.git/camel-read`，所以 `.lane` 是按**被测 commit** 归的，不是按树归的——这一点不影响判据；但读的人要知道路径里的树名是"当时从哪棵树跑的"，不是"这份记录属于哪条枝"。

## 二、三句结论

**① A 档 1 条（免读可装，0 构建）**：`lane/native-decl-unloaded-badalloc`。`mode=merge`、`base=cfe907a613…`（= **现尖**，落后 0 笔）、`dirty=0`、`total=4809 / pass=4789 / fail=1`，唯一红就是基线红。它是刚刚（记录时间 02:57）在现尖上跑出来的整层读数，直接可装。

**② B 档 13 条（换底重读：1 次构建 + 计划）**：
`block-identity`(299)、`cc-eval-readings-c1`(36)、`devices-warning`(310)、`exec-plan-counters`(221)、`find-race-lowering`(55)、`module-ref`(246)、`opt-inline-effect-chain`(207)、`opt-inline-vjp-tag`(13)、`pass-as-function-jit-with-arguments`(148)、`pass-as-function-tangent-arr`(275)、`ssa-branch-carry-tuple`(90)、`tools-bench-selection`(36)、`var-paths-field-root`(253)。
全部 `mode=merge`、`dirty=0`、红只有基线或零红；只是 `base` 落后现尖 13–310 笔，`-AsMerge` 要重跑一遍。**其中 `opt-inline-vjp-tag` 只落后 13 笔**，是最便宜的一条。

**③ C 档 12 条（必须先修）**：无记录的 9 条 —— `cc-capture-table`、`e8-heldgraph`、`export-model-one-road`、`misc-cmake-verify-deps`、`ssa-branch-carry-tuple-d`、`ssa-loop-carried`、`ssa-residue`、`varpaths-m1`、`w7-crosslang`；红在基线之外的 3 条 —— `cc-coverage-table`、`edit-block-g`、`var-paths-top-level-var`。
各举一例"为什么要先修"：
- **无记录例：`lane/ssa-branch-carry-tuple-d`**——它就是原枝换底的那份，原枝 `558fc4a6e8` 有一份记录（2556/2555/1，红是基线），但**那份记录是被测 commit 的，不是新 commit 的**，不能借来用；换基之后必须自己跑一次。
- **基线外红例：`lane/edit-block-g`**——除基线红之外还有 `probe.editview / editview.sec2_log` 与 `editview.sec2_log_effect_exceeds_declared` 两条红（`test/plans/probe/editview.plan.toml`）。这枝动的是 `src/compile` 的 gct/gir，那两条探针钉的是 `edit` 块的行为，**要先判是这枝把它弄红的、还是它的父基上本来就红**（记录里 `base=6c973be4d8`，落后 246 笔，父基太旧，判不出来）。
- **基线外红例：`cc-coverage-table` 与 `var-paths-top-level-var`**——两条各有 4 条 `benchmarks.rq3.refusal_*` 红（`smoke.plan.toml`），都不在基线里；这两枝本身是 `benchmarks/rq3` 的改写，**红很可能就是它自己声称改的那些用例**，更要先看。

## 三、口径补充（读表时容易误会的地方）

1. **"落后 ≤3" 的判据只有 `base`**：`base` 是那次 `-AsMerge` 当时的尖；`lag=0` 就是现尖。`lag` 用的是 `git rev-list --count <base>..origin/integration`，与表里数字一致。
2. **`mode=named` 在本批里没有出现**：26 条有记录的 17 条全是 `merge`。
3. **没记录 ≠ 没读过**：这些枝多半是用 `-Plan` 单点跑过（那种跑法不写 `.lane`），所以"无记录"只说明**没有一份整层 `-AsMerge` 读数**，不说明没验证过；判 C 是按"装车前缺整层读数"这条规矩。
4. **A 档那条的树是 `rq3-tip-read`**：那是同一仓库的另一个工作树，`.lane` 按被测 commit 归，所以仍算这枝的记录；`base` 与现尖逐字相等，是它成立的关键。
5. 上一张表（`2026-12-01-unmerged-lane-map.cn.md`）说的"29 条"是半小时前的读数，现在 26 条；差的三条里 `editview-commit`、`pass-as-function-step4`、`prl-map-fault-order` 已被吃掉（`cherry +0`），不再出现在本页。