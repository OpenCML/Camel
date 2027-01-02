> 2026-12-31 留存清理（internal 过行帽）：本文件 2026-12-30 前的条目正文已归档到 `Camel-Archive/internal/work/lines/refcount-default/history.md`（sha256 `b4ad7c9db6c56a0fec74858a02fbb865d14e268b3cb3ebdc9153902ce78c88ca`），逐字内容在提交 `7c3b5de1cb09a941be12c94ac9408416d5cf0a40` 及更早；本文件只保留 2026-12-30 起的条目，并在下面留下归档部分各关卡的标题行（`lines` 由标题行识别已关的卡），此后只追加。

## 2026-12-23T17:17+08:00 关卡 C-1216-466（27606bcfa1）：node_of 两条在计数模式转绿（5/5）；补 5 处 incoming 入口、共用施加行收成两处；默认 457 条 0 新红；105ab 合 27606bcfa1
## 2026-12-23T17:17+08:00 关卡 C-1216-450（322541cf51）：tiles/tensor/nn/onnx 对象按新值表示持有与显存块计数；计数模式该族崩溃为 0（V6c）；105aa 合 322541cf51
## 2026-12-24T02:47+08:00 关卡 C-1216-467（b90649ff35）：落 1224-3（落点 08d889480ad9，车道合并 b90649ff35，p2=eafafa0cff）；done 读数：d467 两例 autodiff.loop_element_tangent nvm/fvm pass（run 20261224_020226_21852_utvp 134/152）；ASan 无报告（noleak run 013258/013129，带 LSan 的既有编译期 leak 归 C-505/C-464）；计数核对最终 premature=0（n8f8/47wy，leak 22 既有）；program_form Count 绿（opt.camel_optimize run 013538_43376_g3cq，program_form pass；另 3 条 C-521 专属计数红另卡）
## 2026-12-24T02:47+08:00 关卡 C-1216-463（b90649ff35）：与 C-467 同处同修同落（1224-3 落点 08d889480ad9，车道合并 b90649ff35）；done：计数模式 program_form 通过（run 013538_43376_g3cq）、消毒构建无报告（ASan noleak 013258/013129，既有编译期 leak 归 C-505/C-464）、最终 premature=0（n8f8/47wy）
## 2026-12-24T04:57+08:00 关卡 C-1216-449（废：基线 43/43 全 PASS，不改源码；lane-prl-each 报）
## 2026-12-24T16:38+08:00 关卡 C-1216-505（31602255fb）：value_allocation 2/2 PASS（count_check stderr premature=0 leak=0）；perf.mm.gc_collections 6/6、perf.collections_fuzz 4/4 为 9d7153 基红→C-1216-602；ref.fold 慢层基红→C-1216-601；stress.mm.gc_collections 未跑（D-1224-111 四）
## 2026-12-24T16:38+08:00 关卡 C-1216-578（a4f38f4586）：a4f38f4586；两条 count_mode 红转绿（changed 20261224_130725_1220_2wcg 7 红全在 343 表 new=0）；8 条 pool 入口 8/8；ASan 20261224_140707_3948_mq3x 6/6 无内存错误；guards/AST/traces 0
## 2026-12-24T16:40+08:00 关卡 C-1216-546（641f06eab1）：C-545 641f06eab1 已收干净（重复项）；同 20 条（C-464 原名单）run 20261224_163431_27444_4b1w 20/20 PASS、reports=559，无 region_outline.cpp:1116 与 graph_values.cpp 站点；残留观察（未观测 leak）：region_outline.cpp:1134-1175 compileTypes 早退分支裸 fn 无显式 release/RAII
## 2026-12-24T18:57+08:00 不做 C-1216-621：并入 C-1216-548：决策者 D-1224-131 二裁定同一病因（根图整图 kept 规则），621 撤
## 2026-12-25T00:22+08:00 关卡 C-1216-544（6556c96ae8）：1224-28b 落 6556c96ae8：blocks.count_releases_on_zero fast path 修（shaped runAccess 无 retain + conversion operand-return retain 镜像）；var.append_collection_two_states 归 C-542；读数 new=0
## 2026-12-25T05:02+08:00 关卡 C-1216-548（d29874bfcb）：string-return ownership per C-548; Count 27/27, Release 27/27, ASan 27/27; -Changed 7438/7307/93/38 NEW=0; smoke+rulesets 123/71/0/52; MarkSweep 62/556 PASS; library_gradients 5039 -> C-700; rule 29 no expectation change; root retention removed in one place (exec_plan.cpp)
## 2026-12-25T08:42+08:00 关卡 C-1216-700（fc064dedb0）：闭包求导持有程序：applier/pullback 走 tableForGraph→tableReachedByGraph→rootTable 表链 + collectReachableGraphs 一处；-Changed 7142/7042/81/19 NEW=0；guards/AST/traces。
## 2026-12-25T08:42+08:00 关卡 C-1216-680（55fe397e10）：库预检 3 条宽模块环读清（root ensureRootGraph+11 函数图，C-319 已接受类）；C-594 pool_capture 6/6 绿；trackFinalizable 改按指针查集合（arena.h +4/−4）；-Changed 后补。
## 2026-12-25T09:48+08:00 关卡 C-1216-695（a0d75910ca）：Count 下值量催收只在非 Count；三处值量催收点加 valueVolumeAsksForCollection()；b3_spectral_norm 绿；b3 n=80/90/100 major=0；-Changed 1336/1318/10/8 NEW=0 vs 351；guards/AST/traces 0；规则 29 无/30 单谓词。
## 2026-12-25T11:16+08:00 关卡 C-1216-711（5c805c8ff3）：C-711 Count 下大对象归还减 largeBytesSinceSweep_；点名 3.20 s PASS；-Changed 1465/1447/10/8 NEW=0；规则 29 无既有期望改动；落点 5c805c8f
## 2026-12-25T12:56+08:00 关卡 C-1216-694（f45a014d37）：C-694：loop state 传参交接；markov 16/50 exit 0；三小×四后端全绿；-Changed 对 355 表 NEW=0；early_stop 点名 C-1216-732；落 61
## 2026-12-25T17:08+08:00 关卡 C-1216-732（1f61cb3fc5）：C-732：early_stop 诊断开关 --gc-check free + 静态值 borrowed 单入口；--gc-check free 终树 exit0/0 行 vs 基 exit134/7 行；交错 60 轮 15/60→0/60；-Changed 对 357 表 NEW=0；TSan exit0/0 条；规则 29/30；落 68（1f61cb3fc5）
## 2026-12-26T02:03+08:00 关卡 C-1216-345（ed216297de）：六条点名 8/8，480 次无失败，ASan 8/8；C-1216-600 已落
## 2026-12-26T02:03+08:00 关卡 C-1216-545（a6b8a24d02）：草稿静态槽对每个被计数的值持一份；C-1216-464 原名单 20/20
## 2026-12-26T13:32+08:00 关卡 C-1216-542（6215a1b506）：第一步与补回落尖（6215a1b506 批）；第二步（循环与流）由 C-1216-560 承接（开着，after=C-1216-542），one-state/two-state 验收由 C-1216-559 承接（已关）
## 2026-12-26T15:17+08:00 关卡 C-1216-768（d1b40dbaf2）：批 76 落 d1b40dbaf2（1c319e01de ancestor rc=0）；-Changed 对 358 NEW=0；11 条计数红已逐条重跑报（9 崩 2 超时，0 绿，属余下族）；NVM/FVM 同修
## 2026-12-26T16:08+08:00 关卡 C-1216-779（77ea01bf84）：表进 refcount-default history；两个泄漏小例读数原文给出（此基不泄漏，RSS 无差别）；另报 count 模式下 --gc-check counts 空转；不改代码不落补丁
## 2026-12-26T19:52+08:00 关卡 C-1216-782（8116b1f7dd）：批 82 落点 8116b1f7dd（lane/C-1216-782-counts-check 于 9aef1b3b7e 合入）；计数核对随 C-1216-560 第二段之前先落。
## 2026-12-26T21:09+08:00 关卡 C-1216-786（3b0ccf6f1d）：ACCS/CAST 快路与 JIT 元素读补 ReturnedValueFrameScope（retainForFrame 单入口）；TSan 240 轮 0 竞态；-Changed 仅 796 一条；随批 85 落 3b0ccf6f1d
## 2026-12-27T03:07+08:00 关卡 C-1216-727（4e13f63361）：101 落 4e13f633610c（is-ancestor 7bfa1620ce16 rc=0；与 818 同批）：refcount-default 主线——fastvm 计数默认；删 kForkShares 捷径（fastvm.h fork 钩子改标 activation frame 持有的每个 traced 值）；-Changed 1924/1890/10/24 NEW 1（linear.var_reference 796 族）；TSan 10/60 0 races；para 169/153/0/16；stream 53/53；规则 29 四处 Math.abs；585 对照后另关。
## 2026-12-27T06:14+08:00 关卡 C-1216-560（ec48509b29）：随 105 落 ec48509b29（is-ancestor 3f1e1fcb69 rc=0）；**（更正 D-1227-57：只到第一段大部分，四后端未换表、旧机制仍在；换表与旧机制删除在 C-1216-850）**；-Changed NEW 0、TREE clean；sweep 5673/293/5448 同族 0 新形状；规则 29 无/30 一处。
## 2026-12-27T14:24+08:00 关卡 C-1216-601（d0f182005c）：601 当尖已绿（run 141804_61068_fp3x 四后端 4/4；PRL found=1 missing=0）：hosted 镜像区间发布（12-25 四笔）后锚点命中；0 文件可改、非缺陷，关。
## 2026-12-27T18:27+08:00 关卡 C-1216-762（e493165ed6）：循环状态端口作计数实参交接时给独立的引用（statePortBehind/externalUses 一径，删 component 早退）；R6 4 条 0/4 崩→4/4；R7 2/2；-Changed NEW 0；gc-check free exit 0、C694 消；落 e493165ed6。
## 2026-12-28T01:24+08:00 关卡 C-1216-849（9e65cec62c）：落 9e65cec62c7d（批三）：560 第一段收尾（新表不启用）；扫描 failed 293→0、uncovered 5448→0（7 族）；发布构建不算新表；-Changed 1403/1382/2/19，2 红 entry.error_json 旧红 NEW 0；规则 29 无/30；guards/AST/traces；树净。
## 2026-12-28T04:46+08:00 关卡 C-1216-953（81785129e3）：批七落点（p1 c6aa02dcfe）：wide 图回归修复落尖
## 2026-12-28T05:05+08:00 关卡 C-1216-886（23fa7b0845）：批十落点 23fa7b0845：count 模式末次 give-back 释放 box，旧红转绿
## 2026-12-28T05:50+08:00 关卡 C-1216-955（977d8a785f）：917 落 977d8a785f6d：inline_opt 四后端绿（146 选择 136/10 只余旧红）；955 修在尖
## 2026-12-28T07:19+08:00 关卡 C-1216-948（12e97542be）：948 落地 12e97542bed6（批 A：948+973+924+988）；七组+autodiff_library_reverse 0 新红（autodiff 红 loop_grad_zero_rounds、autodiff_library_reverse 红 loop_branch.fvm/two_loops.fvm 均 369 旧表）
## 2026-12-28T08:22+08:00 关卡 C-1216-997（745a6715e6）：复现不出：三写法×三档 24 组 µs/轮持平（差≤3.5%）、--copies 全 copied 0；按 D-1228-60 只改 --loop-state 措辞（未变数组 unchanged、非数组 no-array）；189/189；规则 29 新例、AST+1；建批时尖 101df2493d06
## 2026-12-28T23:53+08:00 关卡 C-1216-949（3c868ff1af）：批 3 落 3c868ff1afe；join 步 slot_rows.cpp +180/−5；-Changed 1406 项 fail 0、NEW 0；sweep failed 0 uncovered 291。
## 2026-12-29T01:01+08:00 不做 C-1216-772：并入 C-1216-518（D-1229-24）：不做 best-fit；根因=值空间地址序空闲链（非 loop-state rows）；判据（N=1000/2000/4000 线性、budget_bound 两例时限内同默认、单线程小节分配不慢于今）并入 518+分级枝；探针数据记 refcount-default history；本枝停。
## 2026-12-29T03:35+08:00 关卡 C-1216-1105（c9c1180ee4）：半页六问交决策者；结构同意，六处改动（留一页空页在手/4 MiB 段/缓存属主与线程分开/heap_limit 按页原子量/ASan 隔离/数组块 64 对齐档）已转 lane 写代码；修订进 values-memory §5 随 1106 同笔。
## 2026-12-29T03:54+08:00 关卡 C-1216-1085（572c49a50a）：slot rows packed/branch-result/join 四族 0 uncovered；-Changed 1495/1468/3/24 [NEW] 0 对 381；枝 39f4950b80 合入 ca02a985a904。
## 2026-12-29T08:21+08:00 不做 C-1216-1125：并入 C-1216-1088（D-1229-96：draft_inline 三处不许跳过，本卡内支持）
## 2026-12-29T18:07+08:00 关卡 C-1216-1106（13f8359e9f）：批 27 落 13f8359e9f（1106@75563e8d8e，21 文件 +2862/−82）；feat 2/2、perf 2/2、-Changed 8199/8109/36/52 NEW 0 对 392；guards 0；D-1229-92 改钉次数、两条计时用例撤出快层。

## 2026-12-30T03:40+08:00 关卡 C-1216-626（7383052f76）：leak 判据另建对象→剩余计数旁表、从剩余 0 的减它持有的引用、队列空后才报；pG5/局部数组/捕获形 top leak=0，对照多持/子值/互引用环照红、premature 不变；批 39 落 7383052f7693。

## 2026-12-30T03:40+08:00 626 落 7383052f7693（批 39，与 1170 同批）；卡关
- **批 39（626+1170）落定**：`7383052f7693`（parents `5646cf3e24 5885eeb5c9`；`Merge the batch built at 5885eeb5c946: lane/C-1216-626-leak-side-table, lane/C-1216-1170-stdlib-import-selfcheck`；`BATCH_EXIT=0`；merged 2 / skipped 0 / builds 1；build 3221.8 s；total 3699.0 s；33 文件 +1620/−65；seat 树净）。两枝 is-ancestor：626=`510a6a5dc6` rc=0、1170=`0f86e0b631` rc=0。
- moved-entries：构建期间尖动 1 次（`bd67625a45b2` → `5646cf3e245b`，26 笔 `touch no build input`），重合后跑 `check-plan-fields`、`check-doc-links`、`reports-index --check`；`9051→9058` 条：+7＝`compile.module_cache_stdlib_imports/imports.three_runs`、`mm.blocks/blocks.counts_leak.{captured_top,closure,local_array}`、`mm.value_allocation/allocation.count_check_{held_child,multi_hold,mutual_cycle}`。
- 626：counts leak 判据＝另建「对象→剩余计数」旁表（只收未标记受计值），从剩余 0 的逐个减去它持有的引用（现有标记遍历取），减到 0 入队；队列空后剩余>0 才报 leak；只在 counts 开时；计数/清扫次序/标记不动。交回：pG5/局部数组/捕获形 top leak=0，对照多持/子值/互引用环照红、premature 不变、27 条 counts + gru_lite 重读、消失行按种列；读数在枝尖、guards/AST/traces 0、树净、merge-tree rc=0。**卡 C-1216-626 关**。

## 2026-12-30T05:15+08:00 1168 交回（leak-producers；refcount-default）
- 枝 `lane/C-1216-1168-leak-producers` @ `8ab9c123b2`，基 `aece371360`（read 时尖）；原三笔 `14f76b39e4`/`8e05658b09`/`aed65102c3`（基 `510a6a5dc6`）rebase 到 T → `6df2a0a056`/`d810509382`/`8ab9c123b2`；range-diff 1:=、3:=、2:!（module.cpp 一行适配 `functionOverBound(application.program, application.graph)`）；10 文件 +234/−79；merge-tree 对 `662077df27` rc=0 树 `780f2fa945…`。
- **三来源（产出处修；检查不改、不写名单）**：A `6df2a0a056` array.cpp `Array::cloneAt` store 型源数组不再先造占位 FixedArray（kind5 array.cpp:1664）；B `d810509382` 遍交出的函数值带自己的引用，驱动用 move-only `CarriedFunction`（holding/taking/release/giveBack）穿过各遍、换值/到头/只取程序时交还（`PassRunResult::releaseFunction`），rewriteKernel 先立根再 makeOkAt（kind6 module.cpp:2838、kind9 module.cpp:1409）、C++ 遍产物 pass.cpp:1148/2741 同规则、applier 正常路径 retain 后还盒、只取程序用 `run.releaseFunction()`；docs values-memory §6 一条＋passes-rewrite §4 一句；C `8ab9c123b2` carry branch D 先立根新值再还 product 引用、删未用局部。
- **读数** run `3860-20261230040447`（Debug、5 plans `-Entry 27 -Tier fast,slow -Backends all -Jobs 8 -KeepOutput -GcMode counts`，树=M rev `8ab9c123b2`、脏 false）：**27/27 pass 0 fail**、BUILD 1792.4 s、`[gc-mode] counts selected=27 injected=27`、reports 415；`leak 48→0`（30 报告→0）、**premature 166→166 逐 kind/site 同**（kind3 160、kind7 6；4 报告 max 66 不变）；改前基线 run `20261229_234440_53432_xbej`（510a6a5dc6）同法解析。对 400 表 27 名无同名、0 新红。
- 规则 29：未改用例/表（新增期待 0）；30：判据不改、引用交接一处（`GraphIRPass::apply` doc＋values-memory §6）、`CarriedFunction` 一处收口。guards 0 超帽；ast-hashes 0 stale；doc-links exit 0；process-traces 1085 report-only；首轮 run `20261230_032305_40124_j9ib` 作废 -Cancel（未带 -Entry、跑成 514 条、load 下超时，不作读数）。
- 观察（未修、另议）：`rewrite::run` 的 untyped 8 字段 Struct 同型（`Struct::releaseReferences` 在 `type_==nullptr` no-op；gru_lite 不走到）。

## 2026-12-30T05:53+08:00 1168 落 `29e6b59f761d`（批 42）；卡关
- **落点** `29e6b59f761d234f9753ec64b2a07d7ae35cc2a7`（"Merge the batch built at 11ab167705e3: lane/C-1216-1168-leak-producers"；parents `15bce16190` + `11ab167705`）；`BATCH_EXIT=0`、`pushed`；merged 1、builds 1、build 1514.7 s、total 2282.6 s（等槽 269 s、host `exit 0 (transfer 22.1 s, build 1,487.4 s, load 120.9; total 1510 s)`）；`is-ancestor 8ab9c123b2` rc=0；相对起批底 `15ec96a49595`：19 文件 +292/−108（含期间到达笔；1168 自身 10 文件 +234/−79）。
- 构建期间尖动两次（`15ec96a49595`→`3de43bfdd8b1` 10 笔：1183 批、fsh-dev、卡、记录笔；`3de43bfdd8b1`→`15bce1619017` 4 笔），工具重合并后都判无构建输入、未重编；`moved-entries`：9072→9072，0 增/0 删/0 移。树净、无在跑 job。
- **1168 交回要点**：枝 `8ab9c123b2`（底 `aece371360`，10 文件 +234/−79，range-diff 1:= 3:= 2:! 只 `module.cpp` 一行 `functionOverBound(application.program, application.graph)`），merge-tree 对 `662077df27` rc=0 树 `780f2fa945`；Debug 读数 run `3860-20261230040447`：27/27、`leak 48→0`（kind5 `array.cpp:1664` 12→0、kind6 `module.cpp:2838` 12→0、kind9 `module.cpp:1409` 12→0／`pass.cpp:1148` 8→0／`pass.cpp:2741` 4→0）、`premature 166→166`、reports 415（clean 384→411、nonzero 31→4）、build 1792.4 s；基线 `20261229_234440_53432_xbej`（`510a6a5dc6`）；首趟 `20261230_032305_40124_j9ib` 撤（无 `-Entry`、514 例、load 超时）；未修观察：`rewrite::run` 无类型 8 字段 Struct 同型（`Struct::releaseReferences` 在 `type_==nullptr` 时 no-op；gru_lite 未命中）。
- **卡 C-1216-1168 已关**（落点 `29e6b59f761d`）。

## 2026-12-30T05:53+08:00 关卡 C-1216-1168（29e6b59f76）：Debug 读数 27/27、leak 48→0、premature 166→166、reports clean 384→411；对 400 表 NEW 0；guards/AST/traces、树净、merge-tree 齐；落在 29e6b59f761d。

## 2026-12-30T06:10+08:00 新卡 C-1216-1185（现尖 3 个 SIGABRT）；1168 落点后
- **读数**（run `62376-20261230060042`，树 `prl-584b`，`-NoBuild` 用批 42 安装 `11ab167705`，tier fast，targets `modules/{autodiff,array_whole,graph,graph_function,naive_in_expert_out,autodiff_library_reverse,stream_library}`、`compile/transforms`、`linear/loops`、`trans/macro`、`compile/ssa_residue/extract_cycle_wait_closure`；读数树 `647f992c74`）：`total 30, pass 26, fail 4, killed by a signal: 3`；3 个 SIGABRT 同栈：`GradedAllocator::free (src/kernel/core/mm/graded.cpp:923)` `Guarantee: page->allocator == this`、`A block of another space was handed to this space`，栈顶 `GradedAllocator::free → rtdata::Object::release → runDeferredReleases → Context::~Context`（rc=134）；3 例 `modules.graph.constant_folding_makes_a_value`、`modules.graph.constants_of_every_type`、`modules.graph_function.inline_edge_type_refused`；4 FAIL 另含 `array_whole.nvm`（stdout 逐字不符）；均不在 400 表 → 新；**疑与批 42 `29e6b59f76`（1168 leak-producers：`pass.cpp` +209、`camel_pass_applier.cpp`、`array.cpp`、`base.h`）有关（未证）**。晋级 401 量的是 `3de43bfdd8`（1168 前）→ 不在其层；下一趟晋级起点须含本卡修。
- **卡 C-1216-1185 开**（refcount-default）：交 **lane-rule-engine-b**（1174 交回后；按规则 31 不从三条常驻线抽人，1168 车道留 758）；树 `tools-buildcheck`、枝 `lane/C-1216-1185-graded-free-cross-space` 从届时尖（`647f992c74`）。线索：1160 未落枝 `75b00293cf` 改同一段（删 `producedHold_`、交 `PassRunResult::functionRoot` 根）且与尖 `camel_pass_applier.cpp` 冲突（尖版 1168 的 `8ab9c123b2`/`d810509382`：`function->retainCount()`＋释放 answer box）；查因看 1168 两笔与 1160 枝（只读）。
- 决策者已报（读 06:06 前）；未按名撤 1168（规则 11）——先查因修；若查实是 1168 且一时修不了再议 revert。

## 2026-12-30T06:14+08:00 C-1216-1185 并入 758：根因不是 1168（计数模式 R1 余族）
- lane-graph-fuse 在尖 `647f992c74` 上重读 `-GcMode count` 27 条（run `62376`，装批 42）：`total 30 / pass 26 / fail 4 / killed by signal 3`——3 例 SIGABRT（`constant_folding_makes_a_value`、`constants_of_every_type`、`inline_edge_type_refused`，栈 `GradedAllocator::free←Object::release←releaseDeferredReleases←Context::~Context`）＋`array_whole.nvm`（`2.5 nan` vs `2.5 1.5`）。**根因不在 1168**：`GrowableBumpAllocator::isStaticValueStorage()=true`（永久空间的值不计计数）＋`array:elements` 对 rank≤1/非 compact 答案 `retainReturnedValue`（operator 结果自有）；修 `c143615aa8`（12 文件 +87/−11，含新案 2＋plan 2 条＋AST 表 2 行＋values-memory §4/stdlib-reference/graph.cml/txn.cpp 注释）在 758 枝上，读数中（点名 27 条 R1＋新 5 条＋array_whole 其余 3 后端＋400 表 39 行；-Changed 23 计划/5490 按点名对表；另报重复跑崩溃计数与 merge-tree）。
- **卡 C-1216-1185 撤（drop）：并入 C-1216-758**（同一件事；不另修）；已通知 lane-rule-engine-b 不接 1185。
- 注意：3 个 SIGABRT 是**计数模式**（`-GcMode count`）R1 余族，非默认模式的崩溃；晋级 401 量的是 `3de43bfdd8`（含批 40/41、不含 1168）。

## 2026-12-30T06:11+08:00 不做 C-1216-1185：并入 C-1216-758：计数模式 R1 余族；根因 GrowableBumpAllocator::isStaticValueStorage 与 array:elements 的 retainReturnedValue，非 1168；修 c143615aa8 在 758 枝读数中。

## 2026-12-30T07:15+08:00 758 慢层表外新红（快照未更新）
- 读数 `10480-20261230070604`（`c143615aa8`，tier slow，`feat/parse/frontend.plan.toml`）：`frontend.ast_snapshot` FAIL——`read differently: src/stdlib/graph.cml`（`was ee1f225fa2252228`→`now 534b50302bdd1f6f`，1 difference；提示 `python3 test/tools/parsecheck/check.py snapshot --update`）；`frontend` 不在 401 表 → 若以此交回是表外新红。已令 lane-graph-fuse 补快照、重跑该条、规则 29 单列（依据＝`graph.cml` 改动点：`graph_add_constant_string` 的常量字符串入图）。

## 2026-12-30T07:55+08:00 758 默认 `-Changed` 绿（NEW 0）；10480 表外红已修；402 起
- **36724**（`e8f84a203f6f`，tier fast，23 targets）：`total 9114, pass 5448, fail 19, skip 3646`；**19 红 19/19 在 401 表内**（且都在卡表行内）→ **NEW 0**；23 targets 清单：smoke、repo/docs_links、repo/tools/portability、modules/stdlib_registry、compile、trans、linear、modules、consistency、mm、compile/type_array、runtime 六条、parse/frontend、modules/{graph,graph_facts,rules,array_whole}、parse。**10480 表外红**（`frontend.ast_snapshot`）由 `e8f84a203f6f` 改 `ast_hashes.txt` 1 行修复（`ee1f225fa2`→`534b50302b`，62468 1/1）；该行是 1040 升块 3.5/改 graph.cml 的漏更新（同卡 1186 那类）。758 到件还差四检查（ast-hashes/plan-fields/plan-dir-markers/`-Generate`）＋正式交回单。
- **402 起**：job `20261229-234317-eb37d71f`，pin `eb37d71f905b`，07:43:15（merge-seat-2；`start --publish`、`test/plans -Tier fast`；seat 工具过期→`checkout --detach origin/integration` 到尖后起）。**D-1230-41 口径**：判词表外新红——被测提交卡表里已有的（unitcache/1186）照认领；其余先逐名归因：只是期望没跟上、行为正确的报 DM 名字与依据、等答了再发；行为变坏或崩溃的修好再发、这趟不发；逐名报、不重跑。

## 2026-12-30T08:34+08:00 关卡 C-1216-726（4e13f63361）：并入 C-727（D-1225-112），与 727 同关；TSan 60 跑退出类 0、旧树 2 条/最终枝 0/基 0。

## 2026-12-30T09:32+08:00 关卡 C-1216-758（60da1eb448）：落 60da1eb448（批 46）：计数模式 array:elements 借还 retain 等随 758 枝合入；count 产物的 8 条族红由 lane-p6-audit 在落点尖复核。

## 2026-12-30T09:47+08:00 不做 C-1216-547：并入 C-544 作废（未覆盖）；旧枝已存档

## 2026-12-30T09:47+08:00 不做 C-1216-549：并入 C-544 作废（未覆盖）

## 2026-12-30T09:47+08:00 不做 C-1216-550：并入 C-544 作废（未覆盖）；旧枝已存档

## 2026-12-30T09:47+08:00 不做 C-1216-551：并入 C-544 作废（未覆盖）；旧枝已存档

## 2026-12-30T09:52+08:00 关卡 C-1216-464（8a7a91d884）：枝 def0fce819 已入 1224-13（8a7a91d884）；done 余项已拆 C-544..551 且全部关/作废；卡关。

## 2026-12-30T10:00+08:00 759 正式交回（fbf8322bf9bb）；排批 47
- 枝 `lane/C-1216-759-counting-r4` @ `fbf8322bf9bb`（基 `98f5348aab`，3 笔，树净；对 `da66d76b0d` merge-tree rc0 树 `26fc6a12baf0`，behind 39；上游 `26578f1147` 只动 `camel_pass_applier.cpp` 收集/注释、无 retain/release 冲突）。读数：count 30496 `21: 20/1`（余 `tools.unitcache`＝默认层旧红、402 表第 41 行；基对照 27500 `21: 14/7`，6 条 count 产物红全绿）；默认 `-Changed` 66352 `10493: 6073/18/4402`，18/18 在 401 与 402 → NEW 0；`opt.camel_optimize` count 23/0；30×2 重复跑（基 30/30 错→尖 30/30 好）。**26732 归因**：`feat/opt/analysis` 不在 R4 的 13 targets/20 entries；`analysis.parallelism.{nvm,fvm}` → 763（loop-state 所有权族）；`hot_profile_file`/`hot_only_example` 4 行＝基上已有 count 值红（`stdlib/hot.cml:64` `Profile.executed` 空数组而 `names` 有项，`Index 1 is out of range for an array of length 0`；默认层正确）→ 另开 C-1216-1192（lane-p6-audit 763 后接）。759 未碰 `loop_driver.h`/`loop_frame.h`/`exec_plan_store.cpp`/`frame.h`（integration 自基起 0 笔）→ 763 继续修不撞车。**排批 47**（1174→1123→759）。

## 2026-12-30T10:30+08:00 关卡 C-1216-759（4c0b0e7399）：批 47 落 4c0b0e739915（链尾合并 4c0b0e739915 即落点，含 759）；is-ancestor fbf8322bf9 rc=0；count 30496 20/1、默认 66352 18/18 全表内 NEW 0；26732 归因已记。

## 2026-12-30T12:43+08:00 关卡 C-1216-763（8ad59c8d1e）：count 模式非崩溃修复；count 39=42/41/1、默认 -Changed 2193: 2174/0/NEW 0；批 50 落 b858d030c1（合并 11b9d30e76，第二父 8ad59c8d1e）

## 2026-12-30T12:50+08:00 1201 交回（graph 读句柄泄漏修好）；count_check 三行改归 1210
- 枝 `lane/C-1216-1201-graph-read-count-leak` @ `6d9ac10900d`（基 `8cd8e6d52b7`，3 文件 +83/−30，树净；merge-tree 对基 clean）；maker 在容器/盒/流取走自己一份后交还自己的计数：`read.cpp` `handleArray`/`stringArraySlot`/`exitKernel`/`opKernel`/`typeOfKernel`/`calleeKernel`/`ruleOfKernel`/`regionParentKernel`，`facts.cpp` `shapeKernel`/`shapeDimsKernel`，`txn.cpp` `evalKernel`/`fuseKernel`/`functionOf`（同规则同症状，rewrite 先例）。
- 读数：探针 17H+1F→0；`-Changed` 211/211、NEW 0、all backends；count_check 1188 例 18→1 Tuple（loop-stream 预存泄漏，base 同，非读路径）；EACH/map 常结果漏元素句柄、捕获故障 3S+1Struct（`makeErrorInfoAt`）、`case_fuse_primitive`/`case_draft_facts` 余数均预存已归。
- 1201 卡 done 改为「count_check 三行余 1 Tuple 归 C-1216-1210」（已认领）；card table 138–140 行改归 1210；401/1202 不动。
- 1210 开卡（refcount-default）：loop/stream 轮状态与 each_by 泄漏（1 Tuple、EACH/map 常结果、两探针余数；count_check 三后端在 1188+1201+本枝合树转绿）；1211 开卡（refcount-default）：捕获故障错误信息 3 String＋1 Struct。
- 1201 进批 52（待 1188/1155/1187/1154 批 51 落点）。

## 2026-12-30T12:52+08:00 1202 A 落地（Foreign 结果槽 Count 模式按包装头计数）；交回读数
- 机制（trace 原文）：`access_key` 结果槽对 Foreign 句柄不持有（`retainTracedCount` 对无 counted 块 Foreign 返回 false）→ record 先死 → 包装对象 free → 后续 `download_block` 读 disposed。通用 Foreign 别名问题（不只 tiles::Device）。
- 裁：同意 A（仅 Count 模式：`retainTracedCount`/`giveBackTracedCount` 按包装头计数 retain/drop、零时 `release()`；MarkSweep 仍 false；`releaseExternal()` 不动）。
- 枝 `lane/C-1216-1202-gpu-handle-count` @ `b0110baf80`（基 `8cd8e6d52b7`，2 文件 +25/−8：`foreign.cpp`/`foreign.h`；临时 trace 已 revert）。读数：count plan（sgd_tree＋N6 另两条）全 PASS、exit 0；三探针 `s763_prec`/`s763_both`/`v_both_noprint` RC=0；leak：sgd_tree 77→76（Foreign 3→0，非 Foreign 逐 kind 与基相同，仅 Struct +2 为修好后走到结尾）；三探针 Foreign 归 0；`std::gir std::nvm` trivial count leak 0。剩余 76 全非 Foreign（ArrayData/Tuple/Struct/Function）→ 1201/1210/1211 族，不在 1202；卡面 done 已据此改写。
- 1201 对尖 merge-tree rc=0（tree `8087851d`），进批 52；1210 起枝在量最小例。

## 2026-12-30T13:10+08:00 1202 最终交回收下（进批 52）：`-Changed` 2169/2158/3/8，NEW 0 对 402 与 404
- default `-Changed -Tier fast -Backends all -Jobs 8`（run `20261230_125111_67452`）：total 2169、pass 2158、fail 3、skip 8；exit 1 仅因 3 条表内红（`runtime.graph_draft_ledger.never_rises`、`runtime.block_identity.a_body_names_its_content`、`runtime.block_scheduler.the_block_answers_through_a_scheduler`，402 表 34–36 行，也在 404 表内）→ `[NEW] 0 new red(s) against promotion 402, 0 more owned by a standing card`。先前看到的 `fail exit=1 total=0` 即此趟，非工具故障。
- count 3 条（run `20261230_125929_67048`）：sgd_tree/label_loss_reference/take_rows_reference 全 PASS、exit 0；default tiles 3 条（`125559_67048`）全 PASS。探针三例基装 10/10 红 → tip 10/10 绿（RC=0、stderr 空），sgd_tree 10/10 绿。leak：sgd_tree 77→76（Foreign 3→0，非 Foreign 逐 kind 与基相同，Struct +2 为修好后走到结尾）；探针 Foreign 1/2/2→0。
- guards `0 above baseline, 0 over cap, 0 unreadable`；traces `1 commit, 0 with traces`；doc-links exit 0；规则 29 无、30 无 `src/compile` 文件。树净 @`b0110baf80`（基 `8cd8e6d52b`，ahead 1）；merge-tree 对 `21733404e5` tree `5d4185d0cc3c` rc 0。unbind 后接 **1211**（lane-p6-audit，工作树 tangent-tuple）。

## 2026-12-30T13:57+08:00 报点（06:00 UTC）
- **1210**：A `32b0c57014`（流配方 `captures_` retain）、B `26b47fb6c4`（零读形参入口 GiveBack 行：计划构造给无位置零读入参出口行，`applyRefIncomingFormals` 之后、借槽跳过、计入 `refIncomingTotal/refGiveBacksTotal`、`refEntries` 同形行；未动 topo/位置/`slot_rows.cpp`/EACH 轮）；旧表慢条目 138 项 `pass 18 fail 0`、`PLAN_REFS` 全 balanced。同意换底 `405276af26`（解 `stream.cpp` 与 1188 冲突），合树 `405276af26+1201+本枝` 量 B 前后；52 落点（含 1201/1188）后在新尖再换底重跑最终读数。
- 1201/1202 与 1120/1187 同批 52（13:44 起，base `405276af266`，merge-seat-2）。
- 1211（lane-p6-audit）：枝尖仍为旧底 `52a56cbe13e`（未推新笔、未交回）；merge-seat-1 误读"已是祖先=已落"已纠：等它交回再接。

## 2026-12-30T14:24+08:00 关卡 C-1216-1201（6d9ac10900）：批 52 落 28daeb009a；is-ancestor 6d9ac10900d rc=0；重合并 7aa60d5a4d

## 2026-12-30T14:24+08:00 关卡 C-1216-1202（b0110baf80）：批 52 落 28daeb009a；is-ancestor b0110baf80 rc=0；重合并 ad4f3a290b

## 2026-12-30T14:24+08:00 批 52 落地
- 批 52 落 `28daeb009a`：1201（重合并 `7aa60d5a4d`）、1202（`ad4f3a290b`）与 1120（`7a1f9ca2fa`）、1187（`29665bd20d`）同批；is-ancestor 原枝尖 `6d9ac10900d`/`b0110baf80` rc=0。卡 1201、1202 关。

## 2026-12-30T15:18+08:00 交回 C-1216-1211（e7f6025df2；基 dd97c9ed00；2 文件 tagged.cpp +10/−1、test_allocation.cpp +10/−6）
- 读数：-Changed run 20261230_143158_21880_gh9s total 2168 / pass 2158 / fail 2 / skip 8，[NEW] 0 对 404（2 条 404 表内已知红：graph_draft_ledger.never_rises、block_identity.a_body_names_its_content）；allocation.count/count_check PASS。
- 修前五例（p_catch_parse/p_pick_parse/p11_eval/p17_noeval/body_fault）leak=4 → 修后 10/10 RC=0/premature=0/leak=0；四后端最小例 RC=0。规则 29：TaggedSeamsForwardTheCallerSite 旧契约改为只放回工厂返回值、count=1（values-memory §6）；规则 30 无 src/compile；guards/traces 0；merge-tree 对  d1187b5b3 clean；枝净未推。进批 54 候补（到件 15:18）。
- 车道（lane-p6-audit，tangent-tuple）转卡：先 518 三方测速（D-1230-94；54b0835336 单建一次；1210 双放修复落的尖量第一份，850 换表后同一脚本再量；绑 lane/C-1216-518-gc-speed），然后 850（绑 lane/C-1216-850-slot-table；12-29 半页 + 184 图点名 plan-slots 顺序、不清整扫）。

## 2026-12-30T15:56+08:00 交回 C-1216-1210 修复枝（cbd4f38b2f；基 69b433d443；3 文件 stream.cpp 19/2、stream.h 7/4、stream_recipe.cpp 11/0）
- 支 lane/C-1216-1210-stream-capture-fix@cbd4f38b2f（把 5cc89e78e3 换底到 69b433d443；只含 captures 自持这一笔；--no-track；树净）。build 读数：5cc89e78e3 build 1299.7 s @load 67；-NoBuild 重读在 cbd4f38b2f（安装由 5cc89e78e3 编出，binary built 15:43:14，camel sha256 6a6b4ed430c3）。
- stream_recipe_program.plan.toml,value_allocation_modules.plan.toml（Release、-Tier fast -Backends all）：total 13 / pass 13 / fail 0，RUN_EXIT=0，reds 0；build 与 -NoBuild 同 13/13；checkers（doc-links/gpu）绿。
- 改：Stream::createRegionAt/createJoinAt 自持 captures（retainChild，与 createSequence/createTry 一致）；writeRegionRecipe/writeJoinRecipe 建流后 captures->releaseCount() 还 maker 计数；Stream::clone 自持、releaseReferences 对称还；stream.h 两工厂说明同改。
- 阳性对照：前态=晋级 405 的 stream_recipe_program count_check.{nvm,fvm,jit} 新崩（漏 1 Tuple、SIGABRT）；「只 clone/release 自持、工厂不自持」中间态崩 allocation.modules_check（rc=134 Free list ordering error，两流共用 base 被双放）；现均绿，allocation.modules 11 tests 绿。规则 29：无期望变更；规则 30：src/compile 未动 N/A。merge-tree 对 69b433d443 得 96fd7c5038c5… rc=0。guards 0/0、traces 1 commit 0 traces、doc-links 0 断链均 rc=0。修复枝 1 编；当日 1210 累计 2 编（旧基 A+B 在编中取消、0 读数）。进批 55 单独先走，落点后起下一趟晋级（405 的 3 个 new crash 即此）。

## 2026-12-30T17:07+08:00 关卡 C-1216-1211（3ed0737ff5）：批 54 落 3ed0737ff5（15:18 交回 e7f6025df2，基 dd97c9ed00）；count 捕获故障 3 String+1 Struct 归零、-Changed NEW 0。

## 2026-12-30T18:00+08:00 报点（10:00 UTC）
- **518 最终读数**（lane-p6-audit，`D:\Temp\518\`）：主表（wall ms 中位，base `54b0835336`→tip `d938c14548`）：alloc_small fvm 954.8→2433.0、jit 980.4→2262.5；binary_trees fvm 381.5→1389.1、jit 363.7→1312.2、nvm 1364.4→2866.3；nbody fvm 137.3→305.7、jit 132.8→289.8；spectral_norm fvm 564.5→430.2（0.76）、jit 551.0→370.1（0.67）；fannkuch 352.4→538.1、347.1→499.2；fib fvm 181.0→418.2、jit 86.4→114.2、nvm 1339.3→1891.8；mandelbrot fvm 221.1→1724.2（7.80）、jit 129.6→1701.5（13.13）；a3 98.9→164.8、121.1→146.5；a4 595.8→1723.6、492.0→1599.1。纯执行（wall−nop）：fib fvm 101.5→313.3（**3.09×**）、jit 6.9→9.3（1.34×）、nvm 1259.8→1786.9（1.42×）；bytecode 两版同为 11 条（仅 BRCH→PICK）；count vs default geomean −3.64%，count vs base +68%；auto 字节 mandelbrot 2.6→144.9 MB（56×）、alloc_small 410.8→563.4、fannkuch 110.8→63.1；因 `planStateComponents` L488-497 的 `loop.delivers` 不允许省每轮状态元组（last-only 路只在收集循环走）→ **1233 开卡**。
- **850**（lane-p6-audit）：首扫 174 例/7118 图/uncovered 196/checkedFailed 12；`47455de66f` 第二编 checkedFailed 12→11 但新回归 pair（drop of empty slot 2）+ atomic 超时（`test::plan_refs` 回落 `std::run` 下 fvm 不终止，非 checker 挂）、不认；`23ab52ce0f`（pair 回归 `lastReader && keeper`；body 行交回 walk）+ `f07e5126c2`（delivering 单状态 round-end make 只在 resultMade 时发）：pair 清、探针全过、fail13 10→9 清、174 named checkedFailed 11→2、uncovered 196 与旧完全相同（无新 uncover/refuse/timeout）；剩 pairwise_scan、zip 新回归（`at 10 move from empty slot 7`，先最小：tuple/多组件 delivering each body 归 loop 行）、atomic `__g_62__`（真票，单定）。
- **1227**（lane-p6-audit）：235 `.cml` 在 `std::nop` 下 104 fail（context-class、archived、旧 API 漂移、真旧码）；22 文件改、20 过；3 残留：`graph_of` 导出漂移、timed `+` int/float、classic/nbody `float[30]` vs `float[]`（先 base 装确认）；提交在 850 后；**1233** 候 850 落定。
- **1210 余部**（lane-graph-fuse）：named 2 计划 13/13；`-Changed` 首跑在 1231.5 s 失联（无 plan summary、exit -1，不作读数）→ 重跑 `20261230_171915_35816`（-NoBuild，19 target＝453 计划/9655 fast；17:36 1048/0 FAIL），fallback 按 -Plan 两片；**残留两例移 1234**（`case_fuse_primitive` 3 Tuple、`case_draft_facts` 2 Tuple+1 ArraySlots；最小例 edit 1 Tuple/view+nodes 1 ArraySlots）；1210 收窄为 loop/stream/each_by+`count_check`；1229 后接 1234。
- **1230**（lane-fmt）：step 1 `1c2d6872c8` `-Changed` 在跑（2060/8579、0 fail）；step 2（F1/F2）草稿好；step 4（F5/N2）同车道并行写；每步一笔、各自交回，step 1 先进最近批。
- **1233/1234 新卡、1210 收窄**（cards.toml，随本批）；**1229** nbody count nan 归 1210 余部后。

## 2026-12-30T19:16+08:00 关卡 C-1216-1210（69e4bef49a）：批 59 落点 69e4bef49a03（pin e6de5f2378；named 2 计划 13/13，-Changed pass 9589/fail 28 全在 407 表 NEW 0；残留开 1234）

## 2026-12-30T19:55+08:00 交回与在办（1229/1230/850）
- **1229**（lane-graph-fuse）交回：枝 `lane/C-1216-1229-nbody-count-nan` @ `6284355196`（基 `69e4bef49a03`，1 笔，树净）；根因 `src/stdlib/std/exec/exec_plan.cpp` 3026-3037 旧别名分支 → 12 行 → 3026-3034 注释 + 落到既有 `!forwardsItsValue` 分支（3035-3037 `carried[at].push_back(at)`）；`calleeOf` 仍在 3232 用；`handedBackPlaceOf` 成员读算自身值不折进调用者位。`-Changed`（run `20261230_191806_39548_9en6`）：total 2397/pass 2378/fail 0/skip 19、**[NEW] 0 new red(s) against promotion 407**；5 改文件→9 计划；guards 0、AST ok（`1de4e70b19c236e5 ok`）、traces 0、doc-links 0；merge-tree 对 9eda rc=0、tree `4154082e93759cb42bc7f138a4df3d2765a1f5a0`；2 构建。**收进批 60（pin `6284355196`）**。
- **1230 step 2**（lane-fmt）交回：枝 `lane/C-1216-1230-call-cost` @ `9d21692007`（父 `b7ae2cd2b2`，7 文件 +51/−7，树净；merge-tree 对 b7ae `cc5e911f3d2c…` rc=0）。`-Changed` 基 b7ae（run `20261230_190658_43428_h014`）：109 计划/2645 条，pass 2617/fail 3/skip 25、**NEW 0 对 407**；3 红=407 表内（`runtime.graph_draft_ledger.never_rises`、`runtime.block_scheduler.the_block_answers_through_a_scheduler`、`runtime.block_identity.a_body_names_its_content`）；`graph_space -Tier all` 21/17/1 唯一红 `graph_space.library_gradients_do_not_pile_up`（旧）。指令数（各自预热后顺序重测）：fvm 5,945,751,773→5,020,354,268（−15.56%）、nvm 28,562,234,254→27,495,470,292（−3.73%）、nop +0.008%、jit 纯量 +119（噪声）；扣 nop 纯量 fvm −16.40%、nvm −3.78%。build：957 步、ccache 392 hits/469 misses、792.4 s、10 核；**469 misses = step 2 自有的 3 个头（`frame_layout.h`/`frame.h`/`exec_plan.h`）+ 换底带进批 58 的 1217 等核心头混在一起，未另量（D-1230-134 只给这句估计）**。规则 29/30 无。**step 4（F5/N2）本地备查**：本地临时 build（cfbb+2 文件）5 个 fault 计划零红（consistency.faults 465/136/0/329、jit_faults 46/11/0/35、operator_faults 4/4/0、write_fault_read 1/1/0、fault_preservation 45/12/0/33；本机无 native-jit），**尚未上构建机、未提交**；待构建机复验后单独提交。**收进批 60（pin `9d21692007`）**。
- **850**（lane-p6-audit）：① `0f7366d50b` 行写入（`slot_rows.cpp` 单文件）：6 个 collection-0 样本全 `checked yes passed yes`；点名 174：`cases=174 read=174 graphs=7118 uncovered=186 skipped=0 timedOut=0 checkedFailed=0 missing=0`（196→186，清 10）；`loop-components 70` 拆为 collect 57/shape 2/constant 1；fail13：`cases=11 read=11 graphs=186 uncovered=2`（3→2）。② `f8570b4d66` 段表（5 文件：`exec_plan.h`、`exec_plan.cpp`、`slot_rows.cpp`、`slot_check.cpp`、`plan_refs.cpp`）：`ExecPlan::SlotRowSegment{position,scope,begin,end}`、`plan.slotRows`、`slotRowSegment`/`slotRowSegmentsAt`；删 `slotRowOffsets`/`slotRowsAt`；段按当前最内 scope 键；entry 段只 entry 行、branch head 只自己臂的行、空段不建、同键不同行按名拒 `slot-scope-mix`；`slot_check.cpp runRows` 读一个 `(position, innermost scope)` 段；`plan_refs.cpp` 按段打印。**均未验证、未换底**（基仍是 `a96ade3ae7`）。③ `d729505d59b` 收集态（collecting 57 子集）行写完（`slot_rows.cpp` 单文件，未构建）。枝上共 9 笔本地 → 换底到 1240 落点后**压成 A（行写入）/B（段表+执行器契约注释）/C（收集态）三笔**、校验净改动行数、gate release 构建、重跑 6 样本+lc1/收集样本+named 174+fail13+段自检，报全 sha。**执行器动作契约五条已与 fuse 对齐并确认**：`Make`/`Read` 是对核视图（`exec_plan.h:1259-1262`），执行器动作只有 Copy/Move/Drop/Unpack（+以后 Spread）；壳由节点 opcode/循环运行时先造、构造只造壳+装不计数成员，计数成员走 Aggregate 行；`CalleeFormal` 行在调用前跨两帧、其余调用后；`Return` 为动作（callee 图尾→调用者结果槽）；`Capture(k)`=static area 捕获；`Element` 序号=Unpack 端口序或 append 序；**无收集循环 entry 段 `Copy(Constant→Aggregate(j))` 在 `Make(home)` 之前**；核对器不看 Aggregate/Element 目标（`slot_check.cpp:131-141`）。契约存档 `D:\Temp\518\850-exec-contract.md`。**fuse 等 p6 rebase+build 后全 sha 开 `lane/C-1216-850-execution`**；切换笔等 refusal=0（196→0）、F 的 run 行（Spread）在其前；F 的「加行种类 vs 改计划模型」待提。半页原文（十入口/每机制三件事）压缩时丢，现以 `D:\Temp\518\850-plan-196.md`（A–I 机制表）与 `850-loop-components-rule.md` 为底稿。
- **构建读数（一问：批 57–59 改核心头后换底车道是否整树重编）**：是——换底后 1230 957 步（861 编译+95 链接，ccache 392/469，792.4 s，10 核）、1213 build 8 958 步（ccache 445/417，745.2 s，10 核），慢在编译不在链接；纯 1230 自身 469 misses 中仅 3 个自有头牵出，其余与批 58 核心头混合（未另量）。
- **1219 已落**（`969bfb37ab`，19:53:53）：单条 merge-batch，build 869.6 s（323 步、0 hits/253 misses），尖已含 `da3a1cc650`；**1240 单枝快合 19:55:25 起**（对 969 做 merge-tree rc=0，树 `b999829c0017…`）；落点后钉它起 409。

## 2026-12-30T20:08+08:00 1227 派工 / 1128 build 14
- **C-1216-1227 交 lane-fact-layer**（1217 第二段交回后；新枝从 `e7530d49a2`、自绑 C-1216-1227）：三份基准（classic/binary_trees、classic/fannkuch、rq1/mandelbrot）loop...for 结果改 `->last` 入库；benchmarks/ 下全部 .cml 用现尖各编一遍（只编不跑），编不过一次改完；不加新闸门。
- **1128**（lane-stream-s3-fuse）rebase 到 `e7530d49a2` 完成（7 笔，尖 `2ecb4389ee`，25 文件 +2554/−913）；与 1219 合并一处（`declareUnit...` body 校验：1219 的 `hasBody` effects.count=functionRows + 每条 result/allocates 可解 + 缺项 decline 回源，与本枝「hasBody 段 0 图数=functionRows、无体记录 functionGraphs=0」合成一段）；`takeContextUnitBodyHit` 补 `bodyFactsGraphs_`；build 14 20:02:18 起、HEAD `2ecb4389ee`。build 13 电池全绿（70 s：pending_rows 7/7、verify1128 rc=0、seqtest cold=warm=0、soak 30×5 crash=0）；verify8e 9/9（run `20261230_195034_3324_yfsl`）。565 口径按「旧稿对不上、以实测为准」（M=797/K=592/事实 495/待析 302/缓存待析行读 105）。

## 2026-12-30T20:30+08:00 409/1240 与 1230 step4 基差
- **409：`new red`、未发布**。1240 的 7 条已绿（不在 red 表）；新红 1219 两条 + 1242 jvp + 1244（module_cache_invalidation）。
- **1230 step4**（lane-fmt，`08357a77df` 父 `9d216`，2 文件 +56/−11）：`-Changed`（基 b7ae，含 step2+step4）8728/8659/31/38/killed 1；NEW 10 = 4 条 `limit.raised.option.{nvm,fvm,jit,prl}`（`nodeFaults` 放 run 局部→depth 4000 每层多占栈→NVM SIGSEGV；改 NodeWalk 字段，重建复验中）+ 6 条 `modules.nn lr/lrit`、`si_*`（基差：e753 含 25af36e、b7ae 无；同树 e753 上绿）→ **选 B**：保持父 `9d216`/基 b7ae、交回时单列基差、等批 60 落点后再换底复验；批 60 的 1230 pin 改用含 step4 的新尖。

## 2026-12-30T20:40+08:00 交回 C-1216-1227（`67e1ca435a`；基 `e7530d49a2`；56 个 `benchmarks/**/*.cml` + `ast_hashes.txt` 56 行；4 笔）
- 枝 `lane/C-1216-1227-benchmarks-last` @ `67e1ca435a`（基 `e7530d49a2`，4 笔，树净；merge-tree 对 `e7530d49a2` rc=0、树 `e2eba28b1793`）。**进批 61**（不赶批 60）；等 1219 落点后换底到新尖、同 `-Changed` 重读（规则 16）。
- 改动：三份基准 loop 结果改 `->last`（`9064e49b02`：classic/binary_trees 2 处、classic/fannkuch 1 处、rq1/mandelbrot/model 1 处）；其余 35 个程序 loop 结果 `->last`（`2f89aecbb8`）；18 个历史程序迁现 API/dtype（`834c5d7643`：`with` 形参、`as f32[]`、`t3_conv` f32 标量、`t6` 去掉 `attempt` 改 fault-typed match、`training-residual-chain-inproc` 的 `graph_of`→`view { len(nodes(d)) }`、`q_a2` `add_constant(d, w[0][0])`、`c2_timed`/`window` 同步移出 timed）；ast 56 行重录（`67e1ca435a`）。
- 读数：235 个 `.cml` 逐 `camel check --no-cache`（e753 安装、只编不跑）234 独立过，`rq2/hotspot/window.cml` 是片段、按 measure.py 拼装后 rc=0；`-Changed -ChangedBase e7530d49a2 -Build release -Check ast-hashes,process-traces` run `20261230_202857_46472_yiya`：`total 179, pass 148, fail 0, skip 31`（9 计划，含 `feat.benchmarks.smoke` 全过）、`[NEW] 0` 对 407、`[TREE] clean`；ast 6649 files 0 stale；traces 4 commits 0 with traces（process-traces exit 1 report-only，树内既有 1085 条、提交说明 0 条）；doc-links exit 0。
- 规则 29：无计划期望/说明改动；`ast_hashes.txt` 56 行 hash 重录（随 .cml 改动，非放宽）；三处基准源注释改（q_a2 的 add_constant 只收 number/bool/string；window/c2_timed 的 timed promise 只有时钟、sync 移出跨度），依据 `graph.cml#add_constant`、`time.cml#timed`、`docs/reference/stdlib-system.cn.md:457`、15f61b3a2e 后 `tiles::synchronize` 读写 driver。规则 30：不动 `src/compile`。不加新闸门。
- 语义取舍（已报决策者，默认照说明记）：`add_constant` 只收标量 → q_a2 传 `w[0][0]`；`timed` 同步移到跨度外 → c2_timed/window 的 timed 读数今后不含最后一次 driver 同步。

## 2026-12-30T20:45+08:00 1227 不收（D-1230-143）：window 恢复、readings 撤、排除扫描
- **1227 先不收**：① `benchmarks/rq2/hotspot/window.cml` **恢复原写法**（同步留在 timed 内）；被 `UsesPromiseViolated` 拒是编译器缺陷（`uses S` 当成 `uses only`）→ 开 **C-1216-1245**（language；修检查处、不改标准库），window.cml 随该卡转绿；② `benchmarks/cc/readings/**` 是出读数时的记录、**不迁移**：1227 这一笔凡 `readings/` 下改动全部撤掉（含 `c2_timed.cml`）；若被编译检查或 ast 哈希清单扫到，在扫描范围里排除 `readings/`、不改文件；撤完报 `readings/` 下原改了几个；③ `add_constant` 只收标量，探针 `q_a2` 改法同意；④ 其余 53 个左右照收。1227 改完等 1245 落点再换底重读 → 批 61。

## 2026-12-30T21:00+08:00 1227 A 返工 / 1228 交回
- **1227 A（D-1230-143）已落**（`9559767974c`，枝 `lane/C-1216-1227-benchmarks-last`，尖 `9559767974c`，基 `e7530d49a2`，树净）：`benchmarks/cc/readings/**` **原来被改 11 个文件**全部恢复记录时原内容（`lib-compare/redo/batch_vmap.cml`、`optimizer/sharp-da7c07491f8a/` 9 个、`tiles-c2-standard-b100-20261203-225936/c2_timed.cml`）+ `benchmarks/rq2/hotspot/window.cml` 恢复原写法（`tiles::synchronize` 留在 `finish_window`/timed 内）＝**撤回 12 个**；`ast_hashes.txt` 这 12 行还原（整表 6649 行、0 stale）；**余 44 个 `.cml` + 44 行 ast 保留**（不是 53）。排除读数目录：ast 行还原 + 编译/回归扫描清单排除 `benchmarks/cc/readings/**`（224 个待编译，window 按 measure.py 拼装），不改检查器。B 合后换底新尖统一重跑 `-Changed` 再报 → 批 61。
- **1228 交回**（lane-prl-each；枝 `lane/C-1216-1228-cxx-with-params` @ `8f305a2c82`，底 `84538c8660`，树净）：省略 with 参的 `std::cxx::fold/dce/algebra` 与 `std::opt` 和全写同答 2/3/4/5、四后端逐名 PASS；根因 = 导入名用 `.ident()` 尾名在源模块顶层读声明（fold/dce/algebra 读不到 → NoMatchingFunction；`std::cxx::opt` 读到源顶层 opt → URI 相撞 InternalDiag）；修：`nameCandidates`/`namesAnOverload` 按源模块声明全名、`appendNativeDeclaration` 记 `candidate.declaration`、`sameArraySpelling` 一处判 `T[]`/`T[...]` 同形；新例 `cxx_with_params_omitted/written.cml` 2 例四后端 + `pass_call.plan.toml` 2 项 + ast 2 行。读数 `20261230_201825_35060_pj6g`：`6446/6426/8/12`，6 新红归零（stated_extents 2、stream_fuse chain 4〔nvm 超时=负载顶，单跑 4/4〕），`[NEW] 3`＝409 三条既有新红（干净底 `20261230_204006_34380_27cn` 3/3 同红，非 1228）；8 红在 407 表；5 检查 0 失败。**pin `8f305a2c82`，进批 61**（与 1128 同碰 `overload_candidates.cpp`，重演看冲突）。

## 2026-12-30T21:16+08:00 D-1230-145
- 批 60 不等 1219 现在起；1219 单独合在批 60 落点后；410 钉两者之后。**1230**：只落 F5、N2 另起一笔；**N2 判据加：depth 4000 不溢出、`run` 栈帧不大于现在（≤0x458）**。

## 2026-12-30T21:15+08:00 批 60 落 `77cb16e3f2`；1230 step4/F5 交回
- **批 60 落 `77cb16e3f2`**（21:11:44；1229/1230/1217/1242/1206；builds 1, 551.9 s；base `6b68bcafbb`；落点父 `0a889e0830`＋`0940a06a16b4`）。**1230 step4/F5 交回**（`b48143785a`，F5 only）：`-Changed` base `b7ae` `2645/2617/3/25`、`[NEW] 0`；`limit.raised.option.*` 全 PASS；点名 6 红归 base `b7ae` 缺 `25af36e`（e753 起转绿）；fvm 指令数 −11.24%；规则 29 无、30 收下。**卡 1230 不关**（N2 stack-neutral 另起一笔；判据 depth 4000 不溢出、`run` 栈帧 ≤0x458；落点后另点名 `modules.nn`/`tensor.shape_inference`）。

## 2026-12-30T21:45+08:00 1230 N2 交回 `80b715c4112f`（栈中性）；pin 批 61；F3/F4 继续
- N2 `80b715c4112f`（父 `dae8de82f6`，单笔）：`run` jmp 零栈、`runLoop<false>` 0x1d8、`runLoop<true>` 0x428 ≤ 0x458；depth 4000 `limit.raised.option.nvm` PASS；`limits` 116/116、`modules.nn` 63/63、`tensor.shape_inference` 24/24 → `203/203`；6 红按落点转绿（未改期望、没换底）；N2 `-Changed` 旧底 `b7ae` `8728/8663/27/38`、`[NEW] 6` 即上述 6 条、N2 无新增；6 点计划 661/661；fib nvm 指令 `26,556,386,489`（换底前 `29c18c`；对 after2b −3.35%；旧 N2 −5.89% 但帧溢）；规则 29 无、30 收下。**pin `80b715c4112f` 批 61**；**继续 step 3（F3/F4：行表/故障门无钩子快路径、PICK 内联）**，交回后关 1230。

## 2026-12-30T22:15+08:00 关卡 C-1216-1229（3a111bc943）：count 模式 nbody 输出与 default 逐字一致（-0.169075164 / -0.169087605），新例钉住。

## 2026-12-30T22:36+08:00 重启前交接快照（refcount-default）
- 1230：步③ F3/F4 `44e9ef7257` 批 62 在编；步④ 内联损失（`runNode` lambda 902M）另枝 `lane/C-1216-1230-inline-loss` 从落点起→批 63；卡 1230 关等 F3/F4 落点；1229 已关。
- 1227（A）`3a2455bb62` 批 62 在编（底 84e3；-Changed 187/150/0/37 NEW 0）。
- **850**（常驻）：F clean `395a0a9ff9`（命名 174 例 graphs 9943 / uncovered 43 = loop-deliver-consumed 30 + each-keyed 13）；p6-audit 做 E→C，refusal=0 后给 fuse sha；fuse 等。

## 2026-12-30T22:40+08:00 关卡 C-1216-1227（39d61a9ce7）：44 个基准程序的 AST 行与程序更新，ast-hashes 绿；-Changed 187/150/0/37 NEW 0；落批 62（d42ea3eb5f）。

## 2026-12-30T22:40+08:00 关卡 C-1216-1230（44e0ec1c4a）：四步各一笔读数：N1、F1/F2、F3/F4、F5/N2（fib fvm 4.47G→2.76G）；F3/F4 落批 62（44e0ec1c4a / d42ea3eb5f）；内联损失另枝。

## 2026-12-30T23:38+08:00 收工前记录（refcount-default）
- **C-1216-1253 交回并 pin 批 63**（lane-fmt；`lane/C-1216-1230-inline-loss @ d56a24246e`，底 `88d0f10097`，只 `operator_call.h` +7/−1：`runNode` 加 `CAMEL_ALWAYS_INLINE` + 引 `brpred.h`）：fib nvm 26,334,991,787→25,726,998,795（−2.31%）、fvm 2,757,674,563→2,757,731,295（+0.002%）、内联例 small_calls nvm 27,709,478,656→27,297,591,939（−1.49%）；`runNode<runLoop<false>::lambda#2>` 902M 消失、`runLoop<false>` 4,740,211,896→5,032,352,180、`onOper` 390M 仍以 `callOperator` 在（旧账）；`-Changed -ChangedBase 88d0f10097` 2209/2186/fail 0/skip 23、NEW 0、RUN_EXIT=0；规则 29 无改、30 一处；树净；merge-tree 对 a526 `829aa781`。
- **1230-call-cost 引入 PRL 丢故障**（1255 的归因，见 defects 23:38）：`b48143785a`（fvm: dispatch faults through a gate instead of checking every instruction，20:50，随 `a83f6a25d7` 20:59 落）删掉 `NEXT()/JUMP()` 里每次 `while (faultSkipAtPc(...))`，改成只在进入/catch 回顶/`handleFaultedReturn` 三处选 `faultTable`；FORK/JOINCHAIN 交结果时 owner 只读 `task.error`（已记故障不是异常）、join 后不重选表 → 链2 TAIL 越过本应跳它的门。已存安装：`promotion/e753`(19:55)/`fn-values 542da`(21:04) 0/20 干净，`fold-split 1178a5`(21:18，基 `f005dc79ef`) 起坏 9/20，往上各台 4–10/20。

## 2026-12-30T23:51+08:00 关卡 C-1216-1253（d56a24246e）：落批 63（T=67fc5a6af9，枝尖 d56a24246e）：runNode 加 CAMEL_ALWAYS_INLINE；fib nvm −2.31%、fvm +0.002%；-Changed 2209/2186/0/23 NEW 0；规则 30 一处。

## 2026-12-31T00:03+08:00 重启前交接快照（refcount-default；批 63 已落）
- **绑定（车道→卡/枝@尖/树）**：850→lane-graph-fuse（`lane/C-1216-850-execution` @ `e9298f760b`，树 prl-584b；850-slot-table 已落 T；② 原子 switch 进行中：operator_call.h+loop driver+节点壳+nvm → 三后端/JIT → 删旧 → 文档/读数；已 drop p6 6 笔；契约：CalleeFormal(i) 全实参 ordinal → `calleePlan.calleePortSlots[i]`、FILL/Bind/构造 shell-only（counted 由 Copy/Move/Unpack→Aggregate 行装）、uncounted 状态/字不进表由老 driver 搬）；1233→lane-p6-audit（`lane/C-1216-1233-last-only` @ `c63af7e3b7`，树 tangent-tuple；换底 T 后补 `stateComponents` 行+改契约注释为 `calleePortSlots[i]`，重取读数）；1218 没人做（p6 之后接）。
- **等待**：850-② 一大笔；1233 终读数（`-Changed -ChangedBase 67fc5a6af9`，`attempt.places.prl` 挂 1255）；批 64 等重启/00:40。


## 2026-12-31 00:32 协调者（重启交接更新；接 00:04 快照，若重启照此续）
- **411 已发布**：develop=`7aa359a68b`、tag `promotion/411`、record 枝 `record/promotion-411-7aa359a68bc6`（record `d2a2fca168c4` + durations `38cad6f4c9c6`）、records 落 integration `b4cf26cafeb5`；3 条 new red 由 12-30 卡表认领（`autodiff.int_array_state_last.{nvm,fvm}`→C-1216-1260、`registry.no_env_switches`→C-1216-1259）；发布后 daily-all 记 `not due`（记录 1.2 h < 20 h，没白跑）。
- **12-30 daily-all 记录**：`2026-12-30-daily-all-84e3abcefc`（reds 58 行 = reds.txt 58/58；较 12-29 的 60 行新增 8、转绿 10；落 `6c831874021d`）；C-1216-1258 已关；8 条新慢红复核卡 C-1216-1264（tools，lane-rule-engine-b：安静宿主点名复跑，分 load 噪声/真红、核已有卡）。
- **现尖（docs 批后）**：`cd62cd5d47` = `b4cf26cafe` + 1262/1263/1265/1266 四卡（**没有 12-31 promotion-reds-cards.tsv**；411 起算用 `promotion/411` 与 12-30 卡表）。
- **新卡与派工**：C-1216-1261→lane-loop-delivery（T 上 4 页文档片段编译 Invariant Violation；**根因=1248-P1 `0221fcacd8`**，`builder_support.h(236) linkNodes`；等 kernel-tidy 核 P2a 是否已修，不混 1260）；C-1216-1260→lane-moved-witness（1177 `4a57b807ae`/`b49e86a7ac` 后 autodiff 两条 new red；先判期望更新/回归）；C-1216-1259→lane-exec-unify（去 `test/passes/test/plan_refs.cpp` 的 `CAMEL_PLAN_ROWS` env 读，不动 LEDGER）；**C-1216-1262 / C-1216-1263→lane-p6-audit**（D-1231-2：先一类一笔 1262，再四 1263，排 C-1216-1218 前；先收尾 1233 交回；只动 `slot_rows.cpp`/`slot_check.cpp`，fuse 写后端不重文件）；C-1216-1265（module-cache）/C-1216-1266（defects）排队等空位；C-1216-1264→lane-rule-engine-b。
- **批 64 待起**（等重启或 00:40）：pin = C-1216-1257 `351970ad53`（lane/C-1216-1257-stdlib-example）、C-1216-1252 `f775dd6835`（lane/C-1216-1252-subscript-element-type）、C-1216-1241 `07ad971f3a`（lane/C-1216-1241-opt-reds）、C-1216-1248-P2a `9149a3bd7a`（lane/C-1216-1248-compile-path-p2a）、C-1216-1214 `bed5985d88`（lane/C-1216-1214-with-args-enter）、C-1216-1249 `772aa04d30`（lane/C-1216-1249-header-stage3，已换底到 `6c83`，待交回确认）、C-1216-1220 `e902bc4612`（lane/C-1216-1220-cache-loaders，待交回）。P3 `c7e7a3d99d` 等 P2a 落点再换底；1154 仍 WIP1 `0f748e1288`（已催继续 iii）。
- 进行中：1233（p6）、850-② step2（graph-fuse，已催继续、边做边提交）、1250（prl-each）、1251（call-record）、1255（fmt）、1225（stream-s3-fuse）、1249/1220 交回在途。
- 本地已合 develop 的枝清掉 30 条（merged 9 ≤ 20）；CI run 52782055380 linux-x64、win-x64 两腿红，红名归属待 merge-seat-2 抓。

## 2026-12-31T01:52+08:00 1233/1262 暂缓进批（p6 定性两条红）+ 850-② 提交整理提醒
- **1233 `73b648efcc` + 1262 `c7bd6d4b47`** 不进批 65：p6 交回 1262 时带两条须归因红（`opt.inline loop_wait_after_inline.body_node_out_of_range.refused` 自检 rebuild 里 `std::nvm` 先 `bad_function_call`，疑 1233 的 loop 记录/rebuild；`autodiff.int_array_state_last.{nvm,fvm}` 含 1233 树打 `split does not build this function` 而非期望 `READING_REFUSAL cause=loop`，疑 1233 last-only 改诊断）→ 令 p6 在 1233 单独枝上定性，修 1233（另起新提交；rebuild 补 callee/sequence、拒绝保持 cause=loop，1260 期望不动），1262 两笔 rebase 到新 1233 尖后进批 66。1262 卡面三事算做到；plan-slots 62 新真缺行→1263，口径不放宽。
- **850-②**：`lane/C-1216-850-execution` 比 integration 多 8 笔（插件提醒）；已令 graph-fuse 在最终读数前把中间态合成一两笔（3b 收尾一起整理），已做读数的贡献原样进批。
## 2026-12-31T02:00+08:00 1233 两条红定性（① 已修 2c89f5d941；② 旧底非回归）；1233+1262 rebase 现尖后进批 66
- ① `opt.inline loop_wait_after_inline.body_node_out_of_range.refused`：1233 单独尖 `73b648efcc` 红（`body_node_out_of_range` 打印后 `bad_function_call`）——`planStateComponents` delivering 分支经 terminal_readers 走查，重建时 `calleeOf/sequenceUseOf` 空，`sequenceQuestionWith` 调空 `std::function` → **已修 `2c89f5d941`**（`terminal_readers.h`：无 callee 表走查不把 Func 调用当终端读者；保护式，不改自检语义）。
- ② `autodiff.int_array_state_last.{nvm,fvm}` **非 1233 回归**：输出 `READING_REFUSAL {"transform":"jvp",...,"cause":"loop"}` = 1260 新钉期望；枝底 `67fc5a6a` 早于 1260 的期望更新（`7f8f308591`）故红。现尖 `429e51cddd` 已含 1260 期望 → **不 cherry-pick，1233 三笔 rebase 到现尖**；1262 两笔 rebase 到新 1233 尖；重跑 2 named + 5 plan_refs（含 `slot_check_selfcheck`）+ `-Changed` 对 412 表 → 交回两尖 → 批 66。1262 卡面三事已收；plan-slots 62 新缺行→1263。
## 2026-12-31T03:34+08:00 关卡 C-1216-1233（c61fb948fe）：批 66 落（merge c61fb948fe）：last-only；0 new 对 412；2 点名绿。

## 2026-12-31T03:34+08:00 关卡 C-1216-1262（8053dc5a75）：批 66 落（merge 8053dc5a75）：slot-check 拒绝；0 new 对 412；plan_refs 4/4。

## 2026-12-31T05:34+08:00 1263/850 中段（未交回；D-1231-43 会话回收）
- 1263 step10：`PLAN_SLOTS_SWEEP cases=6026 read=4323 graphs=345860 checked=345858 passed=345843 failed=15 uncovered=2 skipped=1703 silent=0`（BAD 18→15，新 0；15=7 read-empty 检查侧 + 5 make-full 现场态 loop + 2 reduce + fannkuch@134）；p6 在 rebase+压 2 笔+新尖重取。
- 850 build#2（05:16）验：p1–p8/q1–q8/r1–r5/shapes nvm 全对、q8 check 过、lvs 仍 no；build#3 编译错（`loopRunsByRows` 命名空间）修后 build#4 在跑；三处根因（①`slot_rows.cpp` install 块交付重复加 `!loop.delivers` ②`endedWithRepetition` plan 参数取 `loop.slots[k+j]` ③lvs 非 body port 成员在生产位置发 Make）p6 已准 ①。

## 2026-12-31T05:52+08:00 1263 交回（`2f012e1d47`，底 `158b50dc1b`，2 笔）
- 6 文件 +698/−843（净 −145）：循环初值 6→1、找条件端口 5→1、enclosingPort 4→1、条件使用出行 4→1、端口放置 ~9→1，slot_table.h 与全局开关在切换笔删；规则 30 五族各一处、旧副本删净。
- 读数 run `20261231_051805_41128_e24k`：`-Changed -ChangedBase 158b50dc1b` 9868/9800/26/42 skip38、**NEW 0 vs 415**；`-Check plan-slots` BAD 15 与 step10 逐行同（新 0）、uncovered unknown 1（20 s 读截断）；plan-fields 0（fields=32、9208）、ast-hashes 0/6701、doc-links 973/973；merge-tree 对 `b45611fff2` rc=0（05:52 预核树 `96e6f5406e16`）。
- 遗留 15 条：7 read-empty（check 侧 mode 2 回退 scope-0 段）、3 读侧（嵌套 region capture 与外层环 state 端口同 data slot 不同 node，scanStatePort 按 node 比）、5 make-full（state_in_place_block×4、fold_view）→ 新卡 C-1216-1304/1305（本线）；1263 不进 68c，进 68d 候选。
- 规则 29 无；规则 30 五族合一（净 −145，卡估 −900 未达，已如实报）。

## 2026-12-31T06:05+08:00 关卡 C-1216-1263（8e4fa65706）：落批 68d（merge 8e4fa65706a4，含到达合并 46542e18da）；-Changed 对 415 表 NEW 0（对 416 行同）；plan-slots BAD 15 遗留→卡 1304/1305；plan-fields/ast-hashes/doc-links 绿；规则 30 五族一处

## 2026-12-31T06:06+08:00 关卡 C-1216-1263（8e4fa65706a4）：落批 68d（merge 8e4fa65706a4，含到达合并 46542e18da）；-Changed 对 415 表 NEW 0（对 416 行同）；plan-slots BAD 15 遗留→卡 1304/1305；plan-fields/ast-hashes/doc-links 绿；规则 30 五族一处
- 批 builds 1（273.3 s）、total 479.0 s；落点结构含到达合并；1304/1305 现起底于此尖。

## 2026-12-31T07:03+08:00 C-1216-1304 交回（枝 `lane/C-1216-1304-slot-check-fallback` @ `3d10d8afcb`；底 `8e4fa65706a4`；仅 2 文件 `slot_check.cpp`/`slot_rows.cpp` +62/−24；树净；进 68h 单条）
- `-Check plan-slots` 新尖全量（run 063903_4456）：`cases 6037 / read 4333 / graphs 347877 / checked 347874 / passed 347869 / failed 5 / uncovered 3 / skipped 1704`；**BAD 15→5，10 条目标名全清零**；余 5 全是 **1305** make-full：`fold_view foldLoop@26 slot17`、`state_in_place_block `grownByIf@26/`grownOrKept@23/`grownByChain@38/`grownByMatch@33`。
- 点名（`-Tier all -Backends all -Check plan-fields,ast-hashes`，run 064703_41088）：10 plan/36 entries，34 pass/2 fail；10 例逐例 PASS（`match.complete`、`value.match_values`、`framed.operators`、`struct_match`、`multi_pattern`、`agree_with_fvm` 覆盖 `trans/cpp/exec/strings`、`reduce_plain/nested`、`ssa_lowering.fannkuch`）；`inline_unused_branch_effect_lost` 用覆盖条目 `progen_fixed`（已知 slow baseline，48 wrong 不含该名）+ 直接四后端 `-RunCamel` 全 exit 0 空输出；两 FAIL（`progen_fixed`、`framed.operators.compiled`）=12-30 daily-all 已知 red，非本改引入。
- `-Changed -ChangedBase 8e4fa65706a4`（run 065112_19784）：2209 例 0 fail、`[NEW] 0 against promotion 416`、checks 4 run 0 failed（process-traces 仅历史文本 report-only）、plan-fields/ast-hashes/doc-links exit 0。
- 改法：① `slot_check.cpp` 只 mode2 传 `exact=true`（`rowSegment`），臂/入口不回退 scope-0；② `slot_rows.cpp` `isStatePort` 按同槽（`dataIndexByRef` 相等且 slot>0）补同 node 匹配，替掉 `scanStatePort` 7 处 `valueBehindGates==portNode`；两处 deliver `if (usesOf[...].empty())` 守卫删、始终 scan+`scanArmInstalls`、`appendUse` 按 (position, install, release, spread, target.kind, target.index) 去重（旧路 grep 0）。
- 规则 29 未改；30 旧路无。merge-tree 对 `26fbbc7dd7` rc=0 树 `a76829869125`。**1305 的 5 条仍留 1305**（未动）。

## 2026-12-31T07:08+08:00 关卡 C-1216-1304（e300f7ebeb）：落在 e300f7ebebf2（批 68h 单条，批合并 296854f1d9b8）；plan-slots BAD 15→5（余 5 全归 1305）；10 例逐例点名 34 pass/2 fail（两 FAIL 均已知 slow red）；-Changed 对 416 表 NEW 0；规则 29 未改、30 旧路真删；2 文件 +62/−24。

## 2026-12-31T07:13+08:00 1304 落 68h（`e300f7ebebf2`）；1319 修复交回待 68i
- 68h 落 1304（详见 release 07:13）；1304 卡关；plan-slots BAD 15→5、余 5 全归 1305。
- 1319（418 新红修复）交回 `c1eb46709bc`（1 笔 −7，`builder_with.cpp` with 实参恢复旧路）；发 68i 单条；落点后起 420（含 68g+68h+1319）。
- 850 按 D-1231-55 改行产生+nvm（Word），不入批；1254 已派 lane-exec-unify；1246 改派 lane-nvm-residual（1286 等待业主期间）；1154 换底；1286 等业主两文件。

## 2026-12-31T08:14+08:00 850 阶段①（D-1231-61 开关）与 iterate_map 根因
- `5647b8f17c`（fill.h/fill.cpp/shaped_operators.cpp，+34/−12）：`writeRuntimeFillSlots(..., countedByRows=false)` 默认写全（旧行为）；`runConstruction`/`runBind` 传 `rowsRunFor(graph)=layout && slotRowRefusal.empty()`，被拒图自己写计数成员/捕获——过渡开关，四后端接完后与被删旧路同枝删；规则 30 已记「不加不减期望」。
- build#15 exit 0；读数：fill_slots (2,1)、fill_with_pack 3 4 / 2 1、neuro 0.869892、e1 [2,3,4]/[8,10]/[1,3,6]；**iterate_map 仍错**——其 plan 是**接受**的（main rows 154，无拒绝），真根因不在开关：`loop_frame.h` 退出行先 `move 计数组件槽→值元组成员`（源槽清空），`writeLastOnlyEntries` 又从已清空组件槽造 tape 条目 → 字符串成员 null（`(acc+"x", last+1)` → `null 2`；`(acc+"x", x)` 正常）。
- 修法：`lastOnlyEntryOf/writeLastOnlyEntries` 加 `fromValue`，行路径退出从值元组成员读（`writeLastOnlyEntries(frame, loop, true)`），旧路仍读组件槽；build#16 在跑。决策者同意；旧路那份随阶段二（删 loop_frame.h 行路手写）删。
- 1315 已交回（`lane/C-1216-1315-vmap-array-sum`@`0498026c1e`，底 `06386414d6`，2 笔；-Changed 6650/6619/18/13、NEW 0 vs 417、rulesets 99/49/0/50、慢例 8/8、点名 14 红全在表、规则 29 keys 191→195/金标 209→213、30 只加新键）；已进 68k（seat-2）；1316 已绑 `refcount-base` 起枝；1218 已绑 ree-recorded（refcount-default 第二车道）。

## 2026-12-31T08:20+08:00 68k 落 1315（`8a68b5202ea1`，批合并 `08467cf6d650`）；1315 卡关
- 1315（lane/C-1216-1315-vmap-array-sum@`0498026c1e`，底 `06386414d6`，2 笔，6 文件）：build 127.0 s、regen 119.0 s；首推 `08467cf6d650` 被拒，并入新到 `955c37aa09f9`（关 1273/开 1321 卡/记 1269/850/1318）后重推成功；**落 `8a68b5202ea1`**（parent `955c37aa09f9` + 批合并 `08467cf6d650`；1315 尖 `0498026c1e` anc rc=0）；merged 1、skipped 0；moved-entries 9220→9221（+1 例）；**1315 卡关**。
- 下一步：68l 等 1269/1321/1246 第一笔/1301/1320/1254/1279/1154/850 交回；1318 第五笔（D-1231-62）等决策者；1218/1316 在跑。

## 2026-12-31T09:31+08:00 D-1231-73/74/76；850 阶段②③ 落片；1323 不做
- 850：阶段② `ce3b3751f9`（三数 0 行种 / 删手写 1 处 11 行 / 剩 6；旧路 `bindLoopState(Home,k==1)`→`loopStateComponent(loop,frame,0)`；新拒 `loop-deliver-plain-state`）；阶段③片1 `f450f1f063`（containerSlotOf components moment=stateSlot、delivering components 去掉 round copy/exit move 改 exit Drop、loopEnd 值元组写全成员；p_d1 `(xx, 2)`、p_h2 rows 33 passed yes）；片2 `48e237bbd2`（k==1 普通值 delivering Word 行；收窄 `loop-deliver-plain-state` 到只剩 k>1 全 plain 元组；pc9 33 plan 全 `passed yes`/`reason none`，f2/f3/collection 原拒现身行走；p_j1b rows 44、p_j1c rows 7；三数 0/0/6）。
- D-1231-73/74 状态字规则（普遍；每分量一格槽住端口槽；k>1 全 plain 元组不许每轮 Make 重建；收集侧同样改；交回前 `loop-deliver-plain-state`=0、拒绝种类只减；验收全 plain 元组 count-mode 两档分配不随轮数涨）；D-1231-76：1323 非缺陷（repetition.cn.md:55 if 不成立那轮不交值不改状态→`a` 永 1→无穷循环，四后端超时对）；p_k2 用例改写 `loop a=0,b=1 for i in 0..6 while a<4 if i%2==0 do (a+1,b+2)`（nvm `k2 [(1, 3), (2, 5), (3, 7)]`），D-1231-73「合法程序卡死」作废。
- 下一步：850 第 2 条（k>1 全 plain 元组端口槽只搬字→删拒绝）→第 3 条收集侧→阶段④-⑦；交回前整理 1–2 笔。

## 2026-12-31T09:45+08:00 850 片 3 落 `3fd935d9be`；count-mode 口径纠正；暂停点
- 850（lane-reds-448）：`3fd935d9be`（k>1 全 plain 元组 delivering 区间形走行 `rows 26 passed yes`；filter 归既有 `loop-deliver-filter`；`loop-deliver-plain-state` 只剩无 cond 一形；pc13 33/33）；片 2 `eb02ec1e55` 已收（k>1 带 cond 端口槽行；p_j5 rows 13、p_j1 rows 70、p_j5b rows 20 全 passed yes；三数 0/0/6）。
- count-mode：旧底 `8e4fa65706` 无 `--gc kind=count`（新尖有，`docs/cli.md:629` 滞后已报决策者）；旧底带 kind=count 任何循环 `loopBegin` SIGSEGV；`std::profile` 需 profile build——`-Build profile` 存在且是 camel-remote 默认（RelWithDebInfo，约 290 s+缓存）。换底到新尖后 profile build + `--gc kind=count` 取两档轮数 allocations aggregate/per-step（profile 仍崩即停报栈）。
- 暂停：无 cond WIP（`loop_frame.h` `loopRowsOwnPlainState`、`loopTest` 跳过 `bindLoopState(Home)`、`loopEnd` 轮末先 bind；`slot_rows` 未动，不能用 Unpack 要轮末 `Drop(home)` 放 `loop.position` roundScope）存 `D:\Temp\lane-reds-448\850-nocond-wip.patch`；树净 `3fd935d9be`。

## 2026-12-31T10:00+08:00 报点（02:00 UTC）
- 850：`3fd935d9be`（片 3）起补无 cond 形→删 `loop-deliver-plain-state`，第 3 条、④⑤⑥、整理、换底+profile count-mode 取数。
- 1218 排 refcount-default 第 2 位（等堆 <26 稳后绑空闲 lane）；518 旧回收器退场不动。

## 2026-12-31T09:54+08:00 850 片 4 `8381770c38`：`loop-deliver-plain-state` 真删
- build15 `run 20261231_095009_21416_lxmx` exit 0；green15 0 失败；pc15 33/33 全 `passed yes reason none`。
- **无 cond 一形语言里无语法入口**：`loop ...` 后必须 `for`/`while`/`if`，`loop a=0,b=1 do (...)` 报 `SyntaxDiag::UnexpectedToken: Unexpected 'do'; expected 'for', 'while' or 'if'` → WIP 的 `loop_frame.h` `loopRowsOwnPlainState`/`loopTest`/`loopEnd` 改动无对象，**弃用（patch 只留档、不合入）**。
- k>1 全 plain 元组 delivering 三形归宿：while → 端口槽行（`p_j5 rows 13`）；for（带/不带 while）→ 既有行（`p_rng`/`p_rng2 rows 26`，输出 `[(1, 3), (2, 5), (3, 7)]`）；if → 既有 `loop-deliver-filter`（旧路同输出）。`loop-deliver-plain-state` 整块删（含 `anyCountedState`/`plainTupleRows`/`plainTupleNamed`），拒绝 kinds −1、旧路入口少 1 kind；两形状 `p_w1`/`p_j1` 等一致；三数：接行种类 0、删旧手写 0、剩 6 处、旧路删 1。
- 下一步：第 3 条（收集侧 k>1 plain 去每轮 `makeLoopStateShell`/`readLoopNextPlain`/`createLoopStateTuple`/stateSlot 状态元组与 Unpack/Make；状态词住端口槽，收集元素元组保留）；阶段④（含「请 p6 复核 unpack 端口语义」待列条）；⑤删旧路；⑥文档；整理 1–2 笔；换底届时尖；全读数（-Changed 默认 fast 对 422 表、四后端、`-Build profile`+`--gc kind=count` 两档）。

## 2026-12-31T09:56+08:00 1218 派 lane-graph-fuse
- 1218（refcount-default 第二位置，D-1231-82）：构造小对象不再另造临时数组（`shaped_operators.cpp#runConstruction`、`fvm/bytecode_semantics.h` 构造；`small-values-plan.cn.md` 段 0）；done：`alloc_small`/`spectral_norm`/`binary_trees` 每次构造堆分配次数减一、四后端不变、`-Changed` NEW 0。树 free-recorded（无本卡提交，从 `ae04ab8efa` 新开）。

## 2026-12-31T09:59+08:00 850 第 5 条：`loop … do` 参考页自相矛盾（不是 parser 缺口）
- 参考页 `docs/reference/repetition.cn.md:53` 正文：「**头上至少写 `for`、`while` 之一**」；同页 `:17` 文法行 `'loop' loopState (',' loopState)* loopFor? loopWhile? loopIf? 'do' blockExpr` 却全可选；`src/compile/include/camel/compile/gct/node.h:335` 注释跟随 `:17` 写成可选；parser `parser_expr.cpp:1836-1838` 注释/行为按「有状态必须 for 或 while」（`:1851-1853` `if` 不代替它们，`:1862-1863` `while` 单独也拒）。实测：`loop for x in xs do println(x)` 过；`loop i = 0 do i + 1`、`loop a = 0, b = 1 do (a+1,b+2)` 报 `SyntaxDiag::UnexpectedToken: Unexpected 'do'; expected 'for', 'while' or 'if'`；prelude 无状态头裸 `do` 写法（`:1439-1440` 带 while/for）。
- 已报决策者（问句+默认）：**默认文档侧**——改 `repetition.cn.md:17-18` 文法与 `node.h:335` 注释对齐 `:53`/parser，parser 不动、`loop-deliver-plain-state` 删除保留；若按 `:17` 接受则另开卡恢复无 cond 行。交回时单列「参考页/注释与实现差」。

## 2026-12-31T10:02+08:00 1218 只读核（停手；未动文件）
- 树 `D:\Projects\Camel-wt\free-recorded`，枝 `lane/C-1216-1218-construction-scratch`，HEAD `ae04ab8efa`（枝指针由 `2a603d9e8a` 前移，无本卡提交）；porcelain 空；未起构建/测试。
- 落点（`refcount-default/small-values-plan.cn.md:5-7` 原文）：**nvm** 走 `src/stdlib/std/exec/shaped_operators.cpp#runConstruction`（111-159；`std::vector<slot_t> values` 124/reserve 127 ＋ `std::vector<gc_slot_idx_t> placed` 125，仅 with 参数或 >256 时用；nvm `nodevm.cpp:1012`、macro eval 也走）；**fvm/jit** 走 `src/stdlib/std/fvm/bytecode_semantics.h#constructOf`（现路径在 `std/std/fvm/`；157-184，`fillValues` 177-181；空参数路另 `captured` 162-166；`gotovm.cpp:1490/1504`、`jit/runtime/trampoline.cpp:450`）。写入口 `src/kernel/core/rtdata/fill.cpp:23#writeRuntimeFillSlots`（span 槽+span 值；免临时数组要单值写入口——旧脏装有 `writeRuntimeFillSlot(Object*, Type*, int32_t, slot_t)` 形，但未提交已丢）。同形未点名：`struct.cpp:1725#__fill_value__`（两 vector，`builtin.cpp:653 {"op/fill"}`）、`generic.cpp:1563`（折叠期，编译期）——是否算「一带」待定，默认只算卡面点名的两条构造路。
- **口径：现成两条都量不到这个临时 vector**——`std::profile` allocation 行只数 Camel 分配器（`docs/cli.md` 明说 `new`/`std::vector` buffer 不可见）；`--gc kind=count`＋`std::profile gc_stats=1` 是 count space requestedBytes（`gc_debug.cpp:56-64`/`gen.cpp:1432-1461`），`spaces` 只印 graph/perm/meta（`mm.cpp:380-399`）。要「每次构造堆分配次数减一」须 host 堆计数（`operator new` 计数 / LD_PRELOAD / MEMPERF 构建；构建机只有 strace，无 valgrind/heaptrack）；早先脏树上试过 allocprobe（`test/tools/allocprobe` + `zz_alloc_probe.plan.toml`）但**未提交已丢**；旧脏装 `~/retained/free-recorded-2144178042/latest`（2a603d9e8a+dirty 4）是残迹，树/历史/host buildtree 都无那 4 文件。故三例基线数**停手令下未起构建、未报价**，等放行/重启 + 量具定了再做。
- 已报决策者（测量口径问题+默认：只算两条构造路、先补 host 堆计数量具）。

## 2026-12-31T10:03+08:00 D-1231-85 更正 D-1231-84 第 2 条
- `program.cn.md:179-181` 本来就对（180 行是「有状态、只有 while」），**不改**；`repetition.cn.md:17-18` 与 `node.h:335` 注释照 `program.cn.md` 三行写（repetition 用 `blockExpr`；node.h 注释同三形，下文措辞改「至少其一」）；其余不变。已转 850（若已动 `program.cn.md` 撤那一 hunk）。

## 2026-12-31T10:05+08:00 D-1231-86 1218 判据改为「代码里没有临时数组」
- 不做量具、不补探针（`writeRuntimeFillSlots` 收「取第 i 个值」的模板取值函数、非 `std::function`，从帧直读写入目标；两条构造路+空参数闭包路共用；`makeBoundFunction` 收取值函数或帧加下标表；nvm 的 `placed` 去掉，槽号由 `constructionSlotAt` 逐个取；`struct.cpp` 的 `__fill_value__` 若也调它则签名一致、不留新旧两版；`generic.cpp` 折叠期不动）。
- 判据：① 三条路无 `std::vector`、无 `new`（>256 成员也一样）；② 计数的成员加减次数与改前同（现有 count 模式用例核）；③ `-Changed` 无新红；④ 速度并进换表之后那次工作站读数，不单独测。卡面 `do`/`done` 与 `small-values-plan.cn.md` 段 0 已同步；**先停着，重启后或堆低于 26 再放**（放行时把这段和本卡发给 lane-graph-fuse；它已解绑）。

## 2026-12-31T10:14+08:00 850 第 3 条落地 + 文档/注释（D-1231-84/85）
- 树净：`400613693f`（运行时/行）、`e0eababd1a`（参考页/注释），dirty 0；build `20261231_100001_42768_l0zg` exit 0（159 s；构建机 load 23 非静）。
- 做法（`400613693f`）：collecting block 加 `anyCountedState` + `plainWords = stateTupled && !anyCountedState && !hasFilter`；plainWords 跳过入口 `Make(stateSlot)`→入口 k 行 Word 写端口、头/cond 行与无 cond 头行、轮末 `Make(stateSlot, roundScope)`、出口 Unpack/move；保留轮末元素 Unpack 与 `<testPos> Make(stateSlot, exitScope)` 值元组。运行时 `loop_frame.h` 新 `loopStateWordsInPorts`；loopBegin 不建状态元组、`heldInPort` 含此形；loopTest 无 cond 不绑（hasCond 仍 CondPorts→body）；loopEnd `stateTupleRebuilt` 加 `stateOwned`，else 走既有 `home = hasCond ? stateCount : bodyStatePortIndex` + `loopPortSet` k 个；loopEnd hasCond 绑源→CondPorts；exit 值元组由 loopEnd 2845-2853 按 body 状态端口写 plain 成员（原有）。
- 数：新增行种类 0；删旧手写行 0（条件化省略）；余手写点 6。rows 读数：p_j1 `rows 68`（原 70）、p_col `rows 33`（原 37）、collection `rows 64`、shapes 57、iterate_map 162、state_sequence_struct 93 全 passed yes。j3 现行：无 `@37 make 23`（其余同前）。行为：j1-j6 输出正确（`[(1, 1), (3, 2)]` 等）、p_col/p_w1/green 全 passed yes、pc 25 项全 yes。
- 文档/注释（`e0eababd1a`）：`repetition.cn.md:17-19` 全可选两行→三形（与 `program.cn.md:179-181` 同句，用 `blockExpr`）；`node.h:335-341` 注释→三形+「at least one of the two」；`program.cn.md` 未改（曾改已撤）；`camel-for-ai.md` 未手改：`--check` 本树只报 `camel-for-ai-stdlib-signatures.md` 需本地 build 比声明，`camel-for-ai.md` 只把 `loopExpr` 列为 `dataExpr` 成员、不含 loop 文法；依据 `repetition.cn.md:53` + `parser_expr.cpp:1836-1838,1851-1853,1862-1863`；parser 未动、`loop-deliver-plain-state` 删除保留；单列「参考页/注释与实现差」。
- 下一步：阶段④（Unpack/Spread/exit 值 + p6 复核条目先发我原文）→ ⑤删旧路 → ⑥文档/整理 1–2 笔 → 换底（先 fetch 报 clean base/tip/merge-tree）→ 全读数。已提醒：行数期望若改了计划期望须规则 29 单列；`-Changed` 对 422 表、四后端、profile+count 两档照旧。

## 2026-12-31T10:14+08:00 850 阶段④ 中途：filter 条件漏 SIGSEGV 已修；新 SIGSEGV c1；d1/f1 问归属；P1–P8 转 p6
- 环境：build `20261231_100740_22948_loic` exit 0（host tangshan88，release，189.3 s，load 23.14 非静），tip `e17784af4f`，树净；三数：新增 row kind 0、删旧手写行 0、余手写点 6；**本段未改任何 test plan/golden/断言**（`rows N` 均为读数：p_j1 68←70、p_col 33←37）。
- ① item 3 运行时条件漏 `hasFilter` → SIGSEGV（colf：collecting k>1 全 plain + filter）：`e17784af4f` 改 `loop_frame.h` 一处 `stateTupleRebuilt = collects && !loop.stateComponents && k > 1 && (stateOwned || loop.hasFilter)`；修后 colf `[[(2, 3)]]` rc=0 rows 17、colf2 16、e1 `[[(1, 3)]]` 19 全 passed yes。
- ② **新 SIGSEGV 未修**（探针 c1：delivering k=2、两状态都 counted 数组、hasCond、无 filter/collecting：`let c = loop a = [0], b = [1] while len(a) < 3 do (a + [1], b + [2])`）：rows 24 passed yes 但 rc=139；bt `#0 GenerationalAllocatorWithGC::markObject ← #2 Frame::updateRefs ← #3 FramePool::forEachActiveFrame/traceActiveFrames ← #5 markPhase ← #8 safepoint ← #9 loopRoundSafepoint ← loopEnd`（loopEnd 轮尾 safepoint 扫帧撞坏引用）。同形 collecting c2 rc=0 rows 43。host 只留 latest 一份 install，无旧 build 直接对比。**我的判断：归 850 阶段④（counted tuple 换手），先判旧路是否也崩：旧路 rc=0 → 是本枝回归、必修；旧路也 139 → 先报决策者并按旧红/另案处理，不把 850 卡死。**
- ③ 仍拒：d1（k>1 plain delivering 无 cond/iterates：`let s = loop a=0,b=1 for y in stream([1,2,3]) do (a+1,b+2)`）→ rows 0、`loop-deliver-state-ports`（旧路 rc=0 正常）；f1（k>1 plain delivering + filter）→ `loop-deliver-filter`。**我的判断：d1/f1 属 850 阶段④**（delivering 每轮交出的值同一规则；旧路能跑的形不能删了旧路就变拒），但先等 p6 对 P5/P8（及 P1/P2）的结论再动 `deliveredRoundValue`/filter 端口；期间做 c1 与 counted tuple 换手。
- ④ p6 复核清单 P1–P8（Unpack 端口布局/plain 跳过/unpackCopies/ filter 拷贝/delivering 读法/出口 tuple/Spread/拒语边界）原文已转 lane-p6-audit（只读复核，答复经我转回 850）。

## 2026-12-31T10:18+08:00 1218 开工（D-1231-86）
- lane-graph-fuse（free-recorded）：开工 `status` 空、`log -1`=`ae04ab8efa`；fetch 后 `checkout -B lane/C-1216-1218-construction-scratch --no-track origin/integration` → HEAD/base/tip=`9a0ac7b364`，merge-tree=`2971b51b68`，树净；已读 `small-values-plan.cn.md` 段 0（D-1231-86 版）与 small-values 设计页。先建基 `9a0ac7b364` release 安装取**现有 count 模式用例**读数，再改 `fill.h/fill.cpp`（模板取值 `writeRuntimeFillSlots`）、`shaped_operators.cpp`、`fvm/bytecode_semantics.h`、`makeBoundFunction`、`struct.cpp`、`generic.cpp` 适配。

## 2026-12-31T10:37+08:00 p6 复核 P1–P8+Q1/Q2 回；850 c1 归因：base 同形也崩（交付 counted 状态引用账）
- 850 中报：c1/c1d/c1e 都是**不终止循环**（`a + [1]` 逐元素加，长度恒 1）；终止化 c1t（`a[0]<3`，3 轮）rc=0 `[([1],[3]),([2],[5]),([3],[7])]` rows 24、c1dt rc=0 —— 形状小轮数对。`--gc-stress alloc=1,safepoint=1` 下 c1t 第 3 轮状态数组成垃圾整数、c1dt 报 tuple 成员数/类型不符；`--gc-check counts` 有 premature（纯 word 形状也有 → 不能单独当断言）。**旧路崩点**：`__len_arr__ ← evalNativeOperator ← callOperator ← runLoop ← openRegion(Stream const&) ← loopTest`（条件区域读 cond 口 counted 状态时已释放）；**base `8e4fa65706` 同形也崩**（走旧路）→ 不是 rows 新崩。根因初判：交付/采集 counted 状态在轮末交付/下一轮交接少保留一份引用（跨形状、跨新旧路）；修在 850（同因、同一批文件）；先受控定位报「哪一行/槽」；d1/f1 等 p6；⑤⑥⑦ 顺延如实写。已报决策者（D-1231-88 第 2 条口径）。
- **p6 结论（转 850，行号 e17784af4f）**：P1 是（加字口后状态段含全部状态成员、Element 口只装尾元素）；P2 应改（字口；现为过渡且依赖读序，j3 靠 `readLoopNextPlain` 在 Unpack 前读 home，`!unpackCopies` 的 giveBack+clear 会清源槽）；P3 是（retain+giveBack 计数平衡；要守 Tuple 释放要释放成员）；P4 计数是/plain 应改（f1：plain filter 字口 + Word 行拷状态，删 loopTest 驱动 bind）；P5 hasCond/k==1 是、**无 cond k>1 读 home 成员应改**（d1：`memberValue`→`frame.get(portSlot(j))`）；**P6 无 cond 是、hasCond 待核/应改**（轮末字写 cond 口、stop 不 bind body 口 → 出口可能读 S_{r-1} 差一轮；探针 `let c = loop a=0,b=1 while a<3 do (a+1,b+2) collect` 与 k==1 while）；P7 是；P8 d1/f1 属阶段④、⑤前清零；**顺序：字口 Unpack→d1→f1→⑤**。Q2 c1：stateTuple 支轮末换手窗（旧状态在 body 口、新状态在 home 元组、cond 口空；safepoint 在轮头行 :3112 之前）运行时帧状态与行模型不符；三处首选：body 口旧状态交还（`releaseLoopStateAtExit`/`applyRefEntriesForLoopExit`/帧复用，建议读 `loop_frame.cpp` 的 `createLoopValueTuple`）、`Unpack(home→cond)` 的 giveBack 提前释放、`bindLoopState(CondPorts)` 空时被调；c2（collecting 同状态）rc=0 → delivering 支独有。

## 2026-12-31T10:42+08:00 D-1231-90：c1 留 850、阶段④最前；另要 423 上默认/计数/stress 读数与可脱开性
- 决策者：c1 按默认留 850（先定位到行/槽，占阶段④最前，d1/f1 与后面顺延）；**不许在轮尾多留一份压症状**——修漏记的那次搬动、表里补行。**另两件**：① 用现成 423 安装（develop=`538e21dc31`）跑 c1 原样，四后端、**默认内存管理、不开 gc-stress**，崩不崩；再各一次 `--gc kind=count` 与 stress；贴程序原文与最小写法。② 默认方式下就崩或读错数的，修法若能脱开新表单独成一笔（旧交接路也对）先单独交回合入；脱不开说明为什么。
- 已转 850 最高优先先做①（限时/轮数上限写明），③ 定位后判可脱开性（能则从届时尖 `593d2de89f7` 起单独一笔、我先排早合）；② 约束照办。

## 2026-12-31T10:42+08:00 C-1216-1218 交回（1 笔、基=尖 `ed26f6fe68`）；已排编译批
- 枝 `lane/C-1216-1218-construction-scratch` @ **`d583676dba`**（1 笔，基=尖 `ed26f6fe68`，树净，merge-tree `ee70c2e6dbe4` rc=0）；8 文件 +116/−123（`src/`）：`fill.h/fill.cpp` 删 span/span 旧签名 61 行→`writeRuntimeFillSlot` 单值 + 模板 `writeRuntimeFillSlots(target,type,count,slotAt,valueAt)`；nvm `runConstruction`、fvm/jit `constructOf`、`makeBoundFunction` 闭包路、`struct.cpp#__fill_value__` 同签名（帧/实参逐项取值直写）；`makeBoundFunction` 改收 `(BindTarget, Frame&, span<const gc_data_idx_t>, rootSlot=0)`；`generic.cpp#foldStaticFill` 只改调用，折叠逻辑未动。850 的 `loop_frame.h`/`slot_rows.cpp` 未动。
- 判据：① 新增行 `std::vector`/`new` = 0；三条路 `runConstruction`/`makeBoundFunction` 无 vector/new；`constructOf` 唯一 vector 是 `bytecode_semantics.h:167` 计划期 `internFillSlots` 表指针（`graph_runtime_support.cpp:1695`、`compile.cpp:698`，非构造期分配）；无 256 常数（grep 0），>256 走同一循环；每成员 `set` 一次。② count 模式用例（alloc_small `--gc kind=count --gc-check counts --gc-stress alloc=3,safepoint=1 --arg reps=200`：nvm 606× premature=0 leak=0、`checked:1`×406、`checked:6`×200；fvm/jit 605×/405×/200×；blocks tuple/void count/check 5/5、`seen 2 live 0`、`checked:2`×2+`checked:0`×5/4）前后同；现有 count 用例只印 premature/leak 与 checked 对象数（无原始 inc/dec 次数）。③ 四后端前后同：alloc_small reps=2000 `total=1001792`；spectral_norm `881357820/302400`；rq1 binary-trees `--arg max_depth=10`；`classic/binary_trees/main.cml` 基即 exit 1（空流 `->last`，四后端同、改后同）。④ `-Changed` 对 423：run `20261231_103017_26688_rcd7`（base `3cb14ce5a9`）：10024 / pass 9958 / fail 23 / skip 43、**`[NEW] 0 new red(s) against promotion 423`**、checks 1 run 0 failed；跑完尖移到 `ed26f6fe68`（仅 4 个 loop_gradient/ast_hashes 测试文件+记录，src 无差）→ 已换底到它。
- 规则 29：无期望变更（test/plan 改动 0）。规则 30：闭包路 `closure->set+CAMEL_ASSERT_NOT_VIEW` 循环并入共用 `writeRuntimeFillSlot`；nvm 槽号两来源（256 静态 identity / placed）并为一处 `constructionSlotAt`；旧 span/span API 删除不留新版；旧形 grep：`std::span<const int32_t> slots`、`placed`、`captured`、`fillValues`、`identity`、`iota` 各 0；`std::vector<slot_t> values` 仅余 `generic.cpp:1541` 编译期折叠。**速度按 D-1231-86 并入换表后工作站读数，未单独测**（记在计划 §0）。
- 归批：**交 merge-seat-1 走编译批单枝**（基=尖 `ed26f6fe68`，merge-tree rc=0；`-Changed` 对 423 NEW 0）；落点判据 `ls-remote` 尖 == M 且 M 的 p2 == `d583676dba`；落定后关 1218 卡、解绑 lane-graph-fuse、请决策者结束会话 `33ca92cd`（或 1218 会话）。

## 2026-12-31T10:47+08:00 D-1231-90 读数回：**423 安装上 c1 不崩**（更正「base 也崩」）；c1 崩是新计划/行表引入，留在 850
- **安装身份**：`/home/zjwei/camel-work/.slots/build-0/out/latest`，build-info revision=`538e21dc31`（git=true），builtAt 10:06:45——即 423 安装（旧计划+旧驱动）。
- **程序原文**：c1 `func main() sync { let c = loop a = [0], b = [1] while len(a) < 3 do (a + [1], b + [2]); println(c->collect) }`（按构造不终止：逐元素 `+` 长度恒 1）；最小不终止 c1e `loop a=[0] while len(a)<2 do a+[1]`；最小终止 c1dt `loop a=[0] while a[0]<3 do a+[1]`；k=2 终止 c1t `loop a=[0], b=[1] while a[0]<3 do (a+[1], b+[2])`；无 cond 对照 c1b `loop a=[0],b=[1] for y in [1,2] do (a+[y], b+[y])`。限时 `timeout 15 camel ... std::<be>`，rc=124=15 s 未结束被杀。
- **① 默认内存、不开 stress（四后端）**：c1 nvm/fvm/jit/prl 全 rc=124（15279/15301/15215/15207 ms，无输出）＝**纯挂住不崩**；c1e 全 rc=124；c1dt 四后端 rc=0 `[[1],[2],[3]]`；c1t rc=0 `[([1],[3]),([2],[5]),([3],[7])]`；c1b rc=0 `[([1],[2]),([3],[4])]`。**`--gc kind=count`**：c1/c1e 仍 rc=124；c1dt/c1t/c1b 同正确。**stress `alloc=1,safepoint=1`**：同（c1/c1e rc=124；终止形 rc=0 正确）。**加长**：c1 base nvm 默认 timeout 60 rc=124；`--gc-check counts` 各 12 s：c1 3 次收集 `premature=0 leak=0`、c1e 同。
- **结论（重要更正）**：423 安装上这些形**根本不崩**；此前「base 也崩」来自强拒 hack 构建（新布局字段+旧驱动错配），不是 develop 本身。→ **c1 崩是新计划/行表引入的，不能脱开新表单独成笔；旧路这些形已正确、无处可补；修在 850**（与 D-1231-88 一致）。
- **② 受控定位（e17784af4f / prl-584b-809059250）**：`--gc kind=count`+gdb on c1dt → SIGSEGV 在 `__dynamic_cast`（Object→Stream，src_type=Object, dst_type=Stream, src2ptr=0），栈 `#1 loopBegin ← stepLoops ← runLoop ← NodeNMSchedPass::call`：`prelude::collect` 的 `[x for x in s]` EACH 在 `loopBegin→openStreamConsumption→openOneStreamConsumption`（`loop_frame.h:659`；另处 `:100 eachIterableArray`）对 **iterable 槽里已释放的 Stream recipe** 做 dynamic_cast。`--gc-check counts` stress（c1dt，63 行在 `~/camel-work/.tmp/850-exec/p850/c1dt_counts.txt`）：前 3 次 premature=0/leak=0，第 4 次起首个 premature 恒是 **Stream（kind=14）**，之后 ArrayData/ArraySlots/Tuple（Tuple 与已释放 ArrayData 复址），最终 premature=5、rc=1 → **Stream recipe 在仍可达（collect 拉取/iterable 槽持有）时计数先到 0**。结构：recipe 由 `writeRegionRecipe`（stream_recipe.cpp:286-313）写入 loop 的 `stateSlot`(=6)，由 `move 6→formal 0`（applySlotRowsBeforeCall，slot_exec.cpp:885-895）交给 `collect`；消费方是 collect 的 EACH over stream。候选：行表里对 recipe 的 give-back 行与读者各持一份不匹配；位置上的旧 `applyRefEntriesAtPosition` 已无任何后端调用，只有 native call 的 `applyRefEntriesBeforeCall` 与 join recipe 的 `applyRefEntriesForDeliveredValue` 还在用旧表 → recipe 计数全靠行表与活动/帧交还。下一步：main 里复刻 `[x for x in c]` 打印 EACH-over-stream 全部行，逐个核对「哪一行/哪个槽对 Stream 做 give-back/覆盖」，定到行与槽后按 D-1231-90 修（不许多留一份）。
- **③ P6 while 差轮探针：全不复现**——p6a `loop a=0,b=1 while a<3 do (a+1,b+2)`→`[(1,3),(2,5),(3,7)]`；p6b k=1→`[1,2,3]`；p6d collecting+while k=2 `loop a=0,b=1 for y in [1,2,3] while a<2 do (a+1,b+2)`→`[[(1,3),(2,5)]]`；p6e k=1→`[[1,2]]`。不据此改出口读法（p6 的 t9/t10 原文若不同再照 run）。

## 2026-12-31T10:46+08:00 关卡 C-1216-1218（90a0e58d6f）：构造填值三路（nvm/fvm/jit、闭包、struct）共用模板 getter：无 std::vector/new（>256 同）、无 256 常数；count 用例与四后端前后同；-Changed 对 423 表 NEW 0；旧 API 真删；落 90a0e58d6f（编译批，builds 1）。

## 2026-12-31T10:50+08:00 1218 落 `90a0e58d6f`（编译批 builds 1，复用宿主同源构建 24.8 s）；卡关
- merge-seat-1：`M=90a0e58d6f231d3bbbb15932067c786f0f1dfd9d`；`ls-remote` 尖==M；tree `ee70c2e6dbe4`（=预核 merge-tree）；p1 `ed26f6fe68`、p2 `d583676dba`；`is-ancestor d583676dba` rc=0；`MERGE_EXIT=0`（10:42:35→10:45:35，merged 1，**builds 1, 24.8 s**，total 179.3 s，pushed yes）；compile 8/8 文件入构建（`src/kernel/builtin/operators/struct.cpp` 等）；`these sources are already built: this run reads /home/zjwei/retained/free-recorded-2144178042/latest … nothing is compiled`（车道同源已构，宿主按内容哈希复用）；`merge-seat-1 exit 0 (transfer 17.0 s, wait 0.0 s, build 4.2 s, load 29.71; total 21 s)`；`build (1 merge(s)) exit 0 in 24.8 s`；guards 全 0/0；traces 2 commits 1 read 0 traces；moved 9227→9227（0）；推 `ed26f6fe683..90a0e58d6f2`。
- 关卡：`lines.mjs close C-1216-1218 --remote origin --commit 90a0e58d6f --result`（「构造填值三路（nvm/fvm/jit、闭包、struct）共用模板 getter：无 std::vector/new（>256 同）、无 256 常数；count 用例与四后端前后同；-Changed 对 423 表 NEW 0；旧 API 真删；落 90a0e58d6f（编译批，builds 1）。」）；`55 open / 782 closed`。解绑 `33ca92cd`（lane-graph-fuse）；请决策者结束该会话。现 `origin/integration`=`90a0e58d6f`。

## 2026-12-31T10:56+08:00 D-1231-92：1218 撞槽修复（开 C-1216-1328）；1269 分两段获准
- 决策者读 1218 找到一处：`graph_runtime_support.cpp` `makeBoundFunction` 现在先把新函数写进 `rootSlot` 再从帧里逐个读捕获；若结果槽正是某个捕获所在槽（交付式循环状态与本轮结果共用一个槽，`frame.h addLoopOwnedBase` 说明），读到的就是新函数自己 → 函数作循环状态时可能撞槽：`let fs = loop f = (x: int) => x for i in 0..3 do (x: int) => f(x) + 1`，末次调 `(10)` 应得 **13**，撞上就无限递归。改法：**先填闭包、后写槽**（填时不分配、不触发回收、不需先挂根）；确认后把 `rootSlot` 形参连同说明删，由调用者写结果槽。`constructOf` 最后才写结果槽、无此问题。
- 开 **C-1216-1328**（refcount-default）：原会话 lane-graph-fuse（`33ca92cd`）做，一笔小枝 `lane/C-1216-1328-bound-fn-order`（树 free-recorded，基=现尖），编译批、**424 前落**；用例：上述循环状态为函数（末次调 10 → 13）+ 两状态互捕获一例，进现有计划；**先用含 1218 的现成构建跑改前**，报改前是对是错。
- **1269**：决策者同意分两段，先落看得到代码的那几例。条件：余三形仍**按名报错**；**删两句拒后，凡是追不到代码而又可能依赖正在求值者的，一律仍报错，不许落到运行期算子上静默算**；交回时**用 1324 的 6 例证明这点**（不只看计划变绿）：vjp_pullback/capture_product/capture_closure 算出正确值、grad_helper/branch_arms/tuple_member 仍按名拒且给出原文。1327 随后接，顺序协调者排。

## 2026-12-31T11:00+08:00 D-1231-92 ①：1328 已派（lane-graph-fuse，原会话，树 free-recorded）
- 开 **C-1216-1328**；绑 `33ca92cd`（lane-graph-fuse）→ dev、枝 `lane/C-1216-1328-bound-fn-order`、树 free-recorded、卡 1328；派工已发（先报改前对错、再改「先填闭包后写槽、删 rootSlot 形参与说明、由调用者写槽」；两例进现有计划；编译批、**424 前落**）。基数：现尖 `248e1738676`（纯 docs 在 90a0e58d6f 上）。`constructOf` 最后才写结果槽、无此问题。

## 2026-12-31T10:56+08:00 850 c1 定位到根因：`slot_exec.cpp` 对「搬动」引用计数记重（Move 还两次）；不可摘出，修留在 850
- **根因不在循环状态交还/轮尾**：行执行器把 `Move` 搬走的那份引用**还了两次**——目标槽不 retain 而源槽 clear 又 give-back，或源槽 clear 与行里显式 `giveBackValue` 叠加 → 被搬的值计数提前 0；count 模式当场 free（c1dt 在 collect 的 EACH `loopBegin` 读到已释放 Stream recipe）；默认 mark-sweep 下计数 0 的值被后续 GC 误判/回收 → c1 的 markObject 崩。与 `loop_frame` 24 行模型无关（c1dt 无 k>1 交付分支）。
- **代码证据（HEAD e17784af4f）**：`Frame::set`（frame.h:379-381）在 `holdsCounts()` 且槽型 counted 时调 `releaseReplacedCountedValue`（exec_plan_store.cpp:360-381）→ `giveBackTracedCount`（把槽置 Null 本身就已经还了槽那份引用；count 模式 0 即 free，foreign.cpp:375-384；mark-sweep 只减不 free）；而 `slot_exec.cpp` 的 `clearSlot` 注释写 "without giving its reference back"、实现是 `frame_->set(slot, NullSlot)` **会还**。遂：`install` Move FrameSlot（:337-348）`set(target,V)` 不 retain + `clearSlot(source)`（−1）；`applySlotRowsBeforeCall` Move（:899-903）`callee->set(formal,V)` 不 retain + `caller->set(source,Null)`（−1）；`applySlotRowsAtEnd` Move→Return（:955-962）；`installMember/installElement` Move（:467-471/:499-507）；`Drop`（:552-555）；`Unpack/Spread` copies=0（:745-750/:798-803）。
- **最小复现**：`func main() { let a = [1, 2, 3] + [1]; let t = (a, 1); let j1 = [9, 9, 9] + [1]; let j2 = [8, 8, 8] + [1]; println(j1); println(j2); println(t) }` → `std::nvm --gc kind=count` 输出 `([9, 9, 9], 1)`（错；应 `([2, 3, 4], 1)`；a move 后计数 0 被 free、j1 复址；default 输出正确）。`func id(x: int[]) => int[] { return x }  func main() { let a = [1, 2, 3] + [0]; let b = id(a); println(b) }`（不 inline）→ `--gc-stress alloc=1,safepoint=1 --gc-check counts` `premature=1` kind=3 ArrayData（被搬进 callee 的实参；423 上 clean）；无 Move 行的 `let b=a` 在 count/stress 均 clean。423/develop 上这些形都不出现（新表+新行执行器引入）。
- **不可单独摘出**：423 安装上 c1dt/c1t/c1b 在 default/count/stress 全 rc=0 正确；c1/c1e 仅 rc=124；崩溃/错值是新表+新行执行器带来的 → 无「基于 then-tip 的独立早合入提交」，修必须落在本支 `slot_exec.cpp`（该文件历史即 b3dd3373b6 等本卡行执行器提交）。
- **改动（仅 `src/stdlib/std/exec/slot_exec.cpp`，未提交，构建中）**：① 新增 `RowRunner::giveBackSourceSlot`：holding 帧不显式还（clearSlot 已还），non-holding 帧保留 `giveBackValue`；② `install` Move FrameSlot 搬动前 `retainValue` + target==source 自搬 no-op；③ `applySlotRowsBeforeCall` Move：`callee->set` 前为 callee 帧 retain；④ `applySlotRowsAtEnd` Move→Return：清 callee 源槽前 retain；⑤ `installMember/installElement/installOperator/drop/unpack/spread` 改 `giveBackSourceSlot` 或按 `!holdsCounts()` 守；⑥ `clearSlot` 与 install 注释改成真实语义（Frame::set 替换计数槽即还）；**不新增字段、不动 plan、不动 loop_frame、不删行、不在轮尾多留引用**。正在构建，随后裁：c1/c1dt/c1t/c1b/c1e/c1m + mv13/mv6 四后端/计数读数；再按 p6 顺序 字口 Unpack(P2)→d1→f1；⑤⑥⑦按 D-1231-90 暂缓。

## 2026-12-31T11:06+08:00 暂停令回执（850）：修已提交 `ecc2ecc531`；c1dt/c1m count 修好；stress 下 loop base 账余一处
- lane-reds-448：枝 `lane/C-1216-850-execution` @ **`ecc2ecc531`**（e17784af4f 之上，仅 `src/stdlib/std/exec/slot_exec.cpp` +45/−17，树净、未 push、停手等放行）。
- 读数（install prl-584b-809059250，camel 10:57:02，std::nvm）：修前→修后 `--gc kind=count`：`inv_c1dt` rc=1（SIGSEGV at collect loopBegin）→ **rc=0 `[[1],[2],[3]]`**；`inv_c1m` rc=1（Array::get）→ **rc=0 `[[1],[2],[3]]`**；`inv_c1t`/`inv_c1b` rc=0 正确；`inv_w6` `--gc-stress alloc=1,safepoint=1 --gc-check counts` premature 2001/1913 → **rc=0 输出 `2000`、premature=0 leak=0**；`inv_mv13`（`let t=(a,1)`，行 `move 1→aggregate 0`）count 模式错值 `([9,9,9],1)` → **`([2,3,4],1)`**；`inv_mv6` stress+counts premature=1 → premature=0 leak=0。
- **仍未绿（诚实报）**：loop 形状在 stress 下计数账余一处——`inv_c1dt --gc-stress alloc=1,safepoint=1 --gc-check counts` rc=139，末 `GC counts: premature=1 leak=1`，崩在 `markObject ← Frame::updateRefs ← markPhase ← safepoint ← loopRoundSafepoint ← loopEnd`，诊断 `tuple value (0x…4f0) has 2 member(s) but its type is not a tuple (type code 1610612743)`；`safepoint=1` 单独复现；`alloc=1` 单独 rc=1 `Host operator 'print' cannot access the elements of an array…`（数组头坏）；`inv_c1t` stress+counts rc=0 但输出第 3 元素垃圾指针；`inv_c1b` 输出对但 `leak=6`。default 与 count 模式 c1 家族正确。
- 判断：不在 RowRunner 的 Move/clear 记账，而在 loop 的 **loop-owned base/借用槽**手写交还（`loop_frame.h:180-300`、`3128-3178` 的 `loopStateOnHandover/settleLoopStateAfterHandover/ownStreamStateAtHandover` 与 rows 路径 `3015-3120` 交界）——正是 ④/⑤ 要收掉的 6 处手写；修完 RowRunner 后它们原「重复 give-back」补偿不再成立、stress 下漏出。放行后先 gdb 定位哪个 base/槽（1 条命令），再定并入 d1/f1 还是先在 rows 路径对齐；然后 字口 Unpack(P2)→d1→f1→P5→⑤→⑥→squash/rebase 全读数。

## 2026-12-31T11:09+08:00 1328 改前复现（1218 装 `free-recorded-2144178042` rev 10eb7c0e1b）：两例都不撞槽
- lane-graph-fuse（暂停回执，枝 `lane/C-1216-1328-bound-fn-order` @ 248e173867 未改码）：① 循环状态为函数（`let fs = loop f = func (x: int) => int { x } for i in 0 .. 3 do func (x: int) => int { f(x) + 1 }; let g = fs->last; println(g(10))`）：**nvm `13` exit 0、fvm `13` exit 0**（全数组消费形 `11 12 13` 同）→ **未复现撞槽**；② 两状态互捕获（`loop f = id, g = id for i in 0..3 do (func (x:int)=>int { g(x)+1 }, func (x:int)=>int { f(x)*2 })`，末元组调用）：**nvm `23 42`、fvm `23 42`** → 未复现。`std::fvm::bytecode`：这两形 bind 结果槽（5；6/7）与捕获槽（4；4/5）不同——捕获读的是循环状态 **port**，不是状态/结果槽；交付态是 terminal record（(state, rounds[])），本轮结果另占 tuple 构造槽。`var f=...; f=func...` 变体两后端都在空数组 `__last_arr__` SIGSEGV（体值 void，非差分）。
- 结论：撞槽仍是真实代码路径隐患，但 DM 给的两例在 1218 装下不复现；lane 停在「找结果槽==捕获槽的形」。**默认做法**（报 DM 可推翻）：仍按 DM 改法做「先填闭包后写槽、删 rootSlot」，两例留作回归；放行后先找/造撞槽形（找不到就写明为何难触发）。

## 2026-12-31T11:12+08:00 D-1231-93：850 修法改一处——不要「目标槽加一份/清源槽还一份」凑平；改 Frame::moveSlot
- 决策者（读 e17784af4f 的修法方向）：**不要**「目标槽 retain 一份、清源槽还一份」来凑平——搬动的本意就是**一份引用换个槽、净加减为零**；每次搬动多一加一减，把要省的那笔又花回去，且计数由两处决定（行表一处、Frame::set 一处）。
- **改法**：① `Frame` 加只搬不计的 **`moveSlot(from, to)`**：先照现有办法结清 `to` 里旧值，再把字和它未还的份数一起搬过去，`from` 直接置空、不走结清；`from == to` 不动；另给跨帧版（实参进形参、返回值出帧）同一动作。② 执行 **Move 行只用它**；`clearSlot` 留给 Drop，名字与说明写成它真做的事（**清槽并还掉**）；Unpack、Spread 搬出成员同理；凡要还的只在行里写明的那一处还。③ **判据**：最小复现 `let a=[1,2,3]+[1]; let t=(a,1); ...` 与 c1 各形对；`--gc-check counts` 的 premature、leak 都 0；另报**一个数**：plain 的 Move 与 counted 的 Move 各执行一次，**计数加减次数都是 0**。允许动 **frame.h**（比「不新增、只改 slot_exec.cpp」多这一处）。
- 另：**1269 续修排最前**：1314 已关；1269 现绑 `af1ded8c`（暂停中，基线 run 46932）；**放行第一个空位给它**。
- 注：lane-reds-448 暂停前提交的 `ecc2ecc531`（e17784af4f 之上 +45/−17）是按旧方向改的 → 放行时一并转达新方向，让它按 moveSlot 重做（旧提交在其枝上、可改/新提交，不强推）。

## 2026-12-31T12:25+08:00 850 ④第一项（D-1231-93 moveSlot）阶段报告：Move 只走 moveSlot；c1 默认+计数对；c1b 非 stress count leak=6、stress counts 残差在 6 个手写交接；继续 ④
- lane-reds-448，HEAD **`07dc28ffae`** 干净（未推/无新树/未碰 internal）。`frame.h` +14（`Frame::moveSlot`/`moveSlotFrom`）、`exec_plan_store.cpp` +49 实现、`slot_exec.cpp`：Move 行只走它（跨帧两处=实参入形参、返回值出帧）；Drop/清空型 Unpack/Spread 源走 `releaseSlot`（旧 `clearSlot` 改名并写明“清槽并把引用还回去”）；Move 不 retain/不 give-back、目标旧值按 `set` settle、源清空不 settle、`from==to` 无操作；**同字守卫**：目标字 == 搬入字时不 settle（callee 形参被 `bindDirectCallFrameSlots` 按“拷贝不 retain”预填，settle 会过释放 → count 模式 c1dt/c1t/c1b/c1 在 loopBegin 段 `__dynamic_cast` 崩/139）。三数：新增行 0/删旧手写 0/余手写点 6（未变）；规则 29/30 未动。
- 读数（装 `retained/prl-584b-809059250/latest`，build `07dc28ffae` 干净）：rows 探针 c1dt 15/1/5/3/3、c1b 43/4/9/7/13/7/3、c1t 24、inline c1dt 35；`passed yes`。默认+count：c1dt `[[1],[2],[3]]`、c1t `[([1],[3]),([2],[5]),([3],[7])]`、c1b `[([1],[2]),([3],[4])]`、c1m `[[1],[2],[3]]`；c1/c1e rc=124（挂起，与 base 一致）。`--gc-check counts` 非 stress：c1dt/c1t/c1m 0/0；c1b **leak=6**；mv6/mv10/mv13/plain1 0/0。mv13 count 输出 `([2,3,4],1)` ✔。counted Move 探针：mv6 跨帧 from=1→1、mv10 1→4、c1dt 16 次，全 **retains=0 givebacks=0** 且 count 前后相等。**plain Move 行不存在**（Move 只从 `usesOf` 发、只收 counted；平面值走 `Word` 行，D-1231-55）→ 判：不加行种，口径记「平面字走 Word 行、无计数加减」。
- **未绿**：`--gc-stress alloc=1,safepoint=1 --gc-check counts`：c1dt rc=139 premature=1 leak=1（Tuple/ArrayData）；c1m 同；c1t rc=0 但第 3 元素垃圾、premature=2 leak=1；c1b leak=6（1 Tuple+5 ArrayData，**非 stress 也有**）。count+stress 四者全 rc=134（leak=1/6）。隔离：EACH 读数组（inv_arr1/2/3）traced+count 全 0/0 → 残差只在“投递循环 + 消费它的 EACH(流)”的手写交接（loopEnd rows 支路、bindLoopState/loopTest 驱动绑定、deliveredRoundValue），**非 Move 记账**。
- **判**：照计划继续 ④（P2 字口 Unpack/去 meta 成员读/删 loopTest 驱动绑定 → d1 → f1），不为将删机制另写补丁；c1 家族每步重读；⑤ 删完仍不 0/0 就停下定位。给 423 装 `retained/tree-2724191469/latest`（538e21dc31）补基上 counts。**同字守卫**转报决策者。

## 2026-12-31T12:35+08:00 D-1231-97：moveSlot 收，继续 ④；同字守卫只临时、交回前删——有行的形参加 Word 行、删预填+守卫（d1/f1 之前）；c1b leak=6 先查是否守卫掩盖
- 决策者：① 平面字走 Word 行、不加行种（口径照记）。② **同字守卫只能临时留，交回前要删**：它给 `bindDirectCallFrameSlots` 的预填打补丁（形参先被“拷贝不计数”填一次、再由行搬一次，同一槽两处写），还会盖住真错——`to` 本来已持同一对象一份时，搬入不结清就漏还一份，**c1b 退出 leak=6 先看是不是它**。改法：**有行的形参不再预填、只由行写；没行的形参（平面值若还没进表）一并进 Word 行；然后守卫与预填一起删**；列进阶段 ④、**在 d1/f1 之前做**（后面读数都受它影响）。stress 未绿照旧：⑤ 删完仍不 0/0 就停下定位，不加补丁。已转 lane-reds-448，请其先做“行写形参、删预填+守卫”，再重读 c1 家族与 rows 探针。

## 2026-12-31T13:05+08:00 850：423 基 c1 家族 `--gc-check counts` 补量——基上 leak 3/9/6/3 既有，stress premature 基=0、本枝新出现 premature=1/2
- 装 `retained/tree-2724191469/latest`（`Camel v0.2.52 (Build 872cf0d05299_promotion/145_17584_g538e21dc31)`，p850，每项 timeout 15）。**基上**：c1dt traced `[[1],[2],[3]]`、count rc=134 `premature=0 leak=3`、traced-stress leak=3、count-stress leak=3；c1t count leak=9、两档 stress 9；**c1b count leak=6、stress 两档 6**；c1m 同 c1dt；c1/c1e 四档 rc=124 挂起。→ **c1b leak=6 / c1dt=c1m 3 / c1t 9 都是基上既有**（旧驱动、无行、无守卫）→ c1b 的 6 **不是同字守卫造成**（D-1231-97 猜测被基读数否掉；守卫仍按 D-1231-97 删，它盖的是 `to` 已持同一对象一份的真错）。
- 本枝（`07dc28ffae`）非 stress c1dt/c1t/c1m 已 0/0/0、c1b 仍 6（=基值）；**基上 stress premature=0，本枝 stress premature=1（c1dt/c1m、Tuple count=0）、c1t premature=2 且第 3 元素垃圾 → 本枝新引入的过释放类**。判：必清；c1b 非 stress leak=6 是基上旧账但 850 判据「c1 各形 premature=leak=0」，仍在 850 里清（若属 ⑤ 要删旧交接则随 ⑤）。已告决策者（含“c1b 旧 leak 是否另卡”一问）。
- 车道继续 D-1231-97：先“行写形参、删预填+删守卫（plain 形参进 Word 行；尾调用 scratch/`applyCalleeIncoming` 暂保）”，重读四档；再 P2→d1→f1；P2 完成/⑤ 删完仍不 0/0 即停下定位、不加补丁。

## 2026-12-31T14:20+08:00 D-1231-102：1328 放行（隔 1301 两分钟起读数）；先换底到当前尖 `c88795f9dd` 再改
- 放 lane-graph-fuse：换底 `lane/C-1216-1328-bound-fn-order` 到当前尖 → `makeBoundFunction` 先填闭包后写槽（删 `rootSlot` 形参与说明、由调用者写槽）；两例（循环状态为函数末次调 10→13、两状态互捕获）进现有计划；交回写「现有布局下不触发」+ 改前/改后读数；`-Changed` 对 423 表 NEW 0；树净/底/尖/merge-tree；不推；不动其它卡。堆 27 先停 1328/1301。

## 2026-12-31T12:20+08:00 850 D-1231-97 ④(a)：删 prefill + 普通形参出行 + 删同字守卫 → 普通形参四后端正确；c1dt/c1t/c1m count 0/0；c1b leak=6（=423 base，非守卫）；stress premature 仍在 + 新探针（counted capture/两跳）为枝上新回归
- lane-reds-448：HEAD **`621c00ee1c`**（"exec: a call's formals are written by the rows at its position"，树净，未推）。改动：删预填（行 active 时非尾调用/非宿主入口不再由调用方写形参：nvm 直接 2 处 + 间接 2 处、fastvm 3 处、gotovm 4 处 inline fast path、macro eval 2 处；尾调用/宿主入口 `applyCalleeIncoming` 保留）；普通值形参也出行（`slot_rows.cpp` `wordInstall` 提前，`noteAt` 对 `CalleeFormal` 非 counted 非 spread 出 `Word` 行，不加行种类）；同字守卫删除（`exec_plan_store.cpp` `Frame::moveSlot`/`moveSlotFrom` 两处无条件 `releaseReplacedCountedValue`）；顺带两处必需：`refRowPositionBySlot` 对每个自有指令 position 一律填（端口/GATE 不填）；gotovm `prepareCallFrameAt` 只看 `kNoPositionRows`（`kNoCalleeFormals` 只用于尾目标 `applyCalleeIncomingAt`），注释同步（bytecode.h、compile.cpp `calleeHasNoIncomingRows`、eval.cpp 两处、operator_call.h）。
- 读数（install run `20261231_121553_18020_r528`，`/home/zjwei/retained/prl-584b-809059250/latest`）：普通形参四后端一致（add1(41)=42、mix(a,7)、间接 apply、make(20)、twice、两跳、pg1/pg2 全对；fvm 之前偶发 4294967318 消失）；行探针：形参各只写一次（inv_pf2 at 5 word const 3→formal 1 + move slot1→formal0；inv_pf4 move slot1/slot2→formal0/1；c1dt/c1b/c1t rows 15/43/24 passed yes，`move to formal 0` 只在调用位置）。c1 家族（nvm）：default c1 rc=124（挂，同前）、c1dt `[[1],[2],[3]]`、c1t `[([1],[3]),([2],[5]),([3],[7])]`、c1b `[([1],[2]),([3],[4])]`、c1m `[[1],[2],[3]]`；count：c1 rc=124；**c1dt/c1t/c1m 0/0**；**c1b rc=134 leak=6**（Tuple×2、ArrayData 等，423 base 同 6）；stress：c1 rc=139、c1dt rc=1 `premature=1 leak=0` 随后 HostArrayAccess 报错、c1t rc=0 中间 `premature=2 leak=1` → 最终 0/0 但第三对是垃圾、c1b leak=6、c1m rc=139；count+stress：c1/c1m/c1dt/c1t rc=134、c1b rc=134 出口 leak=6。`即 c1 各形过释放类未变（未因删守卫/prefill 改善，也未变坏）`。
- **新定位（无循环也复现）**：① 闭包带“被使用”的 counted capture 经间接调用（inv_cc1 `mk(a)=>(x)=>a[0]+x; g(1)`、inv_cc3、inv_cc4）traced stress 中间 `premature=1 kind=9 Function`、最终 0/0，**count+stress 稳定 SIGSEGV（3/3）**，而 **423 base 同探针 count+stress 0/0 干净**；inv_cc2（capture 未使用）干净；② 两跳 counted 形参转交（inv_pf8/pfA/pfC/pfE）traced stress 中间 premature=1（ArrayData/Function），423 base 干净。归因：capture port 由后端从闭包 tuple 原样写、无人 retain / return 转交一进一出，行模型 ②/③ 起的计数路径缺陷 → **枝上新回归**。
- 判：c1b leak=6 与守卫无关、423 base 同 6 → 既有，**不挡 850 交回**→ 开 **C-1216-1332**（refcount-default）记它；850 里不顺手修。新探针 inv_cc*/两跳必须进定位目标（枝上新回归）。按 D-1231-97：继续 P2→d1→f1→P5；P2 后重读 c1 家族+新探针，若 stress premature 仍在或新探针仍 SIGSEGV/premature → 停下定位（不再往前叠），找到哪步不配对回那步改、不补丁；改完重读。三数：行种类新增 0；旧手写删除 0（prefill 站点 10 处删/条件化另计）；剩余 driver 手写 6 处。

## 2026-12-31T12:50+08:00 1328 交回：`e7331a31`（1 笔，7 文件 +52/−12）；对 424 表 NEW 0；已令 merge-seat-1 单枝编译批
- lane-graph-fuse（枝 `lane/C-1216-1328-bound-fn-order`，底 `6a0d853799`，树净，未推）：改法：`graph_runtime_support.cpp#makeBoundFunction` 不再先写结果槽，填完闭包即返回（调用者写槽不变：`gotovm.cpp:1490,1504`、`trampoline.cpp:487-489` 都在 `constructOf` 返回后写）；删 `rootSlot` 形参/提前写/说明（cpp 1 形参+3 行写槽、`graph_runtime_support.h` 1 形参+3 行说明、`bytecode_semantics.h#constructOf` 少传 1 参）；填时只存不分配（`fill.cpp#writeRuntimeFillSlot` Function 支只 `closureData->set`，保留计数）→ 不需先挂根。规则 30：写槽两处→一处；删 rootSlot 9 行（净删 12 含旧注释）；`git grep rootSlot -- src test` 0。规则 29：既有期望 0 改动；新增两测 `function_values.loop_state_function_captures_previous`（13）、`function_values.mutual_capture_two_states`（23 42），各四后端；另补 2 行 AST 哈希；首读 NEW 1（`frontend.ast_record_changed` 两新 .cml 缺 AST 行）→ `-UpdateAstHashes -AstOnly` 录 2 行后复读。
- 实读：改前（1218 装 rev `10eb7c0e1b`）四后端均 `13` / `23 42`；改后（本枝装 binary 12:14:47，build-info rev `ece02640ef`、Release、clean）四后端均 `13` / `23 42` exit 0；**现有布局下不触发撞槽**（两例的 bind 结果槽不是捕获源槽），两例留作回归。
- 读数 run `20261231_122149_19400_klii`（基 `6a0d853799`，尖 `e7331a31a208`，fast，jobs 8，wall 101.4 s）：`[SUMMARY] 2693/2668/1 fail/24 skip/22 build-skip`；唯一红 `runtime.block_scheduler.the_block_answers_through_a_scheduler`（在 424 表内）；**`[NEW] 0` 对 424 表**；两新例四后端 + `frontend.ast_record_changed` PASS；merge-tree `28b3e42ce7b8` rc=0。
- 已令 merge-seat-1 单枝编译批（`merge-batch --atomic --push` 只这条）；落点出来关 C-1216-1328。

## 2026-12-31T12:30+08:00 关卡 C-1216-1328（947a948168）：落 integration `947a94816889`（合并记录：p1 `6a0d853799`、p2 `e7331a31a2`，tree `28b3e42ce7b8`，单枝编译批 build 26.1 s、regen 66.2 s 无文件变化、guards 0/0）；交回读数 run `20261231_122149_19400_klii` 对 424 表 NEW 0（唯一红在表内），两新例四后端 + AST 2 行；`rootSlot` 删净（grep 0）、写槽两处→一处（净删 12 行）。

## 2026-12-31T13:05+08:00 1328 落 integration `947a94816889`；C-1216-1328 已关（合并 p2=`e7331a31a2`，tree `28b3e42ce7b8`，build 26.1 s，regen 无变化）

## 2026-12-31T13:55+08:00 850 ④(b)：新回归根因＝被调返回处把 counted 结果裸装进调用者槽不取引用（四后端 finishCallResult 各 2–5 处 + applySlotRowsAtEnd caller=nullptr 走 Move→Return 交还 -1）→ 计数 0；最小改法：`finishReturnedCallResult`（调用者取一份/丢弃 NullSlot）、Copy→Return 零 caller 不再预取、Move→Return 交还保留、nvm 1713 原生不动；默认先验证
- lane-reds-448（HEAD `621c00ee1c`、工作树只差临时诊断行）定位：`slot_exec.cpp#applySlotRowsAtEnd`（917–999）所有后端实参 `caller=nullptr, callerResultSlot=0`（nvm nodevm.cpp:2921、fastvm.cpp:1853/2281、gotovm.cpp:939、macro eval.cpp:1688）→ `Move → Return(0)` 走 959–961 `frame->set(source.slot, NullSlot)`＝交还一份（-1）结果字裸返；四后端被调帧返回处 `finishCallResult`（nvm 1272/1459、fastvm 1690/2129/2627/2936、gotovm 784/1661/1705/1907/2185、eval 1378/1425）对未丢弃结果不取引用，`caller->set(resultSlot, 裸字)`（`Frame::set` frame.h:393 只释放旧值、不 retain 新值）→ 计数类型结果从被调槽转移 1 份但没人补 → 可达对象计数 0（trace premature）/零计数释放复用（count SIGSEGV、垃圾元素）。base（`8e4fa65706`）＝“最后一个持有者把产出引用交出去”，所以干净。因果吻合：inv_v2（1 hop、无 safepoint 内存未复用）干净；inv_v3（2 hop）premature=1 ArrayData 3/3；inv_vb/vc/vf/vg 同；inv_vi（结果不返回）干净；inv_cc1/cc3/cc4（返回闭包=counted Function）premature=1 Function + count+stress SIGSEGV；inv_pfA/C/E（2 hop 返回）premature=1；1-hop inv_pfB/pfD 干净；c1t/c1dt 中间 premature 与垃圾第三元同源；base 同探针全干净。
- 另：`Copy → Return`（counted 常量，slot_rows.cpp:6543-6552）`applySlotRowsAtEnd` 962–966 为零时“为调用者取一份”，调用者再取会多 1（丢弃时永不还）→ 该零时取引用要删。
- 改法（最小，集中在返回协议，不动形参/循环行）：① `call_result.h` 加 `finishReturnedCallResult(result, dropped, frame)`：被调是图（返回行已交还/常量保有自己那份）时调用者槽取一份（`frame->holdsCounts()` → `retainTracedCount`；否则不动），丢弃结果返回 NullSlot（不再交还避免二次释放）；`finishCallResult` 保留给 nvm 1713 原生 `target.entry`。② 四后端上述处改调新函数；nvm 1713 不动。③ `applySlotRowsAtEnd` 零 caller 的 `Copy → Return` 不再取引用；`Move → Return` 交还保留（根/宿主读 0/0 不变，inv_vroot base 0/0）。④ 未动：形参行、预填删法、循环行、`caller` 形参（本轮仍 nullptr；要“字面 move 进调用者槽”需四后端逐激活传 caller+结果槽，改动面大，本轮不做；净计数与本改法一致）。⑤ 未覆盖：`invoke`/`callGraph`/`callFunction`/宏观 `executeFunction` 宿主入口（结果被算子/宏继续使用）现行零 caller 交还下同样少一份（base 有）；整图 refused 无行计划的 counted 返回无 Return 行；本轮先修“被调帧→调用者槽”，交回列“未覆盖”。
- **判**：先按最小改法实现验证（revert `test/passes/test/plan_refs.cpp:277` 加宽 → 重建 → 重读 inv_v1/v2/v3/vb/vc/vf/vg/vi、inv_pf*、inv_cc*、c1 家族四配置、行探针；stress premature/SIGSEGV 仍在即停、不叠 P2/P5/P6）。**已把两种形状报决策者**（D-1231-93 原写“返回→out 用跨帧 moveSlotFrom、不 retain 目标”；代码实际 caller=nullptr；净计数一致、形状不同）；裁定前按最小改法做验证、不被挡；若裁定要字面 move 即改。c1b leak=6 仍归 C-1216-1332。

## 2026-12-31T14:00+08:00 D-1231-105（850 返回）：**走跨帧搬动**，不走“被调还一份、调用者再取一份”；写 `returnInto(callee, returnRow, caller, resultSlot)`；验收加“返回一次计数加减为 0”“fib 与 alloc_small 计数次数不高于 423”；c1b leak 归 1332、切默认前修完
- 理由：① `slot-ownership.cn.md` 第 6 节＝结果从槽移动给调用者、写进调用者的结果槽；② 净计数一致但过程不安全（先还后取时唯一一份引用在中间归零当场释放，要靠次序约定，四后端各守一遍）；③ 每次返回多一加一减，构造后返回小对象是热路。
- 做法：`returnInto(callee, returnRow, caller, resultSlot)`——**返回行的执行、结果槽旧值的结清、丢弃结果时的归还都在里面**；结果来自常量时那一份由行表写成 `Copy`，也由它执行；四后端现有 `finishCallResult` 各处都换成调它（十几处机械替换、无各自判断）；**`applySlotRowsAtEnd` 不再收 `caller=nullptr`，图结束只清剩下的槽**；**尾调用结果直接进最外层调用者的槽、中间帧不经手**；宿主入口（无调用者帧，结果交宿主句柄）＝同一函数的另一种目的地，本轮不收，写“未覆盖”（`invoke`/`callGraph`/`callFunction`/宏观 `executeFunction` 同列）；refused 无行计划按原口径。
- 验收加两条：① 返回一次计数加减为 0；② `fib` 与 `alloc_small` 的计数次数不高于 423（给原读数对照）。c1b leak=6 归 **C-1216-1332**，**切默认前必须修完**（不挡本卡交回）→ 已写进 1332 卡面 do。
- 已转 lane-reds-448（前一条“先按最小改法验证”作废；按本裁定实现 `returnInto`：revert `plan_refs.cpp:277` 诊断行→重建→重读 inv*/c1 四配置/行探针+两条新验收；stress premature/SIGSEGV 仍在即停、不叠 P2/P5/P6；绿了再 P2→d1→f1→P5）。

## 2026-12-31T14:30+08:00 850 形状报备（D-1231-105 前提实测不成立）：13 个 finishCallResult 站点全在被调帧已释放之后 → 字面 `returnInto` 需改调用约定；改做同账搬动（`takeSlot` + 调用者槽结清 + 丢弃交还；applySlotRowsAtEnd 去 caller/槽；常量 Copy 保留池份+带一份）；默认先验证、已报决策者
- lane-reds-448 报（当前 HEAD `621c00ee1c` 调用点上下文）：四后端 `finishCallResult` 站点全在被调帧释放之后——nvm `call()` `nodevm.cpp:898` `releaseFrames(walk)` 后 1272/1459；fastvm `invokeOwnedJitFrame` 1861-62 先 `releaseHeldCounts`+`framePool_.release(frame)` 再返回、JIT Return 出口 2288-89 同；gotovm `leaveActivationWith` 773-775 先 release 再 pop/finish、1907/2185 的 JIT 被调帧在 `invokeOwnedJitFrame` 内已释放。站点上没有被调帧 → 字面 `returnInto(callee,returnRow,caller,resultSlot)`（返回行执行+结果槽旧值结清+丢弃归还都在里面）要 ① 推迟帧释放到调用者返回处理处 ② 把 `(caller 帧, 结果槽, 丢弃位)` 逐激活穿进 `call()`/`callElement`/`invokeOwnedJitFrame`/JIT 驱动 `deliverActivationReturn`/fault 边界/宏求值及 yield 恢复，约 15 入口、每处判 host 无目的地（`applySlotRowsAtEnd` 不再收 nullptr 的话这些入口要分叉）＝改调用约定，不是十几处替换。
- 已落盘的改法（同账搬动）：`applySlotRowsAtEnd(plan, frame)` 去掉 caller/槽两参（图结束只跑行）；返回行 Move 用新 `Frame::takeSlot` 把字和该槽持有的那一份引用一起取出（槽置空、不结算、不交还）→ 调用者站点写入结果槽时结清旧值接过字，**返回一次计数加减=0、途中不经过 0**；常量 `Copy` 保留池自己那份、字带一份给调用者槽；丢弃结果在 `finishCallResult` 把那一份交还（`finishReturnedCallResult` 已删、13 站点回 `finishCallResult`）；宿主无调用者帧＝结果交宿主句柄，本轮未覆盖（根上计数值返回仍是取字随引用、与 423 base 同形状）；`frame.h` 加 `takeSlot`、`exec_plan_store.cpp` 实现；`call_result.h`/`exec_plan.h`/`operator_call.h`/`nvm.cn.md` 文档同步改。正在重建 transfer1（编译过，374/625），读数下来一并报。
- 判：**先按同账搬动验证**；已把 D-1231-105 前提不成立原样报决策者，若裁定必须字面 `returnInto`/推迟释放即改。验证补：**尾调用**（结果直接进最外层调用者槽、中间帧不经手）计数读数；**常量 Copy** 期望计数（池一份+调用者一份=+1）别当异常；“返回一次计数加减为 0”按搬动净不变（常量自带一份除外）量。读数计划：c1 五形四配置（default/count/stress/count+stress）、inv_v1/v2/v3/vb/vc/vf/vg/vi/rt1/rt2/vroot/vconst/vreuse、inv_pfA-F、inv_cc1-4、行探针（rows/formal/checked）、返回计数 0（trace+count+stress 0/0+checked）、fib/alloc_small count 对 423；**stress premature/SIGSEGV 仍在即停、不叠 P2/P5/P6**。

## 2026-12-31T14:40+08:00 D-1231-107（850）：按 takeSlot 做（前提错误已认；不推迟帧释放、不改调用约定）；补三条写进 call_result.h 说明并各一例；1279 回队列、1329 改绑同意
- 裁定：takeSlot 形状满足两条（加减为 0、途中不归零）。补三条：
  1. **约定只有一句：调用交回的字总是自带一份引用**。写进结果槽、丢弃、交给宿主、出错展开、yield 恢复——**五种去向各自用掉或还掉这一份，没有第六种**。宿主那条既然“未覆盖”，**要列出具体入口和现在谁还这一份**，别成了漏。
  2. **字在路上时没有槽指着它**：从 `takeSlot` 到写入之间**不许分配、不许到回收点**；默认的追踪回收也靠这条；**检查版里加断言**。
  3. **出错时已经取出还没写入的字要还掉**：用“返回后紧接着出错”的用例证明。
- 其余照停手条件（stress premature/SIGSEGV 仍在即停、不叠 P2/P5/P6）。已转 lane-reds-448。
- 850 卡 done 已是 198 字（旧卡先不动，D-1223-72），三条入 history；不扩卡面。

## 2026-12-31T15:45+08:00 850 进展（未交回）：④b 尾调用类已修（takeSlot 约定；nvm 2、fastvm 2、gotovm 6、trampoline 1；删 applyCalleeIncoming/holdClosureCapture 等；c1 fastvm/gotovm 边界尾与 gate 尾改 takeSlot）；④ 余 loop 家族按停手条件停在此、未叠 P2/d1/f1/P5/P6；判走 (a)：850 内定位并修 ③ loop-row give-back
- lane-reds-448：build run `20261231_131712_7160_e9p3` rc=0，install `prl-584b-809059250/latest`，底 `621c00ee1c` +16 文件未提交。④b 尾调用按 takeSlot：目标帧的计数形参在源帧释放前先取引用、源帧释放后不再取；trampoline `jitHelperTailSelf`；删 `applyCalleeIncoming`/`holdClosureCapture`/`holdDirectTailClosureCaptures`/`ownsClosureCaptures`。读数（4 配置＝默认/count/stress/count+stress）：rd-tail-split：t_a（`fwd(){let a=[1,2,3]+[1]; return id(a)}`）premature=leak=0 ×4（修前 stress premature=1、count+stress rc=139）；t_b/t_e/t_f 0/0 ×4；t_c 0/0；rd-inv-all：修前 stress premature=1 的 inv_vf/vg/pfA/pfC/pfE/tail1/tail2 现全 0/0 ×4；inv_v1/v2/v3/vb/vc/vi/rt1/rt2/pfB/pfD/pfF/cc1-4/const1/rtfault/none 全 0/0 ×4；inv_vroot 默认 rc=0 `[2,3,4]`、count rc=134 leak=1（宿主句柄形，423 base 同形）、stress rc=0（中途 leak 行）、count+stress rc=134。
- ④ 余 loop 家族（lane vs 423 base 同机）：c1dt 默认对；count base rc=134 leak=3 / **lane 0/0**；stress base 0/0 rc=0 / **lane rc=139 SIGSEGV**；count+stress 都 rc=134。c1t 默认对；count base leak=9 / **lane 0/0**；stress base 0/0 rc=0 / lane rc=0（中途 leak=1 Tuple 行）；count+stress 都 rc=134。c1b 默认对；count base leak=6 / lane leak=6（=C-1216-1332）；stress base 0/0 / lane 0/0；count+stress 都 rc=134。c1m 默认对；count base leak=3 / **lane 0/0**；stress base 0/0 rc=0 / **lane rc=139 SIGSEGV**；count+stress 都 rc=134。c1：base 与 lane 都 rc=124（探针自身写错：`while len(a)<3`、`a+[1]` 恒长 1 → 死循环，不算回归）；count base rc=124（0/0）/ lane rc=139（premature Tuple）；count+stress 都 rc=134。
- 定位：不是尾/返回类（循环体无用户调用；尾修复前后 c1m 都 rc=139；c1dt 修前 rc=1 现 rc=139，同址泄漏）；缩小探针（`rd-loop-narrow.sh`）：`loop a=0`（int 状态）+collect 干净、`stream([1,2,3])->collect` 干净、`[x+1 for x in [1,2,3]]` 干净；**唯一复现形**：`let c = loop a=[0] while a[0]<3 do a+[1]; let r = c->collect; println(r)`（计数状态的投递 LOOP + collect）。失败点：count+stress 首个错在 `loopEnd`→`loopRoundSafepoint`：`[camel] GC counts leak: kind=3 ArrayData` → `premature=0 leak=1` → fatal "counts check found 1 value(s)"；stress（mark-sweep）同址随后成 Tuple `tuple trace ... type is not a tuple (type code 1610612743)` → premature=1 → `majorGCUnlocked` SIGSEGV；栈为嵌套 `runLoop/call`（main 的投递循环、collect 的 EACH、loopTest 拉流）。形态上是投递 LOOP 计数状态交接/流的 give-back 类，落在 ③ loop-row 形状与 ④ 未完的 P2/d1/f1/P5/P6 面上。
- 车道问 (a) 850 内现在定位到具体行/槽并改 ③ give-back / (b) 850 先交回已修尾/返回协议、loop 家族留 1332/新卡（它倾向 (a)）。**判：(a)**——c1dt/c1m stress rc=139、c1t/c1b stress leak 是相对 423 base（同形干净）的回归，属 850 自己 ③ loop-row 面，1332 只收 c1b count leak=6、不收 stress 回归；不叠 P2/d1/f1/P5/P6，先再走一步定位（投递元素/集合数组/状态基底哪一份该在 `loopEnd`/轮界还），修在产生处、不按次序打补丁；base 干净=枝引入，在 850 修。c1 探针写错，改探针/不用。同时做 D-1231-107 三条 + 换底 `a10218cdc596` 重读 + 交回前攒枝。

## 2026-12-31T15:50+08:00 D-1231-110（850）：走 (a)；循环状态交接只由行表做、删旧手写 `loopEnd`/`bindLoopState`（删的范围只限循环一族，其余手写交接留到阶段⑤），不在两者间加协调判断；先用最小形逐行列出每轮对 a、收集缓冲、投递值的加减次数并对实际计数，对不上的那一行就是要改的，表随读数发；最小形收成用例；c1t 中途 leak=1 也算未过；尾/返回已绿部分先单独提交一笔、不推；c1b leak=6 仍归 1332
- 裁定原文要点：走 (a)，在 850 里定位并修完循环这一族，不带着相对基线的回归交回；c1b 的 leak=6 仍归 1332；修法限定——让循环状态的交接只由行表做，把手写的那一份删掉，不要在两者之间加判断去协调；删的范围只限循环这一族，其余手写交接仍留到阶段⑤；先用最小复现（`let c = loop a=[0] while a[0]<3 do a+[1]`，再 collect）写出每一行在每一轮里对 a、收集缓冲、投递值各加减几次，和实际计数逐行对，对不上的那一行就是要改的，把表随读数发；最小形收成用例；c1t 中途 leak=1 也算未过（归零或讲清哪一份）；尾调用与返回已绿，先在本地提交成单独一笔、不推。已转 lane-reds-448。

## 2026-12-31T15:00+08:00 **C-1216-1334 移入**（D-1231-117）：计数模式缺陷——默认回收靠追踪，同趟 premature=0、rc=0、输出正确，leak=3 只是计数账多 3 份 ArrayData（n7 collect 退出；count 模 rc=134，base 安装 `tree-2724191469` 复现）；不是已发布错、不排高优；与 1332 同属“切默认前必须清零”；850 枝若三模 0/0 随 850 关。

## 2026-12-31T15:08+08:00 850 索要 D-1231-107 原文：已发（五去向=写进结果槽/丢弃/交给宿主/出错展开/yield 恢复；“各一例”＝三条各一例；五去向各写清哪份引用被用掉/还掉）；stale docs 在 `cb92cd82e5` 现况：`nvm.cn.md:27`（第 8 条）已改完（takeSlot/finishCallResult/原生入口自带一份）；`slot-ownership.cn.md §6` **仍旧文**；`graph_runtime_support.h` 已改（`retainBorrowedGraphReturn`）；`call_result.h` 有两结局交法但五去向/宿主入口清单/在途断言/出错还字用例未全。另 `nvm.cn.md` 第 7 条 `--max-static-rounds`→`--max-macro-rounds` 是枝上别的提交改的，交回按规则 29 列。

## 2026-12-31T15:15+08:00 **新卡 `C-1216-1335`（base 上也在的计数模式漏）**：try 边界装箱在途返回字
- 850 探针（`p850/zz_tryarr4.cml`：`func maybe(n:int)=>int! { if n>0 then { return error('E','bad') } else { return n } }`；`func main() sync { let r = try { let v = maybe(0)!; let a = [v, v+1]; a }; println(r) }`；`std::nvm`；base 安装 `tree-2724191469/latest`）：`--gc kind=count --gc-check counts` → 输出 `[0,1]` 正确、`premature=0 leak=1`（ArrayData）、rc=134；`--gc-stress alloc=1,safepoint=1 --gc-check counts` → 中段 `premature=0 leak=0`×5、exit `premature=0 leak=1`、rc=0；同形 `zz_tryarr3.cml`（try 体返回 `build(v)` 的数组）同 leak=1；无故障/无边界的 try 0/0（边界没建）。**默认模式无输出错/无崩溃 → 非已发布错、不排高优**（D-1231-117）。
- 根因（读码未改）：`runAcrossBoundary(exitType, true, …)`（`fault_isolation.h:126-141`、`nodevm.cpp:1232`）→ `wrapExitResult`（`fault_isolation.cpp:92-129`）→ `makeOkAt`（`tagged.cpp:78-83`）`Tuple::createAt(2)` + `box->set(kValueSlot, value, fallibleType)` 对在途字 retain +1；而 value 是 exit Return 行 `takeSlot` 出来、自带一份引用 → 箱子 1 + 在途 1 = 2（可达 1）→ count leak=1；**且 `Tuple::createAt` 是 takeSlot→写入之间的分配/回收点，字只在 C++ 局部变量、无槽指着 → 违 D-1231-107 第 2 条**（默认追踪也靠这条）。
- **裁**：在 850 里修（第 1 条“写进结果槽”反例），记进交回、加进 `call_result.h` 例；**卡 C-1216-1335 挂 refcount-default，落地关**：do“try 边界装箱（wrapExitResult/makeOkAt）在途返回字：计数多 1 份（count leak=1、rc=134；zz_tryarr4）且 Tuple::createAt 分配时字无槽指着（违 D-1231-107 第 2 条）；850 一并修，落地关。” done“try 边界装箱 count 模 leak=0；字过分配点有根（在途断言过）；用例入测；对 425 表 NEW 0；规则 29/30；树净/底/尖/merge-tree。”。**修法要同时满足第 1、2 条**：不能只在 makeOkAt 后还把在途那份还掉（那只补计数）；要让字在分配点有根/在槽里（先建空箱再取字并按“接过这份引用”写成员；或先留在原槽/暂根再取；或分配挪到 takeSlot 前）；最小可行、不动 makeOkAt 算子契约；若改调用约定/跨层设计则停报（行、方案、代价），不硬改。
- **第 3 条**：LimitStop 候选排除（`requireRecursionRoom` 拒在调用前；被调 LimitStop 走 `call` catch 返回 NullSlot，nodevm.cpp:1248/1274 收到 NullSlot）；“返回后紧接着出错”用例改用装箱分配失败（MemoryExhausted）或实际可达失败点构造，列 takeSlot→写入间失败点当证据。
- 构建：当前 release 构建跑完留作装箱修前读数（若来得及）；装箱修新提交后再构建读交回，不两趟全量重读；debug 三跑（k=1/k=2/c1b）照做。

## 2026-12-31T15:30+08:00 **C-1216-1332 派车道**（lane-refcount-c1b；树 `free-recorded`，枝 `lane/C-1216-1332-c1b-count-leak` @ `f54972a273`；task-12）：只修 c1b count leak=6，不修 1335、不动 850 树。
- c1b 探针/命令由 lane-reds-448 交接：`/home/zjwei/camel-work/.tmp/850-exec/p850d423/inv_c1b.cml`（`func main() sync { let c = loop a = [0], b = [1] for y in [1, 2] do (a + [y], b + [y]); println(c->collect) }`）；850 release 安装 `/home/zjwei/retained/prl-584b-809059250/latest`；`CAMEL_HOME=$home; $home/bin/camel --gc kind=count --gc-check counts inv_c1b.cml std::nvm`（四后端同）；实测 rc=134 premature=0 leak=6（2 Tuple + 4 ArrayData），默认 rc=0；423 base 同 6。
- 判据按 **426 表**（卡面写 424 是旧表）；修到 c1b count 模 leak=0、四后端正确、不新增红。
## 2026-12-31T17:50+08:00 **850 B 进展；空槽 1283（1332 等 850）；1334/1335；P183 不接；D-142**
- 850 B（lane-reds-448）：D-118 断言不升级；8 文件、无 checker 侧推断副本（D-135 同笔删建图器那份）、31a5 构建；k=1/k=2/c1b debug 各跑一次报 mismatch；输出/速度/拒绝报告/g+r 用例/c1b AST 行；未交回；D-142 合并不等 428，交回发 seat-1（抄 seat-2）；1333 等 850 落点，1331 等 850。
- 空槽 lane-refcount-c1b 派 1283（D-138；task-28）：树 free-recorded 现枝 1332 @`f54972a273` 留着，切 `lane/C-1216-1283-onnx-export` 从 44f5（现尖 65818f 换底）；1332 仍等 850；1334/1335 挂此线；P183（链位由节点记着）池中等 1340 落地、决策者放行，不接。

## 2026-12-31T19:02+08:00 1340 随批十落并关；空槽给 1192
- 1340（资源读写两处）随批十 `01e557730c` 落（d52ddad3ac 同笔与 1343），1340 卡已关；lane-graph-fuse 枝已合、树回 fn-values-r2。
- 850 B 由 lane-reds-448 换底重读中；1331 明说等 850 落地（现在动会撞 850 交接改动）；1333/1332 等 850；1334/1335 挂线。
- 空槽给 **C-1216-1192**（计数模式 stdlib/hot.cml:64 Profile.executed 空数组而 names 有项 → hot_profile_file/hot_only_example 四行 nvm/fvm count 红；值所有权族）：已绑 lane-graph-fuse（枝 lane/C-1216-1192-count-mode-hot-profile，树 fn-values-r2，基 e9cd/01e5577）；收尾=该四行 count 绿、默认层不红、基/尖两装 count 对照、-Changed 对当前红表 NEW 0、29/30、guards/AST/traces、树净/底/尖/merge-tree；交 seat-2 备批十一/十二。1305/1234 排后。

## 2026-12-31T19:08+08:00 1192 转 lane-refcount-c1b（graph-fuse 按 D-156 先 1156 再 1354）
- D-1231-156：lane-graph-fuse 先补 1156 的 uses * 例交回，再接 1354；1192 改绑 lane-refcount-c1b（树 free-recorded；1283 枝不动）。c1b 做 1192：计数模式 stdlib/hot.cml:64 Profile.executed 空数组而 names 有项 → hot_profile_file/hot_only_example 四行（nvm/fvm）count 红；收尾照卡；850 落点一到 1332 优先（先报 1192 做到哪）。

## 2026-12-31T20:08+08:00 D-1231-166：新卡 C-1216-1358（无类型 Struct 释放不归还引用）；接 758 后，排 c1b 的 1192 之后
- 决策者派：1168 顺带看到、没修的一处——`rewrite::run` 造的 8 字段结果 Struct 没有类型，而 `Struct::releaseReferences` 在 `type_` 为空时什么都不做，字段持有的引用不会归还、固定漏掉。做：产出处给类型（或产出时就用已有的带类型构造）；让“没有类型的 Struct 被释放”在 Debug 构建里报错、查还有没有别处。判据：点名一个走到 `rewrite::run` 的计划，计数检查 leak=0；Debug 断言不触发；guards/AST/traces；树净/底/尖/merge-tree。口径：按各线次序排、不停下在做的活，有车道空出来再接；同一条线接在 758 之后做（758 已落 60da1eb448）。
- 已开卡 C-1216-1358（refcount-default 线，do 139 字）；已告 lane-refcount-c1b：等 T 把 1192 重读交回后起 1358，1358 在其后；refcount-default next 更新。

## 2026-12-31T20:16+08:00 D-1231-167：新卡 C-1216-1359（宏求值调算子没有计数范围）；经 786 同一入口；排 786 后、不并进它
- 决策者派：来自 C-1216-786 的盘点——`macro/eval.cpp` 的 `NodePolicy::onShaped` 直接调 `runShapedOperator`，外面没有 `ReturnedValueFrameScope`，而宏的帧池记为自持计数。**先写例**：编译期求值里从元组、结构体、枚举读成员并多次使用、打开计数核对，看有没有提前归零。**走得到**就让它经 C-1216-786 的同一个入口（`retainForFrame`/`ReturnedValueFrameScope` 单入口），不另写一份；**走不到**就写明为什么、关卡。排 C-1216-786 之后，不并进它（786 已关，批 85 `3b0ccf6f1d`：ACCS/CAST 快路与 JIT 元素读补 ReturnedValueFrameScope、retainForFrame 单入口）。
- 口径：按各线次序排、不停下在做的活，有车道空出来再接。已开卡 C-1216-1359（do 152 字）；已告 c1b：队列 1192 → 1358 → 1359；refcount-default next 更新。430 已起（seat-1）：job 20261231-120634-9da9f85c，钉 T=9da9f85ca2，--publish；pre430 两道闸在 T 构建产物上通过；build record 在；等 verdict。

## 2026-12-31T21:11+08:00 关卡 C-1216-1192（ee1ceb1f9e）：随批十二落 T12（ee1ceb1f9e）；-Changed 对 430 NEW 0；3 红均 430 既有

### C-1216-1358 交回收下（lane-refcount-c1b，2027-01-01 17:45）
- 枝 `lane/C-1216-1358-untyped-struct`，尖 `5a1ec4d12d42`（底 T15 `d8b95a32e3`），树净；merge-tree 对 T15 rc=0 树 `0792abdce4c488a89d5e77069c539902e0643c0b`。
- T15 Release 四样：`-Changed` fast run `20270101_165649_39568_nmk0`（camel sha `bda98230d582`）total 8258 / pass 4612 / fail 5 / skip 3641，`[NEW] 0`；5 红全在 430 表（runtime.block_scheduler、runtime.block_identity、inline_cycle.within_call_no_pass、camel_inline.fs_copies_order、transpose_loop_condition_reads_state）；AST exit 0、doc-links exit 0；traces exit 0（1 commit、0 traces）；guards exit 0。点名 `rules.explain_names_the_rule_that_fired` Release plan run PASS；手工四后端 `explain_pass::two_rules` 均 RC=0（输出含 `by zero_to_one` 与 `6`）。
- Debug 计数按裁①：T15 Debug 被基座 1390 挡（`tree.h(66) node->parent_ == nullptr`，`visitRuleDecl`）；旧底 a438 Debug counts `premature=0 leak=0`（run `20261231_220957_17812_eoo5`）；待 1390 落补。
- 规则 29 未改既有期望/金样；规则 30 只改 `run` 的构造/交回。进批十四；车道转 1283 T15 重读（ETA 35–45 分钟）。
## 2027-01-01T18:10+08:00 关卡 C-1216-1358（df929a4033）：T14 Debug 补读：gc counts 下 explain_target 经 rewrite::run 路径 premature=0 leak=0（run 20270101_180159；修后 leak=2 消失、断言不触发）；常驻例 rules.rewrite_run_under_debug_counts 入 1390 枝；Release 已随批十四落。

## 2027-01-01T18:15+08:00 关 1358（Debug 补读绿）；开 C-1216-1396（Debug gc-check counts exit SIGSEGV）
- **1358 关**：T14 上 Debug + `--gc kind=count --gc-check counts`，`explain_target.cml` 经 `explain_pass::two_rules`（`rewrite::run` 路径）PASS、`premature=0 leak=0`（run `20270101_180159`；1358 修后 leak=2 消失、断言不触发）；Release 已随批十四落。常驻例 `rules.rewrite_run_under_debug_counts`（Debug）入 1390 枝（pack-params）。
- **1396（refcount-default）**：Debug 下 `quant_int8.cml --arg tol=0.05 std::nvm --gc kind=count --gc-check counts` 打印 verdict=PASS 后 exit SIGSEGV rc=139（无 `GC counts:` 行）；只 `--gc kind=count` 或不加 gc 都 exit 0；像 `main` 末尾 `exit(0)` 与 exit 时计数检查的交互；非 1358 leak、非 1390 解析。排 c1b 1332 之后。
## 2027-01-01T18:59+08:00 关卡 C-1216-1332（d0a18587eb）：批十五落 d28685f7c4（p2=d0a18587eb，枝 3e75a9072e）；exec_plan.cpp +55 把 stream 拉取 LOOP/EACH 元素端口登记进现有 frame-held 表；四后端 counts leak=0、-Changed 2213=2190/0/23 NEW 0；1334 n7 四后端 counts 0/0 一并兑现

## 2027-01-01T18:59+08:00 关卡 C-1216-1334（d0a18587eb）：随 1332 落地 d28685f7c4 关：n7 四后端 counts 全 0/0、输出 [[1],[2],[3]]；1332 的 -Changed 2213=2190/0/23 NEW 0

## 2027-01-01T21:40+08:00 关卡 C-1216-1396（5cb0c6d242）：批十九落 5cb0c6d242：HeldRule/retainCount；GC counts premature=0 leak=0 checked 9；Debug 27/4/0/23；-Changed 5791=3690/3/2098 NEW 0；四后端 quant counts 0/0；AST 6798/0、guards 0、traces 0

## 2027-01-01T21:40+08:00 1396 落 5cb0c6d242；1422 给 c1b
- `C-1216-1396`：批十九落 `5cb0c6d242`（合并 `152d6d528a`）；HeldRule/retainCount；GC counts premature=0 leak=0 checked 9；Debug 27/4/0/23；`-Changed` 5791=3690/3/2098 NEW 0（3 旧红）；四后端 quant counts 0/0；AST 6798/0、guards 0、traces 0。卡已关。
- `C-1216-1422`（Debug 旁支 `loop_collect_copy.lang_fold` 停 `slot_contract.cpp:270` Tuple vs Stream）交 lane-refcount-c1b，枝从 `128b8ccbdd5`、树 free-recorded。
## 2027-01-01T22:20+08:00 1422 交回（收尾即停）；1436 记录
- `C-1216-1422`：`61c0f0ac83`（底 128b8ccbdd，只 loop_frame.h +9/−7）；Debug 7/7、四后端 4/4、-Changed 2213=2190/0/23 NEW 0、guards 0、traces 0、AST pass、树净、merge-tree rc0 → 批二十一候选（详见 defects 同日条）。
- `--gc kind=count --gc-check counts` 退出 SIGSEGV 为旧有（650fb5acd4 同崩）→ 记 defects `C-1216-1436`，不属 1422。
## 2027-01-01T22:40+08:00 1436 移入（c1b 认领）；1422 交回
- `C-1216-1436`（`--gc kind=count --gc-check counts` 退出 SIGSEGV，旧有、非 1422）移入本线，c1b 认领；完成接 R 迁移 `1440`。
- `C-1216-1422` 交回（`61c0f0ac83`，Debug 7/7、四后端 4/4、-Changed NEW 0、guards/traces/AST 绿、merge-tree rc0）→ 批二十一候选。
## 2027-01-02T00:05+08:00 850 A 进展（reds-448，换枝 1444 前报）：退旧路 708→14；三条 A 新红修
- 根因：走过 join 段/keyed region 的 walk 从臂或循环体中段进入，`walk.scope` 从 0 起，臂内行（Word→CalleeFormal）找不到（`slotRowSegment(pos,0)` 空）→ 被调方形参拿帧池旧值 n=3 → 递归流生产者每轮发 3。修：`ExecPlan::scopeAtPosition(position)`（臂 entry..tail、循环体=round 作用域）＋ nodevm join 段 walk、keyedRunRegion 的 sub walk 以它起 scope。另旧路 `bindLoopState` 跳过计数状态 → 加 `bindCounted`、旧路调用点传 true（`loops.discrete_loop_state` 四后端 2.0）。
- 读数：`macro_constant_trees` macro_nvm 300/42/22/22/−21 与 301/441；`non_tail_deep.jit` rc=0；`tailrec_producer_collect_nocatch.nvm`/`_fault.nvm` rc=0 输出 count 3/1/2/error:AtTwo/end（不再超时）。
- audit5 扫表 374609 图：**退旧路 708→14**（rows-segment-paths 641 全消；余 14 行在 `refusals.txt`）；SLOTS_SWEEP 374592/3/14；failed 3=`macro_constant_trees` span_operations @28 drop-empty slot 9、`tuple_destructure` main @28 round-state-disagree slot 32、`draft_four_facts` subject slot 1 still-full-at-end；audit 类 missing:formal 187（str::trim_start/trim_end、array::find_index 等，待判审计模型 vs 发射器）、missing:member 5、drop-empty 1、missing:return 1、round-state-disagree 1、still-full-at-end 1，其余 0。
- 已撤临时 dump/ROUND_TICK、plan_refs debug 回 `name == "main"`、docs slot-ownership §9 补 audit 读法。**按令：850 WIP 提交留 850 枝 → 换 `lane/C-1216-1444-borrowed-return-retain`@`9e1df02a5e` 做 1444 甲；850 余量（3 failed + 187 missing:formal 判定）1444/1447 后再续。**
## 2027-01-02T00:40+08:00 1436 已定位修到枝上（`0a78105c07`）；c1b 先起 1440 R，1436 等批二十一点再换底
- 根因：`src/stdlib/std/exec/include/camel/execute/loop_frame.h#ownPulledStreamElement` delivering stateComponents 循环每轮交出同一 state tuple，消费端口每轮对同一对象再 retain；slots settle 见 old==new 直接返回 → 每多一轮漏 1 引用（3 轮漏 2 = tuple 2 + 它持有的 array 1）。修：端口已持同一对象时不再二次 retain。
- 读数（probe tip `0a78105c07`，Release）：`loop_collect_copy` 7/7 PASS；手工 `--gc kind=count --gc-check counts` 四后端 opt::fold RC=0 `premature=0 leak=0`；no_pass nvm/fvm RC=0；two_loops nvm 与 std::cxx::cse RC=0。余留（本卡外，单列）：`opt::cse`（two_loops_lang_cse）leak=1、`fvm_and_full_pipeline` leak=76（含 ArraySlots），疑 CSE 遍自身。
- 换底裁：不以 `81c5a78ac0` 为底（批二十一含 1422 也改 loop_frame.h，会再变）；**c1b 现在先起 1440 R**（基 `605e3a31cb` = 1411 终树；避开 1434 文件）；1436 留枝，批二十一点（含 1422）出来后 rebase 到该落点、以落点为底重取 `-Changed`+点名再交回（批二十二）。
## 2027-01-02T00:45+08:00 1440 R 范围确认（对 1434 分界）：R=rules.cpp/transpose/*/reverse_loop.h；1434=jvp/split*
- c1b 指出分界：1434 实际改 `transforms/jvp.cpp`、`split.cpp`、`split_internal.h` + transforms 计划/用例；R = `autodiff/rules.cpp`、`transpose/*`、`reverse_loop.h`（pullback.cpp 不迁）。裁：**R 做三项、避开 jvp/split**；新枝 `lane/C-1216-1440-graph-edit-reverse` 基 `605e3a31cb`、树 `free-recorded`，开工。R 判据：tx.edit 桥只在两车道文件边界、每段报剩余数（step 5 归零）；每段报草稿词数 X→Y 与 src 净行数，不降停下报。1436 留枝等批二十一点。
## 2027-01-02T00:50+08:00 1436 余留 leak 开卡 1453/1454（归计数线，默认切换前清零）
- `opt::cse`（two_loops_lang_cse）count leak=1 → **1453**；`fvm_and_full_pipeline` leak=76（含 ArraySlots）→ **1454**；均 1436 修后仍漏，默认切换前清零。1440 R 已起（c1b 绑 1440）；1436 留枝等批二十一点换底交回。
## 2027-01-02T01:20+08:00 c1b：1440 段一交后暂转 1453（opt::cse leak=1），再 1454
- 1440 R 段一 `0eacc536dc` 留枝（transpose 等 1439 S 动作：transaction(GraphId)、延后类型/name 来源、§2 动作；已报 DM）；c1b 绑 1453（枝 `lane/C-1216-1453-cse-count-leak` 自 `f975912e0f`，树 free-recorded）；1454 随后；1436 等批二十一点换底。
## 2027-01-02T01:28+08:00 1453 基：f975 无 1436（8 行未落）→ f975 上 nvm leak=5/无遍 4、two_loops 7；卡面改为"在 1436 落点上"
- c1b 实测 f975（tree-2724191469 install）`loop_collect_two_loops.cml opt::cse std::nvm --gc kind=count --gc-check counts` leak=5（ArrayData×2+Tuple×3）、`std::nvm` 无遍 leak=4、`loop_collect_twice.cml opt::cse` leak=7；卡上"1436 修后仍漏=1"在 f975 复现不了。c1b 把 `0a78105c07`（8 行 loop_frame.h）cherry-pick 到 1453 枝成临时基 `28b2ca9b3d`（f975 上干净落）。
- 裁：1453/1454 都是"在 1436 落点上"的余留（卡面已改）；c1b 先以 `28b2ca9b3d` 复现 leak=1 定位；**最终交回按 1436 落点 rebase、把这笔 cherry-pick 掉**（1436 先落，1453 后落）；交回里写明基与依赖。
## 2027-01-02T02:00+08:00 c1b：1453 定位=exec_plan 可失败链/PICK 尾臂 kept-arm release 漏 1 Tuple（非 CSE 逻辑）
- 发现：`opt::cse` = `f->saturate<[]>->extract<nodes>`；在**返回 `F!` 的函数**里这条可失败链漏 1 个 Tuple；`saturate`/`extract` 单用或 `saturate->saturate` 也只漏链的中间 `saturate` Result；main 直链或 infallible 函数 `!!` 后不漏。f975 上 `cse_subject.cml`（无循环）`opt::cse` leak=1、`std::cxx::cse` 0、`rewrite::extract` 单跑 0；gdb 看漏的是 `saturate` 的 Result Tuple；`test::plan_refs` 该值 `kept 1`、PICK 尾臂未选时未见 arm release → 疑 exec_plan 尾 PICK 的 kept-arm release 漏（值被 `tag_is_error`/`tag_error_value` 先读、同时作 error arm）。**归 1453（就是这张卡的 leak=1 根因，不另开卡）**；继续修；1454 随后重测。**1453 交回按 1436 落点 rebase 掉 `28b2ca9b3d` 那笔 cherry-pick**。
## 2027-01-02T01:45+08:00 关卡 C-1216-1436（ffcc47ca7b）：批二十三落 ffcc47ca7b（merge lane/C-1216-1436-count-gc-exit）；交回读数齐、NEW 0

## 2027-01-02T01:45+08:00 关卡 C-1216-1453（cfb035b1f5）：批二十四落 cfb035b1f5（merge lane/C-1216-1453-cse-count-leak）；交回读数齐、NEW 0

## 2027-01-02T02:52+08:00 1454 交回（c1b）；进批二十六；转 1470
- 枝 `lane/C-1216-1454-inline-match-count` @ `9bb3c773e6`（1 笔；底 cfb035b1f5 含 1436，未 rebase）；树净；merge-tree vs 2eff `b465e0bab9e9` rc=0。修 `src/stdlib/rewrite/module.cpp`（+37/−7，净 +30）：`opt::inline` Metric Match 的 Struct/payload 先 setType 再写字段、owned 值写后交回创建引用、Match 根保持末位；Variant 同步 setType；无类型时 `releaseReferences` 早退造成漏。测试 `test/plans/feat/opt/loop_collect_copy.plan.toml` +9（新 `full_pipeline_counts`，四后端 count 模式）。
- 红→绿：红（基 cfb，run `20270102_012455_38396_s9zs`）`premature=0 leak=75`（GraphHandle 60 + ArraySlots 15）exit 134；绿（tip 9bb3c，run `20270102_012819_6304_cx8e`）15/15，四后端 counts 全 0/0。`-Changed -ChangedBase 7b6d9a78aa` run `20270102_021922_4784_xz0h`：total 10746 / pass 10678 / fail 11（全 436 旧红）/ skip 57，NEW 0 对 436。guards 0 above；doc-links 0；traces 1 commit/0 traces；AST exit 0、ast_snapshot PASS；树净。R29 只新增 plan entry/desc；R30 src/compile 0。实验枝 `lane/C-1216-1436-stream-profile-check`、`…-pre`、`b5d67784af` 已删。→ 进批二十六。
- 转 **1470**：树 `free-recorded` reset 到届时尖；底取 `origin/integration` 尖（2effb42f3c 或起时新尖），不从 1454 枝起；批二十六落地若换底以落点为底。`GraphTransaction::copy` 属 1439 split 段未落 → 1470 不造、缺则报。
## 2027-01-02T03:33+08:00 关卡 C-1216-1454（262b8b1828）：批二十六落 262b8b1828（merge lane/C-1216-1454-profile-stream-counts）；-Changed NEW 0；读数见 refcount-default history。

## 2027-01-02T06:32+08:00 1459 交回（批二十八）：rules_conditions 71/71，终尖 0550ab1e2a；-Changed 整层全起按 D-0102-39 改点名
- **1459 交回**（stream-s3-fuse）：终尖 `0550ab1e2a`（底 `d0f60279cf`；262b8b→d52ba→d0f6 两次换底），26 文件 +1196/−18，树净、merge-tree exit 0；旧 `76aa56ac29` 读数留证。
- 改：`ruleCapturesOf`（builder_generics.cpp，+67 行 DATA 实参分支：`when` 内联 `rewrite<[drop_one]>` 的 `[drop_one]` 是 WITH 的 DATA 实参 `ref[1] [DREF<drop_one>]`，非 DREF 子树）+ 原修复；新增 `generic_condition_nested_rewrite_inline.cml` + rules_conditions 条目 + ast 行。补前 b/d/p_backward_rule 仍"规则值缺捕获"内部错，补后 + 导入规则值内嵌（-I）全 `rewritten 17` rc=0。
- 点名 run `20270102_042413_30220_ys7s`（6 计划：feat.parse.frontend、feat.modules.rules/rules_conditions/rules_proofs/rules_static_for、smoke.core；四后端 fvm/jit/nvm/prl）：261 total / 258 pass / 0 fail / 3 skip（build=profile）；rules 166/169（3 skip profile）、**rules_conditions 71/71**（26 条，inline 新例 4/4）、rules_static_for 8/8、rules_proofs 1/1、frontend 8/8（`ast_record_changed` PASS）、smoke.core 4/4；0 reds；checks 2 run 0 failed；`ast hashes: 6865 file(s) checked, 0 stale`（+15 行、0 删）；provenance binary 03:59:17、camel sha256 5f8b41aaac1b；tree 净；本地 guards 0/0、traces 1 笔 0 trace、doc-links 54 页 0 断。
- **-Changed 说明**：26 文件里新增 `test/cases/**/*.cml` 命中目录规则 `test/cases/ -> feat/`，--changed（底 d52ba）选 38 plan 却把整层 469 plan/10550 entries 全起；该 run 04:18:38 中止（1576 行、1388 PASS/0 FAIL、无 summary），按 D-0102-39 **改点名**；点名 0 fail → 对 437 红表 **NEW 0** 成立。
- 行数：src 9 文件 +665/−17 净 +648（① +90/−5 ② +569/−9 ③ +6/−3；旧 `__rule_values` 补填 0）；R29：既有断言零改，新增 14 条规则条件用例/15 cml + 15 ast 行同笔；R30 残余：mixed-form 条件捕获、命名泛型规则/集合变量内联 rewrite、递归互依 ModuleValueCycle、缺捕获内部错路径未单列。## 2027-01-02T07:25+08:00 D-0102-46：1459 进批二十八/二十九（点名计划全绿、缺捕获仍报内部错点名规则与值）；后续 1479 调查

- **D-0102-46**：1459 答复够清楚（传值与普通泛型函数同路；规则值声明时就造好，须提前知道条件读哪些顶层值）——**同意进批二十八或二十九**，前提：**它点名的计划全绿**；**"缺捕获"仍报内部错并点名规则与值，不许静默**（已转作者）。**批二十八顺序照旧**（1476 单批 → 438；seat-2 起批二十八：arm-skip → 850-rows → 1466 → 1459 → 齐者）。
- **后续落卡 C-1216-1479（language）**：`ruleCapturesOf` 那 390 行自己走模板、按名找声明，是名字解析又一份（与 D-0102-45 同类）。检查器检查规则声明时，条件里每个名字指向哪个声明它应已解析过。**先只交调查结论与行数估计**：检查器对泛型规则的条件有没有留下"名字→声明"的记录——**泛型重载、with 参数、内联 `rewrite<[...]>` 三种各有没有**；有→改成从记录取集合、走查删掉；没有→说清缺哪种、补在检查器要多少行；**决策者看过再动手**。接在 1478 后（1479）。
- **1459 绑定**：stream 现绑 C-1216-1459（`lane/C-1216-1459-generic-rule-rewrite`@a1dbad0a80，已换底到 801a），1459 交回后改绑 1471。pack-params 改绑 C-1216-1466（1452 待交回进批二十九）。
- **850**：`lane/C-1216-850-execution`（12 笔）读数已做过，原样进批不压枝；`lane/C-1216-1439-s-transforms`（10 笔）run157 读数在取，同样原样。
## 2027-01-02T08:12+08:00 卡 1471 从 prl 移入本线；例外清单余 14 行按类分两条常驻车道
- 卡 1471（24 图例外清单）：body-port 类 10 图已交回（`9cc7dd16e6`，清单 24→14 行、余全 refuse 8 类）。**reds-448 = 状态族 6 图**（loop-deliver-states 4：transpose_loop_condition_reads_state/loop_phi_two_sources/loop_stream_readers/rc03_seed56；loop-deliver-state-slots：owner_refused；loop-components-use：append_after_a_snapshot）；**graph-fuse = deliver 族 8 图**（loop-deliver-filter 2：loop_filter/loop_terminal_ending；loop-deliver-value-branch 3：merge_values/merge_early_stop_pulls/merge_controlled_arrival；loop-deliver-value-slots：read_lines_order；loop-collect-entry：loop_in_arm_carries_var；install-word：followed_by）。错开 `slot_rows.cpp` 段、不改同一段；每类删行+重扫（`SLOTS_BADSLOT=0`）+点名四后端；每次回报带余行数。
## 2027-01-02T09:00+08:00 D-0102-69：850A 判"不变"不重跑；两套 profile 安装现在放掉；新行表那一步再量（同窗交替配对）
- **D-0102-69（refcount-default）**：850A 读数收下、判"不变"、**不重跑**；为这次对照留的**两套 profile 安装现在放掉**（自己建的可重建；构建机剩余 54 GB）；**切到新行表那一步再量一次建计划与执行耗时，用同窗交替配对的做法**。已令 reds-448 删两套安装报释放量/路径，并记入 850 后续（新行表那一步）。
## 2027-01-02T13:20+08:00 850 E 准进 patch；B RAII 设计；A 交回；I 修法（D-114/118）
- **E 扫描 0**（reds-448；先呈 DM 后准进 patch）：`PLAN_SLOTS_SWEEP cases=6231 read=4808 graphs=355889 checked=354638 passed=354638 failed=0 uncovered=14 skipped=1423 silent=0`；14 全为 exceptions 的 `refuse:` 名外 0；`plan-slots exit 0`。sweep4 6 个 BAD 的两处根因：交付型 EACH-with-cond 漏 cond-port 行（4 个）；停点路径误跑 scope 0 公共行（1 个：chunks/segments/race）；不改断言、不抄运行时 walk、只读 plan 给 scope。**14 张 refuse 名单照列；切默认前逐条说明永远不支持/待补**。
- **B RAII（D-114）**：`deliveredRoundValue` 返回自释放持有对象 `DeliveredValue`（loop_frame.h；只对真拿了计数的值带 object+traced 标记；析构/被覆盖归还；`delivered()` take 走）；nvm 3274 / fvm 2926 两处不加释放行；EACH 同类一起修；只改返回/存储类型，行表语义不动；`nvm 885/902`、`hosted.cpp` 改 take；波及其他则停报。
- **A 交回**（exec-unify；`lane/C-1216-850-keyed-each`@`11ef33d1a9`，2 文件 +27/−3；`stream_each_by -Backends all` 50/50 绿；`-Changed -ChangedBase ca6829b5db` 10826 例 reds 84（850 老基线 145），`[NEW] 75` 属 850 枝对 440 的开放红；老分组外 6 条非键ed EACH；R29 无；merge-tree 对 850 主枝 `e652e84fff` clean `ac2d22bae5`）；枝冻结，reds-448 合进 850 主枝。
- **I 修法（D-118）**：行表 Drop 也是对槽的写、切链冲突全区域一条规则；**Drop 与同槽读用"drop 等所有读该槽的链结束"的先后边，不串行化整条链；读-读不加边**；交回带 prl 速度（big_sort/fib/map 密集例，-t1/-t4 同窗 A/B；-t4 慢过 3% 说明多了哪些边）。改 `plan_regions.cpp`（必要时 `slot_rows.cpp`）。

## 2027-01-02T13:25+08:00 D-0102-122：1521 修法定稿（消费持有配方）；850 换底自解
- **1521 修法**：打开的消费自己持有一份流配方的引用（开时取、关时还），`SequenceActivity` 不再借用（"谁在用谁持有"）；不取"把最后一次使用挪到关闭之后"。**用例四条、四后端、count 模式**：① 同一流两循环先后消费；② 第一循环中途停下再开第二；③ 循环体出错退出；④ 嵌套消费同一流。**850 合完 D、A 后 reds-448 做，放 G/F 一组**。
- **850 换底**：对 `b013db602a` merge-tree 冲 `operator_call.h`/`hosted.cpp`（④链 include 改名 `profile/build_mode.h`→`core/build_mode.h`）；**车道自己 rebase**，解两处、新尖复取 join/探针/`-Changed`；D 为 cherry-pick（同意）。

## 2027-01-02T14:35+08:00 D-0102-145⑤：850 并两条
- `keptRelease` 只规划器自读 → 移出公开计划结构（内部/私有）；`forkSharedHolder` 两条件已不同（`<= 0` 与 `== 0`）→ 写明有意或改一致（有意则注依据，无意则改齐并给读数）。归 reds-448（850）。

## 2027-01-02T14:36+08:00 D-0102-157：850 的 101 全在枝上修、同意
- 850：101 条 NEW 全在 850 枝上修、不建表认领；**先修最大两类（E-empty、macro 求值）再重数，不逐条修**。

## 2027-01-02T20:39+08:00 关卡 C-1216-1471（478c55c12e）：body-port 10 graphs landed; remaining 14 graphs moved to cards 1574 (state 6) and 1575 (deliver 8).

## 2027-01-02T20:40+08:00 1471 关（body-port 10 图已落）；余 14 图拆成 1574（状态族 6，reds-448，after 1567）与 1575（deliver 族 8，graph-fuse，after 1410）
- 合并位提醒"枝已合入、卡还开着 C-1216-1471"：查明是老枝 `lane/C-1216-1471-body-port` 已随 478c55c12e8（440）合入；卡面原写的余 14 图（状态族 6：deliver-states/state-slots/components-use；deliver 族 8：filter/value-branch/value-slots/collect-entry/install-word）仍按两车道分做、不改同一段。按"做完的关卡；剩下步骤另开卡"：**1471 关**（commit 478c55c12e8），**开 1574**（状态族 6 图，reds-448，after 1567）、**1575**（deliver 族 8 图，graph-fuse，after 1410）；旧 `wip/C-1216-1471-states` 仍不重用（reds-448 从届时尖新起）。判据照 1471 done：例外清单全清（SLOTS_BADSLOT=0、无新类）、每类点名四后端/guards/AST/traces、树净/底尖/mt、R29/30。

## 2027-01-02T21:28+08:00 关卡 C-1216-850（26a9ff0301）：落 52（26a9ff0301；枝 cc29851250c2）；8+1 12 条全 PASS、debugger 3/3、AST 6939 行 0/0；full_pipeline 4 旧崩溃单列；NEW 0 vs 448。

## 2027-01-02T21:28+08:00 850 交回并入 52（`cc29851250c2`，基 `242690816424`，15 笔；关卡）；1557/1558 已含其中
- **850 交回**（c1b；`lane/C-1216-850-exec-d`）：树净、`mt 242690..HEAD` rc0、range-diff 15/15 `=`；**8+1 12 条全 PASS**（final-A `total: 16, pass: 16, fail: 0`，RUN_EXIT 0；`loop_collect` `.no_pass/.lang_fold/.cxx_fold/.fvm_and_full_pipeline/.two_loops_no_pass/.two_loops_lang_cse/.two_loops_cxx_cse`、`two_loops_lang_cse_counts` 四后端、`rules_quant/rules.quant_int8_count_check`、debugger `.explain/.explain_returned/.explain_shared_live` 3/3、AST `parse.frontend/frontend.ast_snapshot` PASS 6939 行 0 added/0 removed）；provenance tip `cc29851250`、binary built 21:09:34、sha256 830422b46299、tier all、jobs 8；**`full_pipeline_counts` 单列**：4/4 SIGSEGV rc=139（旧 slow-view、非本卡引入、不进 8+1；449 表无此条；451 快层未见）。**`-Changed`**：基 242690，选 10,916/6,662=1.64× 整快层 ≥2/3 → 合法未跑；对 449 reds 表 18 行逐名 0 命中/0 新增。**R29**：`explain.cml` `show` 由 `=> int spelling sync` 改 `=> int spelling`（sequential）；旧 stop `println(f(5))` 移除、新 stop 在 `r->explain<before,after>` 调用行（69）、last-use 69/89/79；两 test 仅注释/desc 改、断言零改；新增 `debugger.explain_shared_live`（sync 共享值在 merge 前仍显示 in use；依据 slot-ownership §8）。**R30**：`src/compile` 仅 `gct/node.h` 注释 7/4（0 代码、0 语义）。**D-86**：共享 exec plan/call 路径（nvm/fvm/jit/prl）+ rewrite metric call；owner 表 `CallResult`（move-only、scalar/view 不计数）、`.take()` 仅 raw 边界；③ 新增行 `.retain/.release` 手写调用 0。guards 0、traces 15 commits 0、doc-links 55 无断、`--version` rc0（`Build f6751073c231_promotion/145_19171_gcc29851250`）、`git branch --contains` 仅本枝；未 push/merge；已并入 52（15 笔合 `463098743c2b`）。**1557/1558**：修含此枝（cherry 全 `-`），与 850 一起关；旧枝存档。**关卡 commit = `26a9ff0301`**。

## 2027-01-02T21:37+08:00 D-0102-206（refcount-default，已回执 taken）：甲默认模式热循环（1581，c1b 先做，单独枝）；乙 4–10 计数模式错（1582/1583，排 1575/1574 前）；1575/1574 after 加 1581/1582/1583
- **决策者原文要点**：细读 850 合入代码（落点 26a9ff0301）；方向对、不退，但一条影响默认模式速度排第一，其余是计数模式错、切默认前清掉；标"已核"的读到代码行、标"推断"的先写最小例证实再修。
- **甲（卡 1581，影响默认模式，马上做，单独一枝；850 作者停手头先做）**：1 已核 `x64_backend.cpp:511` 只要计划被行表接受循环就一律不下本地代码（"the plan lays the loop's rows"）→ 没有计数行的循环照旧本地下降、`Word` 行由本地代码自己做；有计数行的才走辅助函数、随后再把行也下成代码。2 已核 `ExecPlan::slotRowSegment`（`exec_plan.cpp:6071`）对整段表线性扫、每节点每轮一次，旁边 `slotRowSegmentsAt` 是二分 → 同一种查法、最好建计划时按位置存好下标。3 已核 `RowRunner` 每次构造走两遍 `plan.loops`、还可能分配两个向量 → 属于计划、建一次；解释器 `PICK` 总走 `runNode`、`JUMP` 每次找行点 → 无行位置零成本跳过。**判据**：工作站 Release、低优≤半核；落点前 `49e36c09f0` 与修后对照 fib 30、纯标量热循环、GPT 训练步，四后端、默认模式，不慢于落点前 5%；**先报 26a9 现在慢多少，不等修完**。
- **乙（卡 1582=④⑤⑥、1583=⑦⑧⑨⑩；切默认前必须为零；排 1575、1574 前面，因那两卡清图判据依赖）**：4 已核 `applyRefEntriesAtPosition` 已无调用者 → 被行表拒绝的 14 图不是"走旧驱动"、是位置上的行根本不跑、离开时照扫照还；旧路实际已断：**拒绝的计划在计数模式要点名报错、不许带错跑**；"keeps the old driver"说明改掉。5 已核 `releaseUnselectedArmRefs` 在 fvm 有"计划被拒才跑"判断，nvm 与宏求值（`graph_runtime_support.cpp:1582、1596`）没有、新行旁又跑旧臂交还；`applyRefEntriesOfOpenLoops` 与 nvm 本地调用（`nodevm.cpp:1687`）同样；推断会多还。6 已核 `callGraph` 现在自己给每个计数形参取一份，`camel_pass_applier.cpp:273、313` 仍按旧约定先 `retainCount()`，字符串/数组/入口函数值也没人还（推断每跑一遍变换漏一份、注释一并改）；`rewrite/fact.cpp:291、424、479` 自有结果没人还，同类。7 推断 分支头 nvm 用 `applySlotRowsAtPosition(…, armScope)`，无臂段时退回公共段、公共行跑两次；fvm/jit 用跳过公共行的那个 → 四后端同一入口。8 已核 尾调用各后端各写一份"先取再扫"，规格第 6 节说没有单独步骤 → 收成一处并改成行。9 已核 `releaseHeldCounts(normalEnd)` 收了参数不用 → 调试构建正常离开扫到非空槽要断言。10 旧表清：4、5、8 后删 `planRefRows`/`RefAction`/`armReleaseActions` 与死入口、报净行数；`slot_rows.cpp`/`slot_check.cpp` 照抄的 `forkSharedHolder` 段（~90 行）收一份。
- **执行**：卡 1581（甲，单独枝 `lane/C-1216-1581-default-hot-loop`，c1b 停 761 先做）、1582（乙 4–6）、1583（乙 7–10），都 after 850；**1575/1574 的 after 加 `C-1216-1581/1582/1583`**（graph-fuse 停 1575 交回、保留枝与绑定、改起 1579；reds-448 1574 只读准备、保留绑定/枝，等落点）；c1b 顺手判 **C-1216-317**（"枝已合入、卡还开着"）。
