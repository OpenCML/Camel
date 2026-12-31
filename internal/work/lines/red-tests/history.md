> 2026-12-31 留存清理（internal 过行帽）：本文件 2026-12-30 前的条目正文已归档到 `Camel-Archive/internal/work/lines/red-tests/history.md`（sha256 `1eb1962e04c33facbdb8b6c8c1c137329120f04dadd8ec993f10b11efee5ab27`），逐字内容在提交 `7c3b5de1cb09a941be12c94ac9408416d5cf0a40` 及更早；本文件只保留 2026-12-30 起的条目，并在下面留下归档部分各关卡的标题行（`lines` 由标题行识别已关的卡），此后只追加。

## 2026-12-23T20:12+08:00 关卡 C-1216-485（4cf29715d0）：mixed_loop_answer_gradient nvm/fvm/jit 三后端 PASS（12/12、18/9）；loop_gradient 53/39/14 其余 14 红在 333 表；prl 异因归 C-494；落批 1223-1
## 2026-12-23T23:22+08:00 关卡 C-1216-448（a33cee6cd8）：基上已收：C-364 的 5612325ecd 无条件入口 clone 已由 a33cee6cd8 修；rq3 点名 8/8 全绿，对 335 new=0，对 331 gone=8；零提交、不占合批位
## 2026-12-24T01:12+08:00 关卡 C-1216-497（3084d16294）：C-497：接收后可达性剪枝（C-1210-1151）；生成物冲突取集成侧重生成（unlisted=0）；落 1223-3
## 2026-12-24T01:12+08:00 关卡 C-1216-501（3084d16294）：C-501：linear.jit_framed loops 期望/读数（按规格改用例）；落 1223-3
## 2026-12-24T01:12+08:00 关卡 C-1216-502（3084d16294）：C-502：linear.loops_in_arms.regions 拒绝句/期望（按规格改用例）；落 1223-3
## 2026-12-24T01:16+08:00 关卡 C-1216-499（d296cd4913）：C-499：导出器 exportBound 只认 owns 程序（d6cc6dcef5，exporter.cpp +8/−3）；changed 82 总 2 红在 335 表 new=0；余红为 is_empty_arr ONNX 拒绝归 C-1210-1076；落 1224-1 d296cd4913
## 2026-12-24T01:20+08:00 关卡 C-1216-503（d296cd4913）：C-503：真回归——分支臂两条调用被分成两链、按计划序排在第二条的 setup 前，第二条调用永不 rendezvous；修 plan_regions.cpp 让臂的 setup 链先于调用（e5cdd239f2，+18/−4）；merge_sort_small.prl 8/8 绿；changed 对 337 表 new=0；落 1224-1 d296cd4913
## 2026-12-24T01:52+08:00 关卡 C-1216-500（3e33319374）：基上已成立：3e33319374（C-502 枝、随 1223-3 落）已把 fixture 改 edit d from p，338 基线内；点名条 20261224_014302_55436_r0a1 在 f6789b1f82 上 PASS；无改动、无期望变化
## 2026-12-24T02:14+08:00 关卡 C-1216-494（4eb47f9c99）：落 1223-2 4eb47f9c99；loop_gradient.mixed_loop_answer_gradient plan 加 prl 后端，338 表无该行（绿），期望 12.0/9.0 在；按 done 关
## 2026-12-24T02:14+08:00 关卡 C-1216-496（b27d6121ec）：落 1223-2 b27d6121ec；rules.action_wait_inherited 在 rules_actions.plan 且不在 338 红表，wait_pair 新例在；按 done 关
## 2026-12-24T02:20+08:00 关卡 C-1216-493（57fecfd299）：只读归类交回：338 表 156 行全有因/归属（明细 D:\Temp\c1216-493\report338.md）；C-506/C-467 各扣 0；C-1184 11 行改挂 C-1455；C-363/C-151 4 行开 C-524；C-506 不补 transforms；无新增建议卡
## 2026-12-24T02:49+08:00 关卡 C-1216-523（b58c8c9c9f）：只读归类交回：37 = 4 跨平台（归 C-1224-2）+ 33 Windows-only 归 11 类，逐类开 C-1216-526..536（N2→527 引 C-1216-312、N10→535 引 C-1216-308、N1→526 与 C-1216-300 互引）；无只记账产品红；明细 D:\Temp\c1216-523\report523.md
## 2026-12-24T04:40+08:00 关卡 C-1216-519（D-1224-25③，决策者看过无问题）
## 2026-12-24T13:20+08:00 关卡 C-1216-555（84436e9b09）：落 1224-16（pin 84436e9b09，落点 df2e8cdd10）：MacroEvaluator::executeGraph 加 if (frameHasFaults(*frame)) return NullSlot（不碰 Frame::get）；目标 debug PASS run 20261224_100354_19732_4w20；changed Release run 20261224_095342_30824_gpo5 8 红全在 341 表 new=0；AST/guards/traces 齐。附注：修后全跑两目录未重跑、全跑为修前基 6faf（交回明示）
## 2026-12-24T13:20+08:00 关卡 C-1216-538（2cefd0f1bf）：落 1224-16（pin 2cefd0f1bf）：state::set 只写保留、句柄 uses var 先读再写（规则 29 只恢复 source.declared_resources 的 rmw/touch）；目标 9/9 run 20261224_094600_52544_siqb；GIR N0C→N0E ORDER、N0E→N10 SYNC（run 20261224_094707_51808_j475）；changed run 20261224_094803_44768_i9gh 5308=3375/18/1915 18 红全在 341 表 new=0；AST 6252 0 stale；guards 0；traces 2/2/0
## 2026-12-24T13:20+08:00 关卡 C-1216-539（77e4d4e95d）：落 1224-12（pin 77e4d4e95d，合并 bc37444076）：三例逐例内联指令 default/count 数不变（fannkuch 44/10、merge_sort 23/0、state_in_place 55/18）；changed run 20261224_061408_4944_qo36 5 红全在 340 表 new=0；AST run exit 0；guards/traces 齐
## 2026-12-24T13:20+08:00 关卡 C-1216-553（e1e027f3ed）：落 1224-12（pin f6f8d87a0e，合并 bc37444076）：target 5/5 run 20261224_063007_60256_350g；changed run 20261224_063518_34344_nrwk 357=221/0/136 new=0；AST 6245 0 stale；guards 0、traces 0；prl 只断最低故障与 round 0 started
## 2026-12-24T14:41+08:00 关卡 C-1216-511（4976788891）：C-1216-511 已落：lane-frontend-typing e1e027f3ed 随批 35a9ada3ae0b 并于 4976788891；runtime.exit_type 19/19 PASS；ExitTypeMismatch/GraphExitTypeMismatch 引用 0（仅 registry 退役注释）；对 337 表 changed 87/87 表内、new=0；2026-12-24 14:40 核对已落补关账（14:35 曾误派 lane-p6-audit，查实即停）
## 2026-12-24T14:57+08:00 关卡 C-1216-543（fb2316dbe7）：C-1216-543 定因在基内已修：fb2316dbe7（Order ready chains by plan number, moving only a second call's preparation，src/stdlib/std/exec/plan_regions.cpp +107/−23，随 73b4d0d27e 后的收尾 b612937a3d，现尖含）；目标 4 条 4/4（run 20261224_145121_26096_cjd2）、tools.debugger 18/18 reds 0（run 20261224_144037_33584_bhph）；对 340 表 debugger 2 行 fixed=2/new=0；0 笔枝、无源码/期望改动
## 2026-12-24T16:27+08:00 关卡 C-1216-592（0c3687ec92）：4 条在基 0c3687ec92 全绿（C-559 63118d3275 行为 + 期望 b3a195ad75 同枝落基）；目标 run 20261224_161037_55112_6d2y 4/4、反例 2/2、AST 0 stale、guards/traces 0；0 笔枝。
## 2026-12-24T16:38+08:00 关卡 C-1216-570（34fa7f5307）：34fa7f5307；changed 20261224_135619_58392_7d7d 101 红对 343 表无主 new=0，8 新名全有卡；表绑定修后 table=1 read=1；4 条 held_function_values 随 345 放行/绿
## 2026-12-24T17:37+08:00 关卡 C-1216-527（45624b6dd4）：Windows 三条 PASS：function_constant 3.74s、recursive_captures 2.02s、console_file_whole_writes.prl 4.31s（win1224-c527）；selfchecks.child_cpu 4.54s（win1224-527b）；child-cpu.test 10 pass/2 skip(linux-only)/0 fail，>1MiB 用例绿；backlog C-1216-312 已补 child-cpu 句
## 2026-12-24T17:37+08:00 关卡 C-1216-530（9da78db980）：Windows debugger 18/18 PASS（index_lookup 1.50s、dap_stepping 9.84s、dap_protocol 5.98s 等）；无 60s launch 超时、无 0xC06D007E（win1224-c530）
## 2026-12-24T17:37+08:00 关卡 C-1216-532（702dc2a645）：Windows 4/4 PASS：dup_protocol_is_refused 358ms、node_body_of_a_node_without_one_is_refused 842ms、no_value_return_is_not_zero 843ms、selfchecks.abort_signal 223ms；不再误报 SIGABRT（win1224-c532）
## 2026-12-24T17:38+08:00 关卡 C-1216-536（80114c42ce）：Windows SKIP 带因：static-check link map 只在 non-Apple UNIX 生成（win32 无 build/camel-staticcheck.map，探针同句）；Linux 宿主 20261224_093357_38824_3tbm 2/2 PASS 21.88s（win1224-c536）
## 2026-12-24T21:30+08:00 关卡 C-1216-533（f5f7a3b1ba）：快车道落 integration f5f7a3b1ba（21:35；merge C-533 枝 026370269e）；test-only 3 计划；不编整树
## 2026-12-24T23:28+08:00 关卡 C-1216-632（b3d41a7dae）：GPU 12 未录红+6 被拒归因交回；12 未录红=11 红+c2 超时；344/345 skip、首次红<=327/328；GpuScope 5 非收窄；开 C-635..647；3 recorded 例外原因不成立；无占卡条目
## 2026-12-24T23:28+08:00 关卡 C-1216-642（b3d41a7dae）：并入 C-649（设备范围主机侧运算判据，D-1224-159 四）
## 2026-12-24T23:28+08:00 关卡 C-1216-643（b3d41a7dae）：并入 C-649（D-1224-159 四）
## 2026-12-24T23:28+08:00 关卡 C-1216-644（b3d41a7dae）：并入 C-649（D-1224-159 四）
## 2026-12-25T00:57+08:00 关卡 C-1216-635（82ab8f72f1）：快车道落 82ab8f72f1（fc21c71b7f）：三处位置期望 13/10/8 行；三例 PASS；-Changed 296/175/9 对 347 NEW=0；guards/AST/traces 0；规则 29 单列
## 2026-12-25T00:57+08:00 关卡 C-1216-636（82ab8f72f1）：快车道落 82ab8f72f1：`q` 改为真被用（x*f32(q)）+AST golden；改前必红（基 3417 原 expect exit1+division by zero、实际 exit0/stdout []，DCE 删了未用除法）；300/600 按 D-1225-9 二免；-Changed NEW=0
## 2026-12-25T00:57+08:00 关卡 C-1216-646（82ab8f72f1）：快车道落 82ab8f72f1：gelu/layer_norm 两行例外删；softmax 行改真实原因 GpuScopeNoDeviceProgram；marker 改 tiles:exec_block（规则 29 5 条）；C-646 gate 由 seat-2 在落尖做 promote 形单计划读数
## 2026-12-25T00:57+08:00 关卡 C-1216-647（82ab8f72f1）：快车道落 82ab8f72f1：c2 子进程超时 90→180s、两 entry 180000→360000ms（预算非期望）；8 宽 PASS 119.47s、单跑 91.50s；300 次按 D-166 免；16 宽留下一趟晋级
## 2026-12-25T01:08+08:00 关卡 C-1216-661（bcd9bc5b7d）：快车道落 bcd9bc5b7d（01:07，test-only 1 文件）：gpu_scope.host_effect_synchronises 补 build=[profile]+desc；Release 点名读数为 [SKIP] build 理由 build=[profile]、RUN_EXIT=0；规则 29 两条依据（profile.cpp:538-560、test-plans.md 415-451/457-498）；gates 3/4/11 绿、AST 0 .cml
## 2026-12-25T01:16+08:00 关卡 C-1216-602（422dcda0d2）：1224-29 落 422dcda0d2：lane/C-1216-602-map-matching @17c87b6725（数组字面量位置与集合转换归类；fuzz 计数随 gc 矩阵）；perf.mm.gc_collections 6 + perf.collections_fuzz 4 目标正绿；交回读数 new=0
## 2026-12-25T02:51+08:00 关卡 C-1216-640（825288adcb）：adam_three_rounds_cuda: model fetched once at the end, no per-round Model/int[1] residency; -Changed NEW=0; rule 29/30; guards/AST/traces
## 2026-12-25T02:51+08:00 关卡 C-1216-645（825288adcb）：async_native_submissions: CUDA illegal address root cause fixed, case green and stable on repeats; -Changed NEW=0; rule 30; guards/AST/traces
## 2026-12-25T02:59+08:00 关卡 C-1216-678（89823fe355）：5 reds fixed test-only with ->last / model: Mlp (rule 29: principles log 966/968 + language ref 6.8.6); target 12/12 profile; -Changed fast 120 pass/0 fail/NEW=0; AST 4 lines; guards/traces 0; rule 30 n/a
## 2026-12-25T05:56+08:00 关卡 C-1216-526（9904bbe339）：done met on base: 57b423b38ae merged at 9904bbe339 (Windows /STACK 192MiB, stackReserve 180MiB reserved/12MiB usable); Windows Release win1224-c526-tool2 8/8 + python2 2/2 PASS; Linux 9/9 run 055240_57200_tcsa (1000/448 unchanged); no new code
## 2026-12-25T06:07+08:00 关卡 C-1216-706（048ea56b75）：handback 7f13255bf5 landed 048ea56b7587: registry.verify_ops 869->[1-9][0-9]* matches (C-609 assertion sweep 113 checked, only this hardcoded); PASS 1/1 run 055945_36784_oq5y; AST/doc-links/guards/traces 0
## 2026-12-25T07:11+08:00 关卡 C-1216-702（b94d236723）：handback a4b3a23e2d landed b94d236723 (batch with C-699/C-664): graph_walk.h forEachRunTarget follows graph static refs; -Changed vs 349 NEW=0 (2332/909/7/1416), host_mirror 1/1 run 062015_57716_o082
## 2026-12-25T07:12+08:00 关卡 C-1216-639（b94d236723）：C-702 landed b94d236723: host_mirror 1/1 PASS run 062015_57716_o082; fork/write 0; -Changed vs 349 NEW=0 (2332/909/7/1416)
## 2026-12-25T08:46+08:00 关卡 C-1216-718（55fe397e10）：并入 C-641（D-1225-94 一）：不并 C-679/C-649、不做收集型循环下放；做法见 C-641；effect 体内打印那项留 C-679。
## 2026-12-25T12:46+08:00 关卡 C-1216-730（583b372cc3）：C-730：runsForItsEffect 收内核一处；两条目标绿；-Changed 对 355 表 NEW=0；dce.property 移快层；落 583b372cc3
## 2026-12-25T17:08+08:00 关卡 C-1216-724（1f61cb3fc5）：C-724：nonautodiff reds（循环状态头类型/collect 值语义；-Changed 对 357 表 NEW=0、58 红全在表；自有 11 条全绿；discrete_loop_state 属 C-685 缺口落 67 后转绿；规则 29 六条+放宽点名；规则 30）；落 68（1f61cb3fc5）
## 2026-12-25T19:07+08:00 关卡 C-1216-637（953714e561）：71 落 953714e56139（p2 d143fed152，7 文件 +92/-30）；对 357 NEW=0，对 358 仅 discrete_loop_state（C-753）；C-641 续。
## 2026-12-26T02:03+08:00 关卡 C-1216-537（a6b8a24d02）：导出从图认出数组收集；cc_backward_export.ort 不在晋级 357 红表
## 2026-12-26T02:03+08:00 关卡 C-1216-638（7e006d341f）：C-1216-702 落后该例转绿，不在晋级 357 红表
## 2026-12-26T02:03+08:00 关卡 C-1216-529（ad53593185）：三个 main 先初始化；余下一例由 C-1216-611 修，四例点名 4/4
## 2026-12-26T14:34+08:00 关卡 C-1216-641（970176f0a8）：落批 74（落点 970176f0a8，枝尖 74120b7d8e ancestor rc=0）；-Changed 对 357 表 NEW=0（125 计划、46 红在表内）、点名 4/4 PASS、guards/traces 0；D-1226-10 抽查出的收集槽终值缺陷由 C-1216-773 承接
## 2026-12-26T16:11+08:00 不做 C-1216-780：归 C-1216-563（决策者 D-1226-19）；卡表行改挂 563
## 2026-12-26T17:40+08:00 关卡 C-1216-770（d843d258c7）：修在批 79 落 d843d258c7；-Changed 对 360/361 表 NEW=0、20/20 绿
## 2026-12-26T18:04+08:00 关卡 C-1216-773（fd65add225）：批 80 落 fd65add225；两 gpu.tiles 新用例改前红后绿；-Changed 对 361 表 NEW=0
## 2026-12-26T20:45+08:00 关卡 C-1216-793（afa1470075）：批 84 落 afa147007590（777+657+793 同批，build 128.3 s）；793 换底 5026bf4a9e 后点名 5 条并行用例+inferred_resources 全绿；C-626 资源修饰词进足迹
## 2026-12-26T21:42+08:00 关卡 C-1216-719（cc38c5ab78）：onnx 导出保持状态形状（2de4814084）；-Changed NEW=0；慢点新用例 ort_loop_state_unknown_extent PASS；批 87 落 cc38c5ab78
## 2026-12-26T22:37+08:00 关卡 C-1216-800（0510d53b86）：旧红来源归因报告落地（internal/reports/2026-12-26-old-reds-source.cn.md + README）；快车道落 f14d028fc4（0510d53b86 祖先）；775 g2 同批落 f7121a766f
## 2026-12-27T01:13+08:00 关卡 C-1216-813（c3d78e9fbb）：慢层基红 3 条口径改法落 integration（c3d78e9fbb：485e518bac 3 文件 +32/−10）；三条点名及慢层读数均 pass（run 20261227_005600_61028_v6qc / 20261227_005743_42212_3a7q）；规则 29 三条旧→新+依据、③ 放宽已点名。
## 2026-12-27T01:30+08:00 关卡 C-1216-817（58a99b5fe3）：21 条归因交（17 已在册、3 新红钉 64e308afea6/100e8d6bcae/796 族、2 条 graph_facts 未钉另开 822 点名 run）；修线：import.audit→820（red-tests）、purity_declared→821（defects）、macro_opt→796/805/812-809；不另起整趟。
## 2026-12-27T01:48+08:00 关卡 C-1216-820（45ba21f9d8）：import.audit 转绿：计数 32/0/2/30→33/0/2/31（依据模块表 33 行含 import debug）、import-audit.mjs 同句 30/31、32/33；点名 PASS（run mvjm 1/1）；guards/traces/doc-links 0；快车道落 45ba21f9d8（2 文件 +3/−3，no compile）。
## 2026-12-27T02:15+08:00 关卡 C-1216-814（80c879defc）：test-only 1 文件 captured_writes.plan.toml +2/−1；点名 PASS run qykr（lambda_capture_ignored.reports_nothing 161.11 ms）；规则 29 一条（err === ''→err === '[]'，依据 main.cpp#JsonReports 与 55177905807，无放宽）；guards/traces 0；快车道落 80c879defcf8。
## 2026-12-27T03:43+08:00 关卡 C-1216-534（0d86d842b5）：534 无需新改：0975e776bc（12-24）已在尖（随 d96b78ffe1 落 859aef535a），Windows 实跑 native_from.mjs 11 条 ok/PASS（DOT 转义 Windows 路径、URI 不同仍红）；空枝已删；卡漏关，关。
## 2026-12-27T03:49+08:00 关卡 C-1216-528（ef41762677）：528 快车道落 ef41762677（seat-2 03:48；--no-build 判 no compile；p1 b3bd3e543d+p2 e7c79d56cd；is-ancestor rc=0；diff 1 文件 +6/−1 plain_entry_loads.mjs；guards/traces/moved 绿）：win32 非 MSVC 族去 -fPIC；Windows plain_entry_loads 修前 FAIL→PASS，rc19/debug 两条 PASS；POSIX argv 与 msvc 不变。528 关。
## 2026-12-27T03:52+08:00 关卡 C-1216-831（0c0adfb419）：831 快车道落 0c0adfb419（seat-2 03:52；--no-build 判 no compile；p1 508fc6779b + 批树 8be3f3f71455（含 720be6fb96）；is-ancestor rc=0；diff 1 文件 +16/−3 abi_version_refused.mjs；1 拒 1 并；guards/traces/moved 绿）：win32 去 -fPIC + stub 两个函数 __declspec(dllexport)；Windows 修前 FAIL→修后两条 ok+PASS。831 关。
## 2026-12-27T04:01+08:00 关卡 C-1216-803（39e9207394）：803 只读结论（无枝、未改期望/未占槽）：capacity.perm_query_types 首红 2de80972b6（12-26 16:44，624 枝；经 2451ba3ebf 并入、cd715f1ad6 进 integration；361/362 尖不含→两趟绿；归 805 不归 796）；retype.float_to_int 首红 84d377a8b61（12-21 21:03；窗口 (ffc673bea5,84d377a8b61] 897 笔；机制由 806 037f196d61 定性为口径；361/362 祖先实跑已红）。读数原文/安装 sha 在交回。803 关。
## 2026-12-27T04:17+08:00 关卡 C-1216-535（ea6d2f29a2）：535 快车道落 ea6d2f29a2（seat-2 04:16；no compile；p1 0211f6efcc + 批树 88b2e4c9ac03→82061b37c2；is-ancestor rc=0；diff 2 文件 +47/−2 writings.plan.toml + 新 not-on-windows.mjs；2 拒 2 并；guards/traces/moved +1 绿）：原 Linux pin 加 not-on-windows；新增 Windows pin 568/936（实测）；Win Debug skip 写明未实测不 pin；MSVC ABI TupleType 72 vs 64 依据入 desc。535 关。
## 2026-12-27T04:21+08:00 关卡 C-1216-677（888a7af388）：677 只读交回（无枝、未重跑）：6 条 GPU 新红全是 348 起旧红（348 记录 gpu.reds 全在；349 gpu 记录空表=弱读数 187/26/1/160；350b 无此 6 条、nofallback 已红）；无一是超时；四条循环非同一根=3 条 C-641（tiles compiler.cpp:1085 拒纯 static For→无 device program）+1 条 C-637（loop_boundaries 流在值位置）；非 C-544。677 关。
## 2026-12-27T04:49+08:00 关卡 C-1216-822（576cd4bb9d）：822 只钉不改交回（无提交、树净）：last good 81cf60f0f3 / first bad ba66c1d068；src 差集 0ac06e59f63+ff77407d7f1 → 区间 [0ac..ff77]，候选 0ac（lane/C-1216-580-prl-jit，prl 线）；集成上红始 41a217b9d8（C-674 的 valid=1 期望）；good/bad 只差 9 行 controlRegions → 期望脆、非语义回归；拍归 580/prl 线定（重算 fact 或改期望）。822 关。
## 2026-12-27T06:01+08:00 关卡 C-1216-531（ec4161990e）：随 104 落 ec4161990e5b（is-ancestor 07584cc826 rc=0）；Windows tiles 4 条无 CUDA --devices cpu 转绿、无设备被点名、Linux 仍绿、未放宽断言。
## 2026-12-27T06:01+08:00 关卡 C-1216-806（ec4161990e）：随 104 落 ec4161990e5b（is-ancestor 640c9f6fb9 rc=0）；mm.retype counts_same 定性并落地（行为变/口径变按交回，规则 29 已列）。
## 2026-12-27T11:08+08:00 关卡 C-1216-649（b8f202a0f3）：649 随批落 b8f202a0f3fe（11:07:17；p1=4359dfb0394f、p2=71d4d2144fdd；649@e7b3ea0937 rc=0；23 文件 +1650/−55 含 859；builds 1 152.1 s；moved 9064→9066 +2；-Changed 380/260/1 NEW 0、点名 slow 51/10/1）。
## 2026-12-27T14:18+08:00 关卡 C-1216-872（75bb7ae438）：落地 75bb7ae43893：planValue 按 URI 名单手算改调算子主机内核；点名 slow 11/11；-Changed 362/242/1/119 NEW 0；规则 29 只增、30 一处；树净。
## 2026-12-27T16:26+08:00 关卡 C-1216-824（1ed1c16451）：826 钉位：两红都非 805；#1 区间 (89a7662d43,3847f6ac07]，#2 (12-04,e5a620e03c]；已开 899/900。读数在 history。
## 2026-12-27T17:15+08:00 关卡 C-1216-893（ce8e054870）：895 后新尖重跑 38 条：PASS 2、仍红 34（G1–G18）+2 条 load 边界；32 条文字与干净安装逐字同；报告 D:\Temp\c893-rerun；归因卡 905–913、边界 901。
## 2026-12-27T18:00+08:00 关卡 C-1216-901（e83e560a23）：减迭代不抬时限：ref_content_survives.cml 50000→1000 元素、期望 stdout 100000→2000 并重录 AST；点名 4 条 PASS，CPU 0.10–0.86 s、margin 5.8–50（原 18.7–20.2 s、0.25–0.27 全超时）。规则 29 单列、放宽无。
## 2026-12-27T18:01+08:00 关卡 C-1216-894（eba0ea50d1）：结论：非 GC 变慢（churn_fvm major_pause 17.4 s / 542 s≈3%，慢在解释器自建 180M 元素），是过期期望与超时。14 行全绿（run4/5/6）；规则 29 17 项全表、放宽两项点名、timeout 5 条带实测注脚；落 eba0ea50d1。
## 2026-12-27T19:29+08:00 关卡 C-1216-905（48b1bcb54d）：6205f6b0a3 落地 48b1bcb54da6（902+884+905 批）：七组旧期望/校验器/记录逐条归因并修；10 条点名 PASS；规则 29/30；guards/AST/traces；树净。
## 2026-12-27T19:34+08:00 关卡 C-1216-914（1a99acebd9）：44d55f1fcd 落 1a99acebd995（19:32:17，快车道；builds 0）：ref_boxes_are_counted tail 20000→1000、期望与 ast_hashes 随改；4 条全 PASS，CPU 380/335/332/112 ms，timeout 仍 20000；不重底不重跑（D-202）。
## 2026-12-27T22:36+08:00 关卡 C-1216-911（9d312df792）：落 9d312df79290；G15 修实现：装箱保留原错误位置（RuntimeFault::errorLocation_ 字段、__fail__ 单源、faultToExitError 取 fault.errorLocation）；四后端点名绿；规则 29 未改 golden；规则 30。367 新崩 limit.raised.option.nvm 另开 940 承接。
## 2026-12-27T23:47+08:00 关卡 C-1216-940（deab064116）：落 deab064116：落点 limits 全绿（limit.raised.option 四后端 4/4 PASS）；13 条 10 绿 3 红；帧 call 552/552/536/504、每层 call+run 2400→1632；4 红全既有；规则 29/30；guards 0；traces 0；树净。
## 2026-12-27T23:47+08:00 关卡 C-1216-899（e05a0cf2e3）：落 e05a0cf2e3dc；枝 41f2286e7370；二分钉 6e6eb7bcd43、三条点名绿（D-216 起只跑点名，未跑 74 条归每日慢层）。
## 2026-12-27T23:47+08:00 关卡 C-1216-907（e05a0cf2e3）：落 e05a0cf2e3dc；枝 ad600518f8f5；① 资源泛型函数值裸绑定持开实例（builder_expr/builder_generics +21/−2）、② 归 899、③ 早于 6e6e 已红随 899 收。
## 2026-12-27T23:47+08:00 关卡 C-1216-913（e05a0cf2e3）：落 e05a0cf2e3dc；枝 0f9c4afd11c5；facts.cpp 戳修（+6/−4），wide 190.55→13.25 s、fanout >237→29.47 CPU，keepfn 留红归 936。
## 2026-12-28T00:06+08:00 关卡 C-1216-942（95cbe31ccd）：根因 899 draft_session.cpp collectCommitClosure（536d5ba2cd）两段（ruleGraphs+声明 subGraphs 入提交闭包）；临时撤 -23 行落 95cbe31ccd；四组 197/197（pass_word 2、6 SIGABRT、analysis 4、limits）；正式修 947。
## 2026-12-28T00:06+08:00 关卡 C-1216-943（95cbe31ccd）：根因同 942（specialize 数 2 同源：旧特化入闭包）；撤 536d5ba2cd 两段落点 95cbe31ccd 后 specialize_dim_name_grow.no_instance PASS（四组 197/197）；正式修 947。
## 2026-12-28T01:22+08:00 关卡 C-1216-918（696a4b8d3a）：落 696a4b8d3a4（918-3，含 918-2；批 d667eab4e41）：三段（loop plan 每轮不查事实库、execPlan 收参删兜底；第三段 scalarPorts/bodyGatePosition/loop_frame）；loopvar2 2M fvm 0.125→0.100（−20%）、jit −13%、prl −22%，未到 2× 按 D-226 停；数组期望按实际长度；余两件开 948；规则 29/30；guards/AST/traces；树净。
## 2026-12-28T01:22+08:00 关卡 C-1216-936（0e50cbae1a）：落 0e50cbae1a3（批 d667eab4e41）：keepfn 平方原因（ClosurePrograms::find 头扫、属主两问、全局 epoch）+ 批释放/named_ 行索引（3d3e252561+78705b47b1）；keepfn 点名 13.94 s 墙 PASS（30000 时限不动）；规则 29/30；guards/AST/traces；树净。
## 2026-12-28T02:57+08:00 关卡 C-1216-947（65d7d81123）：随批四落 65d7d8112392（枝 14e69f12af）；13 条与 limits 四后端绿、899 三条绿、-Changed 对 367 NEW 0
## 2026-12-28T05:05+08:00 关卡 C-1216-963（23fa7b0845）：批十落点 23fa7b0845：id→草稿表建起，同 id 第二份进入即断言
## 2026-12-28T05:12+08:00 关卡 C-1216-909（3c2f2016f4）：批十一落点 3c2f2016f43c：分派效应按 covers 单判，defun 29/30 只余 962
## 2026-12-28T07:44+08:00 关卡 C-1216-900（798ecf096c）：900 落地 798ecf096cb（批 900-pass-written，与 955 同批）
## 2026-12-28T07:44+08:00 关卡 C-1216-989（76cf91a11d）：989 落地 76cf91a11d9（撤 917 批，lane/C-1216-989-revert-917）
## 2026-12-28T08:53+08:00 关卡 C-1216-985（9b7835da27）：loop-branch 拒句墙：ArmLevel{stops,answered,joinType} 随层一份（删共享 armStopAnswers/branchAnswerType），OOB 改内部错点名；while_branch 引擎=库=fd；names loop_branch.nvm/.fvm 转绿；-Changed NEW 0；ASan 0；规则 29/30；guards/AST/traces；树净；批 F 落 9b7835da27c8
## 2026-12-28T10:33+08:00 关卡 C-1216-978（e6bfc09351）：批 H 落点 e6bfc0935105；nested_signature 无内部错、计数 3/6→2/5；-Changed 4773=4756/5/12 NEW 0；规则 29 四条
## 2026-12-28T11:40+08:00 关卡 C-1216-979（afc656fa7a）：批 I 落 afc656fa7a85（p1 9f2c741c9ff2 + p2 818db3c3d1b9；979 合并 818db3c3d1b9；pin 3afd591572d5 rc=0；979 枝 7 文件；-Changed 1002/986/14/2 NEW 0）
## 2026-12-28T13:17+08:00 关卡 C-1216-921（3f2a453df6）：exemplar 08 golden refreshed for the static-reference order and the install-root normalization; exemplar 08 run passes; landed 3f2a453df6
## 2026-12-28T13:38+08:00 关卡 C-1216-906（5db5b98b87）：the zero leaf state expectation now names the state's own type; the behavior cases and the changed reading are green; landed 5db5b98b87
## 2026-12-28T18:51+08:00 关卡 C-1216-1037（7e859357a8）：slow-only GPU 计划期望按 649 修正（desc/expect/verify，规则 29 账）；真 fallback 例保留并 PASS；named run 2/2；-Changed 非读数；AST 未录；快车道落
## 2026-12-28T18:52+08:00 关卡 C-1216-1036（43423793fd）：旧红已被 1018 的 738f16231e（S 批 43423793fd 落）带绿；named run gpu.tiles/returned_loss_pullback PASS（41/1/0/40）；无需改动、无枝提交；AST 未录
## 2026-12-28T19:35+08:00 关卡 C-1216-1039（53c08095ae）：交回落 53c08095ae0（快车道 no compile；scripts/vjp-parity-exemptions.tsv +8；is-ancestor rc=0）；vjp-parity --strict PASS、check-vjp-parity 6/6 PASS；慢层点名 PASS；-Changed NEW 0 vs 376；merge-batch exit 8 仅宿主镜像未推进（ssh 断），下次 run 带前。
## 2026-12-28T20:19+08:00 关卡 C-1216-910（e8d70cbbfb）：G13/G14 jgir：期望依据修正（非改判据/未放宽）——loop_body 属 prelude::collect、图序 first-use；jgir 全文档计数→counted 图内、exec_pred 两段对调（规则 29 两条）；修前 3 红→3/3 PASS；-Changed NEW 0 vs 377；快车道落 e8d70cbbfbf2（2 文件 +23/−14、no compile）。
## 2026-12-28T20:20+08:00 关卡 C-1216-910（落 e8d70cbbfb）；908 派 lane-reds-448
## 2026-12-28T22:12+08:00 关卡 C-1216-1038（0182b71327）：0182 批合入；cuBLAS 日志乱码名文件修因见 red-tests history。
## 2026-12-28T23:53+08:00 关卡 C-1216-912（3c868ff1af）：批 3 落 3c868ff1afe；debugger 融合组从 GraphView 补节点索引；30/30 过；-Changed 本枝新红 0（除已卡/基红）。
## 2026-12-28T23:53+08:00 关卡 C-1216-922（3c868ff1af）：批 3 落 3c868ff1afe；agree_with_fvm 181 same（含 box 指名与 var 结果包、5 例按规则 29 改写）；-Changed NEW 0。
## 2026-12-29T00:51+08:00 关卡 C-1216-1067（073b21673f）：落 073b21673f（lane/C-1216-1067-std-cpp-try-fault）：C++ try 块跨故障边界的调用改走 rt::attempt；tagged 与 fail_program 两例 agree_with_fvm 转 same；-Changed 无新红；AST/traces/guards 见 history。
## 2026-12-29T04:19+08:00 关卡 C-1216-1080（f1798b2958）：19 条 @example 16 绿（改 15 + prelude:1344 随 1073/1074 同绿；1331-1333 试编也绿）；剩 3 红 rewrite.cml:276/292/306 全等 1086 → 归 1114；gate-static 12/13（唯红 #7=这 3 条）；枝合入 f1798b2958a。
## 2026-12-29T05:13+08:00 关卡 C-1216-1082（ed76295d4b）：批 11 落 ed76295d4b（含 1066 ce5814caf5）；R3′ 点名 11 条全绿；-Changed（基 ccafcffc2d，fast 3775）3775/3761/3/11，NEW 0 对 380，3 红皆旧；规则 29 单列；转 1117→1090。
## 2026-12-29T05:13+08:00 关卡 C-1216-1066（ed76295d4b）：批 11 落 ed76295d4b；ce5814caf5 在 1082 枝内（9517354f33）；读数随 1082 条（-Changed NEW 0 对 380，3 红皆旧）；规则 29 计数说明见 red-tests/history 04:37 条。
## 2026-12-29T05:23+08:00 关卡 C-1216-1117（1b29108012）：批 12 落 1b291080128e；-Changed run 20261229_045834_33924_qkc2 74/71/0/3，NEW 0 对 380；点名 agree_with_fvm 253.59 s PASS、frontend.ast_record_changed PASS；AST 6523 行 0/0；expect.txt 462→470、field_name_missing.cml 删+11 行理由、cpp.plan 192→191；转 1090。
## 2026-12-29T05:23+08:00 关卡 C-1216-679（1b29108012）：批 12 落 1b291080128e（ast_hashes 行在、无生成物冲突；moved-entries +3）；-Changed run 20261229_050113_57348_yvwh 365/245/1/119，NEW 0 对 383，唯一红=383 表旧 placement_without_a_device；新 3 条+jgir 1 条 PASS；开 1119。
## 2026-12-29T06:45+08:00 关卡 C-1216-1119（5de0d0325b）：注释与 GIR/设计一致、无同类残留；编过+便宜检查（guards/AST/traces/doc-links）；落点 5de0d0325bfe（批 15）；枝已删。
## 2026-12-29T06:47+08:00 关卡 C-1216-1122（c3b96aff46）：moved-entries 派生行补上（refuses_a_stream_type→stream_value_translates，同 case、含 why）；check-moved-entries 对 ce5814caf5^..落点 moved 1、自测绿；落点 c3b96aff4677（快车道批 16）；枝已删。
## 2026-12-29T17:46+08:00 关卡 C-1216-1139（c8b02d07bb）：只读数、0 提交：3 非超时仍红——calls_remain direct_calls=82（非 1134；边界 9052..935，候选 755fe0a631/300e313fb2）、stw 负载时序敏感（gave_up=2；12-27 load 54 过，今 load 103–145 红；候选 14ae80b223 等）、compile_bench 7 行（主因 4ac31c1e63＋chain-3 候选）；4 超时首趟 CPU 对 12-27 均未到 2×（仅 case_study 次趟 7.61×，-t 4 负载；import.audit 两类无 CPU 读数），不按退化开卡、待静主机复核。读数两趟 20261229_170843_39968_ixs1 / 20261229_171833_34836_n8o1。
## 2026-12-29T19:29+08:00 关卡 C-1216-1140（8f6e2249a1）：快车道落 8f6e2249a1（lane/C-1216-1140-hotspot-benchmark-syntax @519e84172f，第二父 e9b9b097e4aa，no compile, 0 builds）
## 2026-12-29T19:29+08:00 关卡 C-1216-1148（8f6e2249a1）：快车道落 8f6e2249a1（lane/C-1216-1148-clock-units @6478b2f0c9，同批 1140；no compile）
## 2026-12-29T19:36+08:00 关卡 C-1216-1143（8f6e2249a1）：1143 本笔随批 28 落；残件（1140 hotspot、1148 时钟单位）经快车道落 8f6e2249a1
## 2026-12-29T22:47+08:00 关卡 C-1216-1114（b280f29c10）：落 b280f29c101c（批 32；397 读数 0 新红 0 新崩）；6.1 默认值补齐普通与 with 同一条、rewrite 三例四后端绿、无默认值点名拒绝等各一例；规则 29/30。
## 2026-12-29T23:32+08:00 关卡 C-1216-1147（22c86bd8cb）：快车道落 22c86bd8cb（与 1136，no compile）：bench 固定冷跑（--no-cache、报告/自检 cache: off）、generic.plan calls_remain 放宽点名（direct_calls 100→50 + growth_budget 4096 达界 stderr 断言）、process_state 两臂按次数（--gc-stress safepoint=1）；读数：终读 4/4、stw 两臂 PASS、AST 0、-Changed [NEW] 0 against 396。

## 2026-12-30T01:06+08:00 C-1216-1164 交回（lane-p6-audit；枝 ab18d94961，底 677eb74c18）
- 2 笔（c4f89c2bad exec 直接前驱判＋absorbMarksFrom、ab18d94961 tests 新例/两条目/ast_hashes 一行），8 文件 +231/−26，树净（本笔只加 history；internal/ 不进 AST 语料也不编译），merge-tree 对 677eb74c18 无冲突（tree 65780a501a）。
- 归因：不是编译、不是时限。fault 后每条后续指令的 gate 都问 fault_propagation.h 的 nodeBlockedByFaultFrom，它沿 executionPredecessorsOf 无 visited/memo 递归、每节点分配一个 vector；训练图里 loop 读的 trained 是 40 层「一分二再合一」共享前驱 DAG，路径数指数 → 单线程 60 s CPU 在负载下成 160–195 s 墙。blame 017d465441（12-18 首笔 fault 传播）、6b7c05c49d 扩；15aa0a5aa3/0de5ad737e 不碰它；两装（66e2deeb9f / b280f29c101c）的 fault_propagation.h、exec_plan.cpp、graph_runtime_support.cpp、src/core diff 空 → 批 32 四枝（1114 默认值、1087、1151、1108）解除。180 s 不抬：c2_training.py:32 SUBPROCESS_TIMEOUT=180 是测试侧（meta），只报不改。
- 修法（D-1229-183，按执行次序）：轮到某节点时其前驱都已定 → 只看直接前驱标记（有标记＝无值、跑过且无标记＝有值），不再往上走；只有自己不发指令的前驱（!nodeStepFactsOf(kind).isStep 的 Data/Port/Gate ∪ plan.elidedAt ∪ 不在 plan 的 ref；未取臂、Loop/Each 不穿；nvm fusion 组形状不动）才穿过去，带自己的 visited，查到被挡就把链打上标记。旧递归删净（fault_propagation.h 0 处 visited、无自递归；调用只有 nodeBlockedByFault(From)：fault_propagation.h:285、loop_frame.h:2109/2369、gotovm.cpp:1129/1187）。skipNodeIfBlocked 不删（无调用者，不属本卡），另记。
- absorbMarksFrom 一处：fault_state.h:78（只位或 marked_，faults 不动）；调用一处 handoff.cpp:1179，在 recordFrameFault 之前并进父帧（record 仍只记 winner 那条 fault、父帧原有标记保留、fault 选择不变）；只此一处加宽，marked 语义未动。
- 三处核对（D-1229-183 后报；收「一、二成立；三的 prl 拆轮缺口准补」）：
  一、穿过的集合：!isStep＝Data/Port/Gate（node_step.h:64-66,83-85,95）∪ plan.elidedAt 行（nodevm.cpp:2469-2471、compile.cpp:599-602）∪ 不在 plan 的 ref。依据：fvm/jit 对 Port/Gate/Data 不发指令（compile.cpp:826-833、1016-1020），gotovm.cpp:392 每条指令一个 gate；nvm 只跳过 Port 到 gate（nodevm.cpp:2478-2481），Data/Gate 到 :2541；macro 只跳过 Port（eval.cpp:1493-1500）；未取臂跳过不打标记（nodevm.cpp:946-955）、merge 读选中臂 wargs[brIndex]（:984-986）→ 不穿；nvm fusion 成员推迟不打标记（:2492-2500）、只 nvm 调 runFusionGroup（:2503）、尾 goto node_done 绕 :2541（既有、未动）→ 不穿；Loop/Each 在 fvm/jit 无指令（compile.cpp:1003-1014）但执行点显式打标记（loop_frame.h:2110-2115、1563-1567、2369-2373；gotovm.cpp:1129-1134、1185-1191）→ 不穿。
  二、无逐轮清标记：clearFaultState 只 frame.h:1128（FramePool::release）、frame.cpp:19-48（dtor/copyFaultStateFrom）、handoff.cpp:765（prl range child）；同帧多轮保留标记但任一标记即停（loop_frame.h:2110-2122、1563-1567；handoff.cpp:870-877）；穿过的标记只打真实被挡链；try 是独立被调激活（fault_isolation.h），捕获的 fault 不留帧标记。
  三、prl 拆轮缺口（已补）：range child 在 handoff.cpp:765 清标记，父帧原只从 winner 收 recordFrameFault（handoff.cpp:1176），父帧 gotovm.cpp:1185-1191 / loop_frame.h:2109 的循环节点检查看不到 child 的标记（旧传递式走法能桥过去、直接前驱规则不能）→ 补 absorbMarksFrom 在 record 前并进父帧；只此一处加宽。新例覆盖拆轮路径：ys 长循环 256 轮、-t 4（runEach：threads ≥ 2、无状态、rounds > 1），200 轮处在 range 帧内故障；父帧靠回传标记判 ys 无值（ys 行不印、另两行照印）。
- 判据 ①–④（点名 slow run 20261229_234711_67676_cxke，旧底 04a8f64c17＋同内容补丁，15/15 PASS，wall 29.4 s）：
  ① c2 收尾腿：c2_training_cpu_cuda 16.18 s（此前案例 169.44 s、尾腿 161.78 s）；单独同命令（新装、负载 126–169）blocked 腿墙 4.00/2.13 s（换底后终装 3.90/1.06 s），pass:std::nvm 0.203 s / 终装 0.047/0.016 s（旧 172.2/182.7 s），normal 腿 2.69/1.38 s rc=0；诊断不变（RuntimeDiag::IOError＋note <ckpt::save_tree>＋symbolic link or a reparse point，exit 1）。
  ② 新例 fault_independent_work（默认 60 s 期限）：nvm 236.25 ms、fvm 409.76 ms、jit 651.33 ms、prl 566.40 ms 全 PASS，故障不变（DivisionByZero 18:28，exit 1）；work_runs nvm/fvm/prl 272.80/253.46/290.15 ms PASS，stdout 恰两行 diamonds 77、loop 1099（ys 行不印）；jit 只报故障、stdout 空（旧装同此，故 stdout 只在三后端读）。旧装 66e2deeb9f 同例：大例 nvm/fvm/prl 25 s 超时 rc=124、jit 0.27 s 过；小例（8 层、16/32 轮）四后端过、诊断 3:27。
  ③ 现有故障传播用例全绿：handoff slow 15 条全 PASS——fault_deep（nvm 1.02 s/fvm 595.66 ms/prl 796.69 ms）、fault_after_caught 五宽＋twenty_runs 10.37 s、fault_slow_earliest 三宽、fault_with_two_calls_out、fault_independent_effects 两态、新例两态。
  ④ 旧递归删净：fault_propagation.h 0 处 visited、无自递归、旧闭包遍历不再；调用点见上。
- 对表（换底后枝尖 ab18d94961，run 20261230_001620_3316_j52y，build 187.2 s、plan 258.4 s、jobs 8、负载 124–166）：-Changed fast total 1870 / pass 1842 / fail 3 / skip 25（build 跳 22），[NEW] 0 new red(s) against promotion 397（0 more owned by a standing card）；3 红全是 397 表旧红（runtime.graph_draft_ledger.never_rises、runtime.block_scheduler.the_block_answers_through_a_scheduler、runtime.block_identity.a_body_names_its_content，均 expected exit 0, got exit 1）；本条 -Changed 选 1870 条（改到后端 → 后端全展开；本地只列名 1275）。
- 规则 29：无旧期望/说明改动（无放宽）；新增 1 用例＋2 条目（四后端；三后端 stdout）＋ast_hashes 1 行（6566→6569：底带来 2 行＋本卡 1 行）。
- 规则 30：不适用（未动 src/compile）；同一件事一处：穿无指令只 nodeRunsNoInstruction、标记回传只 absorbMarksFrom。
- guards/AST/traces（同一 run）：ast-hashes exit 0（6569 行，6342 .cml＋227 probes，7.6 s）；gate-static exit 0（13/13 pass；guards 0 above baseline/0 over cap；conformance 3/3；std includes 1813 文件）；process-traces report-only exit 1＝树内既有 1091 处（注释；0 在 commit message），本卡 2 笔 0 处（check-process-traces-commits：2 read、0 with traces）；doc-links exit 0（969/969 符号、4013 路径）。
- 旧/新计时（同一命令、同一份 train.cml、同装相邻两次；/usr/bin/time ＋ --time-phases；负载＝1 分钟均值 before→after）：
  旧 66e2deeb9f：blocked1 墙 173.16 s、user+sys 59.94 s、pass:std::nvm 172.196 s/59.595 s CPU、compile 0.455、tiles::compile 0.145（负载 98.50→92.76）；blocked2 墙 185.48 s、60.13 s、182.654 s/59.777 s、compile 1.652、tiles::compile 0.293（93.74→99.43）；normal1 2.29 s（std::nvm 0.075 s）、normal2 1.16 s（0.099 s），rc=0。
  新（旧底＋同内容补丁装）：blocked1 墙 4.00 s、0.38 s、std::nvm 0.203 s/0.017 s、compile 2.029、tiles::compile 0.989（126.83→126.52）；blocked2 墙 2.13 s、0.33 s、std::nvm <0.05 s、compile 1.860、tiles::compile 0.074（126.32→126.32）；normal1 2.69 s（0.274 s）、normal2 1.38 s（<0.05 s），rc=0。
  终装（枝尖 ab18d94961）：blocked1 墙 3.90 s、0.38 s、std::nvm 0.047 s/0.016 s、compile 3.524、tiles::compile 0.097（167.96→168.44）；blocked2 墙 1.06 s、0.29 s、std::nvm 0.016 s/0.013 s、compile 0.820、tiles::compile 0.041（168.44→168.44）；normal1 2.30 s、normal2 3.19 s，rc=0（负载 168）。变的是 pass:std::nvm（172/183 s → 0.20/0.05 s）；新装负载更高（126–169 对 92–102）仍快 40 倍以上；compile/tiles::compile/teardown 未变；两装诊断同文。

## 2026-12-30T02:32+08:00 关卡 C-1216-1164（a6f0622670）：修后 c2 收尾腿 16.18 s（原 169–196 s）：穿无指令只走 nodeRunsNoInstruction、标记回传只 absorbMarksFrom，回传/早退路径不再走旧递归；故障不变；-Changed 对表 NEW 0；批 38 落 a6f062267032。

## 2026-12-30T03:20+08:00 关卡 C-1216-1164（批 38 落 a6f062267032）
- c2_training_cpu_cuda 收尾 CPU 拒绝腿：修后 16.18 s（原 169.44 s；b280 装 191.59 s）；单独同命令 blocked 腿墙 4.00/2.13 s、终装 3.90/1.06 s；故障不变、pass:std::nvm 0.047 s；旧递归删净（fault_propagation.h 0 处 visited）；-Changed 对表 NEW 0；批 38 落 `a6f062267032`。

## 2026-12-30T03:36+08:00 1150 交回（换底到含批 38 的尖，按 D-1230-24 未重量）→ 排批 40（1151+1150）
- 枝 `lane/C-1216-1150-loop-upload-hoist` @ `b44cd8c129`，底 `1311b6b727`（含批 38 `a6f0622670` 及之后的 `4eca2dd542…1311b6b727`，本批是 03:30 尖；其后 `1311b6b727` 是 fsh-dev 合并、`4c9bcfe2ea` 是我 docs）；1 笔 6 文件 +248；树净；range-diff `4eca2dd542..06d16bbdaf` vs `1311b6b727..b44cd8c129` = `=`（也 vs `dcab599f78..3f9bc7979b` = `=`）；merge-tree 对底 exit 0、树=HEAD 树 `ce4af16cb9…`。
- **批 38 后未重量**（D-1230-24）：代码只改 `src/stdlib/tiles/src/region_outline.cpp` 的 `uploadControl` +19；批 38 动 `loop_frame.h`/`fault_propagation.h`/`const_eval*`/`gotovm.cpp`/`src/compile/…`（不同文件、不同段）；落后 60 笔（<100）；merge-tree 无冲突 → 不触发。**读数树/底**：`3f9bc7979b` 底 `dcab599f78`。
- **② -Changed**（`-Build release -Changed -ChangedBase origin/integration -Tier fast -Backends all -Check diagnostics-catalog,diagnostic-ownership,ast-hashes,process-traces`，run `20261230_012545_58580_iz54`）：6 changed file → 9 plans；`[tier] fast: 12 plan file(s), 251 declared test entries, 272 started`；`[SUMMARY] total: 272, pass: 268, fail: 1, skip: 3`；`[NEW] 0 new red(s) against promotion 397, 0 more owned by a standing card`；唯一红 `modules.tiles :: gpu_scope.placement_without_a_device`（底红，TILES_PLACEMENT）；provenance tip `3f9bc7979b…`；TREE_STATE clean 两次；checks 5 run/0 failed/2 report-only 底态（process-traces 1、diagnostic-ownership 1）；`check-process-traces-commits: 1 commit(s) … 0 trace(s)`。
- **③ 3 条点名**（`-NoBuild -Plan test/plans/feat/modules/tiles.plan.toml -Entry 'placement.loop_invariant_upload_is_raised_to_the_loop,gpu_scope.loop_body_and_arms_are_cut_as_segments,gpu_scope.loop_body_and_arms_are_segments'`，run `20261230_021232_45476_we8k`）：三 PASS；`total 40, pass 3, fail 0, skip 37`；provenance tip `3f9bc7979b…`；TREE_STATE clean。
- **slow**（`-Build profile -Tier slow -Plan test/plans/gpu/tiles_transfer.plan.toml -Entry loop_invariant_upload_once -KeepOutput -FetchFile … -FromThisRun`，run `20261230_022145_52728_ot7y`）：`[PASS] loop_invariant_upload_once 15.20 s`、`total 1, pass 1, fail 0`；取回 stdout `repeated=[{kernels 1, transfers 3, to_device 24, to_host 12}, {2,3,24,12}, {3,3,24,12}]`、`arm_off={0,0,0,0}`、`arm_on=[{1,3,24,12},{2,4,36,12}]`（作记录，含批 38 之前）。
- 旧底 `66e2deeb9f` 的读（6205/6159/23/22、`[NEW] 0 against 392`、g2n8/g2n10 红留 g2r1、hotspot 三档、三次 slow PASS）沿用（无代码改动，D-150 不触发）。规则 29 只加新期望、0 放宽；规则 30 一处（`uploadControl` 3 行循环 + 既有 `parentControl`/`controlOf`/`within`/`kind`）；guards/AST/traces 同上；树净；**卡已结**。
- **批 40 队列**：1150（`b44cd8c129`）＋ 1151（`151e37c3e7`）等批 39 落点后起；1150 车道下一步转 **1040 ① 读数**（D-1230-25：1180 不用它接）。

## 2026-12-30T04:21+08:00 关卡 C-1216-1150（ffdd73d363）：循环不变量上传提升到循环里一次（2 文件 +26/−9）；读数 292/292 不变；批 40 落 ffdd73d3634d。

## 2026-12-30T07:55+08:00 908 交回（G5 fold 重载匹配）；批 45＝1145＋908 起
- **908 交回**（lane-exec-unify）：枝 `lane/C-1216-908-fold-overload-match` @ `88c1d0e885`（底 `4082b61d6c`；2 笔 `99c50d118b` test pin＋`88c1d0e885` typecheck/gir；5 文件 +46/−6：`builder_generics.cpp` +14/−2、`overload_resolver.cpp` +14/−4、新用例 `range_fold_zero_length_initial.cml` +8、`overload_guard.plan.toml` +9、`ast_hashes.txt` +1；树净）。**修法（规则 30）**：带 `FoldItem<T>` 的 `with` 参数位实参类型已具体时先把 pattern 写明的变量（`f` 的 `acc: U`）`bindTypeVars` 绑上、只把类型函数留给 retry；checker `fitCall` `bindOne`（`overload_resolver.cpp:1502-1524`→`:1509-1524`）与 builder `instantiateForCallBinding` 第 1 步（`builder_generics.cpp:3671-3694`→`:3681-3695`）两处同一规则，旧整位跳过不绑的两条旧路删净；候选选择仍只在检查器；`overload_guard` 5/5 PASS。**判词**：匹配/绑定顺序错，非定型错（首红 `2de80972b6`，使能 `7088f223cbf`，`dd6a7dc7987` 不涉）。**读数**：before `2864`（tip `99c50d118b`）3/1/1、新 pin FAIL `NoMatchingFunction … (U = int[], T = int)`；after `48920`（tip `88c1d0e885`）3/2/0 全绿；全层 `57868`（`-Changed -ChangedBase 4082b61d6c -Tier fast -Backends all -Check all -ListKnown`，5 文件→33 plans→249 plan 文件/6286 例）：`total 6286, pass 6269, fail 5, skip 12`；5 红 5/5 在 401 表内（`transpose_loop_condition_reads_state`、`open_shape_loop_round_counts.nvm/.fvm`、`camel_inline.fs_copies_order`、`gpu_scope.placement_without_a_device`），`[NEW] 0`；checks 27 run/0 failed（3 条 report-only 树债）；AST exit 0；2 提交 0 traces。**规则 29**：新用例/plan 条目/ast 行原文＋依据（`prelude.cml:1552-1554`、`docs/reference/types.cn.md:205/198/183`、`design-principles.cn.md:286-299`）；原例 `tutorial.examples.05_map_order` 已删（`6d0d14c63f`）、未加回，新 pin 为同形 live 证据；无既有期望改动/放宽。**旧枝**：`lane/C-1216-908-g5-fold-overload@954aa4264b` 未落已删、patch-id 同 `a81be3292b51`、其第三笔 debugger 码未重放。**merge-tree 对 `eb37d71f90` rc=0 树 `94f6aa93c099`**；按 D-1230-34 不重读。**待办**：1176 的 `known_fail` 摘除等 1123 落点后再换底 1176 复测 pair。**批 45＝1145＋908** 已令 merge-seat-1 起（起前 fetch 届时尖），编译排 402 后按槽位。

## 2026-12-30T08:46+08:00 关卡 C-1216-908（529c62948b）：批 45 落 529c62948bbd（908 合 575afed50bb9；is-ancestor 88c1d0e88534 rc=0；moved-entries added 1 overload_guard.range_fold_zero_length_initial）。

## 2026-12-30T08:47+08:00 批 45 落 529c62948bbd；908 关
- 908（`lane/C-1216-908-fold-overload-match` @ `575afed50bb9`，base `eb37d71f905b`，合 88c1d0e88534）随批 45 落 `529c62948bbd`（`is-ancestor 88c1d0e88534` rc=0）；moved-entries：added 1 `compile.overload_guard/overload_guard.range_fold_zero_length_initial`、removed 0、moved 0；树净。卡 C-1216-908 关。

## 2026-12-31T17:50+08:00 **D-140 新规：相对当前 develop 新出现的红不入卡表（不论有无卡）；卡表只登记 develop 上本有红**
- 44f539184de 为 16 条 0c485 底新红写的认领行（4 例 16 行：blocks→1342、callback→1343、unwrap→1344）整文件撤：撤表单笔 `92b57081a6`，落 `9ad20156fe`；不写 `# blocks` 行；16 条由 428（钉 `65818f32aa`，不带 `--publish`）作为新红列全；修完起 429 发布。
- 16 条均自 0c485 起、427 表无、无 1279 的 0c485 确认 run 38124 恰 16；归属：1342 原 1330 车道（改用例）、1343 1340 车道（最急、同笔先于两处）、1344 1339 车道（先 9bf）。1279 批读数 6527/6490/25（9 表内 + 16 底红）；1338 4a503 读数 21=16 底红+5 旧已知、NEW 0。
- 427 表无这 16；428 的 new 列表=16 + 任何其它新红；D-139 三张卡优先于别的构建。

## 2026-12-31T17:45+08:00 **D-1231-145 规矩：取消/未跑完的运行，已出的红也要在交回里单列**
- 决策者定：运行被取消或没跑完（`-Cancel`、超时截断、中途停），**已经出来的红也要在交回里单列**，写明“未跑完”（红名/读数、停在哪一步）；合并位编批前看到“有取消的运行、没列已出的红”就退回；只靠交回文字，不加检查工具。已写入 `internal/work/README.md` 并发各车道与两个合并位；已回执 D-145。1330 车道的答复（选中且开跑、取消前已出 12 条红未在交回里报）被确认选测没问题，问题只在取消后未单列已出红。
- D-145 另：P184 头文件牵连第二段归空出的 lane-stream-s3-fuse（卡 C-1216-1347，已起枝 `lane/C-1216-1347-header-includes-2`）；1346 等 1265 落点后随 1291 车道顺做；1341 由决策者子代理摸底、路线定了再派。

## 2026-12-31T17:44+08:00 **428 verdict: new red and new crash（32 新红=16 归属+16 新增；4 新 crash）**
- job `20261231-092035-65818f32`，钉 `65818f32aa`，无 `--publish`；11082/60/32/4；gpu 0；known 52；1/1 timeout 绿。A 16=1342/1343/1344；B 16=`compositions.grad_of_grad_quartic`(2)、`jvp_closure_call.tuple_closure_pair_same_signature`(4，同时 4 crash)、`lifted_member_call`(6)、`modules.autodiff_library_reverse autodiff.refuses_nested_grad`(4)。D-140：新红不进表；428 不发布；429 不能起；B+crash 待决策者定卡。

## 2026-12-31T18:40+08:00 D-1231-153：1279 平反；429 延迟到 grad_vmap_f 查出
- 决策者：三趟对照做得好，1281 平反，150/148 里撤它的话作废；改撤 1279（批十最前）。
- grad_vmap_f 四条：先对 428 的表（428 无即 1265/1317/批八/批九之一，按落点二分，只点名那一份）；查出哪笔前不起 429。
- 428 的 32 新红口径不变；1348 改归 1279 修（B16 复核后），不再按 1281 退。
