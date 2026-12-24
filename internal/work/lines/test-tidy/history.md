
## 2026-12-24T17:50+08:00 C-1216-606 只读复核（lane-stream-s3-fuse；未改文件）
- 625 计划 / 9162 raw / 13461 expanded；引擎尾名 696（nvm 276、fvm 200、jit 148、prl 72），673 无 backends、23 单引擎 backends；318=696−378 基名，是全部多例组合并的上界。
- 安全口径（同计划、同 effective tier、除 name/desc 外全字段相同、args \\\/\std::\\ 归一）：40 计划 / 158 组 / raw −205；37 计划 / 146 组 / −193 可先做；让行 3 份：compile/transforms、linear/var_reference（C-557）、para/core（C-588）。
- 完全重复：全字段+同 tier 11 组/16 项；11 项故意留（确定性/并发/probe）；建议删 4（ssa_lowering、var、mm.blocks、opt.inline），其中 mm.blocks desc 说短别名而源码只注册 std::gc::views_escape → 开出 C-1216-612 不删。
- linear/fvm_nvm_diff：仅 44/102 case 在别处四引擎并集齐全（58 缺）；30/102 有 nvm+fvm agreement、28/102 四引擎+agreement ⇒ 整份保留。
- known_fail raw 21/展开 34（与 31 口径差）；--trace raw 136/展开 192（与 ~140 口径差）。
- 裁定（默认）：先做 37 份合并 + 删 ssa_lowering/var/opt.inline 3 项（var 的 desc 引用改保留名，规则 29 单列）；fvm_nvm_diff 不删；mm.blocks 不删（C-1216-612）；3 份让行待落尖补。

## 2026-12-24T18:05+08:00 C-1216-606 口径（D-1224-123 六）
- stress 2 份（stress/mm/gc、stress/mm/gc_soak）不跑：合并后 `-Backends all` 展开用 `--list-cases` 比对展开前后用例名、参数、期望逐条相同即关账，不等批号。606 现做 38 份（35 跑读数合并 + 2 stress 只合并 + var 删项）；3 让行落尖后补。
## 2026-12-24T18:10+08:00 开 C-1216-613（known_fail 行为改变）
- C-482 删旧 accepts-any 后 `modules.graph :: view_node_count_builds` 变编译期 `GenericArgumentsMismatch`；用例 `test/cases/modules/graph_view_node_count.cml:11` 的 `nodes(d)->count()` 缺 `with <pred>`；按新语义改调用或改期望，规则 29 单列。C-482 交回在 `fb8fbdbc68`。
## 2026-12-24T18:13+08:00 不做 C-1216-613：卡面按 D-1224-126 二改一行：用例补 pred、随 C-482 枝进，由 C-1216-618 承接。

### 2026-12-24T20:20 C-606 交回（s3-fuse，`lane/C-1216-606-backends` @ `f10e7f9792`，基 88b4dc5f31）
- 36 plan files +514/−3549；对 8250 merge-tree clean。
- `-Changed` run `20261224_194253_6728_z17i`（树 128e14d，base 130c；host plan 37.8 s 跑完、摘要 seat-1 拷回）：`[SUMMARY] total: 938, pass: 917, fail: 21`；`[NEW] 0 new red(s) against promotion 345, 0 more owned by a standing card`；21 红全为 345 表内同名行；128e14d→f10e7f 只多 8250 的 4 个 internal 文件（vmap 16 行卡表+记录），test/plans 与源码无差异。
- staging 来源告警原文（启动时 GH 短断）：`the staging's integration was not compared with the repository's: git ls-remote origin failed ...` / `this run still measures the tree it was given; it does not claim the staging is the repository tip.`
- 展开：raw 1481→1289（−192，142 合并组+删 3）；expanded 1767→1764；合 1224-25 后对 848：1482→1290、1768→1765。
- 点名/基线：36 计划基 88b4 run `20261224_185153_…03i7` 1729/1675/48/5；后 81d run `…pklf` 1726/1671/49/5（49=48+瞬态 `linear.faults::modulo_by_zero.prl`，点名复跑 45/45 pass）。
- 规则 29：expect_*/verify_script 改动 0；desc 84 组（83 合并说明 + 1 组 `var.append_in_arm_copies_verdict` 引用更新），清单 `D:\Temp\c1216_606_rule29_desc.md`。
- guards 0/0/0/0（internal 80102/85000）；AST/doc-links run `20261224_201539_45084_8srm` exit 0；traces 7 commits 0 traces。
- 卡待落点后关。

### 2026-12-24T20:46 C-608 范围收窄、C-625 开卡
- **C-608 本次交回**：① 14 个非重叠计划 `--trace` 133 条改验语义（去 `graph=`、nodes/regions/计数、内部图名/布局；逐条旧/新/依据；`tiles.plan.toml` 3 条不动，C-606 重叠）；② 诊断口径定稿（`expect_diagnostic_name/code/line/column`，文件需时 `expect_diagnostic_file`、cause 用 `expect_cause_name`；只留诊断名+行列、删整句）先代表计划验证；③ 图结构/整段文字只交分层清单。exact 1666 / out=== 595 / 图 596 转换不做 → 开 **C-1216-625**（after C-608）。
- s3-fuse 盘点（尖 f966，625 plans/9176 entries）：`--trace` 136 条/15 plans（14 非重叠=133）；`expect_stdout_exact` 1666/232；verify_script `out==='…'` 595；verify_script 2395；已有诊断字段 1482。

### 2026-12-24T21:06 C-608 读数与换底重跑；C-1216-625 已开
- s3-fuse `s1r6`（f966 + 9 文件未提交；14 计划 952/879/72；literal_context 91/4、42 条改动全过；72 红中 22 不在 345 表＝退枝前红）→ 换底 `09e8616000` 重跑 15 计划（showcase_s2 slow 单跑）+ `-Check ast-hashes` → 纯测试改动走快车道；分层清单 `D:\Temp\c1216_608_layers.md`、规则 29 表 `c1216_608_rules29.tsv`（175 行=133+42）。**C-1216-625**（after C-608）已开。

## 2026-12-24T21:19+08:00 关卡 C-1216-618（895a389ec8）：随 C-1216-482 同枝落 177ab30b5a；读数为 [NEW] 0

## 2026-12-24T21:19+08:00 关卡 C-1216-606（412b4f1ca5）：1224-26 批落 177ab30b5a；读数为 [NEW] 0

### 2026-12-24T21:18 1224-26 批落 177ab30b5a
- C-606（412b4f1ca5a7）、C-618（895a389ec88c）、C-611 同批落（078a7c015e46）；C-606/618 已关。C-608：新尖 34192 读数 15 计划 952/901/50/1，50 红全在 346 表（not-in-346=0）、旧 22 红已随退枝转绿；slow r2 跑中，完后最终交回→1224-27。

### 2026-12-24T21:34 C-608 交回收下；C-567 派 s3-fuse；C-624 换底
- C-608 枝 lane/C-1216-608-semantic-assertions @310e136615（基 34192a3a46；9 计划 +159/−322）：fast 952/901/50/1（50 红全在 346、not-in-346=0、旧 22 红转绿）、slow r2 showcase_s2 10/10、AST 6277/0 stale、plan-fields 0、guards 0、traces 1/0；133 trace（93 changed/40 unchanged）+42 literal 表收下 → **快车道**（seat-2 排 C-533 后）。C-567（S5f 闭包入口）派 s3-fuse 就地切枝（s3-4-capture 树）。C-624 换底 a9359fccdf 单笔 on 1cef094868（kernel-tidy 读数中）。

## 2026-12-24T21:36+08:00 关卡 C-1216-608（520f2949ea）：快车道落 520f2949eaef（21:36：merge 枝 310e136615→93195c49f9a9；9 计划文件 +159/−322，0 编译 0 计划读）；fast 952/901/50/1 全在 346、slow r2 10/10、AST 6277/0；卡关 --commit 520f2949eaef

### 2026-12-24T21:50 C-608 关（520f2949eaef，快车道）；C-630 开；C-609 派 s3-fuse（630 后）
- C-608 已落 520f2949eaef（merge 93195c49f9a9；0 编译 0 计划读）。C-630（快层瘦身 + cores 声明按实测，D-149 一/二）s3-fuse 先做；C-609 随后。

## 2026-12-25T00:44+08:00 关卡 C-1216-630（1949e243cd）：快车道落 1949e243cd：快层瘦身；race 11 条缩到 ≤1s 验同一语义且改坏仍红；改前/后 CPU 秒与仍超 1s 名单在 history；-Changed 对 346 无新红；guards/AST/traces 0

## 2026-12-25T05:13+08:00 关卡 C-1216-609（c1c58870fa）：handback e02385db96: no compile (42 files); named 136/136 PASS; -Changed 1354/1032/15/305 = 14 old reds all in 348 table + NEW=1 node_kinds (C-698 base drift, cleared once C-698 landed); compile/rulesets+smoke 125/73/0/52; known_fail 3->2; 126 assertions unchanged; rules 29/30 evidenced

## 2026-12-25T06:50+08:00 D-1225-67（C-694）：定调用者一侧、被调不动；先对账三问；C-607 交回
- **裁定**：二选一**定调用者一侧，被调一侧不动**。依据 `exec_plan.h` Handoff 一节（约 1106–1121）：交接把一份引用移给被调形参，要么调用者自己的底数、要么调用者为这次调用先取的副本；形参到了归被调、最后一次使用时还掉 → 被调值 1 的 GiveBack 带 returnsBase 是**对的**；循环持有底数不归本帧，交接只能给副本、不能移底数。**动手前把账对上**：调用者起手 2、被调 Retain 后应 3、node2 之前却读到 2 → 进被调只有 1；Retain(count=1) 已在表里，少掉的一份不是没生成而是没执行或中间被谁还了。从进循环起列对象每次加减（哪行/哪帧/前后几）；三重点：①Retain `usesProduced=1` 给谁用；②Handoff 的 returnsBase 是否 1（是=移走循环底数）；③settle 换状态是否先还旧底数而参数还在用。**不许无解释多 Retain 一份**（正常路径漏，C-700 那类）。自检加跨调用账：每条交接行有对应副本或移本帧底数；循环持有值出现 returnsBase 交接 → 报错点名。验收：7 条转绿；counts 下 N 与 4N 存活对象数相同；四后端。
- **lane-graph-fuse 新发现**（run `051413_46328_gmlo`，对象 ffe40）：caller 同一对象两个 value——`value=53 node=53 slot=40` loop state（`Retain count=1 usesProduced=1`，line 2918）与 `value=0 node=26 slot=1` 实参值（`GiveBack count=1 rb=1 rs=1` → `give before=1`，line 3249）；callee `value=1`（`Retain1`、`GiveBack copy`、`GiveBack base`）。其表述：caller 为实参 value0 少 Retain 一份、value0 以 base GiveBack 把 loop base 当实参 base（缺 Handoff copy），修点 `planRefRows`/`planValueUses` 实参 handoff 对 loop-state 同对象值 Retain copy、returnsBase=false（参照 3110–3124 external）。已令其按 D-1225-67 三问答全再改。
- **C-607 交回**（lane-fmt，`f0c325c547`，基 0c766；32 files +4819/−3187）：faults 4→1（160→155 entries、483→478、75 cases、26→21 slow；5 `.tf` 重复删，旧期望未改），终态 478/478 PASS（run `052014_19324_au5p`）；para/core 112=110 pass/2 skip（run `051524_16440_khhv`，-Tier all -Backends all）；删 refleak/lease-width 计划，8 条迁 para/core；-Changed（348 表）3504/1169/7 全在表 NEW=0；AST/traces/guards/plan-fields 0；moved-entries 9027→9014（0 added/7 removed/121 moved）；load 42–46 非安静读数。已令换底现尖、对 349 表重跑 -Changed、faults/para/core 重跑后再排批。`internal/backlog.md:1984` 旧 box 文案由协调者改。
## 2026-12-25T07:45+08:00 C-692 的 NEW=1 归因 → 开 C-706（869→870 断言过期）；C-607 换底读数齐走快车道；lane-fmt 接 C-657
- **C-692 重跑 `15632-20261225052347` 失败归因**：枝 `8059ca96b5d9`（基 `6db54ec1af`，换底自 c8f1245ac2/基 35c90df；rebase 无冲突、树净，9aebb304ad 已在尖）。`-Changed` 7110/4748/60/2302（`reading_record.dirty=0`、`[TREE] clean 0/0`、doc-links 0；`__cmc__` 红已消失）；60 红 = 59 在 349 表 + **NEW=1 `modules.stdlib_registry :: registry.verify_ops`**（实际 `the declarations agree with the 870 registered operator overloads`、期望 869）。**归因：C-609（1224-42）在 820f 基写 869（当时对）；C-666 `e3b665b137` 新增 1 个注册算子（nn.cml conv2d shaped 声明等）后实际 870；349 pin 上 C-609 还没落（C-609 是 pin 后 1224-42）故 349 无此断言未报，换底后才露**——不是 C-692、不是 C-666 待改。点名补跑 `054222_46044_kawz`：`camel_home_that_names_nothing_is_an_error` PASS + 四 `entry_capture_heap_array_survives_gc_*` 全 PASS（--gc-stress safepoint=1，stdout 精确 24/3/42），5/5，树净。**开 C-706**（red-tests，p6-audit）：单独枝改 `stdlib_registry.plan.toml` 869→870（规则 29：实际输出 + C-666 e3b、精确值非放宽），纯测试 1 行走快车道；落点后 C-692 换底重跑 `-Changed`（应 NEW=0）再排 1224-47。C-675 已 rebase 到 `300fd90e24` → `4366759650`（未动源码）待续。
- **C-607 换底补读数**（lane-fmt，`3ea9bfc20567`，基 `9d56c3a19f`，32 files +4819/−3187；树净）：`-Changed` 对 349 表 `052544_11192_is0r` 3504/1169/7/2328，`[NEW] 0 new red(s) against promotion 349`，7 红全在 349 表内仍红、vanished 0（loops.hof_compact_element_view.fvm、loops.discrete_loop_state、loops.collect.shapes.fvm、entry.error_json.fvm、runtime.graph_draft_ledger.never_rises、runtime.block_scheduler.the_block_answers_through_a_scheduler、runtime.block_identity.a_body_names_its_content）；para/core 110 pass/2 skip；faults 478/478 PASS；AST exit 0/doc-links 0；guards 0；plan-fields 0；moved-entries 9026→9013（0 added/7 removed/121 moved）。**已交 seat-1 走快车道**（纯测试批，与 1224-46 C-685 编译批并行）。
- **lane-fmt 下一张 C-1216-657**（frontend-dedup，`after C-1216-624`）：先读 C-554 交回与三处求键位置、定清单，C-624 落点后换底开工。
## 2026-12-25T05:55+08:00 关卡 C-1216-607（338ba9c73b）：handback 3ea9bfc20567: faults 4->1 plans (478/478 pass), para/core 110 pass/2 skip; -Changed vs 349 table 3504/1169/7/2328 NEW=0 (7 table reds still red); AST/traces/guards/plan-fields 0; moved-entries 9026->9013

## 2026-12-25T08:20+08:00 C-607 落 `2214891ffb`（关）
- C-607 纯测试批落 `2214891ffb`（seat-1 快车道，merge `0ef5f06cf9a5`，parents `bef0623faf7a` + `3ea9bfc20567`；32 files +4819/−3187 与枝自身一致）。过程：第一次在 `7a91276aa1` 起被推前拒 exit 3（尖移 `bef0623faf`，C-685 落且碰 build inputs）→ 复位重起 exit 0（builds 1、100.7 s、total 323.1 s、pushed yes）。交回：faults 4→1 plans（478/478 pass）、para/core 110 pass/2 skip；`-Changed` 对 349 表 3504/1169/7/2328 NEW=0、7 红全表内仍红 vanished 0；AST/traces/guards 0；plan-fields 0；moved-entries 9026→9013。**C-607 关**；lane-fmt 的 C-657 仍等 C-624（现先做 C-572 段一）。
## 2026-12-25T06:30+08:00 D-1225-72：tools 三卡 707/708/709（甲同车道一趟、乙清事项机制、丙重启未送达）；C-625 归 test-tidy 空车道；C-705 并入 C-693
- **tools 线（常驻线空）开三卡**：**C-707**（甲）构建机同车道只留一趟运行：`camel-remote` 起新一趟时同工作树、同分支、进程还活着旧一趟先 `-CancelRun` 收掉再排并打印收了哪趟；两趟并行须显式参数；登记里进程已不在的行不再列成“起步中”（现撤回的挂 20 分钟）。验收：自检两条用例、真实车道各试一次。**C-708**（乙）清旧事项机制：删 `scripts/work.mjs`、插件 `items.js` 及只被它们用的代码与文档；`internal/work/README.md` 改写成只讲线与卡；`internal/backlog.md` 先列尚未转成卡的未完成条目交决策者看、点头后再删；删前逐个查引用。**C-709**（丙）DSH 重启时未送达的派工正文：重启后补投或状态里标未送达。按序甲→乙→丙，同一条车道连做。
- **派工**：C-707 → 空闲的 lane-exec-unify（`lane/C-1216-707-one-run-per-lane`，从 048ea56b7587 起）；C-625（test-tidy，整段文字断言改验语义，分批交、一批一合、纯测试快车道）→ 接下来空出的一条车道，**普通线往后排**；C-572 段二先挂起（等 lane-fmt 段一落点/接口名）。C-705 卡面写“并入 C-693（同枝）”；lane-frontend-typing 绑定已改 C-693。C-685 第一段与 C-607 决策者抽查通过、收（C-607 已关；C-685 两段一卡留开）。
- **C-706 已落** `048ea56b7587`（merge `08ab5b366a34`，parents `3391d695d3`+`7f13255bf5`，no compile 1 file +2/−1；读数 run `055945_36784_oq5y` PASS 1/1）→ 关；C-692 换底到现尖重跑 `-Changed` 对 349 表 → 1224-48；C-682 → 1224-49；C-569 → 1224-50；C-702 换底后 → 1224-51。
- **C-702 交回**（lane-fact-layer，`lane/C-1216-702-run-closure-captures`@`9c21a4947da`，1 文件 `graph_walk.h` +10/−0：`forEachRunTarget` 跟 `graph.staticGraphRefs()`，即 `Program::traceGraphs` 读的同一张 `kGraphRefStatic` 表；未回退 `reachableGraphs`、未动 `resources.cpp`/`resident_capture.cpp`；`-Changed` run `055748_42220_z6lz` 2220/869/7/1344，7 红全 349 表内 NEW=0；host_mirror 单点 1/1、`host mirror captures verified`；06bba0bfa9 三例 3/3；直测得 h0 9 图/2 dl/0 captures → 18/4/1；`-Check all` 28 跑 25 绿，3 决定位红（conformance/model-generators/gate-static）与 walk 无关，model-generators/gate-static 在基 f2c2c02295 同红同文；规则 29 未改、规则 30 同一张表）。已令换底 048ea 重跑 -Changed → 1224-51；C-702 落点后关 C-639。
## 2026-12-25T06:45+08:00 D-1225-76：C-692 抽查收（已关 `562a748409`）；351 起法放宽（任一落或 07:15）；p6-audit 接 C-625 补 test-tidy 席位
- **C-692** 落 `562a748409`（merge `edc0e49593fd`，parents `528f474c50`+`6f5533215c`；13 文件 +292/−123；merge-batch 判 10/13 文件进编译、build 24.7 s、total 310.5 s）；**关**；D-1225-76 一抽查收（入口函数值四后端同一处绑捕获、指针用时从根取）。
- **351 起法放宽（D-1225-76 二）**：不再死等三件落两件——**C-693/C-700/C-682 任一落到 integration 即起**（当时尖上起）；**到 07:15 一件没落也起**。起时尖上已有 C-548/C-609/C-685 第一段/C-607/C-692。pin 当时尖、baseline 349 红表 118 行、`promote.mjs start --publish --jobs 16`；**seat-1 专责**，seat-2 不另起（seat-1 编批时由它交代后换手）。
- **test-tidy 席位**：lane-p6-audit 改绑 **C-625**（`lane/C-1216-625-assertions-semantics`，dev/test-tidy/C-1216-625）；C-675 读数收尾后立即开第一批，分批交/一批一合/纯测试快车道。
- **重复起批（06:30）**：C-569 的 1224-49 两席同时起（同枝 `97057f3d20`、同尖 `562a748409`、同 merge-tree `f867955f3132`）。裁：**C-569 由 seat-1 落**；seat-2 停手并结束自己的 merge-batch（只动自记 PID 44232/14960，log 只到 `format` 6 行、未到宿主未 build 未推；临时 merge 提交 8aa9f08acc 弃、座位复位 562a、porcelain 0）。此后起批前先报批号+枝+尖、看另一席是否同批。
- **C-694（D-1225-74 之后）**：value38（`node39 slot29 kind=Handoff rb=1 rs=1 loopOwned=0 prodAt=1 keptAt=0 incoming=0 loopPos=-1`）与 value53/value22/value0 同对象 ffe40；无新造 base 却按 produced 记 → **先定 case 二**：计划生成处（node39 位置）补 Retain 行，不动 Handoff rb 判定、不动 value0 GiveBack、不在 settle/登记补；先只读打 node39 的计划记录（算子/图/call/operand/为何 produced）坐实；若 node39 真分配新值则停报。
- **C-569** 1224-49 由 seat-1 落；seat-2 等 C-682 换底 562a 新 sha 作 1224-50；C-702→51、C-699→52、C-664→53、C-700→55。