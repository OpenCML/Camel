# 2026-12-16 晚间协调者报点（北京时间 22:00 落笔；覆盖 10:00 之后的这一段）

上一页是 12-15 晚间。本页记 12-16 白天到落笔：批 67/68 两次到达、**晋级 259 被拒与 260 被拒（105 新红 + 13 新崩溃）**、1412 第 8 次 Release 补读、以及批 68 第一次起批被拒后的重起。**页内时刻一律为北京时间**；尖以各段写下的 `ls-remote` 为准。

## 一、位置

```
integration 尖  ec3faa1eefae17a001f0960f358fde7eaf1033f9（批 68 落点，21:11:57；其后只有文档批）
develop        1396d58a83（260 被拒，未发布；仍是晋级 259 之前的尖）
fsh-dev        ffda1f1a8b（== 批 68 基，已在落点里）
```

批 68 落点的第二父链：`8c4ef56174` Merge 1412 → `e9ac274087` Merge ⑤ → `cb206780c5` Merge facts → `c874780d0b` Merge format-tag → `01f61192f4` 生成物提交 → `ec3faa1eef` 顶层 merge。四条枝尖 `is-ancestor ec3faa1eef` 全 rc=0（我 fetch 后自核）。

## 二、合并队列：批 67、批 68（第一次被拒、重起后落）

- **批 67** 落 `ffda1f1a8b`（树 `4d7507ea…`），其后 integration 一直停在它，到 21:11:57。
- **批 68 第一次起批**（21:00:08，2 合并位之一 `merge-seat-2`）**原子拒收、nothing pushed**：`lane/release-0-3-0-value-repr-v3` 带只改 `test/selection/coverage-table.json` 的生成物-only 提交 `7cb45f2b33`；`lane/release-0-3-0-on-place-c2` 与 1/2/4/5 叠加后在 `ast_hashes.txt`/`coverage-table.json`/`moved-entries.json` 三份生成物上文本冲突（成对 `merge-tree` 干净、叠加才冲）。按“拿掉、保 1”以 **4 条同基重起**：1412 `93147cd191`、⑤ `8492ca8daa`、乙 task-59 `e4ce0168bd`、task-85 `b69dde7fbb`。
- **批 68 落点 `ec3faa1eef`**（21:01 起、**21:11:57** 止；`BATCH_EXIT=0`，pushed yes）：**173 文件 +6838/−1211**；builds 1 / 200.6 s（compile 24 of 172 files reach the build）；guards 0 above（`check-edge-kind-layer 49/49` 等）；trace 22 commits / 5 merge not read / 0 traces。
  - 生成物：coverage-table 重生成（`files 9990→10001`、`rows 2456→2457`、`casesInLayer 8480→8487`、`planFiles 577→578`、`fileRows 1043→1044`）；`moved-entries 8318→8325`（纯 added 7 条，全为 `tools.program_facts/program_facts.*`；json 本身未改）；`ast_hashes.txt` +132/−129；host 侧重生成 stdlib-reference/camel-for-ai 3 份无 diff，生成提交只 coverage-table。
  - 批次含 `e4ce0168bd`（task-59 程序级事实）与 `b69dde7fbb`（formatter namespace+stream 标签）：task-90 解锁、task-85 交回落尖。
- **被拿掉的两条按令进批 69**：V2 把 `7cb45f2b33` 压进 `878b16bc4e` 成末笔（源码+coverage 同笔；8 笔无生成物-only），落点后 rebase 并把 coverage 重算（2460 rows/10007 files/8489 cases），新尖 **`47ae8ab34b`**；C2 落点后 rebase（生成物冲突重算/取落点侧，不手拼），C3/C4 已提交（`66a2e13362`/`fdfb55a841`），C2' 再换底 C3/C4 终读。

## 三、晋级：259 被拒、260

| 晋级 | 结论 | 读数规模 |
|---|---|---|
| 258 | `new_reds 0`、`new_crashes 0` | 见当日 record |
| 259 | `new_reds 1`、`new_crashes 0` → **被拒** | `[records] 2026-12-16-promotion-259: 8465 cases, 215 red, 1 new, 0 new crash` |
| 260 | `new_reds 105`、`new_crashes 13` → **被拒（未发布）** | `[records] 2026-12-16-promotion-260: 8487 cases, 311 red, 105 new, 13 new crash, 1/5 re-run timeouts green` |

- 259 的唯一新红 `runtime.graph_draft_ledger.never_rises`：`builder_helpers.h` 新增对 `GraphDraft` 的直连未入账（① `a477c63acf` 起）；卡 **`C-1216-49`**，卡表已加行，修归 task-78（等 ⑧ B2）。260 依卡表把这条当已认领红带发（卡表数据行 1 条）。
- **260 被拒的实情**：`promote.mjs start --publish`，job `20261216-131511-ec3faa1e`，尖 `ec3faa1eef`，21:15:11 起、21:27:17 止（约 12 分钟）；`verdict = new red and new crash`，`[done] new red and new crash`；**没有一步发布**（`develop` 仍 `1396d58a83`）。**105 新红 + 13 新崩溃全部落在批 68 的 1412 批 1+2（while-stream 降级）交付面**，批 67/EC/其它枝无份。
  - 13 新崩溃 = 9 SIGSEGV + 4 SIGABRT：`loops.passes.inline.{nvm,fvm,jit}`、`attempt.library.inline_opt.prl`、`each.race_reports_the_fault_before_the_winner_not_the_lowest_round.parallel.prl`、`stdlib.array_large.inline_opt`、`stdlib.fault.index.opt`、`stdlib.fault.index_negative.opt`、`optim.training_loop_matches_native.prl`（SIGSEGV）；`var_param.hot_stages_timed_permute`、`train_step.loss.{fvm,jit}`、`stream_library.values.prl`（SIGABRT）。多与 `last` 读空流 `Index -1`、`inline`/`opt` 对新 while 图同链。
  - 105 新红归族：`benchmarks.smoke` 一批（`benchmarks.rq1.*`）；`linear.loops`（`last` 空流、`loops.fault.*`、`loops.captures.*`、`loops.compiled.native.*`、`loops.macro`）；`linear.loop_collect`（`StreamInValuePosition`）；`modules.optim` 4；`modules.stdlib_faults`/`values`；`modules.random_reference`；`vmap_rows.loop_count_from_row.{fvm,nvm}`；`regress.nested_loop_stale_read fannkuch_*`；`para.plan_counts` 2；`trans.macro`、`runtime.*` 等。
  - **卡**：`C-1216-62`（13 崩溃）、`C-1216-63`（102 新红）、`C-1216-61`（`para.plan_counts` 2）；105 新红里另 1 条 `feat.tools.cpu_report_termination/runner.timeout_records_the_cpu_of_a_busy_case` 自报 `not measured … host load 33.91 against 32 cores`，按铁律 28 报决策者、不重跑、不记卡；卡表 `2026-12-16-promotion-reds-cards.tsv` 共加 117 行；`reds.tsv` 抄进 `internal/reports/`，`record.json`/`durations.tsv` 归档 `Camel-Archive`（留存 cap 紧，见 §十；原件在 `D:\Temp\camel-gate-state\promotion\20261216-131511-ec3faa1e\reports\`）。
  - merge-seat-1 交回把 105 条归了族（流/元组流被拒 36、`last` 空流/宏 10、除零位置 8、Tensor 7、autodiff 9、prl internal error 10、其它 pass 内部错 6、崩溃签名 7、值/输出不符 17、philox 2），另点出两条不像 while-stream 的：`runner.timeout_records_the_cpu_of_a_busy_case`（见上，负载）与 `tools.facts/facts.compare_control_regions`（`FACTS_COMPARE … enclosing_diff=1`；`src/stdlib/rewrite`、facts 源码 259→260 **无改动** ⇒ 仍按 controlRegions/while-stream 面计入 `C-1216-63`，批 3 先判）。
  - **处置（默认，已通知决策者）**：不发布、不回退 1412（fix forward）；批 3（`lane-loop-delivery`）改范围**先修 13 崩 + 105 新红**（先交归族零构建清单）；261 等批 3 落点；批 69 照合。
  - **教训（我的错）**：1412 补读（67 个点名计划）报“新红 0”，被当成了整层安全；它没覆盖 `benchmarks.smoke`/`linear.loops`/`modules.*` 这些计划——整层核对的真读数只有 260 才有。
  - 261 起手条件：1412 批 3 落点 + 批 69 合完；基线 = `2026-12-16-promotion-260-reds.tsv`；260 的 105 名里除 1 条负载外都有卡（`C-1216-61/62/63`），仍红的名字不算 261 新红；13 崩若仍崩 = 新崩溃不可发布。
  - **补记 D-1216-55（22:0x，决策者口径）**：fix forward、不回退已认；① 13 崩先修、修在产出处——空流 `last`/`Index -1` 交故障值（越界故障）**不是 SIGSEGV**，4 条 SIGABRT 各自先读到不变量那行再定、不靠改测试绕；**崩溃清零即可起 261**（新红有卡即按发布闸发），不必等 105 全修；② 105 逐族判三类——把 while 当“取最后值”的测试/库迁真实空间 `for`/`fold`/`each`（不写 `->last` 兜）、诊断/形状变且符合设计的改期望并点名设计句、真实现错修实现；③ 补读教训认，并要求语义级批落批前在构建机跑一次快层整层（record only）——按铁律 27 整树快层需负责人同意、决策者号不能代替，**已回问，未获前不跑**；fold `stress/mm/gc_elder_exhaustion` 剔出已认。

## 四、1412 第 8 次 Release（补读）：`compile.rulesets` 的 `.prl` 已绿

`lane-loop-delivery` 在 1412 枝尖 `93147cd191`（基 `ffda1f1a8b`）上跑 `-Backends all -Tier all -Check ast-hashes`，67 个点名计划，run `20261216_202959_55224_o2gm`，exit 1（**补读只覆盖这 67 个点名计划，不是整层**；整层核对见 260 的 §三）：

```
[SUMMARY] total: 3873, pass: 3555, fail: 271, skip: 42, skipped by build: 40,
known failures: 4, not comparable: 1, timed out: 1, killed by a signal: 13,
re-run: 1, re-run passed: 0
```

- 构建：`transfer 423.1 s + build 35.7 s + plan 685.6 s = 1177 s`（slot 2 清空重建）；load before 10.39/12.04/14.41，after 37.66/36.15/26.42。**第 8 次 Release，超预算记协调者账**。
- **`.prl` 全绿**：`compile.rulesets` 93/93；`vmap_transform_agrees_with_row_by_row_map.prl` 7ebd fail→pass；7 个 `vmap*.prl` 全过；`failures/fail/compile.rulesets` 为空、无 SIGABRT。**但手动 `std::prl linear=true` 仍确定性 SIGABRT**（默认 `std::prl` 手动 30 次也 rc=134）——plan 条目绿与缺陷并存，根因见 §五 `C-1216-59`（task-89）。
- 259 表 0 变化（136 fail / 8 pass / 71 NIR / known 5 NIR，8 个绿仍绿）；daily-all 189 行 62→**60 fail**（`gpu.tiles/scalar_arithmetic.jit/.nvm` fail→pass；`gpu.tiles/value_gradient.nvm` 仍红=已知）；fastnew 98 行 55/43→**56 pass / 41 fail / 1 NC**（仅 vmap fail→pass、`modules.std/random.basic` fail→NC，load 50.76，不是新红）。
- 13 个 signal = 6 SIGSEGV（`loops.passes.inline.{nvm,fvm,jit}`、`simplify.{nvm,fvm,jit}`）+ 7 SIGABRT（GC `live_nvm`/`churn_nvm`/`training_400`/`training_800`、`train_step.loss.{fvm,jit}`、`stream_library.values.prl`）；`native.random_declaration_import` 超时 24000 ms。老 13 红仍 13/13；`mm.mem_blocks` 旧 13 组成是 **6** 行（`backends.{fvm,jit,nvm,prl}` + optimized + not_available_in_cpp；早先“7”是误数，已改）。
- 1412 批 3 已开工（换底到 `ec3faa1eef`，先交零构建清单）：13 slow 红（含 3 SIGSEGV）、`last/last_or`、GC/VM CALL、`mem_blocks`、`discrete_loop_state`、GC major=0、`gc_block_adopted`、benchmarks 63 等。

## 五、批 68 落点后各车道交回 / 在飞

| 事项 | 车道（树） | 枝尖 | 状态 |
|---|---|---|---|
| 1412 批 3 | lane-loop-delivery（`vjp-attr`） | 换底 `ec3faa1eef`；原清单（benchmarks 63/len 14/test-gaps 7/16 计划）已交 | **改范围（最高优先）：先修 260 的 13 新崩 + 105 新红**，先交归族零构建清单；原清单排后 |
| V2（值表示 S2-C） | lane-oper-guard（`value-v3`） | `47ae8ab34b`（8 笔） | 交回，批 69；之后开 V3（task-54） |
| C2/C3/C4（on-place） | lane-on-place（`on-place`） | C3 `66a2e13362` → C4 `fdfb55a841`；C2 `bb0f5731f8` 待换底 | rebase C2 → C3/C4 → 终读（1 Release，重名/命名计划含 gpu 三计划） |
| task-66 甲（rule-engine） | lane-fmt（`rule-engine-a`） | `ee3e14e52f`（3 笔，range-diff 全 `=`；25 files +1736/−57） | 交回，批 69；第 3/4 步等 §9 |
| task-88（stream 资源汇合） | lane-stream-type（`stream-type`） | `45e249d7b7`（`ab5a629c67` 换底） | 交回：6 计划 226 条 **216 过 10 红**（全在 259+daily-all 并集，新红 0，`frontend.ast_record_changed` 过）；批 69 |
| task-64 S3a（each arrived / format one） | lane-stream-s3-fuse（`triage-drift`） | `cb4e0d4449` + `73bcdabe36`（换底 `ec3faa1eef`；含 `fmt.cpp` 写 `arrived`、`format.each_arrived_snapshot`） | 在飞 1 次 Release；批 69 |
| task-65 C1（`graph::fuse`） | lane-streams（`libcamel-s2`） | `5ed5dfa198`（换底） | 在飞 1 次 Release（等 build slot）；批 69；shape 1 记“待 C3/task-52”（`C-1216-58`） |
| task-84（失败输入调用门） | lane-kernel-tidy（`slimming`） | `f4dbf24fb0`（换底；含新例 `failed_argument{,_tail,_via_value}.cml`） | 落点树第 4 次 Release 已批（记我账）：18/18 绿、点名 2114 条 2032 过 78 红新红 0（ffda 基读数）；批 69；`C-1216-54/55/56` |
| task-89（PRL branch merge 悬空 plan） | lane-exec-unify（`camel-cpp-run`） | `907f437e27` | 根因已到（`ExecBranch::pick` 被释放覆盖；`runtimeBranchOf` 改 `const ExecPlan&`，PRL 全传持有 plan）；1 次 Release 在跑；`C-1216-59`；批 69 |
| task-73（测试语料 D 段） | lane-misc（`exec-unify`） | `0560169c10` | rebase 冲突按裁解完；coverage 重算 2453/9996/8487；moved 8325→8325；AST 待 1 次 Release（记我账）；批 69 |
| task-86（P3 尾链/镜像） | lane-prl-each（`stream-value`） | `7bf7bbc444` | 补 Profile（2 例）+ 第 3 次补充 Release 复验 `feat/para` fast（记我账）；`para.plan_counts` 两红→`C-1216-61` |
| task-90 乙（range facts A） | lane-rule-engine-b（`rule-engine-b`） | 从 `ec3faa1eef` 切 `lane/rule-engine-b-range-facts` | 开工（A 方案）；`range` 字面量/多段 aligned → `C-1216-57` |
| task-92（C-1216-10 loop layout） | lane-moved-witness（`libcamel-s1`） | `1c8a4c9574`（基 `ec3faa1eef`） | 1 次 Release 已用（`-NoBuild`，12 点名计划）：501 条 439 过 **60 红**、3 信号；34 红在 259 表、**26 红 + 3 崩溃全在落点面**（`loops.passes.inline.*` 等），目标全绿（`paired_stream_space` 3 后端 + inspect + `constant_is_not_a_capture`）；带读数进批 69；`C-1216-10` |
| task-93（C-1216-20 `.family` 4 处） | lane-moved-witness | 只读 | 0 构建/0 改动 |
| task-94（C-1202-95 ByArrayCount） | lane-misc | 待切 `lane/release-0-3-0-by-array-count` | 等 task-73；清单已批（唯一读者、不碰 V3 区） |
| fold 家族（task-42） | lane-prl-race（`loop-pull`） | `8cc4636153`（换底） | 继续：改两处 while（`states` + `last_or`/`last`）→ 1 Release → 批 69 |
| ⑤（模块缓存装载） | — | `8492ca8daa` | **已落批 68** |
| task-87（测试语料 E 段） | lane-moved-witness | — | 完成：A=185 / B=42 / C=0 / D=62 / E=27；交回件在 `internal/reports/task87/`；B 段迁移 `C-1216-60` |

## 六、卡与回执

- `D-1216-52`（taken）：失败输入调用门（三路同门、四后端 + `prl linear=true`）→ task-84（`f4dbf24fb0`）。开卡 `C-1216-54`（门不统一）、`C-1216-55`（JIT 退解释器性能后议）、`C-1216-56`（尾调用自 `7a49675860` 2026-12-06 起漏，年龄记录）。
- `D-1216-53`（taken）：① `C-1202-95` 开为 task-94（只恢复 `planStorageReuse` 的 `ByArrayCount`，本图内唯一读者，运行期仍问 `writableInPlace()`）；② V3 口径按默认（同树/同 install 标记 vs Count + 绝对读数；不跑整层；晋级读）。
- `D-1216-54`（taken）：终值三口径（终值=stream 类型一部分、空即 `()`、tuple 每分量同规；`followed_by` 非 native、GIR 降 JOIN 开输出口）写入 task-91 清单；task-91 完成，等 JOIN ①。
- `D-1216-51`（taken）：批 67 内容接受；`'分支汇合与解不出的返回仍是开放'` 挂 `C-1216-47`；补车道。
- 新卡：`C-1216-54`（调用门三路不一致）、`C-1216-55`（JIT 退解释器性能）、`C-1216-56`（尾调用漏门年龄）、`C-1216-57`（`range` 字面量/多段 aligned 跨调用另立）、`C-1216-58`（`fuse` shape 1 待 C3/task-52、stateful+value→null）、`C-1216-59`（PRL 悬空 plan → vmap `.prl` SIGABRT）、`C-1216-60`（task-87 B 段迁移另批）、`C-1216-61`（`para.plan_counts asks_stay_flat.tiny/.large`，`StreamInValuePosition`）、`C-1216-62`（260 的 13 新崩溃）、`C-1216-63`（260 的 103 新红）。
- 旧卡更新：`C-1216-41`→task-90；`C-1216-10`→task-92；`C-1216-20`→task-93；`C-1202-95`→task-94；`C-1216-49`→260 依卡表带红发布、修仍等 B2。

## 七、构建账与口径（这一段的乱花）

- **超/补的 Release**（都记协调者账）：1412 第 8 次补读（slot 2 清空重建，1177 s）；task-66 甲 25 次 `-Build release`（早先已认超；现硬要求上机前本机 `clang++ -fsyntax-only` 先过）；task-84 第 4 次（落点树读数）；task-86 第 3 次（修后复验）+ 1 次补 Profile（编译失败那 1 次算已耗）；task-73 第 1 次（AST 重录）。
- **`-NoBuild` 被拒**（exit 4、无读数、不花 Release）在各枝都先试过：task-84/88/89/92/65/task-73/1412 补读均按“被拒 → 预批 Release / 停报”处置；没有出现 `-AllowStale`。
- **不跑整层 fast**：task-92 曾计划“Release 后 `-NoBuild` 整层 fast”，已当轮纠正为只点名计划对表，快层交 260/261。
- **build slot 2 覆盖事件**：task-88 取 slot 2 时工具报 `discarding 22 change(s)`（文件集 = task-86 的 `exec_plan.h`/`plan_regions.cpp`/`fvm/*`），核为 task-86 未提交时被暂存到槽的副本；其本地树已提交（`3b12a246cd`，换底 `ec3faa1eef`），未丢；已令 task-86 先提交脏文件（`fork_mirror.plan.toml`）再构建。
- **V3**：等 task-88/批 68 落点（已到）后从最新落点切枝；预算 Release ≤2 + Debug ≤1（Debug 仅 `probe.refleak`）；不碰 `planStorageReuse`/`ByArrayCount`（task-94 在动它）。
- **归档**：task-87 交回页与摘要（`task87-handback.md`、`task87-scope-summary.tsv`）在 `internal/reports/task87/`；原始 TSV 三份（`by-file`/`classification`/`1412-overlap`）在 `Camel-Archive\internal\reports\task87\`；task-91 施工清单与 task-66 第 2 步交回抄进 `internal/work/stream-ending-value/`、`internal/work/rule-engine/`；260 的 `reds.tsv` 在 `internal/reports/`（卡表加 118 行：`C-1216-61/62/63`）。

## 八、落笔时在飞

- 晋级 260 已收尾：**被拒（105 新红 + 13 新崩溃），未发布**（见 §三）；`merge-seat-1` 报交回后空闲，等批 3 落点再起 261。
- 车道在跑：1412 批 3 改范围（先交 118 条归族清单）、C2 换底、task-84/task-89/task-65/task-64/task-86 的构建或换底、fold 换底后施工（stress 计划已剔出）、task-90 清单、task-73 的 Release + AST、task-94 待命、task-92 已交回。
- 批 69 候选（按交回先后）：V2 `47ae8ab34b`、task-66 `ee3e14e52f`、task-88 `45e249d7b7`、task-84 `f4dbf24fb0`、task-64、task-65、task-89、task-92、task-73、task-86、fold、task-90；C2/C3C4 视交回；待 6–8 条齐且读数齐后由 `merge-seat-2` 起批。

## 九、我自己这一段的错

1. **批 68 第一次起批前没先扫生成物-only 提交与叠加冲突**：V2 的 `7cb45f2b33` 与 C2 的三份生成物冲掉一整批（21:00:08 拒收、重起多花 11 分钟）。教训：派批前先对每条枝查“只改生成物的提交”和 `merge-tree` 叠加后的生成物文本冲突。
2. **把 `origin/integration=ffda` 当成“落点快出了”的参照让 lane-fmt 误认**（它据 ffda 以为批 68 落点）：批 68 第一次被拒后 ffda 只是基；已当轮更正“落点 sha 我发你”。
3. task-92 的“Release 后 `-NoBuild` 跑整层 fast”计划违反铁律 27（整树快层替代品同样要负责人批准），当轮纠正。
4. **把 1412 补读（67 个点名计划）“新红 0”当成安全信号**：它没覆盖 `benchmarks.smoke`/`linear.loops`/`modules.*`/`vmap_rows`/`regress.*` 等计划，105 新红 + 13 新崩溃直到 260 整层核对才现形。点名计划只能证明点名的那几项，不能替代整层核对；也不该在起草报点页时把“0 新红”写得比读数强。

## 十、留存清理（本批顺带做的一次）

本批把 260 的记录与 task-87 交回件放进 `internal/` 时撞了 `check-internal-lines`：83852 → 86274（cap 85000，超 1274）。按 `internal/README.md`「留存」表处置：

- **删/归档**：`2026-12-16-promotion-257{,-reds}`（782 行；晋级记录留最近 3 次，257 是第四旧，内容在 git 历史）→ `Camel-Archive`；`2026-12-16-promotion-260.record.json`（894 行）与 `durations.tsv` 归档（`reds.tsv` 留树作下一轮比对基线；record 原件在 job 目录）；task-87 三份原始 TSV（518 行；"读数原件不进本目录"）→ `Camel-Archive\internal\reports\task87\`。合计 -2194 行。
- **跳过**：`reports/` 按日期报告最旧 12-07，14 天未到；`*-promotion-reds-cards.tsv` 旧表 12-11 起未满 14 天且只有最新一份被工具读；`work/` 下事项目录未逐项判（不在本批）；`backlog.md` 完成行 7 天线=12-09，本批未动（读取器对多行旧行的日期列识别不可靠，宁留）。
- **读数**：`internal/` 84080 行 / 292 文件（cap 85000 / 300，余 920 / 8）；`guards` 0 above baseline / 0 over cap；`reports-index --check` 过。
## 十一、批 69 第一次尝试被拒（21:57:43，生成步）与排程改动

- 21:42 起批（base `6487c91e46`，7 条：task-92/task-86/task-89/task-84/V2/task-66甲/task-88；121 文件、84 build-input）。**7 条全合上且编译过**（`build (7 merge(s)) exit 0 in 535.6 s`，build-1，中间尖 `58460b095110`），但**生成步**在宿主重录 `test/plans/feat/parse/golden/ast_hashes.txt` 时 `camel-parsecheck hashes` **SIGSEGV**（chunk 3 of 4，1.3 s 后 `exit code -11`；`refusing: a run that did not read the tree has no stale count to report`）。`merge-batch` 以 `BATCH_EXIT=2` **atomic 拒收**（`nothing was read or pushed`，尖仍 `6487c91e46`；席位复位 `ec3faa1eefae`、丢掉生成步留下的 `M test/selection/coverage-table.json`）；7 条没被拆开、没有单枝被推。宿主当时 `[load] 9.7 15.39 18.95` 偏高（如实记）。
- 归因（首判）：7 条里**只有 task-66甲 `ee3e14e52f` 动了 parse**（`parser_rule.cpp`/`builder_rule.cpp`/`rule_head.cpp`/`node_kinds.def` + 新 `rules/blocks/*.cml`）；`merge-seat-2` 查 chunk 3 崩溃文件/最小复现，确认后**拿掉 task-66甲、其余 6 条（92/86/89/84/V2/88）重跑批 69**；task-66甲 修 parser 崩（1 Release，记我账）后进批 70。
- 排程（D-1216-57→58）：**批 69 落点即单独起 261 `--publish`**（260 的 13 崩均有卡 `C-1216-62`，按铁律 11 随卡发布），**批 3 落点后起 262**；261 以 260 红表为基线（`previousPromotion` 不剔除无 record 的 260），105 红/13 崩在基线内不算新。批 70 等 262 收尾。D-1216-56 撤回“车道跑整层快层”（铁律 27），改成**语义级批单独一趟晋级**——261（批 69）与 262（批 3）即此口径。

## 十二、批 69 落点（22:18:37）与 261 起手

- **批 69 第三次重跑落点 `f7a25c39c0`**（6 条：task-92 `1c8a4c9574`、task-86 `c02a9d9ff6`、task-89 `907f437e27`、task-84 `f4dbf24fb0`、V2 `47ae8ab34b`、task-88 `45e249d7b7`；base `6487c91e46`；`build (6 merge(s)) exit 0 in 45.3 s`；生成步 `ast_hashes` 重录成功、`check-plan-fields` 过；`BATCH_EXIT=0`、`pushed yes`；6 条 tip 均 `is-ancestor`）。两次被拒的修法：① parsecheck `fmt.cpp#Formatter::visitRuleBody` 对块规则体空 Node 解引用 → task-66甲 `4fa9da5a1a`+AST `1e21b6f2f6`（run29 `-NoBuild` 5669/0 stale）；② task-86 `fork_mirror.plan.toml` 两条新 entry 漏 `kind` → `c02a9d9ff6` 两行 `kind = "behavior"`（本地 `check-plan-fields` 0 findings）。**261 于 22:20 起（基线 260 红表，读批 69）**；262 读批 3。
- **task-94（`ByArrayCount`）未落**：`lane/release-0-3-0-by-array-count@ed9478a64a` 保持失败证据；Run `20261216_220224_33796_kt30`（1 次 Release，记我账）exit 1：pass 910/fail 43/skip 471/crashed 5；`sort_rebinding.{fvm,gc_mark_sweep,segments}` 闭包数组被原地排序、`var_reference` 3 条调用方别名被改；根因是运行时 `writableInPlace()` 计数看不到调用方/闭包别名。记卡 **`C-1216-64`**（待派；改法：运行时计数/所有权覆盖实参传入与捕获，或更窄的“调用方交出所有权”编译期条件）。12 个未落枝读数不进卡表。
- 主检出 `D:\Projects\Camel` 现 9 M + 2 ??（`scripts/check-builtin-operator-trait-coverage.mjs`、`test/plans/feat/para/work_pool.plan.toml` 等，task-90 报）——**不是我们的，未动**（负责人树）。

## 十三、261 被拒（22:34）、7 新红归卡、批 3 R2 根因、车道排布

- **261 被拒**（job `20261216-142133-f7a25c39`，尖 `f7a25c39c0`，Release，`-Tier fast`，12m33s）：判词 `new red and new crash`；`[records] 2026-12-16-promotion-261: 8513 cases, 318 red, 7 new, 1 new crash, 0/5 re-run timeouts green`。**未发布**：develop 仍 `1396d58a83`，无 `promotion/261` tag、无 record 枝，job.json 无 `pushed_develop_sha`。**262 的 previous 仍取 `2026-12-16-promotion-260-reds.tsv`**（`previousPromotion` 剔除未发布记录）；7 条新红在 262 会再算新红 ⇒ **卡表 118→125 行先落尖**（随本批）。
- **7 新红（均 `[unattributed]`）**：`compile.atomic` 5 条 `.prl`（`std::prl` 内部错：`foreign resource has been disposed` / `Invalid argument` / `InvalidOperation: … Null`，`block_in_a_called_function_counts` 是 stdout `7` 期望 `8`）→ `C-1216-65`；`consistency.comprehension/each.linear_way_on_one_worker.prl`（verify 要 linear-way 行一次，实际 `graph 'main' is evaluated node by node: it has a loop`，`asked` 0 tasks）→ `C-1216-66`；`mm.writings/rules.from_functions`（编码预算 `536/680` 变 `544/688`，+8/+8）→ `C-1216-67`。**新崩 1**：`linear.loops/loops.captures.fvm`（260 为 exit 1 红、261 SIGSEGV；同 `prelude.cml:1091:24 Index -1` 先出，崩在其后；nvm/jit 同错不崩）——卡已是 `C-1216-63`，修在批 3；卡不豁免新崩，262 前须至少回 exit 类。日志 11 个用例已取 `D:\Temp\promotion-261-logs\`；报告/红表/record 只在 job 目录（未落尖；只落 record 不落表会抛错，落则一起）。
- **归因首判（merge-seat-1）**：atomic 5 首疑 V2 `9ba6835f49`（`state::Ref`→kernel RefBox、`foreign.cpp` 的 `foreign resource has been disposed`、`9948f1e3a5` give-back），次疑 task-86 `6cb9a944a1`/task-89 `89ddd2bb37`/task-84 `ff4f444b90`；`each.linear_way` 首疑 task-86 `95a5612de8`（单线程不再按 serial 分类、整图 node-by-node，计划未随改；atomic.prl 的 stderr 里仍见 `each 'main' runs the linear way`）；`rules.from_functions` 首疑 V2（值/槽表示变大，`value_size.cpp`、`draftGraphBytes`→`GCGraphBuildAccess::requiredBytes`）；`loops.captures.fvm` 首疑 task-84（fvm 失败输入门 `gotovm`/`x64_backend`/`nodevm`），次疑 V2/task-86，task-92 排后。
- **批 3 R2 根因（lane-loop-delivery 22:44 报）**：不是批 69/task-92 引入（260 的 fetched 里 `loops.captures` 四后端即 red），也不是多状态 `last` 布局（单层 2-state `last`/collect/1-state 都对）；失败例是**嵌套循环捕获外层循环状态**——`stream_recipe.cpp` 的 `constructInputSlots`/`recipeCaptureSlots` 只收 graph parameters + state/iterable，没收 `LoopView::externalInputs(false)` 的运行期捕获，内层 recipe 新帧把外层状态读成 0 → 内层 0 轮 → `last` 空数组 `prelude:1091 Index -1`（最小例：`loop acc=0,r=1 while r<=3 do (acc + ((loop j=1 while j<=r do j+1)->last), r+1)`）。修 writer/reader 同一列表；应同解 `loops.captures` 四红、261 fvm 新崩、`train_step.loss.{fvm,jit}`、`var_param.hot_stages_timed_permute`；修后 fvm 若仍 SIGSEGV 单查 task-92 `fe5e4ba8bf`。**F5 按裁 (B)**：while 写回 + delivering stream 的 state 只含声明头状态（carried var 留 cell），`while_var_round_value` 回 `[1,2,3]`。R2 ≤1 Release（记我账）+ 最终树 `-Check ast-hashes`；崩清零即报。
- **V3 帧槽口径裁 A**（`lane-oper-guard` 问）：槽持 = 计划生产者引用、不加额外 retain；正常返回“保留且零使用”的结果须转交/跳过；故障展开预取 `copies` 的泄漏记 `C-1216-68`（口径/V6），点名计划/守卫若因此红再补最小故障归还入口；B（`Frame::set` 写入即 retain）不做（计数 2 破原地/断言）。`lane-oper-guard` 已切 `lane/release-0-3-0-value-repr-v3-counts`（从 `f7a25c39c0`），先做 `packed` 去除与计数入口推广；1 Release。
- **on-place C2/C3C4 交回**：C2 `75815e376a`（父 `ec3faa1eef`）、C3C4 `b9f8084f08`（含 C2）；最终读 `20261216_223235_57152_tc44`（Release `-Tier all -Backends all`，7 计划 + `opt.screens/tiles.resident`）：375 started / **337 pass / 30 fail / 8 skip**，30 红全 baseline/GC；`public_region_pass.fvm` 转绿；`gpu.tiles` GC 类 6→8（`aggregate_outputs.fvm`/`value_gradient.fvm`/`scalar_arithmetic.fvm` 新暴露，值正确，`sizeForFree` 非槽对齐大对象，归 `C-1216-33`）；`Device<` 0、`#gpu/#cpu` 仅 `generic.h:132`；生成物 `-Generate` 5 文件已同；残项 `C-1216-44` 仍留、`upload`/`download` 仍标 effectful → `C-1216-69`。**已令先换底 `925ec3c696`（C3C4 以 C2 为祖先）再入批 70**；只动生成物则 `-NoBuild` 复核，源码冲突改了行为才 1 Release。
- **审计 B（`C-1216-60`）零构建交回**：`lane/test-corpus-audit-b-while-migration @ e969093ecf`（底 `f7a25c39c0`，树 `corpus-audit-b`），32 文件 +83/−89；42 行 = 39 改 + 3 已 target-shaped（`gc_block_adopted.cml:11/:20`、`adam_update_bits.cml:40`）；32 文件 = 30 test + 2 src（`re.cml find_all`、`str.cml cut`，库 owner 复核）；逐条去向 `D:\Temp\task95-b-disposition.md`。裁定：`each_over_stream` 保流语义写 `loop for n in stream::from_array([1,2,3])` 认可；`fusion_group_none/step` profile golden 留待 262 落点后 **+1 profile build** 重录；AST 记录落点后 `-UpdateAstHashes -AstOnly` 重录并入同一笔；等 262 落点 sha → rebase、查与 1412 批 3 的 146 文件无撞面、1 Release 点名 20 计划 + `frontend.ast_record_changed`、对 260 红表逐名比。
- **JOIN ① 零构建清单已交（`lane-stream-s3-fuse`，树 `libcamel-s9`，枝 `lane/release-0-3-0-join-one`，尖 `f7a25c39c0`）**：实测 `...` 已有 array/loop 的 spread、`SPRD`/`GCRegionExit::Spread`；缺 `each` 体 spread、流 spread 落 JOIN、无状态 `loop`+spread 流派（`deliversStream` 要求 `!stateTypes.empty()`）、JOIN 节点（10→11）与拉取段活动/最后一段 handover；② PICK 改名代码面已落（src/test 无 `BRCH`，只剩旧设计页）。卡由协调者开（`C-1216-70`）、任务板补 JOIN 任务、`task-82` 从该车道名下解除。裁定：本趟只数组+流（range/string/开区间 spread 单列报决策者）；`find`/`race` 不接 `...`；删 `ArrayLiteralSpreadNeedsJoin`、新名 `ArrayLiteralSpreadNotSequence`（新码位）；执行形状（JOIN 构造 + 段区域 + 外层跳过 + `ExecJoin` 配方 + 共享段活动 + 最后一段 handover，动 `StreamActivity`/活动槽接口）认；**现在从 f7a 开工**，262 落点后 rebase 到当时尖；1 Release 首趟（点名 `compile.join` + `spread_literal` + 受影响 loop/each/stream 条目）；docs 改动放 `docsgen/join-one` 交回。
- **车道排布（周 2 计划）**：在飞 13 条：`lane-loop-delivery`（批 3 R2）、`lane-fmt`（甲 3a 清单已认：parser `static` 调用 + `Pattern::Call`/`SideReader` + 贪心 driver 调用根，`rule-engine-a-right-side`，3a/3b 各 1 Release）、`lane-streams`（C2/C4 driver `4e03038e5e`，2 Releases）、`lane-stream-s3-fuse`（JOIN ①，1 Release 首趟）、`lane-exec-unify`（C-1202-95 重做，零构建清单先报，1 Release）、`lane-moved-witness`（审计 B，待 262 落点，1 Release + 1 profile）、`lane-kernel-tidy`（task-84 JIT，1 Release）、`lane-oper-guard`（V3，1 Release）、`lane-prl-race`（task-52 序列函数流版本，1 Release）、`lane-prl-each`（C-1216-65/66，1 Release）、`lane-misc`（C-1216-67，1 Release）、`lane-on-place`（换底，批 70）、`lane-rule-engine-b`（停，step 5 待裁）。构建账：本段批 69 三次尝试（535.6 s / 81.8 s / 45.3 s）+ 261 Release + 批 3 R1 1 次记我账；上述车道各自预算另记。
- **未决（等决策者/负责人）**：4 条 prl 归因待车道拍死；`...` 的 range/string/开区间范围；§9 项 1、8 裁定；`C-1216-44`/upload-download 纯度；`C-1216-68` 缺口是否接受记 V6。
