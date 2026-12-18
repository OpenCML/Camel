# 2026-12-18 午后协调者报点（北京时间 14:00 落笔；覆盖 10:00 之后的这一段）

上一页是 10:00 落笔的 `2026-12-18-forenoon-coordinator.cn.md`（随 10:12/10:16 两笔文档批落 `a01107771a`/`ade85808e7`）。本页从 10:00 之后记到 14:00：**277 记录落**（10:04:53，`c182b7bebf`）→ 文档两批（10:12 `a01107771a`、10:16 `ade85808e7`）→ **C-1216-186/190 派**（10:20；190 方案 A 10:36 确认）→ **186 交回**（10:45 `e0d13a245e`）→ **186 落**（11:25:04 `3f2846ba2e`）→ **278 发**（11:41:26；181 红表逐名不变）→ **190 交回**（11:36 `eb1a19975f`）→ **190 落**（11:54:19 `4d2fb8d5a8`）→ **D-1218-31 令立即起 279**（11:56:05）→ **279 发**（12:09:32；`no new red`）→ **12:18 D-1218-32**（重核表换新、六条车道起）→ **12:26 (b) S1 已落核出**（`lane-streams` 转 S6）→ **12:36 D-1218-36**（until 两项裁定、`.cmc` A/B/C、流三处默认、`ticks`/`with_timeout` 立卡 `C-1216-191/192`）→ **12:50–13:05 旧表余项复核**（12 项已落；广播 `C-1210-956` 早落 `42a7699fe3`；`C-1216-194/195` 派；S3b Q8=A；S4 冲突按 (a)）→ 13:20 前 P1/值表示/until 三格零构建清单回、按默认开工 → 14:00 本页与文档批。

## 一、位置（14:00 落笔时）

```
develop        4d2fb8d5a80df6cd2c85c1d6851ff26be0311f6e（**279 发布 12:09:32**；tag promotion/279；含 278（`3f2846ba2e`）+ 186（`3f2846ba2e`）+ 190（`4d2fb8d5a8`））
integration    `5ddc602a11ac`…（**279 记录落点**；此前 `4d2fb8d5a8` 11:54 190 落点、`f332471066` 11:41 278 记录、`3f2846ba2e` 11:25 186 落点、`ade85808e7` 10:16 文档补记、`a01107771a` 10:12 文档批、`c182b7bebf` 10:04 277 记录）
queue          无批、无晋级在跑；C-1216-186 已结（278 发布）；C-1216-190 待 279 发布后结
publish 树     merge-seat-1 @ 4d2fb8d5a8（空闲）、merge-seat-2 @ `5ddc602a11ac`（空闲）；docs @ 本页提交（单写者）
```

## 二、晋级：278 发、279 发（共 0 新红 0 新崩）

- **278 发**（11:30:28 起、11:41:26 完；job `20261218-033028-3f2846ba`，run `57272-20261218113037`，host `tangshan88`，起尖 `3f2846ba2e`，all 后端 479 plans）：**8900 例 / 8648 pass / 181 红 / 66 skip / 5 known**；`[done] no new red`；`new_reds 0`、`new_crashes 0`、`vanished 0`、`unread 0`、`unjudgeable 0`；与 277 红表逐名一致（各 182 数据行、整行 0 差异）；无 `[crash backtrace]` 行。**发布**：develop `3f2846ba2e`（11:41 确认）、tag `promotion/278`、record `a7dbb3922875`（durations `228c91b59555`）、记录落 integration `f332471066`（两父 `3f2846ba2e`+`a7dbb3922875`）；retention 丢 275、留 276/277/278；`next_promotion_compares_against` = 278 reds 表。**gpu-plans 观测**（不进红表）：12 红 / 3 记录 / 9 新未记录，与 277 同一组（归 gpu 壳与 `gpu-plans.exceptions.txt`，非本轮新事）。
- **279 发**（11:56:05 起、12:09:32 发布；job `20261218-035605-4d2fb8d5`，run `64856-20261218115611`（读数 run `20261218_115609_64856_jv7s`），host `tangshan88`，起尖 `4d2fb8d5a8`）：**8900 / 8648 pass / 181 红 / 66 skip / 5 known**；`[records] 2026-12-18-promotion-279: 8900 cases, 181 red, 0 new, 0 new crash, 0/0 re-run timeouts green`；`new_reds 0`、`new_crashes 0`、`vanished 0`、`unread 0`、`unjudgeable 0`；与 278 红表逐名一致；无 `[crash backtrace]` 行。**发布**：develop `4d2fb8d5a8`（12:09:32）、tag `promotion/279`、record `ea3230b0830f`（durations `c1dc37dbc376`）、记录落 integration `5ddc602a11ac`；retention 丢 276、留 277/278/279；`next_promotion_compares_against` = 279 reds 表。**279 是决策者 D-1218-31 令提前起的**（原按 278 后约两小时排 13:32，两个席位空闲、190 落点已核，无别的读数在跑 → 11:56 起）。

## 三、落批：186 与 190

| 落点 | 枝 | 读数与账 |
|---|---|---|
| `3f2846ba2e` 11:25:04 | `lane/rule-engine-fold-erase-unused@e0d13a245e`（1 笔，基 `ade85808e7`；4 文件 +112/−97：`draft.h`、`draft.cpp`、`writings_driver.cpp`、`generic.cpp`） | 批 11:16:54 起（1 条），builds 1 **277.3 s**、total 489.3 s、host regen 77.3 s；tree `227f5c7bb8cf`（预检 CLEAN）；guards 300/300、84626/85000、edge 49/49、uri 133/133、layer 22/22、ruleset 1/1；trace 2/1/1；base→tip 4 文件 +112/−97；清树 `fold-erase-unused` → archive `archive/rule-engine-fold-erase-unused-e0d13a245e` → 删本地枝 |
| `4d2fb8d5a8` 11:54:19 | `lane/release-0-3-0-frame-activities-context@eb1a19975f`（1 笔，基 `ade85808e7`；15 文件 +377/−222） | 批 11:43:24 起（1 条），builds 1 **448.5 s**（kernel 头 964 步）、total 655.2 s、host regen 72.3 s；tree `5d5553f1d90b`（对 `f332471066` 预检 CLEAN、无冲突）；guards 300/300、**84573/85000**（余 427）、edge 49/49、uri 133/133、layer 22/22、ruleset 1/1；trace 2/1/1；base→tip 15 文件 +377/−222；清树 `frame-activities-ctx` → archive `archive/release-0-3-0-frame-activities-context-eb1a19975f` → 删本地枝 |

两笔的读数由 278/279 两趟整层核对（各 0 新红 0 新崩）；**两批均预检 CLEAN、无到达拒绝/取消**；186 枝基不含 190、190 枝基不含 186 的 `draft.*`，两枝对各自落前尖均无冲突。

## 四、两卡：186 共享 erase 操作、190 表归 Context

- **C-1216-186（D-1218-22，不挡）已结（278 发布）**：`writings_driver.cpp` 的局部 `eraseUnused` 与 `generic.cpp` 的 `eraseUnusedFoldInputs` 合成草稿层一个操作 `GraphDraft::eraseUnusedInputs`（与 `replace`/`erase` 同处），共享跳过条件只写一处（named / written-in-place / live / norm、with、sync 读者 / 替换节点 / 递归输入），两边各只剩自己的准入（driver：anchor/guard/forced-first；fold：`isDeadWhenUnread`）。读数：`camel_passes` `-Tier all` 57/52/5（run `20261218_104154_56104_sj37`；A 五条 `fold.by_camel`/`fold.same_text`/`fold.by_camel_jgir`/`fold_fault.same_text`/`fold_fault.by_camel_jgir` 真 PASS）、`feat/opt` fast 1075/1060/14/1（run `20261218_104254_57900_7avw`；14 红全在 276 表=277 表、0 崩）、grep 旧名/旧条件 0、guards 0 over、trace 0。**边界**：driver 现也遵循共享的 `replacement`/`isWrittenInPlace` 跳过（对齐 fold；无新红）；两种**不同**准入不合并（要合需另裁）。
- **C-1216-190（D-1218-30，不挡）待 279 发布后结**：方案 A——`FrameActivities` 表由 `Context` 以 `unique_ptr` 拥有（首成员、随 Context 最后析构）、`FrameLayout` 借一个表指针（+8B/图，`Frame` 头仍 48B）、帧池与 `ActiveFrameStore` 在创建点写 owner（4 处 `FramePool` + 5 处 `ActiveFrameStore`）、静态门面签名不变经 `frame->frameLayout()->activityTable` 找 owner、`PassExecutionScope` 持表 `enterPass/leavePass`（per-table 深度：0→1 清、>1 不清；异 Context 各清各表）、删进程级静态深度与 `FrameActivitiesAtExit`/`clearActivitiesAtExit` 族。**判据原文**：双 Context 实跑探针（A/B 各自真跑 `std::nvm` + 持真帧；`FA_PROBE a_ran=1 b_ran=1 both_held=1 a_cleared_while_b_open=1 b_alive_after_a_leave=1 a_empty=1 b_empty=1 nested_kept=1 a_threw=0 b_threw=0`；Release `20261218_110318_63844_8po8`、Debug `20261218_113247_54304_hsj3` 各 1/1；`runtime.pass_call_in_program` 5/5）；单 Context 点名读对 277 表 0 新红 0 新崩（`linear.loops` 173/168/5、`faults+entry+diag_options` 234/230/4、`loops.fault*`+`parallel_lowest_index*` 16/16、`loops.collect.oom*` 4/4、`frame.bytes` 1/1）；Debug 强制残留断言 exit 134（`entries=1 activities=1` 只读计数）、Release 强制残留 300/300（`MALLOC_PERTURB_=165`、`abandonResidual` 移泄漏堆不跑 activity 析构）、`camel --version` rc=0；grep 0；guards 0 over；trace 0。**风险**：`FrameLayout` +8B、`sizeof(Context)` 无实测数值（仓内无断言）；300 次 perturb 是强制残留计划（非 300 次 `loops.fault.fvm`；后者 perturb 下 nvm/fvm 2/2 绿）；"帧不活过 Context" 是前提，由 pass scope/Taskflow join/成员析构序保证、Debug 断言兜底；探针提交 `81c857078a` 已 reset、物证 `D:\Temp\frame-activities-ctx-C-1216-190\`。

## 五、决策者通道

- **D-1218-31**（11:55 前后）：190 收下；问 279 为何排到 13:32（两席位空闲、无别的读数在跑、190 落点已核）→ 当轮回 `taken`（原想按 278 后约两小时节奏；无别的理由）并立即叫 seat-2 起 279；13:32 的旧提醒删掉。
- 本段无其他 D- 派工；186/190 的派工与回执均记在卡行与事项 history，不另落行。

## 六、文档与记录

- 10:12 文档批 `a01107771a`（12 笔：10:00 报点页、卡 187–190、事项 stage/history、misc 收尾、release `branches` 旧笔误修订；retention 退役 `2026-12-15-morning-coordinator.cn.md`，300/300 文件、84890/85000 行）；10:16 补记落点 `ade85808e7`（`185ec02504`）。推前被 trace 检查拒一次（未公开草稿说明含 `coordinator` 字样）→ 重写该本地未公开提交说明后通过（非强推）。
- 本段本地文档提交（未推，随 14:00 批）：`8139e4faf7`（186/190 派工记行）、`3aebff76b3`（186 交回）、`91ca1d7fa8`（186 落点）、`4282830332`（190 交回）、`4740704712`（278 发布、186 结、190 批）、`517bb65f02`（190 落点）、本页提交（退 `2026-12-15-evening-coordinator.cn.md`，重生成 `reports/README.md`）。**14:00 推**：无批/无发布晋级在跑时以合并形状推 integration（落点推后补记）。
- 卡：**186 已完成（278 发布）**；**187 已完成（277 发布）**；**188 已完成（`84e015be12`）**；**189 工具侧待办**（每日整树 `MALLOC_PERTURB` 只归因开卡，不进晋级闸）；**190 进行中（已落 `4d2fb8d5a8`，待 279 发布后结）**；下一卡号 C-1216-191。事项 release-0-3-0/rule-engine stage+history 已随本段更新。

## 七、值守与清理

- 两树 `fold-erase-unused`/`frame-activities-ctx` 已清（`worktree prune`、`worktree list` 复核不在）；两本地枝已删；archive 标签 `archive/rule-engine-fold-erase-unused-e0d13a245e`、`archive/release-0-3-0-frame-activities-context-eb1a19975f` 留在本地。
- 主检出 `D:\Projects\Camel` 未动（其 `porcelain` 12 项为既有——未跟踪读数/脚本/计划与既有改动，非本轮写入，已核）；docs 工作树单写者；`fsh-dev` 尖未带（本段无批合它）；`publish` 树 @ `3cd8293b66`；旧证据树 `clock-arrival`/`docsgen-axis`/`has-aux-third` 未动；`Camel-wt\stream-type` 仍被锁。
- 构建机 `tangshan88` latest 配置被 190 的 Debug 探针改为 Debug（190 已说明；再要 Release 读数用 `-Build release` 重建）；merge-seat 批与晋级都用自己树的工具，未受影响。
- **抽查（12:13，merge-seat-2 尖 `5ddc602a11ac`）**：`git grep` 旧静态深度/`FrameActivitiesAtExit`/`clearActivitiesAtExit` 族在 `src`/`test` 0 命中；`PassExecutionScope` 只在 `pass.cpp` 两处（`applyRegisteredPass`/`applyPassesDetailed`，第 2567/2884 行）；`leavePass` 在该表 `open==1` 时才清、`enterPass`/`leavePass` 只动实例 `passDepth`；`State::~State` 的 Debug 残留断言与 Release `abandonResidual` 与交回描述一致。

## 八、12:10–14:00 的补段：D-1218-32 重核表与六条车道

- **12:18 D-1218-32（taken）**：① 对尖 `5ddc602a11ac` 重核 0.3.0 未落项；`weeks.cn.md` 旧「12-08 回填」四表（已落尖 14 / 部分 7 / 未落 8 / 三条大线）作废，换「12-18 重核」表（项 / 树里有的一半（文件:行）/ 没有的一半 / 规格页）；旧读数只在 git 历史，history 留一句。本地 docs 提交 `dea9a73ec0`（未推，随 14:00 文档批）。② 六格各一枝一趟，从 `5ddc602a11ac` 起。
- **重核即发现 (b) 已落**：`lane-streams` 只读核回 S1 已在尖——`NodeWalk`（`nodevm.h:52`）、`run(NodeWalk&)`（`nodevm.cpp:1091`）、`call()` 经它走（`:402-444`）、活动帧 `ActiveFrameStore`（`frame.h:829-987`，`malloc`/`adopt`/`release`）、GC 根登记 `:862-871`、三处创建点（`nodevm.cpp:480-493/1610-1620/1775-1780`）；spec §0:13 自记 S0/S1 已合入。表把 (b) 改「已落」；`lane-streams` 转向流的核心下一处未落（先核 S2–S8 落点：S8 fvm 自己的暂停/jit 收口未落；S7 `each … by` 等 Q6），已派。
- **六条车道**：`lane-prl-each`→`lane/release-0-3-0-prl-single-path`（P1 先）；`lane-streams`→`…streams-core-s1`（转 S8）；`lane-oper-guard`→`…value-repr`（V4a）；`lane-exec-unify`→`…until`（until 第二波）；`lane-rule-engine-b`→`…cmc-readback`；`lane-kernel-tidy`→`…view-readers`。规格不够细处先零构建清单，裁定如下（经通道报决策者，默认开工）。
- **P1 清单与裁定**：P1 主体已在（`PlanForkPoint`/`forkPoints`/`canSplit`/`why`、`fork_points.cpp`、`plan_regions.cpp` 成链、`taskflow.cpp:1162` 只读 `shared.regions`、`plan_print` 带 `FORKPOINT`）；缺三处：`canSplit` 未对 LOOP 体问 `arrangeable`（`fork_points.cpp:160-173`）、未排除「出口为流」的 EACH（`loop.delivers` 未读）、缺 `fork_points_*` 八场景点名读数。裁定：D1 `facts::nodeIsFreelyArrangeable(graph, topo[loop.position])`（不改 facts 层）；D2 不加字段、why 文案 `"the rounds are not freely arrangeable"` / `"the sequence is delivered as a stream"`；D3 八场景点名、能沿用沿用、缺的补条目、必要时新建最小 `.cml` 并更新 AST/覆盖表；D4 范围 `fork_points.cpp`+注释+`test/plans/feat/para`/`test/passes`/生成物，不动 `prl` 路径；`each … by` 留 S7。
- **值表示清单与裁定**：V0 量具在、读数页缺；V1/V2/V3 已落（`794a428f5d`、`4ed70ae7f7` 等、`ad39da0566` + V3-2 修复）；V4 未落（fvm 帧 `holdsCounts=false`、无 `releaseHeldCounts`、JIT rc 内联 0 命中）；V5 部分；V6/V8 未开始。裁定 V4 拆 **V4a**（帧持有/计数正确性 + Count 读数 + 泄漏/分配计数、修前/修后同树对照）先做、**V4b**（JIT 机器码内联 rc）另卡；墙钟不挡 V4a（记「待工作站」，不写「噪声内」）；不改选 V8。
- **until 清单与裁定**：第一波在（`time.cml:31` 原生 `until`、`__time_until__`→`ArrivalTable::waitFor`、`UnusedWait` 警告、结构化计划拒绝等待节点）；第二波未落（等待仍是调用线程睡着、PRL 等待占 worker；表无 `WaitId`/`register`/`forget`；两个时钟源；无虚拟时钟/测试入口；判据只走 nvm、只测真实时间；`ticks`/`with_timeout` 无）。裁定：D1=A1 PRL Wait/续体（nvm/fvm/jit 顺序执行照旧阻塞），本车道最多 2 次 Release，先交 PRL 调度器改法；D2 算子声明可选「开始等待」钩子（不按 URI 特判）；D3 扩表（WaitId/register/forget、同锁线性化），表留进程单例、clock/虚拟态按 run 设/复位；D4 一个时钟源、虚拟起点 0.0；D5 调度遍参数 `clock=virtual`（至少 nvm+prl）；D6 `ticks`/`with_timeout` 另卡。
- **图视图读者**：多出 `C-1210-988` 的目标集 6 行（`scripts/home-ownership.json#GCNodeKind.knownOutside` 中 `migration: "moves into the home with the SSA tail"`：`runtime/node_operator.h`、`rewrite/module.cpp`、`std/exec/graph_runtime_support.cpp`、`std/fvm/compile.cpp`、`transforms/reinterp_walk.cpp`、`std/cml/cml.cpp`）；判据 `check-node-kind-switch --changed-since` 只减不增（不取全树）。已补进车道。
- **旧表其余项**：派 `lane-misc` 只读重核（constas/has_aux、#nondeterministic、库拆分 S1/S2、改名、#leaf、std:op/、封闭集合、fastvm_stats、计时改库函数、被动观察、规则引擎、重构瘦身、C-1206-518/520、SSA 尾巴、循环状态标注），回来把表补全。`C-1216-152`（被动观察未落）与 history 批 91 `46038964fc`（163 被动 debug 观测）对不上，一并核。
- 值守：queue 空、无批/无晋级在跑；`lane/*` 新枝 6 条本地；不动 `integration`（无落批）；不跑整树/压力。
- **12:36 D-1218-36（taken）**：① until：`ArrivalTable`/钟归 `Context` 所有、**不做 `runWaitWalk`**；本格只做前半（单钟、Context 表、`WaitId`/`registerWait`/`forget`、D2 钩子、虚拟钟、nvm/prl `clock=virtual`、表 API 探针），前半落点紧接派 `ticks`（`C-1216-191`）与 `with_timeout`（`C-1216-192`）；PRL Wait 改挂 `lane-prl-each` 的 P3/P4（单路径，未落先写明）。② `.cmc`：A 在跑，下一刀 B→C；D4 已知缺口（函数值/对象常量单元不可缓存）。③ 流：S6 清单 C1–C10 按默认批（C3 2.8 行为等价、C4 边界作用域、C9 按 §2.8）；S3b/S4 尾/S8 JIT 各自成格（S3b、S4 在消息前已派，已在回执说明；S8 JIT 新格 `lane-loop-delivery`）；S7 等 Q6；`with_timeout` 判据旧句"用 race 写"与 S3b 删 `race` 冲，默认完成取首写法。④ 改法页并入 `weeks.cn.md` §until（内部文件顶 300 上限，`until-design.cn.md` 不单列）。
- **旧表余项复核（`lane-misc` 只读，尖 `5ddc602a11ac`）**：**12 项已落**——constas/has_aux、#nondeterministic 诊断、libcamel S1–S3、`reduce`→`pairwise_fold`、`#leaf`、`std:op/`、编译期值封闭集合、`fastvm_stats`、计时改库函数、被动调试观察 `C-1216-152`、循环状态标注（12-11"未落"反转）、**广播编译期诊断 `C-1210-956`（`42a7699fe3`，12-11 已合）**；SSA 尾 6 行 `knownOutside` 行仍在、代码 6/6 已迁（批 1 `63b397b93a`）。**余项**：`C-1216-191/192`；`C-1206-518`（卡 `C-1216-194` 派 `lane-prl-race`）；libcamel S4–S8（卡 `C-1216-195`，S4 只读审计派 `lane-on-place`）；重构瘦身第 2/3 周（`lane-fmt` 只读审计）；规则引擎甲第 3 步待定项（`lane-moved-witness` 只读核查）；语言清单 11 项未见（`lane-misc` 只读审计）；范围/字符串/开区间摊开（`pick-join/` README 仍草稿）。
- **广播口径更正**：`lane-misc`"0 命中"误判——检查在，`lane-fmt` 核出 `42a7699fe3` 已落（`registry.cpp:229-260` `explainCallRejection` 广播报 `SemanticDiag::DimensionMismatch` 带两维，`shape_diagnostics` 四条广播期望已是它）；`lane-fmt` 按"判据在基上成立先报"**停手，0 构建 0 改动**，其 0 提交树/枝已撤；`C-1210-956` 结，广播不算未落。另：S3b 车道问的残留用户可见文案（`registry.tsv` 两处说明、`resources.cpp` Atomic 正文、`atomic_region.h`/`state.cml` 注释教旧 find/race）已批在同一枝改+重生成。
- **S3b Q8=A / S4 冲突 (a)**：Q8——图上只留 `Collect`/`Keep`/`Arrived`，计划 Position/Keep/Arrived，`->first` 按需推进；`ExecLoop::Join::First/Fastest` 本轮不删（动 prl/taskflow/loop_frame，超 S3b），图/诊断/打印不再产生，待 P3/P6 清或另开；B 不选。S4——prelude 流 `map`/`filter`/`take` 是 EACH 而 §4 要求 EACH 不融，spec §7 真正链融合等序列函数库或另裁；默认 (a)：`fuse_through_call` 真加，另两用例只验行为并注"未融合"，候选 2/3 只交零构建清单；已请决策者确认。
- **补派（空位）**：`lane-prl-race`→`C-1216-194`（`materializeAggregate` 违约，先零构建定位）；`lane-on-place`→`C-1216-195` S4 只读审计；`lane-fmt`→重构瘦身第 2/3 周只读审计；`lane-moved-witness`→规则引擎甲第 3 步待定项只读核查（`final.cn.md` §9 第 1/8/4 条等候选与默认，不落仓库）；`lane-misc`→语言清单 11 项+摊开尾项只读审计。两合并位空、无交回、`integration = 5ddc602a11ac` 未动（无落批）。
- **进度消息**：`lane-exec-unify` 13:05 报——D3 已按新口径改完提交（`ArrivalTable`/钟归 `Context`、两 Context 两表、run 结束停 driver/清 pending/唤醒、单例路径删；`runWaitWalk` 未做、PRL 线性 walk 未改；`taskflow.cpp` 三处仅 include/`ClockRunScope`/工厂读 clock；新增 `test::arrival_table` 探针与虚拟 sleep 负/NaN/过去用例）；第一趟 `-Entry` 缺 plan 前缀未起 plan（exit 2，用掉一趟），第二趟 `effects_syntax`+`para/core` 在做（最后一次构建，红到要再建先报）；PRL `clock=virtual` 验法交回点名。
- **文档**：本段本地提交 `309d2ff675`…`3d2d1aa8af`（`weeks.cn.md` 12-18 重核表二+表二后段、§until 并入、排期依赖、卡 `C-1216-191/192/194/195`/`C-1210-956` 结/`C-1210-944`、`C-1216-152` 结、旧页三段压缩成指针）；300/300 文件、84745/85000 行；随 14:00 批推。

## 九、下一步

1. **279 已发布**（develop `4d2fb8d5a8`、tag `promotion/279`、记录 `ea3230b0830f` 落 integration `5ddc602a11ac`；181 红 / 0 新红 / 0 新崩 / 5 known；retention 留 277/278/279）；C-1216-190 卡随 279 结。
2. **280**：当前 integration 相对 develop 只有 279 记录、无新代码 → 等下一笔落批后即起（对比 279 表、正常环境、new crash 不发布）；若决策者/DM 要求按整点空跑或另有令，从其令。
3. **C-1216-189** 每日整树 `MALLOC_PERTURB` 仍在工具侧；卡表旧行清理（181/183/71/185）归决策者时机；**不跑整树/压力**（负责人未点头）。
4. 文档批在无批在编、无发布晋级在跑时推（本页 + 278/279/186/190 记录）；推前在通道说一句。