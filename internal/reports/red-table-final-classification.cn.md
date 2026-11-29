# 55 条红·最终判类汇总（收口表）

**本表定版于 `ea06a49fd7`**；未定性的 5 条分别等：**整层读数 2 条**（`compile_bench.smoke`、`region_roots`）、**poison 不合并 2 条**、**`source_spelling` 归 Lead 1 条**。

**口径**：标的物是 **`d01c5769b8` 尖端的 55 条 `status=fail`**（`summary.fail=55`，取自
`D:\Projects\Camel\.git\camel-read\d01c5769b87ae837f1e278b24949f19d9784dd3d.summary.json` 的 `test_timings`）。
**本表只汇总、不重新取证**：每条都指向已写的页与 sha；没有依据的写 **未定性（无人认领）**。
类别：真缺陷 / 记录红 / 量具 / 缺功能 / 坏门 / **已修未合** / **豁免不修**。

## 页与 sha 索引

| 代号 | 页 | sha |
|---|---|---|
| **T** | `2026-11-29-red-triage-26959749c4.cn.md` | `bcc94c11a6` |
| **G** | `2026-11-29-grad-loop-collect-alloc.cn.md` | `bcc94c11a6` |
| **S** | `2026-11-29-stated-mean-exit-type.cn.md` | `e936f82e47` |
| **V** | `2026-11-29-cml-var-lambda.cn.md` | `ed888f6741` |
| **D** | `2026-11-29-dropped-foreach-lambda.cn.md` / `…-each-not-executed.cn.md` | `9d3b4b05ba` |
| **M** | `2026-11-29-grammar-checkers-gone.cn.md` | `d7ffd6899b` |
| **F8** | `2026-11-29-floatgate-eighth-skip-state.cn.md` | `e2fe9be82e` |
| **B1** | `2026-11-29-red-table-four-more.cn.md` | `54072d8fe9` |
| **B2** | `2026-11-29-red-table-four-more-2.cn.md` | `dcec986b62` |
| **C** | `2026-11-29-chain-and-editview-readings.cn.md` | `b68ef2f1e8` |
| **R** | `2026-11-29-fusion-and-rename-readings.cn.md` | `6a2a418a3b` |
| **Q** | `2026-11-29-four-families.cn.md` | `3170e0b958` |
| **E** | `two-signatures-for-one-inline.md`（`lane-editview-a`） | `bc03f7caf8` |

## 表

| # | 红（plan / 名称） | 判类 | 会不会自己消失 | 依据 | 备注 | 重复归因 |
|---|---|---|---|---|---|---|
| 1 | compile.chain / `sync.pure_call_has_no_edge…` | **已修未合** | 等合入 | **C** `b68ef2f1e8` | `b595645f4d` 非祖先 | — |
| 2 | compile.diag_json / `passes_never_run_json` | **真缺陷** | 不会 | **B1** `54072d8fe9` | 诊断 JSON 说未执行 | — |
| 3 | compile.stream / `interval_loop_not_materialised` | **量具** | 不会（改门） | **B2** `dcec986b62` | 4x 余量口径 | — |
| 4 | trans.pass_dump / `dump_after_each_pass` | **记录红** | 不会 | 新页 `2026-11-29-undecided-two.cn.md`（本笔 sha） | 行号 pin `10` vs `11:17` | — |
| 5 | trans.effect_trace / `macro_body_effect_stage` | **记录红** | 不会 | 本笔 §2（`2026-11-29-final-five-readings.cn.md`） | `FAIL: the macro body println is at line 7`，其余 5 条 `ok` | — |
| 6 | trans.source_spelling / `every_generator_writes…` | 未定性（Lead 自管） | — | — | 元层/`src/` | — |
| 7 | linear.subscript / `subscript.step_zero_const` | **记录红** | 不会 | **B1** `54072d8fe9` | 列 `20`→`28` | — |
| 8 | linear.loops / `loops.native_callback.fault` | **记录红** | 不会 | **T** `bcc94c11a6` | 行 `3:61`→`6:41` | — |
| 9 | linear.loops / `loops.native_callback.fault.scheduler` | **记录红** | 不会 | **T** `bcc94c11a6` | 同上 | — |
| 10 | linear.loops / `loops.open_rank_round_iterate_round` | **缺功能** | 不会 | **T** `bcc94c11a6` | 丙8 | — |
| 11 | linear.loops / `loops.grad_loop_collect` | **真缺陷** | 不会 | **G** `bcc94c11a6` | 每轮一次分配 | — |
| 12 | modules.tensor / `op_stats.table.nvm` | **记录红** | 不会 | **T** `bcc94c11a6` | 归 `lane-block-hash` | — |
| 13 | modules.tensor / `op_stats.table.fvm` | **记录红** | 不会 | **T** `bcc94c11a6` | 同上 | — |
| 14 | modules.onnx / `as_refusal.constant_fails.pass` | **记录红** | 不会 | **B1** `54072d8fe9` | 新 Warn 排在前面 | — |
| 15 | modules.onnx / `as_refusal.constant_fails.operator` | **记录红** | 不会 | **B1** `54072d8fe9` | 同上 | — |
| 16 | consistency.new_values / `new_values.dropped_foreach_lambda` | **已修未合** | 等 `rq1-repro` 合入 | **D** `9d3b4b05ba` | `66f6f5e2b0` | — |
| 17 | modules.tensor.bounds / `slice_runtime` | **记录红** | 不会 | **T** `bcc94c11a6` | 行 `6:`→`7:19` | — |
| 18 | shape_inference / `si_as_fails` | **缺功能** | 不会 | **Q** `3170e0b958` | 缺具名诊断 | — |
| 19 | shape_inference / `si_as_fails_fvm` | **缺功能** | 不会 | **Q** `3170e0b958` | 同上 | — |
| 20 | shape_inference / `si_as_fails_jit` | **缺功能** | 不会 | **Q** `3170e0b958` | 同上 | — |
| 21 | shape_inference / `si_as_fails_prl` | **缺功能** | 不会 | **Q** `3170e0b958` | 同上 | — |
| 22 | modules.fusion_group / `profile.none` | **记录红** | 等 `lane-enter-shape` 重录合入 | **R** `6a2a418a3b` | 另两行 `ok` | — |
| 23 | modules.tensor.dtype / `npy_generic_wrapper_mismatch` | **记录红** | 不会 | **T** `bcc94c11a6` | 行 `8:55`→`9:20` | — |
| 24 | mm.gc_poison_sweep / `poison:modules.graph_outline:…` | 未定性（**保持**：没读数不合并归因） | — | — | poison 行 | — |
| 25 | mm.gc_poison_sweep / `poison:modules.rename_identity:…` | **同因**（#26 的 poison 副本） | 随 #26 一起（同一笔） | **R** + 本笔 §3 | 与 #26 **同一摘要** `6df591be…` | poison 行：`--gc-check poison` 没加任何东西 |
| 26 | modules.rename_identity / `rename.env_graph_identity` | **记录红** | 不会自己绿（换哨兵后绿） | **R** `6a2a418a3b` + 本笔 §3（正文） | 12-29 实得 `6df591be…`，expected `888f2f44…` | 12-29 换哨兵，见 §3 |
| 27 | modules.rename_identity / `rename.process_graph_identity` | **记录红** | 不会自己绿（换哨兵后绿） | **R** `6a2a418a3b` + 本笔 §3 | 12-29 实得 `cc84d438…`，expected `a47eb096…` | 同上 |
| 28 | modules.graph_outline / `outline_delivers_the_graph_it_makes` | **豁免不修** | 不修 | **B2** `dcec986b62` | `new_id=81`，11-28 判词 | — |
| 29 | modules.graph_outline / `outline_delivers_a_graph_the_bytecode_vm…` | **记录红**（golden `new_id`） | 不会 | 本笔 §4 | 期望 `new_id=81`、实得 `82`；与 #28 同因 | 归 golden 所有者 |
| 30 | tools.grammar / `grammar.tables` | **坏门** | 不会 | **M** `d7ffd6899b` | 脚本已删 | — |
| 31 | tools.grammar / `grammar.files` | **坏门** | 不会 | **M** `d7ffd6899b` | 同上 | — |
| 32 | exemplars / `02_branch_shape_contract` | **记录红**（golden `/dump` 的 span） | 不会 | 本笔 §6 | 三个子检 `ok`、`/dump` 的期望行不符 | 归 golden 所有者 |
| 33 | exemplars / `05_effect_order` | **记录红**（golden `/dump` 的 span） | 不会 | 本笔 §6 | `nvm/fvm/simplified` 三个子检 `ok`、`/dump` 不符 | 归 golden 所有者 |
| 34 | examples / `case_study.drop_print.nvm` | **缺功能** | 不会 | **Q** `3170e0b958` | 输出 0 字符 | — |
| 35 | examples / `case_study.drop_print.fvm` | **缺功能** | 不会 | **Q** `3170e0b958` | 同上 | — |
| 36 | examples / `case_study.drop_print.jit` | **缺功能** | 不会 | **Q** `3170e0b958` | 同上 | — |
| 37 | examples / `case_study.drop_print.prl` | **缺功能** | 不会 | **Q** `3170e0b958` | 同上 | — |
| 38 | tools.compile_bench / `compile_bench.smoke` | 未定性（**要什么读数**：整层里的进程输出，3 vs 21 行的差值来源） | — | — | — | — |
| 39 | trans.spelling / `canonical_pairing` | **真缺陷** | 不会 | 本笔 §5 | `FAIL: greedy::fuse failed`；`same_graph=None`；即真缺陷账第 ⑧ 条 | — |
| 40 | compile.region_roots / `writing_freedom_of_two_writes` | 未定性（**要什么读数**：整层的 gauge 读数；判据在 Lead 真缺陷账里已有条目，见下节） | — | — | — | — |
| 41 | stated_extents / `stated_mean_axis_answered_by_the_engine.nvm` | **真缺陷** | 不会 | **S** `e936f82e47` | 声明取标量、产出取余切 | — |
| 42 | transforms / `transpose_runs_a_loop_rounds_backwards.nvm` | **缺功能** | 待作者定 | **T** `bcc94c11a6` | `skip=state` 家族 | — |
| 43 | transforms / `transpose_loop_escape.names_the_value_one_read.nvm` | **缺功能** | 待作者定 | **T** `bcc94c11a6` | 同上 | — |
| 44 | transforms / `…one_value_read_twice_is_one_capture.nvm` | **缺功能** | 待作者定 | **T** `bcc94c11a6` | 同上 | — |
| 45 | transforms / `…two_values_of_two_kinds.nvm` | **缺功能** | 待作者定 | **T** `bcc94c11a6` | 同上 | — |
| 46 | transforms / `…two_states_before_the_escape.nvm` | **缺功能** | 待作者定 | **T** `bcc94c11a6` | 同上 | — |
| 47 | transforms / `…second_state_of_the_same_loop.nvm` | **缺功能** | 待作者定 | **T** `bcc94c11a6` | 同上 | — |
| 48 | transforms / `…int_is_a_zero_tangent_space.nvm` | **缺功能** | 待作者定 | **T** `bcc94c11a6` | 同上 | — |
| 49 | transforms / `cml_var_holding_a_lambda` | **真缺陷** | 不会 | **V** `ed888f6741` | printer 不可回读 | — |
| 50 | compositions / `grad_vmap_f.nvm` | **缺功能** | 不会 | **Q** `3170e0b958` | 缺规则 | — |
| 51 | compositions / `grad_vmap_f.fvm` | **缺功能** | 不会 | **Q** `3170e0b958` | 同上 | — |
| 52 | compositions / `grad_vjp_g_zero.nvm` | **缺功能**（+ 期望错） | 不会 | **Q** `3170e0b958` | 期望四个零应为 `2.0×4` | — |
| 53 | compositions / `grad_vjp_g_zero.fvm` | **缺功能**（+ 期望错） | 不会 | **Q** `3170e0b958` | 同上 | — |
| 54 | floatgate / `f32_loop_state_cotangent_port.nvm` | **缺功能** | 待作者定 | **F8** `e2fe9be82e` | 第 8 条 `skip=state` | — |
| 55 | probe.editview / `editview.sec2_log` | **坏门**（设计页与实现不一致） | 不会 | **E** `bc03f7caf8` | 两形参 vs 三实参 | **以 E 为准**（我曾判"真缺陷"，作废） |

## 表尾三个数（只统计已定性的）

- **真缺陷 5**（#2、#11、#41、#49、**#39**）
- **记录红 18**（#4、#5、#7、#8、#9、#12、#13、#14、#15、#17、#22、#23、#25（与 #26 同因，不单列）、#26、#27、#29、**#32、#33**）
- **其余 33** = 缺功能 21 + 量具 1（#3）+ 坏门 3（#30、#31、#55）+ 已修未合 2（#1、#16）+ 豁免不修 1（#28）+ **未定性 4**（#6（归 Lead）、#24（poison，无读数不合并）、#38、#40（**等整层读数**））

## 重复归因冲突

| 红 | 两页 | 以哪页为准 |
|---|---|---|
| `probe.editview.sec2_log` | 本道 **B1**（判"真缺陷/或改判缺功能"，`54072d8fe9`） vs `lane-editview-a` **E**（判"设计页与实现不一致"，`bc03f7caf8`） | **以 E 为准**；B1 那句已在 B2 的 §0 订正 |
## 与 Lead 真缺陷账的差（口径不同，别拿两个数对不上）

- **本表的"真缺陷 4"** 指：**`d01c5769b8` 那 55 条红里**判为真缺陷的 4 条（#2、#11、#41、#49）。
- **Lead 维护的真缺陷账是 8 条**，覆盖范围比 55 条红更宽（含已修未合与不在本轮红表里的条目）：
  ① `region_roots` 区域出口取最后一条写的类型；② `Each` 运行时不执行（**已修未合** `66f6f5e2b0`）；
  ③ `split.cpp:2085` 打裸编号；④ 图交出与声明不同类（`split` 签名写死 float 标量）；
  ⑤ `std::cml` printer 不可回读；⑥ `grad_loop_collect` 每轮一次分配；
  ⑦ `diag_json` 的"是否执行"与事实不符；⑧ `greedy` 规范顺序前提失效（`graph.cml:97-99`）。
- **对应关系**：本表 #41=④、#49=⑤、#11=⑥、#2=⑦；②③⑧ 与 ① 的一条形态不在 55 条红内（② 是"已修未合"，③⑧ 是另一面）。
- **结论**：**两个数不矛盾**——"4" 是"55 条里的份额"，"8" 是"今晚已知真缺陷的总数"。
## 本笔读数（把 5 行从"要什么读数"改成终判）

### §1 `trans.pass_dump`（#4，见 `2026-11-29-undecided-two.cn.md`）
`FAIL: the removed call is located at its call site, line 10 (got …/basic.cml:11:17)`，其余 8 条 `ok` ⇒ **记录红**。

### §2 `trans.effect_trace / macro_body_effect_stage`（#5）
```
[stdout] ok: both pipelines exit 0
[stdout] ok: both pipelines print the same two lines
[stdout] ok: without std::macro: stages run, run
[stdout] ok: with std::macro: stages macro, run
[stdout] ok: traces agree on uri, origin and payload
[stdout] FAIL: the macro body println is at line 7
[stdout] effect trace: FAIL
```
⇒ **记录红（行号 pin）**：六条断言里唯一失败是"宏体 `println` 在第 7 行"。

### §3 `rename_identity` 的正文与机制（#25/#26/#27）——两处落盘文件各取过一次，**不是猜的**

**先更正 §3 原来只取到半句的那次读数**（合并位落盘文件，`7a53…`）：那是一天前的树；今天（尖 `7bf82b77b6`）两条的正文完整如下，`stdout` 正文里 `[INFO] verification exited 1` 是第 1 句、消息是第 2 句：

```
Error: the graph changed beyond the module name: normalized sha256 6df591be9020b8a1002f857186ac5cf04e8a529c9fc5ebdb7cf3f773d46a976c, expected 888f2f441fe164df4f6de610c61c4faddff38cbc2e11d8ac65c43b36a5e7a57f
    at assert (…/identity.mjs:44:27)
Error: the graph changed beyond the module name: normalized sha256 cc84d4382a5c9e1926251772a2e9a0585c1c46df9130854f704a6d8e7679b62f, expected a47eb096d8a2b75e0e25321a40108fe5a849e843e58870a1d7188f8a38c9cf83
    at assert (…/identity.mjs:44:27)
```

⇒ **记录红**：`:44` 只是 `throw` 行，消息由调用处的 `assert(cond, msg)` 传入；两个程序本身 `exit 0`、`stderr` 空，红的是"整图摘要 vs 记录值"这一条断言。

**机制（这是"为什么必然过期"的读数，不是推断）**：
- 摘要的对象是**整篇归一化 JSON**：`identity.mjs` 只把模块名换成 `MODULE:`、把检出路径换成 `CASE/`、删掉每个对象的 `origin`（`:115`、`:119-126`），其余整篇进 sha256。
- 两个记录值落在 **`146bb01bad`（2026-11-14）**。那一刻的 jgir 写的是 `{"version", 1}`、且**没有 `accesses`**（`146bb01bad:src/passes/trans/json/gir.cpp:256`，该文件里 `accesses` 出现 0 次）。
- **`8ee0b4d78d`（2026-11-28）**"jgir: a node says what it does to resources … The document moves from version 1 to version 3"把文档提到 `{"version", 3}` 并给每个节点加 `accesses`（`src/stdlib/std/gir/json/gir.cpp:257`；`:251-254` 原话"A document without `accesses` on the nodes is version 1"）。`git show --stat` 显示它**没有碰 `test/cases/modules/rename/*`**。
- ⇒ 版本号与 `accesses` 都在被哈希的文档里，**摘要必然变**，与 rename 改没改图无关。这是这个文件头注释记过的**第六次**同类漂移（前五次：算子资源、节点源名、效应顺序边、派生链位、规范节点编号）。

**#25 同因（这一条比红本身重要）**：`poison:modules.rename_identity:rename.env_graph_identity` 是源用例的**扫掠副本**（命名约定 `<sweep>:<源计划 id>:<原名>`，`test/tools/run-tests.mjs:3874`、`identity.mjs:64-67`），同一个 case、同一个断言、`--gc-check poison` 只是加参数。两次 run 的落盘文件里，**副本与源的摘要完全相同（`6df591be…`）** ⇒ poison 模式没加任何东西，#25 不是独立红、更不是 GC 扫出了坏对象（`stderr` 空、exit 0）。表里那个 `/` 是"计划 id/用例名"的分隔，不是两个名字被拼接。

**结论/后续：换掉哨兵，不是重录。** 整图 sha 是快照，红的时候说不出哪里变了。按 11-27 裁定（`internal/questions/2026-11-27-should-a-module-renames-graph-identity-be-one-digest.cn.md:47`「不重录摘要；把"图身份"改成名字级断言」、`:62` 决策者原话），本道把哨兵换成：**名字级两条**（新拼写在、旧拼写不在，本来就有）+ **落盘 golden 逐字段对比**（golden 由 `--update-golden` 写，红的话里说得出是哪一处：`document.graphs[0].nodes[1].accesses[1].mode: records "write", this run printed "read"`）。判据：整份 `rename_identity.plan.toml` `2/2`、`feat/mm` fast 层 `373/372/0`（#25 一起绿）。

**换底到最新尖后重录（这是"golden 是生成物"的复核）**：在尖 `eee00dd2d3` 上（枝 `b66c3039d0`）用 `--update-golden` 重录两个 golden，**两块都 `already identical`**、`git diff --stat` 为空 ⇒ **没有别的车动过 jgir 的输出**（这是最好的结果）。随后三条读数在同一个尖上重取：整份 `2/2`（`20261129_170227_37800_cj5c`）、`feat/mm` fast 层 `373/372/0/skip 1`（`20261129_170253_37800_jgxq`）、负面读仍然报出同一个字段路径（`20261129_170438_76968_iapq`），还原（`Get-FileHash` 同值）后 `2/2`（`20261129_170508_58456_h99s`）。中间新增的 13 笔只碰了 `src/kernel/…`（`context.cpp`、`entry_args.cpp`、`graph.h`），**没有碰 `src/compile/gir`、`src/stdlib/std/gir`**，所以文档不动。

**裁定与树不一致的一处（照原样留着，别假装裁定的依据成立）**：裁定说"用例目录里已有 `env_old.cml`/`env_new.cml` … 正是为这件事准备的比较对象"——**实测不成立**：`env_old.cml` 是**负样本**（`import { get_env } from sys`：旧拼写已不是模块，编译不过），`env_new.cml` 与 `env_identity.cml` 是**不同程序**（打两个布尔 vs 打两个值）⇒ "两个同名兄弟样本逐字段相同"照字面做不到，golden 是这棵树能给的那一对。

### §4 `graph_outline`（#28/#29）
`expect_stdout_exact differs: first difference at offset 194 …`；实际 `[outline] graphs=1->2 new_id=82`、golden 写 `new_id=81` ⇒ **记录红（golden 编号）**，两条同因。

### §5 `trans.spelling / canonical_pairing`（#39）
```
[stdout] canonical by nodes     a= b= same_graph=None
[stdout] canonical by creation  a= b= same_graph=None
[stdout] FAIL: greedy::fuse failed
[stdout] FAIL: greedy::fuse_by_creation failed
```
⇒ **真缺陷**：`same_graph=None` 说明两条写法的规范形根本没合出来；正是真缺陷账第 ⑧ 条（`greedy` 规范顺序前提失效，`graph.cml:97-99`）。

### 仍旧"要什么读数"的 7 行
#6（归 Lead，元层/`src/`）、#24（poison，无读数不合并）、#32/#33（`exemplars` 两条，待单跑）、#38（`compile_bench.smoke`，等整层）、#40（`region_roots`，等整层 gauge）。
### §6 `exemplars` 的 `02` 与 `05`（#32/#33）：两条都红在 `/dump` 的期望行

```
[FAIL] 02_branch_shape_contract                             317.08 ms
[INFO] expected exit 0, got exit 1
[stdout] FAIL 02_branch_shape_contract/dump
[stdout]        expected: "        N15 [label=\"0\", type=\"DATA\", origin=<ORIGIN>, span=\"18:11-18:12\", srcfile=\"internal/exemplars/02_branch_shape_contract/program.cml\", value_type=\"int\"];"
[stdout] ok   02_branch_shape_contract/true-arm
[stdout] ok   02_branch_shape_contract/false-arm

[FAIL] 05_effect_order                                      698.11 ms
[INFO] expected exit 0, got exit 1
[stdout] ok   05_effect_order/nvm
[stdout] ok   05_effect_order/fvm
[stdout] ok   05_effect_order/simplified
[stdout] FAIL 05_effect_order/dump
[SUMMARY] total: 8, pass: 4, fail: 3, known failures: 1
```

⇒ **两条都是记录红（golden 的 `/dump` 期望行过期）**：`02` 的三个子检里 `true-arm`/`false-arm` 都 `ok`、只有 `/dump` 的 DOT 行不符；
`05` 的三个子检 `nvm`/`fvm`/`simplified` 全 `ok`、只有 `/dump` 不符。**产品行为未变**，差的是一条 DOT 行的 span/serialize。
**会不会自己消失**：**不会**——归 golden 所有者，`--update-golden` 或改期望行。