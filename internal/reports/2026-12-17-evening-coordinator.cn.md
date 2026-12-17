# 2026-12-17 晚间协调者报点（北京时间 22:00 落笔；覆盖 18:00 之后的这一段）

上一页是 18:00 落笔（到批 89 起跑）。本页从 18:00 之后记到 22:00：**18:10 批 89 落**（153 控制区结果作 owner 使用 + 162 GIR builder 的 casts 用 checked 访问器 + fsh-dev）、**18:44 批 90 落**（148 scatter 两个导数半）、**19:14 批 91 落**（163 被动 debug 观测 + V3-2 S3 把 node VM 的 plan 发布给帧）、**19:43 271 晋级发布**（develop `96469866`，红表 230 行；对 270 表 new_reds 0 / new_crashes 0 / vanished 1 / unread 0）、**19:57–20:07 92a/92b 落**（90 选臂释放 + 164 join segment + 68 unwind 归还帧持引用副本）、**20:18 96 落**（97 facts 比较从 kernel 读 control-region kinds）、**20:30 63B、20:38 57、20:44 63A 落**（63 残余 B/A 两批共 9 行绿；C 批交回待排）、**20:45 尖 = `5ce43be84c`**；**93（P4a+P4b）21:05 起批、21:22:47 落 `4c1c8cfbe5`**（整树编 644 s / 批 1069 s；43 条枝交读数 38 绿/5 红、0 新红/0 崩）；**21:27:47 fsh-dev 合入 → 尖 `8dba575b8d`**。**272 晋级 21:31:38 起、21:38:37 读完**：8846 例 **211 红、13 新红、2 新崩** → 闸门拒（`new red and new crash`），**未发布**；新红/新崩全在 93 落地树内，开卡 C-1216-170/171/172/173，2 新崩不入卡表（须修好方可发；12 条非崩新红入表），273 待 93 回归修后另起。**裁定**：D-1217-60/61（工具出处已报）、62（107 取 C）、63（57 改口径：Range 元素域 + `range(x)` 顺带；161 三边界）、64（93 默认一修小改否则先落+卡；报文缺陷→166）、65（165：完整消费者值、MVP 单层 For、不造新机制 = `(s,a)` 轮值交付 + 既有 `each` 投影；`loop_grad_iterable_length` 归 115 按 93 读数——93 读数出来是 red → 改挂 168）、66（`path_assigned.allocs` 4 行撤出 161 → 新卡 167 循环状态回归）、67（167 不回退 `9090f43a43`、补计划规则）、68（168 口径：引擎点名拒绝、不重做第二份实现、路线五以库为准；`loop_branch` 用例拆半）、69（168 取库正例 + engine 负例）、70（94 与 168 拆半；`tuple_state_while_write` 库半+FD = 115、engine 半 = 168 负条）、71（272 从 `8dba575b8d` 起、不等 94；94 后续落）、**72（57a 取 (b)：`when range(r).hi` 里 `r` 为 Range 值正是 63 ① 要的用法，场景不删、第 4/5 次 Release 定位并修，修在模式变量绑定、不为 Range 开特例；166 判误归因、并入 168；94/3b 安排认）**。

## 一、位置（22:00 落笔时）

```
integration  8dba575b8db33109695bde08913afd4acce148fc（**93 + fsh 落点**，21:27:47；p1 4c1c8cfbe5 + p2 49caf5a496；tree d6946a838696）
             4c1c8cfbe5250df76dcbaafff6494b29a0159dc5（**93 落点**，21:22:47；93 枝尖 5650a31097 的合并 2890f19aa2 → 57dddbb03f → 4c1c8cfbe5 generated；树 5f5c31687bc4）
             5ce43be84c（63A 落点，20:45；树 541ac3416df5）
develop      96469866683353fab8b82760369d7f340ff3dd84（271 发布，19:43；integration 记录 1073a918cc 19:43）
271          红表 internal/reports/2026-12-17-promotion-271-reds.tsv（230 行；tip 96469866；measured_at 2026-12-17T11:42:25Z；新红 0、新崩 0、unread 0）
272          读数 21:38:37 读完（job 20261217-133138-8dba575b，tip 8dba575b8d）：8846 例 / 211 红 / 13 新红 / 2 新崩 → **闸门拒，未发布**；无 record 合并，尖未动（仍 8dba575b8d，树 d6946a838696）
```

## 二、晋级：271 已发，272 被闸门拒

- **271 读数**：job `20261217-112848-96469866`（tip `96469866`，`measured_at` 19:42:25，host tangshan88）：`total 8818 / pass 8517 / fail 230 / skip 66 / known 5`；对 270 表：**new_reds 0、new_crashes 0、vanished 1、unread 0、unjudgeable 0**；230 行红表（`internal/reports/2026-12-17-promotion-271-reds.tsv`）。
- **271 发布**：19:43 `publish --job` → develop `96469866`，integration 记录 `1073a918cc`（`record/promotion-271`）；卡表沿用 `2026-12-17-promotion-reds-cards.tsv`（20:34 更新、后随 62/66/65 改挂）。
- **272 读数（被闸门拒）**：job `20261217-133138-8dba575b`（tip `8dba575b8d`，21:31:38 起，21:38:37 读完；`-Kind promote -Build release -Tier fast -Backends all`）：`total 8846 / pass 8555 / fail 211 / skip 75（build 跳 47）/ known 5 / killed by signal 2`；对 271 表（230 行）：**13 条 `newReds`（其中 `first.fault_before_hit.fvm` 同时是新崩）+ 1 条仅 `newCrashes`（`split_loop_two_collections_not_lifted.nvm`）**、`turned red under existing card` 1 条（`opt.commit_refusal commit_refusal.loop_body_read`，C-1216-151）、基线 1 条未读（`gpu.block_residency/adam_three_rounds_cuda`，GPU 观测行，比较跳过）；**判词 `new red and new crash` → 不发布**，develop 仍 `96469866`。卡表读于 8dba（169 条）；本页 12 条非崩新红已入卡表，2 条新崩不入（须修好方可发）。
- **新 promote 工具（`091d3dee2e` @ `233fc45d45`）自 270 reading 起**，`unread_reds=0`；旧工具 268 漏 2 未读 gpu 红（`adam_three_rounds_cuda`/`adam_zero_rounds_cuda`）→ 269 误报新红，卡 `60f8d8d2a1`/`ddf32c2637`、重挂 `a9529f3bab`/`a6890c8c47`（D-1217-60/61 已彻底查清并报出处：merge-batch 85–92b/96 由 seat-1 从主检出起旧工具、guards/checks 实为各 seat 树现行版；promote 267–272 全从 seat-2 自己树起；camel-remote 车道全自己树新脚本；主检出只读）。

## 三、落批（18:10–21:27）

| 批/落点 | 合进来的是什么 | 读数 |
| --- | --- | --- |
| 89 · `0bc94937d2` · 18:10 | 153“控制区结果作其 owner 的使用”（`ac51ca6d`）+ 162“GIR builder casts 用 checked 类型访问器”（`fc3c2a95`）+ fsh-dev `db598d67aa` | 153 131 条原红修（见前页）；162 补 160 的门族 |
| 90 · `fad92e357f` · 18:44 | 148 `scatter_rows`/`scatter_slice` 两个导数半（`7c2c3cb1`） | 148 计划点名读 |
| — · `c75f3369f8` · 19:02 | 89 落点留下的 join 红开卡、记 call-boundary 工作项（161/164） | 文档 |
| 91 · `46038964fc`/`e2f4763d40` · 19:14 | 163 被动 debug 观测、格式失败不致命（`f17677cb`）+ V3-2 S3“node VM 的 plan 发布给帧”（`698acf55`）+ fsh-dev `1c0c0f794e` | 163 计划点名；V3-2 3 臂 |
| 92a · `38c40ea45a` + `c7f6c7bd6b` · 19:57 | 90 选臂 ref 在 branch head 释放（`286e8b3d`）+ 164 join segment 结果留 segment（`89bdb3c4`） | 90 7 条≈247、164 计划点名 |
| 92b · `9f8be0051d` · 20:07 | 68 fix“unwind 时归还帧仍持有的引用副本”（`b8251ac4`）；p1 92a | 68 读数（p2 分支） |
| 96 · `707087b14b` · 20:18 | 97 facts 比较从 kernel 读 control-region kinds（`fcc434ac`） | 0 新红、0 崩 |
| 63B · `b21b1e232b` · 20:30 | `0a3fcba0` macro/framed-region 循环用真实空间跑（63 残余 B 族 4 行）；新工具自带 staging 镜像更新、RC=0 | 4 行绿；1 Release 构建 147.9 s |
| 57 · `2547847bca` · 20:38 | `0d8b1ba8` `facts.arrangeable_answers` 把 `prelude::last` 的 EACH 计入（nodes/kept 2→3） | 1 Release + 1 读；host 半留到下次编整树的批 |
| 63A · `134373ef01` · 20:44 | `be4ff206` in-place 循环经 `collect` 读序列 + pin prelude last 图（63 残余 A 族 5 行） | 5 行绿；host regen `-NoBuild` 39.5 s；6 文件 +24/−18 |
| — · `5ce43be84c` · 20:45 | 63A 的 generated（尖） | — |
| 93 · `4c1c8cfbe5` · 21:22:47 | P4a+P4b（`lane/release-0-3-0-nested-loop-cut-p4a` @ `5650a31097`；合并 `2890f19aa2`，p1 `5ce43be84c`）；build 前 gen-registrations 重生成、build 后 coverage 重生成；moved 8539→8550 +11；guards 14 项过 | 43 条 38 绿/5 红（0 新红/0 崩；`int_array_state_last` 转绿）；整树编 644 s / 批 1069 s；**整层 272 见下：13 新红 + 2 新崩** |
| fsh · `8dba575b8d` · 21:27:47 | fsh-dev `49caf5a496`（`test/tools/merge-batch-build-touch.test.mjs` +8/−1；p1 `4c1c8cfbe5` + p2 `49caf5a496`） | builds 0；guards 14 项过；tree `d6946a838696` |

## 四、裁定（D-1217-60 … 72）

- **D-1217-60/61**：工具出处（逐工具、逐树、逐 HEAD）已查清并回执 done；新规矩“自树 + 绝对路径 + fetch 核尖”自 63B/57/63A/57a 起生效。主检出 `D:\Projects\Camel` 只读（`ef92ba1adf`，porcelain 12 项，属负责人）。
- **D-1217-62**：107 取 (C)：期望不改、A 不重写，停在度量提交 `a5e7c0a467`；`int_array_state_last` + `loop_branch` 4 行 → 115；`loop_grad_iterable_length` 新卡 165。
- **D-1217-63**：57 改口径——① “range 字面量”= `a..b` 元素域（`for i in 0..n` → i ∈ [0,n)），`core.range` 增 Range 域、转移声明在算子定义处；② 跨调用 tuple-only `fact aligned` 认；③ `when` 读改写开始时的冻结事实、拆 57a/57b；161 三边界认（四后端都执行手递/incoming；闭包捕获同常量规则；循环内实参每轮 retain+handoff、基引用留到退出）。
- **D-1217-64**：93 默认（一处小修并入 93，否则先落+开卡）；lane-on-place 查明病灶在 **engine `pullback.cpp#ForwardRewrite::rewriteLoop`/`redirectValue`** → 93 先落 + 新卡 168；报文缺陷另开 166（不挡 93）。
- **D-1217-65**：165：① `loop_grad_iterable_length` 按 93 读数归 115（93 读数实为 red → 改挂 168）；② 完整保留消费者值、2 趟认；③ 先 MVP 单层 `For`；不造新机制——融合 LOOP 照常交 `(s,a)` 轮值序列 + 既有 `each` 逐元素投影取 `a`。
- **D-1217-66**：`path_assigned.allocs.{fvm,jit,nvm,prl}` 4 行是**循环状态层回归** → 新卡 **167**，161 验收去掉这四行。
- **D-1217-67**：167 修法：不回退 `9090f43a43`、不把 builder `markLoopStateInPlace` 重定向加回；补计划规则本身；期望不改、四行回 `1 0 0`。
- **D-1217-68**：168 口径：引擎遇终值读者交付的循环 → **点名拒绝**（说清形状、指向库的 `grad`、点名 `docs/roadmap.cn.md` 路线五）；`loop_branch` 用例引擎半期望改这句拒绝，库半须为 P4a 后真值并与 FD 一致。
- **D-1217-69**：168 取 ③——`loop_grad_iterable_length` 原 `.cml` 改用库 `grad`、正条（`n2=3.0 n4=10.0`）移进 `autodiff_library_reverse.plan.toml`（库正条挂 115；红 = P4a 未覆盖、停报）；另建 engine-only 负例断言点名拒绝（挂 168）；AST/coverage 重生成；预算 +1 认。
- **D-1217-70**：94 并 168 拆半认——`tuple_state_while_write` 库半+FD 一致 = 115 验收（挂 115）；引擎半 = 168 点名拒绝负条；`benchmarks.rq3.tuple_state_while_loop` 仍须绿。
- **D-1217-71**：**272 现在就从 `8dba575b8d` 起、不等 94**；94 查因后再落、随下一趟。
- **D-1217-72**：**57a 取 (b)**——`when range(r).hi <= 5` 里 `r` 是 Range 值，正是 D-1217-63 ① 要的用法（Range 值的元素域给规则条件用），去掉就是删验收；**第 4 次 Release 定位并修、第 5 次终读**，判据＝该场景（直接 call、经形参、重排参数）真通；若为既有引擎的模式变量绑定缺口，**修在绑定处、不为 Range 开特例**。**166 判误归因、并入 168**，认。

## 五、272 读数：新红与新崩（全在 93 落地树内）

- **新崩 2 条（不入卡表；不修好不能发）**：
  - `consistency.comprehension first.fault_before_hit.fvm`：期望 exit 1，实得 `SIGSEGV (rc=139)`；stderr 已印出错误报文，同例 `nvm` PASS（`differs from first.fault_before_hit.nvm: exit_code`）。**卡 C-1216-170**；最可能 93（`4c1c8cfbe5`）——`loop.cpp`/`builtin/executors/builtin.cpp`/`builtin/operators/stream.cpp`/`gotovm.cpp` 都在 93 落地点改动；FVM-only，先由 93 owner 在 93 diff 内核，核不出再单行二分。
  - `split split_loop_two_collections_not_lifted.nvm`：期望 exit 1 + `READING_REFUSAL … this loop is on the chain the exit reads and neither half has a value for it`，实得 `SIGSEGV (rc=139)`，stdout 已印 `y= 6.0`。**卡 C-1216-171**；最可能 93（`split_loop_cut.cpp`/`split.cpp`/`jvp.cpp` 仅在 93 落地点内）。
- **新红 12 条（已入卡表，按卡带着）**：
  - `C-1216-172`（11 行，库反传/切分/转置族）：`modules.autodiff_library_reverse autodiff.loop_element_tangent.{fvm,nvm}`、`autodiff.record_array.{fvm,nvm}`；`transforms vjp_loop_gradient.{fvm,nvm}`、`vjp_loop_state_unread_answers_zero.{fvm,nvm}`、`with_grad_library_matches_engine.{fvm,nvm}`；`split split_loop_value_projected.nvm`。前 8 条 exit 1：`READING_REFUSAL {"transform":"transpose","function":"","cause":"none"}` + `vjp.cml:185:19`/`117:19` `transforms: transpose has no transpose for this function: the shape this program used has no transpose`；`record_array` 缺 `record_array walk engine=7.0 library=7.0`（`read_both`/`read_whole` 已对）；`with_grad_library_matches_engine` 截在 loop 行前（期望 exact 532 实 286）；`split_loop_value_projected` 缺 `loop=1 tape=5 invariants=1`（`y/d1/d2` 与 jvp `REINTERP` 已印）。最可能 93（`jvp.cpp`/`split.cpp`/`split_loop_cut.cpp`/`transpose/*`）。
  - `C-1216-173`：`tools.facts facts.the_kind_list_is_one_set_in_one_order`——`--facts` 种类表多了 `core.sequenceUse`（93 的 `core_kinds.h`），测试期望表未随；stderr `[FAIL] new: core.sequenceUse`。最可能 93；期望表补 `core.sequenceUse` 在新种类位置。
- **另 1 条 turned red 但已有卡**：`opt.commit_refusal commit_refusal.loop_body_read`（C-1216-151；`known by the card … a copy of this case is registered with it`）。
- **处置**：按“新增崩溃为 0、新红都有卡”的闸门，273 须等 2 条新崩修好后再起；**不为发布重跑碰运气**。默认：**lane-on-place 94 第 2 次读之后先做 93 回归**（2 崩 → 10 行/transpose 族 → kinds 表），同枝/新枝（`lane/release-0-3-0-nested-loop-cut-followup`），再跑受影响计划点名读（`consistency.comprehension`、`split`、`transforms`、`modules.autodiff_library_reverse`、`tools.facts`），然后 168；63C/165/167 预检下一批照排（互不依赖）。

## 六、在办（22:00 落笔时）

- **93（P4a+P4b，lane-on-place）**：已落 `4c1c8cfbe5`；43 条点名读 38 绿/5 红；**整层 272 读出 newReds 13（含 1 新崩）+ 仅新崩 1（split 那条）**（见第五节），回归归 93 owner。已派回 lane-on-place：94 末读后先修 93 回归。
- **94（lane-on-place）**：`lane/release-0-3-0-nested-loop-cut-p4c` @ `386705d681`（A=`278978437a` + producer 侧补记录：`JvpLift::copyFill`/`tupleWithConstantPairs` 给未列出的无 pair 模板常量补进 `fieldsOfStructFill`）；**consumer 核过**：无 pair 成员不读 `fields[j].second`、走 `discreteZeroOf`；保持 `(value, invalid)` 与已列无 pair 成员同口径（认，不为它单独给零）。A 无子提交（21,911 unreachable 全扫，ok）。正在落 D-1217-70 拆半（库半+FD+writes、engine 半留 168；benchmark 不动）并起**第 2 次 Release**（预算 2）；AST 随读重录；红/冲突停报。
- **63C（lane-misc）**：`lane/release-0-3-0-loop-residual-families` @ `33719193d69c`（基 `4c1c8cfbe5`，1 笔 10 文件 +181/−29；3 Release 报实；读 `20261217_212750_20500_xi1x`：3 plan 214 条 209/5/0/0，目标 8 行 + `nested_loop_counter_in_index` 绿，对 271 表同 3 plan 红 14→5、0 新红/0 崩；AST 0 stale；coverage `9c0650e8…`）；**等预检、下一批**。
- **165（lane-moved-witness）**：**交回 `2d732412fd`**（`lane/release-0-3-0-fused-stateful-for-consumer`，16 文件 +1121/−702，基 `8dba575b8d`；3 Release 报实）；换基冲突只 `coverage-table.json`（取整合侧），重生成 coverage `16661227…`（比 165 旧表多 93 的 3 plan/17 文件/28 用例）；第 3 次读 run `20261217_214117_45232_quo7`（tip `adc91b9a51`，build 39.5 s）**96/96、0 fail/0 crash**；该 run `-Check ast-hashes` 红 1 行（`fuse_primitive.cml` 旧录 `3d38971b…` ——上一轮 AST 录入后自己改了 case 的 valued 段；非 93）→ `-UpdateAstHashes` 把新行折进同一提交得最终尖 `2d732412fd`，**同一 build** `-NoBuild` 终读 run `20261217_214406_25404_wwd8` **96/96**、`-Check ast-hashes,plan-fields` 0、check-doc-links 0、tree clean；`-Generate -NoBuild` 5 生成物 current、`stdlib-reference` 375237 B；AST 5784/0 stale；plan-fields 592 文件/8556 条 0 findings。**裁定：认这笔终读**（AST 红是自身记录遗漏，重录后同 build 复读；提交字节与读的树一致）。**等预检、下一批**；FVM 直改崩在 C-1216-169（不挡）。
- **166（lane-stream-type）**：**已收束**（D-1217-72）：误归因、并入 168；枝 `cb71688657` 保留不推；零构建边界：正常 `prelude::last<float>` 签名/端口一致、未找到正常图端口≠声明；坏图 `(float)=>float` 排除 type specialization 路径（`StreamType::assignableFrom` 只收 stream；`$tspecN`），落在 `jvp`/`split` 终端 reader 层，最后一跳未钉死。累计 2 Release。
- **167（lane-prl-each）**：**终读绿，交回**：`425370b352`（基 `8dba575b8d`；两笔只改 `storage_reuse.cpp`：`64f8c0661e` keepsIt 跳过 `loopRef`、`425370b352` readsRounds 仅当交付 rounds；期望/测试未改）；第 6 次 Release（run `20261217_213733_60260_vjsh`）`var_reference` 整 plan 70/70、四后端、目标 4 行 `1 0 0`；对 271 表 0 新红/0 崩（仅对 `var_reference` 全 plan）；inspect line71 `plan=in-place form=in-place initial=reused agree=yes`、line72 `set_index in-place`；`-Check ast-hashes` 0 stale、check-doc-links 0；coverage identical `9c0650e8…`；`inspect_loop_state` 6/6；**预算 6/6**；**等预检、下一批**。
- **168（lane-on-place 之后）**：施工清单 v1+v2+v3；D-1217-69 取 ③（`loop_grad_iterable_length` 库正条挂 115、engine-only 负例挂 168；`loop_branch` 拆库+FD 正条/engine 负条；`tuple_state_while_write` 库正条由 94 做、engine 负例 `library_tuple_state_while_write_engine_refused.cml` 归 168）；D-1217-70 拆半、D-1217-72 并入 166；2 Release + 终读；**先 93 回归后 168**（默认）。
- **161（lane-loop-delivery）**：`lane/release-0-3-0-call-boundary-ownership` @ `8dba575b8d`（工作树 2 文件在写）；按 D-1217-50/54/55；1 Release + 终读；期望不改；`path_assigned` 4 行不在内。
- **57a/57b（lane-rule-engine-b）**：**D-1217-72 取 (b)**：恢复并保留 `range_when` 的 Range 参数 `when` 场景（直接 call、经形参、重排参数三种）；第 4 次 Release 定位并修（修在**模式变量绑定/条件求值处**、不为 Range 开特例）、第 5 次终读；判据＝该场景真通、既有绿项不回归、27 条 fact 终读、AST/coverage、rebase `8dba575b8d`；仍红/冲突停报。实现 `f501b873cf`+`562386c8b3`；已在边界（无 when 的 call 规则能中；`inspect --fact core.range` 的 Range 构造节点事实 `[0,4]`/`[0,8]` 正确；int `when` 正常；缺口在规则条件里 Range 类型模式变量求 `range(r)` 的求值/绑定路径，未钉到行）。
- **3b（lane-fmt）**：`rule-engine-3b-dependent-types` @ `9bafc22bdb`；第 3 次读 394/61（7 基线 + 54 新，其中 4 条计划入口缺陷；50 条仍 `NoMatchingFunction … score/cost/key 显示 void`）；**第 4 次 Release 已批（诊断+一次针对性修，硬上限；仍红即停报）**；`test/plans/feat/compile/match` 的 `generic_instances.general_marker` 当 pass 调 → 计划缺陷修。
- **晋级队列**：272 被拒（2 新崩）；**273 待 93 回归修后另起**（卡表已带 11 条新红卡）；**下一合并批 = 63C + 165 + 167 + fsh-dev**（三枝均在 93/fsh 之上读数干净；seat-1 预检）；94 拆半后第 2 次读 → 随其后批；161 随后；168 在 93 回归之后。

## 七、账与观察

- 晋级发布 1 次（271）；272 读 1 趟被拒（未发）；落批 10 个合并提交（18:10–21:27，含 fsh-dev 补合）；整树编 1 趟（93，644 s）；车道 Release：63B 1、63C 3、165 3、57 1、63A 1、166 2（停）、167 6（终读绿）、57a 3（第 4 已批）、3b 3（第 4 已批）、94 1（第 2 已批）。
- 主检出 `D:\Projects\Camel` 停在 `ef92ba1adf`（detached，12-10），porcelain 12 项（负责人未提交改动），协调者只读未写；所有工具/读数均从各自树或席位的树起（D-1217-60/61 新规矩）。
- **93 的 43 条点名读是语义级窄读**（P4a/P4b 的族），整层核对由 272 做：结果 13 新红 + 2 新崩，说明 93 的终端读者/嵌套循环切分改动在点名计划之外也改了库反传/转置/切分与一个 FVM 崩；这正是晋级作为乐观合并安全网的意义——开卡、按 93 owner 修，不按名字撤销。**教训记一笔**：93 这类“改库反传公共路径”的大批，点名读应把 `transforms`/`split`/`modules.autodiff_library_reverse`/`consistency.comprehension` 全计划纳入（本次 43 条只覆盖 `modules.autodiff*` 与 `benchmarks`/`opt` 等族）。
- 待清：`Camel-wt\{exec-unify,slimming,value-v3}` 空目录、`clock-arrival` detached dirty、归档 `lane/C-1210-1439-the-empty-reason-has-a-live-reading` 枝；63 残余：63B 4 + 63A 5 已绿；63C 8 行（fannkuch 7 + `loops.while_var_round_value`）等预检落；63 其余各行按 63 卡与 `loop-stream-delivery` 事项分派（3 个 named plan 内 6 个基线红：`loops.macro`、`loops.hof_compact_element_view.{nvm,fvm,jit}`、`loops.grad_loop_collect`、`loops.discrete_loop_state`）。
- **57a 第 3 次读的自身新条目**：`modules.rules/rules.range_condition_reads_the_loop_element` 红（`range_when.cml`；新条目，origin/integration 无此条目，已核）；D-1217-72 后保留 Range 参数 `when` 场景并修；**不拆 57b（C-1216-57 卡面；残项由 57a 覆盖）**。
- **待 DM/负责人**：无新增待裁（D-1217-72 已回执并转达车道）；下一条回报在 22:00 之后（按 02/06 节奏）。