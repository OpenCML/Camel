# 2026-12-17 凌晨协调者报点（北京时间 02:00 落笔；覆盖 12-16 22:00 之后的这一段）

上一页是 12-16 晚间（含批 3 落点与 262 发布＝工具号 `promotion 261`，00:05）。本页从 00:10 的文档小批起，记到 02:00：**批 70 第一次原子拒收（seq 枝尖为生成物-only 提交）与重跑落点 `6790c14d70`**、**fold/seq 尖上 `linear.loops` 新崩的根因（base 活动生命周期）与 A 修**、**V3 第 3 趟失败后的拆分（V3-1 普通帧 / V3-2 活动帧）**、3a 收尾与 3b 开工、**批 71 落点 `67a80bd17fde`（A 修 / task-104 / task-90 / S3a 四条）与 263 晋级起跑**、C-1216-72/75/77/78/83/85/86 的根因与分派、拆库 S3 批 A 与清理。**页内时刻一律为北京时间**；尖以各段写下的 `ls-remote` 为准。

## 一、位置（落笔时）

```
integration 尖  67a80bd17fde7ec929ca5f4c5c3861f14b79240a（批 71 落点，01:40:13 合并提交、01:41 推；tree 7dbe00241f）
develop         b7985535b995b95a5b4c2b5c3eccd7871de24353（262 发布＝工具号 promotion 261；tag promotion/261；未动）
fsh-dev         861b0d3e23（随批 70 进尖；批 71 没再动）
```

批 71 第一父链（`M..M2` 6 笔 = 4 枝合并 + 2 笔生成物提交）：`67a80bd17f`(gen) ← `e42c0f9475` S3a ← `4e377685ca` T90 ← `2dda9ac191` T104 ← `d7c5cb5807` A 修 ← `6790c14d70`(批 70 的 M)；第二父 `d53ab0cecb`（生成物提交）。上一落点 `6790c14d70` 见 §二。

**落点公式（我 fetch 后自核）**：`ls-remote refs/heads/integration` = `67a80bd17fde7ec929ca5f4c5c3861f14b79240a`；4 条 pin `merge-base --is-ancestor` 全 rc=0：`fc8c1d58eb`（A 修）、`9cfcb7ed3d`（task-104）、`c6b71ed471`（task-90）、`0cac7da4b7`（S3a）；`cat-file -p` 第二父 `d53ab0cecb`；落点 min run（`-Build release -Kind merge -RunCamel test/cases/modules/graph_pass/typed_target.cml`，无 `-Plan`）起于 01:41:48，`20261217_014148_60348_t5oz`（当时三槽被 lane 的构建占着、等槽）；结果由 merge-seat-2 回执补报（本页 §六 记在飞）。**批 71 不改构建机运行链路 → 按铁律 10 不需要推前 min run，落点后跑；口径见 §四。**

## 二、合并队列：批 70（第一次被原子拒收与重跑落点）

- **批 70 第一次重跑**（00:41:13–00:43:47，`D:\Temp\merge-batch-70.log`，`merge-seat-1`，base `bd15634de4`、7 条）：前 6 条已合上（至 `c88e79fdd5` failure-input-gate），第 7 条 `seq-streams` 在生成步被 `noiseCommits()` 跳：枝尖 `b0ea53bc89` 是**生成物-only 提交**（`docs/stdlib-reference.md`、`docs/reference/camel-for-ai-stdlib-signatures.md`、`test/plans/feat/parse/golden/ast_hashes.txt`，全在 `scripts/generated-files.json`）。整批 atomic 拒收、`nothing was pushed`、席位复位 `bd15634de4`（「1 lane(s) of the atomic batch were not merged」）。
- **裁定**：`seq-streams` pin 源提交 `4e30155f78`（36 文件），生成物由合并位在合并树上重录；重跑名单 7 条：`lane/release-0-3-0-prl-atomic-reds fe7ac3c10b`、`rules-budget b09a7da0ac`、`by-array-count-ownership 4f7ee7808e`、`stream-hang 54604890b0`、`faulty-input-jit 21ee03a6bb`、`failure-input-gate 45ce44f5ca`、`seq-streams 4e30155f78`；日志 `D:\Temp\merge-batch-70-rerun.log`。
- **批 70 落点 `6790c14d70`**（00:47:00 起，01:07:11 合并做完并带生成物，01:10:48 推；`--atomic --base bd15634de4`）：7 条合并、0 跳过、1 次构建 **145.8 s**（21 of 63 files reach the build）、总 1210.6 s、无到达拒/无重试/未强推。
  - 生成步：`coverage-table` check exit 1 → `--tier fast` 重生成 18.5 s → check 0；host 侧重生成 `docs/stdlib-reference.md`、`docs/reference/camel-for-ai-stdlib-signatures.md`、`docs/reference/camel-for-ai.md`、`docs/reference/camel-for-ai-diagnostics.md`、`test/plans/feat/parse/golden/ast_hashes.txt`（**708.0 s**，因批改构建输入、这一趟自带 install 构建）；之后 grammar/coverage/diagnostics-catalog/pass-kernel-registry/gen-registrations/reports-index 检查全 exit 0；`the tree that is pushed carries every generated file current`；`check-plan-fields: 0 finding(s) the batch adds`。
  - 生成物合并 `6790c14d70`（parents `[83c49a279c, b55a2a6c80]`）改 4 文件：`docs/stdlib-reference.md`(99±)、`docs/reference/camel-for-ai-stdlib-signatures.md`(12±)、`test/plans/feat/parse/golden/ast_hashes.txt`(62±)、`test/selection/coverage-table.json`(1416±)。AST 实读与 seq 自带 `b0ea53bc89` 只差 7 行（其它车道 `.cml` 的哈希），两份 docs 与该尖一致（无 revert）。
  - 推送钩子读数：moved-entries `added 2 / removed 0 / moved 0`（`compile.tagged.failed_argument_consumed`、`compile.tagged.failed_argument_consumed.prl_linear`；8344→8346）；`check-process-traces-commits: 21 commit(s), 11 read, 10 merge(s) not read, 0 with traces`。
  - 守卫原文：`check-builtin-module-registrations 0/0, check-child-process-imports 0/0, check-edge-kind-layer 49/49, check-effect-facts 0/0, check-executor-factory-registrations 0/0, check-fact-kind-registrations 0/0, check-internal-files 293/300, check-internal-lines 84678/85000, check-layer-includes 22/22, check-operator-uri-literals 133/133, check-pass-call-operator-registrations 0/0, check-pass-kernel-registrations 0/0, check-prl-item-disposition 0/0, check-ruleset-module-surface 1/1`— none above the tip，none to lower。
  - 合并批不读测试：**批 70 的红集由 263 晋级整层核对**（M 上 `linear.loops` 有 A 修未落的新崩，263 等批 71 落尖后才起，见 §六）。
  - 落点最小运行（批 70 改了构建机运行链路？`fsh-dev` 的面与原 `camel-remote.ps1` 是否改动——批 70 按“推前”做的）：`-Build release -Kind merge -RunCamel test/cases/modules/graph_pass/typed_target.cml`，无 `-Plan`：`MINRUN_RC=0`、`RUN_EXIT=0`、`run.exit` 内容 `0`、`TREE_STATE=clean`×2、无 `[TREE]` 脏行、host `tangshan88`，108.8 s（build 75.7 s），日志 `D:\Temp\minrun-batch70.log`。D-1216-68 已 ack **done**。

## 三、合并队列：批 71 落点 `67a80bd17fde`（4 条，`merge-seat-2`）

- **起批与改名单**：01:14 我发 GO（5 条：A、3a、task-104、task-90、S3a）；`merge-seat-2` 起批前预检发现 **3a 会被 `noiseCommits` 跳**——`lane/rule-engine-a-right-side @ 918c5fa91a` 里 `87ee54bc6c`、`1e21b6f2f68a` 两笔只改 `test/plans/feat/parse/golden/ast_hashes.txt`（在 `scripts/generated-files.json`），到达类为 build 时“纯生成物提交”→ 整条 lane 被 skip；**不绕**（不用 `--records-branch`）。**裁 (b)**：批 71 先起 4 条（A、task-104、task-90、S3a），3a 留批 72；`lane-fmt` 把两笔 AST-only 提交并进相邻代码/用例提交：**新尖 `3b8ed2d8d7`（tree `469dab514e`，与旧尖 `918c5fa91a` 同树；5 笔：`a122c1e305` format+AST、`e483d1ca46` static call 含 AST+用例、`686fa22788` control regions、`55b2a64b25` merge returned constants 含 AST、`3b8ed2d8d7` CSE golden `.dot`）**；3b 枝 reset 到新尖，后续 AST 改动并进相邻提交。
- **C5/C6a 挪批 72**：C6a（`2eb6a2f55a`）的 4 条 `each.over_a_stream_one_round_a_pull.*` 红不在 262 表也不在 daily-all、属 C-1216-81，要与 task-111 同批进尖才不会成新红；task-111 01:35 前未出绿（build 槽排队），两者一起批 72。
- **批 71 实况**（`D:\Temp\batch-71-0119.log`）：4 条全 clean 合上：A `d7c5cb5807` → T104 `2dda9ac191` → T90 `4e377685ca` → S3a `e42c0f9475`；build `1005.6 s`（28 of 44 files reach the build；当时构建机负载 ~54，另有 5 趟 lane 构建在跑）；`coverage-table --tier fast` 重生成 8.5 s；host 侧重生成 85.3 s（`docs/stdlib-reference.md` 等四文档列名但最终未改 → 无 docs/reference 变化）；guards 全 0 above（`check-internal-files 293/300`、`check-internal-lines 84678/85000`）；`pushed 67a80bd17fde7ec929ca5f4c5c3861f14b79240a to integration`；座位 porcelain 0。
- **M..M2 面**：45 文件 +1816/−1023；生成物只 `test/plans/feat/parse/golden/ast_hashes.txt`（7±）与 `test/selection/coverage-table.json`（1665±）；生成物提交两笔（`d53ab0cecb`、`67a80bd17f`）。
- **落点后 min run**：见 §一（等槽，不阻塞 263 起跑；它不改推前判据）。
- **263 晋级**：接 263（工具号 **262**、tag `promotion/262`、记录 `2026-12-16-promotion-262-*`、基线 `2026-12-16-promotion-261-reds.tsv`），由 `merge-seat-1` 在“测试读批（audit-d）+ 文档批”推完后从最终尖起 `promote.mjs start --publish`；结果与记录文件见下一报点。

## 四、车道交回 / 在飞 / 新分派（落笔时）

| 事项 | 车道（树） | 枝尖 | 状态 |
|---|---|---|---|
| 3a（task-102） | lane-fmt（`rule-engine-a`） | `lane/rule-engine-a-right-side @ 3b8ed2d8d7` | **交回、已 reshape**：读数照旧（第 4 次 Release `20261217_005149_41712_b14t`：203 total / 168 pass / 5 fail / 30 skip、crashed 0、AST 5674/0 stale；5 条基线红逐名不变；golden 55→53；C++ `generic.cpp#cseDraft` `constantReplaceable`、`writings_driver.cpp#DraftWritings::rewrite` `eraseUnused`）；两笔 AST-only 提交已并入相邻提交（tree 同旧尖）。**进批 72**。 |
| 3b（task-103） | lane-fmt | `lane/release-0-3-0-rule-engine-a-3b @ 3b8ed2d8d7` | 实施中；A–F 六点照裁（见 §五）；AST 改动并进相邻提交；1 Release（记我账）、先 `-NoBuild` 试。 |
| task-104 | lane-kernel-tidy（`slimming`） | `9cfcb7ed3d` | **已落 M2**（合并 `2dda9ac191`）。 |
| task-90（乙·range facts） | lane-rule-engine-b（`rule-engine-b`） | `c6b71ed471` | **已落 M2**（合并 `4e377685ca`）。 |
| task-64（S3a `each arrived`） | lane-stream-s3-fuse | `0cac7da4b7` | **已落 M2**（合并 `e42c0f9475`）。 |
| A 修（fold 族） | lane-prl-race（`fault-activity-clear`） | `fc8c1d58eb` | **已落 M2**（合并 `d7c5cb5807`）；`linear.loops` 的 `compiled.native.fvm`/`jit_hot_threshold0` 应绿由 263 整层核。 |
| fold 家族（task-42） | lane-prl-race（`loop-pull`） | `lane/release-0-3-0-fold-family @ 75249bfc65` | **换底 M2**（预核：仅 `graph.h` 一句注释冲突——保留 S3a “五种 join” 新措辞、`reduce`→`fold`；语义解已批）；1 Release（33 项 all-tier、262/daily-all 映射全表、`-Check ast-hashes`、guards/trace/porcelain 0）；交回进批 72。 |
| task-111（C-1216-76/81） | lane-loop-delivery（`vjp-attr`） | `lane/release-0-3-0-loop-for-stream-value @ 9e9c50858c`（已换底 M） | **代码/测试/文档完成**：①无状态按体值与空间交付、②真 `LoopFilter` 区域（parser/AST/GCT/plan/FVM 标记 LTST/JIT 回落/PRL `stepLoops`/region 表/文档/4 后端用例）；**Release 首读 `20261217_011935_47832_ozj8` 自 01:19 排队等槽**（三槽被 value-v3/rule-engine-b/vjp 占着）；绿后 `-NoBuild` 跑 262 逐名；与 C5/C6a 同批进批 72。 |
| task-112（C-1216-77） | lane-prl-each | — | **complete**（0 构建、无代码）：77 不是新缺陷——`std::opt` 在 delivering-stream EACH 崩（`loop_frame.h:294/297`）是 pre-R3 recipe 捕获表缺外部值（`recipeCaptureSlots` = 参数槽+construct 输入槽，无外部值捕获）；R3 `e2f8d70a35` 的 `constructCaptureSlots`/`eachCaptureSlots`/`roundValueSlot` 已修并在 b798/M；C2/C4 枝基 `4e03038e5e` 早于 R3 才崩，`draft_inline.cpp:2420-2424` 非根因；根因页 `D:\Temp\task-112-B-root-cause.md`、读数 `D:\Temp\task-112-B-readings.txt`；旁证本地探针 `6\n6\n2`（非计划读数）。C2/C4 换底后恢复 `stream_diff.consumed_in_loop.opt` 归 task-116。 |
| task-117（C-1216-85） | lane-prl-each（`prl-atomic-reds` 树） | `lane/release-0-3-0-array-to-stream @ M` | **已派、零构建钉**：数组→流位置隐式插入缺失（`Leaf => []` 报 `BranchReturnTypeMismatch ... expected '[]', found 'int..'`；`values.cn.md:40`“数组可以进流的位置”、`join.cn.md:35` `inorder` 原例；M 上 `entersImplicitly` 不认 Array→Stream、`coerceTo` 无插入；显式 `stream::<int>([])` 可过）；先钉插入点/最小修法/撞哪些现有诊断断言，等批。 |
| task-114（C-1216-78/75） | lane-stream-type（`stream-type`） | `lane/release-0-3-0-opt-stream-effect-pins` | **78 已修、75 停手**：78= `std::opt` 内联后 `std::cxx::fold` `pruneBranch` 把 PICK 换成保留臂的值时丢了 PICK union 类型（EACH 见开流 `write unknown`）→ `generic.cpp#pruneBranch` 用 `setNodeDataType` 保/恢复 union；Release #1 `20261217_012142_58724_try7`：三程序 `resource_join_arms` rc=0/opt 前后 stdout 同/`test::resources` union、`unfold_sequence` 仍红（75）、`consumed_in_loop` rc=0（77 在含 R3 基上绿）；`feat/compile/stream` 117/107/2/8/0 crash、红仅 `stream.loop_state_consumes`、`stream.map_three_owners`（均在 262 表）、`stream.take_short_stream` 旧红转绿；`stream_diff.*` 57 pass；`splice_place` 5 pass；guards 0。**75 根因**：多 session inline（`std::opt` 跨 session 内联）把 `unfold` 的 `step` 闭包抬走后，后一 session 内联外层时 `step` 是函数值 CALL、效应未知 → `PassEffectOrder`（node 10 vs 206/242；`stream.cml:30:10`/`:31:5`）；`growth_budget=100` 一拍过、两拍红/200 过 → **属 inline 设计面（候选次序或抬升 `FnValue` 带效应）→ 停手报，不开修**；**Release #2 已批**（记我账）：把 `each_stream_components`（C4 面）+ `-Check ast-hashes,process-traces` 放进同一趟重 build（`-NoBuild` 槽被覆盖 exit 4）；交回进批 72。 |
| JOIN ①（task-82） | lane-stream-s3-fuse（`libcamel-s9`） | `lane/release-0-3-0-join-one @ 832aa42595` | **换底 M 后**（5 笔、本地 `npm run build` 干净、`stream::collect`→`collect` 跟 M）；**设计缺口**：`inorder` 原例 `Leaf => []` 撞 C-1216-85（数组→流位置插入缺），JOIN 枝不修，验收用显式 `stream::<int>([])`，把缺口写进交回/错误原文并开卡 `C-1216-85`；读数（`compile.join`、`spread_literal`、受影响 loop/each/stream、`feat/compile/stream`、`modules/stream_library`）在跑；交回进批 72。 |
| task-116（C2/C4 收尾） | lane-stream-s3-fuse | `lane/release-0-3-0-stream-fuse-driver @ beb57216cb` | **已派（JOIN 之后）**：换底到含 R3(+78) 的尖；恢复 `stream_diff.consumed_in_loop.opt`（77）与（78 落尖后）`resource_join_arms_result.opt`，**不恢复** `unfold_sequence.opt`（75）；1 Release（记我账）点名 `stream_fuse.plan.toml` 全量 + `feat/opt` 全套 + `stream_diff`；交回批 72/73。 |
| on-place（C3C4） | lane-on-place（`on-place`） | `lane/release-0-3-0-on-place-c3-c4 @ aa8c695bdb` | **换底 M 完成**（4 笔、range-diff 1!,2=,3!,4!，冲突只在生成物、按 M 解）；**已批 1 Release（记我账）**：重生成 docs/AST（`docs/reference/camel-for-ai-stdlib-signatures.md` 缺 `host: Place` 的漂移）、`-Check ast-hashes` 0 stale、`check-doc-links` 0、重跑原 20 目标 vs 262/daily-all；交回进批 72。 |
| task-106（A2–A4 尾调用） | lane-exec-unify（`camel-cpp-run`） | 换底 M | 做 A2 fvm / A3 prl / A4 cpp 蹦床；≤2 Release（记我账）；交回批 72。 |
| task-107（拆库 S3） | lane-streams（`libcamel-s2`） | `lane/release-0-3-0-libcamel-split-s3 @ 8640c343f1` | 批 A 换底 M；3 个 `.linux` 手工导出表改 `.linux.def`、header guard 0；b 构建/冒烟排队等槽（>11 min）；(c) 临时 ON 提交与两处仅 (c) 修正随后；2 Release（批 A、批 B 各一）。 |
| V3-1（task-113） | lane-oper-guard（`value-v3`） | `lane/release-0-3-0-value-repr-v3-1 @ d6e4268a15` | 五笔重放 + 两笔（`b58bc8aab0` 关 `ActiveFrameStore::acquire` 的 markHoldsCounts、`d6e4268a15` foreach/reduce 两条旧 marked 断言改 BIND/FUNC/结果行 + Count 条目 + `plan_refs.closure_holder` 先滤 `PLAN_REF_ENTRIES` 的 C-1216-79 修；未改 `frame.cpp`/`exec_plan.cpp`）。**预算实账**：`-Check ast-hashes` 触发重建算 Release #1（`BUILD_EXIT=0`、1127 s、install `d6e4268a15`、AST 只两 case stale），**不是计划读数**；那趟 `-NoBuild` Tier=all 被槽覆盖**作废**；**Release #2 正在起**（六计划 `Tier=all -Backends all`，槽在 plan 期间持有）——绿后立即 `-NoBuild -UpdateAstHashes -AstOnly` 录两 case + `-Check ast-hashes`；若真红要改再要 #3 → 停报。交回进批 72/73。 |
| task-115（C-1216-84 B） | lane-kernel-tidy（`slimming`） | 从 M2 切 `lane/release-0-3-0-activity-release-contract` | **B 已批**：`FrameActivities::releaseAll` 首行加 `empty()` 早退（不加 `hasAny` 派生位）；`FramePool::release` 回槽前调 `releaseAll(frame)`；不动 `TaskflowFramePool`/prl；不改 `pass.cpp`。1 Release（记我账）：`feat/linear` 33 计划 fast + `feat/consistency/attempt`（报 `attempt.library.jit`）；红对 262 表 `linear.*`（24 基线、0 新/0 消失）；AST/guards/trace/porcelain 0；交回进批 72/73。 |
| task-108（乙·取值范围） | lane-rule-engine-b | 从 `c6b71ed471` | 源码/用例/三条 plan 条目已写；Release #1（dirty，只作开发读数）编译 0 错、`range_values` 输出正确；3 条 range 红是 verify 脚本转义错（已改）；**新语言事实**：源 `while` 循环 `deliversStream` 恒真 → LOOP 值是 `StreamType(int)`、`(loop ...)->last` 范围必 top → 施工清单的“while 单值循环标量结果”在现语言不可达。**裁**：保留 while 标量 LOOP transfer 分支（注明无 CLI 覆盖，供 pass 建节点）、`range_widen` 改由递归参数触发同一 `joinPrevious`（`stable(n)`→[5,5]；`grows(n)`→[10,10],[9,10],[8,10],[7,10]→第 4 次 widen→all；报每次 join 序列）；提交后 Release #2 认干净读数（记我账）；旧 kind 行证法=新输出删 `core.range` 行 vs 旧期望 diff 空。交回前换底 M2。 |
| 清理 | lane-misc | — | 已合 develop 且无树的枝：**17 条已删**（A 10 条 + docs/coord 历史 7 条；`fsh-dev`/`lane-final2`/S3b 空枝/V3 物证族/C 10 条保留；逐条 `Deleted branch … (was …)` 原文）；`item.toml` 的 `branches` 已改（`loop-stream-delivery`→`lane/release-0-3-0-loop-for-stream-value`；`rule-engine`→`lane/rule-engine-a-right-side`、`lane/release-0-3-0-rule-engine-a-3b`、`lane/rule-engine-b-range-facts`）；**新派工作树盘点**（46 棵对车道/物证/占用 → 可删候选与保留，先清单后删）。 |
| task-98 / C-1216-83 | lane-misc | `lane/test-corpus-audit-d-dedup @ ef7aaba373` | task-98 保持 in_progress（清单阶段收口；批 A 迁移等 S3 落）；**C-1216-83 裁：重开、保留两笔源提交**（G6 `be17249b3a` 删重复 `answers_every_call.cml` + G1–G4 `ef7aaba373` 共享 scaled benchmark 源码；M 基重放，生成物留 M 由合并位重录，11 文件 +50/−635；`e2f8d70a35` 不含 benchmarks，现时重叠 0）→ **读批（只测试/基准）在批 71 落尖后立即合**。 |
| 旧枝 | — | — | `showcase-migration @ 7ba93b0581` 被 C5 `d2947cf770` 覆盖不补；`lane/test-corpus-audit-c-pins @ 701f942169`、`lane/rule-engine-a-engine @ 1e21b6f2f6`（reshape 后的孤儿中间提交，内容在新 3a 史里）留待批 72 后一并清。 |

## 五、卡、回执与裁定

- **`D-1216-68`：done**（批 70 落点 `6790c14d70`；证据见 §二）。
- **`D-1217-1`**（taken）：批 70 落点完成；**批 71 落点 `67a80bd17fde`（A/T104/T90/S3a 四条）**；3a 交回 reshape 后进批 72；3b 开工；task-108 照 A 开工；task-104 落；task-111 实现完成等槽读数；JOIN ① 换底 M 读数中；S3 批 A 换底。
- **`D-1217-2`**（taken）：3a 按裁定落（同型常量并、C++ `cseDraft` 改、golden 53、sync 展开继承旧调用链位）——交回读数与 5 条基线逐名不变；3b 继承。3a 两笔 AST-only 提交被 `noiseCommits` 拦后已 reshape（见 §三）。
- **`D-1217-3`**（taken）：**`if` 是每轮筛选**（假：不跑体、不交值、状态不推进、继续）不是 `while` 别名（`06_expressions.md:663`、`repetition.cn.md:12`、库 `filter`）；`while` 仍停止守卫；task-111 预算 ≤2 Release；C6a 已回退无状态形状、C6b 等 task-111；C-1216-76/81 实现归 task-111（`9e9c50858c`）。
- **fold/seq `linear.loops` 新崩**：根因=base 活动生命周期（fault 抛 `Diagnostic` 非 `std::exception`，`fastvm.cpp:1228`/`gotovm.cpp:1350`；`pass.cpp:2913-2966` 只在 `catch (std::exception)` 里 `FrameActivities::clear()`；loop 活动 `loop_frame.h:323/325` 打开、fault 绕过 `:1045` close）。**A 修已落 M2**（`fc8c1d58eb`：`pass.cpp` +7 加 `catch (const Diagnostic &) { FrameActivities::clear(); throw; }`；Release `20261217_011106_58576_f7sx` 486/460/24/2、crashed 0、无 signal、`loops.compiled.native.fvm`/`.jit_hot_threshold0` PASS、24 红=262 线性基线 24、new 0/vanished 0、AST 5663/0 stale）。**B**= `C-1216-84`：task-115 零构建核完可做（`FramePool::release` 是 nvm/fvm/jit 唯一回槽口、四 catch 全经此；`releaseAll` 无早退，每次多一次哈希查；prl 的 `TaskflowFramePool` 另一池且 `tables()` 无锁多 worker → **不动，开卡 `C-1216-86`**）→ 已批（`empty()` 早退 + `releaseAll(frame)`，1 Release）。
- **V3 拆分（`C-1216-80`）**：**V3-1 普通帧**=task-113（预算 2：`-Check ast-hashes` 的重建算 #1，#2 做认证；若 `-NoBuild` 全绿且只差 AST 记录则**不建 #2**、省一次；交回带预算实账）；**V3-2 活动帧/流**（转交/放弃/kept/copies，约 3 Release）待决策者定 0.3.0 去留。`C-1216-68` 留 V3-2。
- **新裁（C-1216-75/77/78 三条 stream/opt 效应红）**：**77** = pre-R3 recipe 捕获表缺外部值，R3 在 b798/M 已修（C2/C4 枝早于 R3 才崩）→ 恢复条目归 task-116；**78** = fold `pruneBranch` 丢 PICK union 类型 → lane-stream-type 修（1 Release + 补一趟，记我账）；**75** = 多 session inline 候选次序/抬升闭包效应表示（inline 设计面）→ **停手不修**，根因页+两候选修法交决策者裁/另立项。
- **新裁（C-1216-85/86）**：85 数组→流位置隐式插入缺失：设计有据（`values.cn.md:40`、`join.cn.md:35`）、JOIN 不修、task-117 零构建钉插入点/最小修法/撞哪些断言；86 prl `TaskflowFramePool::release` 不 `releaseAll` 且 `tables()` 无锁 → 先零构建核残留是否真发生、再定锁/线程局部，未派。
- **3b A–F（协调者裁，已报决策者；翻案只回退依赖层）**：A 泛型规则里依赖类型参数的字段用句柄（值→Node、函数→Graph），非泛型照 2.11；**度量可读 `result`（候选 RHS 的 Node，隐式字段）**（D-1216-42 口子①）。B 规则集只支持字面量、`Match<rules>` 声明保留、变量规则集带度量诊断不支持。C 缺省按 2.11 给全、score int/float、**`cost:` 名保留**。D fold：`cost=constant_bytes(result)`、`budget=constant_budget`、差异按 §7 归因；硬条件=cse 53/golden 不变差。E inline 照 2.11 例子（score=0−size(h)、cost=tagged inline?0:size(h)、budget=growth；`expandable` 的 caller/剩余预算用 cost/budget 近似、差异归因；不保留旧循环、不加 caller）。F 事实名 `foldable/recursive/tagged/size` 放 `graph` 模块，不引 `calls`/`same_const`、不依赖 range。另：`by:` 归 2.12 不做；不同规则同处撞上且无 `by:` → 点名报错；同规则多绑定不算撞上（§9 第 7 条）。
- **min run 口径收正**：铁律 10 的推前最小运行只对「改了构建机运行链路（`camel-remote.ps1`/`internal/tools/host*`/`internal/tools/host/`/`scripts/host-*`）的批」；批 71 不碰运行链路（S3a 的 `scripts/context-keywords.mjs` 不是 host 链路）→ 不需要推前跑；落点后在落点跑。我 01:1x 给 `merge-seat-2` 的“推前 min run”说宽了，已按 (i) 收正。
- **`-NoBuild`/槽位坑（报决策者，工具面）**：这一小时两次踩到“`-NoBuild` 静默读到被覆写的槽 install”——lane-oper-guard 的 `-NoBuild` Tier=all 那趟实为 `value-v3` 树（V2 行布局、provenance `built 01:35:30`、sha `998f590430eb`）→ 13 红等作废；lane-stream-type 的槽 build-1 跑完后被别的 lane 重建 → `-NoBuild` exit 4。口径：凡是行为读数必须用含本枝的 install（同趟 build+plan+`-Check` 或持有槽），`-NoBuild` 在忙时只作开发读数、按 provenance 判有效性。
- **新卡**：`C-1216-82`（拆库 S3 Windows 未验 + §6 测量机读数未就绪；`-Env` 进不了构建、env 覆盖路径未验）；`C-1216-83`（audit-d dedup 枝，已裁重开）；`C-1216-84`（`FramePool::release` 契约 `releaseAll`；A 已落、B task-115）；**`C-1216-85`**（数组→流位置隐式插入缺；task-117）；**`C-1216-86`**（prl `TaskflowFramePool::release` 不 `releaseAll` + `tables()` 无锁；未派）。
- **旧卡更新**：`C-1216-75`（inline 设计面，停手待裁）；`C-1216-77`（R3 已修，条目归 task-116）；`C-1216-78`（pruneBranch 丢 union，task-114 修）；`C-1216-76/81`→task-111（`if` 口径、≤2 Release）；`C-1216-79`→task-113（只在 V3 枝）；`C-1216-80`→V3-1/V3-2；`C-1216-72`（6 条复现，根因 only-while 增长循环流交付+夹具未迁，修在 task-95 B；262 带 6 条慢层红发布，慢层是否进晋级门待决策者/负责人）；`C-1216-73`（stream_hang 根因已钉、修在批 70 的 `54604890b0`）；`C-1210-1297` 家族现多一条 `attempt.library.jit`。
- **task-110 complete**（C-1216-72 复核，run `20261217_004445_34908_vt3r`，1 Release 记我账；6 红与 R3 逐字）。
- **已合枝清理**（lane-misc）：`origin/develop=b7985535b995`；`git branch --merged origin/develop` 实读 29 条（非 24）；删 17 条（逐条原文在 lane-misc 回执），删后 12 条（8 占树 + `fsh-dev`、`lane-final2`、S3b 空枝、`value-repr-v3`）；C 表 10 条**一条不删**（含 `array-to-stream`/`opt-stream-effect-pins` 这两条新切在 M 的作业枝，尖=M 会被 `--merged` 误列）；`C-1216-83` 结前未动 `showcase-migration`（不补）。

## 六、构建账与口径（这一段）

- **批 70 的账**：合并批 1 build 145.8 s（`merge-seat-1`）+ host 生成步 708.0 s（含 install 构建）+ 最小运行 108.8 s（build 75.7 s，合并树自己的 `camel-remote.ps1`）；无白编（第一次重跑 RC=2 没有 build 账——生成步就停了）。
- **批 71 的账**：1 build 1005.6 s（负载 ~54、并 5 趟 lane 构建在跑；28 of 44 files reach the build）+ coverage 重生成 8.5 s + host 生成 85.3 s + 落点 min run（等槽，01:41:48 起，build 秒数与结果由 merge-seat-2 补报）+ 读批（audit-d，read 类，无 build）。无白编、无到达拒。
- **Release 账**（**记协调者账**的标 *）：3a 第 4 次（3a 预算内，末次）；task-104 1 次（预算内）；task-110 1 次*；A 修 1 次*；task-108 #1（dirty 开发读数，预算内）+#2*（干净读数，待）；V3-1 #1（`-Check ast-hashes` 重建，1127 s）+ #2*（认证，在跑）；lane-stream-type 78 #1（预算内）+#2*（补 `each_stream_components`+AST/trace）；task-111 ≤2*（首读等槽）；fold 1*；on-place 1*（换底重生成）；task-115 1*；3b 1*；task-106 ≤2*；S3 批 A 2*；task-116 1*；task-108 ≤2*。
- **`-NoBuild` 被拒（exit 4，不花 Release）**：lane-oper-guard（b798 与 build-0/1/2 install 各差 21/10/20 源文件）；lane-moved-witness `frontend` 单读；lane-prl-each 复量 `attempt.library.jit`（`-NoBuild` 仍 SIGSEGV，不计 Release）；lane-stream-type（槽 build-1 被别的 lane 重建，22 源文件）；lane-rule-engine-b（本树无 `out/latest`）。
- **不跑整层**：这一时段没有整树 fast/slow 运行；点名计划见各车道交回；慢层读数只用 12-16 `daily-all` 基线（`2026-12-16-daily-all-bd548983a8-reds.tsv`，只 fvm）与 262 红表（`internal/reports/2026-12-16-promotion-261-reds.tsv`，278 行）逐名比。
- **留存**：`check-internal-lines 84678/85000`、`check-internal-files 293/300`（M2 的 guards 读数）；本批（02:00）落 backlog/事项历史/报点页（约 +150 行）→ 约 8483x/85000，**06:00 报点批前必须归档一次**（`internal/README.md`「留存」表：旧 promotion 记录/最旧报告/已完成待办行 7 天；先核工具读哪几份再动）；`item.toml` 两处 `branches` 已随批改。
- **`check-edge-kind-layer 49/49` 在 M2 的 guards 里**（0 above）；批 71 落点没有到达拒、没有重试、未强推。

## 七、落笔时在飞 / 批 72 候选

- **在飞**：263 晋级（`merge-seat-1`，在 audit-d 读批 + 文档批推完后从最终尖 `promote.mjs start --publish`，基线 262 红表）；批 71 落点 min run（等槽）；fold 换底 M2 + 1 Release；task-111 首读等槽；JOIN ① 读数；on-place 1 Release；task-106 A2–A4；S3 批 A 等槽；task-108 #2；V3-1 #2；lane-stream-type #2；task-115 B；C-1216-83 读批；task-117 零构建钉。
- **批 72 候选**（等 263 起跑/落定后排）：3a `3b8ed2d8d7`、fold 族、task-111 + C5/C6a `2eb6a2f55a`、JOIN ① `832aa42595`、on-place `aa8c695bdb`、V3-1、3b、task-106、task-115、lane-stream-type 78、task-116（C2/C4）、lane-rule-engine-b 108、S3 批 A（动 `cmake/`/`scripts/` 要编译，单独排）。**C6b 在 task-111 落尖后加**；**C5/C6a 必须与 task-111 同批**（否则 4 条 `each.over_a_stream_one_round_a_pull.*` 成新红）。
- **263 之后**：晋级约两小时一次；V3-2 待裁；`C-1216-72/73` 慢层红是否进晋级门待裁；`-NoBuild`/槽位坑与 `-Env` 进构建待决策者；工作树盘点、留存清理 → 06:00 报点。

## 八、我自己这一段的错

1. **漏排两条已交回车道**（task-90 `c6b71ed471`、task-64 S3a `0cac7da4b7`）不在批 69/70 名单——00:55 盘点未合枝才发现，已补入批 71 并报决策者。教训：每次排批前对全部已交回未合枝做 `git branch --no-merged origin/integration` 对账。
2. **批 70 pin 错 seq 尖**：直接 pin 了枝尖 `b0ea53bc89`（生成物-only 提交在源 `4e30155f78` 之上），被 `noiseCommits()` 跳、整批原子拒收、白等一轮。此后 pin 前先查“只改生成物的提交”（`scripts/generated-files.json` 面）；源提交 + 合并位重录是既定做法。
3. **00:10 docs 小批只带了 backlog 一行**：`merge-seat.md` §3 的 `ast_hashes` 更正拖到本批才落。
4. **`-Env` 进不了构建这件事，我在 00:50 批 S3 清单时没查出**（lane-streams 写代码时才发现）；当轮改口径（临时 cmake ON）并报决策者补工具。
5. **3a 的 AST-only 提交是我排批时没先查的**（与教训 2 同一类）：01:14 发出的 GO 把 `918c5fa91a` 排进批 71，起批前预检才发现两笔 AST-only 提交会触发 `noiseCommits`；虽被预检拦住、没白编，但 3a 因此改期批 72、多一次 reshape。以后对每条候选枝先跑 `scripts/generated-files.json` 面检查“纯生成物提交”。
6. **“推前 min run”说宽了**：批 71 不改构建机运行链路，不需要推前跑；我按批 70 口径对 `merge-seat-2` 说成推前，已在 §五 收正（落点后跑）。
7. **前几稿 §六 写“批 71（7 条）”**：实际 3a 改期、C5/C6a 挪批 72 → 4 条；落笔时已按实况改。

## 九、未决（等决策者 / 负责人）

- **`-NoBuild` 静默读到被覆写槽的 install + 槽位归属**（元层/工具）：两次误读（13 红作废、exit 4）→ 建议工具在 provenance 处对“树/源文件指纹变化”给硬失败或固定只在持有槽时 `-NoBuild`；等决策者。
- **`-Env` 进构建**（`camel-remote.ps1`，元层）：S3 (c) 走临时 cmake ON、env 路径未验开卡 `C-1216-82`。
- **C-1216-75（inline 多 session 候选次序/抬升闭包效应）**：设计面，停手待裁/另立项。
- **V3-2 去留**（活动帧/流；约 3 Release）；**慢层红是否进晋级门**（262 带 6 条 `mm.mem_blocks` 慢层红发布）。
- **3b A/B/E**（默认已裁、开工中；翻案回退该层）；**task-115 B**（已批 `empty()` 早退 + `releaseAll(frame)`，在跑）；**`C-1216-83`**（已裁重开）。
- **`C-1216-85`**（task-117 钉完报修法/预算）、**`C-1216-86`**（prl 池，未派）。
- 旧未决：`...` 的 range/string/开区间 spread；`C-1216-44`/upload-download 纯度；`stream-ending-value`（负责人设计事项，铁律 6 不派车道）；`C-1216-68` 留 V3-2；`internal/` 留存（约余 170 行/6 文件，06:00 前归档）；46 棵工作树盘点（lane-misc 清单）。

## 十、下一段（02:00–06:00）

1. 263 `--publish` 跑完：读 `[SUMMARY]`/新红/崩/判词行、publish 后 develop sha、记录文件；`linear.loops` 新崩应消失（A 修）；新红按卡表认领或开卡。
2. 批 72：按 §七 名单起（先 3a/fold/task-111+C5+C6a/JOIN/on-place/V3-1/3b/task-106/78/task-115/116/108，S3 批 A 单独排）；C6b 在 task-111 落尖后加。
3. 06:00 报点前：留存归档（按 `internal/README.md`）、工作树清理清单落行、`release-0-3-0`/各事项 history 补齐（含本页、C-1216-85/86、C-1216-83、清理记录）、`item.toml` 的 `branches`/stage 核对。