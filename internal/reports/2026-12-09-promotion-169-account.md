# 晋级 169 的账：`7a22f1707d` 发布，新增红 0，10 条未归属红先修后发

**被评树** `7a22f1707d8fd8fe302715953d2bd2a1422de8c9`（快层 `test/plans` 整份计划树，`tier fast`，`jobs 8`，后端 `all`：12 个后端）。
**发布** `develop` 由 `5402e5150a14854588d7197f92f9ebf7c2e669f6` 快进到 `7a22f1707d8fd8fe302715953d2bd2a1422de8c9`。
**本页只抄读数**：每一栏都注明读数来自哪里（哪一次运行的哪一份文件），不做诊断、不提出修法。

## 一、尖与发布

| 项 | 值 |
|---|---|
| 被评尖 | `7a22f1707d8fd8fe302715953d2bd2a1422de8c9` |
| `develop` 之前 | `5402e5150a14854588d7197f92f9ebf7c2e669f6` |
| `develop` 之后 | `7a22f1707d8fd8fe302715953d2bd2a1422de8c9`（与尖相同） |
| 记录枝 | `record/promotion-169-7a22f1707d8f`，提交 `22526281c1b2` |
| 记录落尖 | 以 `9fbac707e9df0a971acab870bfa0db4a945521fc` 落到 `integration` |
| 标签 | `promotion/169` |
| 下一次的对照 | `next_promotion_compares_against = internal/reports/2026-12-09-promotion-169-reds.tsv` |

发布之后 `origin/develop..origin/integration` 为 0/0（`develop` 的尖就是被评尖）。

## 二、闸面读数

`layer-summary.json` 的 `summary` 行（原文）：

```
{"pass":7932,"fail":195,"skip":74,"xfail":5,"timedOut":0,"crashed":0,"notrun":1,
 "libraryReds":[],"skippedByBuild":45,"capped":0,"capReached":false,"notcomparable":0,"backendsCovered":12}
```

记录 `internal/reports/2026-12-09-promotion-169.record.json` 的 `readings` 行（原文）：

```
total 8207, pass 7932, fail 196, skip 74, known 5
```

两行都按原文抄；`fail` 一栏一处 195、一处 196，差额 1 即 `summary` 里的 `notrun 1`（`7932 + 195 + 74 + 5 + 1 = 8207`，`7932 + 196 + 74 + 5 = 8207`）。**本页不解释，只并置。**

对照与认领（`comparison` 原文）：

| 项 | 值 |
|---|---|
| `against` | `2026-12-09-promotion-167-reds.tsv` |
| **新增红** | **0**（`new_reds: []`） |
| `unattributed_reds` | `[]` |
| `attributed_reds` | 0 |
| `known_by_card` | **131** |
| `vanished_reds` | **42** |

`baseline_note` 原文两行：

```
"against": "2026-12-09-promotion-167-reds.tsv"
"baseline_note": "baseline is promotion 167: promotion 168 read fvm, which does not cover this reading's back ends (all)"
```

即基线没取最近的 168，而取 167，理由是 168 只读了 `fvm`、不覆盖本次的 `all`。

时间与形态：`build 30.3 s`、`test 172.35 s`、`total 202.65 s`；`tier fast`、`jobs 8`、`capped false`。
`check-doc-links` 通过（原文 `no unverified citation: 972 of 972 symbol citation(s) verified, 3361 path citation(s) across 8862 file(s)`）。

## 三、那 10 条 `unattributed` 的去向

上一趟同一份晋级（尖 `c04f553342f74352c44861b3e2f2aee68caa1816`，job `20261209-144235-c04f5533`）判 **`new red`**，新增红 10 条、**全部 `unattributed`**，因此 `--publish` 没有推 `develop`（当时 `develop` 停在 `5402e5150a`）。

10 条的名单（逐条原文）：

```
compile.n4_accept_chain probe.n4_accept_chain.fvm
feat.modules.onnx_c7_in_program cc_model_refuses_an_unlowered_operator
feat.modules.onnx_c7_in_program cc_trained_mlp_as_model
modules.onnx export_dynamic_batch
modules.onnx export_import_order
modules.onnx export_transform_refused_by_name
modules.onnx export_unsupported_op
modules.onnx model_mlp_run
modules.onnx model_run_mlp
modules.onnx ort_library_gradient
```

**一因十果**：10 条失败原文是同一句，`ExportUnsupported: unbound parameter: the {N} port of '__g_XX__' (with ports: 0, ordinary ports: 1) has no value in this activation (1 bound); a body reached through a captured 'with' parameter is handed its captures before its ordinary arguments`

其余 9 条的差异只是下游：`export_dynamic_batch` 报 `ENOENT … export_dynamic.onnx`（导出先失败，文件没生成）、`export_unsupported_op` 报 `missing unsupported-operator detail`、`model_run_mlp` 报 "只打印了 1 行"。**同一个导出失败，不是若干种病因。**

三条归因证据（都是可复核的历史检索）：

1. 上一趟晋级读数里**没有** `the function carries {} captured values but its type names {}` 这句；那是 `19c7663ce9`（同一条车道第二笔）新加的 `throw ExportError`，**10 条里一条也没触发它**。
2. 失败句的措辞由 `f19330d558`（11-30，早于基线）引入（`git log -S 'has no value in this activation' -- src/stdlib/onnx/exporter.cpp` 命中它）⇒ 措辞不是新的。
3. 当晚唯一改捕获绑定的是 `67e8cc9420`（`git log -S 'closureAlreadyBound' -- src/kernel/runtime/draft_inline.cpp` 只命中它）：**"调用方已绑定的捕获不再重复绑定"**，而导出路径依赖了那次重复。

修复提交 `aa40166fbe97a47122d6b1616c5f33c230c9b170`（车道 `lane/500-onnx-captures-after-binding`，1 笔、`src/stdlib/onnx/exporter.cpp` +9/−1）：把 `bindFunctionCall(…, true)` 改成 `bindFunctionCall(…, !captures.empty())`，即**调用方带了值就让调用方绑，没带就这一行绑**；提交信息原文 `The export binds the captures from the values it is given, and only when it is given some: with no examples the draft still carries the closure formals. The call now says which of the two it is, so the formals are bound by whichever side actually has the values, and the assertion names both cases.`

落尖前实测（尖 `b20765f36268413c82af975175c87789b942549e`，`-Kind lane`、`tier fast`，`[provenance] tip b20765f362…`）：`total 139 / pass 135 / fail 2 / skip 2`，**10 条逐名 PASS**（`model_mlp_run` 315.67 ms、`model_run_mlp` 270.53 ms、`ort_library_gradient` 607.74 ms、`export_dynamic_batch`、`export_import_order`、`export_unsupported_op` 144.86 ms、`export_transform_refused_by_name` 304.64 ms、`cc_model_refuses_an_unlowered_operator`、`cc_trained_mlp_as_model`、`probe.n4_accept_chain.fvm` 482.78 ms）。

**结论一句：先合修再发布；不是给这 10 条补卡。** 发布后本趟读数 `new 0`、`unattributed []`、`vanished 42`，与"修好了"一致。

## 四、196 条红的构成

| 分类 | 条数 | 说明 |
|---|---|---|
| 有卡（`known_by_card`） | **131** | `task-506` 127；`C-1208-402`、`task-497`、`task-460`、`C-1204-263` 各 1 |
| 无卡、且已在 167 基线红表里（本趟不判） | **65** | 分布在 40 个计划，**65 条全部在上一趟 `c04f5533` 的读数里也红** |
| 合计 | **196** | |

196 条按计划（前 10）：`compile.impl` 38、`compile.native_declarations` 13、`modules.autodiff_library_reverse` 12、`opt.camel_optimize` 9、`modules.pass_as_value` 7、`transforms` 6、`runtime.oper_shape` 5、`compile.overloads` 4、`consistency.attempt` 4、`consistency.entry` 4；**共散在 65 个计划里**。

那 65 条无卡红（`plan :: case`，判词照抄 `internal/reports/2026-12-09-promotion-169-reds.tsv`）：

```
compile.function_values :: operator_name_has_a_graph                       assertion：stdout does not contain 'type="CALL", value_type="int"'
compile.native_declarations :: native.graph_declaration_import             assertion：expect_stdout_exact differs（expected "…() => string"，got "…() => void"）
compile.region_roots :: region_roots.branch_value_dropped                  assertion：verification exited 1
compile.tagged :: match_missing_case                                      assertion：output does not contain '… case error e is missing'
consistency.attempt :: attempt.library.inline_opt.{fvm,jit,nvm,prl}        assertion：snapshot differs from golden（四后端同句）
consistency.entering :: entering.fallback_chain.{fvm,jit,nvm,prl}          assertion：snapshot differs from golden（四后端同句）
consistency.entry :: entry.error_json.{fvm,jit,nvm,prl}                    assertion：verification exited 1（四后端同句）
defun :: defun.family_shape.by_structure                                  assertion：verification exited 1
modules.graph :: regions_after_inlining                                   assertion：expect_stdout_exact differs（expected "2\n2\n0\n2\n9…"，got "2\n2\n0\n2\n6…"）
modules.graph_facts :: rewrite_inline                                     assertion：verification exited 1
modules.graph_inline :: inline_at_a_statement_takes_over_its_place        assertion：expect_stdout_exact differs（`chain=:io/println…` vs `chain=std:io/println…`）
modules.index_semantics :: declaration_evaluator                          assertion：verification exited 1
modules.naive_in_expert_out :: train_step.loss.{fvm,jit,nvm}              exit：expected exit 0, got exit 1（三后端同句）
modules.onnx :: export_each_if                                            exit：expected exit 0, got exit 1
modules.onnx :: refuse_each_string_element                                assertion：stderr does not contain 'the array a comprehension walks has no element type'
modules.operator_semantics :: declared_math_numeric_semantics              assertion：verification exited 1
modules.rules :: rules.accuracy_check_compares_error                      assertion：verification exited 1
modules.rules :: rules.accuracy_library_passes_the_check                   assertion：output contains 'refuted'
modules.rules_differential :: rules.differential_every_law_keeps_its_value assertion：verification exited 1
modules.tiles :: placement.shared_dynamic_closure                          exit：expected exit 1, got exit 0
opt.algebra :: library.laws.graph                                         assertion：verification exited 1
opt.camel_inline_order_edge :: camel_inline.fs_copies_order                exit：expected exit 0, got exit 1
opt.camel_inline_order_edge :: camel_inline.two_call_sites.order_edge_and_boundary  assertion：verification exited 1
opt.camel_optimize :: camel_optimize.rounds.by_camel                      assertion：stdout does not contain '"nodes":14,'
opt.camel_optimize :: camel_optimize.rounds.by_cpp                        assertion：stdout does not contain '"nodes":12,'
opt.camel_optimize :: camel_optimize.rounds.max_rounds                    assertion：stdout does not contain '"nodes":18,'
opt.camel_optimize :: camel_optimize.rounds.one_round_is_not_enough       assertion：stdout does not contain '"nodes":18,'
opt.camel_optimize :: camel_optimize.rules_default_empty_accepted          exit：expected exit 0, got exit 1
opt.camel_passes :: camel_passes.cse.after_inline.by_cpp                  assertion：stdout does not contain '"nodes":11'
opt.camel_passes :: camel_passes.dce.by_cpp                               assertion：snapshot differs from golden
opt.cxx_isolation :: cxx_isolation.inline_figure1.by_cpp                  assertion：verification exited 1
opt.generic :: fold_cast.failing_is_kept                                  assertion：verification exited 1
opt.generic :: simplify_growth_budget.table_is_not_an_owner                assertion：verification exited 1
opt.inline_cycle :: inline_cycle.within_call_fold_then_inline              assertion：verification exited 1
opt.jit_compile :: run.exec.under.node.vm.refuses                          assertion：output does not contain ''hot_sync''
opt.splice_place :: nn_grad_check.spliced_body_chain_is_one_chain          assertion：verification exited 1
para.core :: concurrent_recursion.prl                                     assertion：verification exited 1
para.core :: merge_sort_small.prl                                         assertion：verification exited 1
para.core :: ordered_operators_inline.prl                                 assertion：verification exited 1
region.effects.each :: region.effects.each_body_and_cond                   assertion：stdout does not contain 'REGION-FX kg=EACH'
runtime.add_param :: runtime.add_param.the_declaration_is_the_other_half   assertion：expect_stdout_matches … 'declares 0 parameter(s) and holds 1 port node(s)…' matches no line
runtime.block_body :: runtime.block_body.a_body_read_from_the_source_file_is_named_by_its_form  assertion：stdout does not contain 'BLOCK_TRAITS …'
runtime.graph_draft_ledger :: runtime.graph_draft_ledger.never_rises       exit：expected exit 0, got exit 1
runtime.held_graphs :: …the_commit_retracts_no_body_the_program_holds      exit：expected exit 0, got exit 1
runtime.held_graphs :: …the_four_bodies_the_program_holds                   exit：expected exit 0, got exit 1
runtime.range_function_value :: range_function_value.element               exit：expected exit 0, got exit 1
tools.selfchecks :: selfchecks.known_reds                                 exit：expected exit 0, got exit 1
trans.annotated_dump :: boundaries.{agir,argir}                            assertion：snapshot differs from golden
trans.cml :: comprehension_prints_as_the_each_it_is                        exit：expected exit 0, got exit 1
trans.cpp :: named_struct_types                                           assertion：stdout does not contain 'Point{lit::record_3.x, lit::record_3.y}'
trans.cpp :: tensor_half                                                  assertion：stdout does not contain 'rt::filledArray<rt::BF16>(…)'
trans.pass_dump :: dump_after_each_pass                                   exit：expected exit 0, got exit 1
transforms :: reading_refusal_is_one_cause_in_one_table                    exit：expected exit 0, got exit 1
```

**形状上可成族的三组**（只列形状，不开卡）：四后端同句 17 条（`consistency.attempt` 4、`consistency.entering` 4、`consistency.entry` 4、`modules.naive_in_expert_out` 3、`trans.annotated_dump` 2）；`opt.camel_optimize` 的"`"nodes":N` 对不上" 4 条（加 `rules_default_empty_accepted` 1 条共 5）；`modules.onnx` 2 条。
**`compile.impl` 那 38 条不在这 65 里**——它们挂 `task-506`（131 条有卡红里 127 条属它）。

## 五、`vanished 42` 的拆解

42 条**全部仍在本次读数里、全部 `pass`**；没有一条是"名字消失"；**来自"167↔168 口径差"的为 0**（两趟 169 用的都是 167 作基线）。

| 类 | 条数 | 判据 |
|---|---|---|
| 由 `498`①（`lane/498-tiles-residency-closure @ 9f78625fc5`）修好 | **5** | `modules.tiles`：`regions.fvm/.jit/.nvm`、`resident_opaque_capture`、`resident_opaque_capture_pair`——在上一趟 `c04f5533` 的读数里仍红，落尖 `72eb2c893e` 后转绿 |
| 由 167 到 `c04f5533` 之间的车批修好 | **37** | 在上一趟 `c04f5533` 里已经绿 |
| 口径差（167 与 168 层不同导致的记账差） | **0** | — |

42 条按计划：`modules.definitions` 8、`probe.lease_width` 7、`modules.tiles` 5、`runtime.timed` 4、`benchmarks.smoke` 3、`compile.var_param_function` 2、`compile.with_defaults` 2、`modules.import_audit` 2、`opt.unread_gate` 2，以及 7 个计划各 1。

本趟 `backendsCovered 12`（覆盖全部后端），且记录写着 `next_promotion_compares_against = internal/reports/2026-12-09-promotion-169-reds.tsv` ⇒ **下一次晋级的基线会自动取 169**，不再回退到 167。

## 六、slow 层 5 条红（本层不读）

> **读数来源**：`lane-editview` 的 `-Tier all` 读数（尖 `b20765f36268413c82af975175c87789b942549e`，`173 / pass 161 / fail 7 / skip 2`），**本座未复读**；晋级只读 `tier fast`，故这 5 条不在闸的窗口内。其中 2 条（`export_each_if`、`refuse_each_string_element`）是 fast 层既存红，已列在第四节，不在本栏。

5 条的成分（同一来源，逐条配对）：

| 用例 | `stderr` | 形状 |
|---|---|---|
| `ort_each_if` | **0 字节** | 未取得 / flaky（单独跑该条 = 0 red） |
| `pass_export_bytes_same` | **0 字节** | 未取得 / flaky（同上） |
| `ort_core_slice` | **0 字节** | 未取得 / flaky（同上） |
| `capability_vs_torch` | **534 字节**，首行 `…capability_demo.py:83: DeprecationWarning: You are using the legacy TorchScript-based ONNX export. …` | 环境噪音（torch 导出弃用告警） |
| `export_core_slice` | **未取到**（`-Entry` 返回 exit 2 = 计划里没有这个 entry 名） | 未取得（不是"真诊断"） |

⇒ **3 条 0 字节（未取得 / flaky）+ 1 条环境噪音 + 1 条未取得（entry 名不存在）**，没有一条是缺陷读出来的。

另有一条 `export_loop_for` 的 `stderr`（790 字节）是真诊断：**`std:range/to_range` 在 opset 17 无 ONNX lowering**——**它不在 slow 层这 5 条内**，是另一族，单独记在这里以免与本栏混读。

**这 5 条不在 196 条红里，也没有挂在任何卡上**——那是 slow 层的账，本趟不处理，只把成分留在这里。

## 本页不做什么

本页不判断这 196 条红"该不该修"、不给它们开卡、不改任何用例与期望；它只记录这一趟读了什么、判了什么、发布了什么，以及那 10 条未归属红在发布前是怎么被按住的。