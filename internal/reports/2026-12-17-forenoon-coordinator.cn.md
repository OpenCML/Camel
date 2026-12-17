# 2026-12-17 上午协调者报点（北京时间 10:00 落笔；覆盖 06:00 之后的这一段）

上一页是 06:00 落笔（到 263 发布、批 75 落点）。本页从 06:00 之后记到 10:00：**264 发布**（06:58，尖 `53e2c767a7e5`）、**批 76、77、78 落点**、**265 被拒**（49 新红 / 32 新崩，未发布）、**归因二分定两族**、**D-1217-16 定"不回退 V3-1、往前修、语义级批单独一趟晋级"**、**批 79 落点 M79（`a8656410d4`）**、**265 重跑 → 265 发布**（`[records] 8704 cases, 265 red, 0 new, 0 new crash`，10:02，发布号仍是 **265**——被拒那趟不占号，我先前叫"266"的叫法作废）、**批 80 组队**（121/112/126/1412/batch A 换底 M79）；文档批 6a/6b/7（含一次引用未核导致的批 78 整批被拒）、126（`->first` 与 `find`/`any`/`all`/`first_of`）交回、121/112/123/1412/C5'/C6a'/C6b 齐备、122 冲突预演、110 根因、115 设计 + P1、132 在飞。

## 一、位置（落笔时）

```
integration 尖  5a2975b5e06a4ee561520682a3de4c6bc0469127（265 记录合并，10:05:28；第一父 a8656410d4（M79）、第二父 0d1f1279af5a；diff 仅 reports 两文件；批 80 未起，基 M79）
develop         a8656410d44f72a138866d9d533713db31cf0be4（**265 重跑发布**，10:02；M79 尖；tag promotion/265；265 首启 08:42 被拒、未动 develop）
publish 树      Camel-wt\publish-2（265 首启与重跑的发布树；原 publish 仍被 lane-stream-type 的 task-132 占着，见 §八）
```

## 二、晋级：264 与 265

- **264 发布**（06:58，job `20261216-223446-53e2c767`）：尖 `53e2c767a7e5`，tier fast、整树、backends all；`[records] 2026-12-17-promotion-264: 8692 cases, 273 red, 1 new, 0 new crash, 0/0 re-run timeouts green`；known 5 条带过；**1 条新红 `opt.commit_fault_shapes/fig5_rejected_commit.mnist_anchor_unreachable`**（先被拒、开卡 C-1216-113 后发布，卡表 `2026-12-16-promotion-reds-cards.tsv` 追加）；记录 `70b2f677f9`，记录合 `6d11972679`（06:58:12）。C-1216-113 已在批 78 修掉。
- **265 被拒（08:42:41；未发布）**：起法先在发布预检被挡一次（默认发布树被车道占，未测量、无 job）；08:35:08 改走 `publish-2` 起（job `20261217-003508-161b4e6b`，尖 M78 `161b4e6bc135`，run `20261217_083513_58304_uyee`）：**`[records] 2026-12-17-promotion-265: 8704 cases, 319 red, 49 new, 32 new crash, 0/0 re-run timeouts green`，verdict `new red and new crash` → 停报、不发布**；develop 仍 `53e2c767a7e5`、无 tag `promotion/265`、job 保留。带卡转红 5 条：`compile.loop_filter/loop_filter.nvm.nvm` → C-1216-124；`consistency.attempt/attempt.library.inline_opt.{fvm,jit,nvm,prl}` → C-1216-63（nvm SIGABRT 属 32 新崩，卡不挡崩）。C-1216-113 那条红消失；264 旧红无回退。
- **49 新红 / 32 新崩的归因（二分结果，数字对得上）**：
  - **V3-1 族（M76 `e4eb842594`，仅 V3-1、旧 fold 就红）**：`compile.join` 12（`openJoin` "A JOIN segment's result has a stream type but holds no stream value" SIGABRT，四后端）；`compile.effects_syntax` 三个 callback ×4（nvm `state/module.cpp(74) boxOf: box != nullptr` SIGABRT；fvm/jit/prl 连带）；`defun.widened_parameter.merged`（box）、`defun.effect_place_after_inline`（`nodevm.cpp(643) onCall: func != nullptr`）；`opt.progen8_arm/progen8_arm.inline_then_fold.nvm`；`opt.stream_fuse/stream_diff.range_count_find.opt`；`modules.nn/siamese_shared_encoder.devirtualize_inline.nvm`；`compile.fold_arms/fold_arms.after_inline_gate`；`opt.inline_cycle/inline_cycle.within_call_fold_then_inline`（**264 旧红**、`verify` 失败 "1 direct call left, got 4"；M77/M78 升成 SIGSEGV，故属 32 新崩，修后至少回到非崩）；`rnn_residual.*`（8 条 264 旧红，C-1216-63）。**新红 30 + 旧红升崩 1；新崩 23**。
  - **fold 族（M76 全绿、`ed65f5019f` 单笔即红）**：`generics.opt`；`control_data.unused_argument.opt.*` 与 `opt_twice.*`（8）；`simplify_crash`/`simplify_arm_write_lost`/`simplify_nested_function_effect_lost`（3）；`inline_reduce_in_folded_arm.inline_fold.*`（4）；`entering.positions.opt.nvm`；`generic_values.values.opt.nvm` = **18 条，新崩 9**。
  - `node_kinds_match_the_graph`（1 条新红）= 批 77 的 `ed65f5019f`（fold→`last_or`）+ 已准设计形状；测试 golden 迁移 `ff177539c3` 已交回（`085553_33156_749q` 绿），随批 79。49 = 30（V3-1 新红）+ 18（fold 族）+ 1（node_kinds）。
  - 二分过程：M76 全量 40 test → 21 红/19 绿；`ed65f5019f` 单笔 → 点名的 11 条全红、仅 `stream_diff.base` 绿；V3-2 `b83d2b7c26` 实测 **只修 `loop_filter` 四后端 + `stream_diff.base`**，两族都还红（我早先"V3-2 顺手修 M77 族"的假设作废）。
- **D-1217-16（taken）**：**不回退 V3-1，取消 40 分钟阈值**；V3 是已定设计；归因按二分、由钉住那条的车道急修；**32 个新崩溃清零即起 265 重跑**（新红有卡即可）；**修在产出处/归还时机（改计划归还点），不在 JOIN/eval 加保护性 retain**；`node_kinds` 等归因后定；**语义级批（V3 各笔、执行语义统一、循环交付这类）单独走一趟晋级，不与别的批同趟**（76 本该单独一趟；265 把 76/77/78 一起读才要二分；V3-2 起照办）。

## 三、合并队列：批 76、77、78、79

**批 76（V3-1）落点 `e4eb8425942b95f6562bbe4530840d6a1373b4eb`**（基 `6d11972679`，merge-seat-1，`--atomic`，1 条）：`lane/release-0-3-0-value-repr-v3-1 @ 63e6b6d845`；build 1017.5 s、总 1044 s；07:32:15 生成提交、07:35:21 推。之后 265 读到它的两红（90 延后、124）与两族大面积红。

**批 77 落点 `db380468e1df76e5aec7125617413f08babad961`**（基 `78fd0adf36`，8 条，`--atomic`）：103→`f440f5b655`、fold-split-rule→`ed65f5019f`、draft-fuse-ledger→`db9e83650f`、transpose-tiles-refusal→`694660577d`、106→`63f1591395`、autodiff-fuse-entry→`9d4c456c36`、loop-collect-summary-retire→`c0749ad31c`、101-tail→`81dce76de1`；生成提交 `db380468e1`（07:54:30）；build 460.5 s、总 487 s；07:57 推。语义来源两笔：`ed65f5019f`（`prelude.cml` fold→`last_or`，1 行 + plan/AST）、`f440f5b655`（`builder_control.cpp` `collectLoopAppends` 不再对 `body->returned` 早退）；其余笔不改 src 行为。

**批 78 首次被拒（08:16:34，RC=2，未推、无半成品、白编 build 355.5 s）**：名单 113、91、A2–A4、114、86/100 全并，`--atomic` 在 `check-doc-links --citations` 拒（14 条行号式引用，来自文档 6b 的 C-1216-117 文字；钩子不跑 `--citations`、合并批的门跑）→ C-1216-125 文档枝把 14 处改 `path#Symbol`（`compile.cpp#compileRuntimeGraph` 等），`--citations` 1089/1089 绿，08:17:07 推 → `605275d924eb`。

**批 78 重跑落点 `161b4e6bc135fbb15037eeb0ec009656e6e99e88`**（基 `605275d924eb`，08:20:08 起、08:27:39 RC=0；`--atomic`；build 71.4 s 复用增量槽、总 451 s）：**M78**，树 `0c4c95c6ca66528635ef2dff95675b0c45e61b4f`，五条：113→`61d65bf09a`、91→`f64410befc`、A2–A4→`8a1b83b5fc`、114→`bd7f2d0816`、86/100→`eab876d3df`，生成提交 `161b4e6bc1`（第二父 `1409f14258`）；diff 21 文件 +1223/−865；moved-entries 8484→8489；traces 13 笔/0；guards 全在 cap 下（internal 294/300、83491/85000、layer-includes 22/22、edge-kind 49/49、operator-uri 133/133、ruleset-module-surface 1/1）；coverage-table 重生成（1631 行）。**归属我验**：五条 pin 对 M78 `merge-base --is-ancestor` 均 rc=0，M78 第二父 = 生成提交。08:29:02 推成。**M78 是 265 读到的尖**；它的 113/91/114/A2–A4/86/100 各自读数见 §四。

**批 79（重新组队后，D-1216-56：V3 修复单独一趟 → 265 重跑单独）落点 `a8656410d44f72a138866d9d533713db31cf0be4`**（基 `161b4e6bc135`，2 并，`--atomic`，09:41 起、09:50:43 推；build 116.1 s、total 368.6 s、RC=0、generated current、guards 无越界；`check-internal-files 294/300`、`check-internal-lines 83491/85000`；moved-entries `8489→8489: 0 added, 0 removed, 0 moved`）；first-parent：`161b4e6bc1`（M78）→ `3869e97da0`（Merge fix，第二父 `067d527743`）→ `f2b7333a79`（Merge golden，第二父 `ff177539c3`）→ **`a8656410d4`**（第一父 `f2b7333a79`、第二父 `8d323eadf6` generated-on-merged-tree；`coverage-table` 重生成、docs 参考表重生成）；**M79**。归属已验：`merge-base --is-ancestor 067d527743 a8656410d4` rc=0、`ff177539c3` rc=0；push `161b4e6bc1..a8656410d4` rc=0；`ls-remote` 推后 integration=`a8656410d4`、develop=`53e2c767a7e5` 未动。
- 组队：① `lane/release-0-3-0-counted-plan-rows-fix`（lane-oper-guard，基 M78：`b9d897c00d` 摘入 V3-2 + `027ddf00e7` JOIN 段结果随 JOIN 保留 + `502f1fe837` 读结果持有随 carrier 链传播；4 文件 +79/−21 + 1 文件 +31/−21）；② `lane/release-0-3-0-fold-last-or-counted` **取消**——lane-streams 先独立诊断出同一形状（`control_unused_argument.opt` 计划 `value 15 LOOP copies 4 uses 5`，give 在 15/16/17/18/20）、`502f1fe837` 把 fold 族 18 条一起收（见 §四），不交单独枝；③ `lane/release-0-3-0-node-kinds-golden @ ff177539c3`（测试枝，`graph.plan.toml` +7/−7，读数 `085553_33156_749q`：42 test / 41 pass / 0 fail / 1 known；ast-hashes 0 stale）。**不含** 121/112/123/1412/C5'/126/122/110。基 `161b4e6bc135`，merge-seat-1 `--atomic`；落点即起 **265 重跑**（merge-seat-2，`publish-2` 发布树；重跑时不动 integration，只让 80 组换底读数）。
- **首启 09:28（pin 枝尖 `502f1fe837`）→ 09:30 叫停、取消、未推**：merge-seat-1 在 `502f1fe837` 上的 51 条并集读数（`092555_44584_4vzp`，53 条）51 绿 / 2 红（仅 `node_kinds` golden 待并、`inline_cycle` 回 264 旧 verify 红）——32 新崩清零、49 新红全消、fold 族 18 条全绿；我据此发 pin，批 79 于 09:28 起（merge 预演 `b7ef7eb188`→`75a4875fe418`，build from scratch 到 79/960）。**同刻 lane-oper-guard 的全名单读数（`092614_63916_7t58`，438/413/25/4 signal）暴露 16 条新回归**：`compile.ref :: ref.var_param_read_after|not_written|read_before|twice` ×4 后端（nvm SIGABRT + fvm/jit/prl 连带 diff）——**全是 slow 层**（`ref.plan.toml` 第 956 行后 `tier="slow"`），所以 265 的 fast 红表里没有它们；`502f1fe837` 引入。同名单里的 `ref.fold_takes_its_initial.count.nvm` 与 `stream.interval_loop_not_materialised` 经 lane 在**干净 M78 基测**（`093220_48064_mww0`）证实 **M78 已红**（前者 `released=0 live=1 disposed=1` C-1216-90；后者 `ReturnTypeMismatch int.. vs int`），不是回归、允许红。**51 条并集没覆盖 compile.ref 的慢层 var-param 4 个 case，所以首启前没看见**。我 09:30 叫停 → seat `job_kill`（日志停在 `[79/960]`）→ `-Cancel` 收残留 remote（pid 35332，`state=cancelled exit 10`）→ seat 原子复位 `161b4e6bc135` clean、无推、无半成品；`integration=161b4e6bc135`、`develop=53e2c767a7e5` 未动。
- **修回归 → 新尖 `067d527743`（第 4 笔）**：根因 = `handedBackPlaceOf` 的 `std:op/access`（把调用返回的 `var` 位置交回）走 carrier 分支后，读结果 `takesIt` 持有一份但下游读只记到"位置"值（`carried`），读结果自身 `further` 没记 → 在产出点归还；修法 = 该分支同时把读结果自身加入 `further`（+7 行，不撤 carrier 笔）。读数：`compile.ref` 整计划 + `compile.stream/stream.interval_loop*`（`-Tier all`，`093224_9996_y1gq`，141 条）：**139 绿、2 红 = 上面那两条 M78 已红**；`var_param_*` 16 条全绿。**最终验收 `093501_11596_wyh3`（21 计划 441 条 `-Tier all`）：429 绿 / 12 红 / 1 signal**，12 红逐名全是既有：`stream.loop_state_consumes`、`stream.map_three_owners`（264 红）、`rnn_residual.*`×4（264 红 C-1216-63）、`inline_cycle`（264 旧 verify）、`node_kinds`（golden 在批里）、`ref.fold_takes_its_initial.count.nvm`、`stream.interval_loop_not_materialised`（M78 slow 红）、`compile.var_param_function :: var_param.hot_stages_timed_{queens,permute}`（264 红，permute SIGABRT = 那 1 个 signal）。**批 79 新 pin = `067d527743` + node-kinds golden**，seat-1 起（先在尖上复跑 53 并集，白名单过关再并）。另 lane 更正：`stream.loop_state_consumes`/`map_three_owners` **未转绿**（之前只是没被选中）；`rnn_residual.*` 4 条与 `rnn_residual_one_round.*` 4 条均仍红（264/265 旧红，源码语义错 `StreamInValuePosition`/`TypeNotIndexable`，非计划、非崩）。seat 复核 B（`093757_55500_xzm4`，ref+stream 全 265 条，`-NoBuild -Kind lane`）报 `ref.content_survives_collection.{fvm,jit,prl}` 3 红——同尖 lane 441 条里这 3 条是过的、nvm 在 B 里跑了 18.94 s（负载 31.7），正在定点重跑 3 条判定：`acc79-C`（`-Entry ref.content_survives_collection/*`、`-NoBuild`）**4/4 绿**（nvm/fvm/jit 各 16–17 s、prl 0.4 s，负载高）→ B 的 3 红判为瞬时假红（同尖常跑在 A/441 里都过），按白名单过、起批 79。

**批 79 落 → 265 重跑（发布号仍是 265）发布**：`--atomic` 09:41 起、09:50:43 落（`a8656410d4`）；seat-2 09:51:26 起 `promote.mjs start --publish --publish-worktree publish-2`，job `20261217-015126-a8656410`（`[number] promotion 265: develop's tags 264, reports of the measured tip 264 (taken from tags)`——号取自 develop 的 tag，被拒那趟不占号，**我先前叫"266"的那趟实际是 265 重跑**）。读数 run `20261217_095133_49328_f1xa`（测得 M79，tier fast 整树 8704 cases、backends all）：**`[records] 2026-12-17-promotion-265: 8704 cases, 265 red, 0 new, 0 new crash, 0/0 re-run timeouts green`**，verdict `no new red`；build 15.1 s、test wall 276.4 s、elapsed 10m47s。**红表结构**：264 表 273 行 → 265 表 265 行（270 failed in layer、5 known、265 left in table）；**264 表里的 8 行已转绿**（`autodiff.fold_statement_keeps_the_fold.{nvm,fvm}`、`graph_function.return_in_a_loop_or_a_lambda_is_not_the_blocks`、`rules.accuracy_scalar_{expm1,log1p}_rule`、`opt.commit_fault_shapes :: fig5_rejected_commit.mnist_anchor_unreachable`、`runtime.graph_draft_ledger.never_rises`、`transforms :: transpose_refuses_a_device_value_by_name.nvm`），**265 表里没有一行不在 264 表内**（`in 265 not in 264` 空·我核过）；首启 319 红 = 表内 265 + 表外 54（49 新红 + 5 turnedRedWithCard）→ **表外 54 行全消、表内 265 行与首启表内 265 行同一集合**（`retry rows not in refused: 0`）、32 新崩全消。**白名单项实测**：`node_kinds` 绿（golden `ff177539c3` 进 M79）；`loop_filter`、`attempt.library.inline_opt` 绿（V3-1 修）；`inline_cycle` 回 264 旧 verify 红（非崩）；`var_param.hot_stages_timed_permute` 仍 SIGABRT（264 旧红、带卡）；`rnn_residual.*` 4 条在表内（C-1216-63 旧红）；slow 两条不进 fast 表；GPU 观测行按豁免跳过；`feat.tools.cpu_report_termination :: runner.timeout_records_the_cpu_of_a_busy_case` 在负载 53.31 下红（测试自打 `progress null`）→ 按 0 new 判（`0/0 re-run timeouts green`）。**发布**：push develop `53e2c767a7..a8656410d4` 成；随后核 `origin/develop` 瞬断（`[publish-error] after the publish origin/develop is unreadable, not the measured a865…`，10:02:08）→ tag/record 枝当时未推；seat-2 按 `promote.mjs publish --job 20261217-015126-a8656410` 补推（10:03:58–10:05:28，`PUBLISH_EXIT=0`）：**`develop = a8656410d4`、tag `promotion/265` = `a8656410d4`、record 枝 `record/promotion-265-a8656410d44f` = `19edd81d4a`（records `0d1f1279af5a` + durations `19edd81d4a`）**；并按 264 同路径，工具在 publish 尾巴自动把 records-only merge 落到 integration：**`5a2975b5e06a`**（第一父 a865、第二父 `0d1f1279af5a`；diff 仅 reports 两文件；`[publish] the records of promotion 265 landed on integration as 5a2975b5e06a`；`[verdict] published a8656410d44f to develop (promotion 265)`；`[card] publish: 0 of 0 new red(s) owned by a card`）；`the next promotion counts from it`（下次 266）。**结论：265 发布，0 新红、0 新崩；"不回退 V3-1、往前修"成立。**

## 四、车道交回 / 在飞 / 新分派

**交回在手（按批等位；批 80 的五支已在 M79 上换底 + 各跑 1 趟点名 Release 复读，未推）**

**批 80 = 循环/流交付语义 → 266 单独**（D-1216-56；五支都基 `a8656410d4`，`-Build release -Backends all -Tier fast` 点名复读；均 0 新红 / 0 新崩）
- **C-1216-121**（lane-oper-guard，`lane/loop-stream-delivery-c1216-121 @ 9f37c2d9dc`，2 笔）：`loop_filter` JIT 与 NVM 一致（`x64_backend.cpp#loopRoundsOf`、trampoline 等）；换底 `range-diff` 两笔 `=`；新读数 `095231_5520_1ke5`（fast 32 条）**32/32 绿**、AST 0 stale。
- **C-1216-112**（lane-streams，`lane/loop-stream-delivery-c1216-112 @ 9ab85928a5`）：流空间 EACH 收尾；新读数 `095651_49932_sjzy`：192 total / 183 pass / 8 fail / 1 skip；8 红逐名全在 264 表（`each.range_rounds_are_walked.{nvm,fvm,prl}`、`each.imported_stream_for_walks.*` 4、`each.race_reports_the_fault_before_the_winner_not_the_lowest_round.parallel.prl`）。
- **C-1216-126**（lane-streams 换底/复读，`lane/loop-stream-delivery-first @ 4dc23e4946`，8 文件 +329/−2；6 新条目/5 case/14 声明副本）：`->first` + `find`/`any`/`all`/`first_of`；新读数 `100045_12264_l9uw`：643 total / 350 pass / 5 fail / 288 skip（287 back end not selected）；5 红 = `stream.loop_state_consumes`、`stream.map_three_owners`、`each.race_reports…parallel.prl`、`each.range_rounds_are_walked.fvm`、`each.imported_stream_for_walks.fvm`，**全在 264 表**；`stream_diff.range_count_find.opt` 转绿；`docs/stdlib-reference.md` 需合并位重生成。
- **1412 批 3**（lane-loop-delivery，`lane/loop-stream-delivery-batch3 @ 3852aedf45`，20 文件 = 18 benchmark + `fannkuch_v1_original.cml` + AST）：换底 0 冲突、`range-diff` `=`；新读数 `095357_40788_34s5`：**148 total / 136 pass / 12 fail / 0 crash**；12 红全在 264/265 两表；两条旧红 `benchmarks.rq3.loop_output_times_weight`、`tuple_state_while_loop` 按 D-1217-14/15 归 C-1216-115 的 P4a/P4b；AST 5731/0 stale。
- **batch A**（lane-streams，`lane/loop-stream-delivery-batch-a @ 6945c5e3be`，2 笔 `283b717afd`、`6945c5e3be`，**叠在 126 新尖 `4dc23e4946` 上**）：读数待报。
- 旁注：`rnn_residual.nvm`/`rnn_residual_one_round.nvm` 在 M79 仍红（`forward_only live_blocks=-6`、`bytes -69720/-69648`；264/265 表内旧红，现象同 `C-1210-1445/1448/1449` 的 forward_only 为负族）→ 不挡 80；126/batch A 的换底由 lane-streams 代做（`libcamel-s9`/`libcamel-s2` 树），lane-stream-s3-fuse 不再动 126。
- 换底/复读期间撞出的：`libcamel-s9` 的 `-NoBuild` 残差跑因该树无 build 被 `exit 4` 拒（`b80-first-residual.log`）——无事，未动尖。

**批 81 = 测试/规则/文档 → 267**
- **C-1216-123**（lane-misc，`e8a4f4393c`）先落；**C6b'**（lane-moved-witness，`d7f5fac844`；只合这条）；**C-1216-122**（`2ca37a6470`，在 123 落点后；与 123 冲突预演 `D:\Temp\c1216-122-123-conflict-plan.md`）；**C-1216-110**（lane-rule-engine-b，`84722d16bc` 7 笔，换底 M79 + 1 趟点名读数中）；**task-82**（lane-prl-each，`ac9defb904`，换底 M79 中，之后 `-NoBuild` 复核 + AST 对齐）。
- **C-1216-115 P1**（lane-on-place，`lane/release-0-3-0-nested-loop-cut @ d3099f98d8`，1 笔，3 src + 4 test +1038/−532；读数 `092314_61524_bs40` 42 条 36 绿 / 6 红全基上红 / 0 signal；六计划子集 395/355/40/0 signal、new fail=0；P1 用了 17 次 Release 构建，预算超标已记）→ **批 83**；P2 在 `lane/release-0-3-0-nested-loop-cut-p2`（`262452220f`；`split_loop_in_loop` 过 loop 拒绝后撞 `forward/a port` node 4 = 它自己的 P2 构建 bug；已批 1 次诊断+修构建（≤3 次迭代 + 1 终读），仍红则冻结交回根因页；task-135 保持 in_progress）；**119 未起**（与 115 共用残差 plan）。
- **C-1216-124（V3-2）**随批 79 落（`b9d897c00d`→`067d527743`→M79），90 延后待追认。
- **node-kinds golden** `ff177539c3` 随批 79 落（M79）。

**批 82 = C-1216-132（stream-ending-value）**
- **C-1216-132**（lane-stream-type，树 `publish`，基 `78fd0adf36`、49 脏文件）：5 处修（`stream.cml` `!!` 助手；FVM/JIT 状态读 region opener 顺序；`ending` 不纯/效果序；本地写流保 open 类型；PRL `openRegion` 先起 recipe 程序 run）；09:38–09:57 仍在 `publish` 树迭代（`builder_call.cpp`/`exec_plan.cpp`/`builder_diagnostics.cpp` 等，读数 `094059_35444_buuh`）；未交回；`rnn_residual.*`/`rnn_residual_one_round.*` 仍红（264 旧红、非计划）；`publish` 树仍被它占着，交回后让出；`publish-2` 是发布树。

**其他在飞/待办**
- **C-1216-108**（lane-prl-race，task-137）：在飞（无新读数）。
- **C-1216-118**：定义已给（`(loop …)->last` 的 `core.range` 出口读法传播、不动 loop 自身状态口径）；排 110 之后、不并入 110。
- **C-1216-119**：未起（与 115 共用残差 plan；撞 `backward/a port` 提前）。
- **fold 族诊断**（lane-streams，树 `fold-last-or`）：独立得出同一根因；**不交独立枝**；`fold-last-or` 现停在 112 新尖（`9ab85928a5`）可交回清树；交回页 `D:\Temp\c1216-127-fold-root-cause.cn.md`。

## 五、卡、回执与裁定

- **D-1217-14**（taken）：C-1216-121 approved；1412 两旧红进 0.3.0、并入 C-1216-115 设计。
- **D-1217-15**（taken）：C-1216-115 设计批准；一条规则（循环只切一次、残差进最内层作用域、递归）；P1→P2→P3、各 1 趟、119 独立共用残差 plan；**验收 = 端到端 `grad`/`vjp`**；P4 紧接 115（P4a 有限循环 + 终结读者含 `first`、P4b transpose、P4c 无切向 state；不延后）；设计稿进 `internal/work/release-0-3-0/`。**设计稿已拷入文档树待批**（`autodiff-nested-loop-cut.cn.md`，34339 B）。
- **D-1217-16**（taken）：见 §二。
- **新卡（报点随 backlog 落行）**：C-1216-127（265 被拒事件；根因已钉：读结果经 carrier 转发时持有在首个 carrier 归还，修 `ValueUses` 沿 carrier 链传播）、C-1216-128（prl 流 EACH 故障传播，`PassInternalError`；探针 `090331_13604_xh7y`，nvm/fvm 正常报故障）、C-1216-129（`showcase_d4` `search.*.prl` 4 条 `PassInternalError 0x0400000C`，slow 层；与 132 的 PRL `openRegionOnTaskflow` 一类疑同源，待 132 落批 82 后复核）、C-1216-130（`showcase_i2` `diffusion_step.gpu.denoise` `i2gpu gap=9.299583e-11`，slow 层）、C-1216-131（`#on(tiles::gpu(0))` 区域内 loop 用 `prelude::last_or`/`fold` 被拒：`std::struct/is_empty_arr,last_arr` 无设备程序；task-82 c2 迁移观测）、C-1216-132（stream-ending-value，此前无行）；**C-1216-114/115/118/119/121/122/123/124/125/126** 行首落/续更；114/91/100/86/108/110/112/113 等续更。
- 决策者待回/待追认（按默认继续）：3b 四问（lane-fmt 空位）、S4（task-65）、C-1216-93、108/118/119 排法/归属、V3-2 的 90 延后确认、T3 编码、`gate-static` 16 条旧账、publish 树归属（`publish` vs `publish-2`）、showcase 迁移（task-82）与 C-1216-129/130 的口径、C-1216-128 卡行。

## 六、构建账与口径

- 批 76：1 趟（1017.5 s）；批 77：批 build 460.5 s（总 487 s）；批 78：首趟白编 355.5 s（被 `--citations` 拒、整批复位、0 推），重跑 71.4 s（总 451 s）；**265 首启：build 15.1 s、test wall 207.8 s、总 7m33s（被拒）**；**批 79：build 116.1 s、总 368.6 s**；**265 重跑：build 15.1 s、test wall 276.4 s、总 10m47s**（首启 08:35:08→08:42:41；重跑 09:51:26→10:02:14，publish 尾巴补到 10:04:55）。
- 二分账（merge-seat-1）：M76 全量 40 test 一趟（build 0.2 s `-NoBuild`、plan 9.3 s、总 42 s）；`ed65f5019f` 一趟（build 49.1 s、plan 10.5 s、总 85 s）；M76 点名 11 条一趟（build 0.2 s、plan 9 s、总 42 s）；V3-2 点名一趟（build 85.5 s、plan 13.8 s、总 121 s）。**均为定点 Release、不跑全层**。V3 修枝读数：`027ddf00e7` 并集 `092015_31276_wm95`（build 23.8 s、plan 16.0 s、总 76 s、墙钟 112 s；53 条 12 绿）；`502f1fe837` 并集 `092555_44584_4vzp`（68 s、53 条 51 绿）；lane-oper-guard focal `092436_33012_ax4w`（24 条）、全名单 `092614_63916_7t58`（438/413/25/4 signal）、`027ddf00e7` 全名单 `090629_44832_wbms`（412/372/40/29 signal）。
- 车道读数：121 两趟（`075020_3696_rujy`、`075751_65112_fu8q`）；112 两趟（`082154_39368_t7ww` 已够）；122 三趟（首趟 clang-format 折注释致 `grammar.reference_in_step` 红、作废；`080458_58380_wamp` 146/121/0；M78 最终 `083349_62756_7j1q`）；123 一趟（release 208.7 s；citations 随 125 修后干净）；110 两趟；126：`090104_55808_jr3h`（all-backends）+ `090444_63468_0yi7`（9 计划终读）；1412 批 3 换底前 `082137_33056_kunm`；C6a'/C6b' 各 1 趟；node-kinds `085553_33156_749q`；lane-oper-guard `v3fix-release.log`（`090629_44832_wbms`，build ~50 s？）；lane-prl-each task-82 规划读 `090351_36692_wnrt`（slow 层 5 计划）+ 基测 `092839_61232_fvyw`（M78，25/25 红——`#gpu` 已撤，基上不可归因）；132 首读 + 在起 1 趟。批 79 首启白编到 79/960（取消，无推）。
- 口径：`-NoBuild` 仅在安装匹配当趟指纹时用；读数逐名对 264 表；`--citations` 在文档批推前必跑（0 才推）；不 `--no-verify`；不跑全层；合并批只合、读数由晋级整层核；slow 层只在点名计划/已有整树读数的慢红清单里用（task-82 是点名计划，先做基上核）。

## 七、落笔时在飞 / 下一批候选

- **批 80 = 循环/流语义（121 `9f37c2d9dc`、112 `9ab85928a5`、126 `4dc23e4946`、1412 `3852aedf45`、batch A `6945c5e3be` 叠 126）→ 266 单独**；**批 81 = 测试/规则/文档（123、C6b'、122（123 后）、110、task-82）→ 267**；**批 82 = 132（stream-ending-value）→ 268**；**批 83 = 115 P1（+119 若起）→ 269**；118 排 110 之后。次序按 D-1216-56 语义级分开；同语义级的并在一个批里、一趟晋级。**批 80 五支的换底/读数已在 265 重跑期间做完（未推），265 发布完即可起（merge-seat-1，基 M79）**。
- 文档批 8（10:00）：本页、backlog 行、`autodiff-nested-loop-cut.cn.md`、各事项 history 追加、`reports-index` 重生成；推前 `--citations` 0。
- 旧枝清理（>100 落后、无主）按规则 18 待办。

## 八、我自己这一段的错

1. **文档 6b 推前没跑 `check-doc-links --citations`**：14 条行号式未核引用（C-1216-117 文字）→ 批 78 首次 08:16 被拒，白编 355.5 s、整批复位、推后 12 分钟（修：125 文档枝 08:17 推 `605275d924eb`）。**此后推前必跑 `--citations` = 0**。
2. **把发布树 `Camel-wt\publish` 借给车道**：lane-stream-type task-132 自 07:40 占着 publish（38 脏文件在办）→ 265 首个起法 08:31 预检被挡、无 job、未白编；改 `publish-2` 08:35 起 265。车道 WIP 一字未动；记我账（树归属待定，见 §九）。
3. **批 A 排序早于 `->first` 落地**：task-64 交回我只按"each arrived 完成"收、没核 `find`/`any`/`all`/`first_of` 库函数半 → 批 A 29 个 `UnresolvedReference: 'first'`，持住换底、开 C-1216-126。教训：收 S3a 逐项对 D-1216-41 清单核。
4. **批 79 名单出过几版**：先排 122/123（同文件冲突）；C5'/C6a'/C6b 预检发现平行换底、只合 C6b'；D-1216-16 后又改成"V3 修枝 + fold 修枝 + node-kinds golden 单独一趟"，123/122 改 81/82。预检先发现、未起错批。
5. **我判 V3-2 会顺手修 M77 族，实测只修 `loop_filter`**：二分读数打掉我的假设（两族覆盖面比我估的宽）；也因此 76/77/78 一起读的归因工作拖到 09:10 才钉死。以后语义级批一落一晋级，不叠读。
6. **110 的 SIGSEGV 一度疑 V3-1 新崩**：基侧两验定它自有 bug，未误撤、未误卡。
7. **265 让 76/77/78 同读（D-1216-56 的直接教训）**：是我排批时把语义级三批叠到同一次晋级里；D-1217-16 明令 V3-2 起语义级批单独一趟，79 起照办。
8. **批 79 首启的修正枝带 17 条回归，我没在 pin 前看见**：我只看 merge-seat-1 的 51 条并集（它覆盖 265 的红），**没让读数覆盖改笔会碰到的整计划**（`exec_plan.cpp`+`operator_call.h`+`nodevm.cpp` → `compile.ref` 整计划、`compile.stream` 整计划），`ref.var_param_*` 16 条 + `ref.fold_takes_its_initial.count.nvm`（`502f1fe837` 引入）与 `stream.interval_loop_not_materialised`（V3-2/JOIN 引入）不在并集里 → 批 79 起了 2 分钟、编到 79/960 才被 lane 自己的全名单读数叫停；白编 79/960、无推、seat 干净复位。**教训：pin 前 "并集红 + 改笔触及计划的整计划" 两组都要有一趟读数**；已在下一 pin 的验收名单里写明。
9. **V3 修枝的全名单读数我自己先只看了 focal 23/24 与并集 51/53，没等全名单（438 条）就发 pin**：全名单 25 红里那 17 条回归是同一拍出来的；顺序应为先读全名单、再发 pin（或至少 pin 里写"等全名单"）。
10. **批 79b 起批前复核 B 的 `ref.content_survives_collection.{fvm,jit,prl}` 3 红**：同尖 A（53 条）与 lane 最终 441 条里这 3 条都过，定点重跑 `acc79-C` 4/4 绿（nvm/fvm/jit 16–17 s、prl 0.4 s，负载 min1m 31.7）→ 判瞬时假红（B 里这 3 条 80 ms 就 exit 1 而 nvm 跑 18.94 s，原因未追到，疑同槽并发构建/负载）。**教训：单趟红 vs 同尖另一趟绿时先定点重跑 ≥1 次再判回归；读数要与负载一起看**。

11. **把 265 重跑叫成"266"**：我按"被拒一次就加一"推号，工具编号却是 `[number] promotion 265: develop's tags 264 …`（从 develop 的 tag 数，被拒那趟不占号）→ 消息、报告、指令里的"266"全改成"265 重跑"；下次以 `[number]` 行为准，别自己数。
12. **把 126 的换底派给 lane-streams，越了车主界**：126 的枝主是 lane-stream-s3-fuse（当时 idle）；我让 lane-streams 代做换底（用了 `libcamel-s9` 树），属规则 12 的一条枝两人碰的边——实际没撞（lane-stream-s3-fuse 未动），但派工应先派枝主或明说"代管"；已令 s3-fuse 不再动 126。

## 九、未决（等决策者 / 负责人）

- 90 延后（V3-2）追认；C-1216-126 的投影+库口径（`first_of` 新定义、`each arrived` 流空间并行首达归 C-1216-40）追认。
- 3b 四问（lane-fmt 空位）、S4（task-65）下一步、C-1216-93、108/118/119 排法与归属、P1 细节（`first` 并 P4a）。
- `gate-static` 16 条 plan-inventory 既有账（110 交回旁注）。
- publish 树归属：lane-stream-type 让出后回默认 `publish`，还是以后就用 `publish-2`。
- 批 80 组队已定（121/112/126/1412/batch A → 266 单独）；待裁：`115 P2` 撞 `forward/a port` node 4 若是 119 形状则 P2 停到 P1 落点后怎么排；`rnn_residual.nvm`/`one_round.nvm` 的 `forward_only=-6` 旧红（V3 修枝后仍在；1412 读数旁注）归 C-1216-63 原卡还是新开卡；showcase C-1216-129/130/131、126 的 `each.*` 5 红（264 旧红）是否归 128 同族、C-1216-124/127/128 卡行。
- 旧枝清理做不做、什么时候（八条 >100 落后：`lane/release-0-3-0-on-place-c2` 134、`rule-engine-a-3a` 110、`rule-engine-a-3b` 110、`seq-streams` 129、`value-repr-v3-counts` 136、`test-corpus-audit-b-c6a` 130、`test-corpus-audit-b-while-migration` 130；等 80/81 落点与工作树释放后按规则 18 走）。

## 十、下一段（10:00–14:00）

- **批 80（121/112/126/1412/batch A，循环/流语义）→ 266 单独**：265 发布完即起（merge-seat-1，基 M79 `a8656410d4`，尖 `5a2975b5e06a` 上合；五支换底/读数已就，batch A 读数等 lane-streams 交回）；266 落点后按 0 新红/0 新崩核；若被拒逐名归因、按 D-1217-16 往前修、新红开卡。
- **批 81（123、C6b'、122、110、task-82）→ 267；批 82（132）→ 268；批 83（115 P1，+119）→ 269**；按 D-1216-56 一批一趟晋级；123 先落、122 在 123 落点后。
- 115 P2（`lane/release-0-3-0-nested-loop-cut-p2 @ 262452220f`）1 次诊断+修构建：绿则最终 1 趟点名，仍红则冻结交回根因页；118 设计→修（110 落点后）；1412 两旧红在 115 P4a/P4b 收；`rnn_residual.*` 旧红定卡属。
- 文档批 8 落点与 `--citations` 核；卡表/backlog 续更（下次 14:00 报点）；lane-stream-type 让出 `publish` 或定 `publish-2`；旧枝清理；`fold-last-or` 树交回后清。
