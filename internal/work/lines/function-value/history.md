
## 2026-12-23T17:17+08:00 关卡 C-1216-480（970237e36a）：模块缓存载入四条判据（次序无关摘要/单元段字节/显式起始号/无嵌套）各有用例；合 970237e36a

## 2026-12-24T01:12+08:00 关卡 C-1216-508（3084d16294）：C-508：unit_body_load operatorsFromBody 空表含义分开；落 1223-3

## 2026-12-24T01:22+08:00 关卡 C-1216-504（d296cd4913）：C-504：graph_space::library_gradients_do_not_pile_up 期望 <400→<=700（放宽，D-1223-146；300 轮固定 557 版本/62 程序）；命名 slow PASS 3.48s；直跑 rounds=300 total=1725 programs 62/62 versions 557/557；100/300/1000 皆 62/557 固定；holder final entry=1/277 provisional=0/0 held=58/237 external=95/900；未归属 1 = CSE transpose ruleset module-root（225 graphs，堆标记，holder 报告口径缺口）非泄漏，provisional __root__ 终局清零；counter-proof 1379 红已撤；落 1224-1 d296cd4913

## 2026-12-24T05:18+08:00 S2 已落地核实、线序更新（S3/S4 亦已落；S5 进行中）
lane-nvm-residual 只读核 `0c681053f4`：§6.2 S2 判据逐条成立（`GraphId *refs_`/`span<const GraphId> refs` 0；`refs_` 已是 `GCGraph**`、`refs()` 返图值；规则/读/事务三处 `program->graph(` 0、`Handle` 建时解析存 `publishedGraph()`；`graph.h` 26 处 `GraphId` 全属编译/诊断/契约/身份名；`envtable` 的 `1b.rebind_direct_call` 原样绿 + `1c.value_rewrite_two_graphs` 在，340 表无 `tools.envtable` 红）——**S2 已于 12-23 17:11 落**（`19e281349e`，两笔 `6e6eb7bcd4`+`6ec6a889bc`；340 尖 `147ca17055` 已含），`line.toml next` 曾陈旧。顺手核：S3 已落（`envTableOfGraph`/`rebindCommittedEnvTables` 0；`tableForGraph`/`tableForEntry` 为过渡名、S6 归零）；S4 已落（`markHeldPrograms`/`holdsTarget_`/`rootEscapedConstantFunctions`/`takeGraphHold` 0）。**S5 进行中**：1224-8 落 `lane/C-1216-198-s5-function-base`（`fa4bc13dbe`，落 `ad53593185`）；现尖余 `function->program()` 34 处（16 文件）、`adoptProgram` 16、`producedHold_` 2、`collectGivenProgram` 3、`rebindProgramFunctionValues` 8。`line.toml next` 改为 S5 续。残留：`graph.h:28-29` 头注释仍写 refs “by GraphId”（说明债务，小笔改）；设计页 §6.2 的“现在”段为 S2 落地前描述，docs 侧待更新。

## 2026-12-24T06:33+08:00 C-198 S5 续首笔交回（`graph.h` 头注释；进 1224-12）
lane-nvm-residual 交回 `lane/C-1216-198-s5-cont` @ **`d3e3f7eaff`**（父 `ad53593185`；1 文件 `src/kernel/include/camel/runtime/graph.h` +6/−5；树干净；未推）：头注释把 refs 的 “by GraphId” 改成当前持有语义；旧句 `by GraphId; the Program` 在 src/docs `git grep` 0（余 4 处 `by GraphId` 是 builder.h/draft.h/specializations.h 的准确契约，未动）；`graph.cpp:3263` 同义注释本就准确未动。**读数**：点名 run `20261224_052131_55420_ka0r`：`tools.envtable` 8/8、`modules.graph` 36 pass + 1 既有 known_fail（`view_node_count_builds`）、reds 0（total 54/pass 44/skip 9/known 1）；changed `20261224_055813_57824_2w0b`（`-Tier fast -Changed -ChangedBase ad53593185`）：total 2174/pass 875/fail 7/skip 1292，**7 红全在 340 表、new=0**；该趟等测试位 1200 s、plan 1371 s。规则 29 无、规则 30 无 helper；guards 0、AST exit 0、doc-links 0、commits traces 0。**收下、不换底**（merge-seat 对现尖 `6215a1b506` 预检；`d3e3f7eaff` 作 pin 不再动），进 1224-12 第 5 条。**S5 续**：等 1224-12 落点后从新尖新开一枝（`lane/C-1216-198-s5b`），按依赖序小步做（`adoptProgram` 余 4 处→`Function` 去 `program`→`GraphIRPass` 产物→`made` 记录→入口换函数值→`equals/why_not`），`tableForGraph/tableForEntry` 留 S6。

## 2026-12-24T11:36+08:00 C-198 s5b 落 1224-17（pin `8dbe803e03`；落 `b4f58db449e4`）
lane-nvm-residual 交回 `lane/C-1216-198-s5b` @ **`8dbe803e03`**（基 `bc37444076`；3 笔 `eb2b3f462f`/`1f777ca804`/`8dbe803e03`、25 文件 +658/−343）。`function->program()` 消费点 55（基 69，减 14）；`programOf(` 27 处未动。changed run `20261224_100546_56832_egk1`：9604=5784/62/3757，**new=0、gone=4**（`modules.onnx/cc_backward_export.ort`、`export_each_map`、`export_each_map_dynamic`、`export_each_range`；该 4 条由 C-537 修复）；点名 `-Tier all` run `20261224_092044_60232_a5oi`：745=583/31/129，new=7 全 slow（3 条既有、2 条同因 `std:struct/last_arr`、2 条改前读数 run `20261224_093723_58976_k6e5` 在基上同败）；末趟 2 例 run `20261224_102946_35296_lkma`：112=0/2/110，两条在基上同败。guards 0；无 .cml 改动；traces 3 commits/3 read/0（process-traces 报告项既有红）。规则 29：`test/passes/test/graph_release.cpp` 的检查改看 `GCGraph::madeByPass`（非放宽）+ 说明行 `docs/design/module-cache/environment-table.cn.md:122`。**落**：`a6b8a24d02` → `b4f58db449e4`。

## 2026-12-24T13:08+08:00 C-1216-198-s5c C 完整版绿（lane-nvm-residual）
枝 `e9c37ba69c`（amend 后；`Program::rootTable()` 根图无表项时取 `subGraphs(*root_)` 模块表；ONNX 特例撤；`createImpl` 回退恢复）。run `20261224_130803_42584_w571`（Release/fast，7 份计划 12 红）：`export_transform_refused_by_name` 绿（ONNX 特例撤证明 gfn envTable 非空/闭包完整，C 覆盖 ONNX）；`modules.graph::txn_replace_and_commit`、`neutral_elements_by_a_camel_pass` 绿（C 覆盖 graph）；`compile.equality` 无红。12 红=ONNX 8（343 表内）+ held 4（尖上 `20261224_125528_53296_nkmy` 同名同红；C-570 修后应绿）；相对尖新增=0。在跑 changed/guards/AST/traces/交回（规则 29：顶层函数值 used bindings 补表，7 计划内无期望改动、equality 无红，单列说明）。

### 2026-12-24T20:20 C-623 卡扩至 17 行；退枝已备（只备不合）
- 347 离线比对（见 defects/history 同时点）：`compile.rulesets` vmap 8 案 + `vmap_rows/vmap_rows.row_reduction.nvm`，nvm 9 条 SIGABRT；**C-623 补 `vmap_rows/vmap_rows.row_reduction.nvm` 行、卡文改 17 条**（卡表 17 行）。
- 退枝 `lane/C-1216-623-revert-c566` 基 8250 尖 `dbc60ce40d`（3 笔 revert：e4e3e4a67b←9253a05bcb、2ddd696b85←18e02a7a1f、dbc60ce40d←e11199950c；13 文件 +111/−199）；merge-tree 对 8250 rc=0（tree 084f2ac85b）、对现尖 6c09 rc=0（tree 7302ccd44f）、对 C-565 真实尖 0a7ce24c0d rc=0（tree b8c83cca11）；C-565 文件重叠 0、无 API 依赖、e111 行为风险。只备不合，等“合退枝”；时限 ≈20:38。

### 2026-12-24T20:46 C-623/C-566 重进枝准备（nvm-residual）
- 退枝落 `2e7bc2560a`；重进枝基它（**不用 `e11199950c`**：它比 130c 落后 143 笔）：revert 3 笔的 revert → `2ce816441a`（vmap 修：Function 入口回源 program/graph；vmap_operator 取 `built.program->envTables()->table(moduleKey)` 并断言不退回）+ `e35bc84e93`（`closure_table.h` 的 `closureTableFor`；jvp_operator 两结果/liftTransposeKernel original 断言、split forward、transpose `transposeMemberValue`；**first_with copy 保留 18e 原样未动**——拿不出源表必错证明，不为表齐反转 18e）→ merge `a29a268492`（C-622 修）。
- C-623 修真因（`yn3h` 95/0/14，16 条 + `vmap_rows.row_reduction.nvm/.fvm` 全过）：`buildVmapGraph` 用 `GraphDraftGroup closure(context, function)` 建在闭包副本程序（只含函数值可达图），vmap 新图 direct call 目标（owner program 的规则/辅助图）不在组程序 → NodeVM `NodePolicy::onFunc` invariant 1034 → SIGABRT；fvm 不查表。修：Function 入口改回源函数 program()/graph() 建 group。

### 2026-12-24T21:06 C-566 重进枝就绪；C-623 卡保留
- nvm-residual 重进枝 `lane/C-1216-566-vmap-reentry` @ `78b1197c85`（基 2e7，3 笔 revert 的 revert + `958e264572`(vmap) + `ac49ef8b90`(jvp/split/transpose 表) + merge `a29a268492`；对 0ad760 rebase 净，18 文件）→ 四计划四后端点名绿 + `-Changed` 对 346 表 NEW=0；C-623 卡（卡表 17 行）保持到重进落点。348 已发布新表 346，重进读数可开（host -QueueOnTreeLock）。

## 2026-12-24T21:19+08:00 关卡 C-1216-564（3a9f2bfc14）：1224-26 批落 177ab30b5a；读数为 [NEW] 0

## 2026-12-24T21:19+08:00 关卡 C-1216-565（9418b107b2）：1224-26 批落 177ab30b5a；读数为 [NEW] 0；5 条 stream_fuse 转绿

### 2026-12-24T21:18 1224-26 批落 177ab30b5a
- C-564（3a9f2bfc14bf）、C-565（9418b107b240）落；两卡已关。C-617 交回（lane/C-1216-617-defun-reachable @9d4aa1426f，基 09e8）：改法 (b) 落地、点名 3/3 PASS（346 表 impl_body_effect 行 fixed）、-Changed 25 红全在 346、[NEW] 0、guards/traces/doc-links 齐、规则 29 = 0 行、规则 30 两数；已收→换底进 1224-27（C-617 在 defects 线，历史记 defects）；C-617 真捕获 float 闭包探针绿、不开新卡。

### 2026-12-24T21:34 派工：C-628→p6-audit（tangent-tuple 树）、C-563→graph-fuse（C-544 交回后）、C-567→s3-fuse（s3-4-capture 树）；C-608 收下走快车道
- D-147 C-628（变换交回函数值接到底）交 p6-audit；C-563 交 graph-fuse 候 C-544 交回；C-567 交 s3-fuse（S5f）。C-566 读数 46324c4c8b h8w4 267/15 全在 346 → 等 -Changed。C-554 fmt 读数 21:19 起（16608 运行）。C-564/565 已落已关。团队上限 16 满、不能 spawn（已报 DM）。

### 2026-12-24T23:40 D-1224-162 一/二：C-566 续卡 C-651 开（不关 C-566）
- ① rebindProgramFunctionValues 无表退 rootTable()→匿名函数图拿主程序表查错模块；先写用例（库返匿名函数、内层再套、按名调库私有函数且主程序同名、过变换再跑）；修：表沿持有关系下传、走不到报错无默认表（closureTableFor“不回退”同规则）。② 闭包漏直接调用目标应在 walkFunctionGraphs 补齐；vmap/jvp 同路；liftTranspose 只留闭包路；完成条件 program->graph(from) 0 命中未满足。派 nvm-residual（C-567 后）。
## 2026-12-25T00:22+08:00 关卡 C-1216-628（6556c96ae8）：1224-28b 落 6556c96ae8：when_overloads 未选转换修；Debug 断言回归归 C-648 另卡；读数 new=0

### 2026-12-25T00:56 D-1225-10：C-672 来源更正为 C-557，派 rule-engine-b
- 来源是 C-557（`9785a4d1fc`/`0ebd8c1b0d`，1224-28 落 6556c96ae8，00:21）不是 cab08799ff；350b pin `d9dcc65e` 在它之前，故没看见；已核 `9785a4d1fc`、`0ebd8c1b0d` 都不是 d9dcc65e 的祖先，d9dcc65e 上期望仍是 `scope 'step'`。step 收一个没写资源子句的回调→资源泛型模板，图名变实例名；实例名该带实参但带错了：instantiateGeneric 拼 typeText 时，流的绑定已只写资源子句，回调的绑定却落到 `bound->toString()`。改法：回调资源绑定走同一支只写子句、名字即 `step<pure>`，两支合一，凡资源变量都这么写；`bindingsText` 与实例的键保持原样（只在资源上不同的实例名仍分得开）；期望按规则 29 改 `scope 'step<pure>'`，并搜别处整函数类型实例名一起改。派 **rule-engine-b**（C-557 原车道，不排 C-651 后）；下趟晋级不等它，卡表已登记（`2026-12-25-promotion-reds-cards.tsv`）。

## 2026-12-25T01:17+08:00 关卡 C-1216-567（422dcda0d2）：1224-29 落 422dcda0d2：@f8d243283e 函数值 S5f 运行入口按 program 取闭包（fvm 5+nvm 6+jit 2+exec 1 点）；410/399/10/1 NEW=0、AST 6287/0、guards 0、traces 0

## 2026-12-25T02:30+08:00 C-1216-651 落点（7c0e306920）：rebind root-table fallback restored (4cb9) + vmap direct target (7b29); vmap/jvp/rq3+probe SIGABRT=0; NEW=8 all carded; guards/AST/traces 0

**C-651 落点 7c0e306920（02:30:10，seat-2 单枝批，基 0a3b4360f7，parents 0a3b + `7b2932c9f7`）**：`lane/C-1216-651-vmap-direct` = `4cb9dd4d0a`（rebindFunctionValuesInSlot root-table 回退恢复，program.cpp +24/−178）+ `7b2932c9f7`（`git checkout 30b4d995dd -- src/stdlib/transforms/vmap.cpp`，vmap 回到源值自己的程序/图表，+12/−11）。读数：`20261225_020712_48948_s9kn` 704 总/659 过/44 红/1 known，SIGABRT=0（vmap 族、jvp 四后端、新例 function_value_closure 全绿）；`20261225_021246_36048_m8cl` 4/4（rq3 三条 + probe.n4_accept_chain.fvm）。对 347 NEW=8 全已认领（C-674 6、C-651 慢层 2 登记卡表、transpose .jit/.prl 基红），无新增崩溃；guards 0、AST 0 文件变、traces 0；规则 29 不涉、30 单一路径。**348 那 62 条 rebind 族 SIGABRT（`rulesets.transpose::extent_product#1009 … __g_598__#1010`）由此修**；C-673/C-594 的 -Changed NEW 同族为基红。落尖原样核：`holdClosure(` 0、`closures_` 1 注释、gotovm/vmap 对 30b4 diff 0。
**02:36 D-1225-33：C-651 重开 + 开 C-682（卡表两慢红改归 C-682）**：C-651 落点 7c0e 内容对，但余项未做、不关（已恢复卡）；新卡 C-1216-682 接三样：① 重绑时不给默认表——先列全没有表的函数值从哪里来（348 红表=现成清单），每处产出时带上表，最后才去掉默认表，**顺序不能反**；② 卡表 `transforms` 的 `vjp_api.the_two_tables_are_compared` 与 `modules.autodiff` 的 `benchmark_gradients_vs_torch` 两行已改归 C-1216-682。另：`modules.autodiff` 的 `loop_residual_grad.tape` 归 C-674（失败文本=资源后缀进了类型实参，`last` 的实参被当成流；卡表已加行）。另：动求导或变换（autodiff 规则/规则集、transforms）的枝，交回前点名读数须含 `compile/rulesets` 与 `benchmarks.smoke`（D-1225-33 四；已写进 merge-seat.md §2）。
## 2026-12-25T03:12+08:00 关卡 C-1216-672、C-1216-673（1224-32 批，5d1dfa82fe）
- C-672 `338c263610`（base 36427e2224；-Changed 5538/26 fail/NEW=0；target 2/2；规则 29 三条：`compile.effects_syntax/uses.unnamed_function_param_graph` + gpu scope 两条，依据 design principles 5.2/3.3；30 一处）；C-673 `f874cf15eb`（-Changed 7092/64 fail/NEW=0；compile/rulesets+benchmarks.smoke 点名）；两枝均核入 5d1dfa82fe。配 C-653 `3dc3b18152`。
## 2026-12-25T03:10+08:00 关卡 C-1216-672（5d1dfa82fe）：resource instance name = the clause, not the whole function type; defun 3 + gpu_scope 4 back to green; -Changed 5538/26 fail/NEW=0; target 2/2; rule 29 3 entries; 30 one place; guards/AST/traces 0

## 2026-12-25T03:10+08:00 关卡 C-1216-673（5d1dfa82fe）：the pipeline hands the function value with its captures to the executing pass, not constants; 3 examples pass; -Changed NEW=0; compile/rulesets+benchmarks.smoke named; rule 29/30; guards/AST/traces 0

## 2026-12-25T03:42+08:00 旧枝存档并删：C-551、C-623（无人做、落后 100+ 笔）
- `lane/C-1216-551-rewrite-ok-ownership`@415100b4c100（rewrite `module.cpp:2677` makeOkAt leak 1；卡 C-551 留开）→ tag `archive/lane/C-1216-551-rewrite-ok-ownership`，删本地枝；`lane/C-1216-623-vmap-batch`@e35bc84e9306（C-623 旧尝试；真修在 nvm-residual 的 C-566 重进枝 `lane/C-1216-566-vmap-reentry`@78b1197c85，未落）→ tag `archive/lane/C-1216-623-vmap-batch`，删本地枝；均无工作树占用，不碰远端。
## 2026-12-25T03:57+08:00 关卡 C-1216-671（1224-36 批，e4267c048b）
- 枝 `lane/C-1216-671-open-callback-external` @`a4be1639fa24`（基 cda2d7a8af；1 笔，6 文件 +159/−38）。修法：`BodyReach::openCallbackReach` 把开放回调占位与 own reach 分开；`footprintOf` 先存 own 到 `inferredOwnResources_` 再合 callback；声明检查与 origin 搜索共读 own；host 实例只排 host 解析回调类；fixpoint own 取并。最小例修后 `err_pure_open_callback_direct_external` 被 `Builder::checkInferredResources` 的 `sem::covers` 拒（`UsesPromiseViolated 0x030001F1`，声明 8:1，来源 at 10:13 直调）。读数：目标 29/26/0/3 reds 0（`20261225_031439_56136_mbpu`）；rulesets 95/49/0/46；smoke 30/24/0/6；-Changed 5380/3409/18/1953，18 红全在 348 表；AST 6295 0 stale；guards/traces/doc-links 0；规则 29 0 既有期望改动（+1 新用例/1 AST 行）；规则 30 三点。
## 2026-12-25T03:58+08:00 关卡 C-1216-671（e4267c048b）：target 29/26/0/3 reds 0; rulesets 95/49/0/46; smoke 30/24/0/6; -Changed 5380/3409/18/1953 NEW=0 vs 348; AST 0 stale; guards/traces/doc-links 0; rule 29 no existing expectation changes (+1 case, +1 AST row); rule 30 three places

## 2026-12-25T04:05+08:00 C-698 开卡（349 新红 node_kinds_match_the_graph，疑因 C-672）
- 349（pin 6aa7d37a3f）唯一新红 `modules.graph node_kinds_match_the_graph`：kind 名 `prelude::map<int, int, (item: T) => U pure>` → `prelude::map<int, int, pure>`；疑因 C-672 `fc231e12586`（`isResourceBinding` 并 Function、typeText 对 Function 绑定只拼 clause）；对 base 确认后改码或按规则 29 改期望（写规范行）；lane-nvm-residual 先做，350 前交。
## 2026-12-25T04:26+08:00 关卡 C-1216-674（41a217b9d8）：13 target 13/13; plan 618/580/37/1; graph_facts rerun 15/15; compile/rulesets 95/0; smoke 30/0; guards/traces green; rule 29: two graph_facts expectation updates, basis same as rewrite_inline; rule 30 three places

## 2026-12-25T04:48+08:00 C-701 移到 function-value 线（D-1225-56 三）
- c2_training_cpu_cuda：348 二进制绿 / 349+ 红 → 这批带进来的；开 **C-701**，按 D-1225-56 三挂 **function-value** 线（它数下载节点上 Mlp 型个数，近期碰过这处的是函数值与放置两边）；线索 C-640 `ca95bf37fd2`（resident_flow 循环序列携带设备叶）与 C-672；不挡 350。owner 拟 lane-nvm-residual（C-698 交回、C-681/C-685 之后）；C-640 作者 lane-fact-layer 先给书面判断（是否 C-640 有意改下载/tiles 放置）。
## 2026-12-25T04:55+08:00 D-1225-57：C-701 判法（数实际搬运，不数下载节点、不看类型名）
- 新 5 条 = 1 条整个 Mlp + 2 数组 + 2 标量；旧 = 3 条 Mlp + 1 条成对。C-640 目的就是模型跨轮留设备，多半是搬少了（推测）。**用剖析传输计数**在 348 与现尖各跑一次定**每趟实际搬了几个叶子、多少字节、每轮几次**。
- **新的搬得不比旧的多、检查点与损失都对 → 改断言**：写成“训练各轮之间模型叶子不回主机，检查点那一刻每个叶子各一次”，依据 `values.cn.md` §4，不再写 `Mlp==3`。
- **任一叶子被搬两次 → 代码的错，修 `resident_flow.cpp`，期望不放宽**。C-701 done 已按此改写。
## 2026-12-25T04:58+08:00 C-698 交回（排 1224-40）；350 只等它
- 枝 `lane/C-1216-698-kind-name`@`8005e24492`（基 cf5cd5e1ea；`9fcbb75ab9` 期望、`8005e24492` argNames；未推、树净）。根因两层：① C-672 `fc231e12586` 有意把 Function 资源绑定 kind 名改成只拼 clause（`run<uses var console>` 两处已改，modules.graph 漏改）；② clause 拼 `toString(resources)` 未传回调 argNames → `item` 退成 `#0`。修：保留 clause-only，`builder_generics.cpp` 子句打印传 argNames；`bindingsText` 不动。
- 规则 29（`test/plans/feat/modules/graph.plan.toml:node_kinds_match_the_graph` 及命名注释）：`prelude::map<int, int, (item: T) => U pure>`→`prelude::map<int, int, pure>`；`prelude::fold<int[], int, (acc: U, item: match …) => U pure>`→`prelude::fold<int[], int, pure>`；`prelude::map<NodeKind, Node, (item: T) => U uses [item, graph::graph]>`→`prelude::map<NodeKind, Node, uses [item, graph::graph]>`。依据 `design-principles.cn.md:411`（5.2 实例键=模板+类型实参+常量实参；资源是类型的一部分）、`graph-model/model.cn.md:27`（实例名=模块+限定名+签名+类型实参+常量实参）；不是放宽（kind 列表仍逐项精确相等；回调形参与结果由模板+类型实参固定；第三处保留源形参名）。
- 读数：单测 green `042703_45988_pq8z`；换底后 `-Changed` `043358_18168_xrtq`：node_kinds PASS 97.12 ms、`total 5241 pass 3304 fail 18 skip 1919`，**NEW=0**（18 红均在 348 表）；guards 0 above、traces 0、AST 0 changed/0 stale。规则 30：一处（builder_generics.cpp clause 文本，旧无 argNames 的 toString(resources) 对 Function 已被带 argNames 的 SignatureText 取代；无旧路/无第二处诊断）。
- 排 **1224-40**；350 只等它（C-674/C-666 已在尖）；落点后关 C-698；1224-41 C-548、1224-42 C-609。C-681 在 lane-rule-engine-b；lane-nvm-residual 续 C-685（先）→ C-701（后）。
## 2026-12-25T04:52+08:00 关卡 C-1216-698（5c5429ad13）：clause-only kind names kept; argNames passed so uses [item, graph::graph]; node_kinds_match_the_graph PASS (green 042703_45988_pq8z; -Changed 043358_18168_xrtq NEW=0, 18 reds all in 348 table); expectations changed in 3 places with spec basis (5.2, graph-model 2.2); rule 30 one place (builder_generics.cpp)

## 2026-12-25T06:55+08:00 1224-44 C-691 落 `1bc7e3c08d`（关）；1224-45 C-681 等真补丁；C-692 本地尖 `8059ca96b5d9`
- **C-691 关**（1224-44 落 `1bc7e3c08d`；parents `f7bcb17219` + `f1821ad299`；`5efbc20c7d` 祖先 yes；基 03a4b9a44ffb；no compile 1 plan；moved-entries 9026→9026）。交回：1 文件 +8/−2 仅 `test/plans/feat/runtime/cost_probes_profile.plan.toml`（`opt::cse` 后显式 `rewrite::extract cost=rules::nodes`）；profile 2/2 PASS；`-Changed` 2 skip 0 fail；profile `-Changed` 2/2；rulesets+smoke 125/125；guards/AST/traces/doc-links 0；规则 29 未改期望、规则 30 仍只 rewrite::extract 一处；其观察开 C-704。
- **C-681**：`ls-remote` 该枝无新尖、本地仍 `e5de1081c3`（旧内容）；等 lane-rule-engine-b 真提交两处（豁免两种 `-Reserved -Kind merge` 活 + 拒绝语“用自己的工作树”）后给新 sha，seat-2 做规则 10 最小运行起 1224-45。
- **C-692**：本地尖 `8059ca96b5d9`（原 `212c8fce003b` 又变）；等换底读数（349 表 NEW=0、四 entry_capture、点名 `feat/modules/module_resolution` 的 `camel_home_that_names_nothing_is_an_error` PASS+树净）确认后 1224-46。
## 2026-12-25T07:35+08:00 C-682 交回 `68db05687f`（来源逐处带表、默认表去、两慢红绿、新最小用例）；换底对 349 表后算 1224-49
- 枝 `lane/C-1216-682-function-value-table`@`68db05687f`（基 9c90319b77；5 笔；24 文件 +557/−72；树净；C-594 枝未动）。
- ①来源：348 红表来源探针 run `031449_56836_dwzt` 命中 8 处——graph_encode.cpp:726 ×178、graph_runtime_support.cpp:1735 ×12、draft_session.cpp:367 ×5、split_reverse.cpp:153 ×5、camel_pass_applier.cpp:172/248 ×3+3、shaped_operators.cpp:200 ×3、pass.cpp:1146 ×2；按产出时带表修（clone 沿用来源表）；另补 `env_table.cpp`（提交重建表时按图的新 by-name 调用补 import 链；benchmark 慢红根因）。
- ②默认表：`program.cpp` 的 `rebindProgramFunctionValues` 对非根图不再退 root/enclosing，只有 root 自身取 `rootTable()`；无表守卫保留（`program.cpp:375` “which no table reaches…”）。最小用例 `test/cases/compile/transforms/with_grad_through_a_library_map.cml`（`transforms.with_grad_through_a_library_map.nvm`；`camel <case> std::macro std::nvm` 输出 `(2.012432638203464, [[-0.9786673, 0.9786673], [-0.48431402, 0.48431402]])`）在最终 changed 中 PASS。
- ③两慢红：benchmark PASS（`050252` 35.04s / `050801` 32.54s）、vjp parity PASS（`051341` 6.11s）；reader 补读 operator_table/operator_names 常量、循环列表及模板 `F::`；另加 `i32@1`、`int@1` 两行 engine-only 豁免（arrayConvertVjp，整数无切空间、无 jvp）。
- ④读数：`compile/rulesets`+`benchmarks.smoke` 全量 fast（`051511`）123/71/0/52；`-Changed`（`051855`）10058/5988/75/3995，`[NEW] 0 new red(s) against promotion 348`，75 全在 348（无 program.cpp:375/SIGABRT）；guards 0；AST exit 0 + doc-links 0（`053845`）；traces 0；规则 29 新用例期望按实际输出、未放宽；规则 30 新 by-name import 只在表重建一处补。
- 已令：**换底当前尖（b8ce953d08 之后）→ `-Changed` 对 349 表 NEW=0**、两慢红/新用例重跑、AST/traces/guards；**done④ 的 program.cpp:375/376 “图无表可达”最小用例**要落计划并写清（或写明等 C-702 的图/命令）；**done⑤ `appended=4→0` 留 C-688 对照复验，C-682 先排批、关等 C-688**。**注意与 C-700 同碰 `split_reverse.cpp:153`**（C-700 改 153/258 不造 Function），先落者定、后落者 rebase 两处都保留。排 **1224-49**（C-692/C-685 第一段/C-693 后）；然后 C-680，C-704 排其后。