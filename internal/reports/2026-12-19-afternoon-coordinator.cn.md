# 2026-12-19 下午协调者报点（北京时间 20:15 补落笔；覆盖 02:00 之后的这一段：会话中断 17.5 h 与复工）

上一页是 02:00 落笔的 `2026-12-19-early-coordinator.cn.md`。本页覆盖 12-19 02:00 之后：**协调者会话在 01:50–02:00 之间整段退出（`D-1219-9`/`D-1219-10`：上一会话 12-18 17:45 伦敦额度用光后每轮报错；`D-1219-8` 记轮次 945–948 每轮十几秒 error、子代理一个接一个 failed）** → 0 条车道、0 个后台 run、合并与晋级停摆约 17.5 h → **19:3x 新会话接任**（`oversight_claim`；`D-1219-9`/`D-1219-10`/`D-1219-11` ack taken）→ **重起 2 个合并位 + 6 条车道**（从枝尖续做、不重做）→ **293 晋级**（`20261219-114116-148403e6`，起尖 `148403e6a5`，对 292 红表，`--publish`）：**`[done] new crash`、未发布**（`loop_gradient.for_while.fvm` 292 是 `exit 1`、293 变 SIGABRT；新红 0、消失 2、unread 1、known 5）→ **新崩开卡 `C-1216-231` 交 lane-fmt 修**（fvm 故障路径）→ **工具批落 `4add637d81`**（fsh-dev 尖 `cb026d53df`，含 `D-1219-11` 两件元层；builds 0）→ 文档批（本页）→ **批 4**（229 修、230、static-call、T4 C1/C2、cmc-readback-c；A 待 guard 修 + 末次重读）。

**core 总行数（`node scripts/code-size.mjs`，`148403e6a5` 尖，20:0x）：core 344.0k 代码行（目标 120–150k）；12-11 310.5k ⇒ 本周 +33.5k（01:18 尖 `22ee20b06e` 时 344.3k；批 3 落 −0.3k）。**

## 一、位置（20:15 落笔时）

```
develop        `31794d669b`（292 已发布；293 未发布，develop 未动）
integration    `4add637d81`（工具批落点；第一父 `148403e6a5`，第二父 fsh-dev `cb026d53df`）；本页文档批随后
293            19:41:16 起，job `20261219-114116-148403e6`，tip `148403e6a5`，`--publish`；判 `[done] new crash`；未发布、记录未落；红表仍 292
工具批         `4add637d81`（20:0x；only fsh-dev@`cb026d53df`；builds 0，EXIT=0、208.9 s；6 文件 +72/−15；尖上 `_raised` 有 ruling `D-1219-11`，`check-operator-uri-literals` 143）
新崩           `C-1216-231`：`loop_gradient.for_while.fvm` SIGABRT（fvm `callBorrowed` `pcs != nullptr`，gotovm.cpp:895）；lane-fmt，树 `fault-propagation`，枝 `lane/release-0-3-0-loop-fault-crash`
queue          文档批（本页）→ 批 4（facts-inspect@`a01901e530`、oversight-removed@`ae277eb3f9`、static-call-expansion@`135c636eb8`、module-cache-t4-builders@`f272df3529`、cmc-readback-c@`6d7c171080`、rule-engine-step3-a（guard 修 + 末次重读后））
在跑            221 第 5 次（末次）全树 + B4；222 >16 小枝；231 修；FE-5（lane-rule-engine-b，树 `fe-name-table`，枝 `lane/release-0-3-0-fe-whole-program`）；5 探针+已知崩（lane-loop-delivery，树 `fe-snapshot`，枝 `lane/release-0-3-0-fe-probes`）；FE-2 等 lane-fmt 修完 231
座位树          seat-1 @`4add637d81`（clean/detached）；seat-2 备批 4 预检（不推）；docs 本页提交前 @`148403e6a5` + 未提交改动
工作树池        `fault-propagation`→231；`fe-snapshot`→FE 探针；`fe-name-table`→FE-5；`ref-rows` 已还（free）；`arity-limit`→222
```

## 二、停摆（02:00–19:3x）

- 02:00 报点未落（`2026-12-19-early-coordinator.cn.md` 当时 §八 待填，本会话补齐并随本批补推）；批 4 未起；协调者会话在 01:50–02:00 之间退出，插件提醒此后 17 h 无人读（`merge-stalled`/`promotion-due`/`D-1219-9` 未回执，直到新会话 ack）。
- 期间**没有**新的车道、合并、晋级：`origin/integration` 停在 `148403e6a5`、`origin/develop` 停在 `31794d669b`、`origin/fsh-dev` 在 `c6c4ea9177`（其后 12-19 11:36 UTC 负责人推了 `43c71c16bc`/`7ddea6ab38`/`cb026d53df`）。
- 树与枝完好：各车道枝尖、树内工作区、`D:\Temp` 日志与交回物都在；07:00 之前 `ref-rows`/`rule-engine-step3` 的陈旧提醒是插件对旧枝的重复提醒，不是新事故。

## 三、复工（19:3x 起）

- **接任**：`oversight_claim`（session `session-b8244b2f-ca85-4ed5-be6e-676e7c1b69a0`）；`D-1219-9`、`D-1219-10`、`D-1219-11` 均 `oversight_ack` `taken`。**停摆原因**：上一会话 12-18 17:45 伦敦额度用光后轮次每轮 error，插件又取消了等着的子代理（`fsh-dev` `c6c4ea9177` 修 `wait_agent` 取消两处；`D-1219-11` 再给 15 分钟 `turnDeliverMinutes`），本会话是额度恢复后的新会话。
- **重起（8 个 teammate，全部从枝尖/座位树续做，不重做）**：合并位 1（`merge-seat-1`：293 晋级→工具批→批 4）、合并位 2（`merge-seat-2`：ref-rows 零内容枝清理 + 批 4 预检）、`lane-kernel-tidy`（C-1216-223(b)，第 5 次/末次 Release）、`lane-moved-witness`（规则引擎 A）、`lane-stream-s3-fuse`（T4 C1/C2）、`lane-exec-unify`（C-1216-221 第 5 次/末次）、`lane-rule-engine-b`（C-1216-220 B 换底重读；交回后转 FE-5）、`lane-prl-each`（C-1216-222 >16 实参小枝，树 `arity-limit`，枝 `lane/release-0-3-0-call-arity` 从 `148403e6a5` 起）。另起 `lane-fmt`（C-1216-231 新崩）与 `lane-loop-delivery`（5 探针 + 已知崩进 FE 快照）。
- **293 晋级**：`20261219-114116-148403e6`（19:41:16 起，座位树 `148403e6a5` clean/detached，对 292 红表 `2026-12-19-promotion-292-reds.tsv`；seat-1 第一次起手把 `GIT_DIR` 置空致解析尖退出 2，在建 job 之前，未计失败）。**结果**：`[records] 2026-12-19-promotion-293: 9070 cases, 201 red, 0 new, 1 new crash, 0/0 re-run timeouts green`、`[done] new crash`；10m52s，host tangshan88；**未发布**（无 tag `promotion/293`，develop 仍 `31794d669b`），**记录未落** integration；vanished 2（X2 生效：`modules.tiles/compiled_region_i64_leaf_reads_back`、`modules.tiles/compiled_region_invalidation_and_ownership`）、unread 1（`gpu.block_residency/adam_three_rounds_cuda`）、absent 2（`opt.edges/commit_conflict_is_detected`、`opt.edges/stale_commit_merges_into_the_newest_snapshot`）、known 5。新崩 1 = `loop_gradient loop_gradient.for_while.fvm`（SIGABRT rc=134、1.61 s；292 表同名是 `exit 1`）。**不重跑碰运气**；按 D-1219-10 先修。
- **新崩定位（读 stderr 原文）**：先 `autodiff: the gradient of an appended array has no last element.`（原有已知红），随后 `Camel Invariant Violation: Location ../src/stdlib/std/fvm/gotovm.cpp(895) Function FastVMSchedPass::CallResult FastVMSchedPass::callBorrowed(...) Guarantee pcs != nullptr Reading The image this run executes has no places for its loops.` + `[crash backtrace] signal=SIGABRT`；NVM 仍 `exit 1`。最可能来源：批 2 的 `<10>` 故障沿依赖传播（`6b7c05c49d`/`7e9cd58fa5`）与 `C-1216-213`（`f018fac0d0`，JIT 边界故障路径），同作者 lane-fmt；批 3 的 P0（`ec552b995f`）动了 runtime/program 与 pullback.cpp，备查。开卡 `C-1216-231`，交 lane-fmt（树 `fault-propagation`，枝 `lane/release-0-3-0-loop-fault-crash`，从 `148403e6a5` 起）。
- **工具批**（D-1219-10 第 1 步 + D-1219-11）：`fsh-dev` 按**现行尖** `cb026d53df` 合（不冻在 `c6c4ea9177`）：`c6c4ea9177` 监督插件两处 + `43c71c16bc` 派工进长 turn 上下文 + `7ddea6ab38` 算子 URI 检查读 `coreOperatorUri` + `cb026d53df` baseline 133→143（`_raised` 记 ruling `D-1219-11`）。落点 `4add637d81`（第二父 `cb026d53df`，第一父 `148403e6a5`；6 文件 +72/−15；builds 0、EXIT=0、208.9 s；尖上 `check-operator-uri-literals` 143）。
- **先后**：因 293 先起（带发布晋级在跑时不动 integration），次序为「293 收尾 → 工具批（builds 0）→ 文档批 → 批 4」；工具批已落，本页随后推。

## 四、读数与交回（02:00 之后）

- **C-1216-229 修复**（`lane-prl-each`，枝 `lane/release-0-3-0-facts-inspect` @ `a01901e530`，12-19 01:36）：`kind` 键副本 + 检视按 owning store 分派；交回 17 条点名全绿 + `facts.self_check` + `the_kind_list` 金标；1 次 Release；**待批 4（先落，挡 221 换底）**。
- **C-1216-230**（`lane-misc`，枝 `lane/release-0-3-0-oversight-removed` @ `ae277eb3f9`，01:20）：`moved-entries.json` 补 removed 声明；builds 0；**待批 4**。
- **C-1216-223(b)**（`lane-kernel-tidy`，枝 `lane/release-0-3-0-static-call-expansion` @ `135c636eb8`，4 笔未动）：第 5 次 Release 读数（run `20261219_012601_32104_lrq5`，6 个点名计划 `-Tier fast -Backends all`，`-Build release -NoBuild`）：`[SUMMARY] total: 319, pass: 315, fail: 4`；4 红逐条同 292 表（`compile.static_expansion` 2 条 `comprehension_graph`/`static_tuple_function_materializes` assertion，`modules.rules` 2 条 `rules.accuracy_check_compares_error`/`rules.accuracy_library_passes_the_check`），**0 新红**；AST 另跑（run `20261219_194815_11552_c683`，同一安装 `sha256 aff3d8a4d49b`，5857 文件 0 stale，无第 6 次 Release）；guards 0/0。**已交回 → 批 4**。未决沿用 receipt §9（分支臂/循环体内已知失败留运行期代码，`armStack_` 非空不报）。
- **T4 C1/C2**（`lane-stream-s3-fuse`，枝 `lane/module-cache-t4-builders` @ `f272df3529`，3 笔，基 `31794d669b`）：最终尖点名（run `20261219_195054_45384_wngz`，8 plans / 38 entries = 13 条 C1/C2 目标条目 + `compile.module_load` 13 例 + `modules.rules_conditions` 12 例）：`[SUMMARY] total: 136, pass: 38, fail: 0, skip: 98`；RUN_EXIT=0、reds 0、AST 无 `.cml`、guards 0（5/5 Release）。整快层（父 `031a291419`，run `20261219_011432_9488_eumu`）148 红中 2 条不在 292 表（`compile.module_load/load.value_cycle_modules`、`modules.rules_conditions/rules.generic_condition_effect_at_instantiation`）由 `f272df3529` 修掉、最终尖点名转绿。**已交回 → 批 4**；C3 等落点。
- **C-1216-220**（`lane-rule-engine-b`，枝 `lane/release-0-3-0-cmc-readback-c`）：换底到 `148403e6a5` 后新尖 **`6d7c171080`**（6 笔，range-diff 1:1；`builder.h` 按 FE-1 保留 name resolver 与 B 读回声明；`graph_block.h` 仅注释，版本 2.0/3 不变）。第 4 次 Release（run `20261219_195341_54496_9nwe`，`tools.unitcache` + `compile.module_cache_readback`）：`[SUMMARY] total: 7, pass: 7, fail: 0`；对 292 表这两计划命中 0 行，**新增红 0**；guards 0；无 `.cml`；预算 4/4 用尽。**已交回 → 批 4 预检**（与 T4 同动 `builder.h`/`program.cpp`，冲突则批 5）。222 接口点：stable 描述现只有结构 tag 1–31 + NamedStruct/NamedEnum，无 label 位；222 名义标签需新增 tag + 写/读 + 读侧 intern 规则（220 不改）。
- **规则引擎 A**（`lane-moved-witness`，枝 `lane/release-0-3-0-rule-engine-step3-a` @ `1901e7738d`，叠在 `135c636eb8` 上）：01:41 run `20261219_014054_36328_dhf6` 的 provenance 是 `tip (dirty: 1 files)`（`coverage-table.json`），内容覆盖成立（amend 只把该生成物提交成 `1901e7738d`；源指纹同）；但**自查发现 guards 红 1**：`check-layer-includes` 32 vs 基线 31，新边 `src/stdlib/rewrite/module.cpp -> camel/compile/gir/static_expand.h`（A 引入，135c 没有）；1901 上也没有干净的 Release 计划读数。**裁**：A 在自枝把 `StaticBinding`/`StaticBindings`/`ruleStaticBindings`/`genericRuleInstanceBound` 声明从 `static_expand.h` 移到 `rule_templates.h`、`module.cpp` 去掉 `static_expand.h`（新提交，不 amend 1901、不改 135c）；修后跑最后 1 次 Release（A 2/2，clean 新尖、`-Backends all`、7 plans = rules.plan / rules_static_for / rules_static_loop / rules_picking / rules_calls / rules_conditions / native_declarations），红逐名对 292 表；新红 0 才交回。旧枝 `lane/release-0-3-0-rule-engine-step3` @ `aaeab34ba4`（9 笔 B 段已折入 A 单笔 `1901e7738d`）待 A 落点后 archive+删。
- **C-1216-221**（`lane-exec-unify`，枝 `lane/release-0-3-0-facts-one-store` @ `eda223352b`，B1）：B1–B4 改动都在枝上（`host_jit.cpp` 已有 `graph.h` include、`facts.cpp:446` 已改、B4 plans/断言与删旧 store 都在）；本地 clang 语法扫 35 个改动 .cpp 全过；**第 5 次（末次）已起**：Release 全树 + 同趟 B4 plans（`-Tier all`：tools.facts / tools.program_facts / modules.graph_facts，另带 tools.facts_compare），用 `148403e6a5` 脚本。229 落点后换底。
- **C-1216-222 >16 实参小枝**（`lane-prl-each`，枝 `lane/release-0-3-0-call-arity` @ `148403e6a5`，树 `arity-limit`）：19:5x 开工，3 处改动（`CallTooManyArguments` 注册进 `registry.tsv` + 重生成；`builder_call.cpp` `visitLinkNode` 在 `calleeLabel` 算完后判；新用例 `sixteen_arguments.cml`/`seventeen_arguments.cml` 挂 `compile.call_syntax`）。口径更正：**拒只落在会写 `tangentArgs` 的 Func 直调**（`nodeKindOf(targetNode)==Func && normInputs.size() > kTangentArgumentBits`）；`Call`（经函数值的调用）与 `Oper` 不拒（`callTangentArgsOf` 对非 Func 返回 0；仓里 fast `transforms.transformer_step_gradient` 是 26 实参 `Call` 且已绿）。`benchmarks/resnetbn/model.cml` 的 19 实参 `block_ds`（slow）与 `err_many_parameters_pure`（fast 300 实参）的后果在核，如实在交回写。
- **ref-rows 零内容清理**（`lane/release-0-3-0-ref-rows` @ `8beb5bc158`）：硬判据 = `ffffae7d5c` 是 integration 祖先；`merge-tree(148403e6a5, 8beb5bc158)` 树 == integration 树（零待合内容）。标签 `archive/2026-12-19-release-0-3-0-ref-rows` → `8beb5bc158`；`ref-rows` 树 `-Release`（detached @`148403e6a5`、clean）；`camel-remote-cleanup -Apply` 删本地枝（640→639），tag 保留。
- **FE 探针与已知崩**：`D:\Temp\p1-gir-milestone-probes\known-crash-matrix.md`（2 原 case + 3 最小复现 = 已知崩；2 对照保持 0；`D-1219-2`）；FE-0a 已落（枝尖 `0d1f0d612a` 在批 3 `93349d85bb`），交 lane-loop-delivery（树 `fe-snapshot`，枝 `lane/release-0-3-0-fe-probes`）把 5 探针 + 矩阵进 FE 快照（0a 内容不动）。
- **FE 进度**：FE-2 两前提已落（FE-1 在 T2 00:30；`C-1216-210` 在 F `5b73a69a32`），lane-fmt 修完 `C-1216-231` 即起（C-1216-218，计划 `D:\Temp\fe-step2-plan.md` / `fe-step2-knife1-plan.md`）；**FE-5 起**（lane-rule-engine-b，树 `fe-name-table`，枝 `lane/release-0-3-0-fe-whole-program`，从 `148403e6a5`；`D-1218-79` 次序 220 先、FE-5 后——220 已交回；先核 F 门四问再开工）。

## 五、决策者派工与回执（02:00 之后）

- `D-1219-9`（急：重起死掉的车道）— **taken**：新会话接任，重起 8 条；停摆因 = 会话本身 12-18 17:45 伦敦额度用光后每轮 error（非车道错误），插件取消等着的子代理一处已由 `fsh-dev` `c6c4ea9177` 修。
- `D-1219-10`（复工指引，替代 D-1219-9）— **taken**：工具批、293 晋级、已交回枝、重起车道均按单子执行/已执行；K/213 已在批 2、ref-rows 为零内容，两处已在本页更正；293 判 `new crash` 未发布，新崩先修（`C-1216-231`）。
- `D-1219-11`（两件元层并进工具批）— **taken**：fsh-dev 现行尖 `cb026d53df`；`turnDeliverMinutes` 与 `check-operator-uri-literals` 133→143（`_raised` ruling D-1219-11）随工具批落 `4add637d81`。

## 六、卡与未落（`internal/backlog.md` 本轮改动随本批）

- 新增：`C-1216-231`（293 新崩 `loop_gradient.for_while.fvm`，已派 lane-fmt）。
- 更新：`C-1216-229`（交回 `a01901e530` → 待批 4 优先）、`C-1216-230`（交回 `ae277eb3f9` → 待批 4）、`C-1216-223`（交回 `135c636eb8` → 待批 4）、`C-1216-221`（第 5 次/末次已起）、`C-1216-220`（换底新尖 `6d7c171080`，第 4 次 7/7 → 待批 4）、`C-1216-222`（>16 小枝已起；口径：只拒写 `tangentArgs` 的 Func 直调；B 其余等 220 落 + 名义标签）、`C-1216-212`（ref-rows 已 archive+删枝+还树；测试枝 `lane/release-0-3-0-ref-rows-tests` 仍待清）、`C-1216-218`（FE-2 前提已落、FE-5 起、探针任务起）。
- `item.toml` 的 `branches`：删 `lane/release-0-3-0-ref-rows`（已删枝、内容在 T2/批 2）；加 `lane/release-0-3-0-call-arity`、`lane/release-0-3-0-loop-fault-crash`、`lane/release-0-3-0-fe-probes`、`lane/release-0-3-0-fe-whole-program`。
- 预算：C-1216-223 5/5 用尽；T4 5/5 用尽；C-1216-220 4/4 用尽；A 1/2（剩 1 已准）；C-1216-231 ≤3（默认）；FE-5 ≤3（默认）；T4 C3 未起；其余同早报。
- 未落：293 记录未落（未发布）；批 4 未起；全部本轮交回待批 4 预检/合。

## 七、下一步（按序）

- 本页文档批推（integration 现 `4add637d81`）→ 批 4（seat-1；候选 5 条 + A 若赶到；cmc-readback-c 与 T4 撞 `builder.h`/`program.cpp` 则它落批 5）→ 批 4 落点 → 221 换底（229 落点后）并起第 5 次（末次，已在跑）。
- 231 修好 → 下趟晋级（294）可发布；修好前不重跑碰运气；每约两小时一趟照原节奏。
- 231 交回 → lane-fmt 起 FE-2 三刀（C-1216-218）；FE-5 四问核对报行；探针/已知崩交回。
- 222 >16 小枝落 → 222 名义标签（等 220 落 + tag/intern 接口；`resnetbn` 19 实参 slow 后果报决策者）。
- 收工事项照旧：CI 一轮、papers→Camel-Archive、reports 12-05 后只留 promotion records、旧临时枝与已合车道枝 archive 后删、`item.toml` 枝名清。