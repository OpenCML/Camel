> 2026-12-31 留存清理（internal 过行帽）：本文件 2026-12-30 前的条目正文已归档到 `Camel-Archive/internal/work/lines/release/history.md`（sha256 `a669adf17269d75b52ac34aee12ae4932da7107fd8d92246e14a9be58436e185`），逐字内容在提交 `7c3b5de1cb09a941be12c94ac9408416d5cf0a40` 及更早；本文件只保留 2026-12-30 起的条目，并在下面留下归档部分各关卡的标题行（`lines` 由标题行识别已关的卡），此后只追加。

## 2026-12-24T13:20+08:00 关卡 C-1216-479（7274e84408）：落文档枝（7274e84408 并 e28d01f702 等）：68 项表 48/15/4/1/0；无卡缺口 10 项已列（#11/#23/#34/#35/#45/#49/#53/#54/#60/#68），按 D-1223-65/76 无卡缺口列出先不开卡（卡面旧句“缺的各有卡”按 D-1223-65/76 解释）；guards 0、doc-links 1251/1251、traces 0
## 2026-12-25T00:44+08:00 关卡 C-1216-658（1949e243cd）：快车道落 1949e243cd（C-650/630/658 同批）：DEFAULT_LAYER 加 -Jobs {jobs}；--jobs 16 随层命令；doc 一致；自测过
## 2026-12-28T23:35+08:00 关卡 C-1216-1052（f0b31136c9）：1052 落 f0b31136c9cb（22:49:46 单枝批）；重录的生成物与 ast_hashes 随尖；它带来的 when 行号红已由 1077 修。

## 2026-12-30T02:05+08:00 398 落定：new red → 未发布；新红 1 条开卡 C-1216-1175 并改卡表；记录落 internal/reports
- job `20261229-164822-2d9e85a9`（pin `2d9e85a9ac57`，elapsed 70m12s，00:48:22→01:58:34）；verdict = new red → **未发布**、develop 仍 `b280f29c101c`；无 `record/promotion-398*` 枝；记录由协调者取进 `internal/reports/`（`2026-12-30-promotion-398-reds.tsv`、`.record.json`；durations 留 job 目录）。
- **D-186 原句**：`0 red(s) turned red this reading under an existing card: `（空列表，工具不打印；turned_red_with_card=[]）；读数 total 10473 / pass 10375 / fail 39 / skip 56（397 底 47 红）；new_reds=1、new_crashes=0、vanished_reds=8、unread_reds=2、attributed_reds=0。
- 唯一新红：`modules.autodiff_library_reverse autodiff.grad_after_inline.jit`（首跑 20.26 s 超时、load 145–153 → 重跑 10.93 s exit 0；failures `differs from …nvm: exit_code` / `stdout_normalized`）。表行挂 `C-1216-1137` 但该卡已关（不做）= spent → 判 unattributed；**开卡 C-1216-1175**，并把 `2026-12-29-promotion-reds-cards.tsv` 该行 item 改为 C-1216-1175；派 lane-p6-audit（与 1167 同区）。
- vanished 8：`compile.diag_json/pass_internal_error_stage`、`compile.module_imports/imports.d6_rgir_port_names`、`modules.rules_quant` 4 条、`opt.generic/broken_graph.commit_validation`、`opt.screens/generic.effect_order_folded`；unread 2：`feat.tools.cpu_report_termination/runner.timeout_records_the_cpu_of_a_busy_case`、`opt.commit_fault_shapes/fig5_rejected_commit.mnist_anchor_unreachable`；gpu 未读。
- debug-info 编译 exit 0、3921 s（BUILD_SECONDS=3338.5、steps=793）。

## 2026-12-30T02:28+08:00 D-1230-18：398 不发布（新红＝工具误判，已修）；398 记录写明；重起晋级等批 38 落定
- 398 新红 `autodiff.grad_after_inline.jit` 确认是测试工具误判：旧重跑波次把「自己超时」放第一波、并行于参考的「自己超时」重跑，jit 重跑 10.93 s 先完，就和 nvm 首跑被杀的读数比了（jit stdout 三行全对、exit 0）。工具修在 fsh-dev（`9a19996ec6` 重跑按依赖分波；`49e120642d` 并入尖，`18854e169b` 已是尖的祖先）；用旧工具稳定复现误红、新工具 4/4 绿。**398 不发布**；`2026-12-30-promotion-398-reds.tsv` 头部加注写明该红是工具误判，release history 记此；398 job 目录与树保留。
- 点名重读（D-1230-17）仍跑一次（398 的 retained 发布装 `2d9e85a9ac57`，三后端，一次）：三格绿即关 C-1216-1175（记工具误判、非代码）并删卡表该行。
- 重起晋级：**批 38 落定、`18854e169b` 在尖之后，立刻从那个尖起 399（`--publish`）**，中间不再等别的批；399 起跑后再合后面的批。旧 399（pin `017bda34bd`，02:03:39 起）取消。

## 2026-12-30T02:36+08:00 D-1230-19：1175 关卡（工具误判，非代码）；399 不取消、跑完；1173 只留打印；1174/626 照做
- C-1216-1175 关（`lines.mjs close`，result：测试工具误判，修 `9a19996ec6`/`49e120642d`）；卡表 `grad_after_inline.jit→1175` 行删；旧 399（pin `017bda34bd`）不取消、不等批 38、不为换工具重起；它带旧工具时若有新红，先看是否「重跑通过、只报与对比项不同」，是则点名重读那一格再下结论。
- 1173 只留缓存目录打印行 + 注释（不加中间档，阈值不动）；1174 照做（只检查编译的轻编法）；626 不换底入批 39。

## 2026-12-30T02:52+08:00 1127 旧枝判：内容已在尖，不合并，删本地旧枝
- `lane/C-1216-1127-body-resource-one` @ `d22587b261`（12 小时没人动，警报）：卡 C-1216-1127 已关；内容已在尖——`9f4c811c14`「typecheck: read a function body's resources in one reader」同题同量（5 文件 +389/−399），`body_reader.h` 与 `err_rule_rhs_closure_let_prints.cml` 与枝逐字节同，AST 行在尖（`ast_hashes.txt:5012`）。旧枝是换底前那份，无工作树占用 → 不合并，已 `git branch -D`（本地枝删，内容在 integration，develop 快进后不留名）。

## 2026-12-30T03:20+08:00 批 38 落定 a6f062267032（1164+1152）；批 39＝626+1170 等 1170 改后读数
- 批 38：`BATCH_EXIT=0`，落点 `a6f062267032`（parents `43219f0779 56f0c47ef7`），merged 1164（`lane/C-1216-1164-c2-training-cpu-leg`）＋1152（`lane/C-1216-1152-const-eval-fold`），builds 1（1103.4 s）、total 1919.1 s、26 文件 +1182/−273；两枝 is-ancestor rc=0；moved-entries：构建期间尖动两次（f8a6611919f→4f248b5d3d98→43219f0779ab，只动非构建输入），条目表 9048→9051（+3：compile.static_expansion/static_comprehension_body、para.handoff/fault_independent_work ×2）；seat 树净。
- 关卡：C-1216-1164（red-tests）与 C-1216-1152（frontend-dedup）关。
- 批 39＝626＋1170：626@`510a6a5dc6` 对落点 merge-tree rc=0（tree `cb44440d2c53`）；1170 已按 D-1230-22 移用例：枝 `0f86e0b631fd`（底 `43219f0779`，1 笔 2 文件 +428）——`test/plans/feat/compile/module_cache_stdlib_imports.plan.toml`（tier fast、tool node）＋`test/cases/compile/module_cache_stdlib_imports/stdlib_imports.mjs`，旧 `test/tools/module-cache-stdlib-imports.test.mjs` 已删；merge-tree rc=0（tree `087f36ff307a`）；等 lane 点名读数。

## 2026-12-30T03:28+08:00 399 未发布（新红 1 条→C-1216-1180）；1173 快车道落 3ad13035d192；下一趟 400 起在含批 38/1129/1173 的尖
- **399**（pin `4f248b5d3d`、02:18:38 起）：层读数 `total 10482 / pass 10381 / fail 39 / skip 58 / not comparable 4 / re-run 28 / passed 28`；`newCrashes=0`；**新红 1**＝`compile.module_cache_array_read/array_read.cold_and_warm`（1129 批新用例，卡表无行）→ 开 **C-1216-1180** 并加卡表行；**未发布**（develop 仍 `b280f29c101c`）。399 对 **397 表**（398 未发布不算 baseline；工具原句 `promotion 398 is not a baseline: its record names no develop it pushed`）；398 的 jit 那条在 399 已不在红表（重跑修正生效）。
- **1173**：快车道落 `3ad13035d192`（base `a5016fb1a7`，`--no-build --atomic --push`，merged 1 skipped 0，builds 0，total 377.9 s；`is-ancestor ce7b910499` rc=0；自测全绿含 `check-tail 68 s`；树净）；卡 C-1216-1173 关。
- 下一趟 **400**：起在届时尖（含批 38 `a6f0622670`＋1129＋1173 `3ad13035d192`）；红按 397 表比，新红看是否都落卡表（array_read 已认领）。

## 2026-12-30T03:36+08:00 fsh-dev 快车道落 1311b6b727；400 起在 4c9bcfe2ea；1174 排编译位最前（D-1230-25）
- **fsh-dev 快车道**：`1311b6b727`（Merge fsh-dev into integration；含 `eb731d3c8e`，2 文件只是 test/cases+test/plans 的 array_read 用例）→ 1180 的修已进尖。
- **400**：起在届时尖 `4c9bcfe2ea`（含 fsh-dev、1180 卡表行），`--publish`，对 397 表比；**起跑后不碰**；399 记录（未发布）由 merge-seat-2 补进尖。
- **D-1230-25**：1180 由决策者修（不是代码错；用例读二进制记录方式），lane-loop-delivery 不接、回 1040；1174 排编译位最前（lane-rule-engine-b 立即起 1174 编译、1120 整理不占编译位）。
- 1167 run 4（109/112，3 条 prl_jit 跨图 callee 既坏）→ 甲：3 条加 known_fail、开 **C-1216-1181**；两合并批队列：批 40 = 1150+1151。

## 2026-12-30T03:41+08:00 批 39 落 7383052f7693；400 pin 是 5646cf3e245b（非 4c9bcfe2ea）
- **批 39**（626+1170，merge-seat-1，02:39 起）：落 `7383052f7693`（parents `5646cf3e24 5885eeb5c9`；`BATCH_EXIT=0`；merged 2 / skipped 0 / builds 1；build 3221.8 s、total 3699.0 s；33 文件 +1620/−65；两枝 is-ancestor rc=0；moved-entries 9051→9058、+7 条新用例；树净）。**626、1170 卡关**。批 40（1151+1150+1163）仍压着等 1174 先占编译槽。
- **400**：03:37:33 起，pin `5646cf3e245b`（含 `ba70988c7e` 与 399 记录 `2671cc3cec`），`--publish`；红表对比 `against=2026-12-29-promotion-397-reds.tsv`、`next_promotion_compares_against=internal/reports/2026-12-30-promotion-399-reds.tsv`（即 401 对 399 表）；起跑后不碰；现在 measure。
- 399 记录落 `5646cf3e24`（记录枝 `2671cc3cec`，2 文件，builds 0、115.9 s、树净）。

## 2026-12-30T03:52+08:00 两条 12 小时老枝判定（都不是待合项）
- **`lane/C-1216-1099-nomatch-undecided`@`5c5e28360f`**（12-29 15:08，底 `606e66c30d`）：C-1216-1099 已闭（批 28 落点 `07e3e9b9a696`，八张之一）；同题提交 `3dd26ebd03` 已在尖（批 28 的 `4600676ea2` 内）→ 此枝是换底前旧尖的重复，**不是合并债**；等车道（lane-reds-448）点头后删（规则 18）。
- **`lane/C-1216-revert-1086`@`06752e08b4`**（12-29 15:37，底 `14475cf8a5`，「Revert binding explicit with arguments on a generic function value」）：1084/1132/1086 归因用的撤销枝（撤 1086 的显式 with 泛型函数值绑定），卡 1086 已闭、1134 已立 → **不是待合项**，按规则 12 留作物证（不删、不 rebase、不 force）。
- 两条都不挡批，不派车道；插件提醒的「合并跟不上」按此判定。

## 2026-12-30T04:00+08:00 D-1230-27：-Changed 名单按后端算（fsh-dev f60de03b4e 快车道）；1160 补全部后端读数
- 决策者修：`e27ce96821`（`scripts/selection-cases.mjs`、`test/runner.mjs`、`test/tools/selftest/selection-cases.mjs`）；`-Changed` 现在先定后端再算名单、记录里留后端；改动碰后端实现→全部后端（例 prl/handoff.cpp 1200→2463 例）；预计 >30 分钟改点名计划；此前读数不追补（晋级兜底）；唯一例外：已交回未合且改动在 jit/prl 实现里的枝，合入前点名几份计划读一次全部后端（1167 run7 已够；1160 补读、暂缓批 41）。
- 另：1160 交回已入 function-value history（批 41 候选）；1167 run6 的 framed.faults 25 红判预先存在 → C-1216-1183。

## 2026-12-30T04:04+08:00 1171 落 3e7a572763；fsh-dev 16daa4b565；1040 换底并以点名计划读
- 1171（快车道）落 `3e7a572763`（merged 1、builds 0、total 514.4 s、moved-entries −`selfchecks.as_merge_args`、最小运行 exit 0）；fsh-dev（D-1230-27）落 `16daa4b565`（含 e27ce96821）。
- **1182**（重键 `scripts/check-doc-snippets.mjs` 两 PENDING key，1 文件 +2/−2，gate-static 13/13、AST 0 stale）走快车道，merge-seat-2 在起。
- **1040**：换底到 `16daa4b565` → 尖 `02d23df90c`（4 笔，自有 diff 28 文件 +728/−217）；merge-tree 对 `3e7a572763` rc=0 树 `6e38d42720f7`；D-1230-27 后 `-Changed` 变 59 计划/9787 用例（≈整层 fast）→ **改点名计划 `-Tier fast -Backends all`**（24 份 `module_cache_*` + compile/diag_catalog、repo/docs_links、compile/gir、compile/static_expansion、compile/static_field_tags、opt/analysis、opt/camel_optimize、modules/optim；`-Check diagnostics-catalog,diagnostic-ownership,ast-hashes,process-traces`）；① 可缓存探针读数在构建槽排队。

## 2026-12-30T04:06+08:00 1182 落 fb546ea52dd5；400 层读数：10483 用例 38 红、8 重跑全绿
- 1182（快车道）落 `fb546ea52dd5`（merged 1、builds 0、136.0 s、moved-entries 0/0/0、树净）。
- 400 measure 层读数：`total 10483, pass 10388, fail 38, skip 56, skipped by build 37, not comparable 1, re-run 8, re-run passed 8`；等 compare/records/publish 判词。
## 2026-12-30T04:26+08:00 批 40 落 ffdd73d3634d（1151+1150+1163+1110）；卡关；1179 开工
- **批 40 落 `ffdd73d3634d`**（merge-seat-1；base `83b140845a`；parents `9ff60dca17 958b89f5af`；merged 4、skipped 0、builds 1、buildSeconds 991.3、totalSeconds 1800.8、pushed yes；47 文件 +1426/−1306）。四枝 is-ancestor 全 rc=0：1151→`ed62892ce2`（pin `151e37c3e7`）、1150→`50a11b1518`（pin `b44cd8c129`）、1163→`56456e6847`（pin `44c3456bda`）、1110→`958b89f5af`（pin `acf3250a17`）。moved-entries 9057→9061（+4：`gpu.tiles_transfer/loop_invariant_upload_once`、`modules.tiles/placement.loop_invariant_upload_is_raised_to_the_loop`、`nested.confusion_two_captures`、`refusal_names/jvp_refuses_a_recursive_answer`）；构建期间尖动两次、均无构建输入。树净。
- **卡关**：C-1216-1151（frontend-dedup）、C-1216-1150（red-tests）、C-1216-1163（frontend-dedup）、C-1216-1110（defects）。
- **1179**：1151 已落 → lane-kernel-tidy 从届时尖起 `lane/C-1216-1179-typechecker-split`（先报 1173 状态）。
- **批 41**：放行 1167@`cea5564224` 单枝先起（预核对 `ffdd73d3634d` rc=0 树 `c03b1f77c760`）；1160@`75b00293cf` 等全后端点名读数。
- **>100 笔老枝判定**：`lane/C-1216-revert-1084`、`-1084-1118`、`-1086`、`-1118` 都是 1084/1118/1086 归因/二分用的撤销枝（卡已闭或另案），**不是待合项**；按规则 12 留作物证、不 rebase 不删（revert-1084 落后 103、1084-1118 落后 102、revert-1086 落后 103、revert-1118 落后 102）。

## 2026-12-30T04:28+08:00 400 落定并发布：no new red → develop 5646cf3e245b（38 红全在 397 表内；0 新崩；8 重跑全绿）
- **判词**：`no new red` → 已发布。`[publish] records committed as 596ffcd62682 on record/promotion-400-5646cf3e245b`；`push origin 5646cf3e245b:refs/heads/develop`；`origin/develop is 5646cf3e245b`；records landed on integration as **`56fa94c33065`**；`promotion/400 names 5646cf3e245b`；`retention: dropped promotion 396/397/398 (2 kept)`；`[daily-all] started after publish`（D-1216-30 那趟）。
- **层读数**：`total 10483, pass 10388, fail 38, skip 56, skipped by build 37, not comparable 1, re-run 8, re-run passed 8`；`[records] 2026-12-30-promotion-400: 10483 cases, 38 red, 0 new, 0 new crash, 8/8 re-run timeouts green`；`compile {"config":"RelWithDebInfo","exit":0,"seconds":1594}`；`missing from this reading, by name: opt.commit_fault_shapes/fig5_rejected_commit.mnist_anchor_unreachable`；`red_table_rows=38`；`# 38 failed in this layer; 0 taken in as known; 40 left in this table, 2 not read here and carried from the baseline`；`next_promotion_compares_against=internal/reports/2026-12-30-promotion-400-reds.tsv`。
- **比表**：398/399 都 not a baseline（record names no develop it pushed——都没发布）→ `against=2026-12-29-promotion-397-reds.tsv`；`new_reds=0`、`new_crashes=0`、`vanished_reds=8`、`unread_reds=2`（`feat.tools.cpu_report_termination runner.timeout_records_the_cpu_of_a_busy_case`、`opt.commit_fault_shapes fig5_rejected_commit.mnist_anchor_unreachable`）、`attributed_reds=0`、`not_judged_twice=0`。399 唯一新红 `compile.module_cache_array_read/array_read.cold_and_warm` 在 400 已绿（pin 含 array-read 修）→ 38 红全在 397 表内。**D-186**：`turned_red_with_card=[]` 该行只在非空打印 → 无该句。卡表读在 `5646cf3e245b`：`2026-12-29-promotion-reds-cards.tsv` 127 条，115 条已花；`known_by_card=[]`。
- **gpu**：`read:true, total:211, skipped:11, reds:0, new_reds:0, no_longer_red:["c2_training_cpu_cuda"]`（不判）；阶段 03:56:59→04:22:3x（约 25 分 vs 399 约 13 分）——是 400 自己的 `gpu-plans`（8 并发共用一把显卡案锁、`branch=camel-sha-5646cf3e245b`）；pid 2975510 即其自身、04:22:42 已自行退出（D-1230-31 只读核结论）。不算另起整层。
- **下一张表**：400 表（38 行）；399 表作废（399 未发布、不落 develop）。
## 2026-12-30T04:36+08:00 批 41 落 c2627b2b82（1167）；卡关
- **批 41 落 `c2627b2b82`**（merge-seat-1；顶 `Merge the batch built at 4f48fb78f2c2: lane/C-1216-1167-jit-loop-fault`；parents `fcb08750f8`（400 发布 docs 尖）＋`4f48fb78f2c`（= `ffdd73d363`＋`cea5564224` 合批提交）；`is-ancestor cea5564224` rc=0；枝上 3 笔（`38fb566fc1` fix、`503f617e03` tests、`cea5564224` known_fail），14 文件 +918/−177。起批底 `ffdd73d3634d`，起批前对 `ffdd73d3634d` 预核 merge-tree rc=0 树 `c03b1f77c760`。
- **卡关**：C-1216-1167（defects）。读数（交回）：run8 `jit_faults` -Tier all -Backends all 46/43/0/3 XFAIL；run5 `-Changed -Tier fast` 1810/1789/1 NEW 0 vs 397；run6 25 红判 1183；规则 29 三条 known_fail（`jit_faults.compiled_callee`/`frameless_callee`/`compiled_callee_of_interpreter`）。D-1230-27 例外由 run8 覆盖。
- **连带**：1181（lane-prl-each）以 `4f48` 为验证底已修，改换底到 `c2627b2b82`；1184 枝（底 `dcba3af59a`）对 `c2627b2b82` 换底重核；1183 迁移中；批 42 等交回（1168/1160/1154/1128/1166/1184 等）。
- **399 gpu 只读核（D-1230-32）**：193 条等锁行 pid 全是 1680421（自身）；18 PASS 全在 02:53 前（合计 345.60 s；max `f32_gemm_dispatch 91.24 s`、min `matmul_rounding.nvm 1.38 s`）；02:53→03:16:08 无新 PASS；无 FAIL/timeout；148 条 wait 写 holder `dynamic_gpu_shapes`（自身 pid，而该例已 PASS 17.30 s）→ 判不出（锁被攥/stale），不开卡，记一句；下次截断先记等锁行 pid 集合与最后 PASS 时刻。

## 2026-12-30T04:44+08:00 D-1230-31/32/33 与 399 gpu 只读核、1176 派工、1159 裁定
- **D-1230-31**：不停 pid 2975510（= 400 自己的 gpu 观察：`camel-work/tree` 是晋级树、gpu-plans 跑 `test/plans/gpu --tier fast,slow`、8 并发共用一把显卡案锁；04:22:42 自行退出）；只读核父链——进程已退出、但 `gpu-plans-device.out` `branch=camel-sha-5646cf3e245b`、等锁行 holder 全是它，证实是自己人；不算另起整层、不需批准。
- **D-1230-32 / 399 gpu 只读核（merge-seat-2）**：193 条等锁行 pid 全 1680421（自身，无外来趟）；18 PASS 全在 02:53 前、合计 345.60 s（max `f32_gemm_dispatch 91.24 s`、min `matmul_rounding.nvm 1.38 s`）；02:53→03:16:08 无新 PASS；无 FAIL/timeout；148 条 wait 写 holder `dynamic_gpu_shapes`（自身 pid，而该例已 PASS 17.30 s）→ 判不出，不开卡、记一句。读法更正：等锁行每例只打一次、记的是开始排队那刻的持有者（不是占 25 分钟）；结果按计划顺序打印、一例不回来后面跑完的也不显示 → 日志本身分不出。下次截断先记：等锁行 pid 集合、最后 PASS 时刻。
- **D-1230-33**：fsh-dev `96290a3783`（内容 `7120e4753e` "A run ended from outside names the cases it was in"）——截断（SIGTERM）时未结束用例写 `[ENDED]`（停在哪步/多久/是否握显卡锁）；落尖后由 merge-seat-2 在构建机点名一份显卡计划、用自己 timeout 中途截断验一次（有 → 过；无 → 信号没传到运行器、报原文）。现 fsh-dev 未进 integration（快车道待落）。
- **1176 派工**：lane-exec-unify（空槽）接 defects 1176、`lane/C-1216-1176-closure-pair-jvp`、树 `jvp-split-forward-rules`、底 `1acb5721d2`；原文无存档、按卡片造同签名闭包 pair＋`jvp(first_with_as_param(lambda))`（`test/cases/trans/jvp_call/`＋`jvp_closure_call.plan.toml`）；已问 lane-moved-witness 有无原文。
- **1159 探针枝 WIP**：lane-exec-unify 把 `jvp-split-forward-rules` 里的 WIP 存成 `lane/C-1216-1159-call-site-selection` 一笔 `75ef35103e`（父 `e1d1107116`）；lane-fmt 判：三段选择删除不能取（count3 兜底入口 61 条未到零）、`bodyFunctionOf` 穿 CAST 与 `completeNormDefaults` 两小 hunk 已独立做等价修改、+572 读常量/结果类型不整取。

## 2026-12-30T04:48+08:00 D-1230-33 验过：fsh-dev 96290a3783 落 785f5ab18b5b；截断时 [ENDED] 出现
- **落尖**：fsh-dev `96290a3783` 进 integration（快车道，落点 `785f5ab18b5b` = `Merge fsh-dev into integration`，04:39:27；is-ancestor rc=0）。
- **验法（merge-seat-2）**：点名 `test/plans/gpu/tiles.plan.toml`、`--tier fast,slow --jobs 8 --backends all`、`timeout -s TERM` 45 s／90 s；只占 test slot 0、未碰 build 1/2/3。
  - run1 `ended-sigterm-20261230_044249`（45 s、exit 124）：`[ENDED] gpu.tiles/dynamic_gpu_shapes: running for 3.1 s, holding the GPU case lock`（0 PASS、95 条等锁行、pid 2228962）。
  - run2 `ended-sigterm-b-20261230_044431`（90 s）：5 PASS（`dynamic_gpu_shapes 8.80 s`、`projected_closures 12.14`、`returned_closure_captures 1.21`、`returned_loss_pullback 5.72`、`adam_tree 5.02`）后 `[ENDED] gpu.tiles/f32_gemm_dispatch: running for 27.6 s, holding the GPU case lock`（pid 2388042）。
  - 结论：SIGTERM 到达运行器、handler 写出 step/elapsed/是否握锁 → **过**；清理干净。
- **旁证（读数、非结论）**：`dynamic_gpu_shapes` 起步即拿锁，持锁→`running`（`clock.acquiredAt`）有 28 s／42 s 的 pre-run 段（`acquireGpuCaseLock`→`probes.acquire`→`probeAt`→`checkPrecondition`）；`timeout_ms=120000` 只管 case 进程、管不到持锁 pre-run 段——399 若卡在 pre-run 锁会被一直握着、后到者都写它名字；文件仍判不出；是否给 pre-run 设上限归决策者。

## 2026-12-30T05:00+08:00 1184 修复生效与换底；1176 原文；1174/1166/1159/1040 裁定；revert 老枝删
- **1184（lane-reds-448）**：`c268b50c73` "gir: a declaration check's detached graph ends the capture walk"（`captures.cpp` GUARD 允许 `isDeclarationCheckGraph`），换底 `bd89caf811`（含 1110）；旧底读数：四后端 `run(f)` 内 `jvp(f)` cube 3.0 / linear 2.0、无 abort 无 0.0、run 不调用也编过；lambda 及回退例同前；pn4（resource-generic 体内 `jvp(cube)`）附带变好 20.0；pr1/pn5 仍按名拒。新 case `test/cases/compile/transforms/jvp_parameter_is_a_function.cml`＋plan 四后端条。**DREF 不动**：`builder_expr.cpp` 的 DREF 是另一判据（`RestFunctionNeedsExpansion` 语言规则），与「检查用的分离图不受这条约束」不同；放开 rest 函数引本模块顶层值＝语言规则变更，不在 1184 做。
- **1176 原文**：lane-moved-witness 1123 探针 `_tmp_1123_same_signature.cml`（同签名不同捕获两闭包进 tuple 经 tuple 函数成员 grad）；400 上 `PassInternalError`（node 6 (11) 元素 0 of `((x:float)=>float pure,(x:float)=>float pure)` is `(x:float)=>float pure`；trace `REINTERP jvp function=__g_491____first_with_as_param graph=594 lineage=593`）；1123 run28 树上同探针为 SIGSEGV（`buildJvpBoundaryGraph`）——1123 落点后复测现象会变、只作记录。
- **1174（lane-rule-engine-b）**：normal profile run `42424-20261230034248` exit 0、806/806、build 2831 s（含等槽 1002 s）；尖 `bd89caf811` 下 merge-tree 有冲突（`camel-remote-args.test.ps1` 与 1171 删 merge-selection 重叠；camel-remote.ps1/common.js/profile.js/promote.mjs/CMakeLists 尖上也有改动）→ **换底到届时尖**（取尖删法＋自己的 `-CompileCheck` 测试，别丢 1171/fsh-dev 改动）、解冲突后重验 `-CompileCheck`＋两错误用例（`CAMEL_PROFILE_BUILD=1` 下编译错/一处链接错都被拦）＋camel-remote/promote 自测；normal profile 5a959 那趟照记 stale、换底只解工具/测试冲突不重跑 normal。
- **1166（lane-fact-layer）**：23 点名计划 36 pass/1 fail——唯一红 `compile.module_cache_array_read/array_read.cold_and_warm` 是底 `a5016` 缺 `eb731d3c8e`（用例改共享 reader，已在 develop 5646/现尖）→ **换底到现尖**重跑 23 计划＋`-Check all`＋`-Changed`（对 400 表）＋干净基线（现尖 clean 构建）＋five.py。
- **1159（lane-fmt）**：条件问题检查器携带（`ConditionProblem{kind,detail,声明,条件节点}`，builder 只打印退出）已提交；**换底到 `bd89caf811`**（与 1151/1163 重叠按新尖解）；probe2（旧底 `c96f8d3ae9`）读数只作诊断、不当判词；删兜底以新尖全层计数到零为准；`call-site-selection` 枝（`75ef35103e`）只作探针/WIP。
- **1040（lane-loop-delivery）**：换底 `040def3bf9`（底 `ffdd73d363`；26 文件 +728/−217；range-diff 四笔）；33 份点名计划一趟合并（含 2 条既有红在 400 表内、按名比不算 NEW）；排队等待中。
- **老枝删（lane-reds-448 确认，均 1084/1118/1086 归因遗留、卡已闭）**：`lane/C-1216-revert-1084`=`ce5073fcaa`、`-1084-1118`=`48ed9282fb`、`-1086`=`06752e08b4`、`-1118`=`a29dbd1d2b`；空枝 `lane/C-1216-1178-oper-runtime-g`（=83b140845a，0 笔）亦删；`git branch -D`、未推远端。
- **D-1230-33 验过**（前条已记）：fsh-dev `96290a3783` 落 `785f5ab18b5b`；`[ENDED]` 出现。

## 2026-12-30T05:10+08:00 D-1230-34：省编译位；队列 7 个重审只撤 1166
- **三条**：① 1166 底上已修旧红，不换底不重跑 23 计划、不另编干净基线 → 留 `a5016` 读数＋只补一趟 `-Changed`（对 400 表），five.py 与 1128 合到一次量；② **换底只在落后>100／有冲突／别人改到同处代码才重编重测**，其余只报 range-diff 与 merge-tree；③ 同一份安装能答的问题并一趟问；持锁后探测已有 `skip_unless` 上限不再加；1159 裁定、1184 不动 DREF 同意。
- **队列重审（merge-seat-2 05:08 只读清单）**：等槽 5 个——**1166（call-record run 37936-20261230045422，换底重跑、落后 2、无冲突、不同码 → 撤，已让 lane-fact-layer `-Cancel`）**；1123（wait-fallback，`-RunCamel --trace` 诊断、落后 99）、1181（prl-each，解禁后重测、落后 9）、**1176**（jvp-split，`62bae0f951` 新修产物＋新 case/plan，不是换底）、**1184**（agree-red，`c268b50c73` 新修＋新 case/plan，不是换底）→ **留**；已拿槽的 tidy-775（1040，746 targets 在编）、fn-values-r2（1154，量的是换底前 04:31 快照、新内容）→ 留；fn-values（1160 全后端点名读数 417/898 在编）→ 留。
- 1183 快车道 05:08:21 起（`no compile: none of the batch's 3 file(s)…`）。

## 2026-12-30T06:27+08:00 晋级 401 落成
- `20261229-214329-3de43bfd`：`phase done` 43m20s（05:43:24 起，06:26:49 `[done] no new red`）；`verdict: no new red` vs `2026-12-30-promotion-400-reds.tsv`；层 run `34388` exit 1、38 红全表内、10,544 cases、0 new、0 new crash、4/4 超时重跑绿；gpu 0 red 0 new；debug-information compile exit 0 1558 s；545/545 plan；backends all。
- **develop = `3de43bfdd8b1`**（`promotion/401` tag 指它）；记录枝 `record/promotion-401-3de43bfdd8b1`、记录卖到 integration 为 `4082b61d6c13`；job.json `published {sha 3de43…, recordCommit 1f174c3c…, durationsCommit 3e2f7a5b…, recordPushed true, recordOnIntegration true}`；daily-all not due（上趟 15.5 h 前）。
- 更正：计数模式（`-GcMode count`）3 个 SIGABRT（C-1216-758）不在晋级层里（层不带 `-GcMode`；401 层 38 红＝400 表、no new red 为证）→ 不挡下一趟晋级；758 是计数模式读数线的工作，照做。

## 2026-12-30T07:55+08:00 402 起（pin eb37d71f905b）；D-1230-41 判词口径
- job `20261229-234317-eb37d71f`，pin `eb37d71f905b`，07:43:15 起（merge-seat-2；`promote.mjs start --publish`，层 `test/plans -Tier fast -Jobs 自定`；develop 落后 51 笔；seat 工具过期→`checkout --detach origin/integration` 到尖后起）。**D-1230-41**：判词若表外新红——被测提交卡表里已有的（`tools.unitcache.body_bytes_survive_a_write_and_a_read`→C-1216-1186）照认领；其余先逐名归因：只是期望没跟上、程序行为正确→报 DM 名字与依据、等答了再发；行为变坏或崩溃→修好再发、这趟不发（develop 停 401 不要紧）；逐名报、不重跑。

## 2026-12-30T08:34+08:00 关卡 C-1216-1056（f0b31136c9）：1052 已落 f0b31136c9cb；docs/internals/frontend.cn.md 含 DebugMap 两行（代码映像分组/释放/查询先定映像、FastVM setPcOrigins 按映像发布），无旧页引用；核实无断链。

## 2026-12-30T10:00+08:00 1194 开卡（D-1230-50 release 十四处）；403 等批 47
- **C-1216-1194 开卡（D-1230-50）**：参考文档说法不一的十四处（exclusive/view/loop by 从词法文法删；streams 3.5、原则 5.2、repetition 8、find、try 后缀 !、sleep、write_text、heap、遍保留故障计算、#impl、不写 panic 却会故障的原生算子、return 后语句、顶层值故障、下标越界）——只改文档与已判定文法删项、不改编译器语义；原则 5.2 改法先报 DM；第 8/12 条无算子/无诊断先报；改了哪几页回 DM；给 lane-graph-fuse、树 prl-584b、基底 `a99af529f2`。开工三报：5.2 拟文已报 DM（默认按拟文）、heap 有算子访问不删、第 12 条有诊断 `StatementAfterReturn`（0x000201，例 `statement_after_return_sync.cml`）。
- **403**：按 D-1230-49 等批 47 落点；批 47＝1174 打头＋1123＋759（前置自测绿、在编）；落点后 checkout 新尖、grep `CompileCheck`、起 `promote.mjs start --publish`、报 `[compile]` 秒数＋ccache 命中数（D-1230-46）。

## 2026-12-30T12:06+08:00 关卡 C-1216-1194（af9a5a5c84）：resourceDecl/loopExpr 措辞与 node_kinds.def 注释；批 49 落 6f34fd3b465b（合并 6f34fd3b46，第二父 af9a5a5c84）

## 2026-12-30T12:50+08:00 1205 交回（0.3.0 特性表按尖重核，只读＋文档）；1212 开卡（3 处文档滞后）
- 枝 `lane/C-1216-1205-feature-table-recheck` @ `597ff4f4420`（基 `21b9f038ede3`，1 笔，只改 `internal/work/release-0-3-0/language-features.cn.md`，+40/−231，树净；merge-tree 对尖 rc=0）。表内只剩一张表（68 行）；旧 12-05/12-21/12-23 三节删；12-23 节原位改「12-30 按尖重核」；总数 **全56／部10／无1／待1／未核0**（移动 8 项全为升）。
- 20 项逐项：行号＋实跑（见交回）；10 项无承接缺口： #8（`state.cml:36` 过期 @pure 注释）、#26（ONNX 小整数映射）、#45（并行编译）、#49（多根/高阶）、#54（图 API 新节点）、#56（opt rules）、#57（defunctionalize 仍 C++）、#59（默认引擎仍 C++，与裁定不符）、#60（vmap/remat 过循环仍拒）、#68（内建算子实参自动装入口径相抵）；有承接：#53→1121、#59 库侧→1204/1203/1196/1177、#34 尾→1193、#47 尾→1188。
- 10 缺口单列报决策者；3 处文档滞后（`resident.cn.md:11`、`weeks.cn.md:173–174`、`rules.cn.md` 多根）开 1212（release 线）。
- 1205 是纯文档/记录枝 → 快车道交 merge-seat-2 合。

## 2026-12-30T13:02+08:00 关卡 C-1216-1205（becf2fbbd6）：特性表按尖重核：单表 68 行 全56/部10/无1/待1/未核0；旧历史段删；10 缺口单列（决策者：承接栏写名字、#8→1212、#68 回决策者）

## 2026-12-30T13:07+08:00 1205 落并关：合并 `becf2fbbd67`（第一父 `319ed9e8b143`、第二父 `715ab0de5452`=枝尖，树同 `1bcee376c1`）；快车道 94.7 s 无编译
- 旧 sha `597ff4f4420` 因提交主题带卡号 `(C-1216-1205)` 被过程痕迹门拒（merge-seat-2 定位 `[DC]-\d{4}-\d+`）；lane-fact-layer 改题目为 `docs: recheck the 0.3.0 feature table at the tip` 得 `715ab0de5452`，重跑即落。卡关在 docs 批 `21733404e5`；1205 卡 done 读数：单表 68 行 全56／部10／无1／待1／未核0。

## 2026-12-30T15:05+08:00 关卡 C-1216-1212（8985087c39）：批 53 落 8985087c39；枝叶 8892618bdc（合 ca414c35ca）是尖祖先；builds 1、368.0 s、total 921.2 s；卡关。

## 2026-12-30T18:00+08:00 报点（10:00 UTC）
- **批 56 落 `a42bc80bc7`**（17:00:36；1196+1203）。
- **晋级 406**（pinned `d938c14548`，`20261230-082129-d938c145`）：fail 38、**2 new red**（`modules.graph` 两条，归 1232）→ **不发布**；两条已入 30 日卡表（`10a1c5b3225`：`anyof_callbacks_keep_their_instances`/`node_kinds_match_the_graph` → C-1216-1232，旧 `node_kinds_match_the_graph C-1216-1198` 行保留）。
- **晋级 407**（`20261230-091512-24c36c8d`，pinned `24c36c8dcee`，17:15:12 起）：verdict **no new red** → 发布，**develop `21b9f038e`→`24c36c8dcee`**；记录枝 `1b49bf0e291b` 17:46:57 合入 integration（`297b4541c`）。
- **批 57**：1159+1155 于 17:38:33 起（预检合批树 `41659ec26a61`）；17:46:57 记录枝合入移动尖 → 合并位重核/重编中；**批 58** 起头 1217（`b53d7b3543`），1232 走快车道。
- 本地清理：删已合进 develop 枝 38 条 + 撤两棵完工树（rules-actions、jvp-split-forward-rules）；留 `docs/notes6`、`probe-before-base`。

## 2026-12-31T01:46+08:00 晋级 412 已发布（钉 1605b2d2e2，job 20261230-171922-1605b2d2）
- **判词 no new red**：10868 例、37 红（对 410：0 new、0 new crash、vanished 2、unread 2 带着、28 known、5/5 重跑超时转绿；gpu 1 红 0 new）；`turned_red_with_card`=`registry.no_env_switches`→C-1216-1259；412 红表 65 failed/28 known/39 left（37+2 carried），比 411 的 43 行少 4 条：`autodiff.int_array_state_last.{fvm,nvm}`→1260、`regions.survive_optimization_body` 与 `simplify_growth_budget.table_is_not_an_owner`→1241；无新增行。
- **发布**：develop `1605b2d2e29b`（`7aa359a68bc..1605b2d2e29`）、tag `promotion/412`、record 枝 `record/promotion-412-1605b2d2e29b`（`0a9cf011ba`）、record commit `0a920275c7`、记录合并落 integration `0ec94051c96f`（父 `69968c234d`）；job phase=done；daily-all 随发布起。
- **1255 读数（发布条件）**：`-t 8` 200 次 0 坏（1255 交回）；`-t 1` 20 次在 412 钉住安装（`/home/zjwei/retained/tree-2724191469/latest`，camel `7ada4d9608b9`，与 `promotion/tree/out/latest` 同 install）实跑复验 20/20 rc=0/stderr 空/stdout=golden `7164d3f826f7`（240 B，16 行），`-t 8` 抽 5/5 同；原文已贴决策者（D-1231-13）。首次 13–20 次 rc=127 因 host run 收尾撤了 `out/latest` 符号链接（非程序行为），换保留实路径重跑。
- **D-1231-8 的 28 条 exit1 表**：412 上 27 条仍在（只 `regions/1241` 转绿）；`runtime.block_body.the_cpp_export_refuses_a_block_operator` 的 `expected exit 1, got exit 0` 在 410/411 就是同形红（不在 28 条内）。
- 之后：批 65 到 `0ec94051c96f` 起（六条：1233/1259/1251/1248 重做/1249/1220；1262 到加第 7 条），对照改用 412 表；落点后关 1259/1251/1233/1248/1220（+1249/1262）卡。
## 2026-12-31T04:15+08:00 晋级 414、415 已发布（develop `1efde434c0`→`8a3a3ac39b`）；413 未发；批 66/67
- **413**：失败未发布，被 414 取代。
- **414 已发布**（钉 `1efde434c0f5`、job `20261230-192457-1efde434`）：判词 **no new red**——`10889 cases, 36 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；对 412 表少 1（`modules.stdlib_registry.registry.no_env_switches` 转绿→1259）；`[absent] 3 removed by the tree's own declaration`、`[unread] 2`；gpu 1 红 0 new（只报不判）；done 03:40:40（15m43s）、compile 137 s。落点：**develop `1efde434c0`**、tag `promotion/414`、record 枝 `record/promotion-414-1efde434c0f5`=`f51c645f9f`（records `35c0cb7b48` + durations `f51c645f9f`）、records 落 integration `f762cfe847`（父 `e0c6ec9f04`+`35c0cb7b48`）；retention 丢 411；daily-all not due（4.6 h）。
- **批 66/67**：批 66 落 `c30d5bf817`（1220/1233/1262/1271/1272/1266/1293 七条；build 155.9 s、total 448.1 s、moved 9200→9201）；1270 因钉 typo 跳批，单条小车批 67 落 `8a3a3ac39b`（parents `c30d5bf817`+`47885f86d5`、builds 0、5 测试文件 +40/−31）。
- **415 已发布**（钉 `8a3a3ac39b`、job `20261230-194234-8a3a3ac3`，03:42:35 起）：判词 **no new red**——`10889 cases, 36 red, 0 new, 0 new crash, 1/1 re-run timeouts green`、`[gpu] 0 red, 0 new against promotion 412`、`turnedRedWithCard` 空、对 412 表少 1（同 `registry.no_env_switches`）；`[card] 139/137`、`[unread] 2`、`[absent] 3`；done 04:07:43。**故障与恢复**：compile 步（run `45660-20261231034426`）被 merge-seat-2 探针 same-lane `-CancelRun` 误取消（exit 10，23 s）→ measure 未重跑，`publish --job` 重跑 compileCheck exit 0（154 s）后按原 reading 发布（04:08:11→04:12:00，3m49s）。落点：**develop `8a3a3ac39b`**、tag `promotion/415`=`8a3a3ac39b`、record 枝 `record/promotion-415-8a3a3ac39b3a`=`34ba00e7882a`（records `d5f6b0cf8cbd` + durations `34ba00e7882a`）、records 落 integration **`74be777731`**（parents `69059d2299`+`d5f6b0cf8cbd`；moved 0/0/0）；retention 丢 411；daily-all not due（5.1 h）。
- **1272 旁证（D-1231-31）**：探针（414 安装，无批 66 的 1272）gpu 观察红 `gpu.tree_expansion_autodiff_and_device_update`；415 自己的 gpu 观察 `total=212 pass=200 skip=12 failed=0` → 1272 已修，不记噪声。
- **fsh-dev 快车道**：`69059d2299`（04:08:50）在 415 records 之前落 integration。
- **docs 批**：本段随 docs 合并推（含 C-1216-1297 新卡、C-1216-1264 关卡、1272 旁证）。
## 2026-12-31T05:34+08:00 416 已发布（钉 9bd62b220467、job 20261230-210700-9bd62b22）
- 判词 **`no new red`**——`10902 cases, 36 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；`[gpu] 0 red, 0 new against 415`；missing_cases none；对 415 表 38 行逐行相同、2 unread 同；tag `promotion/416`=`9bd62b220467`；done 05:19:45（12m44.6s）、compile 199 s、整树快速层重建（从无到有）605 s、checks 314 s；moved-entries 9201→9208（+7）。落点：**develop `9bd62b220467`**、record 枝 `record/promotion-416-9bd62b220467`=`45e5675eca5f`（records `45e5675eca5f`）落 integration **`97fa50c00e43`**（parents `30caeaf604`+`45e5675eca5f`）；主检出已 ff。
- 批 68：68a `8c22e3b83b`（1294+1296）、68b `9bd62b220467`（1250，vmap_loop_to_each +4 新拒绝例；moved 9201→9208）。
- docs 批：本段随 docs 合并推（1250 卡关、1286 换底重读绿、1288 重读绿、1275 终读、1154 交回、1298/1273/1295/1269/1300 停步 WIP、1263/850 中段、tools 堆观察与名册上限、416 发布、卡 1302/1303）。

## 2026-12-31T05:52+08:00 批 68c 落（1288+1275；merge `ca0ff209db6d`）
- 落点 `ca0ff209db6d`（base `b45611fff2`；父 `e903ccf0b943`=1288 合并 + `fbce734d13`=1275 尖）；merged 2、skipped 0；builds 1（160.1 s）、regenerate 60.8 s、total 338.5 s；checks 全 exit 0；moved 9208→9214（+6：`with_arguments` 3、`attempt.depth_in_try` 2、`slice_const_with` 1）。
- 417 钉候选 `ca0ff209db6d`（develop 仍 `9bd62b220467`=416 钉）；68c 不含 1263（进 68d）、不含 1286（基线放宽待负责人，D-1231-48）。
- docs 批：本段随 docs 合并推（1288/1275 关卡、68c 落点、工具盘点 1303/1302、1263 交回与新卡 1304/1305、1286 清单与持有）。

## 2026-12-31T06:06+08:00 批 68d 落（1263；merge `8e4fa65706a4`）
- 落点 `8e4fa65706a4`：第一父 `46542e18da`（到达的 docs/internal 新到：开卡 1306/1307/1308 + 1301 scope），第二父 `dc0a6e861c92`（批合并：父 `4e055c7d53` + 1263 尖 `2f012e1d47`）；首次推 `dc0a6e861c92` 被拒（non-fast-forward，期间新到 `46542e18da`）→ 并入新尖重推成功；未重编。
- builds 1（273.3 s）、regen 104.9 s、total 479.0 s；merged 1、skipped 0；moved 9214→9214（0 增/删/移）；checks 全 0。4e055c7d53..8e4fa65706a4 9 文件 +713/−844（含删 `slot_table.h`）。
- 417 钉 = `8e4fa65706a4`（已同步晋级席）；docs 批：本段随 docs 合并推（1263 关卡、68d 落点）。

## 2026-12-31T06:29+08:00 批 68e 落（1295；merge `35d9b1b88fc1`）+ 418 起
- 68e：落点 `35d9b1b88fc1`（第一父 `1ccdb18e40`＝417 records 落点；第二父 `e94c33254c61` 批合并：父 `66a90b5029e6` + 1295 尖 `732fc024e4`）；首推 `e94c33254c61` 被拒（期间到 `b58c5d1449`/`1ccdb18e40`）→并入重推。build 55.0 s、regen 115.4 s、total 313.3 s；merged 1、skipped 0；moved 9214→9218（+4：compile.literal_context/context.generic_argument_out_of_range、compile.rest_params/rest_params.arguments_have_no_position、compile.with_arguments/with_arguments.{failed_argument,nullable_argument}）；checks 全 0。
- **418 起于 06:29:30，钉 `35d9b1b88fc1`**（job `20261230-222929-35d9b1b8`；基准=417 表；全量构建）。
- 68f（1300+1273）由合并位 2 随后起；卡 1315/1316/1317（1273 余段①②③）、1318（readings 压缩）已开。

## 2026-12-31T06:39+08:00 批 68f 落（1300+1273；merge `9b8583e7ea4`）
- 68f：落点 `9b8583e7ea4`（含 1300 尖 `26822db48156` 与 1273 尖 `00a011aaad`；并入到达 `34e08fee9024`＝1301 卡面更新）；build 后 regen、checks 全 0；moved 9218→9220（+2）。
- **1300 卡关**（旧装第 14 项 FAIL 已证、新装过；30 plan 129/129；`-Changed` NEW 0；冷编译无 >1% 稳定变慢；规则 29/30 全列）。
- **1273 卡不关**：绿的部分落地（1250 两慢例 8/8、int_array_state_last 中心差分、split 守卫、vmap with 行数），余段按 D-1231-51 次序另开卡 1315（array:sum_f）→1316（四形状之元组与数组）→1317（loop_to_each 多收集+反向归约循环），每段单独交。

## 2026-12-31T06:45+08:00 418（钉 `35d9b1b88fc1`）新红 1 条未发布；开 1319 + 卡表行；68g=1298
- 418 判 `new red`：`linear.loops loops.grad_struct_array_name_types`（归因 68e=1295 `builder_with.cpp` `visitWithNode` 的 `typedArgumentExpectedOf` 新用点）；已开卡 **C-1319**（frontend-dedup）并加卡表行（`2026-12-30-promotion-reds-cards.tsv`）；已令晋级席 `publish --job 20261230-222929-35d9b1b8` 重判发布、随后起 419（钉届时尖，含 68f）；修复派 1295 原车道 lane-rule-engine-b。
- 68g 起批：**1298@`fb0bc62494`** 单条（见架构 1298 history）。
- 慢层重测（run 063352_10220）：1310–1314 转绿已关；1309 仍红（`selftest/run.mjs:1909` summary 重跑期望 2/2 vs fixture 3/3；9a19996ec6 只改 console 一半）→ 派 lane-reds-448 改一行并重跑。

## 2026-12-31T07:13+08:00 419 已发布（no new red）；68h 落 1304；1319 修复交回待批（68i）
- **419 发布**：job `20261230-225046-5da094b7`、钉 `5da094b7a642`、06:50:46→07:06:45（15m58.4s）；`[records] 2026-12-31-promotion-419: 10923 cases, 37 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；`[gpu] 0 red, 0 new`；`[number] develop's tags 418…`；`[card] 卡表 140 statements, 138 spent`（`known_by_card=[]`、`unowned=[]`）；`[done] no new red`；对 418 表 0 差异（1319 红仍在基准、不算新）；missing 无；**develop=`5da094b7a642`**（from `35d9b1b88f`）、tag `promotion/419`；record 枝 `7c299e9bf71b`（records `09a8ad18cf50`）；records 落 integration `74503891bf6b`（父 `11eec5cd2d`+`09a8ad18cf`）；retention dropped 417；daily-all not due（8.0 h）；layer 854 s、checks 407 s 全绿；gpu-plans exit 0；plans 556。主检出 ff 到 `5da094b7a642`。
- **68h 落 1304**：落点 `e300f7ebebf2`（第一父 `74503891bf6b`、第二父批合并 `296854f1d9b8`；批合并父 `3102e1ea13`+`3d10d8afcb`）；build 114.5 s、首推被拒（到达 1286 step-four 记录 + 419 records）并入重推；moved 9220→9220；**1304 卡关**。
- **1319 修复交回**（lane-rule-engine-b，`lane/C-1216-1319-with-literal-anon` @ `c1eb46709bc`，底 `7015cc76c5`，1 笔 −7 行 `builder_with.cpp`）：去掉 1295 的 with 实参 `typedArgumentExpectedOf` 读点、恢复 `argumentSignature->withTypeAt(slot)`；`typedArgumentExpectedOf`/`Recorded` 定义与普通实参读点保留（1301 删老路）；loops 全 plan（`-Tier all` 四后端）197：191 pass/2 fail（slow 既有 ONNX 红）/4 skip，`loops.grad_struct_array_name_types` 与兄弟 PASS；三组（with_arguments/rest_params/literal_context）185/185；`-Changed -ChangedBase 7015cc76c5` 6364：5 红全在 417 表、`[NEW] 0`；checks 3/0；merge-tree 对 `11eec5cd2d` rc=0 树 `cff2360b78b7`；规则 29 未改、30 为此一处。**发 68i 单条**。
- lane-rule-engine-b 的 unbind 被拒（占 frontend-dedup 名额），仍挂 C-1319（已交回，卡待落点关）。

## 2026-12-31T07:27+08:00 68i 落 1319（`22787cddee`）；1319 卡关、1289 卡关；420 起
- 68i：1319@`c1eb46709b`（1 文件 `builder_with.cpp` −7）落 `22787cddee`（第一父 `ca7206b488`、第二父批合并 `e78279aabb9e`，批合并父 `a0ff117c67`+`c1eb46709bc`）；build 91.4 s、到达 2 笔（1301 卡加判据、1320 卡开）并入重推；moved 9220→9220；**1319 卡关**（真修在 1301：检查器记对、建图器 with 实参只读记录）。
- 1289 卡关：被 1298 取代（落 `b73b37c168`），graph.h 收工。
- 420 待发：1319 落点 `22787cddee` 已到，令晋级席起（钉=届时尖，含 68g`b73b37c168`、68h`e300f7ebebf2`、1319`22787cddee`）。
- 1318：等决策者看改后 diff（读回整包校验、旧包不动+21 名单）后放行。

## 2026-12-31T07:31+08:00 420 已起（钉 `22787cddeed6`，含 68g+68h+1319）
- 420：job `20261230-231541-22787cdd`、钉 `22787cddeed6a240d6529f5c922e1ac3a32f48ff`、07:15:42.107 起（68i 落点即起）；基准=419 表；1319 红在基准内，修好应消失；1318 未含（不另等）；phase measure → compile/判词随后。
- 68i 收尾：1319 落 `22787cddee`；1319/1289 卡关；docs 尖 `d2fe9fbee29`。

## 2026-12-31T07:28+08:00 68j 落 1309（`ecb45fcbb685`，快车道）；1309 卡关
- 快车道单条 1309（lane/C-1216-1309-daily-all-slow-verify@`3e3a6f1f70`，1 文件 1 行 `test/tools/selftest/run.mjs:1909`）：落 `ecb45fcbb685`（父 `b79560c999`+枝尖 `3e3a6f1f70`；无到达；builds 0、0.0 s；total 77.4 s）；**1309 卡关**。
- 自测耗时观察（实测 CPU 208–211 s、wall 310–376 s 远超 plan 注释）：决策者说归他工具侧、不开卡。
- 420 在测；1318 等决策者看改后 diff；其余在跑。

## 2026-12-31T07:34+08:00 420 已发布（自动；1319 红转绿）
- job `20261230-231541-22787cdd`；钉 `22787cddeed6a240d6529f5c922e1ac3a32f48ff`；07:15:42.107 → 07:33:12.618（17m30.5 s）；phase done、verdict **`no new red`**、publishError 无、newReds=[]、newCrashes=[]、turnedRedWithCard=[]、compile {exit:0, seconds:286}。
- 判词：`[records] 2026-12-31-promotion-420: 10923 cases, 36 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；`[gpu] 0 red, 0 new against 419`；`[card] 139 statement(s)/138 spent`、`known_by_card=[]、unowned=[]`；missing_cases 无；known 28、unread 2。
- 红表：419 的 41 行 → 420 的 40 行，唯一差异行 = `linear.loops loops.grad_struct_array_name_types`（消失=修好，1319 撤回后由 1301 真修，已在本钉内）；`vanished_reds: 1`。
- 落点：**develop = `22787cddeed6`**（由 `5da094b7a642` 快进）；tag `promotion/420`；record 枝 `record/promotion-420-22787cddeed6` = `32f94db1b49b`（records `aed44206ed2b`，durations `32f94db1b4`）；**records 落 integration = `c8aa46f20d5d`**（父 `e149ec07d9` + `aed44206ed2b`）；68j（`ecb45fcbb6`）在链上；1318 未落。
- 其他：retention dropped 418（2 kept）；daily-all started；layer tree 938 s（plan 856.7、load 23.59）、checks 1 run/0 failed（393 s）；gpu-plans 0 red；[plans] 556。merge-seat-1 待命；420 起跑后无 421。
- 1309 卡已关（68j）；1315 已交回进 68k（seat-2 预检完、等 heap 回落起批）；1316 绑定 refcount-base（1315 车道）待「起」。

## 2026-12-31T08:20+08:00 421 已发布（自动）
- job `20261230-234504-6917e291`；钉 `6917e291dbde1f82bb876cc0955cf8ecf0e9ba06`；07:45:04.467 → 07:57:52.577（12m48.1 s）；phase done；**verdict `no new red`**；`newReds=[]`、`newCrashes=[]`；compile `{exit:0, seconds:158}`。
- **本趟层=仅 fvm**（420pin→421pin 只多 68k 的 `src/stdlib/rulesets/vmap.cml`，不声明其它后端 → promote 取 default fvm）：`[layer] backends: fvm -- default (fvm)`；`[records] 6908 cases, 30 red, 0 new, 0 new crash`；`[gpu] 0 red, 0 new`；`[known] 7`；`[unread] 8 red copies of the baseline were not read here`（6 条 nvm 红拷贝：loop_gradient.for_while/struct_weight/two_states/two_tangent_states、autodiff_library_reverse two_loops、open_shape_loop_round_counts）；421 表头：37 failed in this layer、7 known、38 left、8 not read carried from baseline；红表 420→421 各 40 行、12 行差异（6 条 nvm 行改为 unread 说明、同 6 名）；`[card] 140 statements / 139 spent`；`cards_at_publish={read_at:6917e291dbde, known_by_card:[], unowned:[]}`。
- **落点**：develop = `6917e291dbde`（`develop_before 22787cddee`，快进）；tag `promotion/421`；record 枝 `record/promotion-421-6917e291dbde` = `ce753bd09965`（records `50ebbba23bed`）；records 落 integration = `5a12ad405cf5`（parents `6917e291dbde` + `50ebbba23bed`）；retention 丢 419（留 2）；daily-all 已起。
- 计时：compile 158 s；layer tree exit 1（transfer 17.6 + wait 0.0 + build 49.5 + plan 593.0 + load 25.21；total 671 s）；checks 1 run/0 failed（273 s）；gpu-plans exit 0；`[plans] 556`；host load 25.21–44.97。
- 下一步：68l 等 1321/1269/1246-1/1301/1320/1254/1279/1154（850/1316/1218/1281/1282 视交回）；1318 快车道（D-1231-64）在 merge-seat-2。

## 2026-12-31T10:02+08:00 D-1231-83：堆停手做法（1325 撤卡，做法记在此）
- **做法（决策者令，记 release 线，不占车道）**：DSH 堆 **≥85%**（约 27 GB 上下）→ 先令全部车道把手上一小步提交到本枝后**停手**，并**结束已交回、不再复用的会话**；隔 ~5 分钟复读：回落（如 27.5→25.7 GB，回收约 1.8 GB）就按序放回（一次 1 条、约 2 分钟一条，先放紧要的）；停了仍不降 → 请负责人找空当**重启 DSH**（堆上限不调小）。放回后堆又到 **≥27**（86%）→ 再减到 5 条（留最紧要的），空槽不补；**≥28**（89%）→ 停手+请重启。改插件提醒文字归决策者。
- 10:00 报点后读数：09:47 26.7→09:52 25.7→约 09:58 又 27.0（8 条干活时在 25.7↔27.0 起伏）；**D-1231-83**：减到 5 条（留 1326/1324/1269/850/1246），1320/1154/1301/1282/1218 做完手上一步提交后停；4 个空位重启前不补。
- 其余 D-1231-83：S5 等 1246 第二笔合入后开、1235 跟在 S5 后（现在都不开卡）；**423 不按钟点**：1324 或 1246 第二笔合入且尖上有编译器改动就起，11:15 前无新编译器改动不起；850「`loop … do` 无语法入口」交回须附参考页行号，参考页若写可以即编译器缺口另报、不得当不存在删掉。

## 2026-12-31T10:14+08:00 堆 27.0→22.7/31.4（72%）：原因未定（D-1231-89 更正）
- 10:12 面板：DSH JS 堆 **22.7/31.4 GB（72%）**（09:55 决策者读到 27.0；09:58 WS 25.59；10:06 WS 25.46）；10:17 面板 24.5（78%，1218/1282 于 10:16:56/57 起之后回升 1.8 GB）。**我未发过任何关闭/结束会话请求（也没有这个工具），09:58–10:04 的停手是各车道自己结束回合；没有会话被结束**（1218 10:16 仍能唤醒、1324 会话 2f6bdfe2 10:17 仍在跑）。因此「结束已交回会话能放内存」无依据：**原因未定**（GC/波动可能），不写进做法（D-1231-89）。记本页、不另开卡（按 D-1231-83 第 2 条）。
- 当时据 D-1231-86「堆低于 26 再放」放 1218；1282 等下一次心跳确认 <26 稳住再放（D-1231-82）；空着的 4 个位置按 D-1231-83 仍留空。D-1231-86/G-1231-88 的「≥26 不加、≥27 减回 5」仍以实测堆为准。

## 2026-12-31T10:17+08:00 D-1231-88：不重启；放行次序与堆规则；交回合入后随手结束会话
- 决策者答：不重启；1282、1320、1154、1301 隔两分钟依次放，1326/1269/850/1246/1218 继续，**最多 9 条开发车道**；堆 ≥26 不再加，≥27 减回 5 条；4 个空位留到 14:00 再看。**以后每条车道交回并合入后，会话随手结束，别攒到堆高才清**（这次降 3 GB 说明占地方的是它们）。
- 已放 1282（10:16）；排 10:18:40/10:20:40/10:22:40 三个检查点，各先读堆，<26 才依次放 1320→1154→1301。850：c1 无论旧路崩不崩都要修（旧路也崩先报崩点与哪个槽；同因仍在 850、确属别处才另开卡）；d1/f1 归 850 走端口。插件「催补空位」「记进一条卡」两句由决策者改。

## 2026-12-31T10:20+08:00 423 发布：no new red（基准 420，层 all）；develop=`538e21dc31`；记录落 `48137c2859`
- job `20261231-020556-538e21dc`、钉 `538e21dc31`、10:05:56 起；compile 10:08:53 过（98 s）；**verdict=`no new red`**；`comparedWith=2026-12-31-promotion-420-reds.tsv`，`baselineNote=baseline is promotion 420: promotion 422 read fvm, which does not cover this reading's back ends (all)`（**层 `all`，422 表只读 fvm，故对 420 表**）；`newReds=[]`、`newCrashes=[]`；10:18:44 tag `promotion/423` 推到 `538e21dc31`（`the next promotion counts from it`）；publish-records 10:18:54 推 record 枝 `48137c2859` 到 integration（纯记录批）。
- 读数：`origin/integration`=`48137c2859`（`9a0ac7b364` 之后）；**`origin/develop`=`538e21dc31`**（`d0978ea746` 之后）；tag `promotion/423`=`538e21dc31`；423 首读含 1246 第一笔（compile 改动）+ 1324，`no new red`。daily-all 按规则（每天第一次晋级发布后）由负责方起，未见自动任务时视为待办。
- 在跑：dev 1246/1269/1326/850/1218/1282/1320（1324 会话解绑、待结束）+ 席位 1（空闲待命）；p6 buffer。

## 2026-12-31T10:21+08:00 423 判词全文与记录（merge-seat-1 报）
- time 10:05:56.404→10:19:10.279（13m13.9s）；phase done；`publishError` 无；`expected / actual`：`[records] 2026-12-31-promotion-423: 10949 cases, 36 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；`[gpu] 0 red, 0 new against promotion 420`；`[number] … develop's tags 422, reports of the measured tip 422, other jobs 422`；`[card] … 140 statement(s) / 139 spent`；`cards_at_publish={read_at:538e21dc3173, known_by_card:[], unowned:[]}`；`[unread] … 2 red copies of the baseline were not read here`；**`[known] 52 case(s) taken in as known`**（grad_capture 7×4 + guard 6×4）；`[done] no new red`；missing_cases 无。
- 基准：`comparison.against=2026-12-31-promotion-420-reds.tsv`（423 读 all，422 只读 fvm 不覆盖）；对 420：new 0/crash 0/vanished 0/unread 2/unattributed []/turned_red_with_card []、red_table_rows 36；对 422 表：40 行→12 行差异 = 6 条 nvm 红行由 `unread … stays a red` 复原为 `exit expected exit 0, got exit 1`（`loop_gradient.for_while/struct_weight/two_states/two_tangent_states.nvm`、`modules.autodiff_library_reverse autodiff.two_loops.nvm`、`transforms open_shape_loop_round_counts.nvm`）。
- 落点：develop=`538e21dc3173`；tag `promotion/423`=`538e21dc31`；record 枝 `record/promotion-423-538e21dc3173`=`d5595d5eb23e`（records `f4a21777be`、durations `d5595d5eb2`，父 `f4a21777be`）；records 落 integration：merge `48137c2859d7`（parents `9a0ac7b36478` + `f4a21777bef0`）；`retention: dropped promotion 420 (2 kept)`；**daily-all started**；layer/checks：`tree exit 1 (transfer 14.3 s, build 51.9 s, plan 612.7 s, total 696 s)`、checks `1 run, 0 failed (335 s)`、gpu-plans exit 0、`[plans] 556`。seat 待命。

## 2026-12-31T14:00+08:00 1193 落 `c88795f9dd`；424 按「1328 在 424 前落」暂缓，等 1328 落点；1316 等 1326 首笔
- 现尖 `c88795f9dd`（含 1218/1320/1193）。merge-seat-1 报落点已核、问是否起 424（`promote.mjs start --publish --tip c88795f9dd`，层预计 all 因 1218/1320/1193 改 `src/`；424 基准=423 表）。**判：暂缓**——既定「1328 在 424 前落」，1328 仍在等开发位（1329 占 1301 的位；1329 落定→1301 验 165→0；1328、1256 等常跑空位，1328 先）。令到时钉**当时**的 `origin/integration` 尖（不预钉 c88795f9dd）、读 423 表、层 all。已告决策者（默认等 1328；可改令）。merge-seat-1 先备 pin/层/基、待命；seat 树净 `559236fcc346`。

## 2026-12-31T14:20+08:00 D-1231-101：424 现在起——钉现尖、基准 423、层 all；1328 不再挡 424（实测现有布局不触发）
- 决策者：尖上已攒三批编译器改动（构造不留临时数组=1218、头文件拆分=1320、编译期循环上限=1193），发布席位空着就现在起 424；钉现尖、基准 423；**1328 实测现有布局不触发，不再挡 424，照常随后合**。已令 merge-seat-1：fetch 核尖后钉现尖（现 `c88795f9dd`；若 fetch 后尖动则钉 fetch 到的尖并写明）、读 `2026-12-31-promotion-423-reds.tsv`、层 `all`、`promote.mjs start --publish --tip <尖>`；起后报 job/钉/时窗/层/基准，读完报判词原文。

## 2026-12-31T11:55+08:00 424 已起：job `20261231-035500-c88795f9`，钉 `c88795f9dd`，层 all，基准 423 表，全量重编
- merge-seat-1：11:55:00.669 起 `promote.mjs start --tip c88795f9dd4b9355916bf79f754caf959c98398c --publish`（START_EXIT=0）；fetch 后尖未动（ls-remote == c88795f9dd）、develop=`538e21dc3173`、`promotion/423`=`538e21dc3173`。层 `all`（1218/1320/1193 的 src 改动触发；1697 entries 全读）。基准 `2026-12-31-promotion-423-reds.tsv`。`this run builds from nothing: clearing build/`（全量重编）。seat 切到 `c88795f9dd` 树净。等 `[compile]`/判词/落点。

## 2026-12-31T11:59+08:00 424 compile 过（192 s）；读在测
- `[compile] the measured commit passes the profile compile check (192 s, D:\Temp\camel-gate-state\promotion\20261231-035500-c88795f9\compile.log)`，11:59:30 exit 0；phase `measure`（tail 到 `export_collect_reverse_refused_by_name`）。等判词/落点。

## 2026-12-31T12:12+08:00 424 发布完成：判词 `no new red`、0 新红 0 新崩溃、消失 4 红；develop → `c88795f9dd`；integration → `6a0d853799d0`
- merge-seat-1：job `20261231-035500-c88795f9`，钉 `c88795f9dd4b9355916bf79f754caf959c98398c`，时窗 03:55:00.669Z→04:12:09.245Z（17m08.6s），phase `done`，verdict **`no new red`**，`publishError` 无，`newReds=[]`、`newCrashes=[]`；compile `{Release, exit 0, 192 s}`；层 `all`；基准 `2026-12-31-promotion-423-reds.tsv`；`[card] internal/reports holds no card table`（卡表已归档，无 spent 行）；`[known] 52`、`[unread] 2`。判词原文：`[records] 2026-12-31-promotion-424: 10953 cases, 32 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；`[gpu] 0 red, 0 new against promotion 423`；`[done] no new red`。comparison：`new_reds:0, new_crashes:0, vanished_reds:4`（`loop_gradient.two_states.fvm/nvm`、`two_tangent_states.fvm/nvm`）、`unread_reds:2`、`red_table_rows:32`；红表 423 40 行 → 424 **36 行**（84 failed / 52 known / 34 in table / 2 carried）。
- **落点**：develop `538e21dc3173` → **`c88795f9dd4b`**（04:11:14 快进）；tag `promotion/424`=`c88795f9dd4b`；records `dbdd98aa88b2`；records 落 integration 的合并 **`6a0d853799d0`**（parents `c88795f9dd4b`+`dbdd98aa88b2`，tree `f24250761575`，04:12:09 直推落定，moved `9231→9231: 0`）→ **现 integration=`6a0d853799d0`**；record 枝 `record/promotion-424-c88795f9dd4b`=`c3c6855541bd`。
- **异常**：`[publish-record]` 推记录枝时 `ssh.github.com:443` 连接超时 → tool 仍自行推 tag 并落 records 合并，但记录枝未到 origin；seat-1 按 tool 指示手工补推 `record/promotion-424-c88795f9dd4b`（PUSH_EXIT=0，`ls-remote` 已见）。落点与记录无缺，只补枝 ref。其余：layer tree `{exit 1, transfer 15.9 s, build 47.4 s, plan 845.7 s, total 922 s}`、checks 1 run 0 failed（379 s）、gpu-plans exit 0、retention 丢 422（留 2）、daily-all 已起。seat `c88795f9dd4b`、publish `6a0d853799d0` 树净。
- 424 后：1328 已在新底上出提交 `ece02640ef`（先填闭包后写结果槽）；1326 在换底；其余看交回。清枝：见 tools history。

## 2026-12-31T13:05+08:00 1328 落 integration `947a94816889`（单枝编译批）；integration 现 `947a948168`、develop 仍 `c88795f9dd`；C-1216-1328 已关
- merge-seat-1：M=`947a94816889318c0a1ec4678d7e3b92c2d9f43f`，`ls-remote` 尖==M，`cat-file -p`：tree **`28b3e42ce7b8136dd68826d5c985b91316cf1313`**（=预核 merge-tree）、p1 `6a0d853799d0`、p2 `e7331a31a208`（第二父==枝尖）；`is-ancestor e7331a31a2`/`6a0d853799` rc=0；`MERGE_EXIT=0`（12:25:19→12:29:01，merged 1、skipped 0、**builds 1, 26.1 s**、total 221.2 s、pushed yes）；编译输入 3/7 文件（`graph_runtime_support.cpp` 等），**`these sources are already built … nothing is compiled`**（复用 free-recorded 同源 install）→ `build (1 merge(s)) exit 0 in 26.1 s`；**regen 需且已跑**（宿主 66.2 s exit 0），**无文件变化**（tree==merge-tree，无追加提交，普通两父合并）；guards 全 `0/0`；process-traces 2 commit（1 read、1 merge not read、0 traces）；**moved-entries 9231→9233（+2 新例）**；seat `947a94816889` 树净。`F` 落点后 integration 由 `6a0d853799` → **`947a948168`**（develop 仍 `c88795f9dd`，待下次晋级快进）。
- **C-1216-1328 已关**（`--commit 947a94816889`，refcount-default）。

## 2026-12-31T14:10+08:00 1326 落 integration `419305c76c0e`（三提交一起合，单枝编译批）；C-1216-1326 已关；1316 放
- merge-seat-1：M=`419305c76c0eadbb28848a2ea7ea8dca129aab28`，tree `14ec233da0fed09d126cde2c5df48eca06f6b2e8`（=预核 merge-tree）、p1 `947a94816889`、p2 `706ad823e5`；3 笔全在（`884aea4b70`+`a3f0f6db18`+`706ad823e5`），`lane/C-1216-1326-first` 未合；MERGE_EXIT=0（12:38:39→12:43:15，merged 1、skipped 0、**builds 1, 75.3 s**、total 275.4 s、pushed yes）；**真编译**（8/28 文件进构建；`BUILD_STEPS steps=111 compile_ms=22147 link_ms=2595 longest=Release/libcamel.so:1105`）；regen 宿主 42.1 s exit 0 **无文件变化**（tree==merge-tree，普通两父合并）；guards 0/0；process-traces 4 commit（3 read、1 merge not read、0 traces）；**moved 9233→9241（+8 `array_stack.*`）**；seat `419305c76c0e` 树净。落点后 integration=`419305c76c0e`（develop 仍 `c88795f9dd`）。
- C-1216-1326 已关（`--commit 419305c76c0e…`，architecture）；1316 已令 lane-stream-s3-fuse 换底到 M 开工（树 `refcount-base`）。

## 2026-12-31T14:45+08:00 D-1231-108：起晋级 **425**（钉现尖 `419305c76c0e`、基准 424 表、不等 1329）；1329 交回优先合、合后起下一轮
- 已核：`ls-remote origin refs/heads/integration` = `419305c76c0eadbb28848a2ea7ea8dca129aab28`；`origin/develop` = `c88795f9dd4b`；**424 表在 integration**：`internal/reports/2026-12-31-promotion-424-reds.tsv`（+`…424.record.json`；主检出 develop 上无）。
- 已派 merge-seat-1：`promote.mjs start --publish`，钉 `419305c76c0e`、基准 424 表、tier all；报 job id/记录枝/钉的 sha/基准表名/读数计划；按原节奏读、读完按工具发布（不手推 develop）；发布闸＝新增崩溃 0、新红都有卡；425 跑期间 1329 若交回，由 merge-seat-2 优先合（单枝/插批，不挡已钉的 425），合后起下一轮。

## 2026-12-31T14:55+08:00 425 已起：job `20261231-050256-419305c7`，钉 `419305c76c0eadbb28848a2ea7ea8dca129aab28`，基准 424 表，层 all，记录枝 `record/promotion-425-419305c76c0e`（待建）
- merge-seat-1：`node scripts/promote.mjs start --tip 419305c76c0eadbb28848a2ea7ea8dca129aab28 --publish`，START_EXIT=0，startedAt 05:02:57Z（13:02:57 +08）；fetch 核钉==当时尖，`ls-remote` integration 仍该 sha、develop `c88795f9dd4b`、`promotion/424`=`c88795f9dd4b`；**尖若被 1329 推动不换钉**；layer all（因 `bytecode_semantics.h`、`graph_runtime_support.{cpp,h}` 变）；`-Tier fast -Backends all -Jobs 16 -Plan test/plans -Kind promote`；现 phase measure（builds from nothing 全量）。读数计划：① compile（独立 checkout `tree-debug-info` Release 2–3 分）② measure（宿主 all 构建 + 556 计划 fast + gpu plans + checks，约 14–15 分，参照 424 的 922/924 s）③ compare 对 424（预期 new_reds 0 / new_crashes 0 / vanished 0 / unread 2；红表 32；known 52；1328 两例 + 1326 array_stack 19 例为新跑例，cases 或高于 10953）④ records → publish（工具自推 develop/tag/记录枝，不手推）→ done。发布闸：新崩溃 0、新红有卡；1329 期间交回只报不合。

## 2026-12-31T15:00+08:00 D-1231-109：重启前守 8 不放宽；空位补员次序 1332（850 后）→ 1330（1329 后）→ 1279 → architecture → tools；欠员提醒重启前不逐次报

## 2026-12-31T15:10+08:00 425 [compile] 过：`2026-12-31T05:10:19Z [compile] the measured commit passes the profile compile check (292 s, D:\Temp\camel-gate-state\promotion\20261231-050256-419305c7\compile.log)` exit 0；phase measure（tail 到 `each.effectful_rounds_value_follows_the_join.nvm`）；等 compare/判词

## 2026-12-31T15:30+08:00 **425 已发布（自动）**，判词 `no new red`：develop `c88795f9dd4b`→`419305c76c0e…`，tag `promotion/425`=`419305c76c0e`；记录枝 `record/promotion-425-419305c76c0e`=`ee9cc94accd7`（已推）；records 落 integration **`a10218cdc596`**（parents `419305c76c0e`+`3789d26987c2`，tree `9d5a70620958`）→ **integration 现 `a10218cdc596`**；retention 丢 promotion 423（kept 2）；daily-all started
- merge-seat-1：job `20261231-050256-419305c7`；钉 `419305c76c0e`（起时==尖，期间尖未动、1329 未落）；时窗 05:02:57.101Z→05:27:54.548Z（1497.4 s）；compile `{Release, exit 0, 292 s}`；层 all；基准 424 表；`publishError` 无。
- 判词原文：`[plans] 557 plan file(s) in the whole fast layer, the run printed 557`；`[records] 2026-12-31-promotion-425: 10980 cases, 32 red, 0 new, 0 new crash, 2/2 re-run timeouts green`；`[gpu] 0 red, 0 new against promotion 424`；`[number] promotion 425: develop's tags 424, reports of the measured tip 424, other jobs 424`；`[card] the card table read at 419305c76c0e: internal/reports holds no card table`（`cards_at_publish={known_by_card:[], unowned:[]}`）；`[unread]` 同 2 条；`[known] 52 case(s) taken in as known`；`[done] no new red`。
- comparison：`against 424`、`baseline_note:null`；`new_reds:0, new_crashes:0, vanished_reds:0, unread_reds:2, unattributed:[], known_by_card:[], turned_red_with_card:[]`；`red_table_rows:32`；**红表 424→425 各 36 行、0 行差异**（表头 `# 84 failed in this layer; 52 taken in as known; 34 left in this table, 2 not read here and carried from the baseline`）。**425 表成为新基准**：`internal/reports/2026-12-31-promotion-425-reds.tsv`（行同 424）。
- 落点：develop 快进 05:27:02.553；`ls-remote` 核记录枝已推；records merge 05:2x；moved-entries：develop 推 9231→9241: 10 added（1328 两例+1326 八例，均在 425 读数内）、records 落 integration 9241→9241: 0。
- 计时：compile 292 s；layer `tree exit 1 (transfer 15.0 s, wait 0.0 s, build 78.6 s, plan 1259.9 s, load (min 1m) 55.95; total 1368 s)`；checks `1 run, 0 failed (467 s)`；gpu-plans exit 0。seat `419305c76c0e` 树净、publish 树净。1329 期间未交回，未起合并批。

## 2026-12-31T14:00+08:00 文档批推 `4f5f7dbf1bd1`（p1 `8159fab714f6`）：写进 425 发布、1256 落点、1329/1279 派工、D-1231-100..111；integration 现 `4f5f7dbf1bd1`（docs 批到达；1256 落 `8159fab714f6`）

## 2026-12-31T14:15+08:00 **晋级 426 已起**（merge-seat-1，14:14:21）：job `20261231-061420-e7f53b8b`；**钉 `e7f53b8bd210390b07c5bd35ee4e521d9d84e045`**（fetch 核==当时尖，ls-remote==该 sha）；记录枝 `record/promotion-426-e7f53b8bd210`；基准 `2026-12-31-promotion-425-reds.tsv`；层 `all`（-Tier fast -Backends all -Jobs 16 -Plan test/plans，build from nothing）；起时堆 25.0/31.4（79%）、lanes running 9（merge 1/1=seat-2 + dev 8）、host load [35.68,37.26,44.01]/32、disk free 105 GB；develop 仍 `419305c76c0e`。预期 compare 对 425 表 new 0/crash 0/vanished 0/unread 2；尖上新增 1329 的 compile.loop_value_stateless/* 12 例为已见新例。

## 2026-12-31T14:52+08:00 **426 发布完成（verdict `no new red`）**
- job `20261231-061420-e7f53b8b`；钉 `e7f53b8bd2`；时窗 06:14:21→06:49:21Z（35m00s）；compile Release exit 0/97 s；层 `all`；基准 425 表。判词原文 `[records] 2026-12-31-promotion-426: 11013 cases, 32 red, 0 new, 0 new crash, 11/11 re-run timeouts green`（11 例首跑超时复跑全绿；plan wall 1120.7 s 较 425 的 776.0 s 慢，宿主在跑 5 车道）；`[gpu] 0 red, 0 new`；`[number] promotion 426: develop's tags 425, reports of the measured tip 425, other jobs 425`；`[card] the card table read at e7f53b8bd2: internal/reports holds no card table`；`[unread] baseline read all, this reading read all; 2 red copies`；`[known] 52`；`[done] no new red`。comparison：new_reds 0、new_crashes 0、vanished_reds 0、unread_reds 2、unattributed []；红表 425→426 各 36 行、0 行差异（表头 34 行在表、2 行 unread/carried）。
- 落点：develop 快进 `419305c76c0e`→`e7f53b8bd210`；tag `promotion/426`＝`e7f53b8bd2`；record 枝 `record/promotion-426-e7f53b8bd210` @ `352088fda460`（records `6d833c7a2e29` + durations `352088fda4`）；records 落 integration merge **`e2494d6933a5`**（p1 `d50acd4ca7`、p2 `6d833c7a2e29`、tree `0197daff439a`）；`is-ancestor e7f53b8bd2`/`6d833c7a2e` rc=0；retention dropped 424（2 kept）；daily-all started。
- 期间到达：`e7f53b8bd2`→`ba4988cf17`（test: one reading per property, and the unread coverage table is gone）→`65251e9381`（Merge fsh-dev）→`7b165bbb18`（docs: the editing interface C++ passes change a graph through）→`2ff4208dfc`→`d50acd4ca7`（Merge fsh-dev）；记录合并 p1 即 `d50acd4ca7`，未丢到达。moved：develop 推读数 9241→9259（+18＝1256 的 6 例+1329 的 12 例，均在 426 钉上）；record 枝 9259→9259；records 落 integration 9246→9246（0/0/0）。
- 计时：compile 97 s；layer `tree exit 1`（transfer 11.0 s、wait 0.0 s、build 79.4 s、plan 1929.0 s、load 35.29、total 2034 s；[SPLIT] build 48.0 s/test 1120.7 s）；checks 1 run/0 failed（781 s）；gpu-plans exit 0（746 s：total 212/pass 200/fail 0/skip 12/red []）。426 起时堆 79%→现 84%；停车次序（D-1231-114）：27 GB 先 1286 再 1330、不停 1154；426 发布后决策者请人重启 DSH，已发各车道先本地提交、留枝留树。

## 2026-12-31T15:10+08:00 **DSH 重启后接班**：9 条车道 + 两合并位按树重起并自绑，恢复次序合并位 → 850/1269/1301 → 其余六条
- 重启时点已提交枝：850 `cb92cd82e5`（22 笔）、1269 `a472845d49`、1279 `56b954957b`、1301 `127baea255`、1316 `4e987e40f6`、1330 `e6273b6c3e`、1286 `59f926227d`、1246 `f2bb2a452e`（含两笔 DEBUG 调试提交，待撤）、1154 `7b3759f65a`；merge-seat-1 在 `e2494d6933`、merge-seat-2 在 `e7f53b8bd2`，均干净、无批。
- 主检出从 `419305c76c0e` 快进到 develop `e7f53b8bd2`；integration 仍 `e2494d6933`；基准红表 `2026-12-31-promotion-426-reds.tsv`。宿主旧读数仍在跑：build 槽 850（47396），test 槽 1286/1316/1301；各车道先取回旧读数，不重起同一趟。
- 接班次序：先九条就位并报 status/log 原文；稳定后加 1332、1248 余项、tools 一条；到 11 条停一下报堆读数，低于 20 GB 再补到 14。新卡 1333/1334/1335 已入 `defects`、`refcount-default` 的卡表。

## 2026-12-31T17:50+08:00 **427 发布 15579c037b；428 钉 65818f 不发布（列全新红）；429 待 16 条修完**
- 427（job `20261231-080254-15579c03`，钉 `15579c037b`，28m05s，verdict no new red；records 落 `228659686ecf`）；427 的每日整树 daily-all **not due**（12-30 记录 17.4h<20h）；427 不含 1301/1330/1154/1281/1279。
- 第五批 1281 落 `760e45`（p2 `2d9d30112d85`）；第六批 1279 落 `65818f32aa`（p1 `9ad20156fe` 撤表后尖、p2 `6bc6c1056f`）；428 钉 `65818f32aa`、**不带 `--publish`**、job `20261231-092035-65818f32`，只为列全新红（16 条 1342/1343/1344）；修完 16 条起 429 发布；D-140：相对 develop 新红不入卡表（卡表只登记 develop 上本有红），44f5 的 16 行撤（9ad2015）。
- 12-30 整树 daily-all 的 8 条慢红仍待下一趟 daily-all 后按家族开卡/核（427 的 not due）；428 不发布故无 daily-all。D-142：余下合并不等 428；seat-1 空着编 1338/1317、16 条三笔优先。

## 2026-12-31T17:44+08:00 **428 verdict: new red and new crash（32 新红 + 4 新 crash；未发布）**
- job `20261231-092035-65818f32`，钉 `65818f32aa`，未 `--publish`；phase done 21m28s；**11082 cases / 60 red / 32 new / 4 new crash**；gpu 0 新；known 52；1/1 timeout 重跑绿；记录 `2026-12-31-promotion-428-reds.tsv`。
- 32 新红：**A 已归属 16** = 1342 blocks×4、1343 callback×8、1344 unwrap×4；**B 另 16** = `compositions.grad_of_grad_quartic` fvm/nvm（2）、`jvp_closure_call.tuple_closure_pair_same_signature` fvm/jit/nvm/prl（4，**同时 4 new crash**）、`lifted_member_call` 6（hessian_of_a_quadratic、nest_cube、nest_quartic、nest_square、nested_grad_min、nested_grad_through_a_binding）、`modules.autodiff_library_reverse autodiff.refuses_nested_grad` fvm/jit/nvm/prl（4）。
- 428 未发布（D-140：新红不进表、不发布）；429 不能起（32 新红 + 4 新 crash）；无 daily-all。B 组+crash 待决策者定卡/归属；候选 1281(760e)/1279(65818f)/1330-1154(0c485)。

## 2026-12-31T17:52+08:00 **428 的 16 新红+4 crash 归 1281；1281 选测缺口**
- 428 的 B 组 16 新红+4 crash 归 1281（760e，`pullback.cpp`）：4bb004b6dd..65818f32aa 唯一代码变动；1279 非因。1281 交回只有 138 例 compile/rulesets+smoke，未跑 `-Changed`/未覆盖 autodiff 计划（映射本会选中 feat/transforms 的 16 红计划）→ 选测缺口漏网。另开 defect 卡 1348（修或裁撤）；已请示决策者打断 lane-grad-slow（现做 1280）。428 未 publish、不落记录枝、不落 daily-all；429 编号仍比 427。**另：我的文档批 1035e55152 压了 seat-1 批八底 ee06987ae4**（17:48:16 推；批八 17:47 起），批八会被到达检查拒，已让 seat-1 重底 1035e55152 重起，白编记我头上。

## 2026-12-31T18:18+08:00 **批九落 e119a924bc；D-151 ①②**
- 批九 `e119a924bc`（1339+1344@a3e16b4554、1347 单元1@b30d756048）；1344 已关、1339/1347 仍开。**429 路径**：批十 revert 760e45f073（B 组）+ 1343+1340 落 → 32 新红+4 crash 清；1348 修复后补交。
- **D-151 ①**：改 autodiff/transforms/rulesets 的枝交回必点名 feat/transforms 整目录+feat/modules 全部 autodiff 计划+compositions 四后端（不算整层）；1281 当时只加两份是决策者点少了。**②**：文档推集成不作废在编批（merge-batch 自并再推不重编；不为此停重起，只 exit 3 停）。**⑧**：名额下限推 fsh-dev 856d756032（arch 2、refcount 1），快车道合后放行删 view。develop 落后 77 是 428 未发布所致，429 仍等 32 红+4 crash 清。

## 2026-12-31T18:30+08:00 批十停编等裁（1279/1281 归因）；18:03 取消那趟白编 1 次；1337/1283 换底重读
- 18:30：批十**未起编译**——seat-1 的 revert-1281 枝读数 18 红（B16 逐名俱在 + two_loops×2 旧红），B16 归 1279（A/B 定论）；等决策者裁 revert 1279 还是 1348 归 1279 修。seat-2 备批十一；批十/十一含 1343+1340、1339+addArm、850、1269、1216、1284、1341、1347 单元 2、1337、1283、1284 等（按裁定与换底读数排）。
- **18:03 那趟取消的账**（seat-2 报，排批人=协调者口径改动引起）：job 以 4677865482 为基含 1216@bb895570d9 起，host 建 504/505 buildExit 0（build 63 s/墙 158 s）；18:06 左右杀 node（pid 49600/49280），**未做树检查、未 push、未落提交**，host 建结果被弃未复用 → **白编 1 次（约 63 s build / 158 s 墙），不是 0**。原因：1216 旧底读数换口径（规则 16）。账记排批人。
- revert-1281 枝（01378fab0784）曾误推到 origin `lane/C-1216-1348-revert-1281`（temp worktree 缺钩子绕过拒 lane 枝的钩子）；**协调者已删远端 ref**，本地留备查；lane 枝不推远端。
- 1283（lane/C-1216-1283-onnx-export@87e47fc8d8，底 44f539184d）与 1337（54145a534b，读数底 1035e55152）交回：7/7 转绿/NEW 0 与 168 pass，但底是旧底 → 按规则 16 已派车道换底 `1fe9609b58d` 重读后再入队（不是合并位的事）。
- fsh-dev 856d756032 已由快车道落 67047c8ec2（arch 2/refcount 1 下限生效）；文档批落 1fe9609b58d（1344 关、D-151、线 next、function-value history 归档 Camel-Archive 留指针；internal 85013→84396 行/294 文件过帽）。1269 grad_vmap_f×4 非底红（疑 1269 自致）；lane-nvm-residual 1297 解绑仍被拒（保留占位等删 view 卡）。

## 2026-12-31T18:40+08:00 批十＝revert 1279 整笔 + 1343（D-1231-153）
- 批十（seat-1）：最前放 revert 枝，把 65818f32aa 整笔 `git revert -m 1`（1279 五笔一起）在现尖 `1fe9609b58d`（或 67047）上起枝；编译 + 点名 4 计划四后端（B16 全绿、two_loops×2 旧红）→ 即编；**1343 交回就一起编**；若 1339 ①②/1344 依赖编不过报缺的名字。seat-2 备批十一：1339 四修+addArm（kernel-tidy 转去 1348 后 addArm 暂缓）、850、1269、1216、1284、1341、1347 单元2、1337、1283（换底重读后）等。
- revert-1281 枝（01378fab）作废备查；远端 lane 枝已删。18:03 取消那趟白编 1 次（63 s build/158 s 墙）账记排批人。

## 2026-12-31T18:40+08:00 文档批 6cf46accc6 落；批十/十一就位
- 文档批 6cf46accc6（纯 internal/work+card：18:30/18:40 记录、1351/1352/1353 开卡、1348 改名、线 next）已推；internal 84460 行/294 文件。
- 批十（seat-1）= revert 1279（65818f32aa 整笔，在最新尖起枝；编译+4 计划四后端 B16 绿、two_loops×2 旧红→即编）+1343（lane-graph-fuse 换底新尖+1340 后交回，交回即一起编）；若 1339 ①②/1344 依赖编不过报缺 name。批十一（seat-2）备：1216@3ec33a437b（e119 读数齐）、1284@9d8d5ffb5a、1339 四修（lane-fmt）、1337@c7ad5922b5、1283@dcbe331c54、1341、1347 单元2、850、1269（grad_vmap_f 修）等。

## 2026-12-31T18:43+08:00 批十就绪：revert 598f985d2f（改信息后）+ 1343/1340 1452be738c
- revert 枝 `lane/C-1216-1348-revert-1279` 尖 `598f985d2f`（基 6cf46accc6，`git revert -m 1 65818f32aa`，4 文件 +156/−415）；读数 run `20261231_183548_48756_43km` 排队。提交信息里的探针句已转 seat-1 本地重写（未推，可改写；无 trace）。
- 1343/1340：`lane/C-1216-1340-resource-writes` 尖 `1452be738c`（单笔含 1343+1340，基 6cf46accc6）；批十=这两枝，seat-1 编；若 revert 后 1339①②/1344 依赖编不过报缺的 name。
- 批十一（seat-2）备：1216@3ec33a437b、1284@9d8d5ffb5a、1337@c7ad5922b5、1283@dcbe331c54、1341、1347 单元2、1339 四修、850、1269（grad_vmap_f 修）。

## 2026-12-31T18:47+08:00 批十用 1343/1340 新尖 d52ddad3ac（1452be738c 作废）
- seat-2 预检：revert-1279 `598f985d2f` merge-tree rc=0（树 b80ccf8bf987）、traces 1/0；1343+1340 枝尖 18:42 重写为 **`d52ddad3ac`**（基 6cf46accc6，单笔，9 files +147/−43，比 1452be738c 多改 draft.h/draft.cpp），merge-tree rc=0（树 3cf55735620e）、traces 1/0。**批十用 d52ddad3ac**，已告 seat-1/2；1452be738c 作废。

## 2026-12-31T18:48+08:00 批十一候选 +1283（dcbe331c54 新底绿）
- 1283@`dcbe331c54`（基 1fe9；树净）：onnx_loop_collect 10/10、onnx slow 7/7、-Changed 2970/1370/3/1597 NEW 0、AST 2/2、guards 0、doc-links/traces 齐；已转 seat-2 入批十一候选。

## 2026-12-31T18:46+08:00 revert-1279 枝 amend 为 c299b885dd；批十读数在跑
- seat-1 把探针提交信息 amend 掉：revert 枝新尖 **`c299b885dd`**（基 6cf46a，diff 不变 4 文件 +156/−415，trace 1 笔 0 trace，树净）；正文“整笔撤 65818；等回归修好五笔一并重放”。
- 1343+1340 `d52ddad3ac` 复核：单笔基 6cf46a、9 文件 +147/−43（draft.h 7、draft.cpp 10、draft_inline.cpp 10、builder_resources.cpp 81、两新例+计划+AST+docs）、fn-values-r2 树净、merge-tree vs 6cf46a rc=0 树 3cf55735620e。
- revert 四计划读数：build 完、tests 在跑（autodiff_library_reverse 前几条 PASS）；出来即编批十（c299b885dd + d52ddad3ac）。1283 交回（dcbe331c54 新底绿）归批十一。

## 2026-12-31T18:47+08:00 revert-1279 四计划读数达标 → 批十起编
- run `20261231_183548_48756_43km`（release，树 1fe9+revert；build 137 s、test 52 s）：**BUILD_EXIT=0**（1339①②/1344 无缺名）；**[SUMMARY] total 190 / pass 188 / fail 2**，两红=**`autodiff.two_loops.{nvm,fvm}`**（427 旧红）；**B16 16 条全 PASS**（grad_of_grad_quartic、tuple_closure_pair_same_signature×4、lifted_member_call 6 含 hessian、refuses_nested_grad×4，四后端）；checks：ast-hashes 0、doc-links 0、gate-static 0；process-traces report-only 红（1083 条既有树文本/0 commit message，历史既有，不决断）；provenance tip 91d58ffe16（amend 前同树）。
- 条件满足 → seat-1 **即起批十**：`c299b885dd`（revert 1279，最前）+ `d52ddad3ac`（1343+1340）。等落点与读数。

## 2026-12-31T18:52+08:00 批十在编；1284 #1/2 入批十一候选
- 批十（revert c299b885dd + 1343/1340 d52ddad3ac）18:50 起 build 中（seat 6cf46a 干净）。
- 1284 #1/2 `9d8d5ffb5a`（基 e119a，2 笔）：-Changed 1300/1231/17/52/4，NEW=12 全为 1279/1348 底红；点名集 896/824/20/52/4；原例 fs_copies_order 仍红（第三形状待裁，卡开）；入批十一候选。

## 2026-12-31T18:53+08:00 批十落 01e557730c（revert 1279 + 1343/1340）；1343/1340 关
- integration 尖 **`01e557730c`**（merge parents `16bcb36721` + `d52ddad3ac`；16bcb36721=merge revert 枝 c299b885dd）；c299b885dd/d52ddad3ac/16bcb36721 均在链上；编译批过、已推。
- 关 C-1216-1343（defects：inline spliceChainAnchor 链位接 ctrlExit，两例四后端 8/8；未动 setBodyResult/DCE/overwriting）与 C-1216-1340（language：资源读写两处 + 两最小用例；未改 overwriting 声明）——均以 01e557730c。
- 批十清账：A16=1343×4+two_ref×4 清（1342/1344 批九已清）；B16=1279 五笔随 revert 撤（1348 归 1279 车道修，修好五笔重放+修复）；grad_vmap_f 1269 枝自身修；429 待 grad_vmap_f 清。
- 另：DM 推了 fsh-dev（856d7560325..c9d92d312cb，含 6.6 资源子句句与参照），按快车道由合并位落，未动代码；批十一备 1337/1283/1216/1284/1339 四修/850/1269/1341/1347 单元2/1280/1291 等。

## 2026-12-31T18:59+08:00 批十后：docs 推 e9cd3c7c23a；fsh-dev 进（b4050dfc12）；429 起
- 18:57 docs 批推 **`e9cd3c7c23a`**（=01e557730c + 批十落点/关 1343、1340/线 next 与 18:40–18:57 记录；internal 84538 行/294 文件；traces 0）。推前钩子按“ruling 是 trace”拒过一次（提交信息），已改信息重发、未绕钩子。
- fsh-dev 快车道已落 `b4050dfc12`（c9d92d312c，DM 补的 6.6 句）。
- 429：seat-1 按默认起（钉 e9cd3c7c23a，promote 自己比读数）。
- 批十一（seat-2）等 1283/1337/1216/1284 换底重读（01e557730c 代码底）；1280 换底 -Changed 中；1341 待；1269 修待。

## 2026-12-31T19:06+08:00 批十一候选 +1347 单元2（2885fbb1e6，待补 -Changed）
- 1347 单元2 `2885fbb1e6`（基 1fe9，25 文件 +296/−219，build-only 绿，merge-tree vs 01e557730c rc=0）；-Changed 由车道在 01e557730c/e9cd 补跑后转 seat-2。净行 +78 未抵平（留 ④/A）。

## 2026-12-31T19:22+08:00 429 在跑（钉 e9cd）；基回归 1356 会致其被拒；1356 单枝批/批十一第一笔 → 430
- merge-seat-1 盯 429（job 20261231-110111-e9cd3c7c，19:03 起）。已知 e9cd 上 1356（1340 余留）使 stdlib 51 模块 collect-out 失败 → verdict 预计被拒、新红属 1356 族；不重跑不手推。430 等 1356 落（单枝批或批十一第一笔）后起。批十一队列：1356 → 1283/1337/1216/1284 重读 → 1280/1341/1347 单元2/1352 笔一/1339四修/850/1269/1291。

## 2026-12-31T19:28+08:00 429 收场：new red（210 新红/0 新崩溃），未发布；1356 为根 → 单枝批 → 430
- 晋级 429（job 20261231-110111-e9cd3c7c，钉 e9cd3c7c23ab，elapsed 16m12s）：compile exit 0（445 s）；11094 例 / 10744 pass / 238 red / 60 skip / 52 known；对 427 表：**new red 210、new crash 0**、重跑超时 0/0 绿；**verdict=new red，未 publish**；槽位复位；develop 仍 15579c037b（落后 122 笔）。records 已写：reports\2026-12-31-promotion-429-{reds,durations}.tsv、-429.record.json；新红全名 D:\Temp\merge-seat-1\promotion-429-newreds.txt（210 条 + gpu 94）。
- 新红按计划：modules.tiles 69、gpu.block_residency 22、opt.camel_optimize 19、compile.generic_function_values 13、modules.json_value 12、opt.analysis 10、compile.tags 8、opt.camel_passes 6、modules.pass_params_defaults 4、compile.effects_syntax 4、compile.pass_call 4、compile.integer_widths 4、gpu.tiles 3、modules.tiles_shapes 3、opt.loop_collect_copy 2、modules.optim 2、modules.graph_outline 2、modules.graph_function 2、modules.graph_edits 2、compile.var_param_function 2、transforms 2、modules.graph 2，余 1 条各一。日志：`[collect-out] … 51 module(s) did not compile`；`[LIBRARY] analysis … rounds_by breaks its edge invariants (2)`（sync edge 41->48/44->48 second predecessor）；`hot`/`opt`：`opt::fold_sequence_reader breaks its edge invariants (1)`（sync chain forks at node 5 kind 10：statements 6、8 follow it）；全文 118 行。与 1356 族一致。
- `compile.effects_syntax callback.write_through_parameter_opt.{nvm,fvm,jit,prl}` 4 条新红（"output contains internal error"；1269@e119 读数无）：先并 1356 族，lane-graph-fuse 验证里带；修后仍红且不属 1340 record()/readsWaitOnWrite → 另开卡。
- gpu stage 单独：212 例 / 106 pass / 94 fail（全 new；427/428 表 0 条 gpu 行）/ 12 skip；host 提示 load 46.95/32；工具原话 gpu-plans "NOT RECORDED, so this layer is red here"，host 因红可记 internal/tools/gpu-plans.exceptions.txt。已问决策者（gpu 壳/例外表，元层）；默认不混 1356 账、不卡 1356 批。
- 排法：1356 单枝批先合（唯一一笔）→ 430 钉含 1356 新尖（默认不等批十二）→ 批十二：1337/1283/1216/1284/1280/1339四修/850/1269/1341/1347/1348/1291 + 1352 笔一；各枝旧底 -Changed 作废、落点后重读。lane-fmt 换底目标定为 1356 落点新尖；1348 已问 lane-kernel-tidy 状态；1355 探针已催。

## 2026-12-31T19:41+08:00 429 拒绝账更正：304 新红（210 主层 + 94 gpu）全由 1340 一处伤，1356 修版覆盖
- merge-seat-1 逐条读 429 日志（不重跑）：**GPU 94/94 = `TagArgumentNotConstant`**（`The argument 'tiles::gpu(0)' of the tag 'on' is not a compile-time value`；140 处 Tag 诊断，12 份另有 CallingIncompleteFunction `<null>` 同根）；stdlib-not-compiled 0、OOM 0、超时 0；按计划 gpu.tiles 49、gpu.block_residency 22、gpu.range_metadata 7、gpu.transformer 7、gpu.tiles_shapes 3、gpu.tiles_transfer 2、gpu.c2 1、gpu.tiles_gelu 1、gpu.tiles_layer_norm 1、gpu.tiles_softmax 1。427/428 gpu 层 worker.log 均 `check=gpu-plans total=212 pass=200 fail=0 skip=12`、`[gpu] 0 red`。
- 主层 210 分两族、仍全 1340：**tag 族 106**（modules.tiles 69、gpu.block_residency 22、compile.tags 8、modules.tiles_shapes 3、gpu.tiles 3、modules.placement_fact 1）+ **edge 族 104**（101 edge invariant + 3 compile.module_cache_* readback：48/51 checks 3 skipped、224 checks 7 failed、22 checks 2 failed，均少/挂 analysis·hot·opt）；callback.write_through_parameter_opt×4 属 edge 族。
- 归因实验（retained 安装直接跑 camel，不构建）：`test/cases/compile/tags/placement.cml`：`5d783a1861`(批九/1340 前) exit 0、`91d58ffe16`(仅 revert-1279) exit 0、`01e557730c`(e9cd) exit 1 Tag、**`44e1543834`(03c81+1356 修) exit 0**；`adam_tree.cml`/`take_wait_only.cml` e9cd exit 1 Tag → 修版 exit 0（adam_tree 输出 8135 行、take_wait_only 打印 after take）。
- 结论：429 拒掉的 304 新红全由 1340 一处伤引起、1356 修复已覆盖；**不另开卡、不写 gpu 例外表、不重跑**。430 起前加 3 秒 tag 冒烟（placement.cml exit 0，用该次构建的 install）+ 构建日志标准库编不过=0；通过即起 430。已告决策者（并更正 19:28 的“210 基本属 edge 族”与 D-160② 预设）。

## 2026-12-31T20:38+08:00 430 晋级 no new red（20:29:39）：develop ff 到 T=9da9f85ca2；批十二起（4+条）
- 430：job `20261231-120634-9da9f85c`，20:06:34 起，钉 T=`9da9f85ca2`，`--publish`；pre430 两道闸在 T 构建产物上过（placement.cml exit 0；optimize.cml `std::nvm` exit 0 `std::op/mul_l`）。**verdict = `no new red`（20:29:39）**；phase=publish（20:29:46 record committed `8f00735037fc` on `record/promotion-430-9da9f85ca2b2` = `6e3761c915`，push `9da9f85ca2:develop`）。核 `git ls-remote origin develop` = `9da9f85ca2b29f9ba415d678c9b23daedbf73a1c`（原 `15579c037b`，落后 155→0；integration 现 55c2d6bf4c = T + 一笔纯文档，不补跑）。429 的 304 新红全由 1356 修版覆盖，430 无新红。
- **批十二起（seat-2）**：先收 1280 @d57b619f8f、1347 单元2 @c9bdee1bf0、1352 笔一 @d2bcdab604、1192 @c72b0820a2；1337/1283/1216@6a08a5d6/1284#1@613b16fa/1269@98db452d/1339@0de88c21 回执一到并入同批，凑 6–8 条开编（不空等超 10 分钟）。已告知 seat-2 起。

## 2026-12-31T20:42+08:00 430 三数回 DM；今日全慢层已自动起（钉 9da9f85ca2）；P170 实已落，1360 关
- **430 三数（D-174 索）**：**总例数 11098 / pass 10957 / 红 28（fail=red 28）/ skip 60 / known 52**；对 427 表 **new_reds 0、new_crashes 0**（转绿 2、unread 4 承自基线，表 28 行 + 4 carried = 32 行全在 427 表内）；gpu stage 212 例 0 红（429 的 94 条全清）；重跑超时 0/0；构建 48.6s，`Pre-generated 51 standard-library cache file(s)`、无 collect-out 不编译行、无 `[LIBRARY] does not compile`；moved-entries 9273→9273（0/0/0）。记录落 integration `9a31304a877f`（= T + 记录 + 期间 docs/记录批；T 祖先 rc=0）；tag `promotion/430`；develop `15579c037b`→`9da9f85ca2`。seat-1 回执同。
- **今日全慢层**：430 发布后 promote 已**自动起** `daily-all`（20:32:25，钉 9da9f85ca2；log `D:\Temp\camel-gate-state\promotion\20261231-120634-9da9f85c\daily-all.log`，首行 `due: newest record … 21.4 h ago (>= 20 h)`）；只记录不挡；pass 1 慢层至多 30 分钟、可能点名 pass 2、11 条 profile 跟后；跑完写表与 record 并落 integration，与 12-30 的 58 红比。已令 seat-1 看住（不重启/不重跑）并报落表。
- **P170 实已落**：随 1338 在批八 `3c73a23188`（“Merge the condition outcome and oracle answer enums into one each”；WhenOutcome 唯一声明移进 `src/compile/include/camel/compile/gct/typed_tree.h`、`ConditionProblem::Kind`/`ConditionAnswer` 删、`builder_call.cpp` 翻译 switch 删、21 处改 `OracleAnswer`）。**D-169 的 C-1216-1360 是同一件事**：已按落点 close（commit 3c73a23188），不派车道；已告 lane-fmt 与 DM（D-174 回执）。architecture 线 P170 无需再接。

## 2026-12-31T20:55+08:00 文档快车道落 e821beaceab（9a31304a87 + internal/work 14 文件 79/10）；1361/1362/1363 卡上尖
- `docspush-6` = origin/integration `9a31304a87` + merge docsmerge（`--no-ff`“Land the work records and the card openings after the promotion”）；`origin/integration..docspush-6` 只 internal/work 14 文件 +79/−10（无 internal/ 之外）；push 过钩子（moved-entries 0/0/0、9273 同前），integration 现 **`e821beaceab`**；docsmerge ff 到 e821beaceab、docspush-6 删。含：1360 关；1361/1362/1363 开卡；1269/1216/1291/1347A/1339 读数；各线 next 修正（去 481/482 旧字）。lane-fmt/lane-exec-unify 重绑 1362/1361，nvm-residual 交 1351 后绑 1363。
- 批十二（seat-2，20:41 起，基 9a31304a87）在编；daily-all 在跑（钉 T）。

## 2026-12-31T20:58+08:00 批十二第一趟 20:41 被 guard 拒（1352 笔一 check-edge-kind-layer 0→2）；20:50 重起 6 条
- 第一趟（20:41，seat-2，基 9a31304a87，5 条=1347u2/1269/1339/1352p1/1192）：**被 guard 闸拒**，exit 2、pushed=False、builds=0（未编译、2.9 分钟止）；`check-edge-kind-layer` 合并树 `0214b88afc` 上 0→2：`src/stdlib/graph/read.cpp:2153 syncInputsOf`、`:2154 orderInputsOf` “read outside the semantic layer”；基 9a31304a87 为 0 → **1352 笔一引入**（lane 交回“pre-existing 2 above baseline”是误读）；账记 1352 笔一。
- **20:50 重起批十二**（基 `e821beaceab`，6 条）：1347 单元2 `c9bdee1bf0`、1269 `98db452d88`、1339 四修 `0de88c21f9`、1192 `c72b0820a2`、1216 `6a08a5d67a`、1291 `76165dd724`；**1352 笔一剔除待修**；1347 单元3 A（`5d693e7712`）与单元2 在 `graph_encode.cpp`/`program.h`/`draft_session.cpp` 真冲突（同卡两单元）→ 批十三；1280×1269（split_internal.h）→ 批十三。批十三候选：1280、1283、1337、1284#1、1347A、1348（+1355）、1351、850、1341、1352 笔一修后。

## 2026-12-31T21:02+08:00 主检出 ff 到 develop；常驻线归位（1348→frontend-dedup、lane-fmt→1235/S5、1362→tools-cleanup）；文档快车道 c0871dba7ed；daily-all 发现 T 运行期缓存重写挂 tag
- 主检出 `D:\Projects\Camel`（纯净在 develop、原 `15579c037b`）`--ff-only` 到 **`9da9f85ca2`**（落后 129 笔）。
- **常驻线 frontend-dedup 停着 0/2（已 2 小时 9 分；停着会让别线派工被拒）已解**：**1348 改归 frontend-dedup**（1279 是去重线的卡、1348 是其回归修）；**lane-fmt 改绑 1235**（先做前置 one-builder S5；**1363 撤、S5 并入 1235 同枝**；原定 nvm-residual，因去重线停着拒别线派工且 lane-fmt 正空出）；**1362 留 defects 移交 lane-tools-cleanup**（规则 31 常驻线不接缺陷）；1361 在 lane-exec-unify；kernel-tidy 留 1348（+1355 修）。
- 文档快车道落 **`c0871dba7ed`**（`e821beaceab` + internal/work 14 文件 +38/−16；moved 0；钩子过）：1348 移线、1363 撤、1361/1362/1351/1291/1283/1216 记录与三线 next。
- **daily-all 发现**：T 构建在慢层重出 `TagArgumentNotConstant`（gpu.tiles nofallback ×12）＝ T 的 stdlib 运行期缓存重写后 tag const-eval 失效（1340 余留；D-159/1354 第一步修）；详见 defects；431 归因不开卡；1354 第一步在催。pass 1 到 30 分钟上限→pass 2 + 11 profile→落表。
- 1283 `75c230f1df`、1216 `6a08a5d67a`、1291 `76165dd724`、1347A `5d693e7712` → 批十三；批十二（20:50 重起 6 条）在编。

## 2026-12-31T21:15+08:00 批十二落 T12=ee1ceb1f9e（6 条、5 卡关）；批十三预检：1283 净、1280/1347A/1352 需换底解撞；daily-all pass1 30 分钟截断（10 项未跑）→pass 2
- **批十二落 T12=`ee1ceb1f9e`**（21:08:44 已推；重起那趟 exit 0）：6 条=1347u2 `082d00f25a`、1269 `fbf04ca59a`、1339 `bbc400eeec`、1192 `ece238600b`、1216 `443a5f526a`、1291 `05c68f6708`；落点父 `c0871dba7e`（docs：work records + lane rebalancing 5 笔）+ `05c68f67086e`（build merge commit，6 条）；记录基 `e821beac`；编中整合前进→re-merge 不重编；merged 6/skipped 0、builds 1（732.3 s，781.8 s）、total 1285.4 s；70 文件 +3987/−1739、树 `109a4b316ef4`；collect-out `Pre-generated 51 …`（无 did-not-compile；`rulesets.probe_batch` 已知探针）；guards 全 0（internal-files 294/300、internal-lines 84811/85000、layer-includes 26/26、operator-uri 143/143、ruleset-module-surface 1/1）；traces 20 commits/13 read/7 merges not read/0 with；moved 9273→**9274**（+1 `modules.rules/rules.when_commute`、1 `draft_effects_refused→draft_four_facts`）；pushed yes。**1269/1339/1216/1291/1192 五卡按落点关**。原 20:41 趟（1352 被 guard 拦）未推未编、不计批。**integration=T12**；develop 仍 `9da9f85ca2`（430）。
- **批十三预检（seat-2，对 T12 merge-tree）**：1283 `75c230f1df` rc=0；**1280 `d57b619f8f` rc=1**（撞 `src/stdlib/transforms/split_internal.h`，1269 已落→换底 T12 解重叠）；**1347A `5d693e7712` rc=1**（撞 `graph_encode.cpp`/`program.h`/`draft_session.cpp`/`program.cpp`/`shared_table.cpp`，u2 已落→换底解重叠）；**1352 修 `244a7938a3` rc=1 仅 `test/plans/feat/parse/golden/ast_hashes.txt`**（T12 上重录 AST 行；guards 已 0）；1337 还未换底（已催）；**1284#1 暂缓**（换底后 7 NEW，待收窄，见 defects）。已分别通知 lane-grad-slow / lane-stream-s3-fuse / lane-fact-query 换底重交。
- daily-all（钉 T=9da9f85ca2）：pass 1 到 30 分钟上限被截断（未跑 10 项）；随后点名 pass 2 已起（插件“已开始”提醒）；seat-1 看住，落表报我。

## 2026-12-31T21:14+08:00 文档快车道落 bf0e608330a（T12 + 记录/关 5 卡；仅 internal/work 18 文件）；批十三预检续
- `docspush-8` = `ee1ceb1f9e` + merge docsmerge（“Record the batch landing, the closed cards and the next batch checks”）；只 internal/work 18 文件 +61/−31；moved 9274 0/0/0；钩子过；**integration 现 `bf0e608330a`**（代码同 T12）；docsmerge ff、docspush-8 删。含：批十二落点、5 卡关（1269/1339/1216/1291/1192）、1284#1 7 NEW 裁、1352 笔一修 `244a7938a3`、1353 第一笔、批十三预检。
- 批十三候选（seat-2 预检 vs T12）：1280 `baa00ae092` 换底 rc=0（等读数）；1337 `3257066682` 换底 rc=0（等重读）；1348 `c44c57273f` 换底 2 笔 rc=0（等交回，含 1355 修）；1353 `99a4fd78d0`（c0871 基 3 笔）rc=0；1351 `6430d7c33e`（T 基 2 笔）rc=0；1283 `75c230f1df` rc=0（换底中、1358 debug 读数在跑）；**1352 仍 rc=1（只撞 ast_hashes.txt，待 T12 重录）**；**1354 枝 `lane/C-1216-1354-chain-place` @T 无提交**（lane-graph-fuse 第一步在工作树未提交、读数在补）；1341 在办；850 卡点续；1284#1 暂缓。批十三基用届时尖（现 bf0e608330a）。

## 2026-12-31T21:22+08:00 批十三排法定：1354 第一步读数一到由 seat-2 起单枝批（431 等它），随后 seat-1 起批十三；1352 修 a5f17ebd87 已重录 AST rc=0；1280 换底 baa00ae092
- seat-2 预检续：**1354 枝 `lane/C-1216-1354-chain-place` @ `2adf9a3b6d`**（21:13；基 `bf0e608330`；“Keep a class-any access in its declared mode”；35 文件 +696/−286，含新例 `analysis_handle_any.plan.toml` + kernel resources/type/text）merge-tree 对现尖 rc=0；**1352 修 `a5f17ebd87`**（已换底现尖、`ast_hashes.txt` 重录）rc=0；1280 `baa00ae092`（lane-grad-slow 解 `split_internal.h`：留 1269 `linearAnswerTypeOf` + 1280 三声明，7 文件旧/新 diff 逐行同）。
- **排法**：lane-graph-fuse 交回读数 → seat-2 起**单枝批 1354（只编译）**（431 等它；照 1356 单枝批先例）；落点后 seat-1 起**批十三**（6–8 条：1280、1337、1348、1353、1351、1283、1352、1341 中带齐读数者；1284#1、850 除外）。若 21:20 时批十三已凑齐而 1354 未交回 → 先批十三、1354 单枝随后；两批都应在 22:30 前落。1352 归 lane-fact-query、1353 归 lane-pack-params、1354 归 lane-graph-fuse（已答 seat-1）。
- 1353 第一笔 `99a4fd78d0`（c0871 基 3 笔）rc=0；1351 `6430d7c33e` rc=0；1283 `75c230f1df` rc=0（换底中）。

## 2026-12-31T21:19+08:00 1353 第一笔需换底 T12 + AST 重录 + -Changed（1337 回执后 30–45 分钟）；批十三不等 1353；1347A -Changed 在跑
- lane-pack-params：1353 第一笔 99a4fd78d0（基 c0871dba7e，3 笔）代码全落（G15/G6/G5/G8 + 测试 10 文件 +445/−3）；AST 在 c087 底 6 stale（2 mismatch graph.cml/rewrite.cml、4 missing 新用例）→ 换底 T12 重录提交；graph_edits 15/15 与 -Changed 对 430 表未跑。它先交 **1337**（A 已绿 187/169/0/18、checks 4/4、AST 6772/0 stale；B 组在跑），1337 回执后 30–45 分钟出 1353 四样。**批十三不等 1353（候选 7 条：1280/1337/1348/1351/1352/1283/1347A）**，1353 排下一批。
- **1337**：换底 T12 读数在跑（A 已绿，B 组在跑，-Changed+规则集 ms 随后）。
- **1347A**：d8f7f9ed01 换底 T12 已解 5 文件冲突（u2 ProgramGraphHold 布局为底 + A 的 env-tables 语义/hunk、program.h 两 friend 与两 companion include 并存、holdClosureOf 内 ProgramEnvTables(*program_).setEnvTables），-Changed 对 430 表在跑；C 随后换底 T12（预览 	est/rule_two_programs.cpp 一处冲突）重读再交。
- 规则 29/30（1353 G5）：RuntimeGraphDraftSession::runCommit 一处把本提交状态设为 GraphState::Tabled（任一 draft carriesSeveralWritings() 时），复用发布方 GraphState::Tabled/checkWritings，依据 writings.cn.md §8/§11；交回单列。

## 2026-12-31T21:28+08:00 批十三=6 条（1348 退出）；1352 笔一交回；1354 缓存命中路径问题浮出
- **批十三名单（seat-1，21:26）**：1348 因 1355 未治愈退出（kernel-tidy：1355 根因＝1279 记进单元容器后热读回丢元素型——cold/--no-cache 过、同 cache-dir 热读即红；ETA 22:15 第一版修复、22:30 整枝四样、22:44 报归属）；1353 不等（下一批）。**批十三 = 1280 aa00ae092、1337 3257066682、1351 d7ab81e0e3、1352 8f1ecd42f6、1283（换底 T12 后）、1347A d8f7f9ed01**；seat-1 到齐 6 条或 21:40 按到件即起。1354 单枝仍先（seat-2）。
- **1352 笔一交回（lane-fact-query，21:23）**：尖 8f1ecd42f6、底 T12、一提交 9 文件 +768/−1、树净；对 T12/9ecc merge-tree rc=0；-Changed -Backends all run 20261231_211654_49168_d8f2：2654/2635 pass/14 fail/5 skip/4 skipped by build，[NEW] 0 against promotion 430（14 旧红逐名）；点名 graph_describe 12/12 四后端（run 20261231_212332_9744_k0dg）；AST 6769 行 0 stale/PASS；guards 0；traces 0；规则 29 只改 AST 记录；规则 30 describe 一次原生遍历、边种类走既有 graph.view().predecessors。笔二（141 块等）等 1366 后接。
- **D-1231-184 一 1269 三例 known_fail 读数**已交 seat-2 用 T12 安装先跑（431 前必须有结论）；**D-1231-184 二 1216 余留（卡 1366）** 交 fact-query，431 前落（若 ~21:55 前交出，seat-1 插单枝批或在批十三里一并落）。
- **1354 第一步缓存读数反转（lane-graph-fuse，21:28）**：预生成 	iles.cmc 因 record 依赖路径是 build slot ≠ 安装路径，**被 cache 拒而源码重编**（所以显绿）；同一安装运行期写 __cmc__ 出的 	iles.cmc 路径匹配、**命中即红**（TagArgumentNotConstant tiles::gpu(0)）。F（21:05，删 callTakesHandleByType+step1 anyOf）同：原样预生成 46 份缓存时 supported exit 0，清空后 placement 运行期写缓存再 supported exit 1 同错；只删 	iles.cmc 第一次绿并写、第二次红；只删 prelude 或 types 都绿；两份 	iles.cmc 只差 types.cml 依赖绝对路径、body hash 相同 ⇒ **step1 尚未修好缓存命中路径**；20:14 F 绿不能算修好（已让 seat-1 查有无「运行期写 __cmc__ 后二次 supported」记录）。lane-graph-fuse 在本提交内补；若 22:00 前补不动须报根因+范围。**这影响 431 的 gpu.tiles ×12 归属**（原写 1340 余留/1354 第一步修）——等 graph-fuse 结论再定。
- 正式 Release 构建（lane-graph-fuse，921 目标，21:17 起）~21:35 出安装与计划读数；-Changed 等缓存结论后再发。

## 2026-12-31T21:38+08:00 1366 枝已开（1216 余留+1369 并入）；1341⑤ 可单独交；daily-all pass2 截断
- **1366 枝**：lane-fact-query 已开 lane/C-1216-1366-unknown-effect（1216 余留：ffect_walk_detail.h of() 空图/解析不到按未知、draft.cpp calleeGraphOf 两路、新例），并把 C-1216-1369（nested.plan.toml 三例 known_fail 理由改对，DM 184 一结论）作第二笔同枝；目标 ~21:55 前交四样、431 前落；seat-1 到件插单枝批或并入未起的批十三。
- **1341（lane-p6-audit，21:27）**：⑤ 已完成在树（float+f32 族 vmap.cml 四条 rule+用例/plan/golden，fvm 单测 12 值全对；四后端读数随最终跑）；② LOOP 直接提升设计已定、改动在落，还需 1–1.5h 才能编译调试绿；1313 不等 1341。已答：⑤ 若四样齐可先单独交回（枝尖只含 ⑤ 提交，② 未完成改动别混进提交），落点排下一批；② 换底新枝续或超预算如实交回（不留半坏的②）。
- **批十三**（seat-1 21:31）：1280 ✓、1352 笔一 ✓ 已齐；等 1337（重读）、1351（ETA ~21:50）、1283（换底+重读）、1347A（-Changed 在跑）；21:40 按到件起；1354 单枝先（等 seat-2 落点）。
- **daily-all（D-1216-30）**：pass 1 30 分钟截断 10 项；pass 2（run 20261231_210920_20468_rqap）也 30 分钟截断 10 项未跑（21:30 读）。已要 seat-1 出两趟合并数/红表对 12-30（58 红）/记录落点，431 记录要写。
- **1313**：不等 1341（已知）。

## 2026-12-31T21:40+08:00 daily-all 更正（pass2 未截断、两趟合并 1911/111）；1354 单枝：等读数再推；批十三起编
- **daily-all 更正（seat-1 21:40）**：pass 2 **没有再截断**。`daily-all.log`：`pass 1 run 20261231_203237_32368_72en: 2042 case(s) in 2202 s`；`pass 2 run 20261231_210920_20468_rqap: 12 named case(s) in 1015 s`；pass 2 `summary.json` `capped=False, capped_unrun=0`，12 timings = **3 pass / 9 fail**（pass：`grad_expand.untagged_graph_runs_without_the_pass`、`grad_expand.untagged_graph_keeps_the_runtime_operator`、`gc_pacing.churn_prl`；fail：`grad_expand.runtime_operator_values`、`grad_expand.expanded_values_are_identical`、`shape_index/sqrt`、`shape_index_out_of_range`、`reshape_shape_metadata`、`shape_metadata_list`、`shape_metadata_list_division_by_zero`、`nested_closure_placement`、`registry.docs_complete`）。**「10 项未跑」是 pass 1 的 `capped_unrun=10`**，pass 2 就是补跑这 10 个 entry（12 个 test）。两趟合并 **pass 1911 / fail 111 / skip 22 / xfail 7 / unrun 0**（102+9；重名由 slow-reds 去重）。正在 profile build（21:28 起，slot 3，~10 分钟）→ 11 条 profile 点名 case → `slow-reds` 写表+记录 → records-only 落地；落表/落点即报（红表名、红数 vs 12-30 的 58、新红/转绿/按族、run、落点 sha、log 尾）。
- **1354 单枝（seat-2 问，我裁）**：**② 等读数、先把编备好**——按 `2adf9a3b6d` 起单枝批的编（槽到就编），**推 integration 之前 5 plan + `-Changed` 必须到**（带读数的枝才合）；编推能分开就编完停住等读数；**读数 22:10 还没到先报我**，再按 ① 只编译落并写明读数落点后补。缓存命中读数**不算** 1354 的绿（185 归 1370，已裁 A）。1354 枝：`2adf9a3b6d` clean、对现尖 `9ecc42a36c` merge-tree rc=0、Release 构建 exit 0（852.8s，install `/home/zjwei/retained/fn-values-r2-3186336508/latest`），5 plan（opt.analysis/edit_ref_write/opt.analysis_handle_any/read_dependency/effects_syntax）在 host test slot 排队。
- **批十三（seat-1 21:40–21:41）**：到件 1280 `baa00ae092`、1352 `8f1ecd42f6`、1347A `d8f7f9ed01`；1337 `3257066682` 四样+A/B 绿只差 ms+gate-static；1351 `d7ab81e0e3` ETA ~21:50；1283 `f656a1fa3c` 换底后在读数。**裁：默认按 ②**——21:43 起批十三，落点后 seat-2 起 1354 单枝，431 随后；两格不同时编。**1366 枝**（fact-query，含 1369）431 前要落：到件与 1354 合成小批（两条不同区）或谁到谁先。**1347C** 换底 T12（仅 `test/rule_two_programs.cpp` 冲突）；**184 三(b)** 四函数挪小头按「C 后新单元、独自一枝」。
- 850：裁 a) 再给一轮到 ~22:10；1341⑤ 四样齐可先单独交回，② 续。

## 2026-12-31T21:48+08:00 批十三 21:46 起编（4 条、基 a43859674f）；integration 移到 a43859674f；1362 根因实证
- **integration** = `a43859674f`（Merge fsh-dev into integration；只 `cache.cn.md`/`modules.cn.md` 2 文件 +3/−1）。`docspush-10` 已落（`b416e5c1e6`，13 文件 +107/−4，moved 9274 0/0/0）。
- **批十三（seat-1 21:46）**：基 `a43859674f`；4 条：1280 `baa00ae092`、1337 `3257066682`、1347A `d8f7f9ed01`、1352 `8f1ecd42f6`（都四样齐、merge-tree rc=0）；1351（~21:50）/1283（~21:53）未赶到，留批；ETA ~22:02。1354 新尖单枝 + 1366（ETA ~22:15–22:20）之后，431 在两者落点后起。
- **1362（lane-tools-cleanup）根因实证**：prl 两调度线程同时为同一规则在两个程序里初次要实例，`instanceAt` 无锁，两边各自 miss 实例表、实例化规则边，模板记忆返回同一份共享编译边图，两边各自 `publish` 并发编码同一批草稿→互相读到写了一半的编号；修法=`rule_templates.cpp` 每上下文 `recursive_mutex` 序列化 `instanceAt` 整 ask（嵌套重入；等待 `mm::BlockingWaitScope`），实例存储 vector→deque 使指针跨 push 稳定，`genericRuleInstanceAt`/`genericRuleCompiledState`/`materializeDeferredRuleInstances` 同锁；`docs/internals/transforms-tiles.cn.md` 补一句。已 rebase `a43859674f`，修 commit `079493b39b`；修前=父提交 12 次、修后 16 次+四后端+点名+`-Changed`+checks。
- 1337 交回（`3257066682`，33 文件 +1047/−221；`-Changed` 58 计划 total 10428/10351/23 fail 全 430 红表/NEW 0；AST 6772/0 stale；guards 0；A 187/169/0/18+21 点名；B 222/222；`std::opt` 新底 pass 502.1/gct[opt] 306.7/gct[rules] 56.6 ms；gate-static doc-snippets 底红 115>114）→ 下一步 1353 换底 T12→AST 重录（6 stale）→graph_edits 15/15→`-Changed`→四样。
- **D-186（tools 磁盘）**：构建机空闲 30 分钟少 ~16 GB（21:00 94→21:30 79）；seat-1 只读统计（只报总量三项：车道树与构建目录合计、ccache、其余「别人」总数；不写账号/路径/命令；不删）在跑，结果随其回报附。

## 2026-12-31T22:42+08:00 批十三落 T13（7c3b5de1cb）；留存清理落 5da1f9edd5；189/190/191 开卡
- 批十三 21:57 落 T13=`7c3b5de1cb09a941be12c94ac9408416d5cf0a40`（基 a43859674f；1280/1337/1347A/1352 四条；p1 cb8db0a6d9、p2 275c0263bb；builds 1/192.0 s、total 603.9 s；moved 9274→9283）。随即 DM 合 fsh-dev → `38402470b1`（docs/design/modules/cache.cn.md、docs/reference/graph.cn.md、scripts/check-doc-snippets.mjs 3 文件 +5/−5）。
- **internal 行帽**：尖 84989/85000 只余 11 行，daily-all 12-31 记录+红表 1432 行与 431 记录落不下；协调者裁并自己做（docs 单写者、internal-only 快车道）：九条线（defects/release/red-tests/refcount-default/frontend-dedup/tools/module-cache/language/architecture）history 里 12-30 前条目正文全文复制到 `D:\Projects\Camel-Archive\internal\work\lines\<线>\history.md`（sha256 在各自指针行），树里留指针 + 归档部分各 `关卡`/`不做` 标题行（`lines` 靠它们认已关的卡）+ 12-30 起条目；`lines.mjs report` 前后逐行相同、`lines check` exit 0（12 线 66 open 723 closed）；`internal/README.md` 记一节。**internal 85007→77208**（含本批缓存/批记录 +18 与三张新卡），落 `5da1f9edd5`（docspush-11，只 internal/ 12 文件）。daily-all 记录仍进树（`known-reds`/`daily-all` 读 integration 上最新记录判 20 小时起跑）；seat-1 落 record 时同批删 12-30 旧对（363 行，先抄 Camel-Archive）→ 净 +1069 → 78277，431 记录净≈0 兜得住。
- **D-1231-189/190/191** 开卡：1371（体形参 body/where + 1337 余下 + 191①，lane-pack-params）、1372（`same` 改规范内容比 + 四个改名，并 1352 笔二，lane-kernel-tidy）、1373（1280 后续：split_loop_cut 看本处不看 lineage + split.cpp 两处合一，与 1368 同批，lane-grad-slow）；**1374/1375** 跟 431 前补卡（慢层新红 modules.onnx `export_gated_gru_step`/`ort_gated_gru_step`；trans.source_spelling `std::cml linear`）。
- 1366 新例：D-184 二 未给现成最小重现；fact-query 三条草稿路（outline 同笔/提交后/jvp `run(f)` 再 `edit`）`callee(call)` 均非空，到不了 `calleeGraphOf` null → 退路 = fact 层 owner「callee 回调为空」的 effectsKind 四类未知读数（非源级草稿），已问 DM 要 1216 原例；1216 点名/rules/graph_facts 四后端、nested 三例、AST、-Changed 照跑。
## 2026-12-31T22:33+08:00 daily-all 12-31 记录落 585846158b（cap 解）；新慢红 59 条按家族开卡
- daily-all（钉 T `9da9f85ca2`，20:32:37 起，runs 203237/210920；slow 2051 case、**111 红**（12-30 为 58）：**新 59 / 转绿 6**，unrun 空；新 59 按族：gpu 54（tiles 32、range_metadata 7、transformer 6、tiles_shapes 3、tiles_transfer 2、tiles_gelu 1、tiles_layer_norm 1、tiles_softmax 1、c2 1）、modules.autodiff 2、modules.onnx 2、trans.source_spelling 1；profile 11 名 10 过 1 红 rodinia）。seat-1 落 `585846158b`（records-only merge；reds 202+record 1230 行），internal 85007→78640。
- **新慢红全部有卡**：gpu 九族 1376–1384（先核是否 GPU 观测行/例外表口径，规则 11 晋级跳过；真回归再修）、modules.onnx 1374（export_gated_gru_step / ort_gated_gru_step）、trans.source_spelling 1375（every_generator_writes_source_the_parser_reads）、modules.autodiff 1361（grad_effects_kept.macro.simplify）+ 1385（benchmark_gradients_vs_torch，旧卡未在表）。12-30 旧对（363 行）暂留，下次 daily-all 落时替掉。转绿 6 条不动。
## 2026-12-31T22:50+08:00 D-1231-192：54 条 gpu 新慢红疑全挂 1370；gpu 卡先挂 hold；431 带 --no-cache
- D-1231-192：59 新慢红里 54 条 gpu.*，同尖 430 的 GPU 层 212 例零红 → 疑慢层跑时安装旁缓存 __cmc__ 命中 → tiles::gpu(0) 求不出 = 1370 第二笔。seat-1 用同一安装验（各计划取一条，先 --no-cache 再正常连跑两次；数 54 份日志首行 TagArgumentNotConstant 份数）：对上 = 全挂 1370、不另开卡、1370 落地后点名复跑；对不上按首行报错分组一卡。1370 修好前 GPU 与慢层带 --no-cache 跑（431 同），修好后去掉并留冷热各一次那几例。已开 gpu 九族卡 1376–1384 挂 hold。
- 其余 5 条：export_gated_gru_step / ort_gated_gru_step（1374，grad-slow）看是否 1283 要修的；grad_effects_kept 1361（exec-unify）；benchmark_gradients_vs_torch 1385、every_generator_writes_source_the_parser_reads 1375 按首行报错归因。
- 1354 新尖 `993c4b3044`（在 2adf9a3b6d 上两处修：builder 恢复 WriteAccess.sync/unpinnedUnnamed 区分 + 记 star/classAnyUnknown；runtime readsWaitOnWrite handle 写读按 builder 交出的 handle 值认证、不要求声明名同）；诊断 effects_syntax 148/148，净树正跑 -Changed/四后端/AST/merge-tree 对 `640e82bcf2`。
- 850：根抓到修了（slot_exec installOperator Move 行 releaseSlot→takeSlot）；p15 count 四后端零漏、三自有例 12/12 leak=0、mark-sweep 线性（p10 n=2000 1.27s→0.087s）、两例 rc=0、plan_refs 扫描 174/10184/refused 54/timeouts 2/failures 0；残余 p6/p7/p10 count leak=1（base 2）→ 新卡 1386；余 -Changed/AST/blocks 收尾后交回。
- 1361：exec-unify 根=1154 批把 print 等待挪到链位、inline 丢（keepThroughValue 加 places，+55/−16）；四后端 15 行 PASS；交回后顺序 1361→1365→1368(+1373)。1351 nvm-residual 22:28 重跑 12 计划、22:50 或 22:35 交回。1374/1385 → lane-grad-slow（1197 已交回）；1353 换底中；1371→lane-pack-params；1372→lane-kernel-tidy（1355 22:44 报）。
## 2027-01-01T16:55+08:00 复工（D-0101-1）；已合待关三卡收口（1280/1337/1352）；1351 读数、1362/1354/1366 进度
- 12-31 22:22 起会话全断；01-01 16:30 复工。现尖仍 `d09e73cf57`（22:26 docspush-14），develop 仍 `9da9f85ca2`（430），431 未起。快车道守望重起；两合并位+14 车道按 D-0101-1 次序唤醒。
- 五棵带未提交改动的树：`call-record`（1348 上 1355(a) WIP 17 项）、`fmt`（1235 WIP 4 项）、`header-stage3`（1341 WIP 9 项，已由车道提交 `212ec055f3`+tmp plan 未提交）、`prl-each`（1284 B WIP 1 项）、`tools-buildcheck`（18 项=昨夜 T12 基线测量 checkout 残留，车道已还原，非改动）。
- **已合待关三卡收口**：1280（`baa00ae092` 随 T13，跟进项 1373）、1337（`3257066682` 随 T13，余三条承接 1371）、1352（`8f1ecd42f6` 笔一随 T13；笔二首笔 1372、笔二余 1387、笔三 1388）。
- 1351：`53951b6511`；T12 基线三计划四后端只红 `autodiff.two_loops.nvm/fvm`（T12 自带），尖上多 `graph_compare.readback`、`all_stdlib.rows` 两红（1351 引起，NEW 56 已修 54 余 2）；按“归属＝要它的单位”回改后重跑，ETA 60–75 分钟。1362 修后 12/16 全绿，续跑 r13–16 + 四样。1354 `993c4b3044`、1366 `9d42d7277f` 待查宿主昨夜 run 或重跑，四样齐即单枝批（seat-1），然后 431（GPU/慢层 `--no-cache`，D-192）。
## 2027-01-01T17:45+08:00 1366 落 T15 `d8b95a32e3`；6 计划小读数 0 红 → 431 起；1347C 重读见 T13 新红（卡 1389）；1354 归类；10/8 划给校园以太网
- **1366 单枝批落**：16:44 `d8b95a32e3`（p1 `01166f4beb` p2 `9d42d7277f`，1 条 5 文件 +53/−16；builds 1/74.8s）。T15 = `d8b95a32e3`。
- **6 计划小读数**（T15，run `20270101_164530_14760_9e03`）：468 条，reds 0，exit 0 → 1354 那 14 红不在 T15；按 D-0101-6 默认 **431 起**（钉 T15、base 430 表、`--publish`、GPU/慢层 `--no-cache`）。
- **1347C T13 重读**（`deed80209d`，run `20270101_163658_25460_67s4`）：10511=10427/23/41，NEW 1 = `modules.autodiff_library_forward :: autodiff.fold_with_a_function_parameter_is_refused_not_zeroed.nvm`（T12→T13 新出；判 T13 底非 C；T13 并 3257066682/baa00ae092）→ 开卡 **1389**（defects，认领给 lane-pack-params，与 1371 同区）；C 已换底 T15 `b1ed1e0510` 重取。
- **1354 归类**（graph-fuse，报 D-0101-6）：14=1354 两笔引入；13 条 = 11 条一处（`builder_resources.cpp :: orderEffectsOnOneResourceIn` classWrites 补 `.sync = !unpinnedUnnamed`，已改一行、5 plans 绿）+ 2 条未归清（std::macro：两个 sync 前驱落同一 Call，Oper 写 ambient console + Gate；候 `builder_call.cpp:4880-4883 chainStatement/linkSyncStatement` 或 macro `applyMacroRewrite`/`bridgeMacroRewriteControl` + `takeStatementPlace`）；node_kinds 金样差解释为 class-any 改 Handle 类后跨类 order 边消失 tie-break 换位（输出不变），待边证后按规则 29 更新。
- **10/8 划给校园以太网**（D-0101-5，负责人同意）：加永久路由 `10.0.0.0/8` 经校园以太网网关 metric 5（不绑 if 号）；核对 Find-NetRoute 全部 10 段走以太网、默认出口未变、ssh ×3 通；撤座1 临时 /24 后 ssh ×3 仍通。网关地址不入记录。
- 批十四：候选在 T15 重读（1353 `c8ab02b69d`、1284#1 `b9f79e5895`、1358 `5a1ec4d12d`、1362 `5d8aa88f81`、1347C `b1ed1e0510`、1283、1197、1341、1235、850、1351），6–8 条齐即起编，不等 431 落点。
## 2027-01-01T17:50+08:00 更正（D-0101-7）：1389 不登记为 431 已知红；归 1280，转 lane-exec-unify 与 1373 同处
- **1389 是相对 430 新出的红**（按名拒绝退成内部错误），按 D-140 **不写进 431 的卡表**：已撤 `internal/reports/2027-01-01-promotion-reds-cards.tsv`（尖 `9fdb43df51`）。431 照起照读；读完若只差它，等修复或撤掉引入它的那一笔（1280 `baa00ae092`）再发，不靠登记过关。卡 1374–1385 属慢层，不受影响。
- **归因先查 1280（`baa00ae092`）**：拼出的图名带 `split_of_jvp`、函数值当实参，正是 1280 的“调用的线性半放进切口”路把应落到 `split has no rule` 的情形放过去；先对 1280 与 1337 两笔各自单独回退各验一次。改法按 D-1231-191 第二项（看被调者是不是本图的函数形参、有没有线性半，没有就按名拒绝），**与 1373 同一处，交 lane-exec-unify 同枝做**，不给 lane-pack-params。
- 6 计划小读数复核：468 行 reds 0；14 名里 11 个在读数中 pass，2 个（`autodiff.grad_after_inline.nvm/.jit`）因默认后端未展开未选上（红在 std::opt 阶段、后端无关，`.fvm` 绿已覆盖），seat-1 用 `-Backends all` 补跑凑齐。
- 卡表尖 `3d2b01a62e` 作废；431 钉 `9fdb43df51`。
## 2027-01-01T17:25+08:00 1358 T15 重读遇 T15 Debug 基座断言（卡 1390）；1358 按 T15 Release 读数 + 旧底 Debug 计数收；850 挂点归因 850 引入（限时查修）
- **T15 Debug 基座回归（卡 1390）**：c1b 在 T15 Debug 上跑 `explain_target.cml explain_pass::two_rules std::nvm --gc kind=count --gc-check counts` → RUN_RC=134，断言 `tree.h(66) node->parent_ == nullptr`（`AbstractTreeNode<shared_ptr<parse::ast::Load>>::operator<<` ← `Builder::visitRuleDecl` ← `visitDecl` ← `visitProgram`），在解析 rule 声明时就撞、尚未进 rewrite；`quant_int8.cml std::nvm` 同栈；不含 rule 的 `explain_target.cml std::nvm` RC=0、leak=0。a438(T12) Debug counts 曾 leak=0 → T13/T15 才出现，疑 1337 规则包参数/1347A；先单退归因。开卡 1390（defects，归 lane-pack-params，先于 1371）。
- **1358 入批十四**：接受 T15 Release 四样 + a438 旧底 Debug 计数 leak=0（交回写明 T15 Debug 被基座断言挡住、待 1390 修后补）；merge-tree 对 T15 rc=0。
- **850**：`stream.fault_collect_counts.cml` T15 基础 `plan_refs` rc=0 / fvm rc=0，枝尖 `57f33b1320` fvm 240s 超时、plan_refs 45s 未完 → 850 引入；限时 30 分钟查修，不够则开残卡、850 按残项只减不增收口。
## 2027-01-01T17:35+08:00 D-0101-9：1390 根因已明（builder_rule.cpp packExpandedOwnParams，1337），不单退
- **根因（决策者读到的）**：`builder_rule.cpp` 的 `packExpandedOwnParams`（1337 引入）：pair 还挂在 `written` 上就 `*list << pair`（约 891 行），包那支又 `*expanded << pair->at(0)`（约 899 行），同一节点两个父亲。`tree.h` 约定先 `takeAt` 再挂（同文件 637/753/798 行写法）。
- **改法**：循环改 `while (!written->empty())`，每次 `written->takeAt(0)`；包支用 `pair->takeAt(0)`（名字、记号范围先读再取）；顺手查本文件其余 `<< …->at(` 是否同写法。**Release 也悄悄改父指针，算 Release 缺陷**。
- **验收**：含规则模块在 Debug 下编过；加一条 Debug 计数例。卡 1390 已改短卡面。1390 仍归 lane-pack-params（1353 交回后先做，先于 1371）。
## 2027-01-01T17:45+08:00 1362 交回收下（进批十四）；D-0101-9 已转 pack-params；431 读过 plan、在 checks
- **1362**（lane-tools-cleanup）交回收下：尖 `5d8aa88f81`（T15），`-Changed` 6472=6457/3/12 NEW 0、hessian 4/4、compositions 38=26/0/12、AST/traces/guards 0、merge-tree rc=0；r19/r20 等 slot 后补。进批十四；车道转 1349（慢层红 triage：consistency.runner/runner.backend_matrix；再 1350、1310–1313、1287、1299）。
- **1390**：D-0101-9 已转 lane-pack-params（`packExpandedOwnParams` 先 takeAt 再挂、包支 takeAt(0)、查同文件 `<< …->at(`；Release 也算缺陷；验收含 rule 模块 Debug 编过 + 一条 Debug 计数例）。卡面 `aad49e0fe5`；history 记根因 `a90d553da7`。
- **431**（钉 `7f5aa30fef`）：fast 层读完（plan 完成、summary 已定）、进入 checks/gpu 观测；develop 仍 `9da9f85ca2`。
## 2027-01-01T17:55+08:00 1353 交回收下（进批十四）；431 进 gpu 观测阶段
- **1353**（lane-pack-params）收下：`558ccd71bf`（T15）；65/65 点名四后端、`-Changed` 23 plans/4877=4846/14/17（**NEW 1 = 1389 的 autodiff 例，T15 底红非本枝**）、guards/traces 0、merge-tree rc=0 → 进批十四。G7/G14 留项另开卡；车道转 **1390**（`packExpandedOwnParams` 双父修，枝起自现尖；完再 1371）。
- **431**（钉 `7f5aa30fef`）：fast 层读完、doc-links 0；gpu-plans 观测阶段（`test/plans/gpu --tier fast,slow --backends all`，jobs 8），已等 2 分钟、无新行；develop 仍 `9da9f85ca2`。
## 2027-01-01T18:05+08:00 G7/G14 留项开卡 1391/1392；1390 已起枝改好
- **1391（G7，language）**：edit 块 `d.exit`/`d.ports` 读写与块头 `=> T` 写进发布图（`declared_signature_*`、`edit_head_writes_the_committed_type` 类例过）。**1392（G14，language）**：Release 一例内联超声明访问，按 commit 拦/放行删开关或补检查并删开关。两卡都滞后于 1371。
- **1390**：lane-pack-params 已起 `lane/C-1216-1390-debug-rule-parse` 自 `9ca26cc7af`，`packExpandedOwnParams` 改完（`while(!written->empty())` + `written->takeAt(0)`、包支 `pair->takeAt(0)`；全文件 `<<…->at(` 仅此一处；其余 `takeAt` 同行写法 636/735/748/798 已核）；正查 Debug 计数经 camel-remote 取数并加例。
## 2027-01-01T18:15+08:00 1347C 交回收下（进批十四）；431 仍在 gpu 观测
- **1347C**（lane-stream-s3-fuse）收下：`b1ed1e0510`（T15）；503 plans/10511=10427/23/41；23 红=22 旧+1389 底红、NEW 0；AST/guards/traces/headers/doc-links 0；merge-tree rc=0；点名 PASS → 进批十四。车道转 1370（现尖起枝）。
- **431**（钉 `7f5aa30fef`）：gpu-plans 观测已等 5 分钟无新行（18m44s），未见层结果；develop `9da9f85ca2`；integration 尖 `8925f9249c`（docs only）。
## 2027-01-01T18:25+08:00 1284#1 交回收下（进批十四，批十四现 7 条）；850 到点未修好，沿窄路查到 18:45；431 仍卡 gpu 观测
- **1284#1**（lane-rule-engine-b）收下：`b9f79e5895`（T15）`-Changed` 1304/1283/1/20 NEW 0（唯一红在 430 表内，re-run 过）、点名唯一红 = 1389 底红、AST/guards/traces/doc-links 0、merge-tree rc=0；`fs_copies_order` 归 B 生产者。进批十四（1353/1362/1347C/1197/1284#1/1358/1283 = 7 条）。车道继续 B 后 1375。
- **850**：reds-448 18:15 到点无修法；根因收窄为循环体 fault 未进 `loopEnd` fault 检查（Q4 挂死、P1 吞 fault；`gotovm` 的 recordFrameFault/FENCE 未改；A 改 `loop_frame.h loopEnd` 后半/`exec_plan`/`slot_rows`/`fvm/compile`）；另见新红 `autodiff.loop_branch.fvm` SIGSEGV 139（T15 基础 rc=0）、`stream.inorder_array_leaf` rc=1（基础 rc=0）；`-Changed` 7670 pass/409 fail 在跑、NEW 段未出。给到 18:45 沿“对比 base 与枝尖 loopEnd 行结构”查；仍无则按摘 A 留 B/搁置裁。仍不入批。
- **431**（钉 `7f5aa30fef`）：gpu-plans 观测阶段已等 5+ 分钟（18m44s），未见层结果；develop 仍 `9da9f85ca2`；integration 尖 `e85065d8c6`（docs only）。
## 2027-01-01T19:25+08:00 431 读完：唯一新红 1389，0 新崩溃、gpu 观测 0 红 0 新 → 按 D-0101-7 未 publish；54 条 gpu 慢红 54/54 日志含 TagArgumentNotConstant
- **431**（job `20270101-085657-7f5aa30f`，钉 `7f5aa30fef`，22m35s，done 17:21）：11123 cases（fast 全树、backends all）；**23 red**（19 实际 fail + 4 unread 延续）、**1 new**、**0 new crash**、attributed 0、timeout re-run 0；新红唯一 = `modules.autodiff_library_forward :: autodiff.fold_with_a_function_parameter_is_refused_not_zeroed.nvm`（即 1389/T13 回归）；431 表 27 行 vs 430 表 32 行：表外仅 1389；430 表 6 条本次变绿（vanished 6）、4 unread 延续；renamed case 1（`modules.graph_facts/draft_effects_refused → draft_four_facts`）；compile Release exit 0 / 277 s。**未 publish → daily-all 未起、daily431 清空+只读未执行（安装未被动过）**；develop 仍 `9da9f85ca2`。
- **gpu 观测**（层内 `--tier fast,slow --backends all`）：read 212、reds 0、new 0、skipped 12——新装（`retained/tree-2724191469`）上 gpu 族全绿，TagArgumentNotConstant 族未在层内出现。
- **D-192 小跑**（seat-1）：用读数安装副本 `/home/zjwei/tmp/d192/latest`、9 个 gpu 计划 + `nofallback.supported_runs_on_device` 各 1 条：`--no-cache` 一次 → 不带连跑两次；待报。另据 430 daily-all 日志：**54/54 条 gpu 慢红含 `TagArgumentNotConstant`**（49 条首行含；5 条 python harness 首行是 Traceback、诊断在 AssertionError 文本）。
- **下一步（给决策者的默认）**：等 exec-unify 的 1389+1373 修 + 批十四落 integration → 以新尖起 432（431 读数作废不重发）；若修 ETA 超过 ~19:15 则先撤 1280 `baa00ae092`。
## 2027-01-01T19:35+08:00 1322 交回收下（进批十四/十五候选）；开 1393（plan-slots 全扫唯一 fail）
- **1322**（lane-fact-query）收下：尖 `15643d4dba`（底 `7f5aa30fef`，树净），两笔（新例 `state_tuple_branch.cml`+计划+AST；`slot_rows.cpp` 6+/3−：stateTuple 路径只在 `!isBranchValue(resultNode)` 时 Make，旧无条件 Make 删）；红灯 4/4 make-into-full-slot → 绿灯 4/4（四后端）；loops 计划 `-Tier all` 201/195/2/4（2 fail = 既有 onnx_exported 慢例）；`-Changed` 2358/2335/0/23 **NEW 0**；AST 0 stale；traces 0、doc-links 0；merge-tree 对 `b6c180fd5c` rc=0。规则 29 无旧期望改动（新例）；规则 30 旧路删。**进批十四（如 seat-2 未起可作第 8 条）否则批十五。**
- **1393（defects，开）**：named-only `plan-slots` 全扫（6107 cases / 370204 graphs）唯一 fail：`test/cases/modules/graph_facts/draft_four_facts.cml` subject: slot 1 still full at the graph's end；T15 既有、非 1322/1347C；交 lane-fact-query 查（例期望还是缺归还）。
## 2027-01-01T19:50+08:00 1358 交回收下（批十四满 6 条）；850 A 在 T15 上 `-Changed` 613 NEW（197 信号）——A 远未可合
- **1358**（lane-refcount-c1b）收下：`5a1ec4d12d`（T15）；`-Changed` 8258/4612/5/3641 **NEW 0**（5 红全 430 表）；AST/traces/guards 0；点名 PASS；Debug 计数被 1390 挡按裁①注明 → **进批十四**（现 6 条：1353/1362/1347C/1284#1/1322/1358；+ 1197 在途、1283 紧随）。车道转 1283 T15 重读。
- **850 A 的 `-Changed`（T15）**：total 10340、pass 9661、fail 635、**NEW 613**、17 超时、**197 killed by signal**；488 plans（47 改动文件几乎命中整个快层，不含 slow/gpu）；NEW 分组 modules 261、compile 120、consistency 68、linear 35、para 30、opt 25、trans 9、defun 8…；值路径直接错：`tree_paths.cml --coll validate=on std::fvm` 枝尖 `700 7200 700 5592…` vs base golden `700 994194 700 42531…`；`macro_constant_trees.cml` 315594 vs golden 305471。判：**A 当前远未可合，非一处小修**；B 按 D-0101-10 先单独切枝交回；A 留原车道继续（先辨：T12 底旧 A 是否曾过 `-Changed`、`range-diff` 看换底冲突解坏没解坏、最小值路径 `tree_paths`/`fill`/`Map->put` 定位同一因）；找到原因先报决策者再改。AST/blocks/174 对 A 暂不跑。
## 2027-01-01T19:00+08:00 1361 交回收下（批十四 7 条）；更正 431 gpu 观测口径；D-192 第一轮未复现 TagArgumentNotConstant
- **1361**（lane-exec-unify）收下：`56c2e02a98`（底 `68e6f8473f`，2 文件 +52/−15）；修 1154 批后 fold 链尾丢 print 的 keep 盲点（只认值来源、不算链上链位）；点名合并集 3130/3085/11，差恰本卡一例；与 1374 零重叠；规则 29 不适用 → 进批十四（现 7 条：1353/1362/1347C/1284#1/1322/1358/1361；+1197、1283 在途，上限 8）。
- **更正 431 gpu 观测口径**：daily431 只在 publish 后 daily-all 才调起，431 未 publish → **从未清空+只读**；`retained/tree-2724191469/latest` 的 `stdlib/__cmc__` 46 与 `stdlib/rulesets/__cmc__` 5 全为 16:58 构建时预生成、层跑完未增未改（依赖路径指 build slot，在安装路径被拒→源码重编）。故 0 红 0 新是“新装+预生成缓存被拒”下取得的，不是“清空+只读”。
- **D-192 第一轮（安装副本，9 条各 `--no-cache` 一次+连跑两次）**：4 条 camel 类（`array_computation_for_print_still_refused` 1/1/1、`nofallback.supported_runs_on_device` 0/0/0、`mapped_static_…` 0/0/0、`nested_closure_placement` 0/0/0）**未复现** `TagArgumentNotConstant`；副本上只有 `prelude.cmc` 被运行期重写，`tiles.cmc` 仍 16:58 预生成；第二轮按 430 daily-all 命令形态进行中。**1376–1384 先不按“缓存命中”关**。
- **850 A 的 `-Changed`（T15）**：10340/9661/635、**NEW 613**、17 超时、**197 信号**；488 plans（不含 slow/gpu）；值路径错（`tree_paths.cml` `700 7200 700 5592…` vs golden `700 994194 700 42531…`；`macro_constant_trees` 315594 vs 305471）。B 先切枝单独交；A 留原车道继续（先辨 T15 换底解坏 vs A 自身未完成），找到原因先报决策者再改，不按钟点停。
## 2027-01-01T19:10+08:00 1197 交回收下；批十四 8 条满员可起（1353/1362/1347C/1284#1/1322/1358/1361/1197）；1283→批十五
- **1197**（lane-grad-slow）收下：`afe36ce5e2`（底 T15，2 文件 +172，range-diff `=`，树净，merge-tree rc 0）；点名四后端 1/0；`-Changed` 15 pass/0 fail（7 readback + 8 parse.frontend）**NEW 0**；AST/doc-links/traces/guards 0。
- **批十四**：8 条确认（上列），seat-2 可起编（基 = 届时尖，码 T15；记录里注“T15 底红 1389 非各枝新红”）；**1283 到件进批十五**；1354（换底 `03d81d19a2` 重取中）不进本批。
- **1374**：1197 做完后 grad-slow 回 1374，在 `49e48a55f0` 的 read-wait 写入处修；1385 首红随后。
- **D-0101-11 三件已转**：① 850 A 新查法（先 `installOperator` Move 行 takeSlot→releaseSlot 试四样；再按“最后一次用”由槽位表定 take/borrow；A 每改一笔先跑 30 条值例）；② seat-1 从 12-31 两趟原始记录只读抽 54 条首行归类；③ 1389 单退 1280 结果到即报，绿且 19:30 前修不到→先撤 1280 起 432。
## 2027-01-01T17:50+08:00 批十四落 T14=`df929a4033cc`（8 条、`7c3f1921d9`+8 枝；builds 1/515.0 s）；关 1353/1362/1197/1322/1361；1358/1284/1347 留开
- **落点**：`origin/integration` = `df929a4033cc`（17:40:22，exit 0）；父 p1 `7c3f1921d9`（docs）、p2 `d49248b0e6`（8 枝链：1353 `558ccd71bf`→1362 `5d8aa88f81`→1347C `b1ed1e0510`→1284#1 `b9f79e5895`→1322 `15643d4dba`→1358 `5a1ec4d12d`→1361 `56c2e02a98`→1197 `afe36ce5e2`）；归属 8/8 对。builds 1/515.0 s；collect-out 51 预生成（`rulesets.probe_batch` 不可导入无容器）；guards 全 0、internal-lines 78841/85000；moved 9283→9288（+5）；traces 0；T15 底红 1389 非各枝新红（1353 的 NEW 1 即此例）。
- **关**（`lines.mjs close --commit df929a4033cc`）：1353、1362、1197、1322、1361。**留开**：1358（Release 已落，Debug 计数待 1390 后补读）、1284（B 未做）、1347（u2/C 等余段）。
- **1283**：现 T15 `-Changed` 在跑（尖 `e14356fc61`，ETA 18:05），T14 落 → 按“新底绿”通知 c1b 收完 T15 后 rebase T14 重取（ETA ~18:25–18:35），T15 读数只作参照；批十五底 = T14（+届时 1373）。
- **1373 撤 1280 枝**：exec-unify 起枝交回后按**单枝小批（基 T14）**合；**432 钉 T14+撤 1280 合并后的尖**（T14 单钉仍有 1389，不可发）；1351 前进 `31941542ef`、1354 返修 `a7a26a790d`、1283/1351/850 均未入批十四。
## 2027-01-01T18:15+08:00 1349 快车道落 `7a4f536ad8`；关 1349/1350；1394/1395 开卡已推
- **1349 落**：`origin/integration` = `7a4f536ad8`（merge `babb855a5f`，只 `test/plans/feat/consistency/runner.plan.toml` +21/−25，timeout 400000→900000；快车道 no compile，合并位 seat-1）。关 1349。
- **1350 关（转绿不修）**：现尖慢层点名重跑 `agree_with_fvm` 首跑 PASS 121.34 s、无 timeout/rerun；归因 `d0cecfcc81`（Bytes 独立表示、u8[] 打印分开；12-30 树后落）；12-30 是 exit 1（cpu 406 s、-Jobs 16、无 stderr）非 timeout、未复现。tools-cleanup 接 1395。
- **1394/1395**：见各线 18:05 开卡条；1394 交 lane-pack-params（1353 同车道）收完 1390 接，1395 交 lane-tools-cleanup 收完 1350 接。
- 待：exec-unify 撤 1280 枝（`a3a13b6322`）正式交回 → seat-2 单枝小批合 → 432 钉落点；1351 T14 重取中；1354 第 5 笔验证中；1283 T14 重取中；1370 笔一/笔二；1390 rebase T14；850 A 收成一处+B 切枝；1341、1235、1348、1374、1284B、1284 T14。
## 2027-01-01T18:05+08:00 撤 1280 落 `51240cb37a`（merge `a3a13b6322`，7 文件 +20/−274）；关 1389；432 钉此尖起
- **落点**：`origin/integration` = `51240cb37a`（p1 `53e546532b`、p2 `a3a13b6322`；builds 1/21.9 s、total 191.6 s、pushed；单枝小批 seat-2）。范围：`jvp.cpp`/`split.cpp`/`split_internal.h`/`split_loop_cut.cpp` + 3 计划（`transforms`/`autodiff_library_reverse`/`loop_gradient`，把 open_shape_loop_round_counts、two_loops 回 2 后端、struct_weight 回默认）。
- **读数（seat-2 核 + exec-unify run 173245）**：1389 绿（`split has no rule for this function`、rc=1）；430 表 7 条 S1 回红（`loop_gradient.struct_weight` nvm/fvm、`autodiff.two_loops` nvm/fvm、`open_shape_loop_round_counts` nvm/fvm、`transpose_loop_condition_reads_state`）——7 条均在 430 reds 表、不算 NEW；`with_grad_case_study` slow timeout ×2（不进快层）；`hessian` SIGABRT = 1362 既有 flake。merge-tree 对 `53e546532b` rc 0（树 `eb8f240afd`）。
- **关 1389**；**432 钉 `51240cb37a`**（seat-1，`--publish`、`--daily-all-command daily431.ps1`；清空+只读真执行）；真修+1373 另枝（`lane/C-1216-1373-lifted-lineage`，绑 1373）随后。批十五：1283、850 B、1354、1351、1235、1284B、1390、850 A、1370、1393、1374 等交回即合。
## 2027-01-01T18:25+08:00 状态：432 在 gpu 观测段；批十五候选统一换底 T14'（`51240cb37a`/现尖 `cc9579f149`）
- **432**（seat-1，钉 `46ada71aec`）：18:09 起；`RUN_EXIT=1`（快层计划段 774 s，底红照旧 7 条）、`TREE_STATE=clean after-plan`、`check-doc-links` exit 0；在 `gpu-plans` 段（`test/plans/gpu --jobs 8 --tier fast,slow --backends all`），读数待 seat-1 报；预期对 430 表 NEW 0/0 新崩溃/0 新缺名 → 发。
- **批十五候选换底**：seat-2 核 merge-tree 对现尖全 rc 0；**统一换到 T14'（`51240cb37a`/现尖 `cc9579f149`）重取**：1283（`62cdddb01db3`）、850 B（`d1fde6806f`）、1354（`8fdca754f5`）、1351（`c0a25469d6`）、1235（`2fc1a61e2e`+`1d046df6f1`）、1284B（`64e76f5120`）、1390（`31f03e5071`）、1393（res），1370（`e6d06213a6`+`ae0507d100`）、850 A（`b6bdd27b7f`+`0473fb16bb`）、1348（`4c4baff0c0`）已按此换底；`-Changed` 选择基 `51240cb37a`（选到 revert 的 7 条 S1 标 430 old-red；1389 已无）。**批十五 6–8 条、齐 6 起、先交先合、不等 432**。
- **在跑**（panel）：432（promote/checks/gpu）、1354（`-Changed` 600 s+）、1351（T14 重取后读）、1235、1390、1370、1374、1348、850、1341（起点全绿后最小修）、1393（checks）、1284B；`1351` 上一趟 T14 `-Changed` 已跑完在整理交回。
- **1341**（p6-audit）：根因=`VmapHost` 每图映射只按源节点/region 号键、跨图不失效（`prepareRepetitions` 只清 `sourceConstant_`）；最小修=`LiftedLoop/LiftedEach` 带 `source`（或映射按 `&walk.source()` 键入）并在 `liftNode/liftRegionPort/rowPlainCopy` 校验；**19:15 止损**。
- **850**：A 30 值例 10 绿/20 红（红与 A 在 T15 那趟同文）；已令先在干净底（`cc9579f149` 无 A）跑 20 条定性 + 归组查因（8 SIGABRT/2 rc139/6 值错/1 timeout/1 snapshot/2 `.opt`）、先 B 后 A `-Changed`。泄漏数待数值例全对。
- **1348**（kernel-tidy）：交回读数已收（`-Changed` fast 6471=6456/3/12 NEW 0；B16 230=218/0/12 XFAIL；nested slow 50/50；D-151① 1093=1059/2/32）；已令先 rebase 现尖重取（含 1362 修/1280 撤）→ 批十五/十六；1355(a) 等 1341 落。
## 2027-01-01T18:35+08:00 432 发布：develop=`46ada71aec`（T14'）；NEW 0 / 新崩溃 0；integration 尖 `c7c5bd83b1`（记录合并）
- **发布**：`pushed_as develop`、`pushed_develop_sha=46ada71aec`（before `9da9f85ca2`，189 笔）；job `20270101-100908-46ada71a`、钉 `46ada71aec`、`--publish`、daily-all 命令已挂；record `internal/reports/2027-01-01-promotion-432.record.json`（合并提交 `c7c5bd83b1`）。
- **读数**：`11167 = 11059 pass / 28 fail / 60 skip / 20 known`；`red_table_rows 28`（含 7 条 S1 回红）；comparison 对 430 表：**new_reds 0、new_crashes 0、unowned []、unattributed []、vanished 0、unread 4**（`runner.timeout_records_the_cpu_of_a_busy_case`、`loop_grad_zero_rounds`、`fig5_rejected_commit.mnist_anchor_unreachable`、`runtime.graph_draft_ledger.never_rises`，基线红本次未读）；gpu：`read true、212 total、skipped 12、reds []、new_reds []`；compile `Release exit 0 / 392 s`；timeouts_rerun 0；renamed 13 组。
- **判**：对 430 表 NEW 0、0 新崩溃、0 新缺名 → 发；431 未发被 432 取代（432 比 430 表）。
- **其后**：432 记录合并进 integration → 尖 `c7c5bd83b1`（代码树 `46ada71aec`）；**批十五基 = `c7c5bd83b1`（或届时最新尖）**；下一趟晋级（433）等批十五落点后起；432 的 daily-all（`daily431.ps1` 清空+只读）结果待 seat-1 补报。
## 2027-01-01T18:50+08:00 批十五候选交回：1283（T14' 重取绿）、850 B（NEW 0）；1348 换底出编译期 SIGABRT 暂不进批；1393→批十六
- **1283**（lane-refcount-c1b）交回：尖 `f25ea50b7e`（基 `c7c5bd83b1`，range-diff `=`，11 文件 +330/−50，树净）；ONNX7+loop_collect 10 点名 **17/17 PASS**（run `20270101_183136_20040_7we1`）；AST 6780/0 stale；guards 0；traces 0；doc-links 0；merge-tree 对 `c7c5bd83b1` rc 0（tree `148acc1c0c…`）；`-Changed` 按裁沿用 T14 run（2970/1370/3/1597 **NEW 0**；底差仅撤 1280 不在选择集）。**入批十五**。
- **850 B**（lane-reds-448）交回：`lane/C-1216-850-fault-boundary` 尖 `083db807d1`（基 `cc9579f149`，rebase 干净，4 文件 +145/−6：fault_isolation.cpp +100、`ref_try_boundary_box.cml` 新 21、`blocks.plan.toml` +29、`ast_hashes.txt` +1）；`-Changed -ChangedBase 51240cb37a -Backends all` 释放：7463=7424/17/22（skip 22、skip-by-build 19），**NEW 0**（17 全 430/底老红：transpose、open_shape nvm/fvm、graph_read_facts.pure_function_reads_graph、export_array_fold、export_each_if、ort_library_gradient、declaration_evaluator、loop_collect_for_scan_output(_shape)/while_scan_output/for_while_stops_early/forward_main.export、gpu_scope.placement_without_a_device、a_function_nodes_refusal_reads_the_clause、autodiff.two_loops nvm/fvm）；点名 `blocks.try_boundary_box.check/.count` × nvm/fvm/jit **6/6 PASS** + AST 2/2；guards 0/0/0；traces 1 commit 0 trace；doc-links 54 无断链；merge-tree 对 `cc9579f149` rc 0（tree `b68340be1a…`）。**入批十五**。
- **1348**（lane-kernel-tidy）换底：尖 `c33b3639c5`（基 `cc9579f149`，2 笔重放：`43cd8433fc`+`c33b3639c5`，4 文件 +447/−156，无冲突，树净）；`-Changed -Tier fast -Backends all -Jobs 8` run `20270101_182203_35012_2am3`：6470=6453/5/12，NEW 0（红：transpose、open_shape nvm/fvm、`camel_inline.fs_copies_order`、gpu_scope.placement_without_a_device）；**但 `camel_inline.fs_copies_order` 由语义红变成编译期 SIGABRT**（`builder_env.cpp(531)` `buildEnvTables`：`graph 'prelude::last_or<int>' (#975) in table '@stdlib#2/prelude.cml' reads '…instance'`；栈 `DefinitionStore::libraryFunction→SourceModuleFrontEnd::encodeProgram→buildEnvTables`）。432 红表（`46ada71aec`，码同 `cc9579f149`）该条 = **exit**（expected exit 0 got exit 1）、非 signal → 枝上崩即新崩溃，**不能带着交回**；已令先在 `cc9579f149` 仅基上单跑定归属（base 也 exit 1 → 两笔/与新底交互，修或 19:30 前交未完成；base 也 SIGABRT → 立刻报，432 漏读）。**1348 暂不进批十五**。
- **批十五目标 6 条**：1283、1235、850B、1284B、1390、1354（1354 整趟 19:00–19:10，若 19:05 未齐以点名 5 计划+merge-tree 交回入批、整趟随后补）。**1393 → 批十六**（等 `-Changed`，20–30 min）；1373（~19:10）、1370、850A、1348 → 批十六。
## 2027-01-01T18:55+08:00 1235 S5 交回收下（批十五确认 3 条：1283/850B/1235；在途 1284B/1390/1354）
- **1235**（lane-fmt）交回：`lane/C-1216-1235-one-builder-s5` 尖 `1d046df6f1`（底 `cc9579f149`，两笔 `2fc1a61e2e`+`1d046df6f1`，12 文件 +340/−106，树净，range-diff 两笔 `=`）；`-Changed -ChangedBase 51240cb37a -Backends all` 6733=6716/5/12，**NEW 0**（5 红全 430：transpose、open_shape nvm/fvm、fs_copies_order、gpu_scope.placement_without_a_device）；点名 302/302（inferred_resources 7/7 + effects 295/295）；AST 1/1、guards 0、traces 2 笔 0 trace、doc-links 0、merge-tree 对 `cc9579f149` rc 0（tree `c9e44c6180…`）；规则 29 无期望/说明改动；规则 30：SCC 后在 buildUnits 一处建/发布/结算/排序、unitFootprints 经 resourceOwner；**未做**：EffectAnalysis 挂 ProgramState、capture 不动点在 link（S5 剩余另交）。**入批十五**；卡 1235 仍开，1367 待 S5 收口后接。日志 `D:\Temp\c1235-changed4.log`、`c1235-named6.log`。
- **批十五**：正式确认 3 条（1283、850B、1235）；在途 1284B/1390/1354；齐 6 即起，基届时尖。1348/1393/1373/1370/850A → 批十六。
- **清理**：删已合进 develop 且不在工作树的本地枝 22 条（1280/1322/1347×3/1349/1350/1353/1358/1361/1362×2/1366/1373-revert 等），无失败；`docsmerge` 与工作树枝保留。
## 2027-01-01T19:00+08:00 批十五正式确认 4 条（1283/850B/1235/1393）；1393 赶在起批前补齐
- **1393** 交回补记：`78c09efcff`（基 `cc9579f149`，仅 `slot_rows.cpp` +69/−45）；`-Changed` 2213=2190/0/23 **NEW 0**；plan-slots 370160 通过 0 败；点名 `draft_four_facts` 1/1；四后端同输出；AST/guards/traces/doc-links 0；merge-tree 对 `ae880b60d8` rc 0 → **入批十五**。**批十五 4 条确认**（1283、850B、1235、1393）+ 在途 1284B/1390/1354；齐 6 起。
- 派工：lane-fact-query → **C-1216-1365**（defects，1374 后）；lane-fmt 1235 S5 剩余 → 1367。
## 2027-01-01T19:05+08:00 1284B 撞上潜伏新崩溃（prelude 内层实例不入表）；开 C-1216-1398 交 kernel-tidy；批十五=1283/850B/1235/1393/1390/1354
- **1284B**（lane-rule-engine-b）`-Changed -ChangedBase 51240cb37a`（run `20270101_181756_26572_62y0`）：9572=9504/22/26、known 20、killed by signal 1，**NEW 0**；B 的根因（派生型不带子句→commit check 拒）已修；但 `opt.camel_inline_order_edge/camel_inline.fs_copies_order` 从 432 的 exit-1 变成 **SIGABRT**：`builder_env.cpp(531)` `1 by-name reference(s) … graph 'prelude::last_or<int>' (#976) in table '@stdlib#2/prelude.cml' reads … instance`；栈 `OptimizeRewritePass::apply → simplifyGraph → applyRegisteredPass → bindFunctionValues → DefinitionStore::libraryFunction → encodeProgram → buildEnvTables`。探针：`opt::fuse` 只在有 stream construct 时跑（`generic.cpp:2585-2586`），按需编译 prelude 时流版 `last_or<int>` 按名读数组实例键，而内层实例（由 `instantiateGeneric` 的 `topLevelInstance = !checkOnly && atTopLevel()` 在实例体内建）不进 `genericInstances_` → 表无项。→ **潜伏缺陷**（1348 换底后也撞同一条）；不是 B 的根因未修，是 B 的修把 fs 推进到更深后撞上。
- **开 C-1216-1398（frontend-dedup）交 lane-kernel-tidy**：内层实例入表（或按需库编译表项补齐）；写 base 可复现的最小例；两枝（1348 与 1284B）的 `fs_copies_order` 回 exit-1/绿；`-Changed` 无新崩溃；规则 29/30。**1284B 暂不进批十五**（带新崩溃不能发；等 1398 修好后再交回/重取 fs）。
- **批十五 6 条目标**：1283、850B、1235、1393 已确认 + 1390、1354 在途 → 齐 6 即起；1284B/1348/1393? no——批十六：1284B（待 1398）、1348（未完成/待 1398）、1351（换底点名）、1373、1370、850A。
## 2027-01-01T19:15+08:00 1354、1332 交回收下 → 批十五 6 条齐（1283/850B/1235/1393/1354/1332）
- **1354**（lane-graph-fuse）交回：`lane/C-1216-1354-…` 尖 `d9bec737b6`（底 `cc9579f149`/码 `51240cb3`，6 笔全重放，树净）；`-Changed`（run `20270101_182836_36280_i8jq`）51 选中目标→468 计划/10131：**10078 pass / 24 fail / 29 skip / 25 skipped-by-build**，**NEW 0**（24 红全 430 已知；1389 消；T14' 多露 4 条 430 已知红：`open_shape_loop_round_counts.nvm/.fvm`、`autodiff.two_loops.nvm/.fvm`）；点名 5 计划 **217/217**（effects_syntax 148、opt.analysis 10、opt.analysis_handle_any 1 新增、edit_ref_write 18、read_dependency 40）；规则 29（非放宽）`test/plans/feat/modules/graph.plan.toml:node_kinds_match_the_graph` 金样 index 12 + desc 变更，依据 原则 3.3（`design-principles.cn.md:109`）、规范顺序（`:457`）、evaluation 6.9（`evaluation.cn.md:26-27`），5 边差（N47→N4A/N4B 等）已列；规则 30：`.sync` 两处消费（`builder_resources.cpp:737`/`:533`）、旧 `anyOf Unknown→anyResource=*` 退路已无（`:174-176`/`:199-200`）；AST/guards/traces/doc-links/merge-tree rc 0 vs `0fe62471a1`/`cc9579f149`；未 push/merge/amend；cache-hit（裁定 A）未修。
- **1332**（lane-refcount-c1b）交回：尖 `3e75a9072e`（基 `c7c5bd83b1`，旧 WIP `555ae0b03b` 上仅记录 rebase；range-diff `1:=1:`；**仅 `src/stdlib/std/exec/exec_plan.cpp` +55**，树净）；修=把 stream 拉取的 LOOP/EACH 元素端口（单流与 tuple 流、仅 counted 类型）登记进**现有** `ExecPlan::refFrameHeldSlots/Base`（base=1, kept=0），由既有 `settleReplacedCountedValue`/`releaseHeldCounts` 归还；`ownPulledStreamElement` 未动、无第二种所有权；四后端 counts `GC counts: premature=0 leak=0`、输出 `[([1], [2]), ([3], [4])]` RC=0（n7 四后端 0/0 `[[1],[2],[3]]`）；`-Changed`（base 51240cb37a，fast，8 jobs，run `20270101_183817_8020_4f9u`）2213=2190/0/23，**NEW 0**（对 432 表）；AST 6780/0、guards 0、traces 0、doc-links 0；merge-tree 对 `c7c5bd83b1` rc 0；规则 29 无改动、规则 30 同一张 frame-held 表。
- **批十五 6 条确认**：1283、850B、1235、1393、1354、1332；起批基届时尖（现 `a40360f1823`）；**1390 若起批前到就加第 7 条，否则批十六**；1284B（待 1398）、1348（未完成/待 1398）、1351（换底点名）、1373、1370、850A → 批十六。
- **1334/1335**：1334 不并枝（1332 落地/重读 n7 四后端后关）；1335 留后（850 落地后）；c1b 接着起 1396。
## 2027-01-01T19:20+08:00 1390 交回收下（NEW 0，批十六首条）；开 1399（Release 静默改父）；1398 交 kernel-tidy；派 1394
- **1390**（lane-pack-params）交回：`lane/C-1216-1390-debug-rule-parse` 尖 `5878242f19`（基 `51240cb37a`，1 笔，树净）；改 `src/parse/src/ast/builder_rule.cpp#visitRuleDecl`（`while(!written->empty())`+`takeAt(0)`，包支 `pair->takeAt(0)`；全文件 `<<…->at(` 已清）；新例 `rule_decl_debug_counts.cml` + `rules.plan.toml` 三条 Debug 例 + AST 行；Debug 三例 **3/3**；rules 四后端 161=158/0/3；**`-Changed -ChangedBase 51240cb37a -Backends all` 5881=5866/3/12 NEW 0**（3 红全 430 旧红：transpose、open_shape nvm/fvm）；`-Generate` 5 identical；AST/guards/traces/merge-tree rc 0（tree `74234e85cb9f`）；规则 29 无旧期望改动、规则 30 一处。**批次十六首条**；lane-pack-params 接 **1394**（D-0101-15 ①/②）。
- **开 C-1216-1399（defects）**：Release 下 `tree` 的 `operator<<` 对已有父亲的节点静默改父（Debug 才 ASSERT）→ 1337 起 Release 解析含 pack 的 rule 模块静默挪父无错；加 Release 侧 GUARD/按名拒，写例，不改 Debug 语义。
- **C-1216-1398**（frontend-dedup）已交 lane-kernel-tidy：内层实例入表；base 先红的最小复现；1348 与 1284B 两枝 `fs_copies_order` 回 exit-1/绿；`-Changed` 无新崩溃；规则 29/30。
- **批十六候选**：1390、1284B（待 1398）、1348（待 1398/未完成）、1351（换底点名）、1373（~19:10）、1370、850A、1396；1334 随 1332 落地后关。
## 2027-01-01T20:00+08:00 批十五落 d28685f7c4（6 条）；关 1283/1393/1332/1334/1365；1354 不关；1365 不占批
- **批十五落** `d28685f7c431f9c9be8906b84fa20fb8062105d0`（18:56:55，exit 0；p1=`ab15273118f`（构建期尖移动 12 笔非构建输入，push 被拒→自动重并入，re-merge 后只跑 check-doc-links）；p2=build `d0a18587eb12`；基 `a40360f182`；一父链 `a40360f182`→6002ee790c(1283)→a024089745(850B)→afd3d2f9db(1235)→f91047e063(1393)→882d814570(1354)→d0a18587eb(1332/build)→`d28685f7c4`）。归属 8 项全对（六枝尖+基均落点祖先）；builds 6 merged/0 skipped、1/501.1 s（exit 0）、total 801.0 s；collect-out 只 `rulesets.probe_batch` 不装容器；guards 全 0；moved 9288→9292（+4：`compile.inferred_resources/inference.mutual_import_effects`、`mm.blocks/blocks.try_boundary_box.check`、`mm.blocks/blocks.try_boundary_box.count`、`opt.analysis_handle_any/analysis.handle_any.no_read_waits`）；traces 19/12/7 merges/0 with traces。落点后现尖 `90329823b4`（docs）。
- **已关**：1283（`6002ee790c`）、1393（`f91047e063`）、1332（`d0a18587eb`）、1334（随 1332：n7 四后端 counts 0/0）、**1365**（不占批：`narrow_argmax` 已由 C-1216-1066/`ce5814caf5`（批 11）修绿；反例半边作废——现在 `func` 返回流可译出、`stream_value_translates` 靠它，与 1066/1082「流是值」设计相反；按名拒只覆盖文本/比较/格式；要恢复须另裁收窄 1082）。**1354 不关**（卡面 ② 链位未做，1354② 等 1400 落点后由 graph-fuse 做）；1235/850 不关。
- **1370 归属纠正**：仍归 lane-stream-s3-fuse（它在 `refcount-base` 迭代中：2/3 绿，只剩 `table.readback_invalidation`）；lane-nvm-residual 已停手、只做 1351 换底到 `90329823b4`。
- **graph-fuse**：task-26/30（1340/1343，已落批九/批十）标 completed；task-23（1156）解阻仍归它——**先做 1156**（`lane/C-1216-1156-exit-uses-all`，从 `90329823b4`），**1354② 等 1400 落点**；1354② 数据形状**选 A**（`GCNode` 4B reserved 存 32-bit chainPrev、默认「无」；进 nodeContentHash/规范形 `"chain"`/block_form hashNode）。
- **批十六候选**：1390（就绪）、1351（换底重取中）、1373（rebase 中）、1348（修中）、1284B（rebase 解 resource_types.h 冲突中；fs 待 1398）、1370（stream-s3-fuse）、850A、1396（c1b；Debug 待 1390）、1400（grad-slow）、1398（kernel-tidy）；目标 ~19:45–20:00。
## 2027-01-01T21:35+08:00 433 计划（D-0101-21/22）；1404/1405 20:15 截止与撤枝范围；graph-fuse 转 1347
- **433**：等批十七落点后起（不带着 1404/1405 未修的发）；**20:15 截止**——未交回的是哪张就撤哪张对应的那一笔（1404→撤 1283 exporter 部分 `f25ea50b7e`；1405→撤 1235 那笔 `1d046df6f1`+`2fc1a61e2e`）；写例证伪的条不修不撤只附读数。撤枝范围已核：1283 整笔/1235 两笔对当尖与"并了 1390+1373+1348"态 revert 均 CLEAN（seat-2 备着，未起枝）。**B16 不挡 433**（批十五不红；1348 与批十五交互，不进批）。批十六候选=1390/1373/1156/1351/1370/1235-2（齐 5 起）；批十七=1404/1405/1348（若救）等。
- **graph-fuse**：1156 交回（`935ff9152b`，37/37，+35/−0 只增测试+AST）→ 批十六候选；空档转 C-1216-1347（头文件牵连第二段 ①③④；② `graph.h` 等 850A；绑 dev/1347/`lane/C-1216-1347-header-stage-2`/`fn-values-r2`）；**1400 落点后停 1347 切 1354②**（A 形、D-0101-19 b 四条件、D-0101-18 规则）。
## 2027-01-01T21:55+08:00 批十六：1351 进、1235-2 因冲突回批十七
- **1351 × 1235-2 在 `src/compile/src/gir/program.cpp` 大块冲突**（1351 删 `rootTopNodes_` 重映射改 `ownerUnitOfGraph`；1235-2 把 `captureSites_`/`valueSites_` 改 `forEachGroupCaptures` 并移 `linkCaptureSites()`；~20KB，两种顺序均 CONFLICT）→ 裁 ①：**批十六取 1351**（`a196ff6cc3`，已齐 NEW 0），**1235-2 回批十七**（落点后 lane-fmt rebase 解 `program.cpp`，在新底重跑 B16 四计划+`-Changed`）；1405 也在批十七、同在 1235-2 之上。第 5 条取 1404（c1b ETA 20:00–20:05）/1370（NEW 4 在修）/1368（`-Changed` 在跑）/1400/1395/1394 先到齐者；齐 5 就起（起批基取届时尖）。
- 1351 交回读数：4 计划 163=161/2（two_loops 旧红）、bindings 4/4、AST 6785/0、guards 0、traces 5 笔 0、doc-links 54、`-Changed -ChangedBase 23f053bd1e` 10207=10164/16/27 NEW 0（16 红全 432 旧表）、merge-tree 对 `ed2d7204a3` rc 0。
- **1368**（exec-unify）：`lane/C-1216-1368-transforms-collapse`@`34f31ca66c`（底 `23f053bd1e`，+132/−233 净 −101）：`firstWithAsParamOperandOf`、`heldFunction`+`liftCreatedFunction`、`capturesMoveOf` 三处各收一处；12 计划 790=783/7 全基上旧红、nested 56=36/0/20；`-Changed` 在跑。
- **1404**（c1b）：三例先红齐、三修已写，正在 Release 构建+条（ETA 20:00–20:05）。**1405**（lane-fmt）：④⑤ 红读已取（`resource.prelude_print_order` 无 footprint；`resource.star_before_handle_write` 无 order 边；绿跑在跑），红枝 `lane/C-1216-1405-red`；尖 amend `819a4d0751`。
## 2027-01-01T21:50+08:00 daily-all 432 收尾（D-1216-30，seat-1）
- **记录**：`internal/reports/2027-01-01-daily-all-46ada71aec.record.json`（落 integration `bfe7289ce5dd`；record 枝 `record/daily-all-2027-01-01-46ada71aec9e-20270101_183443_26616_23ub`@`a019cfd52d`）。读数：pass1 `20270101_183443_26616_23ub` 2034 例 1993.5 s（1949 pass/56 fail/22 skip/18 capped）；pass2 `20270101_190759_16408_gsfh` 20 named 829.4 s（19/1/0）；合并 2051 例、unrun 0；wrapper 19:40:54 exit 0。**57 红、new 1 = `tools.debugger/debugger.http_gateway`（已开 C-1216-1407）、turned_green 55（54 条 gpu slow 全绿 + `modules.autodiff/grad_effects_kept.macro.simplify`）**；新 gpu 红首因 0；profile 11 named（10 pass/1 fail=`gpu.hotspot/rodinia_hotspot_recurrence`，430 profile 同旧 fail）。
- **缓存/清空实情**：prep 冻结两 `__cmc__`（18:35:21 `files=0、perm=dr-xr-xr-x`，slow pass1/pass2 在此窗口跑）；**profile follow-up（19:21:45–19:40）重装同一 retained 安装（`config=RelWithDebInfo`、builtAt 19:37:04）→ 重建可写 `__cmc__` 并写入 46+5 文件，profile 11 例是带缓存跑的**；restore 19:40:35 → 最终 `stdlib/__cmc__` 46 文件、`rulesets/__cmc__` 5 文件、`drwxrwxr-x`（"files=0"只对 slow 两趟成立）。→ 与 D-192 反证一致：清空/无缓存则 54 条 gpu 慢红全绿；命中缓存才红（1370 方向）。
- **433 待命**：seat-1 命令 `promote.mjs start --publish --tip <批十七落点> --daily-all-command '<relay>'`（relay `D:\Temp\merge-seat-1\daily431-relay.mjs` 已备；detached 起 node 再非 detached 起 ps1；若 433 前 promote 的 node 中转修复随 fsh-dev 落则按新命令；届时先说用哪种）。
## 2027-01-01T21:58+08:00 1368 交回；批十六起（5 条）；D-0101-25
- **1368 交回**（lane-exec-unify）：`lane/C-1216-1368-transforms-collapse`@`10b8365463`（底 `a301326552`，2 文件 `jvp.cpp` +114/−157、`split.cpp` +18/−76，净 −101；树净、未推）。`-Changed -ChangedBase a301326552`（run `20270101_194657_19532_8wb5`）**1300 = 1275 pass / 5 fail / 20 known，NEW 0**（5 红=旧 5：`loop_gradient.struct_weight.nvm/fvm`、`transpose_loop_condition_reads_state`、`open_shape_loop_round_counts.nvm/fvm`，与 1269 落点逐项同）；`nested.plan.toml` 四后端 56 = 36/0/20；12 计划 790 = 783/7（全基红）；R29 无期望变动；R30：`firstWithAsParamOperandOf` 替 4 处、`heldFunction`+`liftCreatedFunction` 替 8 处、`capturesMoveOf` 替两处判捕获，删 `liftedSignatureShapeOf`/exit 形状反推/`captures != 0` 猜测；merge-tree 对 `a301326552`=`6082963929d2…` rc 0（与 1373 无冲突）；guards 0、traces 1 笔 0、doc-links 421/0。**C-1216-1368 可 complete（落批后关）**；exec-unify 已接 1371。
- **批十六 5 条起**（seat-2，基 `a48000164e`）：1390 `5878242f19`、1373 `45583bf1e3`、1156 `935ff9152b`、1351 `a196ff6cc3`、1368 `10b8365463`。不进：1235-2（与 1351 冲突→批十七）、1405（修后重取/口径按 D-0101-25）、1348（停枝）、1404（ETA 20:05→批十七）、1398/1399/1400/1370/1394/1395/1401/1375/1376–1384。
- **D-0101-25**（taken）：① promote 慢层修已在 integration → 433 走 promote 自带路、弃 relay；seat-1 promote 更新到现尖。② 54 条 GPU 缓存归因坐实，1376–1384 并 1370 一起关；1370 落地后在命中安装上重过 9 条；1370 落地前 daily-all profile 段加 `--no-cache`。③ doc 例超一由决策者修、随 fsh-dev。④ 1405 口径：命中缓存无体的单元不进 groups、用记录小结定序、只对源码建体的连边结算；prelude 按"本次建了体的单元"进组。⑤ 1400 新例旧码也绿→不算回归例：再缩能红的，缩不出就撤、只留两慢例。
## 2027-01-01T22:05+08:00 批十六落（5 条，07542b5f9b）；批十七候选
- **批十六落 `07542b5f9b`**（20:00:46；5 条：1390/1373/1156/1351/1368；基 `a48000164e`，p1 `ead7db46fd`、p2 `85551514a77d`；build 102.1 s；moved +6；guards 全 0；traces 0）。首推因 docs 移动尖被拒，merge-batch 自动重并重落（只补 doc-links/字段检查）。
- **批十七候选**：1404（`04dc15a567`，已齐）、1394（`2e517d0705`，已齐）、1405+1235-2（lane-fmt：`-Changed` 6618=6601/5/12 NEW 0、AST 无红 @`da6b6f656d`；D-0101-26 冷/热例在做；落点后 rebase 解 `program.cpp` 冲突）、1396（c1b：Debug 三例在 `tmp/1396-on-1390` 跑，出数后 rebase 重取）、1401（fact-query：`-Changed`/换底重取）、1375（rule-engine-b：读数中）、1370、1399、850 A、1408、1371、1391；**1400 修 11 回归中（20:40–21:00）不进批十七**。齐 5 条即起（先到先排；批十六落点后、我 docs 推完再起）。**433** 等批十七落点（seat-1 promote 已更新到现尖、走自带慢层路；`--daily-all-command 'pwsh -NoProfile -File D:\Temp\merge-seat-1\daily431.ps1 …'`）。
## 2027-01-01T22:12+08:00 docs 推 91d142a5d8；批十七排队
- docs 批推 `91d142a5d8`（`07542b5f9b` 上记批十六落点/关卡/候选；只 internal/）。批十七候选：1404/1394 已齐；等 1405（lane-fmt，D-0101-26 例+1235-2 rebase）、1396（c1b，rebase 到 07542b5f9b 尖 `37f6092b76`，Debug 三例出数即交）、1401（等换底）、1399（等换底）、1375（读数中）、1370（修 1 NEW 后换底重取）、850 A（读数完交回）、1408、1371、1391；**1400 修 11 回归（20:40–21:00）**。齐 5 条即起，基 `91d142a5d8`。
## 2027-01-01T22:50+08:00 批十七：4 条定 + 等 1 条；850 A 不进批
- 定：1404 `04dc15a567`、1394 `2e517d0705`、1405 `6a978cdd05`（`-Changed` 跑中）、1395 `8dad25fa40`；只差 1 条（1396 `37f6092b76` / 1399 `8443d809bb` / 1401 / 1398 / 1370 `09879b9344` 中先齐者）。**850 A 不进**（296 NEW）；1400 收窄（D-0101-32）早交但仍在批十七之后；1408 WIP 不进。
- 1375 退批十八（与 1405 撞 `program.cpp#spliceUnitTopGraphs`；换底 `bc427fa7d3` 重取）；1418 派 lane-tools-cleanup；1419 排 1411 后；1420 排 433 后。
## 2027-01-01T22:58+08:00 D-0101-34：批十七不等齐 5 条，按 4 条起
- 决策者：批十七挡着 433，不用非等齐 5 条；1405 读数一到就起，有几条算几条，赶不上的进批十八。→ 批十七 = **1404 `04dc15a567` + 1394 `2e517d0705` + 1405 `6a978cdd05` + 1395 `8dad25fa40`**（4 条）；1399 若起批前交回算第 5 条、否则批十八；1396 退批十八（与 1395 撞 `src/stdlib/rewrite/module.cpp`：`WhenVM` 串行化 vs `HeldRule`/编译规则结构；尖 `37f6092b76` 留证，落点后换底重取 Debug+`-Changed`+AST）；1400/1408 不进。
- 433 等批十七落点；落点后先验归属（`merge-base --is-ancestor`、第二个父 == 枝尖）再推 docs 与起 433。
## 2027-01-01T23:20+08:00 批十七第一次被拒（守门棘轮，1405）；拿掉 1405 按 3 条重起
- seat-2 批十七 4 条（1404/1394/1405/1395）构建通过，但 `merge-batch` 守门棘轮：`check-child-process-imports` **0→1**，finding 唯一：`test/tools/module-cache-effect-order.test.mjs:14` 直接 `import { spawnSync } from 'node:child_process'`（应走 `scripts/lib/child-process.mjs` 的门）；归属车道 `lane/C-1216-1405`（`6a978cdd05`）。1404/1394/1395 各自 guards 0。nothing was pushed（合并树 `48822b1dfd` 未推、作废）。
- **裁**：批十七拿掉 1405，按 **1404 `04dc15a567` + 1394 `2e517d0705` + 1395 `8dad25fa40`** 重做重编；1405 由 lane-fmt 在 1405 枝另加一笔改走门、重跑该例+guards 0 后进**批十八**。
- 1370 `-Changed`（@`a247a38a91`，尖 `09879b9344`，`20270101_201308_38536_yxgt`）：total 7110=7079/5/26；4 熟红 + 1 NEW `compile.unit_graphs.shared_unit_programs.nvm`（与 1351 交叉：hit 分支 `buildTopLevelValues` 对纯事实命中单位的 GCT 节点 `at(0)` 越界；修中 ETA 21:05–15）；不进批十七。
- 1400（D-0101-32）：join 处改链头使 `{x=1} else null` 的 armChainHead 6→9、连带 armRoots/addTarget 出新红 → 把"顺到接位 GATE"收到 `pruneBranch` 入口（含 armTail 两支）一处；两条慢例+其余 19 项绿；交回写清依据。
## 2027-01-01T23:44+08:00 D-0101-36：433 钉点必须含 1405；批十八=1405 单条紧跟；1405 门修好
- **D-0101-36**（release）：433 的钉点**必须含 1405**（D-0101-21：缓存命中时泛型调用被当成无副作用，不能发到 develop；撤 1235 也要一次编译，不如等它，差一行 import）。做法：17b（3 条）在编 → 落三条；**1405 修好单独紧跟一批（批十八）**，落点后起 433；1405 只重跑该一例+guards、**不重跑 -Changed**；1399/1396/1370/1400 赶得上可搭车、不等。**1400**：只在 `pruneBranch` 入口改、join 不动——同意，按此交；join 那处由 1410 一并解决。1370 照排。
- **1405 修好**：`lane/C-1216-1405` 新尖 `a7517f96e9`（在 `6a978cdd05` 上另加一笔 `test(compile): start the effect-order helper through the child-process door`；`test/tools/module-cache-effect-order.test.mjs:14` 改 `import { spawnSync } from '../../scripts/lib/child-process.mjs'`，仅此一行）；`effect_order.cold_and_warm` PASS、`check-child-process-imports` 0、guards 0、traces 5、树 clean；按裁未重跑 -Changed。→ 批十八单条。
- 决策者 fsh-dev 并进 integration `b18c99de30`（纯文档：`docs: an edit opens the graph it changes, and a session has six actions`；editing.cn.md §3.1 六动作 `open/create/declare/adopt/attempt/commit`）。
## 2027-01-01T23:50+08:00 批十七落 450bab9295（1404/1394/1395）；1405 修好待批十八
- 落点 **`450bab92952e05fc02383830c85bccbbd4f4cd25`**（20:45:37，exit 0；`ls-remote` == origin == 该尖）；父：p1 `b18c99de30`（fsh-dev docs 并）、p2 `8e0abbf9a2`（build commit）；一父链 `3917c2c143`→`8abfaaec2d`(1404)→`a281073c65`(1394)→`8e0abbf9a2`(1395/build)→`450bab9295`。归属：三枝尖+基全为落点祖先 rc=0；merge p2 依次 1404 `04dc15a567`、1394 `2e517d0705`、1395 `8dad25fa40`。
- build：3 merged / 0 skipped；1 / 121.8 s（exit 0）；total 442.4 s；guards 全 0 above baseline（internal-files 296/300、internal-lines 80153/85000、layer 26/26、operator 143/143、child-process-imports 0/0、ruleset-module-surface 1/1）；moved 9298→9304（+7 −1）；traces 18 commits / 14 read / 4 merges not read / 0 with traces。
- 首轮被拒：`check-child-process-imports` 0→1（1405 新测试直 import `node:child_process`），nothing was pushed（`48822b1dfd` 作废）；1405 修好 `a7517f96e9` → **批十八 = 1405 单条**（`lanes-batch18.json`，merge-tree 对 `450bab9295` rc=0 树 `1dfb7984c66f`）；**433 等批十八落点**（D-0101-36）。
- 关 1394/1395/1404 卡（落点 sha）。
## 2027-01-02T00:00+08:00 批十八落 650fb5acd4（1405 单条，含 1235-2）；433 起
- 落点 **`650fb5acd45465e7e0ed1b1e99fcef7bba0a25d0`**（20:55:07，exit 0）：p1 `9119c2588f`（我 docs 批，push 被拒后自动重并入，re-merge 后只跑 check-doc-links、跳过生成/计划字段检查）、p2 `30a77d6a44`（合并/构建提交）；`30a77d^2`=`a7517f96e9`（1405 尖）；ancestors 450bab9295/9119c2588f/a7517f96e9/68e0e8f82e 全 rc=0。
- build：1 merged / 0 skipped；1 / 222.6 s；total 532.1 s；guards 全 0 above baseline（internal-files 296/300、internal-lines 80153/85000、child-process-imports 0/0 等）；moved 9304→9307（+3：`compile.effects_syntax/resource.prelude_print_order`、`compile.effects_syntax/resource.star_before_handle_write`、`compile.module_cache_effect_order/effect_order.cold_and_warm`）；traces 7 commits / 5 read / 2 merges not read / 0 with traces。
- 关 1405 卡（落点 sha）。**433 起**（钉 `650fb5acd4`，含 1405 与 1235-2；daily-all/profile 段 `--no-cache` 因 1370 未落；`--publish`）。
## 2027-01-02T00:10+08:00 1235 卡关（S5 批十五 + 1235-2 批十八）；1427 开；433 起跑与 profile 口径
- **1235 关**：S5 部分 `1d046df6f1` 随批十五落 `d28685f7c4`；余项 1235-2 `1dc3fb664a` 随 1405 落 `650fb5acd4`（批十八）→ 按落点 sha 关；`frontend-dedup` next 去掉 1235。
- **1427 开**（defects，after 1418，D-0101-38）：见 defects/history 00:00 段。
- **433 起跑**：seat-1 job `20270101-130007-650fb5ac`，钉 `650fb5acd4`（20:58 起，`--publish`）；**profile 口径取 (C) 照 432 原样**（钉点含 1405，缓存误判已修；432 实证 10 pass/1 旧 fail `gpu.hotspot/rodinia_hotspot_recurrence` 无 Tag 红）；(A) 丢 11 例、(B) 多建与冻结失效风险 → 不取；新红“只因缓存”也报、不重跑。
- docs 批 `9198d638a1` 落（批十八落点记录 + 1427 卡；只 internal/）；下一步 docs 批记 1235 关、433 与 profile 口径。
## 2027-01-01T21:20+08:00 433 未发：新红 `modules.placement_fact/placement.body_agrees_with_its_fact`
- **433**（seat-1，job `20270101-130007-650fb5ac`，钉 `650fb5acd4`，21:00:07 起，21:14:31 done，verdict **new red**，未推 develop）：无新崩溃（`newCrashes: []`）；1 新红 `modules.placement_fact/placement.body_agrees_with_its_fact`（exit 1，432 表无）；`#on(tiles::gpu(0))` 报 `TagArgumentNotConstant`。缺 4 例 `replace_input_moves_one_read_of_a_reader.{fvm,jit,nvm,prl}`=1394 改名（按 `missing_cases` 收）；pin 处无卡表（`no-table`）。develop 仍 `46ada71aec`。
- **归属**：432（`46ada71aec`）不含批十五–十八且绿、`650fb5acd4` 红 → 红在批十五–十八；`builder_tags.cpp` 与用例/计划在区间内未动；`tagArgumentConstant` → `compileTimeExpression` 的 EvalFailure。开卡 **1428**（defects），交 lane-rule-engine-b（先于 1284B）：单跑 `modules.placement_fact` 定首红批次再二分提交；修随**批二十**落。**不重跑碰运气**；下一趟晋级钉含修复的落点、仍对 432 表。
### 433 取证补（seat-1，21:26）
- 15 个 21:06 缓存 vs build-0 21:01 缓存：语义相同、仅路径不同（`tiles.cmc` 内嵌 types.cml 绝对路径；imports 指纹含导入单元绝对路径 → 构建槽/安装路径不同 → 15 个有导入核心单元 miss 重写、其余 36 命中）。改写的 15 个安装缓存随后被 gpu 观测与 `placement_fact` 命中 → 94 gpu 红 + 1 层红；`--no-cache` 绿。**命中路径缺陷**：1351 `ownedGraphs(unit)` 改 `unit.topGraph->subGraphs()`，`unit.topGraph` 懒建（`builder.cpp:170`），命中还原未 ensure 则空 → 声明/常量丢。归 1428（挡发布）；路径依赖另开 1429（module-cache，长年既有）。
## 2027-01-01T21:36+08:00 D-0101-39 落：433 held；1428→1370；批十九等 1370+1400
- 决策者 D-0101-39：433 不发、不重跑（同意）；不另起根因线——`placement.body_agrees_with_its_fact` 与 1376–1384 同症状，1370 正修它；1351 不撤；1428 并入 1370（待两条验证），1429 撤并；1370 必进批十九、批十九等它；晋级钉含 1370 落点、各段正常缓存不清不关；归属只读不占构建。
- 批十九现状：已齐 1418 `fe4069fbf5`、1375 `3766780908`、1396 `ead0552bbf`、1400 `334e9d926c`；等 1370（必进）、1399；1398/1367/1371/1391 到点搭；1427/1401/1413/1408 不进。
- 回决策者两数：433 除该根因外 0 条新红（`new_reds=1`、`new_crashes=0`、attributed 0；unread 4、vanished 13）；缺 4 例改名对得上（1394 拆为两条 plan 条目）。rule-engine-b 对照：新缓存（20:52 全 46）命中绿，红只在 21:06 改写缓存——已转 1370 车道。
## 2027-01-01T21:42+08:00 D-0101-40：批十九不等 1370；1370 单独批二十；落点后起 434
- 决策者 D-0101-40（已 ack taken）：**批十九不等 1370**，齐的四条（1418 `fe4069fbf5`、1375 `3766780908`、1396 `ead0552bbf`、1400 `334e9d926c`）马上起；**1370 单独批二十，一到就编、不凑数**；**批二十落点后起 434**（下一趟晋级，钉批二十落点）。1370 交回**缩短**：命中态 `placement_fact` 绿、9 条 GPU 例在命中的安装上绿、`shared_unit_programs` 绿、guards 与 traces 0 → 即可进批二十；`-Changed`/四后端与编译并行，出新红晋级前撤/补、不作进批前提。命中态 `placement_fact` 现在就用 1370 手上的构建先跑、先报红绿（定 433 根因是否此条）。433 held、不重跑；各段正常缓存不清不关。
## 2027-01-01T21:46+08:00 D-0101-41：1370/1428 先查写侧，434 前落实
- D-0101-41（module-cache，已 ack taken）：1428/1370 先查写侧两问（为何重写：逐个打印键拒绝原因、无理由不写；重写内容为何不同：新旧逐段对比、记录只由自身源码+依赖接口+编译器修订决定、不按入口写半份）；临时文件+改名排除并发写坏；完成标准加"同一模块两入口×两后端四份逐字节相同"。交 1370 车道；434 前落实。进批二十仍按 D-0101-40 缩短口径；批十九（1418/1375/1396/1400）不等 1370 已起。
## 2027-01-01T21:40+08:00 批十九落 5cb0c6d242；1370 命中态绿、写侧根因坐实；批二十=1370
- **批十九落**（seat-2，4 条，一次推成功、无重并入）：落点 **`5cb0c6d242a9355be7927ca4274148f771b7c3d0`**（`ls-remote`==origin==该尖；exit 0）；p1 `152d6d528a`、p2 `334e9d926c`（1400）；一父链 `128b8ccbdd5`→`4516e6798d`(1418)→`26035b4ec8`(1375)→`152d6d528a`(1396)→`5cb0c6d242`(1400/build)；**归属 9 项全对**（四枝尖+基均祖先 rc 0；`cat-file -p` p2 递推核）。build 1/149.5 s exit 0、total 487.0 s；collect-out 51 stdlib cache + rulesets.probe_batch；guards 全 0（internal-files 296/300、internal-lines 80281/85000、layer 26/26、operator 143/143、child-process-imports 0/0、ruleset-module-surface 1/1）；moved 9307→**9311**（+`rules.quant_int8_count_check`、`vmap_branch/nested`、`.pair`、`.refuses.function_member`）；traces 9 commits/5 read/4 merges not read/0 with traces。**关卡**：1418（vmap 元组成员逐成员选、函数值成员按名拒）、1375（源拼写）、1396（HeldRule/retainCount）、1400（纯值段首经 GATE 接链/armTail 读 GATE）——四卡已按落点 `5cb0c6d242` 关。
- **1370 命中态绿**（尖 `8fbbb905b5`，新装 21:36:16，46 件缓存）：① `camel --devices cpu placement_fact.cml tiles::compile std::nop` → **rc=0、15 行 `TILES_PLACEMENT`**（run `20270101_213640_36992_72lq`）；② 跑前/跑后 46 件 sha/mtime **0 改写**；`types/prelude/tiles/tensor` 均 facts 命中、无 decline/rewrite；`tiles::gpu(0)` 折叠成功（体按需从源读）。**433 重写链在新装不复现**。写侧根因坐实：命中/声明命中但未建体的单位被 `writeUnitsToCache` 写成 **declaration-only** 记录覆盖全份（prelude 201887/437618 形状）；修法=只在未命中时写整份、写不全不写 + 临时文件改名 + 两入口×两后端四份逐字节相同。`callCalleeIsCarriedWithParameter`/`linearHalfCarriedByCut`（1401）已收；1401+1413 交回 → 批二十一候选。
- **1398 换底读数**（lane-kernel-tidy）：`84e226e351`（底 `44e21ae375`，单笔 `program.cpp +14/−2`）；`-Changed -ChangedBase 44e21ae375a -Tier fast -Backends all` run `20270101_213225_8720_cxmt`：6484=6465/4/15，**NEW 1 = `compile.effects_syntax :: callback.write_through_parameter_opt.prl` SIGABRT**（`state:` 操作数类型 Ref 但运行时不是引用值，`state/module.cpp(74) boxOf`）；432/433 红表均无该名。正在用 44e21 裸底与 5cb0c6d242 对照定性（非 1398 则属批新红/首红，SIGABRT 434 前必须认领）；1398 排批二十一待清。
- **fsh-dev** 1 笔 `f3b99f526` 未进 integration → 交 seat-2 按快车道合（只 docs/internal）。**rule-engine-b** 空档接 1299（绑定改 1299）。
## 2027-01-01T22:50+08:00 批二十落 `33ec49b30e`（1370 单独）→ 434 待批二十一（等 1438）
- 1370 落 `33ec49b30e`（批合并 `3c9f1109ab` p2=`eab9cb072f`；归属已核）；1370 卡关；②③④ 在 1437。
- **434 不立即起**：1398 的 `-Changed` prl SIGABRT（`callback.write_through_parameter_opt.prl`）已由 kernel-tidy 探针定为主线既有缺陷（裸底 44e21 也红：未选中臂不等 PICK，prl 执行 `state:set(NullSlot)` → boxOf 断言；最小例两闭包 apply+打印），按 D-0101-62"底也红=主线新崩溃、认领并修在 434 前"→ 开 1438 派 kernel-tidy，434 等 1438 落点（批二十一）再起。
- 批二十一：1438、1411（换底重取）、1399、1401+1413、1398、1299、1422 及就绪者（6–8 条）。
## 2027-01-01T23:00+08:00 D-0101-65：434 在批二十一落点起；boxOf 1438 排 434 后第一批
- 批二十一 = 1411、1399、1401+1413、1398、1299、1422、1391（7 条；1438 不进）；落点起 434（pin=批二十一落点、正常缓存、对比 432 表）。
- 1438（boxOf 两错：prl 执行未选中臂改派发/共用执行计划；内联丢返回值调用体效应链首尾接回，与 1385 共用移交函数）排 434 后第一批。
## 2027-01-01T23:45+08:00 D-0101-72 一：434 现在起（钉批二十落点 `33ec49b30e`，不等 1438）；批二十一 = 七条+1444/1445
- **434 起**：pin `33ec49b30e`，promote --publish 默认（正常缓存、不传 daily-all-command、不接 daily431）；不等 1438（boxOf 432 已有，排 434 后第一批，D-0101-65 口径）。
- **批二十一**：1411（换底 `02f66a3c9d`，新尖 `605e3a31cb`，重取中）、1398（换底 `33ec49b30e` 重取）、1399、1401+1413、1299、1422、1391（交回读数未到） + **1444（甲）、1445（乙）** = 9 条；`1442` 纯测试单独走快车道（不编整树），赶 434 后、批二十一前。
- D-0101-65 口径确认：1438 修 prl 派发（区域归属、共用执行计划），defunctionalize 不补边；链位移交与 1385 共用函数；1437 的 ATTR 原始编号同类一并改。
## 2027-01-01T23:55+08:00 D-0101-74：434 钉点缺 1442，已停；1442 快车道落后重起
- D-0101-74：434 钉 `33ec49b30e` 不含 `1442`；1370 `-Changed` 的 2 条新红（`module_cache_array_read.cold_and_warm`、`module_cache_same_name.cold_and_warm`）靠 1442 改预期；**新红"有卡"不让过闸（D-140）**→ 必判不发。已令 seat-1 停 434（记跑到哪；大半则照跑当读数，重起不等）；seat-2 立刻把 1442 走纯测试快车道落；**在含 1442 的新尖重起 434**（默认参数、正常缓存、不接 daily431、src 未变复用安装）。
- 两条新红旧新（已回 DM）：array_read.cold_and_warm——旧 warm 行只许 main（无 unit 命中）；新许 main*+恰一条 `cache.miss` detail 以 `prelude (` 开头含 `its declared function graphs have bodies the unit did not build here`（helper 命中 1，命中数不减）。same_name.cold_and_warm——旧 prelude 命中；新 prelude 私有根不写记录、带 refusal 的 miss（lib/one 命中不变）；无命中数变少。均"记录写整份"后正解。
- 批二十一 9 条照排。
## 2027-01-01T23:58+08:00 1442 落 `47e4f889e9`；434 钉此尖重起
- 1442 快车道落 `47e4f889e9`（22:38:10；3 测试文件 +34/−21、无源码；归属 `b0b6f385`∈落点 rc0）→ **434 钉 `47e4f889e9` 重起**（默认参数、正常缓存、不接 daily431、复用安装）。
## 2027-01-02T00:08+08:00 434 已起（job `20270101-144208-47e4f889`，pin `47e4f889e9`）；此前并无 434 旧趟
- seat-1 核：`D:\Temp\camel-gate-state\promotion\` 22:41 只有 432/433 job，无 434 job/进程 → 之前 434 从未起过（一直在等批二十一）；无停止原文/进度。
- 重起：`node scripts/promote.mjs start --publish --tip 47e4f889e9f81839cae155cc7850df4ac879a0f2`（不传 `--daily-all-command`，默认 daily-all.mjs；正常缓存、不接 daily431.ps1；对比 432 表、四后端）；job `20270101-144208-47e4f889`，22:42:08；worker.log `D:\Temp\camel-gate-state\promotion\20270101-144208-47e4f889\worker.log`；pin 祖先含 33ec/1370、1442 (`b0b6f385`) rc0；src 相对批二十未变（复用安装/保留 build 则复用）；433 held 未动。
## 2027-01-02T00:40+08:00 434 跑中（fast 层到 trans，22:52Z）
- 434 job `20270101-144208-47e4f889` 在 `47e4f889e9`：compile.log/worker.log 已有，22:52Z fast 层跑到 trans.compositions；等 verdict。**预备卡表**：若 verdict 新红含 `compile.effects_syntax / callback.write_through_parameter_opt.prl`（boxOf，432 该例过）→ 写 `internal/reports/2027-01-01-promotion-reds-cards.tsv` 该行→C-1216-1438，推尖后 `publish --job`（不重跑）；2 条 module_cache warm 已由 1442 消。
## 2027-01-02T00:58+08:00 D-0101-77：434 快层新红 2 条，不 publish、不落卡表换发布；先报 DM 再定修/撤
- D-0101-77：相对 432 表的新红**不许**落卡表换发布（D-140 不变）；只有 432 同例同签名已红才补卡认领；有新红就不发；先报名单+每行失败原文+432 安装单跑结果，再定修或撤；不等显卡段。
- **434 快层（`47e4f889e9`）vs 432 表：新红 2**（432 worker.log 两例 `[PASS]`）：① `feat.modules.instance_arg_order :: declaration_order`——`failed: the cold run left 0 prelude container(s), not 1`（expected exit 0 got 1；缺 `instance-arg-order: ok`、`keys fold=1 flipped=1 both=1 scan=1 segments=1`）；② `feat.opt.defun :: defun.wrap_order`——`FAIL  warm: the cached units come from the cache and none is recompiled`（warm rows `cache.hit types (decls=0/47)`、`cache.pending types`、`cache.pending.parse types`…；12 检查 1 失败）。其余 17 红全在 432 表；无一新崩；`callback.write_through_parameter_opt.prl` 本趟 PASS；1442 两条 warm 已绿。
- 来源判断：两条均似 1370"记录写整份/私有根 prelude 0/8 不写记录"的旧预期类（与 1442 同族）：① cold 应留 1 prelude container 现 0；② warm 应无重编但 types 在 prelude 拒写后重解析。已令 seat-1 在 432 安装上单跑两例并回完整 fail 日志；**434 不 publish，GPU 段照跑当读数**。等 DM 定修/撤。
## 2027-01-02T01:02+08:00 D-0101-78：434 不撤 1370、改预期；不 publish、跑完当读数，重起等 1455 落地
- 两条新红（`instance_arg_order.declaration_order`、`defun.wrap_order`）按旧预期改（与 1442 同族）；`defun.wrap_order` 先贴 cache.miss 原文确认只 prelude 一条；清扫由 stream 做 1455（test/ 全查、共用小函数、434 安装点名、快车道一笔）；434 GPU 段跑完、无别的新红→钉含 1455 的新尖重起，有别的新红先报 DM。
- **更正（D-0101-78 五）**：此前"boxOf 432 该例过、现成新红，卡表由协调者落"那句不对——须在 432 安装上把 `callback.write_through_parameter_opt.prl` 连跑 50 次，同签名红过才许按既有认领；红不出来即新红、等 1438；不预落卡表。
- 1456（用户模块缓存读数）今天交；若 `n of m built` 拒写属 1370 退步 → 1437 修（先建完未建函数再写记录）。
## 2027-01-02T01:12+08:00 434 完结：`new red`（17 红，2 新，0 新崩；GPU 0 新）；不 publish；等 1455
- 434（pin `47e4f889e9`）verdict `new red`：11226 例、17 红、2 新、0 新崩；GPU 0 红、对 432 0 新；`known` 20 例（`nested.guard_*`）；missing 4 例 `modules.graph_edits/replace_input_moves_one_read_of_a_reader.{fvm,jit,nvm,prl}`（缺席按 missing_cases，不挡）。2 新 = `instance_arg_order.declaration_order`、`defun.wrap_order`（1455 改预期）。
- **不 publish**（D-0101-77/78）；GPU 段已收。**重起条件**：1455 落点出来 + 无别的新红 → 钉含 1455 的新尖重起 434。
## 2027-01-02T01:20+08:00 D-0101-78 三样原文到齐（seat-1）；boxOf 50 连跑证据；432 安装不在
- ① `defun.wrap_order` warm rows 原文：非入口 miss **仅 prelude 一条**（`cache.miss prelude (declared function graphs have bodies the unit did not build here (0 of 8 built))`；另一条是入口 `wrap_order` 自身）；hit `types (decls=0/47)` + 12 条 `cache.pending(.parse) types`（不算 miss）→ 按 DM 一：改预期、非行为错。
- ② 432 安装**已不在 host**（develop 仍 46ada71aec；retained 只剩 433 用 `650fb5acd4`、434 用 `47e4f889e9` 与覆盖后的 latest）。替代对照（pre-1370 三安装）：`650fb5acd4`（433 构建）、`5cb0c6d242a9`（批十九）、`44e21ae375ac`（裸底）→ 两例全绿（`defun-output-order: 12 checks, 0 failed`；`instance-arg-order: ok (container=6/6 record=1)`）；`47e4f889e9f8`（434 安装）→ 两例红（`12 checks, 1 failed`；`the cold run left 0 prelude container(s), not 1`）→ 两红 1370 引出、非 432/1351 既有。日志 `D:\Temp\merge-seat-1\fail434logs\`。
- ③ `callback.write_through_parameter_opt.prl` 50 连跑（`<inst>/bin/camel test/cases/effects/callback_write_through_parameter.cml std::opt prl`）：`650fb5acd4` ok46/bad4（run3/11/13/26 rc=134）、`5cb0c6d2` 44/6、`44e21ae375` 45/5、`47e4f889e9` 47/3；失败签名一致：`SIGABRT`、`Camel Invariant Violation: Location ../src/stdlib/state/module.cpp(74) Function RefBox &boxOf(ArgsView &, size_t) Guarantee box != nullptr Reading: a state: operand the type says is a Ref is not a reference value at run time`，栈经 `stdlib/state.cmo` → `FastVMSchedPass::invokeNativeOperator` → `PrlSchedPass::apply`（stdout 先出 `1 40\n7 50`）。**pre-1370（含裸底 44e21）即复现同签名 → 属既有竞态（非 1370 新红；434 本趟 PASS）**；按 DM 五的"同签名红过才许按既有认领"已报 DM 确认（432 安装不在，以 pre-1370 三安装代证）；不预落卡表。
- ④ 434 收尾：`verdict: new red`；11226 例、17 红、2 新、0 新崩；GPU 0 红/0 新；`[known]` 20（nested.guard_*）；`gpu-plans exit 0`；published 空、develop 未动。434 安装=`/home/zjwei/retained/tree-2724191469/latest`@47e4f889e9（另 `retained/promotion/47e4f889e9…`）。
- ⑤ `daily-all` 新慢红 `tools.debugger/debugger.http_gateway` 由 **1407**（开着，defects）认领，不另开卡。
- ⑥ 1455 进展：共用小函数 `test/tools/module-cache-expectations.mjs`（unitOfDetail/isEntryMiss/isPreludeNotBuiltMiss/unexplainedMisses）写好，defun/instance_arg_order/declaration-hits/array_read 四处改用它；在 434 安装点名 ~30 个用缓存根/自建缓存目录的用例（pending、stdlib_imports、invalidation、graph_compare、impl_body 等），并在 pre-1370 `650fb5acd4` 对照跑同表；跑完一笔提交。1437 WIP 已提交 `f4cf4ae33d` 在 1437 枝。
## 2027-01-02T01:25+08:00 D-0101-79 二：boxOf 需按 46ada71aec 重建安装 50 连跑；该安装留作 develop 对照
- 三对照均晚于 432（`44e21ae375` 比 develop 多 136 笔）→ 不可说既有。按 develop `46ada71aec` 重建安装、跑 `callback.write_through_parameter_opt.prl` 50 次：同签名红过 → 432 就有、按证据认领 1438；不红 → 区间引入、**1438 进 434**（不等后一批）。安装留作 develop 对照直到下一发布，不手删（工具侧 DM 改）。
## 2027-01-02T01:35+08:00 1455 交回 `98ae8a8fc5`（纯测试、无 src）→ 快车道优先落；落点后 434 重起钉该尖
- 已转 seat-2 落 / seat-1 知悉；`46ada71aec` 安装 50 连跑 boxOf 仍等（决定 1438 是否进 434）；1411 读数约 23:28 完。
## 2027-01-02T01:40+08:00 1455 落 `8dbcd017ff`（23:13）；434 重起等 46ada 50 连跑结果定钉
- 1455 快车道落：新尖 `8dbcd017ff49d50ebb131e66de88503946cb8cf2`（p1 `f31581e760` + p2 `98ae8a8fc5`；5 测试文件 +83/−48，无 src；未编整树；moved 0/0/0）。434 重起可钉它。
- **434 重起暂缓到 seat-1 的 `46ada71aec` 安装 50 连跑 boxOf 结果**（D-0101-79 二）：红过同签名→立即钉 `8dbcd017ff` 重起；跑不红→1438 进 434（不等后一批），434 等 1438 落点再起。46ada 重建在等 build slot（`merge-seat-1` 树 reset 到 46ada、纯构建）。
- 批二十一照起：等 1411 读数（-Changed 23:02 起、~23:28 完，随后点名 ONNX 5+fold 8+两基线）+ 1440 段一（c1b rebase 到 `70cb13209b` 重取 rules_quant/vjp_loop）。
## 2027-01-02T01:50+08:00 D-0101-80 二：434 现在重起、钉 `8dbcd017ff`；boxOf 50× 只拦发布
- 434 重起：`promote.mjs start --publish --tip 8dbcd017ff`（1455 落点；src 与批二十/47e4 同 → 复用安装/构建）；job id 待 seat-1 报。
- boxOf 50 连跑**只拦发布不拦起跑**：`46ada71aec` 50× 红过同签名→按证据认领 1438、可发布；**跑不红→不发布**、等 1438 落点再判。46ada 重建安装用 `retain-promotion` 收下、留作 develop 对照（`8e694e886d` 起发版本的安装不再被未发布晋级挤掉）；构建机经 camel-remote 跑 `host-slots.sh self-test` 回通过数（已令 seat-1）。
- **1431**：`modules.resources::core` 在 434 整趟没红 → 换到现尖后必须绿、还红即 1431 引入要修（已告）。
## 2027-01-02T01:55+08:00 434 重起（job `20270101-151818-8dbcd017`，pin `8dbcd017ff`）；46ada 50× = 2/50 同签名 → 既有、不拦发布
- 434 重起：job `20270101-151818-8dbcd017`（23:18:18；pin `8dbcd017ff49d50ebb131e66de88503946cb8cf2`；seat 树净、祖先含 `47e4f889e9`(1442)、`33ec49b30e`(1370) rc=0；默认 daily-all、不接 daily431；`promote.mjs start --publish --tip 8dbcd017ff`；worker.log `D:\Temp\camel-gate-state\promotion\20270101-151818-8dbcd017\worker.log`）。434 期间批二十一照常合。
- **46ada71aec 重建 + boxOf 50 连跑（seat-1）**：安装 `/home/zjwei/retained/merge-seat-1-3550450849/latest`（Release，revision=46ada71aec9e…，15:15:17Z，51 caches，纯构建 120.7s）。同命令 50 次：**ok=48 bad=2**（run10、run39，rc=134 SIGABRT），签名同前（`state/module.cpp(74) boxOf ... box != nullptr`；`1 40\n7 50` 后；栈 `state.cmo`→`FastVMSchedPass`→`PrlSchedPass`）→ **develop 46ada 上同签名红过（2/50）→ 按 D-0101-79/80 可认领到 1438（既有）、不拦 434 发布**；434 自身红表若出 boxOf 仍按 D-140 照拒。日志 `D:\Temp\merge-seat-1\fail434logs\prl50-46ada.txt`。`retain-promotion` 收安装与 `host-slots` self-test 正在做。
## 2027-01-02T01:58+08:00 批二十一 = 8 条（加 1444）；1440 段一 → 批二十二
- 批二十一：1391、1398、1399、1401+1413、1299、1422、1411、1444；等 1411 读数齐即起；1440 段一落批二十二（不占 21 名额）；1445（乙）未齐 → 批二十二。
- 434 重起 job `20270101-151818-8dbcd017` 跑中（23:18 起，pin `8dbcd017ff`）；`46ada` 50× 同签名红 2/50 → 可认领 1438、不拦发布。
## 2027-01-02T02:00+08:00 seat-1：46ada 安装 retain-promotion（keep=3）；host-slots self-test `21 checks, 0 failed`
- `host-slots.sh retain-promotion 46ada71aec… /home/zjwei/retained/merge-seat-1-3550450849/latest 3` → `retained/promotion/` 三份均在：`46ada71aec9e…`（develop 对照）、`47e4f889e9…`（434）、`650fb5acd4…`（433）；keep=3 为不挤掉 433/434 的、默认 2 会收走 650fb5。
- `-Check host-slots`（树 `8dbcd017ff`，run `20270101_231914_44756_pvf5`）：**`selftest: 21 checks, 0 failed`**（exit 0；含"promotion installs are kept by revision, the newest two…"与"making room lets go of the oldest retained install first…"）；日志 `D:\Temp\merge-seat-1\self-test-host-slots.log`。该趟在 host 上顺带用 `8dbcd017ff` 重编了 merge-seat-1 槽树（184.4s），46ada 安装已独立收在 `retained/promotion/46ada…`。
- 434 跑中（23:18 起，预计 ~23:36 verdict）。
## 2027-01-02T02:05+08:00 快车道 `fsh-dev@8e694e886d` exit 11（合不进）；已令 seat-2 查
- 插件：`[camel-remote] fast-lane exit 11`（run `20270101_231910_11312_b6st`，host tangshan88，transfer 34.5s、wait 0、build 28.9s、load 24.88，total 63s；`reds: not listed (no plan summary came back)`；scratch ref 已清；`nothing was pushed`；原子批未拆）。
- 该工具修复是 DM 的（`8e694e886d` 起已发布版本安装不再被未发布晋级挤掉，排最前）；已令 seat-2 看快车道树/日志判环境性（重试落）还是工具本身起不来（报 DM，元层由决策者修）；与 434 跑中、seat-1 `-Check host-slots` 同时段是否撞槽/负载同查。
## 2027-01-02T02:20+08:00 **435 已发布**：develop `46ada71aec → 8dbcd017ff`；daily-all not due；本地已合枝清理 29 条
- job `20270101-151818-8dbcd017`（pin `8dbcd017ff`，23:18:18 起，elapsed 15m06s，done 23:33:25）：**`no new red`**；publish 23:32:05。`develop` `46ada71aec9e → 8dbcd017ff49…`（`ls-remote` 核）；tag `promotion/435`；record 分支 `record/promotion-435-8dbcd017ff49`（23:32:45）；**records-only 落 integration** `eb27ed254be6`（p1 `05a1585ef8` + p2 `123fee5aed5`；`2027-01-01-promotion-435-reds.tsv` 与 `….record.json`，+42/−81；moved 9311→9311 0/0/0；record.json `kind=promotion, promotion=435, tip=8dbcd017ff…`）。434 是第一趟（144208/new red 未发）、435 是重起这趟（事实记录用 435）。
- 读数：`[records] 2027-01-01-promotion-435: 11226 cases, 15 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；GPU `check=gpu-plans total=212 pass=200 fail=0 skip=12 refused=0 red=[]`（exit 0）；`[gpu] 0 red, 0 new against promotion 432`；`[known] 20 nested.guard_*`；profile compile check exit 0 99s；**15 红全部对 432 表旧红**。1455 两例 PASS：`declaration_order 630.59ms`、`defun.wrap_order 420.26ms`；`array_read.cold_and_warm`、`same_name.cold_and_warm` PASS。boxOf 本轮红表未出（D-140 未触发；46ada 50× 2/50 同签名、已认领 1438）。
- **daily-all**（默认、正常缓存）：`[daily-all] not due: the newest daily-all record 2027-01-01-daily-all-46ada71aec.record.json was measured 5.0 h ago (< 20 h)`；exit 0；无新 daily-all 读数。
- 清理：删合并进 integration 且无工作树占着的本地 lane 枝 29 条（`-d` 7 + 核 ancestor 后 `-D` 22，全验过是 integration 祖先）；其余 5 条由工作树占着（1216/1286/1301/1348/1352）不动。
## 2027-01-02T02:28+08:00 D-0101-84：批二十一现在编（不等 1411）；批二十二 = 1411/1440 段一/1438/1436/1437/1371/1427；新规矩"齐三条就编"
- **批二十一现在就编**：1399、1401+1413、1398、1299、1422、1391、1444（7 条；1411 移批二十二）；**1445 若能直接并也带上**（冲突留 22）。两个合并位空着、六七条从 22 点多等到现在，只为一条的基线 → 不再等。
- **批二十二**：1411、1440 段一 `1eb1d52052`（底=1411 尖）、1438（先好先进，不等别的）、1436（要的 1422 在 21 里）、1437、1371、1427；**批二十一一落就编**；1445 若没进 21 也带上；齐 3 条就编，没齐的进下一批。
- **新规矩**（照此办）：齐的条数够三条、合并位空着，就编；没齐的进下一批，不让一批等一条。
- 已通知 seat-1、seat-2、p6-audit（1411 读数齐即报；之后起 1457）。
## 2027-01-02T02:52+08:00 收工项：主检出 ff 到 develop `8dbcd017ff`；GitHub Actions 已派 run `53161001715`
- 主检出（develop、干净）`git merge --ff-only origin/develop`：`46ada71aec→8dbcd017ff`。GitHub Actions：`gh workflow run ci.yml --ref develop` → run `53161001715`（2027-01-01T15:46:49Z，queued，~55min）；完读后记读数、红逐条进红表或开卡。
- 文档批时序教训：批二十一起编（23:40）期间我推了 `61bb3bfc06`/`09f30dd498` 两笔 docs 到尖，按 coordinator 第 503 条文档批只在两个合并位都空时推；之后改为落点后、下批起前推。
## 2027-01-02T03:12+08:00 批二十一落 `0fc8e8201a`（8 条）；批二十二起；850A 卡号更正 = C-1216-850
- 批二十一（23:57:43）`0fc8e8201af0a0af0e7879c7b4835a09087c3942`：p1 `09f30dd498ac`（我 4 笔 docs 自动重并入）+ p2 `4624e5e86a24`（构建/生成提交）；批链 `64268a04fc`(1391)→`75ce6a332d`(1398)→`861304f100`(1399)→`2729d18a37`(1401+1413)→`386f489a9c`(1299)→`c655fa8a49`(1422)→`bd5ace94a1`(1444)→`1c90fdf56e`(1445)→`109855ef4c`→`4624e5e86a`→`0fc8e8201a`；8 合并 p2 依次 = `dcff41b31f`/`55093decbb`/`c890de99a7`/`5278f515b9`/`add63e974e`/`61c0f0ac83`/`c794b7d64d`/`3eea651676`；全部为落点祖先 rc0。过程：首推被拒（tip 移 `f54c03620e`→`09f30dd498ac`，4 笔 docs 非构建输入）→ 自动重并入（只跑 doc-links）→ 推成；1411×1391 `ast_hashes.txt` 冲突按生成文件规则自动解（取集成侧+host 重录 52s）。build 8 merged/0 skipped、1/574.1s、total 1095.9s、collect-out 51 cache；guards 全 0、internal-files 296/300、internal-lines 80845/85000、layer 26/26、operator 143/143；moved 9311→9348（+37/0/0）；traces 32 commits/21 read/11 merges not read/0 traces。
- 攒着的 docs 已推：`05cd5d244d`（在 `0fc8e8201a` 上合）：`internal/work/lines/{architecture,defects,release}/history.md`（含 1434 交回、1385 c6、1457 选基、1406 交回、1411 瘦身账、D-0101-85）。**批二十二起**（seat-1）：1411 `70cb`、1440 `1eb1d5`、1438（先好先进）、1437 `b23a5f`、1406 `fe5f1e`、1436 `0a78105c07`、1371 `be64679fa8`、1427 `e9247338b7`、1434（换底只重取点名）、1457（70cb+一笔）；不强制换底、原样进批，齐 3 条即编。
- **卡号更正**：850A 的卡是 **C-1216-850**（refcount-default 线：①plan-slots 扩到普通值…⑤再换底），不是 1311（1311=defects 的 daily-all 慢红 `gpu.tiles_transfer/tree_expansion_autodiff_and_device_update`）；reds-448 已改绑 C-1216-850、枝名改回 `lane/C-1216-850-execution`；它正换底到 `0fc8e8201a` 重扫 296。插件"枝已合入、卡还开着 C-1216-850"= 该卡仍在做（850A 在 850 卡上）。
- 1406 `fe5f1e19e7` 排批二十二；nvm-residual 1364 起（`cache.badrecord` 新类、热命中报改前改后两数；四例红后报一次）；1409 等 1437 落点（批二十二）。
## 2027-01-02T03:42+08:00 批二十二落 `7b6d9a78aa`（6 条）；批二十三起；436 起；1347 存档
- **批二十二落** `7b6d9a78aa`（00:21:35；p1 `b749f2ff31` + p2 `638c85c5cf`；6 条 1411/1440/1438/1437/1406/1434；归属：链上 6 个合并第二父依次 = 各枝尖 `70cb13209b`/`1eb1d52052`/`de8bd74be7`/`b23a5f4179`/`fe5f1e19e7`/`a669b3933d`，全 ancestors；merged 6/skipped 0）；build 1/37.8s（增量，total 492.7s）、guards 全 0（internal 296/300、lines 80805→80905/85000、layer 26/26、operator 143/143）；moved 9348→**9354**（+6：effects_syntax 四条、record_canonicality cold_and_warm、user_operator_same_lifted_type）；过程：首趟 1438=c0a 在 00:14:47 被 stop 停（exit 9；build 427.7s 白编）→ 换 `de8bd74be7` 重起 build 37.8s（缓存热）→ 首推被非快进拒（docs `b749f2ff31`）→ 自动重并入 4 笔 docs → 推成。**docs 推 `8c6e3651cd`**（合 7b6 之上）。
- **批二十三**（seat-2 起；现尖 `8c6e3651cd`）：1371 `be64679fa8`、1427 `e9247338b7`、1436 `75a7a95b8e`（读数催中；不到就 1371+1427 先起）；不进：1453/1431/1443（未交回）、1457/1459（枝未成）、1410/1447（需 rebase）、1385（换底中）。**晋级 436**（seat-1 起，钉 `8c6e3651cd`，--publish）。
- **1347 存档**：`lane/C-1216-1347-graph-fact-access`（1 笔 `a69df79053` facts store 图访问头，416 behind、未合、无主）→ 打 tag `wip/C-1216-1347-graph-fact-access` 后删本地枝；卡 1347 仍开待重起（①draft.h…④收窄包含）。
- **frontend-dedup 只 1 条**：kernel-tidy 借在 1438②/1441（architecture；DM 指派）；②+1441 交回后回 frontend-dedup（C-482/1432/1348）；fmt 在 1367。
## 2027-01-02T04:30+08:00 436 发布（0 new）；批二十三落 `ffcc47ca7b`；docs 尖 `bb5e097cf87`；批二十四名单
- **436 发布**（00:42:48；job `20270101-162736-7b6d9a78`，钉 `7b6d9a78aa`，elapsed 15m12s）：`11389 cases, 14 red, 0 new, 0 new crash, 0/0 re-run timeouts green`（对 435 表；435 15 红→436 14 红全旧红）；gpu `212 total/200 pass/0 fail/12 skip/0 new`；develop `8dbcd017ff→7b6d9a78aa`（00:41:16）；tag `promotion/436`；record 枝 `record/promotion-436-7b6d9a78aa06`（尖 `0eca90393ff7`）；records-only 落 integration `0ad20d41c0`（00:42:48，p1 `871cf596b3`+p2 `0eca90393ff7`，moved 9354→9354）；daily-all not due（6.1h<20h）。
- **批二十三落 `ffcc47ca7b`**（00:44:14；3 条 1371 `be64679fa8`/1427 `e9247338b7`/1436 `75a7a95b8e`；p1 `0ad20d41c0`+p2 `8069d0f3bd`；批链 `e280a4b463`→`3851492cae`→`f175329452`→`8069d0f3bd`→`ffcc47ca7b`；3 枝尖+基+`0ad20d41c0` 祖先全 rc=0）；build 3 merged/0 skipped、1/400.3 s；guards 全 0（internal-files 296/300、**internal-lines 80934/85000**、layer 26/26、operator 143/143）；moved 9354→**9361**（+8/−1）；traces 10 commits/5 read/5 merges not read/0 with traces；push 首试被拒（tip 移 `0ad20d41c0`）→自动重并入 → 推成（host 重录 ast_hashes）。逐条 src 净行：1371 +542（14 文件 +564/−22）、1427 +58（2 文件 +114/−56）、1436 +8（1 文件 +8/−0），批合计 16 文件 +686/−78 净 +608。
- **docs 推 `bb5e097cf87`**（=ffcc + 5 笔 docs：436/批二十三记录、1464 卡、1451 修、1463 记录等）。
- **批二十四**（seat-2；基 `bb5e097cf87`）：1451 `a855a7d01a`、1410 `6817aa1992`、1453 `7ae1d4435b` 读数到即起；1457 新尖到可加；437 约 02:30（436 00:42 落）。
## 2027-01-02T05:05+08:00 CI 53161001715 读数（8dbcd017ff；linux 17 全旧、win 32 含 16 win-only 新红报 DM 裁）；主检出 FF 到 7b6；六张合过卡关；清理 21 枝+5 树
- **CI 53161001715**（GitHub Actions，非合并闸；develop `8dbcd017ff`，15:46:49Z→16:51:17Z，conclusion failure）：**linux-x64 17 fail**、**win-x64 32 fail**、macos-arm64 cancelled（15:46→16:01）、linux-nojit/ASan skipped。linux 17 全为 436 表旧红/已知（14 在 `2027-01-02-promotion-436-reds.tsv`：runtime.block_body×3、block_identity、block_scheduler、inline_cycle.within_call_no_pass、program_facts.known_targets、transpose_loop_condition_reads_state、arrangeable_families.loops_and_branches、graph_read_facts.pure_function_reads_graph、declaration_evaluator、export_each_if、gpu_scope.placement_without_a_device、a_function_nodes_refusal…；另 3 条 known_fail：model_run_mlp、camel_inline.fs_copies_order、atomic.nested_through_a_function_value_faults）→ **对上次 CI（12/30，34 红）0 new**（loop_collect*/loop_gradient*/autodiff.two_loops/export_array_fold/ort_library_gradient/python_stack/regions/graph_draft_ledger/simplify_growth_budget 等已转绿）。win 32：linux 17 里除 model_run_mlp 外 16 条同；**另 16 条 win-only**：gpu_scope.{benchmark_reads_the_segments_a_pass_cut,inspect_segments,report_reads_the_segments_a_pass_cut,unsupported_operator_is_a_compile_error,view_operators_compile_and_read_the_operand}、placement.{query,shared_callee_is_one_device_unit,shared_direct_callees,staged_library_pullback}、adam_tree、f32_gemm_dispatch_plans、i64_slice_plan_and_values、label_loss_reference、literal.tensor_element_type_is_a_segment、resident_cpu_block、table.readback_invalidation(58s)。这 16 条在 12/30 develop `84e3abcefc` 存在且绿、12/23 那轮 154 红也没有 → win-only 新红；436 表无它们（CI 不是晋级层）。**已报 DM 裁是否开卡/派线；默认先不开卡、不挡晋级**。
- **主检出**：`D:\Projects\Camel` 干净停 develop，`git merge --ff-only origin/develop` → `7b6d9a78aa`（干净）。
- **清 6 张合过卡**（落 `0fc8e8201a`=批二十一，8 条：1391/1398/1399/1401/1299/1422/1444/1445）：关 1299、1399、1422、1445、1444、1391；lines check 过（112 open）。
- **清理**：先 remove 5 棵干完树（tangent-tuple/count-mode/compile-path-s3/tidy-775/D:\Temp\revert-1279）→ `branch -d` 21 条已合本地枝（含 docspush-80/84）；余本地已合枝 = 在跑/占树/记录枝。
- **1457**：p6 交回尖 `e7c5530a1c` 基 `8c6e3651cd`（错底）；已叫其换底到现尖 `bb5e097cf87` 重取 `-ChangedBase bb5e097cf87` 报 seat-2；赶在起编前进批二十四否则批二十五首条。同名例载体同意 jvp 两同名重载互调（四后端 nvm/fvm + slow jit/prl）；`create` 无调用点按编译/类型读数。
- **批二十四**（seat-2）仍等 1451/1410 新底读数（1453 已齐）；437 约 02:30。
## 2027-01-02T02:46+08:00 437 在跑（pin 2effb42f3c，-Tier fast）；profile33 by-name 读数；批二十六候选
- **437**：seat-1 02:30:28 起，job `20270101-183028-2effb42f`，pin `2effb42f3cd9`（纯 docs 尖），`--publish`，`-Tier fast`；宿主 `installedFrom 5a40f5a62`（45G 生效）。早见 FAIL `graph_read_facts.pure_function_reads_graph`、`export_each_if` 均在 435 红表（旧红）；收盘出完整新红名单先点名 DM 再谈发布（D-0102-25 五）。
- **profile33 按名跑（seat-2）**：33 条 profile-only / 8 计划（stream 6、graph_space 3、array_reduction_kernels 2、tiles 1、writings 1、handoff 5、wait 13、cost_probes 2；handoff `frame.bytes` 是 release+profile，不算 profile-only）。`-Tier fast` 只跑 23/33（10 条在 slow 层：graph_space 3、tiles 1、writings 1、handoff 5）：21 pass / 2 fail（`stream.shared_map_pair_counts`、`stream.shared_detach_counts`，profile-only、436 fast 表没有 → 1467 范围）；测试墙钟 7.8 s（Jobs 8，build 0 s 复用）；profile 构建 664.3 s（RelWithDebInfo，02:17–02:24 无计划趟，load 40–45）；等 test 槽 737 s（437 占槽，另记）。已用 `-Tier all` 重跑 `profile33c`（run `20270102_024313_47096_jnap`）等槽。
- **批二十六候选**（seat-2 预检对 2eff rc=0）：1447 `64eadecbf5`、1364 `3c91677112`、1443 `01c028c336`、1410 `302d4057c1`、1454 `9bb3c773e6`、1431 `8587f8f987`（+1409 叠枝待 rule-engine-b 确认）；`1436-profile b5d67784af` 是 c1b 检查/临时提交，剔除；1459 等落点后换底；1367 冲突（type_checker.cpp）；1462 等 ②。等 437 落点式子起编。1410 现 NEW 6（fold_keeps_recursion_arm_effect ×4 + defun.effect_place_after_inline_plain.opt + module_cache_constants constants.readback），graph-fuse 在清。
## 2027-01-02T02:50+08:00 D-0102-26：1449 五批都删；1459 按三类报行数、旧捕获补填路径先删；批二十六候选同意、1409 没叠好则 1431 留下批
- **1449（tools）**：五批都删，批 4 单独一笔（与批 1–3 分开）；批 5 也删。要求：① "没人调用"在 Release/profile/Debug/CUDA 与 Windows/macOS/arm64 分支下都成立，本机编不到的平台按源码条件块查后再删，宏拼名字/模板/C++ 扩展接口对外提供的算有人用；② 批 3 的 15 个未注册旧算子实现逐个写明现由哪条实现提供，查不到先不删单报；③ 批 4 单独一笔。
- **1459（language）**：src 净 +581 偏大 → 交回按三类报行数（条件与规则右侧改为调用 / 捕获作为制造调用的输入 / 其余）+ 旧捕获补填路径删了多少行；旧路径还留着先删再交；换底等批二十六同意。
- **批二十六**：候选同意；1409 没叠好就把 1431 一起留下批、不拆开。437 仍在 measure（02:46 gpu-plans）。
## 2027-01-02T03:02+08:00 437 收场（no new red，develop=2effb42f3c）；profile33c 33 条 29/4；批二十六就绪情况
- **437**：job `20270101-183028-2effb42f`、pin `2effb42f3cd9`、比 `2027-01-02-promotion-436-reds.tsv`；判词 **`no new red`**（`newReds`/`newCrashes` 空）；**develop = `2effb42f3c`**；记录 `d9204a2d5329`（枝 `c46ee09288`）已落 integration = **`85ff136f17fe`**（02:58:28）；daily-all 随即在 2eff 起（D-1216-30 例外，整树 fast+slow）。
- **profile33c**（run `20270102_024313_47096_jnap`，`-Tier all`，33 条，2eff 尖）：**29 pass / 4 fail**；测试墙钟 70.4 s（Jobs 8，`wall_ms=70407.5`）；总 423 s（等 test 槽 370 s、回传 26 s）；profile 构建 664.3 s 早先趟、0 s 复用。4 红 = stream `shared_map_pair_counts`、`shared_detach_counts`（1467 范围）；**`para.handoff :: runtime_graph_appended.jit`**（`jit_append.cml:9:17` `The context arguments <float> cannot be bound to 'the function' as a value`：`grad(f)`，f 带 `with <x: float>`）；**`para.handoff :: commit_made_no_append`**（`[prl] bytecode: graphs=5 bytecodes=75 calls=1 interpreters=1 appended=4`，期望 0）。两条例自 `95a5612de86`（12-16）在树，slow+build=profile → fast 表与 daily-all 从未跑；7b6d..2eff 计划/用例无改动（`git diff` 空）。已开 **C-1216-1474**（defects）：先核 7b6d9a78aa 的 profile 构建是否已红，再归因修或按规格改期望单列。
- **批二十六**：落点式子（`develop` 尖 == `2effb42f3c`）成立；此刻就绪 1447 `64eadecbf5`（seat-1 核：merge-tree 0、NEW 0、9 红全 436）、1454 `9bb3c773e6`；等 1364（nvm-residual）、1443（fact-query）交回、1410（清 6 条 NEW）、1431+1409（叠/修）。**就绪到 6 起**；03:15 前只到 5 且都核过就 5 条起；850A 若交回核过可补第 6。
- **1449 五批**、**1459 三类行数**（① +90/−5 ② +502/−9 ③ +6/−3；旧补填 0 行、从未在枝上；另 −5 旧行）、**1470 范围**（整 transpose 簇；reverse_loop.h/autodiff/transpose_operator.cpp 2eff 已无 draft 词；类型词口径）已按 D-0102-26 与裁定记入相应线。
## 2027-01-02T03:12+08:00 437 收场补充（seat-1）；1439 首段交回与 1470 rule_expand 依赖裁定
- 437：`11453 cases, 14 red, 0 new, 0 new crash, 1/1 re-run timeouts green`；gpu `212/200/0/12/0`；known 20；1 条读数缺失 `modules.rules/rules.pack_on_commutative_operator_refused`（记录在案、非新红非崩溃）；tag `promotion/437`；daily-all not due（8.4h 前 <20h）；records `85ff136f17fe` 只带 d920。seat-2 02:58 手动落 records（2eff+c46ee，含 durations）被 pre-push `check-internal-lines 92575/85000` 拒 → 未推（c46ee durations +11454 行）；工具面归 DM。
- 1439 第一段（p6）：`d72c6a029b`（2 笔，底 4c4117b6f9）：`883dad4ec5` copy 动作（+395/−22；graph_txn.cpp +376/−11、graph_txn.h +16/−3、builder_rest.cpp +3/−8；join 第 4 出参 `span<uint32_t> segmentRegions`，无全图扫；each 被拒三条路补 `eraseNode(countPort)`）；`d72c6a029b` loop_to_each 迁移（+10/−142，净 −132）。合计 **+241**；草稿词 transforms 1493→1474、loop_to_each 109→90；`-Changed` 8124=8074/4/20 NEW 0；B16 四计划+each+vmap 308=296/0/12 known；guards/AST/traces 齐；R30 删项=loop_to_each −142；树净。**未达 D-0102-17"这一步净减"**→报 DM，默认按"动作先行段"进批二十六、净减挂后续段；loop_to_each 余下 90 处需"copy 到区域"新形（语义级）→按 D-0101-66 三报 DM 等裁，裁前保留；join 出参形接受；p6 续做 first_with_as_param → rule_expand/reinterp_walk/branch_walk/node_order/split.h/tail_loop。
- **1470 跨簇依赖默认**：1470 不迁 `rule_expand`（1439 S 的）；`expandRuleByName(GraphDraftGroup&)` 三处调用（transpose/walkmachinery.cpp:334,1169、members/oper.cpp:276）与 closure_expand 的 `DraftGraphCloneResult`/`cloneRuntimeGraphIntoDraft`（算 draft 词）为临时例外，交回逐条列残留等 1439 session 版/copy；1439 落点后换底换掉。不选"1470 连 rule_expand 迁"。
- 批二十六候选 7 条：1447 `64eadecbf5`、1454 `9bb3c773e6`、1439 首段 `d72c6a029b` 已就绪；1364 `ab25bf539f`、1443 `e2fbe2000d`、1410 `3a3ae8d8c5`、1431 `cee76d8572` 在动；850 `ca0b3f6185` 未交回。门槛 ≥5 已核即起，最晚 03:20。
## 2027-01-02T03:18+08:00 D-0102-27/28/30 执行；批二十六起（2 条）；X 锁到 0c485ffa81；p6 Q3=否
- **批二十六已起**（seat-2，03:09，基 4cac000904）：**只 1447 `64eadecbf5` + 1454 `9bb3c773e6` 两条**（D-0102-28"就绪几条起几条"）；1439 按住（Q3=否）；在跑未进：1443（37284d8fd2）、1431（0d8991a4b5）、1364（ab25bf539f；03:08 named 37/0）、850（0496b52375）、1410（8fc5ab57d1；named 5/5、B 5 红）→ 下批；1450 `49f52d79ac` -Changed 11114/11/57 NEW 0（03:06）可排批二十七。
- **D-0102-28**：daily-all `not due`（`[daily-all] not due: the newest daily-all record 2027-01-01-daily-all-46ada71aec.record.json was measured 8.4 h ago (< 20 h)`、exit 0）→ 没跑；1474 照默认；1441 卡 done 改"GRU、LeNet 两检查整体绿（谁补最后一段写清）"。
- **D-0102-27**：开 **C-1216-1475**（defects：rodinia_hotspot_recurrence 12-31/01-01 daily-all profile 段红、无卡），排 reds-448 850A 交回后先查。
- **D-0102-30**：p6 Q3=否（NodeCopier 与 draft_clone 两份函数）→ 1439 第一段按住；p6 抽 kernel 内部件 `frozen_node_copy.h/.cpp`（唯一入口 `frozenNodeCopyInit`）合一份、补 `inlineOf/callSite/inlineName`、追加提交报新 sha；395 行拆分=节点 239/区域 72/骨架 39/includes 5/端口清理 18/join 3（+graph_txn.h +16/−3、builder_rest +3/−8）；loop_to_each 第二段照改法（新版本→each→循环体 copy→replace）；first_with_as_param 零词（session+edit() 桥 1 处）。缺口清单（declare 无 nameComesFromSource、图签名/端口分类/捕获名/改自身调用目标/申报事实/规则引用无动作）已报 DM，裁前走桥。
- **1441**：check_lenet PassEffectOrder 首红 = **`0c485ffa81`**（366da7fe78 并 1154+1330；9bf191c9e7、0b7acfe158 绿）；批内嫌疑 {4572226f33, dca15f2579, eb7f095d7e, ee2033109e} 或与 6e3d9f4c0f 交互；grad-slow 正测 eb7f095d7e（1154 线尖）；5891201762 仍 edge-invariant 跃迁；结果并入 1441/1385 归因。
- **docs 已推**：integration 4cac000904 → 7139cea54e（11 笔，仅 docs/internal；moved 9364→9364）。主检出已 ff 到 develop 2effb42f3c。
## 2027-01-02T03:26+08:00 1450 交回；frontend-dedup 第二席补上（exec-unify→1348）；p6 合一份 copy 落枝
- **1450 交回（exec-unify）**：`49f52d79ac`（4 笔，底 225af3a1c4），merge-tree vs `7139cea54e` rc=0；`-Changed` run `20270102_022450_37460_xgf1`：11202=11114/11/57，11 红全 436 旧、**NEW 0**；点名 13 条×4 后端 PASS；AST 6861/0 stale；guards 0/0/0/0；R29 无既有期望改（19 文件纯新增）；R30 三条实说（RuleNodeSite::oper 无读者、packSiteHeadOf let 跟进无例能到、旧快照未动）；src 对 225af 28 文件 +1385/−248（净 +1137）；树净；未做=区域匹配/搬抄/效应（卡外）→ 批二十七候选。
- **frontend-dedup 停 2h18m 处理**：exec-unify 1450 交回后转 **C-1216-1348**（1279 五笔在 1406 落点后重放+修复；B16 四后端绿、nested slow 6 例、点名求导全计划；自绑 dev/1348、树 wait-fallback 复用）；kernel-tidy ② 交回后回 frontend-dedup 接 1463/1432（1432 仍等 1409）。
- **p6 合一份 copy 落枝**（未推，等 `-Changed`）：`74a9ca2300a`（+223/−276 净 −53：新 `frozen_node_copy.h/.cpp`，`frozen::nodeInit/SlotCopy/nodePayload`，`cloneRuntimeGraphIntoDraft`/`NodeCopier`/`GraphDraft::ensureDraftNode` 三处共用，补 `inlineOf/callSite/inlineName`）；`ec3f7bd48d9`（+38/−58 净 −20：first_with_as_param 改 `GraphBuildSession`，草稿词 28→0、edit() 桥 1 处）；`3f69701f36f`（−3 删未用 include）。transforms `\bdraft\b` 1474→1446、GraphDraft 101；跑 `-Changed`（基 4c4117b6f9），绿后做 loop_to_each 第二段（净减）。
## 2027-01-02T03:44+08:00 批二十六落（262b8b1828）；docs 推 59aeac10fbc；1450 补笔完（55c8d4a3e8）；X M1 红
- **批二十六落点 `262b8b1828`**（03:24:47，exit 0）：1447 `64eadecbf5` + 1454 `9bb3c773e6`；p1 `7139cea54e` + p2 `24ecff07f9bf`(1454)；链 a2a5e70134(1447)；规则 15 双位核过。build 1 趟 170.5 s、总 1041.2 s、regen 96.2 s；guards 0 above（internal-files 296/300、internal-lines 81121/85000）；moved 9364→9369（+5）。首推被 non-fast-forward 拒（docs 7139 在编时到达）→自动重合并、跳 build/只重跑 doc-links 推成。
- **docs 推 `59aeac10fbc`**（262b→59ae，5 笔仅内部记录，moved 9369→9369，traces 0）。
- **1450 补笔（D-0102-32，exec-unify）**：`55c8d4a3e8`（第 5 笔 −35 行）：`RuleNodeSite::oper` 两端删净、`packSiteHeadOf` let 跟进段删（−25）；净 +1102（28 文件 +1350/−248）：AST/前端检查 +867、格式 +63、GIR 建图 +55、引擎匹配/规则求解 +45、诊断 +72；三处处理：深包 path 走到底+运行端按 packSiteDepth 建/不可读不给实例；site 只在包摊开时按路径深度建；七字段/11 参收成 `RulePackSite`（rule_index.h:65）。点名 rules.plan+parse/rules.plan ×4 后端 228=225/0/3 skip 绿（不重跑 -Changed 为 DM 特许，旧读数保留）；merge-tree vs 262b rc=0 → 批二十七就绪。
- **批二十七**：1450 `55c8d4a3e8` + 等 p6 的 1439 绿（三笔 74a9ca2300a/ec3f7bd48d9/3f69701f36f 正在 -Changed）→ 2 条起；1459 换底读数为到即并；1364/1443/1470/1431+1409/1410 并入；850/1367 清红前不排。
- **X**：M1=`35f10e93fc`(9bf1+1154 线尖) 红 → 红=6e3d9f4c0f×1154-after-0b7a 交互；缩到 {4572226f33, dca15f2579, eb7f095d7e}，正测 MB=9bf1+dca1。
- **1470**：整簇已迁 `d5868739b0`；守门按捕获端口 `sourceWith.size()<captureCount || withCount != sourceWith.size()-captureCount`；`withPortOf` 只映射前 withCount 个；点名 = rules_quant/vjp_loop + B16 四份 + transforms 计划 ×4 后端。
## 2027-01-02T03:58+08:00 1348 实为"现尖验读"（1279 五笔+fix 已随 1406 落）；p6 run153 红先在己枝二分（先摘 74a9）；X 缩到 {45722, dca1}
- **1348（exec-unify 查证，我核过）**：`e29b25c61a`（1279 五笔）+ `b80a90f19e`（fix）已是现尖祖先，且为 1406 落点 `c62679b5f1` 第二父 `fe5f1e19e7` 的头两笔 → 1279 五笔+fix 已随 1406 落；**1348 不重交**，改为现尖验读（B16 四计划四后端绿、two_loops×2 旧红、nested slow 6 例四后端绿、D-151① 点名）：绿则无新提交交回→关 1348 与 1406（1406 done 挂着"1348 重放后 B16 绿"）；红则修。已起 feat/transforms+modules.autodiff 6 计划。
- **p6 run153 异常**（5 笔，3378 条时 96 fail/33 SIGSEGV 于 `OptimizeRewritePass::apply→inlineCallInOrder→inlineCallableInDraft`；`A payload names graph 329466792 of 11 in the reference table`；`impl.grad.body.library` NodeVM 崩）：run149（仅 copy+loop_to_each 首段 2 笔、基 4c4117b6f9）NEW 0 全绿。答复：批二十六 262b **没有测试读数**（只编译+guards；437 在 2eff 是上一趟全绿）；run153 **不是批 26+己枝**（-Changed 基=merge-base(HEAD, origin/integration)=4c4117b6f9，量的是己枝 5 笔；`_promotion` 父名是宿主缓存标签）；让 p6 先在己枝二分**先摘 74a9**（payload 图引用未按目标图重映射/ensureDraftNode 新路丢图表关联，SIGSEGV 在 inline 造节点）；loop_to_each 第二段暂不提交进此枝。
- **X**：MB（9bf1+dca1）红 → 罪在 {4572226f33, dca15f2579}；正测 MA=9bf1+45722（红→4572226f33 首红；绿→dca15f2579）。
## 2027-01-02T04:05+08:00 D-0102-33 开 1476（1447 两处收尾，tools-cleanup 暂停 1449 先做）；1447/1454 卡关；p6 根因=span 悬空（aa5fc419ae4）；1466 交回
- **D-0102-33（defects）**：批二十六 1447 两处收尾 → 新卡 **C-1216-1476**（defects，tools-cleanup 暂停 1449 先做；438 晋级前要在）：① `ruleSetValue` key 去上下文流水号、恢复原 keyOf（身份只由规则集定），表仍归 Context、查表由调用者传 Context（builder_type/overload_resolver/type_checker/builder_call），Match 求值下传、不从字符串反解，删 `matchTables`/`Context::instanceSerial`/`ruleSetNamesOf` 跳前缀；例：同进程两上下文编同一 Match 模块落盘字节逐一相同、第二上下文命中缓存；② `fact.cpp sameFamily` 按登记时记的组编号比（不再每次 `groupOf` 全表扫），量 match/rewrite 点名计划改前后耗时报两数；不改现有期望；净行数（①净减）。
- **1447、1454 卡已关**（落 262b8b1828）；1447 两处转 1476。
- **p6 run153 根因**：`DraftNodeInit::payload` 是 `std::span<const std::byte>`（视图），`frozen::nodeInit` 按值收 `vector<byte>` 再 move 进返回 init → span 悬空（带 payload 节点 Func/Bind/Loop/Pick/Oper/Call 都拿栈残字节：`A payload names graph 329466792…`、Loop 坏 payload、inline 造节点 SIGSEGV）；空 payload 节点不受影响故 run149 绿。修 **`aa5fc419ae4`**（改收 `std::span`、调用方保活，+10/−12，3 文件）；run154 重跑 -Changed 在飞；seg2 loop_to_each patch 存 `D:\Temp\c1341\seg2_loop_to_each.patch`（615+/319−）等 run154 绿后落回枝上提交并重取读数。
- **1466 交回（pack-params）**：`3b635eaaee`（底 2a181974a2、2 笔）：块属性随活走（AtomicWork/ChainTask::atomicHeld/BytecodeHandoff::enclosingAtomicHeld/EachScope::onBegin 按块拒拆轮/inline range join 前 releaseAtomic）；原子计划前 46=27/4/15（4 例 60s 超时）→ 后 46=31/0/15；P=1 前后均绿；四后端 nvm/fvm/jit/prl P=1 绿、prl P=2 按名 `AtomicNested`；新例 atomic_nested_offered_chain/atomic_inner_repetition；R29 三条（prl.cn.md 不变量 11、atomic.plan cores/--threads、onnx.plan verify normalized.stdout）；guards/traces/AST 齐。**还差**：换底到 59ae + `-Changed -ChangedBase 7b6d9a78aa`（release 四后端、ast-hashes/process-traces）。下一张：1452 → 1392；1465 等工作站批准。
- **批二十七**：1450 `55c8d4a3e8` 就绪；1439 等 run154 绿；1459 换底 `76aa56ac29` 等读数；1476/1466 读数到即排。
## 2027-01-02T04:30+08:00 D-0102-36/37：1473 加普通函数例；850A 照 slot-ownership 修、先回静态核对两数、落地分两笔；1364 先查是否真走冷编
- **D-0102-36（architecture）**：1441 归因止；45722 保留不收（链上接的必须是语句，"站在链位"不等于"是语句"，判法对；与 5891 一样只让 1301 丢掉的摘要露出来），不另开卡。**1473 加一例**：被内联函数体最后的值=有写效应调用（值经 GATE 交出），内联后仍在语句链上、前后两写顺序不变、四后端同结果；**不依赖泛型实例名，普通函数也要成立**；普通函数已红即报 DM（45722 自身缺口）。验收三项；**1473 给优先**（挡两个基准、1385、下一版）。1474-first 同意。
- **D-0102-37（refcount-default）**：850A 不做半交、守卫不放宽，同意；"跳过区该不该有行"照 **slot-ownership.cn.md 第 4/5/9 节**：行属于走过的路不属于位置；JOIN 交付从臂尾直接跳到 JOIN 后是真实走过出边，臂尾移动/交还写在这条边、行走器跳前执行（非发行非补跑；pos16 把臂尾与 JOIN 挤一处、跳过时一起丢）；未选臂不许执行、与行表无关，先 437 同例复核（已有=旧缺陷与 1438 归、没有=必修）；先对 65 条涉及图跑 §9 静态核对，报**静态不过/静态过运行时拒两个数**（前者改生成器、后者改行走器）；**落地分两笔**：① 行表生成+静态核对先单独落（执行仍走现路、行为不变、全图静态 0 错），② 四后端切新表第二笔；第一笔绿就交不等 65 清完，做不到说明卡哪。macro 崩溃必修；1364 新红先查命中是否真走冷编，是则修实现不改期望。
- 850 现况：换底 68ab 最终树（drop 守卫已撤）`-Changed` 65 FAIL 仍在跑（①空槽拒多数 ②值错/漏输出 ③仅 jit 值错 ④macro SIGSEGV ⑤failed_depth exit1→0）；68ab 与 2eff 的 src 一致 → 全枝引入。最小例 `match Tree` 嵌套 `[...g(l)]`：JOIN begin 命中 deliveringJoinAt → tillPos=join->position+1 直接 continue 跳过 pos16（arm tail+JOIN 行）。1364：`-Changed` 12 红中 1 新红 `compile.module_key_same_name/same_name_keys.cold_and_warm`（436 pass）→ 先查暖命中是否走 `cache.badrecord` 冷编。
## 2027-01-02T04:04+08:00 docs 落 d52ba2118c7；批二十七起（1450+1466，1439 撤）；1348/1406 关；1475 派 exec-unify；1470 读数；850A 三数
- **docs 批落 `d52ba2118c7`**（59ae→d52ba；merge p1 59ae + p2 235a94b582；moved 9369→9369；只 docs/internal）。先前 `20a819fbaf` 的 push 挂在 ssh 约 15 分钟（不杀）；另起的 `235a94b582` 直推被钩子拒（单亲提交不是合并形）；重做合并形 `d52ba2118c` 推成。C-1216-1476 卡、1348/1406 关闭随之可见。
- **批二十七起**（seat-2，尖 59ae/d52ba）：**1450 `55c8d4a3e8` + 1466 `d9787d5c36`**。**1439 第一段撤出**：p6 run154 `[NEW] 2`（`compositions.hessian_with_an_int_with`：`dq_da_of_b__first_with_as_param` capture 0=int、端口节点 1=float；`lifted_member_call.hessian_of_a_quadratic` split 拒）。根因 `GraphDraft::removeWithPort` 按位删签名的 `with` 参数，ec3f 在它之前写 `setFuncType(reinterpreted)` → 签名 with 与端口 with 错位一格；修 `77802dfc2ee`（`setFuncType` 挪到 `removeWithPort`+`setNormPorts` 之后，+5/−1）；run155 在跑。第二段（D-0102-35）四块重复并后：cpp +386/−448、h +1 → **净 −61**（并前 +4），`loop_to_each` 累计 2056→1862，草稿词 0，edit() 桥 2 处。
- **1348、1406 已关**（59ae 现尖验读）：B16 四计划+nested 336=304/0/32 known；two_loops 四后端全 PASS；nested slow 16 例 50 条全过；D-151① fast 929=909/0/20；all 1127=1094/1/32 唯一红 `benchmark_gradients_vs_torch`=1441/1385 旧慢红；AST 6850/0；guards 0；R29/30 空；1279 五笔+fix 已随 1406 落（e29b25c61a/b80a90f19e 祖先 rc=0）。**1475 派 exec-unify**（先只读：首红/报错/有无卡）。
- **850A 回 D-0102-37**：三数 **静态不过 16 / 静态过运行时拒 65 / 另 6 叠着（算行走器）**；静态类 dfs×4、loop_spread_stream_run×4、loop_array_space_spread_stream×4、stream_library.zip_takes_streams_unqualified×2、macro_constant_trees.macro_nvm、transpose_loop_condition_reads_state（旧红）；+6 用例里另一图静态类（fs.basic/fs.write_lines、stream_library.values×4）。根因=(A) 区域行走 stopPosition 停下后把图末尾行也跑（读空返回槽→52 条 slot-row-exec-empty），(B) JOIN 跳过丢臂尾簿记（未选臂顺带执行；437 已有=旧缺陷与 1438 归）；删旧 `applyRefEntriesForDeliveredValue(join.position)` 双还；生成器行表不动。第一笔"执行仍走旧路"原样落做不到（切新表已 e9438245b0 起）→ 让从 e943^ 另切一枝+生成器/静态修复单笔先落，原枝切表+行走器 (A)(B) 第二笔；切不开才 forward 两笔并报卡点。
- **1470 读数（c1b `2ddbb08935`）**：transforms.plan `-Tier all` 435=432/3/0：`transpose_loop_condition_reads_state`（436/437 旧红，现 `prelude::last skip=signature`）、`with_grad_case_study.nvm/.fvm` 60s 超时（既有 daily-all 慢超时红、non-1457；300s 下 2/2 PASS 输出逐字一致）。裁：两者均旧红不算 1470 账，不查性能、不改；等 `-Changed` 进批二十八。B16 四份+rules_quant 在跑；守门公式 `sourceWith.size()<withCount || (sourceWith.size()>withCount && sourceWith.size()!=withCount+captureCount)`，`withPortOf` 只映前 withCount 个；闭包例全绿。
- **1410（graph-fuse）**：B5 与 A2、constants.readback 过；仍卡 B 的 fold×4 + defun 两条（opt committed conflicting effects not ordered）；基 59ae，探针枝 eb68dd13a196；1441 排其后。
- **p6 第二段三样**（按函数增减、动作 vs 共用函数、两处改写是否重复）待其发来转 DM。
## 2027-01-02T05:55+08:00 批二十七 FAIL（diagnostics-catalog 缺 cores，1466 的 ${cores} 撞工具缺口；1450 无责）；一行修 Tools 快车道 d0f60279cf；批二十七改单 1450 重起；1439 runtimeFlags 回句与 seg2 落点；1475 只读报告
- **批二十七 FAIL**（seat-2，run 04:07，exit 2，1179.9 s，build 212.2 s 成功，未推、尖未动）：`diagnostics-catalog --verify-doc` 崩 `unknown variable cores`（`scripts/diagnostics-catalog.mjs:1164` `exampleFor` 用 `scopeFor(null,{casePath,tmp})` 展开示例 args，scope 无 `cores`）；1466 新例 `atomic.nested_through_a_function_value_faults` 用 `args=["--threads","${cores}",…]` + `cores=2`；`${cores}` 是 `docs/test-plans.md:641-643` 有据写法，`run-tests.mjs:3784` 自己支持（`cores: String(test.cores ?? 1)`）。**1450 无责**。修：`exampleFor` 一行 `scope = { ...scopeFor(null,{casePath:rel,tmp:'tmp'}), cores: String(best.test.cores ?? 1) }`（与 runner 同口径）；现尖 `--check`/`--verify-doc` 0；docs 快车道 `d0f60279cf`（p1 d52ba2118c + p2 7191def9dc，只 docs/internal/scripts，moved 检查过）。1466 不改测试，换底到含工具修的尖进批二十八。**批二十七改单 1450 `55c8d4a3e8` 重起**（seat-2 按令）。
- **1439**：`At::standsFor`（`8aab6078a6`：内核 graph_txn + 11 构造动作 + `editing.cn.md` §2"顶替谁就取谁的出处、标签、许可、运行标记；replace 不搬"）；共用件 `src/stdlib/transforms/round_copy.h`（`ba6a3ce85b`：`coneOrdered`/`copyRound`/`eraseWhenUnread`，`loopSpaceOf` 留 loop_to_each.cpp）；rebased d52ba；run156 -Changed 在跑。净行：loop_to_each.cpp 2056→1790（−266）、h +1、round_copy.h +128 → 本卡 transforms 净 −137（seg2 一笔 −5）；与 1470 +123 合计 −14；`fill` 4 行三件套仍 places 桥（残余），`edit()` 3→2。
- **runtimeFlags 回句**（p6）：两位：① `StaticCall=1<<0`（FUNC/CALL；`static f(...)` 前端 set/clear builder_helpers.h；读 opt/rules.cpp ×2；writings_match 代传）；② `TerminalRecord=1<<1`（只 LOOP/EACH；唯一写者 `markTerminalRecord`，jvp.cpp 终值记录 + 测试；读 loop/exec_plan/graph/function_emitter/split×2/split_loop_cut×2）。均不能从种类/内容推出 → 随 standsFor 搬，loop→EACH 的 TerminalRecord 跟着走。
- **1475 只读（pack-params）**：12-31、01-01 profile 两次逐字节同：`AssertionError: 3x7 steps=2: transfers (21, 608, 84) != (12, 348, 84)`（值全 PASS；每多一轮 h2d +260 B、transfers +9 = 9 个 stencil 输入重传）；profile-only（`skip_unless=[…,"--profile"]`），436/437/59ae 无 profile 行、无更早基线；12-29 前编译红（1140），12-29 后 1150 提升仍红 → 不能从记录归某笔；期望不改（targets/gpu/values.cn.md §4 + README）；疑 1150 提升对 hotspot 形状不覆盖（H1/H2）；建议只读两探 + GPU gir 看 9 upload 落点 → 若确认缺口修 `region_outline.cpp` + 加 profile 慢例；次序 1452→1392→1475。
- **1471 车道**：d10a=rule-engine-b 正忙 1431 → 定 **stream-s3-fuse 在 1459 交回后接 1471**（body-port 族先）；reds-448 交 24 图可机读清单 + body-port 位置/修法由我转交。