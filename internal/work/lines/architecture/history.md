> 2026-12-31 留存清理（internal 过行帽）：本文件 2026-12-30 前的条目正文已归档到 `Camel-Archive/internal/work/lines/architecture/history.md`（sha256 `8121a1ed83f2fa59e516c1cdc92fde77946cadb03947076c2d9cddf6c6536aa3`），逐字内容在提交 `7c3b5de1cb09a941be12c94ac9408416d5cf0a40` 及更早；本文件只保留 2026-12-30 起的条目，并在下面留下归档部分各关卡的标题行（`lines` 由标题行识别已关的卡），此后只追加。

## 2026-12-25T04:39+08:00 关卡 C-1216-686（6ffa2cc867）：main refused, collect compiled (runtime helper); FVM region_opens=2; profile point 2/2 PASS; -Changed 162/128/0/34 NEW=0; named 125/73/0/52; guards/AST/traces/doc-links 0; rule 29: stream.plan.toml expectations and description say main/count declined and collect is the compiled consumer; rule 30 no implementation change
## 2026-12-25T04:39+08:00 关卡 C-1216-687（6ffa2cc867）：pulls 5 = inner 2 + outer 3 (last learns end); region_opens 2 (two consumer constructs); profile point 2/2 PASS; -Changed NEW=0; guards/AST/traces 0; rule 29 verified and stated; rule 30 no implementation change
## 2026-12-25T05:13+08:00 关卡 C-1216-676（c1c58870fa）：keep the mirror set: lane-fact-layer C-639 probe shows shareHostCaptureReads triggers (closure graph 852), not zero runs; D-1225-62 二 closed on evidence
## 2026-12-25T05:21+08:00 关卡 C-1216-690（03a4b9a44f）：handback b6430b66f8: fixture edit d from p (1 file); profile 1/1 PASS at 042658_656_kxeq; -Changed 8/8 NEW=0; rulesets+smoke 125/125; guards/traces/doc-links 0; rule 29 no expectation change; rule 30 n/a
## 2026-12-25T05:29+08:00 关卡 C-1216-691（1bc7e3c08d）：handback 5efbc20c7d: 1 plan toml +8/-2 (explicit rewrite::extract after opt::cse); profile 2/2 PASS; -Changed 2 skip 0 fail; profile -Changed 2/2; rulesets+smoke 125/125; guards/AST/traces/doc-links 0; rule 29 no expectation change; rule 30 single extract source; C-704 opened from its observation
## 2026-12-25T06:42+08:00 关卡 C-1216-569（5f9808ad24）：handback 97057f3d20 landed 5f9808ad24 (merge a6db7cb464, 3 files +219/-176): -Changed vs 349 NEW=0, named 51/33/0/18, compile 139/139, rules 29 none / 30 one reach table; build 408.2s
## 2026-12-25T13:46+08:00 关卡 C-1216-737（c506b0560c）：duplicate-concepts 报告与 reports/README 落 integration（C-1216-737）
## 2026-12-26T17:40+08:00 关卡 C-1216-572（d843d258c7）：段一/段二/段三落 d843d258c7（批 79）
## 2026-12-26T23:17+08:00 关卡 C-1216-788（34d869ba18）：1.8/1.9/1.10 三处第二份收口；批 88 落 integration（788 的合并提交 34d869ba18）。
## 2026-12-27T07:41+08:00 关卡 C-1216-839（e98cf973eb）：随 106 落 e98cf973eb；-Changed 基 76e9feea（run 6652）NEW 0：28 红 27 在 363 表 + refuses_nested_grad 归 852；AST 6412/0 stale、guards 0、traces 0、TREE clean；新卡 C-1216-854 接着补循环走流。
## 2026-12-27T10:22+08:00 关卡 C-1216-838（aabd82b30b）：838 随批落 aabd82b30b59（10:20:13；p1=67f7ea548f26、p2=b54afc17f494；838@93fc8dfe31 rc=0；6 文件 +682/−179；builds 1 502.8 s；moved 9060→9060；③ 0/0 覆 10,336/1,449；④ 0.999994）；863 续补。
## 2026-12-27T11:33+08:00 关卡 C-1216-854（e8b9eee7f1）：854 随 864+854 批落 e8b9eee7f175（11:30:02；p2=e6e860bad35f、11 文件 +303/−49；builds 1 680.5 s；moved +3 条 loop_over_*；-Changed 6629/6578/27/24 NEW 0；三例绿 50/50）。
## 2026-12-27T13:12+08:00 关卡 C-1216-879（d394f0a7ed）：879 只读清单交回决策者（13 项两份实现/推导、旧十项五消一在消、869 自查一条、六条另开卡建议），未落仓库未改代码；枝 lane/C-1216-879-dual-implementations 停在 77a7083f33。
## 2026-12-27T13:28+08:00 关卡 C-1216-869（4be24dde26）：869 落 4be24dde26bd（13:28:00；869@489bb0e9f90d、863@37445141a154；27 文件 +699/−580；compile 17/26、builds 1 552.6 s；moved +1 −0 0；-Changed NEW 0、定向 38/38；规则 29 无放宽、30 一处 loopFormEffect）。
## 2026-12-27T13:29+08:00 关卡 C-1216-863（4be24dde26）：863 落 4be24dde26bd（13:28:00；换底到 f5b05894b9；11 文件 +359/−464、src 净 −112；-Changed 7246: 7186/33/27、NEW 0；定向 38/38；merge-tree rc 0；规则 29 六条含两收紧、30）。
## 2026-12-27T17:04+08:00 关卡 C-1216-888（cb6d28b43c）：图边枚举统一：Program::graphEdges 取代 ruleGraphs、5 处读改；3 文件 +195/−197；-Changed 1350/1337/5，NEW 0（5 红既存）；guards/traces 0；moved 0/0/0；落 cb6d28b43c9e。
## 2026-12-27T19:30+08:00 关卡 C-1216-887（eb05bfba86）：39cf6ec980 落 eb05bfba8694（19:26:58，builds 339.6 s，28 文件 +888/−2186）：点名 7/7 PASS；-Changed NEW 0（35 红全 365 表）；fresh plan-fields/process-traces 未取（如实记）；规则 29/30；guards/AST/traces；树净。
## 2026-12-27T23:47+08:00 关卡 C-1216-926（e05a0cf2e3）：落 e05a0cf2e3dc；枝 2af5260ad57d；=== 由 prelude 声明、建图器无算子名字面量；参考页列算子声明归 929，builder.cpp→builder_expr.cpp 归 887/邻卡。

## 2026-12-30T13:25+08:00 1213 形状裁定（方案 A）＋开 1216（引擎缺口：声明式 unorder 所需面）
- lane-nvm-residual 只读量：三条件里「不会故障且已知终止」有（`loopFormEffect`/`core.arrangeable`）、「各轮不写」有（效应位）、「各轮互不冲突」**无**（无 `footprint`/`commute` 事实，只有 `sem::commute` 资源级）；LOOP→EACH 改写不存在，设计 `loops.cn.md:19,27-31` 写了 `rule unorder`；vmap 拒点在 `vmap.cpp` L1135/1141/1146/1153/1158 与 `reinterp_walk.cpp:1240-1242`（无 Each case）。
- 报卡点：声明式 `unorder` 规则现引擎写不出（无体形参 `body e(x:X)`、规则左右无区域模式、无 each 右值、`footprint`/`commute` 不能作 when 条件、无循环轮次执行账）→ 另开 **1216**（language）记引擎缺口。
- 裁定（方案 A）：`core.footprint` 新 fact（LOOP 一轮=LoopCond+LoopBody，EACH=EachCond+EachBody，PICK 各臂并，CALL/函数值取 callee，纯值空；收集状态/`$out` 是轮内局部不算共享资源）；`commute` 落 facts 查询 `commuteNodes`（口径只用 `sem::accessesConflict`/`sem::commute` 一处；`roundsConflict`/`roundsOverlap` 不动，对 LOOP 恒 false 记已知缺口）；Camel 面 `footprint(n)` 三布尔摘要＋`commute(a,b)`＋`terminates(n)`；改写落 `opt.cml` 的 `unorder_rounds`/`unorder_round` 遍＋kernel 原语 `graph:unorder`（`draft_unorder.cpp`、`EditKind::Unorder`），无 C++ 私有遍；vmap 的 LOOP 入口**先试同一改写**（同一判定一处实现，`opt::unorder` 遍是独立入口），满足者按 EACH 提升（Collect/Keep、空间不变、体提升），不满足走原三句；vmap 加 `case Each` 并新增点名拒绝（体/条件有效应、空间随行变、条件随行变）。最小例 4 满足 + 6 不满足；规则 29：`vmap_refuses_first_read` desc/注释单列、断言不变。
- 1216 卡（language）：do 165 / done 169；未派车道（无空位）。

## 2026-12-30T13:32+08:00 D-1230-68：1213 收窄；1216 扩为 0.3.0 引擎面（先只读盘点页）
- ① **1213 只做两样**：① 足迹、交换、已知终止三个内置事实（`facts.cn.md` §3 列的；图、检查器、Camel 面读同一份）；② vmap 遇 LOOP 用三事实判一次，满足的照 EACH 的提升走，不满足的保留原拒绝，新拒绝点名是哪个条件。vmap 不需要先把图改写一遍。**不做** kernel 原语 `graph:unorder`、不做 `opt::unorder` 遍。
- ② LOOP→EACH 改写＝`loops.cn.md` §2 的规则 `unorder`，**归 1216**，不先写 C++ 原语顶着。③ 1216 是 0.3.0 要的：体形参 `body e(x: X)`、规则两边能写 loop/each、`when` 里能写 `commute` 等事实；**先只读交一页**（parser/检查器/匹配/施加各缺什么、分几段、每段多大；`fuse`/`fuse_loops`/`unorder` 三例当验收；与任务池「多写法函数、多根与高阶模式」重叠处写明）。1213 交回后由 lane-nvm-residual 接 1216。④ 判据里"满足的改写成 EACH"移到 1216；1213 最小例只看 vmap。
- 1213 卡面改为 128/173 字；1216 改为 171/144 字。

## 2026-12-30T13:57+08:00 报点（06:00 UTC）
- **新卡 1217**（D-1230-70/71/72）：拆影响最广的头文件，`architecture.cn.md` §6，量具 `scripts/header-coupling.mjs`；**第一段两条边**：`core/error/diagnostics.h`→`messages/index.h` 切断、`runtime/program.h`→`runtime/env_table.h` 前向声明（热路径内联体不动、不加转发头）；**第二段**（program.h/graph.h/context.h/gir/builder.h）拆法由 DM 侧只读给出，车道只做第一段、按 DM 拆法施工。卡 1217 排未开工活最前（下一条空出车道即给，常驻到第二段完），1215 同列其后，均先于 1206/1211。
- **1216**（规则里写循环、when 写 commute）：只读清单由 DM 侧做，**暂不派车道**，等清单。
- **D-1230-73 接口要求（转 1213）**：足迹/交换/已知终止三事实按"一段区域"问（图 + 节点集合或区域），节点查询是其特例、一份实现；同轮新建引用不算两轮共享；vmap 判 LOOP 亦用区域级函数；已写节点级则转调。
- **1213**：形状裁 (b) 带批 EACH（`Lift<ArrayType<R>> = RowsOf<...>` 批在外；轮/空间不变、汇合按带批值放；空间/条件带批点名拒绝；`library.cn.md` §4 带批条件句不改）；机制已报备（`GCEachRef.reserved1` 标记 + `ExecLoop` + `loop_frame startEachValue/joinEachRound` + prl 顺序轮 + 发射/求导六处拒绝），同意，硬条件：普通 EACH 哈希/canonical GIR/字节码逐字节不变。
- 1213 五份点名读数 13:44 首趟路径错（已重跑 13:49）。

## 2026-12-30T18:00+08:00 报点（10:00 UTC）
- **1217 第一段交回**（lane-fact-layer）：`b53d7b3543`（因 `tail_loop.cpp` include 真冲突换底到 `81ea0928d1`，保留双侧三行；净 132 文件 +274/−113，5 头 + 127 .cpp）；`-Changed` 10590/10492/39/55、`[NEW] 0`（3 属 1210 卡）、ast 0、traces 旧债、guards 0/0；量具 TU：diagnostics.h 601→601、messages/index.h 601→**0**、semantic.h 604→**80**、env_table.h 377→**92**；探针按 D-1230-108 叫停（after-sem 338.1 s 596/82、after-both 32.4 s 93/2；before 未跑），重编文件数改离线依赖；进批 58。第二段五步只读清单已出（program.h 体→cpp、graph_manager/program_hold 拆出、context_fwd+executor、program.h 前向声明+源补 include、builder.h；步 4 碰 ~119 文件），等落点起 stage2。
- **1213**（lane-nvm-residual）：final2 build 1192 s，plan 配置红（负例缺 `${backend}`）已修 `7be23d94cd`；final3（-NoBuild）26/14/6/6；三类红：collect/keep 静态类型（改用例逐行 cast）、三负例被判通用 loop、footprint 用例；探针证正 `collect` LOOP 值为元组 `(f32[], f32[][])` → judge+lift 改 `bbd34c584f`（值类型元组按 access(loop,0) 取数组、体元组 fill 取 slot 0 append、外部效应判在足迹前），用例按 17:33 指示改；第 3 次构建起（-UpdateAstHashes）；交回进批 58。
- **1222**（lane-moved-witness）：甲0 ledger `--record` total=280/library=267/pass=191、baseline `8901b41010`；甲1 4 新例 16/16 四后端；`-Changed` **7 NEW** 全因 prelude 全局 `import autodiff`（module_cache_readback 3、modules.graph 2=实例名换序、install_diag 空程序加载 1、onnx fate 1）；默认 (B) 不改期望、交回带 7 NEW 待决策者裁；甲2 跨库/甲3 ONNX 不做。
- **1223**（lane-exec-unify）：run4 `-Changed -Backends all` 7330 例在跑（~18:15–18:25）；1 真新红 `modules.pass_not_found :: the_pass_list_is_one_set_in_one_order`（`std::cxx::opt` 入 pass 表 59→60）→ 改 golden 一行 + 点名 `pass_not_found` 绿（方案 a），并 grep 其余含 pass 词期望点名；`opt` 耗时报告 `D:\Temp\c1223-opt-time\REPORT.md`；AST 已录。
- **1235 开卡**（资源推断移进检查阶段，frontend-dedup，不派，前置 one-builder S5）。

## 2026-12-30T18:52+08:00 关卡 C-1216-1223（b7ae2cd2b2）：批 58 落点 b7ae2cd2b2（合并树 ce74cba9b3e6；pin 26d21b37ae）；is-ancestor rc=0

## 2026-12-30T19:55+08:00 补位（1221）
- **C-1216-1221（architecture）交 lane-kernel-tidy**：1209 stop-loss 停后空 1 槽；architecture 常驻线 3/4 已空 1 小时 37 分 → 先答 1209 三问（底 `fa388681ef` 上 6 个点名计划几红 / 41 NEW 是否全由 `51d14581e9` 引入 / ②+(2) 能否不依赖 51d1 单独成枝 NEW 0）再开 `lane/C-1216-1221-compile-path-s2`（从届时尖）、绑 C-1216-1221。卡面：合并重复编译路径 S2（`one-builder.cn.md`）：`resolveHostCall` 改 `inModule(resolveHostEntry)`、`buildLibrary`/`buildProgram` 合 `buildClosure`、`compileAsLibrary` 变薄壳；验收 python_binding、modules/definitions、compile/generics、compile/generic_instance_key、modules/install_diag 全过、旧入口 0、净 −120、`-Changed` NEW 0。
- 次序 1221→1236→1227→1220；1236（tools）待 lane-nvm-residual 交 1213 或 lane-fact-layer 交 1217 第二段后接。
- **构建次序（D-1230-134）**：1240→1219（已落）→1154→1230→其余。

## 2026-12-30T20:08+08:00 1221 开工 / 1227 交 lane-fact-layer
- **1217 第二段交回收下**（`e9b3eb5958`，底 9eda；读数见 defects history）；进批 60。lane-fact-layer 交回后接 **C-1216-1227（refcount-default）**：新枝 `lane/C-1216-1227-…` 从届时尖（`e7530d49a2`）、自绑 C-1216-1227（原 1236 已由 lane-nvm-residual 接）。
- **1221**（lane-kernel-tidy）：已开 `lane/C-1216-1221-compile-path-s2`（从 `e7530d49a2`），读卡面与 `one-builder.cn.md` 后报分段打算。
- 次序 1221→1236→1227→1220；1236 由 lane-nvm-residual（1213 交回后）接。

## 2026-12-30T20:55+08:00 1221 P1/P2 提交与起建
- 1221（lane-kernel-tidy）：rebase 到 `23b3c673ba`；P1 `8fb4e7178d`（`buildClosure(module, callEntry, entryFunction*, expected*)`/loader 侧/ud 3 份 Compiling 合 1）、P2 `73e555ba8e`（`declareClosure` 提出、`resolveHostCall`=`Builder::of(context)`+`declareClosure`+`inModule(..., sink)`、`Builder::declaresModule`+loader declare no-op、ud 第 4 份 Compiling 换共用、userdef.h/frontend.cn.md 跟上）；merge-tree `0ee06f94b9ee` rc=0；旧入口显式串 0 命中（`buildProgramOfItsOwn` 留 S4）；行数净 +26（不作验收；S2 保留 walk，S4 再删 OwnProgramStart/buildProgramOfItsOwn −450）。建 `35452-20261230202753`（5 plan Release fast,slow 点名；随后同树 `-Changed -ChangedBase 23b3c673ba -Tier fast -NoBuild`）。

## 2026-12-30T21:00+08:00 1221 交回（73e555ba8e）与 1246（S4）开卡
- **1221 交回**（lane-kernel-tidy；枝 `lane/C-1216-1221-compile-path-s2` @ `73e555ba8e`，底 `23b3c673ba`，P1 `8fb4e7178d`/P2 `73e555ba8e`，树净，未推）：5 plan（fast,slow，run `20261230_202750_35452_nm8s`）`144/144`，14 个 slow 条目（python_binding.session、python_generic.session、definitions expanded_nodes/declared_definitions、generics dependent_names+8 pipeline.*+generic_exported_instances）全过；`-Changed -ChangedBase 23b3c673ba -Tier fast -NoBuild`（run `20261230_204042_43760_clkg`）：`6903/6873/11/19`、`[NEW] 3`＝409 三条（1244/1219/1242，非 1221）、8 红在 407 表；旧入口显式串 0 命中；`buildProgramOfItsOwn` 留 S4；规则 29 无、规则 30：闭合一处（buildClosure）、声明一处（declareClosure，按模块自身诊断）、Compiling 一份（ud）、宿主调用在程序建图器上（inModule 带 sink），旧入口没了；净行 +26 不作验收；merge-tree 对 `23b3c673ba` `0ee06f94b9ee`、对 `8074a72d08` `20eec1bbdd68` 均 rc=0。**pin `73e555ba8e`，进批 61**。
- **C-1216-1246（architecture S4）**开卡派 lane-kernel-tidy：工具程序（main/inspect/timeit/Python 绑定）改用同一个建图器；删 `buildProgramOfItsOwn`、`OwnProgramStart` 与 loader 的 `buildProgramOfItsOwn`/walk；旧入口不再被调。新枝 `lane/C-1216-1246-compile-path-s4` 从 `73e555ba8e` 起（1221 落点后换底、range-diff 对 `73e555ba8e`）；先验 `main.cpp:687` 处遍注册与入口程序建完/编码完的先后（one-builder.cn.md S4 前置）。

## 2026-12-30T21:35+08:00 1246 前置核完 → 开 C-1216-1248（S3），1246 排 S3 之后
- **1246 前置核**（lane-kernel-tidy，只读）：`main.cpp` 默认日志下遍注册 `requireKnownPasses`(1090) 在入口建完(716 `compileForLoad(Done)`)、编码(1116 `ctx->entryProgram()`)之前；`-vv` 时 1060 日志行会先编码；inspect 建完即编码不解析遍；timeit 每轮新 context 建(461)→编码(544)→注册(549)；Python 无入口程序、libraryFunction/hostFunction 按需 compileAsProgram。结论：73e555ba8e 上工具程序的根就是 `program_->rootGraph_`（builder.cpp:258-319；program.cpp:2993/3021/3055；linkUnits/freeze/prune 全在 ProgramState），**共用一个建图器而不加自己的根会写入口根、且 run 的注册正落在入口编码前**；`assembleProgram` 是 S3 的产物（此底与 integration 都还没有，S3 无卡）。
- **取 (b) 先开 S3**：S3 自成一节、最险（图号/节点序、金样动），单独成卡/批、金样更新单独一笔；1246 加 `after = ["C-1216-1248"]`，只剩接线+删除。**C-1216-1248（architecture，S3）**开卡派 lane-kernel-tidy，枝 `lane/C-1216-1248-compile-path-s3` 从 `73e555ba8e` 起（叠在 1221 上；1221 落点后换底、range-diff 对 `73e555ba8e`），先报分段（P1 `assembleProgram`+按闭包选图+linkUnits/numbers 过渡读数去留；P2 删 freeze/prune+金样单独一笔；P3 文档 frontend.cn.md §7）。

## 2026-12-30T21:45+08:00 D-1230-149：1217 第二段只做了步 1–2；开 C-1216-1249（第三段），排 1220 前
- 1217 第二段两笔：`51599e307e`（program.h 装载/修改函数体回 program.cpp，步 1）、`e9b3eb5958`（graph.h 拆 graph_manager.h/freed_graph_watch.h/program_hold.h，步 2）。批 60 后能量：graph.h 408、context.h 471、program.h 377 未降——因**步 3（context_fwd.h＋executor.h＋生成器）、步 4（program.h 换前向声明、补 include、RunPrograms::of 回 .cpp）、步 5（builder.h 拆 effect_analysis.h/unit_manifest.h、单文件嵌套类型下放）未做**。
- **开 C-1216-1249（第三段，header-split.cn.md 步 3–5）**，`1220` 的 `after` 加 `C-1216-1249`（排在 1220 前）。判据数字：context.h 471→**195**；program.h 377→**179**；builder.h 44→**41**（或更低）；**graph.h 408 不降**（步 2 已拆走管理器：改 graph_manager.h 只重编 2 个单元、回放 407→约 265；剩 408 是记录+GCGraph 被 209 个 .cpp 直调，拆法写明减不到一半；要降得另开记录拆出/只读视图，属接口改造）。**派 lane-nvm-residual**（空手），枝 `lane/C-1216-1249-header-stage3` 从届时尖，自绑；先只读交分段计划（每步文件面、与在飞枝的冲突面、每步读数形态）再动；步 3、4 碰约 240 个文件、宜单独快速合。

## 2026-12-30T21:55+08:00 D-1230-151：1249 三个数同意、graph.h 不另开卡；1249 只读计划与 a/b/c 口径
- D-151 [architecture]：1249 的三个数同意；**`graph.h` 不另开卡**（拆不到一半的理由已写明，改接口换这个数不值得）；**第三段合入后按「受影响单元数 × 两周改动次数」重排前十报一次**（并进 1249 随访要求，不新起量具）。
- 1249 只读计划（lane-nvm-residual）：步 3 新 `context_fwd.h`（前向＋`context_ptr_t`/`module_ptr_t`＋`loadingModuleName` 自由函数）＋`executor.h` 改前向/构造回 .cpp＋生成器 `gen-registrations.mjs:79` 一行；context.h 实测直接包含 **237**（头 88/cpp 149），约 151 换＋91 补；步 4 27 个头降前向、4 留、`RunPrograms::of` 移出（全树 5 处回退、非热、fvm/nvm 不调）、~119 补 include、12 删；步 5 `effect_analysis.h`＋`unit_manifest.h`＋嵌套类型下放，**量具 builder.h 单元 44 全需完整定义、降不到 41**（41 是 §四 回放均值 44.0→41.7→41.2）。**a/b/c 点头**：a 步 4 按卡面 179（>179 同步内加 free/edges 一笔，可两笔）；b 量具报 `builder.h` 44→44＋原因＋新头单元数＋回放均值 44.0→约 41.2（卡面 done 那格已改「44→44（回放均值约 41.2 另报）」）；c 量具用 `-Changed` 构建树 `--build-dir build --config Release --top 0 --json`、baseline 不动。
- 冲突面：1154/1177/1219/1224/1238/1230/1246/1248/1128 先落即不算；`1193` wait-fallback 脏枝（context.h 一处、10.8h 未动）另清，1249 不动。

## 2026-12-30T21:57+08:00 D-1230-152：1249 只做步 3、4，步 5 去掉
- 步 5（effect_analysis.h/unit_manifest.h/嵌套类型）不做：builder.h 的 44 个单元都是 Builder 自己的实现文件，拆两个头平均只省 3 个，不值得动，也会和建图器去重线相撞。**卡面 1249 删 builder.h 那格，判据只留量具数 `context.h` 471→195、`program.h` 377→179（`graph.h` 408 不降写明）**；`RunPrograms::of` 移出不另跑计时。步 4 的 179 仍按 a 口径（>179 同步内加 free/edges 一笔）。已转 lane-nvm-residual。

## 2026-12-30T22:19+08:00 1250 开卡 / 1249 口径 C / 1248 进度
- **D-1230-153/154：开 C-1216-1250（去掉 EACH 的 batched 字节，批处理改换轴）**，派 lane-prl-each（空闲；非 nvm-residual）；第一步只读（1213 用例哪几条过不去、用户 each 在 vmap 下怎样、净行数估计）→ 过目后动手；规格 `library.cn.md` 第 4 节 EACH（c7ba203751 已进 integration）；判据 batched 0 命中、collect/keep/零轮/用户 each 四后端、grad(vmap(f))、keep N vs 2N 耗时、净行数为负。
- **1249**：步 3 口径 C（195–209 都算到位；到 195 要动 builder_helpers.h 就停）；步 4 按 4a 一笔到 179。
- **1248**：P1 落 `ba9cff8ed5`（10 plan 9 绿；2 红 smoke.core 金样为 base-red@1172；print_determinism 为安装产物缺预编译缓存）；P2a 计数 9 已确认；探针枝命名改 `lane/C-1216-1248-…`。

## 2026-12-30T22:28+08:00 关卡 C-1216-1217（77cb16e3f2）：头文件第一段：diagnostics.h→messages/index.h 切断、program.h→env_table.h 前向声明；单元数与秒数前后量、点名无新红；落 integration（2a8daff0cb，批 60 再并 77cb16e3f2）。

## 2026-12-30T22:36+08:00 重启前交接快照（architecture）
- **在途**：1248 `lane/C-1216-1248-compile-path-s3 @ ba9cff8ed5`（kernel-tidy；P1 二修：`-Changed` 抓到 2 条 P1 回归 `module_cache_readback declaration_hit.records_kept`、`module_cache_same_name same_name.cold_and_warm`，根因 `writeUnitsToCache` 改 `programUnits()` 漏 declaration-only 单元；在修+重跑 10 验收 plan+`-Changed`；探针枝名 `lane/C-1216-1248-probe-<n>`）；1249 `lane-nvm-residual`（步 3 口径 C 195–209、步 4 一笔 179；要动 `builder_helpers.h` 就停）；1250 `lane/C-1216-1250-each-batched-byte @ prl-each`（D-1230-155 改道：不加新算子——`rulesets/vmap.cml` 有体函数+现有 `tensor:permute`（放宽任意元素类型/内核按类型补/嵌套用 stack 或等价/结构体退回两层 each）；行数=`len(批样例)` 普通实参、无 `like`；嵌套用 permute 批规则（缺则补）；grad 只 collect、keep 拒「带筛选的 each 还不能转置」不提批处理；文档随代码一笔；先可行性核对+净行数重估；用户写的 each 做成并有例）。
- **等待**：1246 等 1248；1220 等 1128+1249；批 63 候队：1128 `35a4587c5c`（新尖 build+verify8h/17b/15c/17a+`-Changed` 中）、1243 `5a87dccba0`、1250、1248-P1。
- **410**：no new red，发布 develop `84e3abcefc`；记录 `1c484ffb52`；daily-all 22:36:01 自起。

## 2026-12-30T22:43+08:00 关卡 C-1216-1213（cd4d5a416f）：三内置事实同源；vmap 遇 LOOP 用三事实判一次，满足照 EACH 提升、不满足保留拒绝并点名条件；落批 61（22b11cccf5）。

## 2026-12-30T22:43+08:00 关卡 C-1216-1221（b53c9d0fcb）：合并重复编译路径 S2：resolveHostCall 走上下文建图器、buildLibrary/buildProgram 合 buildClosure、compileAsLibrary 变薄壳；点名计划全过；落批 61。

## 2026-12-30T22:43+08:00 关卡 C-1216-1222（b7f60af1d2）：求导入口换库版：甲0 清单与不重做转置证据 + 甲1 std::cxx:: 新例过；autodiff.plan 不变；落批 61。

## 2026-12-30T23:38+08:00 收工前记录（architecture）
- **1248 S3 P1 交回并 pin 批 63**（lane-kernel-tidy；`0221fcacd8`，底 `d42ea3eb5f`，11 文件 +284/−186；重放批 62 无冲突、range-diff `=`；树净；merge-tree 对 `a526bc7391` `708211dbae`）：12 plan 98/101（8 验收 plan 全绿；smoke.core 2 红=base-red@1172，与底 73e555ba8e 同两红、归一后 0 行差；print_determinism 1 红=安装产物，暖后重跑 PASS）；`-Changed -ChangedBase d42ea3eb5f` 6313/6296/5、NEW 0、5 红全表内。修法=写记录集合取图闭包的导入闭包、按 `unitOrder_` 序、types 在 prelude 前。规则 30：写记录集合从"图闭包"变"图闭包的导入闭包"，旧路已删。
- **1248 P2a 本地成一笔**：`lane/C-1216-1248-compile-path-p2a @ d4bb857388`（底 P1；14 文件 +171/−1358）：删 `freezeProgram`/`pruneToTheProgram`/`linkUnits`/`reportUnitLink`/`unitNumbers`/`reportUnitNumbers`/`noteUnitBuilt`/`reportProgramReferences` 及 `linkOrder_`/`unitBuilds_`/link 计数/`programGraphs_`/`programFrozen_`、`UnitManifest` 的 `linkOrder/base/span`；`encodeProgram` 不再 prune；退役 `modules.module_cache_numbers`（2 case、`order_numbers.mjs`、3 entry）；ownership 保 3 测；选表 3 处（plan-selection、coverage-table 删 2 行 141 行随 cases 减 3/去名、moved-entries 3 removed、ast_hashes 删 2 行）。旧底只 build exit 0（91.4 s，binary `a3b26535d971`）；等 T 换底重测 → 批 64。
- **1249 归因**（lane-nvm-residual；步 3 重放成 `ca76b6bdf5`，底 440251）：`-Changed` 43 FAIL = 38 条 410 表既有红（逐名同）+ 4 known_fail（`jvp_closure_call` 四后端）+ 1 NEW `consistency.attempt/attempt.places.prl`。NEW 查明为**既有 PRL 线程竞争**（不是 1249）：底安装 84e3 坏 7/20、本枝坏 9/20，同字节输出（第 15 行 `0`、exit 0、stderr 空）；`-t 1` 0/10、`-t 2` 3/10、`-t 4` 2/10、`-t 8` 9/10；harness 单 plan 37/38。已开 C-1216-1255（defects）。1249 落 T 后跑 `-Changed -ChangedBase T` 整趟 + 从构建树量 gauge；临时基线枝名 `lane/C-1216-1249-prl-base`。
- **1128 `-Changed`**（`5616bd99da`，基 `61cba078cb`，run `20261230_232009_41148_7zwp`）：10774/10676 pass/38 fail/56 skip/4 known；**NEW 0、38/38 全 410 表**；无 crash/timeout；`skippedByBuild 41`。checks 5 跑：ast-hashes/doc-links/plan-fields 绿、process-traces report-only 红（历史）、**gate-static 红（底侧，非本卡）**：`scripts/check-doc-snippets.mjs` 报 `src/stdlib/graph.cml:576: a syntax error -- footprint(loop).writes`（Unexpected 'loop'；source examples 1 of 969 failed），该行出处 `c76031154f`（1213-loop-to-each，已在 84e3）。**已开 C-1216-1257**（修该示例，architecture）。
- **1250 ①**（lane-prl-each）：新 `transforms/loop_to_each.{h,cpp}`（1090+53 行），`vmap.cpp` 删 LoopPlan/vmapPortParams/prepareVmapLoop/LoopCount/judge/liftable/liftNode/liftRegionPort 与 prepareRepetitions（+53/−745），`reinterp_walk` 加 `calleeToLift`（+31/−4），CMake +1；净 +479（+1228/−749）。collect 例走到 EACH 后仍 `vmap does not batch this function (a port …)`；今日四例（数组/结构体 × collect/keep）全点名拒绝 → 已开 C-1216-1254（两层 each 逐行取）。③ `rulesets/vmap.cml` 与文档同笔，改前报我。

## 2026-12-31T00:03+08:00 重启前交接快照（architecture；批 63 已落）
- **落点/尖**：批 63 T=`67fc5a6af9`（六条全含：850-slot-table `67141550b7`、1243 `ebdaa284fd`、1248-P1 `0221fcacd8`、1253 `d56a24246e`、1128 `5616bd99da`、1177/1239 `b49e86a7ac`）；现尖 `7aa359a68b`（docs 批：关 1243/1253/1128/1177/1239 五卡）。晋级 411 23:53:34 起（job `20261230-155334-7aa359a6`，tip `7aa359a68b`，整树快层）。批 64 **按住等负责人重启 DSH，北京 00:40 未重启照常起**（D-1230-167）。
- **绑定（车道→卡/枝@尖/树）**：1248→lane-kernel-tidy（`lane/C-1216-1248-compile-path-p2a` @ `9149a3bd7a`，树 compile-path-s3；P2a 换底 T 后构建/读数中）；1249→lane-nvm-residual（树 header-stage3；`lane/C-1216-1249-header-stage3` 换底 T；现 checkout `lane/C-1216-1249-prl-base` @ `a9c48cdc0c` 量基线 gauge）；1250→lane-prl-each（树 prl-each，`lane/C-1216-1250-each-batched-byte` @ `440251fab7`，换底/③ 前）；1220→lane-reds-448（树 agree-red，`lane/C-1216-1220-cache-loaders` @ `67fc5a6af9`，从 T 开枝读 T 上 builder_cache；终读数前换到含 1249 的尖）；1257→lane-moved-witness（树 wait-fallback，`lane/C-1216-1257-stdlib-example` @ `351970ad53`，换底 T 后复核读数）；1254/1246 没人做（1254 等 1250 ③；1246 等 1248）。
- **在途交回**：1257 `429de38eeb`（→换底 `351970ad53`，待复核）；1248-P2a `069f3bf84c`（→换底 `9149a3bd7a`）；1249 `ca76b6bdf5`（换底 T 后那趟）；1214/1241/1251/1252/1154/1225/1233/850-exec 见各自线；1193 pin 批 64（language，`055f324e78`）。
- **等待**：1249 一趟读数；1248-P2a 换底读数；1220 等 1249 换底 sha；1257 复核；410 表基线；批 64 等重启/00:40。


## 2026-12-31 00:32 协调者（重启交接更新；接 00:04 快照，若重启照此续）
- **411 已发布**：develop=`7aa359a68b`、tag `promotion/411`、record 枝 `record/promotion-411-7aa359a68bc6`（record `d2a2fca168c4` + durations `38cad6f4c9c6`）、records 落 integration `b4cf26cafeb5`；3 条 new red 由 12-30 卡表认领（`autodiff.int_array_state_last.{nvm,fvm}`→C-1216-1260、`registry.no_env_switches`→C-1216-1259）；发布后 daily-all 记 `not due`（记录 1.2 h < 20 h，没白跑）。
- **12-30 daily-all 记录**：`2026-12-30-daily-all-84e3abcefc`（reds 58 行 = reds.txt 58/58；较 12-29 的 60 行新增 8、转绿 10；落 `6c831874021d`）；C-1216-1258 已关；8 条新慢红复核卡 C-1216-1264（tools，lane-rule-engine-b：安静宿主点名复跑，分 load 噪声/真红、核已有卡）。
- **现尖（docs 批后）**：`cd62cd5d47` = `b4cf26cafe` + 1262/1263/1265/1266 四卡（**没有 12-31 promotion-reds-cards.tsv**；411 起算用 `promotion/411` 与 12-30 卡表）。
- **新卡与派工**：C-1216-1261→lane-loop-delivery（T 上 4 页文档片段编译 Invariant Violation；**根因=1248-P1 `0221fcacd8`**，`builder_support.h(236) linkNodes`；等 kernel-tidy 核 P2a 是否已修，不混 1260）；C-1216-1260→lane-moved-witness（1177 `4a57b807ae`/`b49e86a7ac` 后 autodiff 两条 new red；先判期望更新/回归）；C-1216-1259→lane-exec-unify（去 `test/passes/test/plan_refs.cpp` 的 `CAMEL_PLAN_ROWS` env 读，不动 LEDGER）；**C-1216-1262 / C-1216-1263→lane-p6-audit**（D-1231-2：先一类一笔 1262，再四 1263，排 C-1216-1218 前；先收尾 1233 交回；只动 `slot_rows.cpp`/`slot_check.cpp`，fuse 写后端不重文件）；C-1216-1265（module-cache）/C-1216-1266（defects）排队等空位；C-1216-1264→lane-rule-engine-b。
- **批 64 待起**（等重启或 00:40）：pin = C-1216-1257 `351970ad53`（lane/C-1216-1257-stdlib-example）、C-1216-1252 `f775dd6835`（lane/C-1216-1252-subscript-element-type）、C-1216-1241 `07ad971f3a`（lane/C-1216-1241-opt-reds）、C-1216-1248-P2a `9149a3bd7a`（lane/C-1216-1248-compile-path-p2a）、C-1216-1214 `bed5985d88`（lane/C-1216-1214-with-args-enter）、C-1216-1249 `772aa04d30`（lane/C-1216-1249-header-stage3，已换底到 `6c83`，待交回确认）、C-1216-1220 `e902bc4612`（lane/C-1216-1220-cache-loaders，待交回）。P3 `c7e7a3d99d` 等 P2a 落点再换底；1154 仍 WIP1 `0f748e1288`（已催继续 iii）。
- 进行中：1233（p6）、850-② step2（graph-fuse，已催继续、边做边提交）、1250（prl-each）、1251（call-record）、1255（fmt）、1225（stream-s3-fuse）、1249/1220 交回在途。
- 本地已合 develop 的枝清掉 30 条（merged 9 ≤ 20）；CI run 52782055380 linux-x64、win-x64 两腿红，红名归属待 merge-seat-2 抓。

## 2026-12-31T00:54+08:00 关卡 C-1216-1257（5fd0d10890）：落批 64（5fd0d10890）；枝尖 351970ad53 为落点祖先；stdc++ 文档示例与源码一致（graph.cml 例子修）。

## 2026-12-31T01:52+08:00 C-1216-1249 收下（nvm-residual）
- 枝 `628270d10c`（`ff8204a26a` step 3 context 头 + `628270d10c` step 4 program 头；底 `8d0d3ccf13`；353 files +694/−380；树净、merge-tree 对 `51208b1b25` 干净）。`-Changed base 5fd0d10890` 366 files：total 10835/pass 10709/fail 39/skip 59/skippedByBuild 41/known 28；`[NEW] 0 vs 411`；39=36（410 表）+3（411-only：no_env_switches→1259、int_array_state_last×2→1260）。**认 `program.h` 180**（目标 179 为模型：178 实测 TU＋未编译 probe `repro.cpp`；实际 180=178+`fvm/eachrangevm.cpp`、`fvm/inspectvm.cpp` 文本 include `gotovm.cpp`；不再追 1）；`context.h` 233（底 469）、`runtime/graph.h` 407、`context_fwd.h` 483、`program_fwd.h` 35 文件 368 TUs；gauge failed 0、units 894/headers 960。规则 29 无（test 只改 include）；规则 30：step 3 五处内联体搬家（`tagParameterType`/`collectFieldTagUse`/`declaringModuleIdentityOf`/`gct::Builder`/`gir::Builder`），step 4 `RunPrograms::of` 一处（声明 `graph_runtime_support.h:102`、定义 `graph_runtime_support.cpp:95`，旧内联体删）。进批 65。
## 2026-12-31T01:59+08:00 关卡 C-1216-1248（a2591540cd）：合进 429e51cddd（批 65）：S3 one-builder：assembleProgram 唯一拼顶层、按入口单位闭包选图取代 freeze/prune；−3 module_cache_numbers 旧读数删；10 验收 plan 绿；-Changed NEW 0；规则 29/30。

## 2026-12-31T01:59+08:00 关卡 C-1216-1249（59b2f12cd7）：合进 429e51cddd（批 65）：头文件第 3–4 段；program.h 376→180（179 为模型：178 实测 TU＋未编译 probe；+2 gotovm 文本 include，认 180）、context.h 469→233（卡面 195 未达、差 38 记后续）、runtime/graph.h 407；-Changed 0 new 对 411；规则 29 无、30 搬家 8 处。

## 2026-12-31T02:00+08:00 批 65 落：1248/1249 合；1220 与 1249 冲突拿掉待 66
- 批 65 落 **`429e51cddd`**（基 `64e2d7002d`）：1249 `59b2f12cd733`（头文件 3–4 段，见 defects 02:00 条）、1248 重做 `a2591540cd`（S3 one-builder）合；1220 `8d338ec214` 在 `builder_cache.cpp` 与 1249 文本冲突被拿掉 → 批 66 换底重做（reds-448 先做，再回 1275）。moved 9197→9201。1249 结果记：`program.h` 180（认）、`context.h` 233（卡面 195、差 38 记后续）、`graph.h` 407 不降。卡 1248/1249 关。
## 2026-12-31T03:34+08:00 关卡 C-1216-1220（c59f8175af）：批 66 落（merge c59f8175af）：合并重复编译路径 S1（loadHitUnitBodiesForProgram/loadCachedUnitBodies 合一、删旧）；-Changed 对 412 表 0 new；树净/merge-tree。

## 2026-12-31T03:34+08:00 关卡 C-1216-1293（c30d5bf817）：批 66 落（merge c30d5bf817）：introspect.cpp 补 #include <tuple>（1249 引入）；gate-static std includes 由红转绿；-Changed 0 new。

## 2026-12-31T05:07+08:00 关卡 C-1216-1250（9bd62b2204）：落批 68b（merge 9bd62b220467，批 68 尖）；-Changed 对 415 表 NEW 0；plan-slots 74=base 名单；vmap_loop_to_each 24 项含 4 新拒绝例全绿；规则 29/30

## 2026-12-31T05:34+08:00 C-1216-1286 换底重读绿（f3f5e60c25，新底 158b50dc1b）
- 68b 新增 `src/stdlib/transforms/loop_to_each.cpp` 直连（`rewriteLoop` 的 `GraphDraft&` 参数）→ 名单 `--record --force` files 87→88、residents 28→29；单笔 amend；`-Changed -ChangedBase 158b50dc1b` run `20261231_052151_36532_plvo`：10159 / 10072 / 32 / 27、**`[NEW] 0` vs 415**（32 红全 415 表；416 表逐行相同）；点名 13/13；`[LEDGER]` 88/1/5；merge-tree 对 `4c422172a5` rc=0 tree `fc0f3e12`；规则 29 按 13 条（放宽点名：files 76→88、decode 4→5、residents 16→29）。**68c 队列**：1288 + 1286（+ 1275 换底重取）。

## 2026-12-31T05:34+08:00 1298/1273 停步 WIP（D-1231-43 会话回收；本地枝、未推、工作树留着）
- 1298：`lane/C-1216-1298-graphh-split`@`5b24e04e12`（底 `6e279c412a`，3 笔）——待 rebase 到新尖 + 第 4 笔 `graph.h` `reserved1` 注释「保留字节，写 0」+ 四头数字/读者数 + `-Changed` 对 415 表 NEW 0 + 点名 + 单函数体改动重编 1 单元 + 规则 29/30；交回 `D:\Temp\c1298\`。
- 1273：`lane/C-1216-1273-vmap-grad-collect`@`ffdf17f471`（底 `8a3a3ac39b`）——待 rebase 重取 + 1250 两慢例（`-Tier slow -Entry` `vmap_grad_f`/`grad_vmap_f`）+ D-1231-42 四形状例（元组/数组优先）、`swap_rounds_rows` 按行类型保留后轴、`judgeLoop`/`rewriteLoop` 小函数化。

## 2026-12-31T05:52+08:00 1286 基线与新进账清单（D-1231-48/49）
- 68c 暂不带 1286：基线 files 76→88、decode 4→5、residents 16→29 属放宽，要负责人点头（D-1231-48）；答复前不合、不拆开绕。
- 清单 13 条（12 files + 1 decode）逐条见 `D:\Temp\1286-ledger\new-entries.md`：可改走 11（10 files + 1 decode；含 68b 的 `loop_to_each.cpp`）+ 留 2（`src/stdlib/transforms/split_loop_cut.cpp`、`test/passes/test/draft_origin_identity.cpp`）；摘完预计 files 88→78（76+2）、decode 5→4、residents 29→18（16+2）、constructions 1。
- D-1231-49：不在 `graph.h` 加 `draftCalleeGraphOf`/`draftProgramOf`；改放在 `GraphView` 已有两种适配（`draft_view.h/.cpp`）统一入口、调用方不再分辨；若视图放不进 program 一问则回理由先留。`loop_to_each`/`closure_expand`/`edges`/`loop_collect` 改收 `GraphTransaction&` 同意；两留件由决策者问负责人。1286 枝（lane-nvm-residual，`tools-buildcheck`）第二步在 `f3f5e60c25` 上叠提交做改走（已见 `47797bba6a`），不推不并。

## 2026-12-31T06:25+08:00 C-1216-1273 交回（部分达卡；枝 `lane/C-1216-1273-vmap-grad-collect` @ `00a011aaad`，底 `b45611fff2`，2 笔，树净；进 68f；**卡不关**，剩余另接）
- 落地部分：jvp 提升「循环状态带不动成员（整数数组）」收集循环/值半提取/终止读者分支/成员边界按类型节点引用；`split_loop_cut` 无切向的终止记录循环不建反向（4 守卫）；`vmap` each 行数在无普通参数时取 with 参数批（`batchSampleParameter`）。旧 vmap 判图笔 `dcdcbdf69f` 弃（1250 的 `loop_to_each` + `VmapHost` 已覆盖，逐笔说明在交回件）。
- 读数：1250 两慢例（`compositions.vmap_grad_f`/`grad_vmap_f`，四后端）**8/8 PASS**（run 20261231_060053_42948_3bib）；点名单 1260/1218/14/28（14 红全在 416 表、表外 0）；`-Changed -ChangedBase b45611fff2`：**1550/1508/14/28，[NEW] 0 against 416**（run 20261231_061131_43716_7i9r）；`autodiff.int_array_state_last` 中心差分、`all_same=true`、不钉数，新底 PASS；规则 29 三条（int_array plan 不钉数、两 negative 条目、ast golden 加 2 行）、规则 30 无哈希键无文档。
- **未达卡面**（停手、不烧第二趟；交回件 `D:\Temp\c1128\handback1273_t67.md`）：两带收集循环例未出正确值——`grad_vmap_f_loop` 需 `loop_to_each` 多收集判定/改写（jvp 后成对数组+多台带）；`vmap_grad_f_loop` with 行数已过、卡在 `vmap has no rule for array:sum_f`（rulesets/vmap.cml 只键 `tensor:sum`）与反向归约循环；**D-1231-42 四形状**（tuple/array/struct/function）均按句拒绝、未实现（tuple/function 两最小例+条目已加；缺 rank-aware `swap_rounds_rows`、`fill` 构造、数组层归约、tuple 批次律、函数值行）。交回件给了下一段顺序。

## 2026-12-31T06:39+08:00 C-1216-1273 绿部分落 68f（merge `9b8583e7ea4`；卡不关）
- 落地：jvp 提升带不动成员（整数数组）收集循环、`split_loop_cut` 无切向终止记录循环 4 守卫、`vmap` with 参数行数（`batchSampleParameter`）；1250 两慢例 `vmap_grad_f`/`grad_vmap_f` 四后端 8/8 PASS；`autodiff.int_array_state_last` 改中心差分不钉数；`-Changed -ChangedBase b45611fff2` 1550/1508/14/28、NEW 0；规则 29 三条、规则 30 无哈希键无文档。
- 余下按 D-1231-51：1315（先 `array:sum_f` 批量规则）→1316（四形状之元组与数组）→1317（`loop_to_each` 多收集 + 反向归约循环），每段单独交不攒；1315 已派回原车道（worktree `refcount-base`，枝 `lane/C-1216-1315-vmap-array-sum`）。

## 2026-12-31T06:47+08:00 1286 第 3 步交回（枝 `lane/C-1216-1286-ledger-never-rises` @ `e7d4df3f19`；树净、未推未并；**待业主批三文件**）
- 四笔：`c6e20027e6`、`904eae360f`、`77ef7a2c2e`（收紧非 held 冻结图 + 两条理由文本）、`e7d4df3f19`（fact.cpp 理由文本）。
- **非 held 冻结图按值收紧回旧行为（答空）**：`frozen_resource_owner.cpp` 新增共用 `calleeOf` lambda：view-first，视图答案在 `program.holds(graph) || graphIsDraft(graph)` 时留下，否则走 `program.calleeOf(program.enclosingTable(graph), graph, ref)`（非 held 冻结→null，草稿→null；held 逐分支不变；无 cast；`graphIsDraft` 是 runtime 那个只拿 `const Graph*` 的入口，文件不点名 GraphDraft、台账不涨）。没用字面 `program.graph(graph.id()) == &graph`：基类 Graph 无 `id()`，`Program::holds(graph)` 即该测试。
- **理由文本**（只改文本、数不变）：`split_loop_cut.cpp`=split 算子整套既有接口以 draft 贯穿（`Half` 成员 GraphDraft&、`split.h:189` 入口收 draft、调用方都持 draft）；`fact.cpp` 原句后加 “The fact store sits below the runtime, so making it name `Program` would be a reverse dependency.”
- **台账**：files 79 / decode 4 / constructions 1 / residents 19（`check.mjs` ok）；松弛仍 3 files / 0 decode / +3 residents；等负责人。
- **读数**：build OK @tangshan88（run 631528_18144）17 项（smoke 11 + ledger 2 + `masking_transition` 4）**17/17**；`e7d4df3f19` + `-NoBuild`（指纹对 06:36:20 安装）同 17 项 17/17（run 631923_45188）；checks gate-static/ast-hashes/doc-links/operator-uri-literals 全 0；`-Changed` 按 D-1231-53 未重跑（上趟 `904eae360f`：10161 例 33 红全在 416 表、NEW 0）；`-AllowStaleTool` 用于 run 45188（工具 1 文件落后，警告在读数里）。merge-tree 对 `7015cc76c5` rc=0 树 `6aef942898ac`。
- **只读看 fact.cpp（D-1231-53 第 5 条）→ 不会因版本不同而不采用**：版本只比 store 自己的 `GraphAccess::version(anchor)`（`Store::find` facts.cpp:1243–1260 对 `versionsOf(anchors)`）；草稿锚点 access=`draftGraphs()`（facts.cpp:680–700）→ `runtime::graphRevision(draft)`；`user.fact.*` 是 `Dependence::CallStructure` 走 `ProgramState::fresh(graphs_)` 同样只比 access 对锚点对象当下 version；**旧冻结版 revision 从不进任何 stamp**（该 compute 不写 ReadLog，只用 `log.defer()`，真读的 `program->graph(graphId)` 未记录）。**且今天没有活路径**：`__fact` 对草稿 `fromDraft`→`localOnly`→本地 `evaluateQuery` 走事务（fact.cpp:1050–1081）；唯一以 user-fact kind 查 store 处（fact.cpp:1090–1097）被 `!fromDraft` 挡住且传冻结图；全树无第二个以草稿锚点查 `user.fact.*` 的调用方；`Store::verify` 树内无调用方。最小例（仅当“草稿锚点查 store”入口被打开时）：`fact sign(v: int): int …`，冻结旧版 n=`const 1`，草稿把 n 改成 `const 2`，以 `{draft,n}` 查 store 得 1 应为 2——**今日不成立、不开卡**；如将来允许草稿锚点查 store，按此例立卡。

## 2026-12-31T06:44+08:00 C-1216-1298 交回（枝 `lane/C-1216-1298-graphh-split` @ `fb0bc62494`；底 `b45611fff2`，4 笔 34 文件 +387/−255，树净；进 68g）
- 四头读者数（新底→新尖）：`fact_slots.h` 409→3、`frame_layout.h` 464→369、`operator_names.h` 438→145、`operator_table.h` 487→412、`graph.h` 409→409；新头 `graph_flags.h` 296、`graph_refs.h` 333；graph.h 行数 1621→1414（step1..4）、graph.cpp 4920→5084；搬出 inline 体 29 个。改一函数体只重编 1 单元（实测 31.1 s，3 个 CXX 步=2 build_stamp+graph.cpp.o）。
- 点名（`-Tier fast -Backends fvm,nvm,jit,prl`，run 061318_36796）：smoke.core 4/4、feat.trans 140/141、feat.compile 3893/3904（3 红在 416 表）、feat.autodiff 528/531（3 红在表）四组 passed yes、NEW 0；`-Changed -ChangedBase b45611fff2` 10346 例 34 红全在 416 表、**NEW 0**（run 055122_37680）；process-traces report-only（既有 tree 文字 1096）、plan-fields/ast-hashes 0。
- 规则 29：未改期望/说明；唯一文字改 `reserved1` 注释（按 D-1231-42）。规则 30：四处定义/头唯一、旧注释删、src/compile 5 行 include 无逻辑变化。merge-tree 对 `06386414d6` rc=0 树 `537ea44caa5a`。**68g 单条起批**。

## 2026-12-31T06:58+08:00 关卡 C-1216-1298（b73b37c168）：落在 b73b37c168（批 68g，合并树 b2d3c2bd82bf）；四头读者 fact_slots 409→3、frame_layout 464→369、operator_names 438→145、operator_table 487→412、graph.h 1414 行；点名四组四后端 passed yes、-Changed 10346 例 NEW 0（对 416 表）；改一函数体只重编 1 单元；规则 29 未改期望、30 旧路清单齐；graph.h 收工。

## 2026-12-31T06:58+08:00 C-1216-1298 落地：批 68g 单条，落点 `b73b37c168`（合并树 `b2d3c2bd82bf`）
- 1298 卡关；graph.h 收工（D-1231-54）。architecture 空位等堆回落先补 1254（1254 自 1298 落地后仍未做；当前堆 26.5/31.4=84%）。

## 2026-12-31T07:05+08:00 1286 第 4 步（D-1231-54）：fact.cpp 删死支，退出名单；台账 78/4/1/18
- 新尖 `ba6bc465d7`（一笔 `Give the fact store no value for a draft anchor`），树净、未推、未换底；仍等业主两文件。
- 改：`fact.cpp#factKindOf` 的 `user.fact.*` compute 删 `dynamic_cast<const GraphDraft *>` 支，只问 `context->programOfRuntimeGraphForFacts(*anchors[0].graph)`，答空 `return std::nullopt`；草稿锚点在事实库=无值，事务路径（`fromDraft`→`localOnly`→本地 `evaluateQuery`）未动；注释（英文）：“A draft's facts are computed inside its transaction and never through the fact store, so a draft anchor has no value here: `programOf` answers null for it, a draft being held by no program.”；`git grep GraphDraft -- src/stdlib/rewrite/fact.cpp` = 0。
- **台账**：files **78** / decode 4 / constructions 1 / residents **18**；新松弛 **2 files / 0 decode / +2 residents**（留 `split_loop_cut.cpp`、`draft_origin_identity.cpp` 等业主）；baseline 只删 fact.cpp 两条；`check.mjs` 原文 `files 78 member(s), constructions 1, decode 4` / `zero files ok: … lib/rewrite/fact.cpp …` / `ok: every member is on the list…`。
- **读数**（run 065239_39192，`-Tier all`，Release，`-AllowStaleTool`）：10 份用户事实相关计划 468 例 pass 314 / fail 4 / skip 150；4 红全既有（`graph_read_facts.pure_function_reads_graph`、`program_facts.known_targets` 在 416 表；`graph_facts/rewrite_opt`、`rewrite_macro_simplify` slow 在 12-30 daily-all 表）；**在基 `f3f5e60c25` 上点名同 4 条同样全红、原文逐字相同** → 没有用例变红、无“其实有路径”证据、未恢复；台账两项 PASS、checks 4 项全 0。
- 覆盖：树里 26 个含 fact 声明的 case 全被这 10 份计划走到；未跑（纯 parse/kernel facts/GPU）已列。merge-tree 对 `26fbbc7dd7` rc=0 树 `55e5d70d8414`。

## 2026-12-31T07:15+08:00 关卡 C-1216-1289（b73b37c168）：被 1298 取代：拆法页与施工由 1298 交回材料并落地 b73b37c168（graph.h 1621→1414，四头读者 fact_slots 409→3/op_names 438→145/op_table 487→412）；graph.h 收工（D-1231-54/57），无未动代码项。

## 2026-12-31T07:31+08:00 C-1320 头文件二轮改派 lane-moved-witness；1297/1235 待后
- 1320 先派 lane-rule-engine-b 被名额闸拒（占 frontend-dedup 2 条、走后剩 1）；改派刚空出的 lane-moved-witness（`agree-red` 树、新枝 `lane/C-1216-1320-header-round-two`）；lane-rule-engine-b 留 frontend-dedup 接 1279。
- 1289 卡关（被 1298 取代，graph.h 收工）。

## 2026-12-31T07:39+08:00 关卡 C-1216-1273（9b8583e7ea）：绿部分落 68f（merge 9b8583e7ea4）；余段另开卡：1315（array:sum_f 批量规则；交回已进 68k）、1316（元组与数组形状）、1317（loop_to_each 多收集数组/反向归约循环），按序分别交；本卡关。

## 2026-12-31T08:15+08:00 1318 第三、四笔（D-1231-60/62）；1315 已交回进 68k；1316 派工
- 1318 第三笔 `288a38aebd`：.partial 写入、锁判活写者（flock）、条目数+	ar --compare 两闸、写 packed=1 后再 mv、删目录失败留包不写日志、下一 cap 续删、构建槽仍在时打包闸；自检 cleanup 213/0、fetch 81、clean-readings 43、host-slots 21/0、host-slots.test 6/0。D-1231-62 再改两处：.size 先写（packed=1）再 .partial→最终名；目录整改名同级 .removing-<run> 再 rm；收尾只认有标记包（清 .removing-*、有标记包旁完整目录改名再删；无标记包旁有目录两样不动只报名字）；计量/存档判断/读取不认 .removing-*；每次调用 2 分钟打包额度、过了不再开始压下一个并报还剩几个；策略 pply 不改。
- 1315（lane/C-1216-1315-vmap-array-sum@`0498026c1e`）交回，进 68k（seat-2 预检 rc=0）；1316（lane-stream-s3-fuse，树 efcount-base）从届时尖起枝；只读结论：swap_rounds_rows 按行秩 permute、元组行批次与 RowsOf<tuple> 表示冲突、数组 fill 需走图 lift 并补装配。

## 2026-12-31T07:44+08:00 关卡 C-1216-1315（8a68b5202e）：落 68k（8a68b5202ea1，批合并 08467cf6d650，build 127.0 s；merged 1、skipped 0；到达 955c37aa09）；vmap.cml 加 array:sum_f 等 4 键+4 私有 sum_*；-Changed 6650/6619/18/13、NEW 0 vs 417/419；慢例 8/8；rulesets 99/49/0/50；规则 29 keys 191→195/金标 209→213；规则 30 只加新键。

## 2026-12-31T08:50+08:00 1254 交回（vmap 行轮两层 EACH）
- 枝 lane/C-1216-1254-vmap-each-shapes，pin `0aab107050`（单笔，WIP `d87be5a179` 整理合入；13 文件：`vmap.cpp` +约500、`reinterp_walk.cpp` +42、plan 4 负→4 正、`library.cn.md` §4、4 新例/4 删例、`ast_hashes.txt` −4/+4）；底/合并基 `11eec5cd2d`；树净；对 `07aa8356fe` merge-tree clean `687a5d263f`；只与 `0498026c1e` 共 `ast_hashes.txt` 不同行。
- 读数：run8 `20261231_083844_46576_9kf1`（`-NoBuild -UpdateAstHashes -Plan vmap_loop_to_each -Backends all`）**38/38**（array/array_keep/struct/struct_keep × 四后端；`array 2x3 maxdiff 0.0 first 3.0 -6.0`、`array keep 2x3 maxdiff 0.0 first 4.0 -7.0`、`struct 2x3 maxdiff 0.0 first 3.0 -3.0`、`struct keep 2x3 maxdiff 0.0 first 4.0 2.0`）；run9 `20261231_084037_19216_07`/`..._ko07`（`-Changed -ChangedBase 11eec5cd2d`，fvm，32 plans，861 started）1512/847/7/651，`[NEW] 0`（对 418 与 421 均 0；7 红全旧：loop_gradient×4、transpose_loop_condition_reads_state、open_shape_loop_round_counts.fvm、loop_grad_zero_rounds）。
- 规则 29/30：旧拒绝 construct+why 配对在 HEAD 为 0、旧 4 负例 git-D；arr/struct 轮走同一条两层 EACH 路径（`prepareRowEach`/`liftRowEach`/`rowPlainCopy` 无按形状分支）；成员结果类型改按答案类型一处（`flatRowsOfNested` 保留，按类型形状、在 walk 末尾一处）。
- 已交 merge-seat-2 起编译批（D-1231-69 回交即成批合）；卡 1254 待落点关。

## 2026-12-31T08:50+08:00 关卡 C-1216-1254（479a77486a）：落 479a77486a34（编译批单枝）：vmap 行轮两层 EACH 落地，旧 4 拒/4 负例真删；38/38 四后端、-Changed NEW 0

## 2026-12-31T08:52+08:00 1254 落 479a77486a34，卡关
- 编译批单枝（merge-seat-2）：`merged 1: 1254 → 479a77486a34`，builds 1、47.7 s（ccache hits 2/misses 2），regen 38.1 s，total 195.9 s，`moved-entries 9221→9221: 4 added, 4 removed`（+vmap_each_round.{array,array_keep,struct,struct_keep}，−vmap_each_refuses.round_*），pushed yes。落点 p1=`3f0e44859e`（起批 base）、p2=`0aab107050`（pin）；pin/base/07aa 均 anc rc=0；tip..base 13 文件 +661/−120。检查器全量 `--range 11eec5cd2d..0aab107050` rc=0（95 comment lines/1 message，0 痕迹）。未改宿主工具，不 install。**卡 C-1216-1254 已关**（commit `479a77486a34`）。

## 2026-12-31T09:31+08:00 1254 撤 `d0978ea746`；1246/1316 进展；422 起
- 1254 撤：探针答错数（见 defects 09:31）→ `revert/row-wise-each-lift` @ `d86402956f` 落 `d0978ea746`（p1 `739ceac510`）；1254 的 13 文件回 pre-1254(`3f0e44859e`) 残差 0；1321 `jvp.cpp`/`nested.plan.toml` 未动；卡 1254 已关记录留（代码撤）。
- 1316（lane-stream-s3-fuse，`refcount-base` @ `4d898316cd` 脏）：D-1231-72/75；探针读数见 defects；换底方案已批（T 上重放 + `revert -m 1 R` 带回 1254 代码 + 叠平修复）；落地内容=撤后尖+1254 平值版+修复；卡 1316 do/done 已改。
- 1246（lane-nvm-residual，`tools-buildcheck` @ `a7c3d65a92`，净）：第一笔交回（21 文件 +481/−319）；seat-2 在 1321 落点后单枝编译批；合后换底做第二笔。
- 1321 落 `739ceac510`（p1 `4d898316cd`、p2 `28bb1b2200`；builds 1 48.8 s；moved-entries 9221→9221）；卡关。
- 422 起：job `20261231-012712-d0978ea7`，钉 `d0978ea746`，基准 421，层 fvm 6908 例；预期 known 7→8、新红 0。

## 2026-12-31T09:38+08:00 撤 1254 落 `d0978ea746`；1246 落 `26985fc568`；422 起
- `d0978ea746`（p1 `739ceac510`、p2 `d86402956f`「transforms: withdraw the row-wise lift of an each over an array or struct round」；15 文件撤回；1254 的 13 文件回 pre-1254(`3f0e44859e`) 残差 0；docs 里 1254 记录未撤）；builds 1 60.9 s；moved-entries 9221→9221。
- `26985fc568`（p1 `d0978ea746`、p2 `a7c3d65a92`；tree 与现算 merge-tree 逐字节同；21/21 文件进编译；builds 1 106.3 s；moved-entries 9221→9221）；1246 换底做第二笔。
- 422：job `20261231-012712-d0978ea7`，钉 `d0978ea746`、基准 421、层 fvm 6908 例；compile 09:30:58 过（147 s）；measure 09:32:23 起；预期 known 7→8、新红 0。
- 1316 换底目标 T=`d0978ea746`（方案：T 上重放 + `revert -m 1 R` 带回 1254 代码 + 叠平修复）。

## 2026-12-31T09:45+08:00 422 发布；1316 ① 算子问题报决策者；1246 第二笔新判据；1320 第二笔构建过
- **422**：`no new red`；develop `d0978ea746`；records 落 integration `34cca7b147`（p1 `1d2783a7a3`、p2 `c18b8b4317`）；tag `promotion/422`；详见 defects 09:45。
- **D-1231-80（1246 第二笔判据）**：assembly 必传引用、空默认全删；工具程序都走 `assembleProgram` 后删 `heldAssembly_`；`assembly_` 仅建图作用域设还、交回列还读它的函数；`Context::entryProgram` 装载交一次、读取不带参；第一笔不返工。卡 1246 do/done 已改。lane-nvm-residual 只读侦察：`compileAsProgram` 现走 `OwnProgramStart` 新建独立 Builder→`buildClosure`→`encodeProgram(fresh=true)`→`owningBuilderOf`+`encodeOwnProgramRoots`；`rule_templates publish` 直连 fresh 编码、`unitcache` 两程序导出表断言等。
- **1316 ①**：探针（refcount-base @ `61aece6812`，src 未改）报无现成算子把非数值行叠成 rank-2——reshape 对 `(f32[2])[]` RuntimeDiag::DimensionMismatch、对 `Pair[]`/`tuple[]` ArgumentsRejected；unsqueeze/fill/字面量静态或数值；index_take/slice/scatter 保秩；concat_arr/append_arr/zip 只 rank-1；flatten::<T> 只到 R[]；from_bytes 无 jvp/transpose；array:elements 只 compact view。已报决策者：点名「现成 stack」或选 (A) 新泛型叠行算子+新规则 / (B) 类型答嵌套 `(f32[2][])[]`（无新算子无新规则）；默认 (B)。换底+恢复 1254 代码+元组行式不受①阻。
- **1320 第二笔**（lane-moved-witness）：首笔+第二笔完整 Release 构建过（BUILD_SECONDS 636.1、exit 0；第二笔 42 个用 sem 自由函数的 .cpp 自含 `resource_semantics.h`）；`-Changed` fast 在跑、未出 SUMMARY；停前树净 `f2511d6bad`。
- **1301**（lane-fmt）本步 `dea4568e54c`：type_checker 两处（参数位置 cell 在 written 走完后写；计算型数组字面量经 EXEC 块取 literalSource 交 staticArgOf，resolver graphSignature 得 rank 4）；旧底 17 中 extent_expressions 8 条已修（extent plan 21/9/0/12，conv2d_shape/pipeline 绿）；余：grad 的 graphSignature 缺 pure、pipe/generic_values 的 `__is_null__`/`__null_value__` 经 unrecorded 路径待验；停手。

## 2026-12-31T09:50+08:00 D-1231-81：1316 走 (A)，array 加泛型 stack（开 C-1216-1326）
- D-1231-81 收回「用现成 stack、不新写」前提：**(B) 让同一 RowsOf<U> 按 U 的元素种类分两种答案（数字平、结构体/数组嵌套）＝例外**；arrays.cn.md 写明多维数组元素可为任何类型，`(f32[2])[2,3]`、`Pair[2,3]` 合法，造不出是库缺算子。
- 算子：array 库加泛型 `stack(rows: T[][]) => T[?, ?]`（更一般 `T[...][] => T[?, ...]` 前多一维，与 flatten 相对）；各行同形否则按名报错并指第几行；零行 `[0, ?]`；元素按自身存法、计数的元素加一份；一个核四后端共用；数值元素也走它、不另留数值版。
- 规则：jvp=对切向同样 stack；转置=按第一维拆行；vmap=整体再带一维；结构体/元组切向逐成员走现有元组规则。
- 配套：非数值元素二维数组 `b[0,1]`、`b[0]`、shape、numel、打印、相等都要对，进它自己的用例，缺哪补哪；stdlib-core array 表加一行。
- **分两笔**：stack 算子+规则单独先合（**C-1216-1326**，绑 lane-stream-s3-fuse，枝 `lane/C-1216-1326-array-stack` 从现尖）；1316 用它、连同恢复的 1254 随后（卡 1316 do 已改，去掉「叠用现成 stack」「按 D-1231-75」字样，改引 D-1231-81/1326）。1316 的 `idx_batch::<T>`（T=array 展平/按批取）仍留 1316。
- 421 与 1324 的情况决策者已知。

## 2026-12-31T10:00+08:00 报点（02:00 UTC）
- **D-1231-81**：1316 走 (A) → 新卡 **1326**（array 泛型 `stack` + jvp/转置/vmap/结构体元组切向规则；单核四后端共用；各行同形否则报错指行；零行 `[0,?]`；数值同走；非数值二维 下标/整行/shape/numel/打印/相等 用例；stdlib-core array 表一行；**单笔先合**），绑 lane-stream-s3-fuse @ refcount-base（枝 `lane/C-1216-1326-array-stack` 从 `ae04ab8efa`）；1316 用它+恢复 1254 随后（卡 do 已改，保留 `idx_batch::<T>`）。
- **D-1231-82**：1286 等负责人两文件答复、不派；architecture 第 4 位改 **1282**（换底+对表）；refcount-default 第 2 位 **1218**；都等 heapUsed <26 且稳；到点用空闲 lane-loop-delivery（`compile-path-s4`）/lane-graph-fuse（`free-recorded`），先报 status/log 原文。
- **D-1231-80**：1246 第二笔在跑（四项）。**1320** 第二笔构建过（636.1 s、exit 0）等 `-Changed`。422 records 落 `34cca7b147`。

## 2026-12-31T09:54+08:00 1320 `-Changed` 5 新红一根因→修+换底
- 09:36:36 `-Changed` fast（枝 `f2511d6bad`）：`[SUMMARY] total 10373 pass 10260 fail 39`、`[NEW] 5`——五条同一根因：生成 standalone C++ 的 `::camel::core::context::Context` 找不到 `camel::core::context` 命名空间（首笔删 `rtdata.h`/`handle.h` 对 `func.h` 的包含时带走了 `Context` 前向声明）。修法：generated 恒含的 `camel/rt.h` 自含 `camel/core/context/context_fwd.h`（不改生成文本、不碰 program.h），已折进首笔；`rebase --onto ae04ab8efa` → 现尖 `d9640d4bef`、底 `ae04ab8efa`、树净；正在新底重跑 `-Changed`（含 422 表）。

## 2026-12-31T09:56+08:00 D-1231-82 补位：1282（defects 线）+ 1218（refcount-default）
- 按 D-1231-82：1286 不派（等负责人两文件答复）；architecture 第四位改 **1282**、refcount-default 第二位 **1218**；堆 <26 时补。09:52 读 25.7（82%）→ 派：`lane-loop-delivery`→**C-1216-1282**（树 compile-path-s4，换底 `ae04ab8efa`；注意**该卡在 defects 线**，故 architecture 4/4 仍缺 1，候选 1317 等①②/1297 要静机/1286 被挡，已报决策者）；`lane-graph-fuse`→**C-1216-1218**（树 free-recorded，从 `ae04ab8efa` 新开，无本卡提交）。

## 2026-12-31T09:58+08:00 D-1231-83 执行：减到 5 条（1326/1324/1269/850/1246）
- 停手令已发 1320/1154/1301/1282/1218（做完手上一步提交后停，不新起构建/测试）；1325 已撤卡（`closed C-1216-1325 on tools`），堆做法记 `release/history.md` 10:02 条；4 空位重启前不补（**插件 09:57 提醒仍催派空槽，与 D-1231-83 第 1 条相反，按 D-1231-83 留空、并报决策者**）。
- **1282 停手回执**（lane-loop-delivery）：换底完、树净；HEAD `31e6205025`，底 `ae04ab8efa`，1 笔，range-diff `1a7b19f6c1 = 31e6205025`；旧读数：复现 run `20261231_075408_41544_whdl` 4/0 fail（`prelude.cml:1684:26 Index -1`）→ 改后脏树 run `20261231_075616_19876_cs39` 4/4 PASS；余：AST 重录（`-UpdateAstHashes -AstOnly`）+ amend 同一笔、终尖点名（干净 provenance）、四后端（计划只声明 nvm/fvm，jit/prl 手跑）、`-Changed -ChangedBase <底> -Backends all`、规则 29/30、guards/traces/树净/merge-tree；笔记 `D:\Temp\probe1282\notes-1282.md`。
- **1301 停手回执**（lane-fmt，见 frontend-dedup 09:58）：旧 17 已修 9、余 8；换底后 NEW 尚无。

## 2026-12-31T10:01+08:00 1320 停手回执（D-1231-83；未交回，WIP）
- 宿主 run `43356-20261231095033` 已 `-Cancel` 收掉（`out/latest` 随 run 移除，checkout free）。树：HEAD `42d080f078`（枝 `lane/C-1216-1320-header-round-two`），底 `ae04ab8efa`，porcelain 0 行，未推；现有 3 笔：`953a785025` 首笔、`d9640d4bef` 第二笔、`42d080f078`（WIP 修补，待折回首笔恢复两笔）。
- 旧底 b1565 的 `-Changed`（09:36:36 跑完）：`total 10373 pass 10260 fail 39 skip 46 known 28`，`[NEW] 5`：`compile.cpp_timed timed`、`modules.debug_observation debug.format_failure_cpp_agrees`、`modules.tensor.axis_negative axis_position_by_backend`、`trans.cpp integer_widths_agree`、`trans.cpp rc19_seed70_builds_after_specialize`；同根因：生成 standalone C++ 缺 `Context`（首笔删 `func.h` 带入的前向声明）。
- 新底 `ae04` 那趟（`d9640d4bef`，未跑完已停）：`BUILD_SECONDS=257.4`、`BUILD_EXIT=0`、ccache hits=580 misses=246；7513 pass/14 fail 被停，无 SUMMARY；`compile.cpp_timed` 又缺 `NativeFunctionEntry` → 撤 `rt.h` 改法，改 `program_emitter.cpp` 生成前导自含 `camel/core/rtdata/func.h`（带 `Context` 与 `NativeFunctionEntry`），即 `42d080f078`，**尚未重建/重跑**。
- 已得新底 after 计数（d9640d4bef，修 earlier 时）：units 896 failed 0；func 146, rtdata 563, handle 54, resource_semantics 81, resource_types 742；清单 `D:\Temp\d1227\1320-nfinal-*.list.txt`。
- 余（放行/重启后）：①重建重跑新底 `-Changed`（验 `42d080f078` 绿、422 表 `[NEW] 0`）；②before 计数/计时与 after-rs 计时；③`42d080f078` 折回首笔（恢复两笔）；④四项检查、清临时枝/宿主临时目录 `.tmp/C-1216-1320`、notes/handback。

## 2026-12-31T10:02+08:00 1218 只读核结论（停手）
- 两条构造路：nvm `shaped_operators.cpp#runConstruction`、fvm/jit `fvm/bytecode_semantics.h#constructOf`；`struct.cpp:1725#__fill_value__`、`generic.cpp:1563`（折叠期）未点名；现成 profile/`--gc kind=count` 看不到 `std::vector` 临时缓冲（只数 Camel 分配器），需 host 堆计数；旧 allocprobe 未提交已丢。等决策者定量具口径（已报）。

## 2026-12-31T10:12+08:00 1246 第二笔提交 `4ac992b7e3`（基 ae04ab8efa）；问「python binding 2 new cases」
- lane-nvm-residual：第二笔已提交 `4ac992b7e3`（基 `ae04ab8efa`，未推；含 D-1231-80 四项 + docs 三页：`frontend.cn.md:109/115`、`modules-units.cn.md:39/68`、`design/modules/units.cn.md:146`）；第一趟 12 计划+4 检查（tier all）在构建机排队。
- 它问交回清单「python binding 2 new cases」何指（只留四字：新加两例 or `python_binding.session`/`python_generic.session` 两例读数）。已问决策者（问句+默认）：**默认加两例新用例**——同一 context 先编入口程序再 `Session.call`，普通函数/泛型函数各一例，钉「每程序一建图器」经 Python binding 也成立；已让 1246 按默认并行做，决策者另指则改。待 423 判词/落点后 1246 换底到新尖再交回。

## 2026-12-31T10:14+08:00 D-1231-87：1246 两例新用例+更正一句
- 两例新用例照默认：同一 context 先跑入口程序，再 `Session.call` 普通函数一例、泛型函数一例；泛型例再用另一类型调一次，最后回头重跑入口程序结果不变。**钉的是「建图器只有一个、每个程序各有自己的 ProgramAssembly」**，不是「每个程序一个建图器」（`one-builder.cn.md`/D-1231-80：`heldAssembly_` 与「为一程序另造建图器」都删）。已转 1246，用例 desc/注释/交回/docs 三页按此改，写反的改掉并单列。

## 2026-12-31T11:06+08:00 暂停令回执（1246）：HEAD `c3345dd555`；trip7 total 254/pass 139/fail 82/skip 33；残红根因与方向
- lane-nvm-residual：树净、无 run 在跑、已停手。枝 `lane/C-1216-1246-one-builder` @ **`c3345dd555`**（底仍 `ae04ab8efa`；**第二笔即最后一笔**，相对上版 amend 只多 +1 句文档 `frontend.cn.md`：「声明、建图与编码各由一个作用域对象…；规则实例的实例化与编码把入口程序的 ProgramAssembly 设为当前」；代码与 trip7 读数同）。
- trip7（run `20261231_104858_30252_f6xa`，tip `4d9118bfc7` 与现尖代码同）：构建成功；**total 254 / pass 139 / fail 82 / skip 33**（上轮 215 红，降了）；库与前奏能编过。**82 残红两类根因已定位**：① `RestFunctionNeedsExpansion`（`rules.cml:399` `algebra` 在 opt 自己的程序里展开）：单位是共享的，但单位顶层图/函数的 `outerGraph` 停在「第一次给它建根的程序」(entry root)，之后在另一个程序（opt::fold 等 own root）里建函数体时，`resolveDRefNode` 沿 outer 链只走到旧根、找不到当前 `programAssembly().root`。同类：运行时规则实例（`python_programs.ordinary` 唯一 guard，builder.cpp(90)）：scope 是 entry assembly，但共享单位图挂在上一 own 程序根下。② 解决方向（未改）：程序作用域生效时把共享的单位顶层图与顶层函数图的 outer **改挂到当前 `ProgramAssembly.root`**（并让 splice/encode 的根子图清单跟当前根走）；候选「enclosure 按单位是否在本程序闭包判」不行——`captureInto` 的 root guard 仍要求链到当前根，前者是根本。下游：opt.camel_passes 35、opt.camel_optimize 16、modules.rules_libraries 10、opt.camel_inline 6、opt.pass_params 5、python 4、block_body 3、pass_as_value 2、graph_pass_function 1。放行后从「共享图 outer 重挂当前根」接着改，再 amend + trip8。

## 2026-12-31T11:18+08:00 1320 暂停期间已折 2 笔：HEAD `0858706ea3`（`4d57f10f46` + `0858706ea3`，树同 `92cad7dba4`，原 4 笔备份 `tmp-1320-prefold`）
- lane-moved-witness：树净；`tmp-1320-nbase4` 留 `09b580490c`；`-Changed -ChangedBase 48137c2859`（423 表）`[NEW] 0`、before 计数（func 587/rtdata 563/handle 54/resource_semantics 742/resource_types 0/units 896 failed 0）已取；放行后只补 after 计数/计时与四检查，不再起其它。

## 2026-12-31T11:30+08:00 1320 交回（HEAD `0858706ea3`，2 笔；`-Changed` 对 423 `[NEW] 0`；after 计数与 clean 计时）；已排合并位 1 单枝编译批
- lane-moved-witness：树净、未推；枝 `lane/C-1216-1320-header-round-two` @ **`0858706ea3`**（`4d57f10f46`+`0858706ea3`，树同 `92cad7dba4`；基 `48137c2859`）；`origin/integration` 现 `ab88c22b85`，merge-tree 干净 `cc48b00a89`；临时枝全删、宿主 `/tmp/1320-*` 与 `.tmp/C-1216-1320` 已清；未碰 internal/work、program.h、inline accessors、program_emitter。
- `-Changed`（run `20261231_104736_17244_74jn`，423 表）：**`[NEW] 0`**；total 10397/pass 10265/fail 34/skip 46/skipped by build 39/known failures 52；四检查 4 run/0 failed/1 report-only（process-traces 报告项）。
- **after 计数**：units 896 failed 0；**func 149、rtdata 563、handle 54、resource_semantics 81、resource_types 742**。**before**：func 587、rtdata 563、handle 54、resource_semantics 742、resource_types 0（实测与先前预期 593→220–290、744→~90 不同；after func=146+3 个 `camel/rt.h` 用户）。**clean after 计时**：`BUILD_SECONDS=227.2`，hits 608/misses 218；func `sum_s 1430.5/151 objects/span 212.2`；resource_semantics `865.6/83/205.8`。**before clean 旧底**（同 fanout 587/742）：func `4992.1/628/595.4`、rs `5046.1/639/595.4`；新底 before 为 cache-warm（build 333.5 s，hits 582/misses 244）；**新底 clean before 在堆暂停时中止、未重跑**（交回已如实写）。
- **排批**：交 merge-seat-1 单枝编译批（落点判据：integration 尖 == 该批合并提交 sha 且第二父 == 0858706ea3；只编译不跑测试）；落定后关 1320 卡（--commit 落点）、解绑 83b8e0dd。

## 2026-12-31T11:20+08:00 关卡 C-1216-1320（559236fcc3）：落 559236fcc3（单枝编译批，61 文件，builds 1/203.3 s，merge-tree b10a127834 无冲突）；-Changed 对 423 表 NEW 0（total 10397/known 52）；after 计数 func 149/rtdata 563/handle 54/resource_semantics 81/resource_types 742，clean after 227.2 s；四检查 0 failed；树净。

## 2026-12-31T11:38+08:00 1320 落 `559236fcc3`（单枝编译批）；关 1320 卡、解绑 83b8e0dd
- merge-seat-1：**M = `559236fcc3467b8f90ade227b8da334ba960c719`**；`ls-remote origin integration` == M ✓；`cat-file -p M`：tree `b10a12783483cb7325ff5ba9a705bb41d0917b32`（= 预核 merge-tree）、p1 `976591b9aa`（= 现尖）、p2 `0858706ea3`（= 枝尖）✓；`559236fcc3 976591b9aa 0858706ea3`。`MERGE_EXIT=0`（11:14:05→11:19:57）；merged 1/skipped 0；**builds 1, 203.3 s**（真编译：steps=922、compile 492.8 s 合计、link 5.0 s；旧底预核 merge-tree b10a127834）；total 351.1 s；pushed yes（`976591b9aa6..559236fcc34`）。
- 读数：61/61 文件进构建（src/kernel 27、src/stdlib 19、src/compile 8、test/passes 6 自测、src/bindings 1；无 test/cases、无计划）；`-Wmissing-braces` 2 警告（literal.cpp:1229/1271，exit 0）；generated-file step skipped；guards 0/0；traces 3 commits/2 read/0 traces；moved 9227→9227（0/0/0）；`reading none`（不跑计划）；未起晋级；seat 树净。卡 1320 已关（--commit 559236fcc3），解绑 lane-moved-witness（83b8e0dd）。

## 2026-12-31T12:45+08:00 1326 进展（首笔 f57b71fe13 + 二笔 b19d809b82）；唯一新红 registry.verify_ops 是读者读不了 when/嵌套类型函数；扩读者待决策者定（默认 A）
- lane-stream-s3-fuse：首笔 **`f57b71fe13`**（`stack` 源码）、第二笔 **`b19d809b82`**（用例/文档/golden），树净。array_stack 计划四后端 + 慢层 gc 绿（修了 rows 间距）。docs 经 `-Generate`：stdlib-reference 912 条、camel-for-ai-stdlib-signatures、ast_hashes（删 `probe1326/` 后清探针行）。
- **rulesets 实为 keys 197/197、jvp 677**（不是 196/676）：call-head 规则双登（操作符 URI + 写法名，同 `tensor:sum_axis/1`+`sum_axis/1`）→ vmap +2 行（`array:stack/1`、`stack/1`）、jvp +2 头；golden 重录 215 行（只那 2 行）。要求按规则 29 单列依据（非放宽）。
- **`-Changed`**（基 `ae04ab8efa`，fast，`-Check ast-hashes,process-traces,check-doc-links,plan-fields,gate-static`；本次读的表是 **422 表**）：19 红、**NEW 只 1**：`modules.stdlib_registry :: registry.verify_ops` — `'stack' declares the result StackOf<A>, and array:stack registers match type A {...}` 停在 `case 1: the declaration's pattern Row[...Dims] when is_same::<A, Row[0]>() is not a type this checker reads`。**读者** `scripts/stdlib-reference.mjs#matchTypeVerdict`：(a) 不读 match-type case pattern 的 `when` 守卫；(b) 把 case 结果按文本比，而编译器把 `ZeroRows<Row>` 展开成 `match type Row {...}`（同函数）。现有慢探针 `registry.match_type_signatures_read` 覆盖读者。
- **判**：默认 (A) 扩读者（守卫一起比；类型函数套 binder 展开逐 case 比；加两种读法慢探针；改 plan desc），重跑 registry（fast+slow）、rulesets、array_stack，再 `-Changed` **对 423 表**（不是 422）；(B) 改 `StackOf<A>` 绕开读者——迁就工具，不取。因读者属量具/闸门（规则 24），**已报决策者定**；默认已开工、可回退。工具/读者改动放第二笔，首笔只含 `stack` 源码（首笔先交回、先合 → 起 1316）。

## 2026-12-31T12:55+08:00 D-1231-98：1326 走 (A) 扩读者、声明不改；只许更准不许更松；两条应判红探针；197/677 可；首笔单独对 423 读数，通过先合、registry 红在首笔就两笔一起合
- 决策者：走 (A) 扩读者，声明不改。条件：**检查只许更准、不许变松**——`when` 守卫**逐字比**；展开按类型函数代入后**逐 case 比**；**任一边读不了仍判红**。**探针四条**：两种能读的写法 + 两条应判红（守卫不同、展开后某 case 不同）。rulesets **197/677 可以**（call-head 双登是规则头本来的做法），理由写进用例说明。**首笔先单独对 423 表跑一次 `-Changed`**：通过先合、1316 接着开；**`registry.verify_ops` 红若首笔就有 → 两笔一起合**、不登记已知红。已转 lane-stream-s3-fuse。

## 2026-12-31T14:30+08:00 1326：车道切了 `lane/tmp-1326-first`（父 07aee892fd）做首笔单独读数——不合分支命名/绑定（插件报“不是任何卡”）；已令改名 `lane/C-1216-1326-first`、删 tmp 枝，首笔换底到现尖 c88795f9dd 再对 423 表读
- 现树 `refcount-base`：branch `lane/tmp-1326-first` @ `6b0eb84253`（父 `07aee892fd`；首笔同题 `Add a generic stack of rows…`）；`lane/C-1216-1326-array-stack` @ `fe6d587465`（两笔枝）。已令：tmp 改名为 `lane/C-1216-1326-first` 或删；现尖 `c88795f9dd`（1193 已落），首笔要单独合须换底到现尖；`-Changed -ChangedBase 48137c2859` 对 423 表；按 D-1231-98：首笔绿先合、registry 红在首笔就两笔一起合；报 reader/4 探针进度与两笔各含什么。

## 2026-12-31T14:10+08:00 1246 进展：guard 批修掉（共享图/实例图 outer 重挂 + 顶节点表），14 红变运行期 SIGSEGV，在追
- lane-nvm-residual（tip `f8b1c85b3b2a`，树净）：trip10/11/12 都是 168/53（同 8 组红）。已修 guard 那批：① 单位 builder 复用时代码保留上一程序 `currGraph_`（root）；② 模板 ownerGraph 是首个声明程序 root，之后程序在顶层实例化通用函数仍挂旧 root；③ 程序模块都已声明时 root 在 `buildClosure` 才建、scope 进时没法重挂 → 修：程序作用域生效时把 builder 当前图/owner 模板图重挂当前 root，`buildClosure` 建完 root 再挂一次；unit builder 使用/继承 assembly 时也重挂；④ 加根副本→单位顶层节点→最新根副本的 `canonicalTopNode`/顶节点表，splice 把旧根副本一并 remap。现 guard/`RestFunctionNeedsExpansion` 全消失，**14 红变运行期 SIGSEGV**（`opt.camel_optimize`/`opt.pass_params` 已复现：`rewrite.cmo`/`__concat_arr__`/原生 operator 调用里崩），疑共享图跨程序运行时数据/捕获重挂；正在小范围追。
- 判：先在 `opt.pass_params` 最小复现再定层；别在 1246 里顺手改运行期语义，若根因是另一层先报范围再定另开卡/收窄；交回要一次干净 trip 对 423 表逐名比 + remaining `assembly_` readers/旧路清单。

## 2026-12-31T14:25+08:00 1246 运行期崩溃收在图归属层内：`canonicalTopNode` 优先当前 assembly root 副本、capture 同规则、根子图清单随根搬迁；`opt.pass_params`+`opt.camel_optimize` 82/82 过，跑 12-plan clean trip
- lane-nvm-residual（tip `78baf4933e15`，干净，不推）：最小复现 `plain.cml std::opt safe_fp=true std::fvm`（entry-only，之前 SIGSEGV 在 `__concat_arr__`）定位：共享单位顶层值跨程序后，名字查询/capture 拿到“单位节点/另一程序的根副本”，建进当前程序图后编码/执行指错根。修法（在 1246 的图归属层内，不动执行语义）：`canonicalTopNode` 改成优先当前 `ProgramAssembly.root` 的副本（根还没 splice 时仍是单位节点、由 splice 映），capture 同一规则；根子图清单随根搬迁。`opt.pass_params`+`opt.camel_optimize` 两计划 82/82 过（reds=0）；正在跑 12-plan 全量 clean trip。

## 2026-12-31T13:55+08:00 1326 交回并排合并（三笔一起、按 D-1231-98）；1316 已告知准备（落点后换底新尖）
- lane-stream-s3-fuse：枝 `lane/C-1216-1326-array-stack` @ `706ad823e5`（底 `6a0d853799`；三笔 `884aea4b70` 仅 stack 源码 8 文件 +232/−9 → `a3f0f6db18` 用例/计划/golden/参考 15 文件 → `706ad823e5` 读者+探针+说明）；`lane/C-1216-1326-first` @ `884aea4b70` 只留读数不合。读数：两笔对 424（`-Changed -ChangedBase 6a0d853799`）`total 7365 / pass 7327 / fail 18`、**`[NEW] 0`**（18 红逐条在 424 表内、not_in_424=0）；`array_stack.*` 快层 19 例 + `registry.verify_ops` + rulesets 4 条 PASS；**首笔单独对 424 6 NEW**（`ruleset_index_agrees_with_the_transform`、`ruleset_index_table_is_the_whole_index`、`rulesets_rule_heads_twice_is_idempotent.fvm/.nvm`、`registry.verify_ops`、`frontend.ast_record_changed`）→ 按 D-1231-98 三笔一起合、不登记已知红。全层三计划 141/139/2（2 红为慢层已知：`registry.declaration_load_failure_is_an_error`、`registry.docs_complete`，在 `2026-12-30-daily-all-84e3abcefc-reds.tsv`）；`-Generate` 当前、ast 6730 检查 0 stale；规则 29：keys/looked 195→197、jvp 675→677、vmap golden 213→215（diff +2 行 `array:stack/1`、`stack/1` → `vmap_rule_stack`）、docs 生成件、ast_hashes 5 源行改+7 新行，未放宽；规则 30：`src/compile` 0 行。树净、未推；merge-tree 对现尖 `947a948168` rc=0 → `14ec233da0fed09d126cde2c5df48eca06f6b2e8`。已令 merge-seat-1 单枝编译批；落点出来关 C-1216-1326、放 1316。
- 1316（architecture，卡面：1273 余段② 元组与数组行式；用 array 泛型 stack 叠各行结果为整块、类型答平 `RowsOf`、删 `flatRowsOfNested` 与事后改签名；4 例补全类型标注再用 `vmap(h)(b)`/零行批；带回撤下的 1254 平值修复）已告知 lane-stream-s3-fuse：枝 `lane/C-1216-1316-tuple-array-shapes` @ `61aece6812`，树 `refcount-base`，1326 落点后换底新尖开工；基线 424 表。

## 2026-12-31T12:43+08:00 关卡 C-1216-1326（419305c76c）：落 integration `419305c76c0e`（三提交一起合：`884aea4b70`+`a3f0f6db18`+`706ad823e5`，p1 `947a948168`、p2 `706ad823e5`、tree `14ec233da0`）；单枝编译批 build 75.3 s（真编译 8/28 文件）、regen 42.1 s 无文件变化、guards 0/0、moved 9233→9241 +8；两笔读数对 424 表 NEW 0（18 红在表内）；首笔单独 6 NEW 按 D-1231-98 不登记已知红。

## 2026-12-31T14:10+08:00 1326 落 integration `419305c76c0e`；C-1216-1326 已关；1316 换底到 M 开工

## 2026-12-31T14:00+08:00 D-1231-111：1286 不派不合（等答复：它要往检查名单加两个文件）；1297 现不派（要安静机器）；下个空位给 1332 或 1330（1330 在 1329 落点后），再往后从 architecture 挑 1248 余项；1256 单枝合、1279 派人同意
- 现常跑 8（850/1269/1301/1316/1154/1246/1329/1279）；lane-p6-audit 空闲备用；1256 已交 merge-seat-2 单枝批。

## 2026-12-31T14:12+08:00 1246 进展（lane-nvm-residual）：换底 `8159fab714`，尖 `63aec5dc1799`（merge-tree `2f9de455962f`）；12-plan 干净趟（254 total/218 pass/3 fail=block_body 行/33 skip/4 checks exit 0，run `20261231_135742_36484_crm9`）；fast `-Changed` 39 红 vs 425 表：表内行 + 7 表外（`editview.view_value_is_not_an_int`、`editview.sec2_log_no_expected_type`、`table.readback_invalidation`、`pending_read.types_only`、`rule_identifiers.readback`、`imports.three_runs`、`modules.rules :: opt_saturate_rhs_from_an_enclosing_region` SIGABRT in buildEnvTables）；另修第二个 cache-warm 装配 bug（entry-only 单元共享图被拖进新工具程序根，现只重挂程序闭包单元）。回：交回前换底届时尖（1329 落点 `a61c8d2efea4` 之后）；7 表外红含新崩溃必须修完才交回；39≠34+7 请重列（表 36 行含 2 unread、fast 期望 32 红）；按 425 表逐名比。

## 2026-12-31T14:25+08:00 **D-1231-113：1286 改做法、可以派人了**（不再等两文件答复）：① 删 `runtime.graph_draft_ledger.never_rises` 检查连同 `baseline.json` 与 `check.mjs`（`handle_and_region_invariants` 行为测试保留；理由：按文件里写没写 GraphDraft 判、写成 `auto &draft = ….edit()` 的文件照样直连却不在名单，量写法不量依赖）；② 枝上已把调用方改走统一接口的改动照常合；只为躲开名单、接口没变好的退掉并逐条说明留/退；③ 真约束交接口：以后编辑只经 `GraphTransaction` 与 `GraphView`，`GraphDraft` 头进内核私有目录、外面包含不到、编译器保证、不另写检查——**决策者先出规格再开卡，1286 不做**。末句口径：**新卡不默认带扫源码的检查**；能靠类型、可见性、只留一个入口保证的改接口；确实做不到才写检查并说明每次跑花多少时间。
- **1286 卡面改写**（architecture/cards.toml）：do＝删 never_rises 检查（check.mjs/baseline.json/plan 该条）、留 handle_and_region_invariants、枝上改走统一接口的照合、只躲名单/接口没变好的退掉逐条说明、对 425 表 NEW 0、树净/底/尖/merge-tree/不推；done 相应改。
- **1286 派给 lane-p6-audit**（空闲位，架构线第 3 条；还差 1 到 4）：树 `count-mode`、枝 `lane/C-1216-1286-ledger-never-rises` @ `ba6bc465d7`（6 笔、底 `158b50dc1b`、落后 17；先换底 `e7f53b8bd2`）；另旧枝 `lane/C-1216-1286-graph-draft-ledger` @ `657d7b9d13`（1 笔、11h 前）先看有无新版没有的东西、取需要的 hunk 否则不用；自绑 dev/1286/count-mode。
- 枝上现有改动（ba6bc465d7 对底 158b50dc1b，25 文件 +125/−70）：`draft_graph_builder.{h,cpp}`、`builder_cache.cpp`、`captures.cpp`、`program.cpp`、`resource_owner.cpp`、`draft_view.{h,cpp}`、`gc_graph_view.{h,cpp}`、`graph_view.h`、`frozen_resource_owner.cpp`、`fact.cpp`、`module.cpp`、`jvp.cpp`、`loop_to_each.cpp`、`closure_expand.cpp`、`test/cases/runtime/graph_draft_ledger/baseline.json`、`test/passes/test/{edges,loop_collect,node_input_limit,reach_readback,resource_closure_revision,resource_views}.cpp`、`test/tools/facts/main.cpp`。
- 现状：`origin/integration=e7f53b8bd2`（1329 落）；426 在跑（job `20261231-061420-e7f53b8b`、钉 `e7f53b8bd2`、425 表、层 all）；develop `419305c76c0e`；常跑 8/8（850、1269、1301、1316、1154、1246、1279、1330）+ 1286 派入 = 9？——lane-p6-audit 原空闲，派入后 9 条常跑（堆 79% <83% ok）。

## 2026-12-31T14:30+08:00 **1286 旧枝按四问判（插件报 12.1 h 等超限）：不排批、不合、暂不删**
- `lane/C-1216-1286-graph-draft-ledger` @ `657d7b9d13`（1 笔，底 `78c3d05275`，20 文件 +92/−60）：① 是什么＝`Read the draft through its transaction, keeping two direct connections`——往 `runtime/graph.h` +12、`graph.cpp` +21、`cycle.h`/`draft.h`、`defunctionalize.cpp`/`rewrite.cpp`/`split_internal.h`/`vmap.cpp` 加直连入口，`baseline.json` +6/−1；② 还用不用＝**不用**：D-1231-49 之前做法（否了 graph.h 的 `draftCalleeGraphOf`/`draftProgramOf`，改走 `GraphView`/`draft_view`/`gc_graph_view` 统一入口），1286 已在后枝继续；③ 现役枝＝`lane/C-1216-1286-ledger-never-rises`（lane-p6-audit，换底 `e7f53b8bd2`、尖 `2df26daa3e`、9 笔＝6 重放＋`a76d0dba94 Delete the direct-connection ledger check`、`e90b3e35ad Drop the spelling-only edits made for the ledger`、`e704926ad7 Answer a draft anchor's program through the runtime interface`）；④ 处置＝旧枝不排批、不删（等 1286 交回落 integration 后确认无独有 hunk 再按清理删）。已让 merge-seat-2 读一眼记档、不起批；已告 lane-p6-audit 无需从旧枝取物（有非接口独有 hunk 则交回点名）、读数前把枝理成 1–2 笔。
- 注（14:32，merge-seat-2 只读确认）：`lane/C-1216-1286-graph-draft-ledger` @ `657d7b9d13` 只挂 ref、无 worktree，`is-ancestor 657d7b9d13 新尖` rc=1、未被重放；其两个自由函数直连入口是 `graphProgram(const Graph&)` 与 `calleeGraphOf(const Program&, const Graph&, gc_node_ref_t)`（旧做法，已被取代）。**现役枝尖 = `e704926ad7`**（9 笔：…`2df26daa3e` 为第 6 笔 14:18:12，后接 `a76d0dba94` 14:22:29 删检查、`e90b3e35ad` 14:23:07 弃拼写改、`e704926ad7` 14:23:33 尖；count-mode HEAD 同、树净）；对 `e7f53b8bd2` 31 文件 +132/−783（删 check.mjs 581/baseline.json 110，plan 21 行调整）；`calleeGraphOf(Program&,Graph&,node)` 已不在 `runtime/graph.h`（只剩 `GCGraph::calleeGraphOf`、`GraphDraft::calleeGraphOf`、两适配器 `calleeGraphOf_`、`CalleeGraphOf`），只留 `graphProgram` 作运行时接口（graph.h +5/graph.cpp +7，`rewrite/fact.cpp` 用它替 `dynamic_cast<const GraphDraft*>`）；旧枝改过而新枝 diff 无的 6 文件（日后核“无独有 hunk”看）：`captures.cpp`、`program.cpp`、`jvp.cpp`、`test/passes/test/{node_input_limit,reach_readback,resource_closure_revision}.cpp`。

## 2026-12-31T15:32+08:00 关卡 C-1216-1316（849f2ce174）：1316 合入首批单枝编译批 849f2ce174（基 f54972a273；p2 4e987e40f6；build 22.8 s；18 文件 +849/−156）；vmap 6 例四后端 24/24 PASS，-Changed 对 426 表 NEW 0，32 红全在表；AST 6742/0 stale、guards 0 above、traces 0；1317 由同车道接

## 2026-12-31T15:42+08:00 **1316 落点与 1317 派工**（D-1231-121）：1316 合入首批单枝编译批 `849f2ce174`（基 `f54972a273`、p2 `4e987e40f6`，build 22.8 s，18 文件 +849/−156）；卡关。1317 由同车道 lane-stream-s3-fuse 接（树 `refcount-base`，枝 `lane/C-1216-1317-loop-to-each-collectors` 从 `849f2ce174` 起，task-14；自绑已确认）：1273 余段③，多收集数组与反向归约循环；先复现 `grad_vmap_f_loop`/`vmap_grad_f_loop` 两例。

## 2026-12-31T15:58+08:00 **D-1231-124/125：1297 不派，空位给 P170；开 C-1216-1338**（architecture）：1297 要安静宿主、构建机上不做性能复测，空位不给它；先空出的架构位给 P170（条件结果两份枚举并成一份，小），850 落地后再给 C-1216-1331。P170 是两对枚举一起并：`ConditionProblem::Kind`（typed_tree.h）与 `WhenOutcome`（builder_types.h，`builder_call.cpp:3025-3053` switch 逐项翻译）；`OracleAnswer`（condition_oracle.h）与 `ConditionAnswer`（overload_resolver.cpp）。检查器写、建图器读，switch 删掉。现尖 `0921f13652`，开发槽 14/14 满；卡 C-1216-1338 已开（task-18 等空位），卡面进 integration 后再绑。`line.next` 已记。
## 2026-12-31T16:00+08:00 **1286 交回、第二批起、P170 接上**（architecture）：lane-p6-audit 交回 C-1216-1286：枝 `lane/C-1216-1286-ledger-never-rises` @ `851c7969d4`，基 `0921f13652`，2 笔，28 文件 +118/−778，树净；`-Changed` 读数 `21116-20261231153218`：total 11038 / pass 10895 / fail 31 / skip 60 / skipped by build 41 / known 52，`[NEW] 0` 对 426，31 红 31/31 在表；目标 `runtime.graph_draft_ledger.never_rises` 按 D-1231-113 删，`handle_and_region_invariants` 绿；AST 6742/0、guards 0 above、traces 0、规则 29/30 已列；旧枝 657d7b9d13 无独有 hunk，待落点后归档。**披露**：该 `-Changed` 选到 11038 条（整树快层），15:32–15:49 已跑完，早于 D-1231-126 的“选中等于整层即按整层”口径；按已完成收，并已告知决策者。merge-seat-1 已起第二批（1286 单枝，基 54ac4b5e1b），落点后按 1330 是否到决定再起一批或直接 427。P170：空出的架构位由同一 session 直绑 `C-1216-1338`（未 unbind），树 `header-stage3`、枝 `lane/C-1216-1338-condition-enums` @ `54ac4b5e1b`，task-18，architecture 现 3/4；卡与 line 记录在 `54ac4b5e1b`。
## 2026-12-31T16:02+08:00 关卡 C-1216-1286（15579c037b）：删 never_rises 检查、留 handle_and_region_invariants；-Changed 对 426 NEW 0（31 红 31/31 在表）；旧枝 657d 无独有 hunk；落 15579c037b

## 2026-12-31T16:22+08:00 **P170、1246、1317 进展；架构 3/4**（architecture）
- P170（lane-p6-audit，树 header-stage3）：两对枚举并一份——`WhenOutcome` 唯一声明移进 `typed_tree.h`，`ConditionProblem::Kind` 删、`builder_call.cpp:3025-3053` switch 删、`ConditionAnswer` 删而 21 处改 `OracleAnswer`；6 文件 +64/−100，提交 `063a0aeb9a`；换底 `15579c037b` 后尖 `42241ffa6d`（range-diff =、merge-tree rc=0、树净）；`-Changed` 选 29 目标/6405 例（非整层 11038），run 在跑。
- 1246（lane-nvm-residual）：D-125 #4 名册归 `ProgramAssembly`（`mutable unordered_map<const UnitModule*, UnitManifest> manifests`，随 program 消失）；`serial`/`manifestProgram`/`nextProgramSerial_`/`UnitManifest::filled` 删（0 命中）；读方 `unitManifests`/`programManifest`（→`buildEnvTables`/`environment*`/`reportProgramManifest`），填方 `fillUnitManifests`/`linkUnitBodies`/`unitManifests`；单位无名册。`7cac76dbb5` 上 fix3 7/7 PASS、RUN_EXIT=0、`[SUMMARY] total: 28, pass: 7, fail: 0, skip: 21`。D-126：35 文件 → `--changed` 10985/551 plans > 整快层 6946 → 不跑 `-Changed`，改点名 fast 3059/slow 156，跑完交回；427 不含它，`NEW` 留给落点后下一趟。
- 1317（lane-stream-s3-fuse）：新用例 2 例 + compositions 计划落枝 `e16c5acedf`（基 849f2ce174），四后端 8/8 红，代码未动；阻塞：vmap 拒 loop #23（状态对+扫描历史槽，需 loop_to_each 多通道）、#69 是 jvp 内联 array:sum 的 fold 正向循环（需 rulesets/jvp/transpose 给 sum 写规则）；继续做，红-first 不交回。
- 架构仍 3/4（1246、1317、1338）；1297 不派；1331 等 850 落点（车道/线安排待裁）。

## 2026-12-31T17:50+08:00 **1338 4a503/65818；1246 读数；1317 换底；1341；架构仍 3/4**
- 1338（lane-p6-audit）：4a503 run 19016：6452/6419/21/12，21=16 底红（1342/1343/1344）+5 旧已知（transpose_loop_condition_reads_state、open_shape_loop_round_counts.{nvm,fvm}、camel_inline.fs_copies_order、gpu_scope.placement_without_a_device）；1338 NEW 0；AST 6757/0、gate-static 13/13、traces 1（既有）、doc-links 0；换底 65818（尖 3c73a23188）重读 6452 中；交回发 seat-1（抄 seat-2）。
- 1246（lane-nvm-residual）：点名读数 4320/4294/18（6 在 426 表 + 12 底红 1342/1343），本体绿；负对照后交回；交回发 seat-1。
- 1317（lane-stream-s3-fuse）：新尖 1d5caba0c2（改写提交，读数/交回待核）；两例 known_fail 归 1341；交回发 seat-1。
- 1341（1317 余量/两例）：卡在 architecture；1317 卡仍开；架构 3/4（D-130 第 4 位不占）；1297 不派；1331 等 850。D-142：交回发 seat-1。

## 2026-12-31T17:58+08:00 **1317 §6 交回（loop_to_each 多 place 收集）；两例 known_fail 归 1341、1317 留 open**
- 1317 §6 交回（lane-stream-s3-fuse，树 `stream-s3-fuse`，枝 `lane/C-1216-1317-loop-to-each-collectors` @`5c11d6f350`，底 `4a503444db`；merge-tree 对 `65818f32aa` rc=0；树净，未推未并）：`loop_to_each` 多 place 收集循环（活读者判读、状态元组按成员拆通道、每通道一 EACH、未读历史/带丢、读者重接）；新 `vmap_loop_to_each_pair.cml`（`vmap(jvp(f))`，`rows 3x3 3x3`/`maxdiff 0.0 0.0`）四后端绿（run `20261231_170141_15256_vtxg`，14 条、pass 49 fail 0、backendsCovered=4）；`vmap_loop_to_each` 旧 13 例仍绿。
- 卡上两例**未绿、1317 留 open**：`grad_vmap_f_loop` 的 loop #23 已改写成 2 EACH，下一停点 `jvp_of_array::sum`/`array:elements`；`vmap_grad_f_loop` 停在 fold 正向循环 #69（标量状态+活 tape）。两例按 `known_fail`（四后端）点名、owner 写 "rules and vmap remainder (…)"（卡号 1341 写进新增行被 process-traces 拒，首试被拒已改；1341 卡 do/done 已列两例）；四后端确认 run `20261231_172724_15412_utn4`：total 16 pass 8 fail 0 known 8；nvm 确认 `tqzo` known 2。
- rules 试做证据（已撤，不在枝）：jvp `array:sum_f` 规则键 `sum_f` 需局部函数包 array 的 `sum` 才登记；登记后 `rule_templates.cpp:300` 断言 `Runtime graph 'array::sum64<f32>' ... prelude.cml fold env entry` → jvp 正向规则写不了 `#impl` 内核函数；vmap 还需 `tensor:shape`/`sum_stated`/`full` 三律；`transpose.cml#sum_stated_t`、`jvp_sum_stated` 已有。
- `-Changed` run `20261231_171432_7292_jg08`：1445/1388/5/52，`[NEW] 0` 对 427；5 红全在 427 表（loop_gradient.struct_weight nvm/fvm、open_shape_loop_round_counts nvm/fvm、transpose_loop_condition_reads_state）；AST +1（6745）、ast-hashes 0；commit trace 0、树 traces report-only exit 1（全树基线外）；guards 0/0、gate-static 0、plan-fields 0、doc-links 0；规则 29 无既有期望改动；规则 30 `src/compile` 未动；D-135 无删项。
- 排 merge-seat-1 编译批；**1317 卡保持 open**（done 的两带循环例未绿），1341 接两例；1341 路线与决策者定，设计级不派。

## 2026-12-31T17:55+08:00 **D-144 头文件牵连第二段开卡 1347；lane 接；1246 交回**
- D-144：卡 **C-1216-1347**（do：①draft.h/program.h/resources.h/context.h 先列包含者按只用句柄/接口/布局三类数，窄头/挪 .cpp；②graph.h 分读接口与布局两头（等 850 合）；③gir/builder.h 私有成员单用者移 .cpp；④收窄公开包含目录、layer-includes 归零后删检查；净行数不涨。done：前十各降一半或写理由；layer-includes 归零并删检查；改 graph.h 一处后构建机增量编译快一倍以上；fvm 热路径不慢（偏差一成内）；每步单独可合、报单元数；不用 C++20 模块/PCH；净行数不涨）。空出的 lane-stream-s3-fuse 接（先 bind dev/C-1216-1347；1346 暂留 1291 后）；第一步：四头各自包含者按只用句柄/用接口/用布局三类数，报一行后接着做；② 等 850 合；③ 避 1339 碰的四处；④ 收窄公开包含目录、归零后删检查。architecture 名额：lane-nvm-residual 交回 1246 后 unbind 被“走后剩 1”挡，lane-stream-s3-fuse 绑 1347 顶上，不 force。
- 1246 交回（lane-nvm-residual，枝 `lane/C-1216-1246-one-builder` @`379d18892c`，底 `44f539184d`，单提交，35 文件 +1220/−659，树净；merge-tree 对 `65818f` rc=0（`304af0f2`）；fast 4320/4294/18（6 在 426 表 +12 底红 1342-44），slow 13 计划 167/167；`-Changed` 未跑（D-126：35 文件→feat 目录 10985/551 > 整快层 6946）；AST/doc-links/guards/traces 齐；已发 seat-1 排下一批，落点后关 1246；task-7 complete；unbind 待顶名。
- 1246 归因：6 表内红为 3 block_body +3 transforms 同因；12 底红 blocks×4 归 1342（1330 `ee2033109e`），callback×8 归 1343（1154 `49e48a55f0`）；负对照 0c 12/12 复现（run xn8r）。
## 2026-12-31T17:58+08:00 **1347 第一步四头三类数；bind 等卡进 integration**
- lane-stream-s3-fuse 已从 `origin/integration@65818f32aa` 起枝 `lane/C-1216-1347-header-includes-2`（1317 枝不动，树净）；`oversight_bind dev/C-1216-1347` 被拒：“没有这张卡：C-1216-1347；刚开的卡先走快车道合进集成分支”（卡在 docs 批，18:00 推上 integration 后再 bind）。
- ① 首版数（启发式，逐文件复核在窄头时做）：draft.h 70＝句柄 27/接口 30/布局 13；program.h 173＝17/151/5；resources.h 48＝14/8/26；context.h 218＝15/110/93（context 计 `context_ptr_t` 别名；`vector<shared_ptr<T>>` 误计进布局）。接着：program.h 17 句柄→program_fwd.h、context.h 15→context_fwd.h，build-only 验编译后报单元数；然后 context.h 拆接口/挪内联、resources.h 26 布局、draft.h 拆小头；②graph.h 等 850 合；③gir/builder.h 避 1339 四处；④收窄公开包含目录、layer-includes 归零删检查；每步单独可合。
- lane-nvm-residual 的 1246 已交回（task-7 complete）；unbind 被 architecture 名额挡（“走后剩 1/2”，1347 未在 integration）；先待命，18:00 卡上 integration、lane-stream-s3-fuse 绑 1347 后重试；D-130 第 4 席不占，若仍拒按 D-130 报决策者后 force。

## 2026-12-31T17:50+08:00 **1338 65818 重读交回（NEW 16 全归 1342-44；1338 NEW 0）**
- lane-p6-audit：枝尖 `3c73a231883068e70368e672840a8ba3385f8d15` / 底 `65818f32aa`；range-diff `9bf..873f5a2b39` 与 `4a503..c3a84f945e` 均 = 新尖；merge-tree vs 65818f rc=0；树净未推；已发 seat-1（抄 seat-2）。
- run `20261231_172237_33416_vfzp`（对 427 表）：**6452/6419/21/12**；`[NEW] 16` = 全按 base 归因 1342×4+1343×8+1344×4（0c485 起、卡在 9ad），**1338 归因 NEW 0**；另 5 旧已知红在 427；21=16+5；与 4a503 跑红名单逐名一致；9bf 的 6405 只作 9bf 用、4a503 读数作废。
- AST 6757/0；gate 13/13；traces exit 1 只报（既有 1083、commit 0）；guards 0（294/84849，cap 300/85000）；doc-links 0；when/typecheck 27 快计划全过；12 skip 全 build；选择 248 计划/6452（非整层）。规则 29 无测试/计划改动；规则 30 旧名 0、枚举各一份、翻译 switch 删净；D-135 已点名（builder_when 自身求值属 1339，非翻译副本，未删）；D-145：4 趟全到 [SUMMARY]，无取消/未跑完运行。卡 1338/task-18 completed；绑位保留；不碰 count-mode。等 seat-1 编批。

## 2026-12-31T17:53+08:00 **D-147：1341 路线（vmap 带状态循环）已回执并派 lane-p6-audit**
- 决策者：1341 路线 = vmap 认带状态的循环（library.cn.md §4）；不做：不给 array:sum_f 写正向规则，不放开 rule_templates 对 #impl 的断言（skeleton.cn.md §2：有函数体函数不进规则集，变换进函数体）。先一步：从 1317 枝取回 `grad_vmap_f_loop`、`vmap_grad_f_loop` 两例源程序，在现尖跑、报各断在哪一句（子代理归因来自记录、未复现）。① shape/sum_stated/full 三条批量规则用 .cml（参照 vmap.cml reshape：shape 答一行形状；sum_stated 每行求和留批维；full 形状各行不同按名报错、值带批逐行广播），各一最小例可先单独合；② 条件不随行变的 LOOP 直接提升（状态带批，轮数/条件/遍历序列照旧，体同规则、仍一 LOOP；序列带批按轮取各行同一位置列；多收集槽同规则各自提升；交换前两维与 EACH 共用代码）；③ 条件随行/体有效应点名拒；④ 两例绿后看 vmap.cml ~714 的 array:sum_f 规则：按规格不该在，删后结果不变就删、明显变慢报数。判据：两例四后端与逐行一致；补零轮、两状态各一例；EACH 老例输出不变；②要改 loop_to_each 就停下说清（不该是必经之路）。
- 派工：空出的 **lane-p6-audit** 接 1341（bind dev/C-1216-1341；枝 `lane/C-1216-1341-vmap-stateful-loops` 起自第七批 1317+1265 落点，先只读预备）；卡 1341 do/done 已按 D-147 改；line.next 更新（1347→1341）；已回执 D-147、报决策者。

## 2026-12-31T17:57+08:00 **1347 单元 1 交回（b30d756048；rebase 到 1035e55152）**
- lane-stream-s3-fuse：枝 `lane/C-1216-1347-header-includes-2` 尖 **`b30d756048`**、基 `1035e55152`、1 笔 16 文件 +16/−15、树净；交回页 `D:\Temp\c1128\handback1347_unit1.md`；已发 seat-1 排批九。
- 冲突 1 处 `loop_to_each.cpp`（1317 改过）：保 1317 内容 + 本单元 `context.h` include；diff 复核只多/只换该行（一度误删 `mm.h`/`operator_semantics.h` 已修回 amend）；rebase 后 build-only run `20261231_175228_4792_9c25` exit 0、rebase 前 `7p0f` exit 0；guards 0 above baseline、trace 无、merge-tree rc=0（tree `04fc3fc5`）、无计划改动未跑计划；D-145 三趟失败 build 单列（2941/d8ex/m9um，编译红无计划红、已修）；**单元净行数 +1**（`loop_to_each.cpp` 自补 include），卡级“净行数不涨”留后续单元抵平。
- 单元 2 等批九落点后另起枝：context.h/program.h 接口面拆分设计 + draft.h/resources.h 句柄小样编译复核；②graph.h 等 850；③避 1339 四处；④公开包含目录/layer-includes。

## 2026-12-31T18:00+08:00 关卡 C-1216-1246（4677865482）：落第八批（379d18892c）；一个建图器收尾

## 2026-12-31T18:00+08:00 关卡 C-1216-1338（4677865482）：落第八批（3c73a23188）；P170 条件枚举并一份

## 2026-12-31T18:18+08:00 **1347 单元1 落 e119a924bc；D-151 ⑤⑥**
- 1347 单元 1（context/program 真句柄 fwd）随批九落 `e119a924bc`；1347 仍开。
- **D-151 ⑤（1341）**：`array:elements` 是无体原语，本就该有批量规则，用 .cml 写：每行展平、保留批维；并进第 ① 步（①变四条）。
- **D-151 ⑥（1347 单元 2）**：拆接口面按“谁常改”拆、不按类拆——先统计 `program.h` 近两周 53 次改动各动哪几段声明，常改段挪到少数单元用的头、稳定接口留下；`context.h` 同法；**热路径内联函数不挪进 .cpp**。单元 2 从 `e119a924bc` 起；只看统计先报。
- **D-151 ⑧**：名额下限已推 fsh-dev `856d756032`（arch 2、refcount 1）；快车道合后放行删 view。

## 2026-12-32T18:30+08:00 1347 单元 2 只读统计（lane-stream-s3-fuse）；拆法默认先图持有簇
- 法：`git log --no-merges --since=2026-12-17 -- <header>`；program.h 53 笔/74 段、context.h 28 笔/58 段；每 hunk 按声明锚归段，用户文件=全仓 src+test 含该词的文件数。
- program.h：env-table 簇（setEnvTables/adoptEnvironmentTables/ctor/envTables_/graphTableModules*/environmentTableOwner/setGraphEnvTables/graphEnvTables）17/53 笔、真用户 ≤9 单元；图持有/绑定/可达/闭包簇（traceGraphs/reachableFrom/bind*/heldGraph*/staticGraphRefs/holdClosureOf/closureProgramFor/pinHolder/madeRecorded_/rebind*/setMadeGraphs/recordMadeCommit/closureProgram_）≈38/53（宽口径）、≤11 单元；查表簇 21/53、≤12。三簇互叠。context.h 长尾（单段最多 4：noteFactsRuntimeProgram、programOfRuntimeGraph；LoadingModuleScope/sourceOverride/IdentityPaths 次之；Context 本体 2 笔）。
- 判读：program.h 热方法体几乎都在 program.cpp（setEnvTables/adoptEnvironmentTables/bind/dependencies/heldGraphs/valueTable/rootTable/calleeOf/implBodies 均只声明；traceGraphs 模板内联、ctor 内联）；头 churn 是签名/文档注释/数据成员/ctor 初始化表 → 内联挪 .cpp 对 program.h 基本无效（与 D-151 撤该计划一致）；要切断传递包含须按 program_hold.h 样式做伴随类+伴随头（如 ProgramEnvTables、ProgramGraphHold），Program 只持指针/前向声明，用它的 ≤9/≤11 单元改含伴头；ctor/context_/setContext 等留 program.h。
- 默认（已转决策者，D-151 ⑥“按谁常改、迁到少单元用的头”）：单元 2 先做 **B 图持有/绑定/闭包簇** 的伴随类 `ProgramGraphHold`（一枝一个伴随类、单独可合），再 A `ProgramEnvTables`；context.h 的 runtime facts 次之。② graph.h 等 850 落点；③ builder.h 避 1339 文件面；④ layer-includes 零照旧。完整表 D:\Temp\c1128\segdist_out.txt。

## 2026-12-31T18:40+08:00 D-1231-152 / D-1231-149：1246 收尾（1351）→删 view（1352）→图编辑差额（1353），均归 lane-nvm-residual
- D-152：单位的图归单位、不在程序间搬（one-builder.cn.md S3/S4）；1246 合入后收尾给 lane-nvm-residual（1246 的车道）先做，删 view 排它后面。现状：builder.cpp attachSharedGraphsToRoot 把共享单位的图从上一程序根摘下挂当前程序根、离开不还原；S4 计划净减 450 行、实际两件合起来净增 330。先写例复现（入口与遍库都导入 L，编过遍后取入口规则实例比较根的子图表前后；连续编两个共用 L 的遍），哪例有可见后果先报。做法①单位图永挂单位顶层图、父指针建成不改、程序根只装拼接段与入口调用；编码/规则实例/各遍问“程序顶层图”按单位闭包枚举；②删 attachSharedGraphsToRoot、rootSubGraphOwners_、三处 "__root__" 判断；rootTopNodes_/topNodeRoots_ 归 ProgramAssembly；③单位闭包遍历并一处（builder.cpp 149-182 与 program.cpp 1830-1857）；captures.cpp 88-101 查找与 142-160 诊断串删；④规则实例先查缓存、单位建图器指向当前程序的指针改作用域对象（异常见还原）；⑤查清规则实例能否在工作线程被要并写一句。判据见卡 1351。
- D-149（language）：图编辑收尾先删 view 再对其余差额；原则 11 节、reference/graph.cn.md 3、internals/passes-rewrite.cn.md 第 17 条为现行规格（final.cn.md 早稿，view/replace_input 以现行规格为准）。第一件独立先做：view 整个删掉（块外读图=带 uses graph 的普通调用，只交回算子名/形状/个数等事实；节点与匹配只在规则/edit 块）；opt.cml/graph.cml/rewrite.cml 与测试的 view 改写；parser/AST/检查器/建图器/格式化器/关键字表删净，旧写法按普通名读不留兼容。**先交清单**：每处 view 做什么、换成哪种、有没有现行写法接不住的（接不住的先报决策者，不自己加新写法）。第二件：图编辑其余差额，先对现行规格交差额清单再分段。卡 1352（删 view）、1353（差额清单）。
- 开卡 1351/1352/1353（architecture 1、language 2）；lane-nvm-residual 保留 1297 占位不先解绑、直接绑 1351；作 1352/1353 在 1351 之后。

## 2026-12-31T18:37+08:00 关卡 C-1216-1317（ade197056c）：loop_to_each 多收集数组落 integration（ade19705）；grad_vmap_f_loop/vmap_grad_f_loop 两例按 148dda 移 1341 续修

## 2026-12-31T18:40+08:00 关 1317；1352 的清单步骤派 lane-fact-query（只读）并行
- 关 C-1216-1317（落点 ade197056c6，loop_to_each 多收集数组落 integration；两例 grad_vmap_f_loop/vmap_grad_f_loop 按 148dda 移 1341 续修）——已在 integration 枝却开着的卡清掉。
- D-149 第一件的“先交清单”由 lane-fact-query 先做（只读，绑定 dev/`lane/C-1216-1352-delete-view`/C-1216-1352）：逐处核 stdlib opt.cml/graph.cml/rewrite.cml、测试、parser/AST/检查器/建图器/格式化器/关键字表的 view 用途与去向，列“现行写法接不住的”先报决策者；用 lane-nvm-residual 的 prep（D:\Temp\view-retire\prep.md + 133/27/::<F> 数据）；不动代码；删 view 的动手排在 1351（lane-nvm-residual 的 1246 收尾）与决策者裁清单之后；1353 差额清单同后。

## 2026-12-31T19:04+08:00 D-1231-155：链位由节点记着 → 开 C-1216-1354（architecture，排队等 D-136 等待边落地）
- 决策者：链位由节点记着，删掉靠猜的推断；等 D-1231-136 那几处等待边修好落地后放行（改同一批文件）。规格 docs/design/graph-model/model.cn.md 5.2 最后一条。
- ①节点加「链上的前一条」字段，同步边表不动；不另加等待标志（等待=同步前驱里不是链位的那些+按资源仍要等的链位）。每个写同步边的地方由写的人说清是不是链位（草稿写入口分「接在链上/加一条等待」，去掉整表写入）；建图器、规则施加、内联体首语句、GATE 占位边当场知道；region_roots.cpp 295–302 那处混在一起的要分开；draft_construct.cpp 对同一对节点去重保留链位。②克隆/融合/重建/解码原样搬运字段；进节点散列、规范形式；图块版本升一次。③删 chainPlaceOf（draft.cpp 584–689）、chainPredsOf（rules.cpp 479–518）的推断，以及各处自写的「接手链位的后继」过滤，合成草稿上一个动作。④执行计划与各后端不读它。
- 判据：源码净减；提交检查加「链位在同步前驱里且至多一个」换掉现有计数检查；内联后折叠那几例 + read_dependency、edges 计划全绿；至少补一例「一条边既是链位又是等待，删掉前一条后等待跟着重算」。
- 开卡 **C-1216-1354**（do 180 字/done 113 字）；architecture next 更新为「…1354 链位（等 136 落）」。门：D-136 等待边修复——能对上 1342/1343/1344/1340（批九/批十已落）；已请决策者确认是否另有未落卡。现 architecture 四枝俱在跑（1341/1347/1351/1352 清单），空槽即派 1354。

## 2026-12-31T19:06+08:00 1347 单元2 交回（ProgramGraphHold 薄伴头）入批十一；待补 -Changed
- lane-stream-s3-fuse：枝 `lane/C-1216-1347-program-graph-hold` @ `2885fbb1e6`（基 1fe9609b58，1 笔 25 文件 +296/−219、净 +77，树净未推）；伴头 `camel/runtime/program_graph_hold.h`（133 行）`ProgramGraphHold{Program*}` + friend；13 方法 + closureProgramFor 迁入；状态/ctor/copy/GC/updateRefs/queryable_/setContext/热路径内联与 Program::bind、查表留 Program；44 调用点、17 直接包含者；program.h 直接包含者 172→172；旧成员调用 0（5 处注释留给 850/②/避 transforms）。build-only `20261231_185437_44724_yzbr` exit 0；D-145 失败/未跑完：…_98r9（句柄小样未跑计划）、…_kvvv（build1 const this/kOwn）、…_fr7u（build2 rtdata 未限定）；guards 0、traces 干净；merge-tree vs 01e557730c rc=0（树 2c848a29dd）、e119/6cf46a 也 0。规则 29：无期望改动，3 处说明改名（adopt_chain.plan.toml:16 / retype.cpp / envtable main.cpp 注释，非放宽，D-151 ⑥）；规则 30：src/compile 仅 graph_encode.cpp 1 行调用语法+1 include，协议只在一处；D-151 ① 四项 N/A。
- **缺口如实报**：①句柄小样（draft.h 27/resources.h 14 候选换 fwd 头）首红且唯一确认红 `atomic_region.cpp`（incomplete GraphDraft），ninja -k 1 停首错 → 真句柄数未量出、不编数；严格静态筛仅 8 候选过（4 头+4 tiles cpp）；已裁：下一步逐头静态消费分析+失败驱动构建，不改构建工具（-k 0 属元层）。②净行数 +77（卡级 +78）未抵平，留 ④/A 清点，不删文档凑数。③缺 -Changed（规则 16）：已让车道在 01e557730c/e9cd 补跑。
- 入批十一（seat-2 已抄）；下一步 A ProgramEnvTables + context.h runtime facts；② 等 850；③ 避 1339；④ layer-includes 零 + 净行/包含目录账。

## 2026-12-31T19:08+08:00 D-1231-156：429 起（同意不等 1269）；1343/1340 阅过无问题；1354 放行 → graph-fuse 先 1156 后 1354
- 决策者：429 现在起，同意，不等 1269；钉的 e9cd3c7c23 核过，没有登记新红的表。1343 与 1340 代码读过，照规格，没有问题。lane-graph-fuse 先把 1156 的 `uses *` 例补完交回，再接刚放行的「链位由节点记着」（它就是这批文件的作者）。
- 1354 放行（D-155 的门随 1343/1340 落地而开）；lane-graph-fuse 改绑 1156（枝 lane/C-1216-1156-uses-star，树 fn-values-r2），1156 交回后即接 1354（枝名以 1354 起；规格 docs/design/graph-model/model.cn.md 5.2 最后一条）；1192 转 lane-refcount-c1b。

## 2026-12-31T19:32+08:00 1347 单元2 -Changed 旧底作废（187 NEW 全 1356 族）；支尖 1ea343290c；A 在办
- lane-stream-s3-fuse：枝 rebase 到 e9cd3c7c23（代码同 01e5577），新尖 1ea343290c（含 pre-push headers 修正：program_graph_hold.h SPDX 后补空行；headers 24 文件全过，hook-count 0）。-Changed e9cd run 20261231_190910_35108_ohn6：481 plan 文件/10179 fast 条目，211 红、187 new vs 427（modules 114、opt 41、compile 39、runtime 5、transforms 5、gpu 3、其余各 1）；[LIBRARY] analysis/hot/opt 不编译、edge invariant = 1356 形态，非本单元改动面——判读数作废、不改代码；merge-tree vs 01e5577/e9cd rc=0 保留。等 1356 落点在新尖重跑 -Changed 再报选区/NEW；其间做 A ProgramEnvTables（只动 env-table 簇 + program.cpp/8 调用文件，避 1339 四处与 850 graph.h 面）。

## 2026-12-31T19:40+08:00 1354 第一步并入 D-161 ②：删 callTakesHandleByType（effect-facts 第 1 节）
- 1354 卡 do 改为：①删 callTakesHandleByType：调用访问取被调者声明读写，容器内句柄记图句柄类任一个，仅无声明才读写一切，删 1356 区分；②节点加「链上前一条」；同步边写入口分接链/加等待（各处）；克隆融合重建解码搬运、进散列/规范形、图块版本升一次；删 chainPlaceOf/chainPredsOf 推断与后继过滤；执行计划/后端不读。done 加：analysis/opt 的 op_text、ports_of 无读等读的边；编辑块先写后读一例四后端仍对；标准库全编零失败。
- 次序：1356 交回→单枝批→430→1156 uses * 例→1354（②第一步；做完删 1356 的 sync=false 区分）。规格：design/evaluation/effect-facts.cn.md 第 1 节（说不清只到那一类为止，读写按被调者声明）。

## 2026-12-31T19:45+08:00 1347 单元3（A ProgramEnvTables）独立枝 477e163ce5，build 绿；不并批十一
- lane-stream-s3-fuse：独立枝 `lane/C-1216-1347-env-tables` 从 03c81f4920 起（不叠单元2；批十一仍只 1356 单枝；批十二才排 1347 单元2 `lane/C-1216-1347-program-graph-hold`@1ea343290c + A）。A 尖 477e163ce5，1 笔 14 文件 +146/−90（净 +56）；新伴头 `camel/runtime/program_env_tables.h`（59 行，fwd-only，ProgramEnvTables{Program*}：setEnvTables/adoptEnvironmentTables/environmentTableOwner/graphTableModules()/recordGraphTableModule）；envTables()/epoch/note 与 graphTableModules_ 留 Program；friend；16 调用点/9 直接包含者；program.h 包含者 172→172；旧成员调用 0；10 处旧名注释随改（context.h/env_table.h/graph_manager.h 仅注释）；envTables()/ctor/copy/GC/updateRefs/setContext/热路径未动。build-only run 20261231_193503_47264_vc2z exit 0（基 03c81f4920 dirty 11 files，编译 196.5 s；首次 build 因 camel-remote 工具过期拒，rebase 到 03c81 后正常）。guards 0 above baseline；traces 净；merge-tree vs 03c81f49 rc=0 tree 65928374ab。规则 30：src/compile 只 builder_env(2)+builder_cache(1)+graph_encode(1) 调用语法/include，无逻辑改动。交回页 D:\Temp\c1128\handback1347_unit3_env_tables.md；单元2 页更新（尖 1ea343290c、作废读数、merge-tree vs 03c81f49 tree 677a3236a0）。
- A 的 -Changed 与单元2 同理旧底（无 1356 修）作废；等 T 各枝 rebase 到 T 重跑。下一步 context.h runtime facts 伴头另起独立枝（只读分析：noteFactsRuntimeProgram 4、programOfRuntimeGraph 4、programOfEnvTable 1、pin/unpinRuntimeProgram、publishRuntimeProgram、forEachRuntimeProgram；调用者约 30 文件）。

## 2026-12-31T19:55+08:00 1341 加 ⑤（D-163）：数值转换按算子记录“逐元素”性质一条规则接整族，并进 1341
- 1341 do 改写（195 字）：①shape/sum_stated/full 批量规则用 .cml；②条件不随行变的 LOOP 直接提升（状态带批、仍一 LOOP；序列按轮取列）；③条件随行/体有效应点名拒；④看 sum_f 删否；⑤数值转换按算子逐元素性质一规则接整族（ltof/itof/i8tof32…），被盖旧律删、缺记录补、形状 row_extents；不写 jvp、不放开 #impl。LOOP 前后由车道定。

## 2026-12-31T19:59+08:00 1347 单元4（context runtime facts）交回；1356 交接齐、批十一起；1352 笔一进展与 schema 缺口
- **1347 单元4**（lane-stream-s3-fuse）：枝 lane/C-1216-1347-context-runtime-facts @ bcbfd9b71d（从 03c81f4920 起，不叠单元2/A）；1 笔 43 文件 +372/−206（净 +166）；树净、未推；交回页 D:\Temp\c1128\handback1347_unit4_context_runtime_facts.md。新头 camel/core/context/context_runtime_facts.h（94 行，fwd-only，ContextRuntimeFacts{Context*}）：programOfRuntimeGraph、programOfRuntimeGraphForFacts、programOfEnvTable、noteFactsRuntimeProgram、forgetFactsRuntimeProgram、publishRuntimeProgram、forEachRuntimeProgram、pinRuntimeProgram、unpinRuntimeProgram 9 方法；定义迁 context.cpp；runtimeGraphMgr_/closureProgramCache_ 状态与 reserveProgram/entryProgram/factsStore/graphIds 等留 Context；friend。82 调用点（76 跨文件+5 context.cpp lambda+1 reinterp st.context->）、38 直接包含者；context.h 包含者 205→205；旧调用 0；Context::X 旧名注释 7 处随改（含 plan 1 处，规则 29）。读数：build-only run 20261231_194906_45224_g6g0 exit 0（基 03c81f4920 dirty 40，build 257.5s）；guards 0 above baseline；traces 43 文件/66 注释行/1 commit 净；merge-tree vs 03c81f4920 rc=0 tree 0e9b17263a。规则 30：src/compile 仅 rule_templates.cpp 1 调用+include、无逻辑；旧路 0。D-151① 点名（autodiff 3 文件 + transforms 9 文件，均只改调用语法+include；rulesets 未触）：feat/transforms 整目录 + feat/modules 全部 autodiff 计划 + compositions 四后端。静态消费分析：37 个原含 context.h 的调用文件中 8 个 interface-only（graph/handle、std/stats、tiles/graph_regions、transforms/lift_shape、reinterp_walk、split_recursion、transpose/entry、test/program_identity）可只含伴头，其余 29 另用 Context 其它成员（表 D:\Temp\c1128\ctxfacts_consumers.tsv）。卡级累计（1+77+56+166）+300 未抵平，如实记。三枝（单元2 1ea343290c、A 477e163ce5、C bcbfd9b71d）互不依赖；T 到后各 rebase + -Changed 重读，不叠枝；批十二先 unit2+A，C 随后同卡入。
- **1356 交回齐、批十一已起**（21:12）：末尖 570aef11c1（44e1543834 + 570aef11c1）；D-161① 四后端 run 20261231_195333_41044_sogg 18/18 PASS（edit_write_then_read.nvm/fvm/jit/prl；输出 after_write=1/before_next=0/after_second=1/result=9）；树净；merge-tree vs 03c81f49 rc=0 tree dd59bf85deb3；guards 0；traces 2 commits/0 with traces；doc-links 54 docs 0 broken；570aef 的 -Changed/ast-hashes 在跑后补。已令 seat-2 起批十一（不论 -Changed，test-only 且新例四后端已绿）；落点 T → seat-1 起 430（起前 pre430 两道闸：placement.cml 与 optimize.cml 已在 44e154 上实跑通过）。
- **1352 笔一**（lane-fact-query，tidy-775，未提交）：乙+describe+same 已实现；新计划 test/plans/feat/modules/graph_describe.plan.toml（no_op_edit_returns_original、describe_reachable）四后端 8/8 绿；same=原生图身份；describe 交 GraphFacts（root+可达、规范序、下标互指、一次遍历、无句柄）；库红是 1356 底上的。**schema 缺口已报决策者**：NodeFact 字段 type、sync 是 Camel 关键字，CML 记录不能声明、n.type/n.sync 解析失败（KeywordAsIdentifier/KeywordAsName）；graph.cn.md 5.3 正用这两个名字；lane 未改名/未加字段（原生注册结构即 schema 原文）、测试用动态键 n.['type']/n.['sync']。lead 默认保持原生 schema 原样、测试/笔二用动态键，待决策者裁（改名或语言加转义会影响笔二 141 处改写与文档示例）。

## 2026-12-31T20:30+08:00 1347 单元2 T 重读交回 @c9bdee1bf0（NEW 0）；单元 A 已 rebase 正在读
- lane-stream-s3-fuse：单元2 枝 `lane/C-1216-1347-program-graph-hold` 尖 **`c9bdee1bf0`**（T 上 1 笔，25 文件 +297/−219 净 +78，rebase 无冲突，树净）；merge-tree vs T rc=0 tree `244b133dbe4b`；guards 0、traces 净。`-Changed`（对 427 表）run `20261231_200642_50140_djv4`：481 plan 文件 / 10183 declared entries 全 starting（fast, release），**24 红全 427 表旧红、`[NEW] 0`**（transforms 3、camel_inline_order_edge 1、tiles 1、graph_read_facts 1、onnx 3、index_semantics 1、onnx_loop_collect 5、graph_inline 1、autodiff_library_reverse 2、block_scheduler 1、block_identity 1、inline_cycle 1、block_body 3）；build exit 0。判词行：可入批十二。A 枝已开始 rebase T，C 随后。

## 2026-12-31T20:46+08:00 开 1363（one-builder S5，nvm-residual 交 1351 后起）；1347 A 交回 @5d693e7712；1235 前置 S5
- **D-174 核对**：P170 已随 1338 落 `3c73a23188`，无剩余活；D-169 的 1360 是同一件事，已关（defects 记）。**1235（去重线）卡面前置 one-builder S5（单位＝调用图 SCC）未开卡/未做**：`9a31304a87` 上 `gir/program.cpp#Builder::buildUnits` 仍按模块 DFS 处理环，Tarjan 只在 `builder_template_facts.cpp`。→ **开 C-1216-1363（architecture）**：S5＝buildUnits 改 SCC、推断按单位；`EffectAnalysis` 改独立类（按单位构造），并入 `builder_resources.cpp`、`layRegionWriteEdges`；先写 `one-builder.cn.md` L85 的 `UnitGraphEffect` 用例。排 lane-nvm-residual 交回 1351 后起（one-builder 是它的线，S3/S4=1246）；S5 落点后 1235 由 lane-kernel-tidy 接（1348 落点后、不抢现有车道）。已告 DM 为默认排法。
- **1347 单元3 A（env-tables）T 上重读交回**：枝 `lane/C-1216-1347-env-tables` 尖 **`5d693e7712`**（T 上 1 笔，14 文件 +146/−90 净 +56；rebase 无冲突；树净未推）；merge-tree vs T rc=0 树 `990253b004221afa06d101c18b94eebd4ce16109`；guards 0、traces 净；**-Changed run `20261231_202644_14284_y8l8`**：464 plans / 9986 entries，**24 红全 427 旧红、NEW 0**（transforms 3、opt.camel_inline_order_edge 1、modules.tiles 1、graph_read_facts 1、onnx 3、index_semantics 1、onnx_loop_collect 5、graph_inline 1、autodiff_library_reverse 2、block_scheduler 1、block_identity 1、inline_cycle 1、block_body 3）；exit 1 因旧红。→ 批十三候选（批十二正编不插）。C（context-runtime-facts）rebase T→-Changed 在做。

## 2026-12-31T20:55+08:00 不做 C-1216-1363：S5 并入 1235 同枝先做：1235 卡面已写前置 one-builder S5（单位=调用图 SCC）；lane-fmt 绑 1235 起，S5 第一笔交回，1363 撤

## 2026-12-31T21:15+08:00 1347 单元2 随批十二落 T12（`082d00f25a`）；A 换底 T12 解五处重叠；C 在做
- 批十二（T12 `ee1ceb1f9e`）合 **1347 单元2**（`082d00f25adf`；program graph hold）；1347 卡保持开（A/C）。**A `5d693e7712`** 对 T12 merge-tree rc=1，撞 `graph_encode.cpp`/`program.h`/`draft_session.cpp`/`program.cpp`/`shared_table.cpp`（与 u2 落地的重叠）→ lane-stream-s3-fuse 换底 T12、取 u2 版本 + A 的 hunk、重跑读数后重交回（批十三）；**C**（context runtime facts）在做。批十三预检：1283 `75c230f1df` 净；1354 第一步在补读数；1341 在办；1351 在办。

## 2026-12-31T21:28+08:00 1354 第一步：缓存命中路径未修好（预生成缓存被路径拒→源码重编）；1347 并入 1216 的 graph.h 四函数
- **1354 第一步（lane-graph-fuse）**：见 release 同日条——预生成 	iles.cmc 因 record 依赖路径≠安装路径被 cache 拒→源码重编；同一安装运行期写 __cmc__ 后 	iles::gpu(0) 命中即红。-Changed 与合并核对等缓存结论后再发；本提交内补缓存命中路径（若与 step1 同根因：声明模式/访问在记录读回丢了→记录里带上并在读回用）；读数须含「运行期写 __cmc__ 后二次 supported 绿」；22:00 前补不动须报根因+范围。seat-1 查 20:14 F 绿是否有运行期写缓存记录。
- **1347 并入 1216 余留（D-1231-184 三）**：1216 往 graph.h 加的四函数只 acts.cpp 用→挪单独小头文件，并进 1347（已告 lane-stream-s3-fuse；交回单列/下一单元）。

### C-1216-1347C 交回收下（lane-stream-s3-fuse，2027-01-01 18:05）
- 枝 `lane/C-1216-1347-context-runtime-facts`，尖 `b1ed1e0510`（基 T15 `d8b95a32e3`），43 文件 +384/−209 净 +175，树净。
- 读数：run `20270101_165107_29904_vg5i` exit 1；503 plans/10511：10427 pass / 23 fail / 41 skip / 23 skipped-by-build / known 20 / re-run 3/3 passed；**23 红 = 22 条在 430 表 + 1 条 T13 底红 1389（C 的 NEW 0）**；AST run `20270101_171455_37116_ckyh` exit 0；guards 0/0/0/0、traces 0、headers 0、doc-links 0；merge-tree 对 T15 rc=0 树 `56919e6d...`；点名 compositions 四后端 + `autodiff.two_loops` 四后端 PASS。页已更新（T15 读数/换底/1389 单列）。进批十四；车道转 1370，D 单元 `a69df79053` 排在 1370 之后。
## 2027-01-01T20:10+08:00 1341 未绿交回（止损）：卡点=split 无逐行 EACH 读法 → 续在 1341
- **1341 交回**（lane-p6-audit，枝 `lane/C-1216-1341-vmap-stateful-loops`，HEAD `dc97020fde`，未 rebase 到最新尖；树净）：两笔——`da5e4be4f1` transforms.vmap（host 状态按源图+ref 键入 `SourcePlace`、`sourceConstant_` 每图一份；成对数组元素 loop 空间保持 `std::struct/zip`；terminal record 直接读 lifted loop 不再打包构造）；`dc97020fde` transforms.split（terminal record 切割两半种子：前半把 tangent 投影种到本半 value 目标、后半把 value 投影种到 tangent 目标、计数种成 `len(tape)`；不改则边校验/类型不符）。
- **进展**：`split(vmap_of_jvp_of_prelude::fold)` 现建成并通过边校验（`forward=2338 backward=2339`，`states=1 tangents=1 tape=3 invariants=1`）；旧拒绝消失。**当前卡点**：`split(vmap_of_jvp_of_f) skip=forward construct=a port`（node 4）——`vmap(jvp(f))` 含 vmap 提升出的两个逐行 EACH（kind 16，值支/切向支，`f32[][]`，各有轮次端口+body 区），`Half`/`nodeCaseOf` 无 EACH 读法（`node kind 16 has no reading in the plumbing tier`），直切走 EACH 轮次端口被拒。**裁**：续在 1341、不另开卡（两目标必经前置；`dc97020fde` 留枝并在 R29/30 单列；若最终是 split 通用规则交回时再评拆卡）；`Half` 加 EACH 读法（复制 EACH、空间输入、body/cond 区按带新端口重建、前半取 pair 值支）；先目标 1 `grad_vmap_f_loop` 再目标 2 `vmap_grad_f_loop`；20:15 止损。未做：四后端、`-Changed`、D-151①、AST/金样重录（`vmap.cml` 改动后 `vmap_index_table.txt` 未录）、merge-tree、rebase、④/③ 项。
- **1348 修验**（lane-kernel-tidy）：`fs_copies_order` 在 1348 枝（replay `f7dd8fbc8b`+fix `33ce1c46bb`，`typeEqualsIgnoringResources`）回 **exit-1 语义红、无 SIGABRT**；旧底 `cc9579f149` `-Changed -Tier fast` 6470=6453/5/12 **NEW 0/无新崩溃**；已 rebase 到 `23f053bd1e` 干净（只 4 文件），新底 `-Changed` 在跑。`blocks.try_boundary_box` 属 850B（`083db807d19`），非 1398 条目。
## 2027-01-01T21:55+08:00 1351 交回（批十六候选）；nvm-residual 接 1399
- **1351 交回**（lane-nvm-residual）：`lane/C-1216-1351-unit-graphs`@`a196ff6cc3`（底 `90329823b4`，5 笔 `5af7409c1d` `09bf1786e6` `79076767b0` `109c91eee4` `a196ff6cc3`；rebase 干净，range-diff 1/3/4/5 `=`、2 仅 `ownerUnitOfGraph(builder)` 适配；树净）。读数：4 计划四后端 163=161/2（two_loops 旧红）；bindings 4/4；AST 6785/0 stale；guards 0；traces 5 笔 0；doc-links 54；merge-tree 对 `ed2d7204a3` rc 0；`-Changed -ChangedBase 23f053bd1e` 43 plans 10207=10164/16/27 **NEW 0**（16 红全 432 旧表；对 T14 20 红：12 仍在、8 已绿）。→ **批十六候选**（现 4 条齐：1390、1373、1156、1351；等 1235-2/1404/1370 中一条起批）。
- **nvm-residual 下一件：C-1216-1399**（defects，绑 dev/1399/`lane/C-1216-1399-release-reparent-guard`/`tools-buildcheck`，从 `94a93cada5` 起）：Release 下 `operator<<` 对已有父亲的节点静默改父（Debug 才 ASSERT）；1337 起 Release 解析含 pack 的 rule 模块静默挪父无错 → 加 Release 侧 GUARD 或按名拒，不靠 Debug 断言；先写例看现状。
## 2027-01-01T20:01+08:00 关卡 C-1216-1354（882d814570）：1354 第一步随批十五落（merge 882d814570；删 callTakesHandleByType、调用访问按被调者声明读写、容器内句柄记图句柄类任一个、链上前一条等）；A 形余项（克隆搬运/执行计划后端不读/删推断）承 C-1216-1410，等 1400 落点

## 2027-01-01T20:03+08:00 关卡 C-1216-1351（31548da36f）：批十六落 07542b5f9b（merge 31548da36f，枝尖 a196ff6cc3）：单位图永挂单位顶层图、程序根只装拼接段与入口调用；删 attachSharedGraphsToRoot/rootSubGraphOwners_/__root__ 判断；-Changed 10207=10164/16/27 NEW 0；四计划 163=161/2；bindings 4/4；AST 6785/0

## 2027-01-01T22:05+08:00 1351 关卡；1354 关、余项开 1410；1341 止损
- **1351 关卡**（批十六 `07542b5f9b`，merge `31548da36f`，枝尖 `a196ff6cc3`）：单位图永挂单位顶层图、程序根只装拼接段与入口调用；删 `attachSharedGraphsToRoot`/`rootSubGraphOwners_`/`__root__` 判断；闭包遍历并一处；`-Changed 10207=10164/16/27` NEW 0；四计划 163=161/2（two_loops 旧红）；bindings 4/4；AST 6785/0。
- **1354 关**（第一步随批十五落，merge `882d814570`：删 `callTakesHandleByType`、调用访问按被调者声明读写、容器内句柄记图句柄类任一个、链上前一条等）；**余项 A 形开 C-1216-1410**（`--after 1400`；克隆搬运/删除 `chainPlaceOf`/`chainPredsOf` 推断/执行计划后端不读/`op_text`、`ports_of` 无读的边/链位检查/内联折叠/删前一条后等待重算）→ **1400 落点后交 graph-fuse**（卡号改 1410，`lane/C-1216-1410-chain-place-2`，树 fn-values-r2）。
- **1341 止损**（lane-p6-audit，20:15 前交回；`lane/C-1216-1341-vmap-stateful-loops`@`a6bfb7efbb`，树净，未推、不合并）：未绿。`a6bfb7efbb` = `38737bbe32`（split：被半读到的重复=EACH 复制，通用规则）+ `a02971989d`（vmap：tuple 分支按成员 choice，通用规则）+ `a6bfb7efbb`（`swap_rounds_rows` 改逐行 `at`+`stack` 使 helper 可转置）。卡点：① `grad_vmap_f_loop` transpose 拒 `call-value-computed-by-the-body`（`swap_rounds_rows(rounds, rows)` 的 `rows` 为体算值，node 11）；② `vmap_grad_f_loop` vmap 循环提升只收标量/数对轮元素（`a loop whose rounds take a value that is not a row of the batch`）；③ 二次 vmap 含 EACH 图：`eachOf_` 未命中（`node kind EACH has no reading in the elementwise tier`）。1341 保持开着、枝留证；是否续做待决策者；p6-audit 接 **1408**。
## 2027-01-01T22:12+08:00 D-0101-27 派卡 1411；D-0101-28 ③④ 派卡 1412
- **D-0101-27**（图编辑接口第一步）：开 **C-1216-1411**；条件"1301、1269 落点后"已满足（1301 落 `9bf191c9e7`，1269 落 `ee1ceb1f9e`）；**等下一条车道空出来**（现 14 车道全在办；候选 lane-p6-audit 1408 交回后），绑定 dev/C-1216-1411、枝 `lane/C-1216-1411-…`、树 header-stage3。开工先量优化流水线总时间与大模块建图时间两处基线，试点 `src/stdlib/transforms/fold_loop.cpp` 与 `vmap.cpp`。
- **D-0101-28 ③④**：开 **C-1216-1412**（`--after 1398`；lake-kernel-tidy：1398 交回后接）。
- 1341 仍开着（枝 `a6bfb7efbb` 留证，三卡点）；1354 已关、1410 等 1400。
## 2027-01-01T22:25+08:00 D-0101-29：1341 重起拆三卡（1414/1415/1416）＋通用规则改动 1417
- 决策者：1341 重起、不急，排 1411 之后或批十七后有空位接；**一次只解一个卡点、各自成枝各自合**，不再三绑一起等全绿：**1414** eachOf_ 未命中 → **1415** 提升只收标量与数对 → **1416** swap_rounds_rows；两处通用规则改动（`38737bbe32` split 复制 EACH；`a02971989d` vmap tuple 分支按成员 choice）另开 **1417** 单列先报决策者要改什么，等认。
- 旧 1341 枝 `a6bfb7efbb` 留证不合并（9 笔，多于 8 笔提醒：不压枝）；三卡都不从它接着做（各自起新枝，从届时最新尖）。
## 2027-01-01T22:32+08:00 D-0101-30：1417 改残差 EACH；1418 新开（vmap 元组分支逐成员）
- **1417 按裁重写**（原"每半各复制一份 EACH"**不收**）：`skeleton.cn.md` 第 4 节只有一条规则——后一半读到的前一半的值都作为残差越过切口、不重算；EACH 那一行写明与循环相同，每轮一个元素的数组。整份复制会让后一半重算前向、体里有效应时多做一次。**对的形状**：前一半的 EACH 算原值并把每轮残差作为收集输出交出；后一半另一个 EACH 只含线性部分、第 t 轮读第 t 个残差；两个 EACH 可以，但不是同一份的两个副本；做法同 `cutLoopGraph` 对循环做的一致、能共用共用、不另起一套；**单独一枝一卡，排 1414 前**（依赖：第二遍 eachOf_ 要见的是"前向 EACH+残差"形状）。例：EACH 体里昂贵或带打印的前向步骤求导后只执行一次；四后端对有限差分。
- **1418 新开**（② 收）：vmap `closeBranch` 对元组分支逐成员选择——递归到叶子（元组套元组、结构体成员用现成按结构展开的函数，不另写）；不能逐元素选的成员（函数值等）按名拒绝；**单独一枝、单独成卡，不随 1414/1415**；例：jvp 的 (值,切向) 与嵌套元组各一条。
- 1414/1415/1416 照旧（eachOf_ → 提升只收标量/数对 → swap_rounds_rows）；p6-audit 顺序：1408（在办）→1411→1417→1414→1415→1416→1418。
## 2027-01-01T22:42+08:00 D-0101-31：1419 排 1411 后；裁为"结果成员表"
- 1419 规则：后一半结果成员表由 `cut.states` 与出口取成员算一次，类型与出口元组同表同序；整数切空间为自身类型、值为零（离散零，不丢位）；三种出口（循环节点/投影/元组重组）都走此表，不为尾递归单写支；bump/vjp_loop 逐位不变。**排在 1411 后**（1411 在办，p6-audit）；1419 完回 1408 取 A 例，再 1417→1414→1415→1416→1418。
- 1408 WIP 枝 `lane/C-1216-1408-loop-call-calldef`@`07b37179c63` 留证不并批。
## 2027-01-01T22:50+08:00 1410 卡面加"谁占链位"字段化
- D-0101-32：1410 加一条——链位前驱记在节点上后判据读那个字段，`joinBlockFragments` 取链头那几行（遇非语句顺到接位 GATE）随之删；"谁占链位"不再靠 sync 边猜。1400 收窄后 1410 可早接（不用等 21:40）。
## 2027-01-01T23:05+08:00 1411 开工：基线与三处页缺口；1423 开（fold_loop+Half）
- p6-audit 1411 基线（底 `3917c2c143`，release，构建机）：优化流水线总时间 `measure.plan.toml -Jobs 1`（`20270101_202422_4400_wkq3`）cpu ms：nvm ref 701.7 / opt 2415.8（1792.4）/ opt_twice 7244.5（1665.9+4981.8）；fvm 6977.8（6719.5）、jit 6920.1（6708.7）、prl 7004.5（6682.5）。大模块建图 `--time-phases --no-cache mnist.cml std::nvm`（`20270101_203341_36500_ttj9`）：gir CPU 54.1 ms（wall 94.0）、compile(d0) 275.5 ms、total 680 ms；缓存开 gir ~8 ms（取 `--no-cache` 趟）。
- **缺口一**（vmap walk 增量建区：`writeIn`/`copyRegions`/Pick 开合/`setArmResult`/`closeBranch`/`discardBranch`/`setRegionOwner`/`retireRegion`/`repointInputsIn`）：默认 (a) 页加"已开区 `at` 填 + retire/改属/repoint 动作"、walk 直迁；(b) 改回调另开卡。判据：试点文件 `GraphDraft`/`GraphDraftGroup`/`Draft<>`/`draft.h` 为 0；walk 窄面经 `DraftAdapter`、vmap.cpp 不直接出现；`reinterp_walk` 机件不动。
- **缺口二**（fold_loop 走 `Half`：`split_internal.h`，4 处共用 357 处 `draft.`，`setInsertRegion` 逐节点写、不设出处）：默认**先只飞 vmap.cpp**；fold_loop + Half 迁移开 **1423**（architecture，after 1417/1419；页补照源造/`setFuncType`/`open`/`exit`/`result`/loop `with` 与等待边）。**1411 卡面改**"先 vmap、fold_loop 见 1423"。
- **缺口三**（会话）：默认同意 `GraphBuildSession` 包 `GraphDraftGroup`（30 文件在用、不重命名）；页列动作：预留图 id、开事务、`adopt`、成员持有函数值物化、提交、取程序/图。
- 已报决策者请裁/改 `editing.cn.md`；未裁前按默认开工（会话门面 + vmap.cpp 去 GraphDraftGroup/draft 头，WIP）。
- 批十七 4 条（1404/1394/1405/1395）从 `3917c2c143` 起编（seat-2，顺序模拟树 `ec51f9162d`，41 文件 +1496/−354）；1399/1396 批十八。
## 2027-01-01T20:36+08:00 不做 C-1216-1423：D-0101-35：试点先做 fold_loop 且不用 Half；Half 留给 split 线以后迁；vmap walk 迁回调另开 1424

## 2027-01-01T23:12+08:00 D-0101-35：1411 改向——先 fold_loop、不用 Half；1423 取消；1424 开
- ① 区域保持回调一次建成，不加"已开区再填/retire/改属/repoint"；vmap 的 walk 迁回调另开 **1424**（architecture，after 1411）——在回调里走源图对应区域，排 fold_loop 之后。
- ② **试点先做 fold_loop、不用 Half**：现把整个函数抄一遍只为换一个节点 → 改编辑：`open(function)`；`tx.loop(at(fold), 序列与初值, 回调)`，回调里造 `call(step, 状态, 元素)` 再 `inlineCall`；`tx.replace(fold, loop)`；没动的节点留原处，出处/类型/等待由 replace 移交；`Half`、`setNodeOrigin` 循环、`statementPredsOf` 几段删。结论看代码短多少、动作够不够。**1423 取消**（`--drop`：D-0101-35，Half 留给 split 线以后迁）；split 两半现在不抄出处、不在这里改。
- ③ 会话门面同意，六个动作：`open`、`create`、`declare`、`adopt`、`attempt`、`commit`（页 3.1）；函数值物化由 commit 做、不单列；`GraphDraftGroup` 30 处以后逐个迁、迁完删；vmap.cpp 已写会话 WIP 留。
- ④ 名字特例：fold_loop 按 `prelude::fold<` 认函数，试点先照旧；决策者要一句"去掉这一遍、让库里 fold 直接内联成它自己那个循环再求导，差在哪、哪条例红"——已让 p6-audit 回。
- 基线（优化一遍约 1.7 s、再来一遍 5 s 偏大）只记录、不在本卡查。
- 1411 卡面改为 fold_loop 试点（不外露草稿类型=试点文件里 GraphDraft/GraphDraftGroup/Draft<>/draft.h 为 0）；vmap walk 窄面归 1424。
## 2027-01-01T23:42+08:00 fold 按名特例的结论；1411 会话三问默认
- **`prelude::fold<` 按名特例去掉后差在哪、哪条例红**（p6-audit 回）：求导数**不变**——库 `fold` 内联后就是它自己那个 `loop acc=initial for x in xs do f(acc,x)` 收集轮次状态再 `last_or<initial>`（空序列取初值）；求导线本来走这条（jvp 按 `tail_loop` 规则内联轮里 `f` 再提升该 loop；`foldLoopOf` 只有 onnx/exporter 调，`autodiff.fold_is_lifted_as_the_loop_it_is` 即此）。差的只是被导图多出收集数组与 `last_or`（及空序列 Equal/If）、模型节点数对不上。**红的是 ONNX 导出**：`test/plans/feat/modules/onnx.plan.toml` 的 `export_array_fold`（及 slow `ort_array_fold`）——导出不内联 `prelude::fold`，图里留一次对 fold 实例的调用，没这一遍就被当"无 ONNX 对应的算子"拒（案 `export_array_fold.cml` 原话"Before this, a forward pass that folds was refused ... no ONNX form"）；`fold_loop` 把它换成只带状态、不收集的 loop（6 节点模型 Loop+Shape/Gather+Equal/If+输出，Loop 体无 collected 输出）。
- **1411 会话三问默认**（页 3.1 已随 fsh-dev 进 integration `b18c99de`）：① `create`/`declare` **按页两参**（门面内 `mangled=display=name`、`nameComesFromSource=false`；vmap 现 display 本就是 `vmap_of_x`；fold_loop `fold_of_x` flag 由 `function.nameComesFromSource()` 变 false，若图 debug 记录/golden 因它变先报读数）；② `open(graph)` = 保留身份的新版本（新 id，继承名字/类型/出处/flag），门面名 `GraphBuildSession`，试点文件不出现 `RuntimeGraphDraftSession`；③ **`attempt` 先不立**（不给组加 savepoint/撤回机件，试点不用；页六动作留着等第一个调用方）。
## 2027-01-01T23:48+08:00 D-0101-37：1411 三问照裁；1426 开（删 fold_loop 与名字特例，ONNX 导出内联库函数体）
- (a) 同意：**fold_loop 走 `open` 不走 `create`**，名字与 flag 继承原图、不再造 `fold_of_x`；导出图名若因此变，改期望并说明。(b) 同意："保留身份"=名字、类型、出处与**未动节点的编号**都不变，版本 id 是新的。(c) 同意：`attempt` 等第一个调用方。
- fold 结论：`foldLoopOf` 只有 ONNX 导出在调 → 不应是一遍；试点照做用来判断动作够不够。**新卡 1426**（architecture，after 1411）：删 `fold_loop` 与 `prelude::fold<` 名字前缀；导出器遇**没有 ONNX 对应、又有函数体**的库函数一律内联其体、不认名字；内联后得到"收集每轮状态、只被 `last_or` 读"的循环，接导出器**已有**只取末轮状态路径，空序列取初值=循环初始状态、不要 Equal/If。完成：`export_array_fold` 与 `ort_array_fold` 绿、模型节点数不多于现在 6 个、加用户自写同形函数也能导出；现有路径接不上先回差哪步、不先写新的一遍。
- 1405 单条批十八紧跟、落点起 433：对；1399 第三笔同枝：同意。
## 2027-01-01T21:40+08:00 关卡 C-1216-1418（5cb0c6d242）：批十九落 5cb0c6d242（2027-01-01T21:37+08:00）：vmap 分支对元组成员逐成员选、函数值成员按名拒；点名 9/9；-Changed 1577=868/1/703 NEW 0；AST 6801/0、guards 0、traces 0、merge-tree rc0

## 2027-01-01T21:40+08:00 1418 落 5cb0c6d242
- `C-1216-1418`（lane-tools-cleanup）：批十九落 `5cb0c6d242`（p2 链 `152d6d528a`→1400 前的 1418 合并 `4516e6798d`）；vmap 分支对元组成员逐成员选、函数值成员按名拒；点名 9/9；`-Changed` 1577=868/1/703 NEW 0；AST 6801/0、guards 0、traces 0、merge-tree rc0。卡已关。
## 2027-01-01T21:45+08:00 D-0101-42 开三卡：1431（建图器效应/可换序事实层，先交设计）、1432（命中无摘要收一处+计数）、1433（求导三判断收一处+functionLiftOperandOf 例）
- **1431**（architecture，D-0101-42①）：建图器 `Builder::EffectAnalysis`（settleEffects/isEffectNode/writesForRegionOf/calleeIsFreelyArranged）与 `core.effects/nodeEffects/arrangeable` 两算；做：图建完由事实层答一次、顺序边按它落，删建图器走查与缓存；**先交设计**（递归/互递归次序、哪些现有顺序边会消失）；判据：打印/统计/建图同一份答案、净行数为负；排 855、863 后（两卡已落）。派 lane-tools-cleanup 先只读设计。
- **1432**（frontend-dedup，D-0101-42②）：`effect_analysis.cpp` 两处"命中/占位且无摘要=读写一切"（~804 取资源处与 ~1455 isEffectNode）收一个函数两处都问；1370 落地后记录带摘要，加计数读数（命中程序里应为 0，非 0 即记录漏写按缺陷查）；排 1409 后（同文件）→ nvm-residual 1409 后接。
- **1433**（defects，D-0101-42③）：1177/1123 已落，现开。求导三判断各收一处（①jvp knownFunctionValueInGraph + split resolveFunctionValueIn 合一，答值或 BIND；②jvp calleeCodeAt + split/vmap calleeGraphOf 三合一；③movingValuesOf 与 mayMove 合一、inlinedAnswerCallsOf 被特化覆盖的删）+ ④`functionLiftOperandOf` 只凭"一个函数操作数+结果类型=提升后"认 jvp 提升→先写用户同类型算子例，会给错数就先修（按声明事实认，不按名/不只按类型）并**立刻**报。判据：①②③各一处（附 grep）、净行数为负、④例进用例、求导计划点名四后端无新红。派 lane-fact-query（空槽，1408 等 1419/1411 期间接）。
## 2027-01-01T21:52+08:00 D-0101-43：P88/P158 归 architecture（1431/1434），P192 并进 1431
- **1431（P88）+ 1432（P192）**：rule-engine-b 改接 1431（1299 停、1284 余项退回排队）；P192 并入 1431：effect_analysis.cpp 两处"命中/占位无摘要=读写一切"收一处 + 计数读数（1370 落地后应为 0）。先交设计。
- **1434（P158）**：从 defects 1433 重开（见 defects 同日条）；lane-fact-query 接。
- **D-0101-62**：1371 修在实例化、不动内核；1430 先查右侧是否也丢实参；1367 选 B 按构造拆笔绿一笔合一笔；1401+1413 照现状收。
## 2027-01-01T22:20+08:00 1431 设计已交（rule-engine-b）；四问默认
- 设计要点：删 `EffectAnalysis` 的 `settleEffects`/`graphIsEffectful`/`effectfulGraphs_`/`isEffectNode`/`writesForRegionOf`/`calleeIsFreelyArranged`/`CompilerChainReader`/`callIsChainStatement` 的建图器走查与 memo；`core.effects` 改为图级一次走查（栈上回边→`mayNotTerminate`，SCC 答案与问谁/体次序无关，按图身份+修订号存、印章失效）；链位改用 `facts::isChainStatement`+就绪闸（`BodyState != Built` 当解析不到=占链位）；`core.arrangeable` 对 Call/Func 按被调者事实答、第五项扩成"任一节点足迹写（含调用足迹）"；`core.arrangeable` 版本+1、facts 快照 golden 按 R29。**消失的顺序边**：逐值 `core.arrangeable` 已判可自由安排、今天因"有声明访问短路/调用恒真"拿到边的节点（只读未写句柄的算子、纯被调调用、经它们挂边的区域所有者）；写/外部/可能故障/不终止/声明超界/GATE 不消失。估计净 −300~−450。
- 我给的默认（已报决策者）：1 是（调用由事实层按被调者答，audit 3.4 第三份答案消失）；2 待裁（A 扩记录同答最全 vs B 按 `freelyArranged` 不动缓存格式、已知差单列）——先做不依赖记录格式的部分；3 是（`EffectSummary.pure()`=external||writesVariables，诊断增量逐条归因）；4 是（第五项走 GraphAccess/ResourceOwner 读节点足迹）。
## 2027-01-01T22:18+08:00 D-0101-64：1431 裁 A（记录写事实本身）；写记录并入 1409、排 1437 后
- **A**：命中与现编必须给同一张图、同样的边（B 的"已知差"=又一个缓存缺陷）。记录写的就是被调图的事实本身：**四项 + 链位 + 足迹**，由算它的函数直接写出、读回即同一份事实，**不另立缩写**；没有用户，**格式直接升版、不留旧版读法**。
- **写记录与 1409 是同一件事，并成一张**（1409 卡面已改：记录带事实 + 命中单元用事实定序/结算 + 命中无事实按读写一切；`after` 改 `C-1216-1437`），排 1437 后。
- **1431 先做不依赖记录格式的部分**：删 EffectAnalysis 走查与 memo、`core.effects` 图级一次走查、链位规则+就绪闸、`core.arrangeable` 对 Call/Func 按被调者事实答、第五项按足迹。**中间阶段命中而无事实的照旧当"读写一切"（宁多一条边）**。
- ①③④同意；**新增边逐条列旧→新**（含"被调图 unneeded 效应节点使调用非纯"一类）；**纯计数循环这类常见形状若因此多边，量一次 fvm 热路径**。
- 1435 同意；1437、批二十一照排。**新规**：每张卡交回写明 **src 净行数**；净增 >800 行的说一句增在哪、有没有旧路同笔删掉（回报，不是闸门）。
## 2027-01-01T22:40+08:00 1411 试点读数；D-0101-43 三迁移次序与分工（S=p6-audit / R=c1b）
- **1411 试点**（枝 `lane/C-1216-1411-graph-edit-actions`@`7a3b024f34`，基 `44e21ae375a`，树净）：fold_loop.cpp 130 行（原 216）；`GraphDraft/GraphDraftGroup/Draft<>/draft.h` 在 fold_loop.cpp/.h、statement_facts.h 0 命中；ONNX fold 4 条、autodiff fold 7 条、graph_edits 18/0、parse 145=120/0/25、doc-links 0、guards 0；`-Changed` 10608=10544/14/0，14 红均基上同红（13 条基上点名全 fail；第 14 条 `cleanup.exit_in_map.prl` 基/尖单跑 PASS、整跑红=prl cleanup 场景 flake）。**待批二十落点换底后重取 -Changed 终读数**（并复核 cleanup flake）→ 交回进批二十一。记账：导出图名 fold_of_x→x（无期望依赖）；attempt 未立；erase 处 fold 内联顺序等待随节点去掉（非 anchor 经 replaceNode 保留），由 holdsAStatement(function) 拒绝兜住。
- **迁移次序**（p6-audit 草稿词计数）：transforms 43 文件 1551 处（1411 后 42 文件 1525）；autodiff 2 文件 507。簇：R 反向=autodiff(rules 2+pullback 505)+transpose/*≈560+reverse_loop.h 12≈950；S split 与共用件=split*≈490+rule_expand 54+reinterp_walk 75+branch_walk/node_order/rule_types/closure_table/split.h≈14+tail_loop 64≈700；J jvp 115；L loop 建图≈158；vmap 120 归 1424。
- **分工**：`1439`=S（p6-audit，transforms 其余：共用件+split 族+tail_loop+jvp+loop 建图）；`1440`=R（c1b，反向簇 autodiff/*+transpose/*+reverse_loop.h）；vmap 留 1424；文件不重叠；**两车道都等批二十一落点（含 1411）起跑**。
- **裁**：1) S 的 split/jvp 段等 1434 落点，先做不冲突文件（module/vmap_operator/closure_table/rule_types→loop_to_each/first_with_as_param→rule_expand/reinterp_walk/branch_walk/node_order/split.h/tail_loop）；2) 过渡约定：helper 先持 `GraphTransaction&`、尚无动作处用 `tx.edit()` 过桥（reverse_loop.h 现有写法），随属主段换掉并删旧形，页第 5 步再删 edit()/graph()；3) 内核动作面（graph_txn）由 **S 车道**统一加、小笔早交，R rebase 跟随；R 需要新动作时先报 S/我；4) Half 不并进本步、单独卡（D-0101-35），本步允许 Half 内部暂持 draft 经桥；split 族过大分两笔（先共用件/split 骨架，后 Half）；5) 两车道自批二十一落点起跑。
## 2027-01-01T23:10+08:00 D-0101-66：1411 收；迁移五问（pullback 不迁、桥只在交界、动作归 S、Half 随 S、R now/S 后）
- **1411 收**（fold_loop 216→130、草稿类型归零）；补两处基线（改前=新基、改后=本枝尖）再报数；赶上哪批进哪批。
- **一、pullback.cpp 不迁**（旧求导路，grad 换库版后整块删；505 处白做）→ R 车道 = `autodiff/rules.cpp`、`transpose/*`、`reverse_loop.h`（1440 卡面已改）。
- **二、桥只在两车道文件交界处**：每次交回报还剩几处，第 5 步归零。
- **三、内核动作面归 1411 这条车道（S）统一加**；R 把缺的动作说给 S；**设计页没有的动作先问决策者，不先写**。
- **四、Half 随 S 的 split 段一起迁、排 1434 后**（不单列）：接口补动作 `copy(at, 源图, 节点, 映射)`，连所属区域一起造，出处与标签随源（设计页已补）；迁完 Half 只剩映射表与"哪些节点归这一半"。
- **五、R 现在起，S 等 1411 落批后起**，避开 1434 的文件。
- **每段交回**：草稿词数从几到几 + src 净行数；**某段迁完行数不降 = 动作不够，停下报决策者**。
## 2027-01-01T23:20+08:00 1443 开（算子收闭包参数丢捕获，fact-query ④ 复现）；1367 分段裁决
- fact-query ④ 复现：`func operator -(f: () => float pure) => () => float pure` + `with <x> func h() { let g = make(x); let k = -g; return k() }`，`grad(h)<2.0>()` 干净基 `33d8770002` 读 `0.0`（阳性对照换 `g()` 读 `4.0`；加 readsGraphs 声明检查仍 `0.0`）→ 非 1434 旧类型读法，是用户算子收带移动捕获闭包参数时提升丢捕获方向，既有缺口；**不在 1434 修**，开 `1443`（architecture）记录并排 1434 后。
- fmt 1367 中间回报：152→32 红（29 NEW vs 432、3 原已知）；1-4 项（with 泛型推断、pipe lambda subject、泛型递归诊断、literal_operator_name）约 2 天；第 5 项 transforms shape/rule-ranks ~12 红疑 base 既有（152 初始清单有）。**裁**：第 5 项先按 432 红表逐名核——在 432 表=base 旧红，不进 1367（记已知）；NEW 则另开卡。1367 只收 1-4，绿一笔交一笔；pen1+pen2 因同改 recordJoinType 合成一笔批准；旧 joinTypes 最后删净。不进批二十一（批二十二+）。
## 2027-01-01T23:45+08:00 D-0101-72 三/五：迁移确认；1437 加 ATTR；P18/P193 放行
- 迁移五问按 D-0101-66 办（卡 1439/1440 已改）；**1437 的 ATTR 节原始编号同类，一并改掉、别留一处**（已告知 stream）。
- **P18→1448**（architecture：jvp 建在共用走法上，1434 落点后起，先交分段清单）；**P193→1449**（tools：删无人调用代码，放行；车道空出再接，exec-unify 1371 交回后接）。
- 1443（算子收闭包参数丢捕获）排 1434 后；1441 归 1438 族、一并移 architecture。
## 2027-01-02T00:45+08:00 1431 事实层缺口裁 (A)：Builder 注册草稿被调解析钩子
- rule-engine-b 报：草稿 fact store 自建，`GraphAccess::callee` 走 `program_->graph(calleeId)` 只见已冻结图；冷编译同轮已 Built 未冻结的被调体（同模块/组/SCC、递归/互递归首当其冲）解析 null → `core.effects` 未知、`core.arrangeable` 全 false；旧建图器走 `DraftGraphBuilder::funcTarget` 看得到 → 若不接上，每同轮调用整类保守，冷编译/fvm 热路径明显涨。
- **裁 (A)**：`runtime::Program` 加可选"草稿被调解析"钩子，由 Builder 注册——草稿 body 经 `DraftOwners::find(body)`→`funcTarget(node)`，目标 `BodyState==Built` 且非 `isCachedPlaceholder` 答其 draft，否则明确答空（handled）；`calleeForFact`/`functionTargetForFact` 先问它、答空不回退 `program_->graph`；冻结图路径不动；`facts::isChainStatement` 的 `ChainCalleeOf` 用同一解析（`BodyState != Built` 即就绪闸）。要求：解析只一处（钩子）；`freelyArranged` 记录字段用 `facts::graphIsFreelyArranged`+同解析，旧记录失配→重建（安全）但要报命中率影响与 fvm 热路径读数；与 1434 分文件（facts/*、Program 钩子归 1431；1434 改 jvp/split*，需改 facts 报 1431）。第一笔（内核事实层+`nodeTakesAnOrder` Oper 支）等 -Changed 即提交，第二笔（删建图器走查/缓存）(A) 后紧随；1431 排批二十二+。
## 2027-01-02T00:50+08:00 D-0101-76：推翻 1431 的 (A)——不加 Program 钩子，用事实层 graphs.callee 的拥有者回调
- 决策者推翻 (A)：`facts.h` 的 `GraphAccess::callee` 本是"图的拥有者回答这次调用到哪张图"，事实求解一律走 `graphs.callee`（`facts/program.cpp:597、818、2270`）；建图期间拥有者是建图器 → 由建图器给在建图开一个 Store，`callee`、`functionTarget` 两个回调接 `DraftOwners` 与 `funcTarget`；Program 不知道草稿。
- 要点：①回调只一份、写在建图器一处；`chain_place` 的 `ChainCalleeOf` 也传它；②未建好的被调答"有这张图、体未就绪"，不与"查不到"混成空值；求解按互递归处理、等它建完那次再定；永远未就绪才取保守；按已定递归次序；③今天 `storeHolding` 给草稿自建的 Store 用 `draftGraphsFor`→Program；建图器草稿改用上面这个 Store、`holdGraph` 登记，同一张草稿不能有两个 Store；④若有一处只拿得到 Program、拿不到 Store，报文件+行号，先别加字段。
- 1434 照分的文件；1440 已起同意；1436 换底后交回；余留 `opt::cse` leak=1→**1453**、`fvm_and_full_pipeline` leak=76→**1454**（均 refcount-default，默认切换前清零）。
## 2027-01-02T01:08+08:00 1385/1441 进度（grad-slow）：1441 定位为调用点 read-wait sync 边失证；1385 排批二十二确认
- 1441 定位（交 kernel-tidy）：不是 splice 新增等待，而是 `small` 内联把 `__g_366__`（train_step）内联进 warm_steps/timed_steps → callee footprint 变小后调用点旧 read-wait sync 边失证；现尖 `stateless_training` 15 条 = `3,4,6,12,19→22` 与 `3,4,6,12,23,29,36→37`（22=warm_steps 调用现 accesses 空、37=timed_steps 现 clock:rmw+console:write；预内联都是 any unknown rmw）+ 3 个 chain fork；这些 sync 前驱与预内联 n27/n40 完全一致（未重算）。建议 commit 后对 reading 变化的调用点重算 waits；不必只盯 draft_inline splice。
- 1385 最小例：直调循环 `repeat_steps`（tick 打印）在尖上四后端顺序对（tick 0/1/2, after），在 0b7acfe158 树上也绿 → 未复现首红；正在收窄 0b7a 真正失序形状（`std::macro std::opt std::nop` 编译通过；9da 的 PassEffectOrder 是 `'std::opt'` 在 engine 会话 commit（图 train_stateful：train_loop 调用 vs log_ms 的 println）报的，不是 dce commit）；正在基线树跑 `train.py --check --models gru,lenet` 对齐首红；若 0b7a 失序实由 engine splice 产生，会报我、可能与 1441 合并归属。1385 排批二十二确认。
## 2027-01-02T01:20+08:00 1440 段一交（`0eacc536dc`）；transpose 缺口 = 1439 S 动作（待 DM 裁）；c1b 暂转 1453
- 1440 段一（`0eacc536dc`，基 `605e3a31cb`，树 `free-recorded`）：`autodiff/rules.cpp` + `reverse_loop.h`；R 445→432 mentions / 21→20 files；rules.cpp 2→1（余 1 = `GraphBuildSession`）、reverse_loop.h 12→0；src 净 −2（+12/−14）；`rules_quant` 6/6 PASS（run `20270101_225942_47236_ksco`）；vjp_loop 条目在读。
- 口径：`GraphBuildSession` 那 1 行**不计**——同一命令在 p6 示范 `fold_loop.cpp` 也命中 1 行（line 112）；若 p6 要严格零，session 移出 R 边界（不在本卡）。
- transpose 阻塞（c1b 实测，已列给 p6-audit，归 **1439 S"内核动作面本车道统一加"**，接口加不加待 DM 裁）：① `GraphBuildSession::transaction(GraphId)`（`TransposeState.group` 按 member GraphId 反复取事务；签名前 reserve、构建时取；同函数不同 participates 多 member）；② 成员图签名未知先 reserve（`walk.cpp:511` 才 setFuncType），`create(name,type)` 要类型前置且不带 `nameComesFromSource` → 需延后类型或保留 name 来源入口；③ §2 未做动作：`oper`、`constant`、`closure/project/pick/each/join`、`parameter/result/exit`、port/region 构造。这些不在设计页 §2/§3.1。
- 裁：R 不自己加接口、**先停 R**（段一留枝）；c1b 暂转 **1453**（opt::cse leak=1）→ 1454；S 动作到位后 resume transpose；1436 等批二十一点换底交回。
## 2027-01-02T01:25+08:00 D-0101-79：transpose 不加新动作；S 动作单独一笔先落（1457）；1440 段一单独进批；boxOf 先按 46ada71aec 重建安装 50 连跑
- 一、defun.wrap_order 仅 prelude 一条 miss → 改预期，1455 照做；落了就钉新尖重起 434。
- 二、**boxOf 还不能说既有**：三个对照都在 432 之后（`44e21ae375` 比 develop 多 136 笔）→ 按 `46ada71aec` **重建一份安装**、连跑 50 次：红过同签名才算 432 就有、按证据认领到 1438；跑不红就是这段区间引入的、**1438 进 434**、不等后一批；该安装留着当 develop 对照直到下个发布（发布后 develop 安装不许被清，工具侧 DM 改，不手删）。
- 三、transpose 缺口**不加新动作**：①不要 `transaction(GraphId)`——`open`/`create`/`declare` 交出的就是该图的事务，成员表里和成员放一起；②不要"签名前先占位"——`declare(name, type)` 给全类型：反向图签名由原图签名与哪些参数会动推出，先一趟算全部成员签名、再 declare、再造体；推不出的给文件+行号+原因；③§2 未做动作（oper/constant/closure/project/pick/each/join/parameter/result/exit）由 S 单独一笔先落（只加动作、各带一个现成调用处换过去，不等 S 其余迁移）→ **1457**；R 只等这一笔。
- 四、**1440 段一单独交**（`0eacc536dc`，R 445→432/21→20、src −2、rules_quant 6/6、vjp_loop 4/4）进最近的批，不留枝等 transpose；c1b 转 1453→1454 同意，1457 落点后回来做 transpose。
## 2027-01-02T01:28+08:00 1385 最小例复现（grad-slow）：0b7a 的 unread-GATE 直溶失序是活缺陷，现尖仍红，与 1441 无关
- 形状：带效应循环 `repeat_steps(n,i)` 体内 `let logged = report(i)` 结果不读；`report` 带臂（`return if i >= 0 then sync { 'report{}'->format<i>->println; return 0 } else 0`）；`main` 里 `let r = repeat_steps(3,0)` 后 `'after'->println`。
- **0b7a 树上** `std::opt`（`std::macro std::opt std::nop` 与 `std::nvm` 同）红：`PassEffectOrder`，graph `__root__`，node 1 (println) 与 node 22 (println) 无 order；`inline+dce` 单跑不红（要先 fold 把 `i>=0` 折掉、臂塌缩后 dce 才直溶失序）；父提交 3519 待复核。现尖 `f7f1480191` 同命令同红 → 活缺陷、与 1441 的函数值/inline splice 无关。
- 修法候选：`replaceNode` 对 `waitsHoldItsLastReads` 的直溶也走移交（kernel-tidy 公共函数到了即换；先本地验证去掉 `!waitsHoldItsLastReads` 跳过是否绿，并跑 unread_gate/consistency 看 0b7a keeper 反复问题不回）。1385 批二十二。
## 2027-01-02T01:35+08:00 1431 第一笔 `b4e65e7813`；旧底 10 红裁为旧底既有（不换底、不重跑）；第二笔按 D-0101-76 设计待下轮
- 1431 第一笔：`b4e65e7813`（base `33d8770002`，2 ahead/78 behind；内核事实层 + `nodeTakesAnOrder` Oper 支；`core.effects`/`nodeEffects` 读草稿、`Call` 记 `writesVariables`、`try` 出口 `mayFault=false`、`bodyAbsent` 未知摘要；`core.arrangeable` 重写 Func/Call/第五项；`operatorHasResourceAccesses` 删；`nodeTakesAnOrder` Oper 支按节点 `nodeIsFreelyArrangeable`）。
- `-Changed -ChangedBase 33d8770002 -Backends all -Jobs 4`：10 红（transpose_loop_condition_reads_state、fs_copies_order、gpu_scope.placement_without_a_device、pure_function_reads_graph、export_each_if、declaration_evaluator、**modules.resources::core（432 PASS、旧底红）**、graph_inline a_function_nodes_refusal…、block_scheduler、block_identity）——9 条在 432 红表、1 条 432 PASS；旧底（1370 落地前）的既有红，非本笔 diff。**裁**：不换底、不重跑；1431 排批二十三+/到点时 rebase 到当时尖再跑 `-Changed`+点名+两基线（换底要碰 P192 与 1370 同在的 `builder_cache.cpp`，可能冲突）。旧底红表写进交回。
- 第二笔设计（D-0101-76；无 Program 钩子/字段）：`DraftOwners` 持草稿事实 store（`weak_ptr`）；`Builder` 开建按 ProgramState 建 `facts::Store`、装进 `DraftOwners`；`callee`/`functionTarget` 回调同一建图器方法（`DraftOwners::find(body)`→`funcTarget`→draft）；`DraftGraphBuilder` ctor `facts::holdGraph(*store, draft(), identity)`（`storeHolding` 见 told store 不另建）；未建好/占位被调：`callee` 返回目标图、`bodyAbsent` 答 `graphIsCachedPlaceholder || !draftBodyReady`（`builder_calls.cpp` 的 `bodyOpen` 改同一函数）；`collectReachableGraphs` 沿 callee 把未建好被调算入闭包并记修订号→建完事实失效重算；`ChainCalleeOf` 同解析、未就绪答 null（占链位保守）；`facts::graphIsFreelyArranged(graph, callee)`；`runtime::footprintOwesWrite` 镜像 `sem::writesForTheRegion`；删 `settleEffects/graphIsEffectful/cachedGraphWithoutSummary/CompilerChainReader/calleeIsFreelyArrangeable/writesForRegionOf` 等及缓存；记录格式不动；与 1434 无交。**裁：设计收**（chain 未就绪保守可）；下轮做第二笔。
- **1434**（fact-query）：D-0101-62 两处（`callCalleeIsCarriedWithParameter`、`liftedClosureAt`/`split_loop_cut.cpp liftedFromRecursion`）在 1434 基 `33d8770002` 不存在（1401/1413 未落）→ 不搬、1434 继续 ①②③+④；**开卡 1458**（architecture，1401/1413 落点后/整合时指派改问同一读者）。
## 2027-01-02T01:50+08:00 D-0101-80：1431 旧底红裁与 `modules.resources::core` 口径
- 1431 旧底（`33d8770002`，1370 落地前）10 红：9 条 432 红表、`modules.resources::core` 432 PASS；434 整趟（`8dbcd017ff`）`modules.resources::core` 没红 → **换到现尖必须绿，还红即 1431 引入、要修**；其余 9 按旧底既有。1431 批二十三+，到点 rebase 重取 `-Changed`+点名+两基线。第二笔按 D-0101-76 设计照做。
## 2027-01-02T02:00+08:00 1440 段一交回 `1eb1d52052`（底 1411 尖 `70cb13209b`；批二十二）；c1b 转 1453
- 枝 `lane/C-1216-1440-graph-edit-reverse` 尖 **`1eb1d52052`**，基 **`70cb13209b`**（=1411 换底后尖；不能在 `1ae3aeba15` 上 build——缺 `graph_session.h`，1440 依赖 1411，故叠 1411 后进批 22）。改动：`autodiff/rules.cpp` 2/2（`draft_session.h`→`graph_session.h`、`GraphDraftGroup closure`→`GraphBuildSession closure`）；`transforms/reverse_loop.h` 10/12（去 draft 头、`transaction.edit()`→`edit`、`draft.`→`edit.`）；`git diff --numstat 70cb..HEAD` 仅两文件。p6：draft-type 词 0；`GraphBuildSession` 余 1 处是 session 调用（允许）。
- 读数（tip `1eb1d52052`，二进制 sha256 da1c65ecfc1a）：`rules_quant` run `20270101_231900_40440_bkmd` 11=6/0/5（nvm 未选 5），6 条点名全 PASS；`vjp_loop` run `20270101_232048_8228_gzei` 159=4/0/155，`vjp_loop.rounds_are_undone_in_reverse.nvm`、`vjp_loop_gradient.fvm/.jit/.prl` 4/4 PASS；树净。
- 卡 1440 仍开：transpose 等 1457（§2 动作），1457 落点后 c1b 回来做；c1b 现转 **1453**（从 `28b2ca9b3d` 起，待 1436 落点 rebase 掉 cherry-pick）。
## 2027-01-02T02:45+08:00 1411 交回 `70cb13209b`（批二十二）；p6-audit 起 1457
- 枝 `lane/C-1216-1411-graph-edit-actions`@`70cb13209b`（基 `8553dfcd58`，树净）；32 文件 +1665/−1246，src 26 文件 +1658/−1239 净 +419；test 5 文件 +6/−6（仅 passes::generic→runtime 限定符/符号路径注释）；merge-tree 对现尖 rc0 tree 114f33a66ad4。
- `-Changed -ChangedBase 8553dfcd58` run `20270101_230253_7364_06bg`（plan 1212s，load 39.82）：10618=10552/16/30/26/known 20；**NEW 3** = `defun.wrap_order`、`modules.instance_arg_order`（1455 旧底红，非 1411）+ `opt.effects_kept fold_keeps_recursion_arm_effect.opt.prl`（**订正（D-0102-190）：不是抖动**——该程序打印都在 sync 里、次序定好；只在 prl 上偶发次序互换（`visit 1,visit 2,twice 2,twice 1` vs 期望 `visit 1,twice 1,visit 2,twice 2`）= 优化后的图少了一条先后边，另外三后端一次只做一件事把它遮住；由 exec-unify 查哪条边、哪遍丢并报决策者；若主线同样有另开 defects 卡优先修、1519 不等它；若 1519 带来则 1519 先不合。当时旧记"同码 run123 PASS；隔离 run125 四后端 113/113 PASS、该条 280ms PASS"只说明偶发，不作抖动结论）→ 本条旧判"自拥有新红 0"待该查证后重算；16 红=13 既红表+2(1455)+1 待查；frontend.ast_record_changed PASS；checks 1 run/0 failed（doc-links 0）；backendsRead 13。
- 点名 run `20270101_232744_38088_jffg`（-Backends all）：19/19 PASS（ONNX 5：export_fold、export_array_fold、pass_export_fold、export_train_step_branch_tensor.macro_opt_fold、export_collect_reverse_refused_by_name；fold 8 条 × nvm/fvm 14 项）。
- §5 基线（改前=基态 32 文件回退；改后=枝尖；load>8）：opt-cost nvm/opt_twice 改前 6463.8/6535.6ms → 改后 6755.2/6492.5ms；fvm 6136.0/6199.7→6382.7/6152.0；jit 6090.5/6095.6→6403.3/6244.5；prl 6628.2/6616.8→6749.0/6776.8；nvm opt 1956/1967→2098/1974 → 改前≈改后（±1-3% 噪声）；mnist total 225.0→232.3ms（compile 173.3→178.3）。
- R29：图名 `fold_of_<function>`（基 fold_loop.cpp:114）→函数自身图名（session.open 继承）；依据 D-0101-37；树内 `fold_of_` 0（基 1）；无 test/golden 依赖；测试预期未改。R30：provenance 齐（binary 22:26:51 sha256 39d7991502ea；tree header-stage3；tier fast）；`attempt` 未立（D-0101-37）；锚定 fold 的 inline 写序等待随 erase 丢弃、非锚定经 replaceNode 继承；`holdsAStatement` 拒带语句/效果函数进 fold。动作：pilot 用 6 动作+3 会话入口；§2 未做动作清单：replaceInput/order/equate/outline/constant/oper/closure/project/pick/each/join/parameter/result/exit + `copy(at,源图,节点,映射)`（D-0101-66，归 S 的 split 段；**1457 只做前 10 个**；transaction(GraphId)/签名前占位不加）。残留：`graph_session.h` pimpl 前置声明 `GraphDraftGroup`（注释不确）；fold_loop.cpp 仅 1 处 `GraphBuildSession`（:112）；`split_internal.h` 仍 102（S 段）；替换机制迁至 `camel::runtime::graph_replace`（h 268/cpp 738），`passes/opt/rewrite.h` 转发，generic/rewrite 927→223/439→219；fold_loop.cpp 232→145（−87，−38%）；guards 0；traces 1 commit/0；doc-links 54 文档 0 断链。
- **1411 进批二十二**（批二十一在编 8 条、ETA ~23:50）；p6-audit 现在起 **1457**（`lane/C-1216-1457-s2-actions`，只 §2 前 10 动作+各一处换用）；1457 交回后回 1439。
## 2027-01-02T02:55+08:00 1434 交回 `16edb5f544`（批二十三）；1461 起；1443 材料记档
- 枝 `lane/C-1216-1434-autodiff-readers` 尖 `16edb5f544`（底 `33d8770002`，2 笔：`ba45338315` readers、`16edb5f544` AST）；树净；src 净 **−4**（add 353 / del 357）。
- 读数：点名新例四后端 run `20270101_234540_45320_24ef` 4/4（nvm/fvm/jit/prl；provenance binary 23:38:32 sha256 132fdf4ad1ee）；求导计划点名（runtime_function_value/jvp_closure_call/vmap_closures/refusal_names/lifted_member_call，`-Backends all`）run `20270101_233905_21648_qfbx` 66/66；nested run `20270101_234000_47768_r602` 36/56 known 20；`-Changed -ChangedBase 33d8770002` fast run `20270101_234058_13900_qnvj` 1576=864/1/706，**NEW 0**（唯一红旧红 `transforms::transpose_loop_condition_reads_state`）；AST run `20270101_234324_33872_euk2` 120/145 pass/0 fail（ast_hashes +1 行）；guards 0、traces 0、doc-links 54 文档 0 断链；merge-tree `146aecdbc2` rc0。
- 改：①值：`jvp` 的 `knownFunctionValueInGraph` 改问 `split` 的 `resolveFunctionValueIn`（`runtimeFunctionValueOf` 共享；答具体值或 BIND）；jvp 原读者删。grep：`knownFunctionValueOf` 0；`runtimeFunctionValueOf` 定义仅 split.cpp:615、`resolveFunctionValueIn` 仅 split.cpp:859。②图：`calleeGraphOf` 仅 split.cpp:1740；`calleeCodeAt` 删；vmap 本地 `calleeGraphOf` 删、三处调用与 `ruleCalleeOf` 改问 `calleeGraphOf`/`calleeGraphNamedOf`（vmap.cpp:1190/1448/2054/2263）；`program->calleeOf` 仅剩 reader 内部一步（split.cpp:1751）。③动：`movingValuesOf` 仅 jvp.cpp:9900；`mayMove` 只作缓存（jvp.cpp:8875）；`inlinedAnswerCallsOf` 的 `normalPorts` 收集/第二读法删，只留 `movingValuesOf(function)`（jvp.cpp:10013）。④`functionLiftOperandOf` 要求 `GCOperBody`+`oper != kNoOper`+`OperatorTable::readsGraphs(oper)` 再判一个函数操作数+`liftedValueTypeOf`（split.cpp:469-471）；新例 `user_operator_same_lifted_type.cml` 四后端 `-2.0`。
- R29：无既有期望改动；新例期望 `-2.0`（`h(y)=(-y²+y)x`，x=3 手算=四后端；无算子 `4.0`、算子体 `-2.0`）。R30：三点各一读者、删除项如上；`mayMove` 仅缓存。**D-0101-62 两处未落**（本底无 1401/1413；`callCalleeIsCarriedWithParameter`/`liftedClosureAt` 树上无，`split_loop_cut.cpp` 仍 `liftedFromRecursion`）→ 归 **1458**（1401/1413 在批二十一，落点后可派）。
- **1443 材料**（不属 1434、未修）：形状=用户一元算子 `-` 收带移动捕获的闭包参数，`grad(h)<2.0>()` 干净基 `33d8770002` 读 `0.0`（`camel-1434-op-cleanbase2.out`），换直接 `g()` 对照读 `4.0`（`camel-1434-op-control.out`），1434 枝仍 `0.0`；方向：跳过/丢失的是闭包捕获 `x` 的切向，用户算子调用在 GIR 是 FUNC 不是 OPER，`functionLiftOperandOf` 的 `readsGraphs` 门槛管不到；原 GIR `D:\Temp\camel-1434-op-gir.out`（`__neg__` FUNC span 24:12-24:14、with x span 21:6-21:14、闭包内 x mul span 17:17-17:18）。1443 待派。
- **排批二十三**（基太旧）：等批二十二落点 → rebase 到落点、重取点名/-Changed/AST、交回。**1461 现在起**（`lane/C-1216-1461-holds-depth` 自现尖/批二十一落点）：`holdsADifferentiable` 去深度 4（jvp.cpp；jvp/transpose 同查按名）；例先红后绿；进批二十三。
## 2027-01-02T03:00+08:00 D-0101-85：1434 进批二十二（干净即进）；1443 先做、与 1461 同一笔交回；1411 补瘦身账
- **1434 不等二十三**：merge-tree 对二十一落点干净就进批二十二，换底只重取点名求导计划（66/66+nested），`-Changed` 不重跑；冲突才留后。S 的 split/jvp 段在等它。
- **1443 不能待派**（静默算错：用户自己写的一元算子收带移动捕获的闭包，导数给 `0.0` 应为 `4.0`）：**fact-query 先做 1443，再做 1461，两件都在 jvp、同一笔交回**。修法按规则推：一个值会不会动，看它的捕获里有没有会动的，不看 FUNC/OPER、也不看接它的是不是提升算子；**判断只放在 `movingValuesOf` 一处**。例子进快层，另加闭包经**结构体成员**、经**数组元素**传进去各得对的数；**vjp 一侧同样的例子也跑**。
- **1411 补账**（净增 419）：新接口层加了多少、老接口删了多少、等 S、R 迁完后哪几个老入口能整个删掉、估多少行；没有可删名单这条线就不叫瘦身。已令 p6-audit 出账。
## 2027-01-02T03:05+08:00 1411 瘦身账（D-0101-85 三；量在 `8553dfcd58..70cb13209b`，src +1658/−1239 净 +419）
- ① 新接口层毛 +1509（~924 旧引擎搬家、真正新 ~585）：`graph_txn.{h,cpp}` +253（`At`/`LoopRound` + at/loop/call/replace/erase/inlineCall）、`graph_session.{h,cpp}` +146（`GraphBuildSession`：open/create/declare/adopt/commit/graph/program；pimpl 持 `GraphDraftGroup`）、`graph_replace.{h,cpp}` +1006（规则/改写引擎搬到事务上；572 实义行里 548 行与旧 `generic/rewrite` 逐字同、仅 24 新字 → 搬家净增 +82，对旧引擎 −924）、`statement_facts.h` +64、`draft_inline.{h,cpp}` +7/+10/−2、`draft_session.{h,cpp}` +5/+18。
- ② 老接口删 −1239：`generic/rewrite.{h,cpp}` −221/−704（1366→442，引擎整块搬走，余 merge key+algebra/fold）、`passes/opt/rewrite.h` +9/−27（76→58，只剩 merge key）、`fold_loop.{cpp,h}` 232→145（−87）、`graph/txn.cpp` +30/−62、`split_internal.h` +2/−43、`generic.cpp` +48/−37、`algebra.cpp` +7/−5、`draft_inline.cpp` −2、read.cpp/graph.cml/builtin_semantics/operator_table/inline engine/graphviz 各 1 行。
- ③ **S、R 迁完可整删的老入口**：`branch_walk.h` **173 行**（唯一用者 reinterp_walk，S 迁 reinterp 时整删）；`branch_draft.h` 364+`branch_arms.cpp` 370+`draft.h`/`draft_session.cpp` 挂钩 ~30=**~765 行**（S 的 rule_expand/jvp/reinterp/split + R 的 transpose 改 `pick` 后整删；须 pullback/defun 也迁——条件已点名）；`GraphDraftGroup` **~450 行**（draft_session.h:537–632 96 + draft_session.cpp:3543–3894 352；S/R 迁完直用者只剩 pullback.cpp、tiles/src/*、context_runtime_facts.h，`GraphBuildSession` 只用其 openVersion/reserve/transaction/adopt/encode/program/encoded 7 个调用，并掉即整类可删，否则留 backing 只删直用面）；`split_internal.h` 的 `Half` 建造包装（draft 直用 101 处，`Half` 起于 471 行；S split 段自估，随 `copy` 删/缩）；`passes/opt/rewrite.h` 58 行（只剩 merge key，可并进 `graph_replace.h` 后删头，顺手项）。**不可删**：`RuntimeGraphDraftSession`、`draft.h` 的 `addXxxNode` 建造原语、`generic/rewrite` 余下 rule 匹配、`graph_txn` 的 `edit()/graph()/borrow`。
- 已转决策者；1457 十动作在写。
## 2027-01-02T03:50+08:00 D-0102-1：436 钉 7b6 起；1457 加 create 收身份；P194=C-1216-1462 放行（nvm-residual）；批二十三 3 条起
- **436 晋级**：seat-1 `promote start --publish --tip 7b6d9a78aa0694a58c1100b359204cb20bbbb341`（00:27:37；job `20270101-162736-7b6d9a78`，pin 7b6d9a78aa；默认参数、daily-all 预期 not due）；正在全量编。
- **1457 加项（D-0102-1 二）**：`GraphBuildSession::create` 按名字查 `named_` 认 declare 给过的身份 → 两个同名成员（同名重载/同名内层函数）会认到同一张图；改为 **`create` 收 `declare` 交出的那个身份、名字只用于显示**；配两个同名成员互调例；**R（1440/c1b）迁 transpose 前改好**（在 1457 枝上落，批二十四）。
- **P194 现在放行 = 卡 `C-1216-1462`**（frontend-dedup），**1406 原车道 nvm-residual 接**：`instantiateGeneric` 两条退回自算的路消掉——甲 键对不上丢记录副本（`recordedCopy=nullptr`，等 1431 事实层，先计数、1431 落后归零）；乙 按轮副本实例表查不到键就自算 → 记录已有 `copyKey` 直接读；归零后删建图器代换与比较、`typedInstanceFunction` 旧路；把 1406 净增 391 行与旧决议减回来。已随 docs 推 `e574eabd54`；nvm-residual 先 1462（1364 暂停）。**frontend-dedup 恢复 2 条**（fmt 1367 + nvm-residual 1462）。
- **1438 修法判对**（D-0102-1 三）：臂的出口归臂，别的臂落不到它上面；② 照做（kernel-tidy 已起）。
- **批二十三起**（seat-2，基 `e574eabd54`）：1371 `be64679fa8`、1427 `e9247338b7`、1436 `75a7a95b8e`（c1b 读数：1 文件 loop_frame.h +8、loop_collect_copy 7/7、四后端 count opt::fold RC=0/premature=0/leak=0、`-Changed` base 05cd 2253=2230/0/23/21 **NEW 0 对 435**、AST 6832/0 stale、guards 0、traces 0 in commit、doc-links pass、merge-tree `38fdd370b2` rc0；R29 无旧改、R30 无 src/compile 编辑）。
- **1459 根因**（stream）：泛型规则实例 when 编进独立程序 P1（`rule_templates.cpp::publish`）；when 图对顶层运行时值（`drop_one` 这种 Rule 值、顶层 let 值/函数值）的闭包捕获留 **CLOSURE_PORT**，P1 无模块根图填；`module.cpp::callWhen` 实例路 `callGraph(whenProgram, whenGraph, args)` 不传 closure（注释以为实例出来时已绑）；普通规则路 `callFunction(rule->when(), args)` 带闭包所以绿。GIR：`N0D drop_one CLOSURE_PORT (capture, index 0)`、`std:op/fill [drop_one]`。SIGSEGV 是条件里 `[drop_one]` 数组 null 元素的次生；非嵌套则条件恒 false（e 探针）/null Function callee（f 探针）。修法：发布实例时绑条件捕获或 `callGraph` 带闭包（一处）；最小例两形态 + `rules_conditions.plan.toml` 四后端。
## 2027-01-02T01:28+08:00 关卡 C-1216-1411（7b6d9a78aa）：落 7b6d9a78aa（批二十二/436 晋级）；交回与读数见 architecture history

## 2027-01-02T01:28+08:00 关卡 C-1216-1434（7b6d9a78aa）：落 7b6d9a78aa（批二十二/436 晋级）；交回与读数见 architecture history

## 2027-01-02T01:28+08:00 关卡 C-1216-1440（7b6d9a78aa）：落 7b6d9a78aa（批二十二/436 晋级）；交回与读数见 architecture history

## 2027-01-02T02:00+08:00 关卡 C-1216-1457（0398e994f6）：批二十五落 0398e994f6（merge lane/C-1216-1457-s2-actions，p2=5032bcf6ec）；-Changed NEW 0、四红全 436 旧、补读四后端全 PASS、AST 齐

## 2027-01-02T02:05+08:00 批二十五落 `0398e994f6`（1457 单条）；D-0102-15；1431 ③ 裁；1441 二分到 1354/1418 区间
- **批二十五落 `0398e994f635c5941559472b5ed0fcb3aeb9738f`**（01:55 推，seat-2；p1 `ede5a865fc` + p2 `5032bcf6ec`，`--is-ancestor` p2 rc=0；build 1/219.1s；guards 全 0 超基线；moved 9362→9364 +1 声明 `two_same_named_members_call_each_other`；src 净 +474（9 文件 +673/−199）；1457 `-Changed` NEW 0、四红全 436 旧、补读四后端全 PASS、AST 三步齐（录前缺行→重录→录后 exit 0）、树净）；文档批 `4c4117b6f9`（01:56，关 1371/1427/1436/1451/1453 + D-0102-14 记录）。3457 卡关。
- **1457 慢层补读**：`transforms.with_grad_case_study`（slow，nvm/fvm）60s 超时是 2026-12-31/2027-01-01 daily-all 既有红（load 敏感；non-1457），`-Changed` fast 层无它、NEW 0 不变（p6 核，交回齐）。
- **1431 ③ 裁（我，按 D-0101-64）**：warm 命中无事实 → 保守；**A（记录写事实本身）并入 1409、排 1437 后**（1437 已落 7b6d）；1431 **不做 A、不改测试、不做 C**；module_cache readback/result_alias/五进程规范图 warm≠cold 4 条是 **1409 的账**（1409 卡 done 已含"冷/热两编同图"与"命中无事实按读写一切"），1431 交回列为归 1409 既有卡的 known red；**1409 依赖 1431 事实层，须紧跟 1431 落**，已报 DM 排车道。
- **1441 二分（grad-slow）**：`9bf191c9e7`（1301，`6e3d9f4c0f`）check_lenet **绿**（68→73 边，只加 order、sync 仍 [21]；`warm_steps` 丢 `<pure>`/变 anyValue rmw）→ 是**效应变 unknown 的前置因**、非红绿跃迁；`cb8db0a6d9`（1352）假（80 边 order 非 sync）；`4516e6798d`（1418）真（88 边 sync=[5,6,8,15,21]）；跃迁在 (1352-delete-view, 1418] 7 个 first-parent 合并，正测 `d28685f7c4`（含 1354-chain-place 的 `eb498893d2`/`64700f20e1`/`41210d0ca1`）。**D-0102-15 四**：修法方向=① 实例名带效应实参 ② 名字只由检查器记录身份产出、建图器不拼 ③ 查不到被调者摘要当场内部错（不许退成"什么都可能写"）；**1301 前置因同在其 ①/②/③ 覆盖内**，报告把红绿跃迁提交与前置因分开列，由 DM 定一张卡两张；锁到前不动 replaceNode。
## 2027-01-02T02:12+08:00 D-0102-17：p6 接 1439（copy 动作先行）；c1b 接 transpose（新卡 1470；1440 已关）；1468/1469 补卡；两处随 1439 第一段
- **1439（p6）**：先补 copy 动作再迁——`loop_to_each` 里"逐个节点照抄、再重连输入、再搬来源与权限"就是 copy 要代替的（split/jvp/tail_loop 各有一份）；copy 一次做完这几样，`loop_to_each` 当第一个用户，**这一步 src 必须净减**；split 的 with 形参对应（P196）由提升写下来、不按位置猜。**随 1439 第一段两处**：① `builder_rest.cpp` join 造完扫全图区域找各段区域 → 造段时按段回调交出（像 each/pick），别让建图按区域数平方涨；② each 被拒时计数端口留在图里没删（pick 有清理）→ each 补齐。树 header-stage3，枝 `lane/C-1216-1439-…`。
- **transpose（c1b）**：1440 已于 7b6d 关卡关闭、编号不可复用 → 余项开**新卡 C-1216-1470**（`autodiff/transpose`、`reverse_loop.h` 按 1457 的 open/create/declare 与 D-0101-79：不加新动作、先算全成员签名再 declare 再造体；with 形参不按位置猜；src 净减）。c1b 顺序：e096^ profile 验证 + 1454 交回 → 1470 → 1467。
- **补派两卡**（等 1439 第一段落地、有车道空出来时接，各一张，同样要求净减）：**C-1216-1468** defunctionalize 的 `branch_draft`；**C-1216-1469** tiles/src 的 `GraphDraftGroup`（不迁旧接口删不掉）。
- 1457 卡已关（`0398e994f6`）；批二十五落 `0398e994f6`；docs 批 `4c4117b6f9`；新开卡 1467/1468/1469/1470（1440 编号已关，add 被拒）。
## 2027-01-02T02:15+08:00 D-0102-18：1431/1409 同批叠做（1409 叠 1431 枝、合起来 NEW 0）；1441 两处都修；437 等 fsh-dev 装好、最晚 02:30；前端第二条=kernel-tidy
- **一、1431/1409**：范围照旧（1431 不做 A、不改测试），但**不能带 4 条冷热不一致单独落地**（新引入红不进已知红表、晋级发不出去；命中与重编得两张不同图是模块缓存不许有的事）。改为 **1409 直接叠在 1431 的枝上做、两张同一批落、合起来 NEW 0**；1409 现在就从 1431 枝起、不等 1431 落地；**d10a（rule-engine-b）做完 1431 接着做 1409**，不另派人；已令其绑 1409 卡、两枝一起交回（批里 1431 先 1409 后合，合后 `-Changed` 对 436 NEW 0）。
- **二、1441**：前置因（1301 丢效应实参后缀）与红绿跃迁分开记、**两处都要修**。区间已到 `d28685f7c4`（真，88 边 sync=[5,6,8,15,21]；`51240cb37a` 只动 transforms/split/jvp 不碰 builder/effect）；正测 `882d814570`（1354-chain-place 线尖），假则 `afd3d2f9db`（one-builder-s5 线尖）。
- **三、437**：等快车道 `fsh-dev` 落+装好宿主（45G）再起，最晚 02:30 按当时尖起。
- **四、前端第二条=kernel-tidy**，② 交回即补；1467–1470 编号同意。
## 2027-01-02T02:40+08:00 1441 锁定（grad-slow）：跃迁 `5891201762`（1354-chain-place，graph-fuse）；前置因 `6e3d9f4c0f`（1301，fmt）；开 C-1216-1473 分卡修
- 跃迁 = `5891201762`（"Keep a class-any access in its declared mode"，`lane/C-1216-1354-chain-place` 第 1 笔；17 文件 +665/−225）：`882d814570` 真（88 边 sync=[5,6,8,15,21]）；首笔真（lenet-builder `stateless_training` 85 边）；父 `f91047e063`（1393-plan-slots 并入点，builder 代码同已测假的 `df929a4033`）check_lenet 复核中（预期绿）。
- 前置因 = `6e3d9f4c0f`（"record call positions and graph signatures in the checker"，`lane/C-1216-1301-delete-old-readers`，fmt）：check_lenet 绿（68→73，只加 order），但 builder 图 `warm_steps` 丢 `<pure>`/`uses var fs` 效应实参 → 访问变 anyValue rmw。链：丢后缀→摘要查不到→anyValue/class-any（order）→ 5891201762 按声明模式等前驱写（sync）→ 15 违规（sync 多 println×2/time:now×2/stol；inline 后 269/284 各 5 前驱）。
- 修法（D-0102-15 四）：① 实例名带效应实参 ② 名字只由检查器记录身份产出、建图器不拼 ③ 缺被调者摘要当场内部错（不降级 anyValue/类任意）。**默认两卡**：**C-1216-1473**（frontend-dedup，前置因①-③，fmt，1367 后接）；**C-1216-1441**（architecture，保留）归 5891201762 一侧（graph-fuse，1410 交回后接；先看①-③修好是否 15 条消失，对真 class-any 仍过约再收窄等待边）。已报 DM（若改一卡即并 1473 入 1441）。`replaceNode` 未动；1385 等 ② 落后 rebase。
## 2027-01-02T02:43+08:00 D-0102-25：1441 分两卡同意；1473 提前；1441 修法不"收窄等待边"；最小例；父复核待证；437 新红先点名
- 一：**1473 提前于 1367**（1367 排队那趟照跑；fmt 不等 1367 交回即开写 1473，用空槽 `fn-values` 起 `lane/C-1216-1473-effect-arg-names`，底 origin/integration）。
- 二：1441 一侧的修法**不能是"收窄等待边"**（读依赖它之前对同一资源的所有写已定；`5891201762` 方向对）；15 违规 = 建图器与运行期检查对同一访问给两个答案。①-③ 后若仍有剩，改成两边用同一份事实（**1431 事实层**），不删边、不放宽检查。
- 三：**最小例**进 1441：真按类声明访问的调用，前有同类写、后有同类读；建图与运行期检查一致；四后端同结果；不依赖 LeNet。
- 四：父 `f91047e063` 复核出前锁定算"待证"；出后报红绿。
- 五：437 相对 436 的新红先点名报 DM 再谈发布；早见两条 FAIL `graph_read_facts.pure_function_reads_graph`、`export_each_if` 均在 435 红表 → 旧红，非新红（437 为 `-Tier fast`）。
- 批二十六候选（seat-2 预检 rc=0）：1447 `64eadecbf5`、1364 `3c91677112`、1443 `01c028c336`、1410 `302d4057c1`、1454 `9bb3c773e6`、1431 `8587f8f987`（+1409 叠枝待确认）；`1436-profile b5d67784af` 是 c1b 检查/临时提交，**不是工作项**，已从候选拿掉；1459、1367 冲突不进；1462 等 ②。等 437 落点后起编。
## 2027-01-02T03:02+08:00 1441 父复核：f91047e063 红但另一种诊断（PassEffectOrder）；X 收窄；1470 范围裁定
- 父 `f91047e063` 的 check_lenet **红**（run `20270102_024126_43380_m1eh`）：`RuntimeDiag::PassEffectOrder`——graph `train_stateful` node 140（调 `train_loop`）效应未排序，`camel_bench.cml:139`；**无 edge-invariant**。0b7a 时 gru 已是此 PassEffectOrder（1385 c12 族）；0b7a lenet 绿 → lenet 的 order-completeness 红首出在 (1301 绿, f910 红]；已测 1279 `65818f32aa` 红（run `20270102_025139_23804_4e87`），X 收窄到 {0c485ffa81(1330+1154), 760e45f073(1281)}。`5891201762` 仍是 **edge-invariant 类**红跃迁点（19 条，run `20270102_022735_7236_hddc`）；1441 绿判据=15 条消失+最小例，check_lenet 整体绿另等 ②/1385 族。
- **默认**：grad-slow 正跑 f910 + cherry-pick ②（`710892cd84`，枝 `lane/C-1216-1438-branch-arm-order`）的 check_lenet——转绿即旧缺陷族（②/1385），不二分不开新卡；仍红再在 {0c485ffa81, 760e45f073} 二分。
- **1470 范围**：整 `src/stdlib/transforms/transpose/` 簇（15 个含 draft 词文件；类型词口径 `GraphDraft`/`GraphDraftGroup`/`draft_session.h`/`GraphDraft*`，`GraphBuildSession` 允许、局部名/注释不算）；`reverse_loop.h`/`autodiff/`/`transpose_operator.cpp` 在 2eff 无 draft/Session 词（1457 已覆盖，`GraphTransaction`）；不造 `GraphTransaction::copy`（1439 未落），closure_expand 按现状（session 包 graph）、交回写明等 1439 落点接。旧 1440 的 rules.cpp/pullback.cpp 不碰。
## 2027-01-02T04:20+08:00 D-0102-39：At 出处=顶替节点（不另开元数据动作）；runtimeFlags 先查；三 helper 进 transforms 共用件；run155 停、换底再 -Changed
- **D-0102-39（architecture）**：一、**不另开"把 A 的元数据接到 B"动作**；造节点时 `at` 的出处可写成本图一个节点=造来顶替它，新节点出处/标签/许可取自那个节点；`At` 加这一项、各构造动作同一处取；本文件三件套（permissions/attrs/runtimeFlags）×3 与 range 两行改用它；**4 处 edit() 桥去前 2 处**（eachTakesPlaceOf、loopSpace 两行）；replace 自己不搬标签。二、**runtimeFlags 先查清**：可从节点种类/内容推出就不该从 LOOP 抄到 EACH、由造节点时定；回"有哪几位、谁写谁读"。三、`coneOrdered`/`copyRound`/`eraseWhenUnread` 进 transforms 共用件（split/vmap/tail_loop/rule_expand 迁移直接用）；`loopSpaceOf` 留本文件等第二用户。四、**run155 停掉（只此一趟）**：底取 7b6d 选成整个快层=整层跑；换底到现尖再 -Changed，仍整层就改点名（compositions、jvp_closure_call、lifted_member_call、feat/transforms、feat/modules autodiff 各计划）。**通用：底落后先换底，不拿旧底选出整层**（已广播全体车道）。
- 1439 第二段按此修订后落一笔再取终尖读数；批二十八。
## 2027-01-02T04:50+08:00 D-0102-41：1470 净 +123 照实报（条件：删净旧路/重复、用 1439 共用件；1439+1470 合计净减）；1473 换做法（BodyReader 当场报内部错）；1474 按编译器回归修 + 加不数条数的同形例
- **D-0102-41（architecture）**：**1470** 同意默认：说明注释不为行数删，净 +123 照实报；两条件：① 旧路、死代码、重复件确实删净（列清单）；② 1439 第二段抽出的 `copyRound`/`coneOrdered`/`eraseWhenUnread` 用到处换底后直接用、不留自份；**1439+1470 合计到关卡累计净减**口径不变（1470 排 1439 落点后换底接用）。**1473**：候选修再过一轮仍定位不到谁让 loss 体读不全 → 不追调用，**在 BodyReader 读不全处当场报出哪个节点、缺什么**，用报错定位，且该内部错保留。**1474**：`grad(f)<3.0>` 合法，按编译器回归修；另加一条不数条数、各构建都跑的同样写法（原 profile 例保留）。
- **1473 普通函数新例**（D-0102-36 例，`tail_value_write_order.cml`）：4 后端×reference/inline 8/8 绿，非 45722 缺口；随 1473 入 `feat.opt.inline` 永久计划。
- **1470 现状**：c1b 已换底 d52ba（tip `19c69817a6`），`-Changed`+ast-hashes/process-traces/check-layer-includes 在跑；换底前 2ddbb：B16 四份+rules_quant 四后端 0 红、transforms 432/435。
- **1474 现状**：两条 7b6d profile 旧红（run 20270102_033950_37684_bnmg；Release 探针复现）；jit_append 疑 `f7249b146d` 回归（值 `grad(f)<3.0>` 无 checker 记录→拒），append side appended=4 从 0 退回（定位 30601e40fd6 之后）；已按 D-0102-41 按回归修+加同形非计数例。
## 2027-01-02T07:15+08:00 清场：7 条落后 >100 的旧车道枝存档后删；1476 单批→438→批二十八（seat-2 起）；D-0102-45 落卡 1478
- **旧枝清场（插件提醒）**：无工作树、无人绑、落后 integration 105–106 的 7 条本地枝已打 `wip/` 标签后 `branch -D`：`lane/C-1216-1284-value-clause`→`wip/C-1216-1284-value-clause`@e79cef8aaf（3 笔）；`lane/C-1216-1341-vmap-stateful-loops`→`wip/C-1216-1341-vmap-stateful-loops`@a6bfb7efbb（9 笔，vmap 未落工作，重起从标签取 hunk）；`lane/C-1216-1347-header-stage-2`→`wip/C-1216-1347-header-stage-2`@39d28d2e1b；`lane/C-1216-1348-adapt`→`wip/C-1216-1348-adapt`@7396903e1f；`lane/C-1216-1348-generic-call-fix`→`wip/C-1216-1348-generic-call-fix`@33ce1c46bb；`lane/C-1216-1401-baseline`→`wip/C-1216-1401-baseline`@44372822cd；`lane/C-1216-1405-red`→`wip/C-1216-1405-red`@ac582c17b5。`git cherry`：除 1348 的 33ce1c（已在 integration）外其余 patch 均未上游；标签是物证。
- **1476/438/批二十八分工**：seat-1 起 **1476 单批**（只 1476；绿→起）→ 落点后 seat-1 起 **438**（pin=届时尖；1473 前后脚到则等一起）；**批二十八由 seat-2 起**：arm-skip `91247a72c1` → 850-rows `a1c66f373f` → 1466（换底后）→ 1459 `0550ab1e2a` → 齐者（1439 `2974c2acb7`、1470 `8740e0ae50`、1364 `2c37c03987`、1443、1410、1431、1473；cap 8）；seat-1 预检报 lanes 提案。**1463 暂不进候选**（(a)(b) 在写、尖 af4f013a79 只前一笔读数）。
- **fsh-dev 2 笔（72cbd5ae17 oversight 只数代码提交 + bef475a068 design editing.cn.md）** 由 seat-2 走快车道先合。
- **D-0102-45 落卡**：新开 **C-1216-1478**（language，排 1477 后；do 164 字/done 180 字）；细节见 language/history 2027-01-02T07:05 节。
## 2027-01-02T04:52+08:00 关卡 C-1216-1347（b1ed1e0510）：1347 单元2（082d00f25adf）+1347C（b1ed1e0510）已合；余项（①draft.h…④收窄包含、②graph.h 等 850A）另开 1480

## 2027-01-02T07:35+08:00 1347 卡关（单元2+1347C 已合）；开 1480 接 1347 余项；1284B 恢复说明
- **1347 关**：单元2 `082d00f25adf`（批十二 T12）与 1347C `b1ed1e0510`（`lane/C-1216-1347-context-runtime-facts`，已 in integration）为已合部分；`C-1216-1347` 卡关。余项（①draft.h/program.h/resources.h/context.h 未收包含；②graph.h 分读接口/布局（等 850A）；③gir/builder.h 私有成员；④收窄包含至 layer-includes 归零）**新开 C-1216-1480**（architecture，do 181/done 143），line next 由"1347 存档待重起"改"1480（1347 余项…等待派）"。
- **1284B 枝恢复**（见 defects/release）：`lane/C-1216-1284-value-clause`@`e79cef8aaf` 已从标签恢复；清场仅留 `wip/C-1216-1341-vmap-stateful-loops`（9 笔 vmap 未落）、`1347-header-stage-2`、`1348-adapt`、`1348-generic-call-fix`、`1401-baseline`、`1405-red` 标签。
## 2027-01-02T05:15+08:00 1438② 交回（NEW 0；批二十八候选）；kernel-tidy 空档接 1441（先只读归因）；不接 1463
- 枝 `lane/C-1216-1438-branch-arm-order`@`775d5101b6`（底 dec1a）见 release/history 05:15 节。**kernel-tidy next 1441**：先只读归因 1438② 后 benchmark 红剩哪些（GRU/LeNet/stateless_training）、落哪侧（1473 BodyReader / 1385 移交 / 1431 事实层），别动 fmt 在改的 1473 文件；1441 卡在 1473 时可接 **1480**（1347 余项）。**1463 不派第二席**（枝归 exec-unify 一个车主，规则 12）。
## 2027-01-02T05:20+08:00 1470 交回（NEW 0，排 1439 落点后换底接用→批二十九）；1439 段二→批二十八、段三（rule_expand）排 1470 后；不 cherry-pick ruleGroup
- **1470 交回**（c1b）：`lane/C-1216-1470-transpose`@`f9761acd15`，底 dec1a（5 笔 rebase 干净，range-diff 5/5 =），树净，merge-tree vs `b6cfdaab7b` rc0（tree 508bdf34d1）；`-Changed`（`20270102_050103_45316_q47n`，`cases=narrowed`，22 计划/3565 格，非整层）`3530 pass/3 fail/12 skip/20 known` **NEW 0**（3 红=block_scheduler、block_identity、transpose_loop_condition_reads_state 均 437 表）；点名 6 计划 `680 = 665 pass/3 fail/12 known`（transforms 439=436+3 旧、compositions 51=39+12 known xfail、jvp_closure_call 12/12、lifted_member_call 6/6、autodiff_library_reverse 161/161、rules_quant 11/11、vjp_loop 11/11）；ast/layer-includes/doc-links exit 0；traces report-only 1085 既有、0 trace。草稿词 0（`GraphDraft*`/`draft_session.h` 0；批准残=`DraftGraphCloneResult`×3+`cloneRuntimeGraphIntoDraft`×2（1439 `GraphTransaction::copy`）+ `GraphBuildSession::ruleGroup()` 临时口（graph_session.h:77，给 rule_expand））；删净：3 unused lambda（42 行）、`TransposeMember`、`callees` 收 `GraphId`、`TransposeMemberPlan`/`planTransposeMember`/`buildTransposeMember`/`buildReverseRuleMember` 收回/内部化、旧 draft/group 调用面、reverse-rule plan/build 重复校验（build 只吃 plan 的 facts）；`cotangentWalkOrder`→`node_order.h#reverseDependencyOrderOf`；对 dec1a 21 文件 +470/−347 净 **+123**（拆分强制 ≈+120、with 守卫 +16、迁移+说明其余 +334、删旧 draft/group 调用面 −297、旧路/死件/重复净 −50）；R29 无改、R30 报。**按 D-0102-41：1470 排 1439 落点后换底接用（closure_expand 接 `GraphTransaction::copy`、copyRound/coneOrdered/eraseWhenUnread 换底直接用、重取点名）→ 批二十九；1439+1470 合计净减在关卡看。**
- **1439 段二/段三与 rule_expand 前置**：`rule_expand.cpp` 迁 `GraphBuildSession` 要 `GraphBuildSession::ruleGroup()`（只在 1470 的 kernel 笔 `4c338f2da8`，+6 行 2 文件）。**裁**：不 cherry-pick 进 1439（两枝同带一笔、规则 12）、不先落 1470 那小笔；**1439 段二（现枝 `83af094b57`，不含 rule_expand WIP）交回排批二十八；1470 换底接用落点后，1439 段三（rule_expand，用届时已落的 `ruleGroup()`）再交**。顺序：1439 段二 → 1470（换底接用）→ 1439 段三。
- **批二十八 8 位**：arm-skip、rows（修后）、1466、1459、1364、1443、1439 段二、1438②；**批二十九**：1470、1452、1392、1475、1439 段三。## 2027-01-02T05:25+08:00 D-0102-48：批二十八不等 1476；1441 归因开工（枝 lane/C-1216-1441-class-any-waits 自 b6cf；初步在 1441 一侧事实层/重算 waits）

- **D-0102-48（release）**：**批二十八别等 1476**（第二层原因未定、时间说不准）——**seat-2 现在用就绪件起批**（1459、1466、1364…，就绪几条起几条；1438②、1439 段二、1443、arm-skip、rows 在 cap 8 内就绪先到；**1470 不进**按 D-0102-41）；**1476 绿了由 seat-1 单独合在批二十八之后**（不与编译批并行；批二十八落点 sha 出来再起）；**438 取那时尖**（1473 前后脚到仍等一起）。**1409 换底到 1431、两卡同批，同意**（已照 A 起，`bb5d18a392` 基）。**1476 若这层找到后还有第三层：先停下来把三层原因一起写给决策者看，再决定怎么修，不要一层一层补**（已转 tools-cleanup）。
- **batch 28 组成（seat-2 起）**：1459 `a1dbad0a80`、1466 `d95718836e`、1364 `2c37c03987`、1438② `775d5101b6`；1439 段二 `83af094b57`（p6 交回即收）、1443（交回即收）、arm-skip `9af9ac5e1b`（确认趟绿即收）、rows（修后）；**1470 → 批二十九**（等 1439 落点换底接用）；**1476 → 批二十八后单独一批**（批二十九或单批）。
- **1441 归因开工**（kernel-tidy）：绑 dev/C-1216-1441，枝 `lane/C-1216-1441-class-any-waits` 自 `b6cfdaab7b`（树 call-record，只读未改）；初步：15 断边=5891201762 按声明模式落的读等在 `std::cxx::small` 内联改调用点 accesses 后未重算（warm_steps/timed_steps）→ 应在 1441 一侧（事实层/重算 waits），非 1385 移交、非 1473 BodyReader；PassEffectOrder node 140 仍是 0c485ffa81×6e3d9f4c0f（1473 前置因）。若 1441 要等 1473/1431 → 先接 1480。
## 2027-01-02T05:35+08:00 整图 clone 接口问题结：closure_expand clone 接 `draft_clone.h` 现函数（收 `GraphTransaction&`），不属 1439 段二/三、不等新接口
- p6 答：① 1439 段二/段三不提供整图 copy（设计动作表 `editing.cn.md` §2 无"整图 copy"；1439 的 `copy` 只单节点 `GraphTransaction::copy(at,源图,节点,映射)`；段三只把 rule_expand 建图换 `GraphBuildSession`/`GraphTransaction`）；② `draft_clone.h` 的 `cloneRuntimeGraphIntoDraft`/`cloneRuntimeGraphWhole` 本来就收 `GraphTransaction &`（dec1a 即如此），closure_expand 只需把 `GraphDraftGroup` 换 `GraphBuildSession`、对 session.create/declare 得的事务直接调这两个 clone，不需 1439 新接口；收成"整图 clone 动作"=新动作不在 1439 卡面（若要做另开卡，归 1468/1469/1424 类，不做）；③ p6 交回写同句。c1b 现在可在 `f9761acd15` 先做 closure_expand 换 GraphBuildSession+调 clone、删净 5 残词；1439 段二落点后换底重取点名读数，交回报 1439+1470 合计净数。**1439 段二 run158：05:20 5783 tests、仅 1 已知红**。
## 2027-01-02T05:50+08:00 1441 只读归因：15 条 sync 边前驱违规在 dec1a 与 ② 后同形（根 6e3d9f4c0f → 1473 侧）；1441 等 1473①②③+1431；kernel-tidy 接 1480
- kernel-tidy 归因：check_gru、check_lenet 同形同数——`PassInternalError: Pass 'std::opt' failed ... Runtime graph 'main'/'__root__' breaks its edge invariants (15 violation(s))`，15 条全 `sync edge X -> Y is the second predecessor of one statement`（gru 341/342/343/349/356→359、341/342/343→374；lenet 251/252/253/259/266→269、251/252/253→284；=3 个 5 前驱分叉×5）；run `20270102_051539_40308_2k8z`（② 枝 775d5101b6，底 dec1a）。② 同两例在 dec1a（无 ②）逐字节同形（run `20270102_051853_33836_5bov`）→ ② 零影响；1385 移交无关；15 条在 `std::opt` 图检查处、不是 plan 项；根是 6e3d9f4c0f 丢效应实参→调用 any unknown rmw（1473 的 BodyReader/记录身份侧）；按 D-0102-15 等 1473 ①②③ 落后续测；若同访问仍两答案才由 1441 侧共用 1431 事实层（不删边不放宽）；stateless_training 非独立 plan 项，15 条即编译失败数（--stateless 只改计时协议）。**1441 卡留队列等 1473①②③+1431。** kernel-tidy **接 1480**（tree call-record，枝 lane/C-1216-1480-…）：①draft.h/program.h/resources.h/context.h 未收包含 ②graph.h 分读接口/布局（**等 850A 落**，先不做）③gir/builder.h 私有成员移 .cpp ④收窄包含至 layer-includes 归零；每次一步单独可合；先 ①③④。
## 2027-01-02T06:20+08:00 1439 段二交回（NEW 0；批二十九候选）；p6 开 1439-2 做 split/Half+tail_loop
- 1439 段二：枝 `83af094b57`、底 4188、14 文件 +1091/−893、merge-tree vs b21cab rc0 tree 892925c21a；run158 fast 324 计划 8191 项 → 8141 pass/4 fail（全 436/437）/26 skip/known 20 **NEW 0**；B16 点名全过；R29 无改；guards 0 above、traces 0；段二 transforms 净 −137、与 1470 +123 合计 −14、全枝 src +198。详见 release/history 06:20 节。p6 开 `lane/C-1216-1439-2`（自 83af）先 split 族/Half＋tail_loop；reinterp_walk 等 1424 协调（不碰 vmap.cpp）；段三 rule_expand 等 1470 落点。

## 2027-01-02T05:48+08:00 关卡 C-1216-1438（255b785261）：批二十八合 775d5101b6（1438② 内联丢返回值调用）；① 已在批二十二 7b6d9a78aa；树净、读数见 architecture history

## 2027-01-02T06:40+08:00 1438/1364 卡收；1439-2 预排与裁 A/B/C；1480 ①③ 在跑
- **1438 卡收**（批二十八合 775d5101b6；① 在批二十二）；**1441 仍留 architecture 等 1473/1431**。
- **1439-2（p6）预排**：枝 `lane/C-1216-1439-2` @`83af094b57`，已落一小笔 `efc5234de0`（`buildLinearClosure` 加 `GraphTransaction&` 重载、BIND 走 `transaction.edit().addBindNode`；旧 draft 形暂留 `transpose/walk.cpp:2995`；`node_order.h` 去旧词；clang -fsyntax-only 过、未起构建）。量：split.h 354 行 2/0、split_internal.h 3357 103/0（Half 495–2948 约 90 处）、split.cpp 8142 188/12、split_loop_cut.cpp 3043 139/2、split_reverse.cpp 289 52/6、tail_loop.cpp 497 64/3 → **548 词/23 edit**。落点：① Half（D-0101-66 四）`GraphDraft`→`GraphTransaction`、`makeCopy` 改 `transaction.copy`；② `GraphDraftGroup`→`GraphBuildSession`；③ `buildLinearClosure` 新重载；④ helper 参数改 `GraphTransaction&`。**B 走法（p6 提案、已裁同意）**：单会话 `GraphBuildSession session(ctx, built.program)`；`adopt(*transposed.program)` 后 `open(*built.forward)` 与 `open(*transposed.graph)`，同一次 commit，`addBindNode(target=transposed 新 id)`；`inlineCallableInDraft` 走无会话形；`split_operator.cpp` 改用返回的新 forward 指针/新程序、不留旧 fallback；**条件**：报旧 transposed 图是否留新程序、程序图数/GRAPH_STATS/golden 变化，若可观察则停手→与 c1b 把 `buildTransposeGraph` 收进同会话。**A 裁**：接受 `edit()` 桥、不补新动作，逐处报数、handback 单列桥清单（第 5 步归零待办）。**C 裁**：按 1411 三问默认 `declare`；`copy` 搬出处等为 D-0102-39 ① 既定语义；golden/期望若变先不改、按 R29/R30 单列，diff 大先报。**run158 尾清理**：ssh 子进程 23392/工具 46320 自 05:24:52 挂到 05:36:03 由 p6 `taskkill /T /F` 收、registry 行未变、读数完整。
- **1480（kernel-tidy）**：第 1 步 `fd8f4b19b4`（3 文件 +40/−26 净 +14：draft.h −11、resources.h −5、sync_wait.h +28；SyncWaitKind 只剩 sync_wait.h、resources.h 不再含 draft.h）→ -Changed（release，命中 11 计划，按 plan-selection 非整层）+ ast-hashes/process-traces 在跑；旧 1347 弃枝留 tag `wip/C-1216-1347-header-stage-2`@39d28d2e1b 两笔（`30b92d0713` ③ 五处 Builder 私有 inline 移 .cpp；`39d28d1e1b` ① resources.h 去 draft.h 包含）对现尖 merge-tree rc0，按 ①③④ 逐笔重放+现尖复验、不照抄旧读数；④ 底数 `check-layer-includes` 26 counted（kernel-internal 17 / module-to-compiler 7 / module-to-std-nonpublic 2），拆法做完 ①③ 再报；② 等 850A。
- **150? no**；**卡收**：1438、1364、1459、1466。
## 2027-01-02T06:55+08:00 1486 开卡并插到 1480 前（1438② computedAfter）；1480 第 1 步读数、第 2 步在跑
- **1486**（1438② `draft.cpp computedAfter` 走到 8192 步当"不在它之后"；D-0102-52）：交 1438 作者 kernel-tidy，先于 1480 余项；先答"同块前一个是否真算在后一个之后"并给例子，不会→删查找，会→一次走完用于整条链、无步数上限、不每对重走；报数百语句函数内联前后耗时；随批二十九（赶不上→批三十）。见 release history 06:55 节。
- **1480**：第 1 步读数 2580/2564/2/14、NEW 0、tree clean、净 +14；第 2 步 ③ `7d4d4fe722`（4 文件 +27/−17）点名 4 计划四后端在跑；① 余下逐 TU、④ 26 条拆法待报。
## 2027-01-02T08:15+08:00 关卡 C-1216-1486（0857ccb67f）：批三十落 0857ccb67f（合并 1958a4328f 第二父 31236b62e4，读数尖 a3504299de 同源树）；draft.cpp computedAfter 改 EffectAfter 一次走完无上限（+188/−29）；-Changed NEW 0；14 点名 1085/2 均在 438 红表；耗时探针 opt 1.17→1.16 s、noopt 139→142 ms；guards 0/layer 26 不变；R29 无

## 2027-01-02T08:19+08:00 D-0102-65：1441 改为两步（摘要一次算 + 函数值调用从类型读）；1473 留
- **D-0102-65（architecture）**：1473 留着（LeNet 靠它），但 `body_reader.h` 变成按写法一种种认的读法，**GRU（1441）不要在上面再加一种**。问题三处：调用穿几层包装写死最多 4 层；"记录没写明白、参数里有函数"当成求导类变换并入参数函数效应（猜的，带效应原生泛型会漏）；每次调用重走被调函数体、不记结果，递归碰到正在读的函数答不完整（GRU 停点）。
- **做法两步**：① 每个函数声明（和每个泛型实例）效应只算一次存成摘要：自己直接碰到的资源 + 调用谁 + 把哪个函数参数传给谁；互相递归一组从空集反复并到不变；**GRU 最小例入用例**（收回调、自递归、把回调传下去，效应正好等于回调效应）。② 穿函数值的调用效应从值的类型读（`grad`/`with_grad` 等签名写明"结果用到的资源就是参数函数用到的"，检查器按普通类型代入）；签名没写明的**先列清单报决策者**、不在读法里猜。两步做完删按写法分支与 4 层上限、净行数应下降；`bodyReadsParameter` 若还需要从摘要答。
- **先交（决策者看过再写第二步）**：最小例、现在停在哪一行、要补签名清单、估计行数（第一步摘要+最小例可同时开）。卡 1441 已按此改写（do 190 字）；1478/1463 同目录不同函数照常。**批三十一起批口径改"就绪几条起几条，不等 6 条"**（已告 seat-2）；439 照 seat-1 08:26 起。1480 边清单到时报决策者。
## 2027-01-02T08:27+08:00 D-0102-66：1441 第①步照开；第②步写法按语言参考 `uses F`（不新定）
- **D-0102-66（architecture）**：1441 第一次交付好，**第①步（摘要+互递归一起算）照做法开工**；停点与例子都对。**第②步写法不新定**——`docs/reference/evaluation.cn.md:177`：类型声明没有形参名就引用类型参数；`uses F` 是函数类型 F 的资源，F 的子句开放时它也开放，F 不是函数类型时报错；例 `type Gradient<F> = <...WithOf<F>>(...ParamsOf<F>) => Tangent<FirstOf<WithOf<F>>> uses F`。
- **一、** `types.cml`：`Gradient`、`ValueAndGradient`、`GradientAndAux`、`Vjp` 各补 `uses F`（`ValueAndGradientAndAux` 是 `ValueAndGradient` 别名自动跟）；`Pullback` 写 `pure`（不重跑原函数）；`grad`/`with_grad` 本身仍 `pure`（构造不执行）。**二、** 先查编译器认不认类型声明里的 `uses F`；不认就先单独实现这一条（解析、代入时填 F 资源、F 非函数类型报错），带正反两例，作第②步第一笔。**三、** 检查器从值类型读效应，删 transform 猜法与 4 层上限；库里别的派生函数类型漏写子句会在哪露出来，写进交回。**两步分开交**；第①步净增没关系；行数估计已认可。
- 已转 lane-fmt；次序：1491（1473 内部错族，挡 439）先，然后 1441 第①步；第②步的"编译器认不认 `uses F`"可先只读核查。
- **439 暂停中**（seat-1 未起，等 1491 修复落点+卡表行确认）；**批三十一**照起（seat-1 做预检：merge-tree rc + changed 读数对照 438 表 ∪ 28 条 base-new `081610_45148_dqbd`）。
- **1460/1410 次序**：1460（grad-slow，`generic.cpp` pruneBranch carried-gate 循环 ~1366-1373 窄修）先落；1410（graph-fuse，同文件 `joinBlockFragments`/980/1015/1536）换底到 1460 落点重验再落；1410 枝探针 `PROBE fprintf` 交回前删净。
## 2027-01-02T08:40+08:00 D-0102-68：1473 退回重交；1441 不受影响（第①步另枝）
- 1473 现在就退回（`revert -m 1 0857ccb67f`，只退 6 文件），批三十一在退回落点后起；1473 内容+1491+`uses F` 一枝重交（先撤退回），交回全绿才合；1441 第①步（摘要+互递归）另枝、退回落点后换底；第②步"检查器从值类型读效应、删猜法与 4 层上限"与重交枝协调（lane-fmt 定，交回写明）。点名规则：改 typecheck 的枝固定加 modules.autodiff、transforms.*、compile.module_cache_readback 三组。
## 2027-01-02T09:14+08:00 关卡 C-1216-1443（478c55c12e）：批三十一落 478c55c12e（枝 50f28ad18ce4，与 1461 同枝）：用户算子收带移动捕获闭包参数保留捕获方向；例读 4.0；点名四后端 888=867/1/20 known（唯一旧红 transpose_loop_condition_reads_state）。

## 2027-01-02T09:44+08:00 关卡 C-1216-1431（f94be44401）：批三十二落 f94be44401（合并 8b925f96e9，枝 5deb2bb187）：建图器效应与可换序改由事实层答（EffectAnalysis/core.effects）；建图器走查与缓存删净；点名四后端 NEW 0；guards/AST/traces。

## 2027-01-02T10:08+08:00 关卡 C-1216-1470（388bd7196a）：批三十三落 388bd7196a（合并 dbf3516b60，枝 a39ffe561e）：transpose 迁 graph-edit 事务余项；7 点名 359=327/0/32 known xfail；-Changed 3573=3538/3/12 NEW 0；21 文件 +503/−379；transforms 净 vs 478c +118；R29/R30。

## 2027-01-02T11:28+08:00 1468/1469/1511/1514 卡面与 ④-1 交回
- **1468**（exec-unify）：裁 = defun→`pick` + `pick` 去 `beginBranch` + 连续 6 处 + `broken_boundary.cpp:160 snapshotOf`；两段式 3 处（jvp beginBranchesIn、rule_expand、branch_walk→reinterp）不改 → **1511**（after 1439/1448，S 族回调重写）+ 补迁不动者 + 删 `branch_draft.h`；`branch_arms.cpp` 保留（`validateRuntimeBranchArms` graph.cpp:3261 payload 校验）。卡面改（`037471e423`）。
- **1469**（pack-params）：实测 `GraphDraftGroup` tiles/src **3 处/2 文件**（compiler.cpp:1038、graph_regions.cpp:862/:889），非 30 → 卡面收窄 (a)：3 处改 `GraphBuildSession`（净 0 可）；tiles 旧 draft 面（RuntimeGraphDraftSession 13 行/7 文件 + GraphDraft/NamedEdit/decode 24 行 + include 8 行 ≈30 站点）→ **1514**（排 S/R/pullback 迁完 1439/1448、1511 后）。起枝等 1485 落点 `ca6829b5db`。
- **④-1 交回**（kernel-tidy）：`lane/C-1216-1480-header-edges` @ `033485651b`（底 a3df，3 笔，13 文件 +81/−27）：13 计划四后端 1040=1035/1/4（唯一红=旧 tiles.gpu_scope.placement_without_a_device）；guards 0/layer-includes 23/AST/doc-links 981/R29 无/R30；"为什么够"。**底变**：倒 1485 落 ca6829b5db → 换底重取 13 计划再进批 34；随后 ④-2..④-5 链（尖 b8bffb583e 重取）19 计划进批 35；②-1 其后。
- **1491/1502**：1491 改法见 frontend-dedup history（D-97 四）；1502 等 1491+1441①。


## 2027-01-02T11:56+08:00 ④-1 交回（`227b92bca8` 换底）、1468 交回（`821724b801`）、1517 开卡
- **④-1（kernel-tidy）**：新尖 `227b92bca8`（3 笔，底 `ca6829b5db`；旧尖 `bd0486ae54` 只含 a3df 不含 ca6829 → 已换）；重取 `20270102_113345_18184_i2on` 13 计划四后端 1040=1035/1/4，唯一红 `modules.tiles::gpu_scope.placement_without_a_device`（440 表）；binary sha `8792be4f52c9`（11:38:52）、layer 23、AST 0、traces 旧账 1081、树净、merge-tree rc0、D-86 行在；进批 35。
- **1468（exec-unify）**：枝 `lane/C-1216-1468-branch-draft` @ `821724b801`（父 ca6829，1 笔，树净；src 净 +64：graph_txn +18、defun +29 含 region-result 小修 4、pullback +13、each +10、split −6、broken_boundary −1）；run A `-Changed -ChangedBase ca6829b5db` `20270102_113415_28116_nn89` 10741=10681/12/28（35 目标，wall 577.1 s），12 红全基上既有，`[NEW] 0`；run B defun 点名 `-Tier all -Backends all` 37/37（含 slow 四后端 4.21 s）；9+1+1 处迁 pick，两段式 3 处+walk 留 1511；`branch_arms.cpp` 不删（`validateRuntimeBranchArms` 不读 branch_draft，提交封印的一部分）；merge-tree vs `0b3b099d28` rc0（`66b6e1a70ae`）；D-86 行在；进批 36。
- **1517 开卡**（architecture）：1441① 两 part 同形足迹收尾（三个 own* 字段），因约 +210/−150 超 150 行按 D-0102-103 先落 (A)+(B)；grad-slow 的 (A)+(B) 已报 patch 行数（src +107/−11 + 2 新例 + 2 `.cml`）。
- **④-2..④-5 链**换底 `227b92bca8` 起 19 计划；`lane/C-1216-1480-nvm-public` 9 笔（提醒）：若为逐步可合各步保留并说明，中间态先并；读数已做过的原样进批。

## 2027-01-02T12:16+08:00 批 35 落 ae3e216f0f（1493 + ④-1）
- **落点** ae3e216f0f（12:12；p1 5f0f1a716c 自动重合（远端在批中前进 3cc69cd813→205d2512d4→5f0f1a716c）；p2 0b21e850cb（守卫棘轮 layer-includes 26→23）→3cc382185261（④-1 合并：p1 76dde7b9d61b + p2 227b92bca8）→76dde7b9d61b（1493 合并：p1 3cc69cd813 + p2 0b29f89576））。1493=37 文件 +1044/−418；④-1=13 文件 +81/−27；moved 9421→9422（+1 compile.module_cache_match_shape/module_cache.match_shape_record）；guards 只降；builds 1×309.7 s、total 1196.2 s（两轮重合+97 s 生成物）；祖先三枝 rc=0。
- **1493 卡关**（module-cache）；**④-1（1480 步骤①）落**，1480 余项（graph.h 分两头等）仍开；④-1 旧枝名 lane/C-1216-1480-header-edges 仍留作 C-1216-1480 头文件牵连。
- **后端口径**（D-0102-106 一）：1493 两跑显式 -Backends nvm,fvm,jit,prl；④-1 与 ④链 显式 -Backends all；1468（-Changed + -Backends all）、1469、1449 均已全后端。DM 已改 camel-remote：-Plan 点名不写 -Backends 一律四后端（合入前各线显式写 all）。

## 2027-01-02T13:01+08:00 关卡 C-1216-1468（963fc58f98）：批三十六落（963fc58f98）：枝 821724b801（6 文件 +625/−562，src 净 +63/+64）；defun 改走 pick、pick 去 beginBranch、两段式 3 处、broken_boundary snapshotOf；9 个 pick 迁移；LeNet 37/37；-Changed NEW 0；moved 0；build 96.1 s

## 2027-01-02T13:01+08:00 关卡 C-1216-1469（963fc58f98）：批三十六落（963fc58f98）：枝 ad74e9a33b（2 文件 +5/−5）；点名四后端显式（nvm,fvm,jit,prl）；-Changed NEW 0；moved 0；build 96.1 s

## 2027-01-02T12:23+08:00 批三十六落 963fc58f98（1468 + 1469）
- **落点** 963fc58f98（p1 39102180dc 文档批自动重合；p2 f6516809a9 → 9be8f9da98（1468 合并，p1 ae3e216f0f + p2 821724b801）→ 1469 合并（p2 ad74e9a33b））；moved 9422→9422（0/0/0）；builds 1×96.1 s、total 515.3 s；推成。
- **1468**（exec-unify，枝 821724b801）：6 文件 +625/−562（src 净 +63/+64）：defun 改走 pick、pick 去 beginBranch、连续 6 处、broken_boundary snapshotOf、两段式 3 处；9 个 pick 迁移；LeNet 37/37；-Changed NEW 0。**卡关**。
- **1469**（pack-params，枝 ad74e9a33b）：2 文件 +5/−5；点名四后端显式（nvm,fvm,jit,prl）；-Changed NEW 0。**卡关**。

## 2027-01-02T12:54+08:00 批三十七之 b 落 b826493f6c（1449 + 1480 ④链）
- **落点** b826493f6c（p1 cb92161304 fsh-dev 合并，自动重合；p2 d6602850a4 守卫降基线提交，check-layer-includes 23→6）→ 768a2fd36c（④链合并，p1 13bc739059 + p2 da1d7dae51）→ 13bc739059（1449 合并，p2 7220837966）→ 底 03cdc99ec9；**1449** = 22 文件 +8/−230、**④链** = 6 笔 83 文件 +507/−346（底 39102180dc 起，④-1 已先落）；1441① 不在祖先链；moved 9422→9422（0/0/0）；builds 1×919.2 s（近满编：④链 83 文件头搬家 + 1449）、total 1631.2 s（含 87.9 s 生成物重录与自动重合）。
- **1449 卡关**（tools）：43 个无人调用的头内访问器/辅助删除（第 2 批）；-Changed 8839=8757/7/55 NEW 0（7 红皆 440/442 旧表）；-Check all 唯一红 clang-syntax 为环境缺头/源（非本枝）；guards/AST/traces 绿。
- **1480 ④链（nvm-public）落**：节点 VM 的 run 经自有头到 modules，6 笔（e5c1ab73dc error site 经 core accessors；4dcd38b9ab profile hooks 与 build-mode switch 入 core；5e602dba52 modules 去 transforms 不名的 compiler 包含；fa48dabd22 operator record 入 core；3263d7de07 kinds 的值在 facts 层声明；da1d7dae51 node VM 经自有头到 modules）；layer-includes 23→6。**1480 仍开**：①剩余包含收窄、② graph.h 分两头（②-1 预备 915dd03aed，待换底；等 850A）、③ gir/builder.h 私有成员（kernel-tidy 在 lane/C-1216-1480-builder-private，24 组单用者私有类型移 .cpp，builder.h ≈−282、净约 +40，按整卡结算、规则 30 行数只作进度）、④ 收窄公开包含目录至 layer-includes 0 后删检查。
## 2027-01-02T13:08+08:00 关卡 C-1216-1441（1ab0f03efa）：批三十八落（1ab0f03efa）：枝 bc051604c9（12 文件 +878/−18，src +772/−17）；冷编 CPU 同窗 A/B 三组不慢（stdlib −2.0%、big_grad −5.9%/−2.6%、fib 噪声内）；772 行去处：②B 删旧读法净约 −420（1491 后重算）、+87 消费方删 0、约 70 归 1517；单一出口只 type_checker.cpp:11779 读摘要；点名 51 目标/50 计划 2321 例 NEW 0；-Changed 7651=3 旧红/28 skip NEW 0；新例 3 条+AST 2 行；moved +3

## 2027-01-02T13:07+08:00 批三十八落 1ab0f03efa（1482 + 1441①）
- **落点** 1ab0f03efa（p1 06df615065 记录批自动重合；p2 48efabfbd39c）→ 48efabfbd39c（p1 0d4979617990 合并 1482 的 p2 cfdc9d5b34；p2 = 1441① 枝尖 bc051604c9）→ 底 b826493f6c；**1441① 首次落**（祖先 bc051604c9/cfdc9d5b34 rc=0）；moved 9422→9426（+4：1482 的 rule_shape_record + 1441① 三条 callback/effect 例）；guards 0 升无降；builds 1×360.1 s（1482 8 文件 + 1441① 12 文件 → 306 targets；含 builder/type_checker/effect_summary 头）；total 583.3 s。
- **1482 卡关**（defects）：规则形状进记录；8 文件 +295；点名 `compile.module_cache_rule_shape_record` 四后端 1/1、`frontend.ast_record` slow 1/1；-Changed 6925=2/15 NEW 0（两旧红：transpose_loop_condition_reads_state、tiles.gpu_scope.placement_without_a_device）；AST 6901 0 stale；R29 三行；moved +1。
- **1441① 卡关**（architecture）：效应摘要；12 文件 +878/−18（src +772/−17，test +106/−1）；**CPU 口径 A/B**（--no-cache --time-phases，taskset -c 2，R=5，90 runs）：wall 不可用（load 50–77），CPU 编译 stdlib −2.0%、big_grad −5.9%/−2.6%、fib 噪声；fvm stdlib −3.1%、big_grad −3.8%、fib −1.8%；**772 行账**：+556 effect_summary.h；旧 BodyReader 563 → ②B 净约 −420（1491 后重算）；+87 消费方删 0；约 70 归 1517；`buildFuncBody` 2342/2364 重复算 bodySignature → ②B 必删；**单一出口**：只 `type_checker.cpp:11779` 读摘要（其余 0）；点名 51 目标/50 计划 2321 例 2297/1/3/20 NEW 0（旧红 transpose_loop_condition_reads_state）；-Changed 7682=7651/3/28 三红旧 NEW 0；新例 3 + AST 2 行；moved +3。**D-116 走 A 路**（1491 先落、②B 紧随）。
- **1519 新开**（architecture）：新面 `GraphDraftGroup::encode` 的 commit 缺旧 `closeDrafts` 三步收尾（normalizeChainPlaces/dissolveUnorderedGates/rehomeOrderEdges）→ order-only gate 令 encode 报 GATE 无 sync 前驱；D-119 定：收尾抽一份、新旧提交面都调它，p6 在 split 的绕过随卡去掉；已派 exec-unify（A 交回后空出）。
## 2027-01-02T13:20+08:00 1439-2 交回；1448 派 p6；1385 判定等 1491；1519 绕过位置
- **1439-2 交回**（p6-audit，`lane/C-1216-1439-2`@`68d17f1e5b`，3 笔 `9755342c86`/`c708b28e17`/`68d17f1e5b`，底 ca6829b5db；10 文件全 `src/stdlib/transforms/` +868/−755；`-Changed -Tier all -Backends all` 1631=1595/2/32 **NEW 0**，2 红皆既有（transpose_loop_condition_reads_state、benchmark_gradients_vs_torch）；`grad_vjp_g_linear.nvm/.fvm` 绿；`with_grad_case_study` 超时按负载记；R29 无；guards 0 升；树净）。根因：新面 `GraphBuildSession`/`GraphDraftGroup::encode` 未重放旧 `closeDrafts` 三步收尾 → stage 在 forward inline 捕获 callee 带入 order-only gate。**1519 要去的五处**：`split.cpp:7934-7948`、`split_loop_cut.cpp:2064-2073`、`2832-2842`（三个 addGateNode 写点）、`split_internal.h:1824-1834`、`2920-2925`（copy 侧 order-only gate 当转发值）、`split_reverse.cpp:281-297`（stage 收尾循环）。残面：draft 词 198（jvp 141 等 1448；reverse_rule 17 既有）、桥清单 377 call/45 op（`D:\Temp\c1341\bridges1439_2_new.txt`）；卡 1439 仍开。
- **1448 派 p6-audit**（C-1216-1448，P18）：先交分段清单（用 1439-2 的草稿词/桥清单基线），再按段迁；枝 `lane/C-1216-1448-jvp-shared-walk` off 现尖；1439-2 落点后换底；与 1519 协调。
- **1385 判定**（合并位催 12h）：`lane/C-1216-1385-benchmark-slow-red`@`56881eac8a`（1 笔，3 文件 +246/−79，基 `bb5e097` 110 behind；对现尖冲 `draft.cpp`/`draft_inline.cpp` 来自 ④链等）；四问：还在做、被 1491 挡、不丢、非作废 → **1491 落点后 stream 换底+解冲突+复取读数**；不插到 1465 前。

## 2027-01-02T13:36+08:00 D-0102-126：1517 一笔不拆；1448 S1 范围同意
- **1517 一笔交、不拆 (A)+(B)**（实测净 −32、原拆前提不在）。**1448 S1 范围同意**（可动 `reinterp_walk.h/.cpp` + `vmap.cpp` 3 行 `WalkState`→`GraphBuildSession`，不做 1424 回调化）；分段清单照旧先给决策者。

## 2027-01-02T13:37+08:00 不做 C-1216-1526：并进 1448 的 S1（决策者裁）：reverse_rule.cpp 18 处只是旧头与变量名，与 S1 同一件事；若发现要动逻辑另报

## 2027-01-02T13:39+08:00 D-0102-127：1448 S1 可起；S7 并进 S1；S2 前先交一页接口
- **S1 现在可起**（1439-2 落点之上起枝）。**S7 并进 S1**（`reverse_rule.cpp` 18 处=旧头+变量名，与 S1 同一件事；要动逻辑则停报；1526 已撤）。
- **S2 动手前先交一页接口**（决策者看过再写）：提升后的值怎样表示值的一半/方向的一半/两半合成的对；`with` 里会动的位置怎样表示；**vmap 是特例还是两种形状**；`WalkHost` 新增哪些问题、各由谁回答；**共用走法里不许"是不是 jvp"判断、不许按变换名分叉**；`liftedCapturedFunction`/`liftedBindOf`/`liftedClosureCode` 最后剩哪个；配"带捕获的闭包、捕获里有一个会动"的例子逐步写各方答案。
- **S2–S5 的 `liftNode` 回退是过渡**：每段交回报还有几类节点走回退（只减不增）；**S6 归零并改掉头注**。**净行数是结果不是指标**（没达预估写原因、不凑数）。**每段加读数：`jvp` 与 `grad` 编译 CPU 时间**与上段对照（粗比、构建机），慢 >5% 说明原因。其余判据照清单；需内核新动作停问。
## 2027-01-02T13:39+08:00 批 40 落 `fd906dedb6`：1480 ③（kernel-tidy `8b33314b50`）
- **批 40（单条）落 `fd906dedb6`**（p1 `a22b5b03b8` fsh-dev 文档/计划笔 + p2 `218ffe4c16`=1480③合并；枝 `8b33314b50` 祖先 rc=0）；13:39 推成；**moved 0**；guards 0；**builds 1×177.5 s、total 485.2 s**（builder.h 私有类型入 cpp，42 闭包 TU 等）；推时被拒一次（尖被 444 钉点/文档笔推过），自动重合后成。
- **1480 ③**：13 文件 +342/−305（净 +37）；builder.h 7422→7162（−260 行私有类型入 9 个 .cpp）；读数 6782=6765/2/15 **NEW 0**，2 红旧表；layer/AST/doc-links/traces；R29 无。**卡 1480 不关**（②-1 `915dd03aed` 待批、④ layer-includes 归零待做）。
- **1448**：S1 可起（1439-2 落点之上）；S7 并进 S1（1526 已撤）；S2 前交一页接口；每段报 liftNode 回退类别数、`jvp`/`grad` 编译 CPU 时间对照；净行数非指标。
## 2027-01-02T13:52+08:00 D-0102-128：1517 新尖只跑 14 点名、整层由晋级覆盖
- **1517**：旧尖整层已零新红（477 计划/10571 条：10528/12/31；12 红全 442 表）；换底只解 `builder.cpp buildFuncBody` 一处相邻行（批 40 的 `_` + 它的 `measured.anyOf().empty()`），新尖 `3e889d105d`（底 `466a6a7544`，range-diff 1→1，7 文件 +130/−162，merge-tree rc=0 树 `75e54ce2d4`）→ **新尖只跑 14 份点名即可交回，整层由晋级覆盖**；已起跑的整快层让它跑完、不必停；**整层选法不各再跑一遍**。交回后接 1524。

## 2027-01-02T13:57+08:00 graph-fuse 探针：9276 次 handover、insert 10、clamp 0；5 红判
- 探针（30 计划 1353 例，临时已删）：handover 9276 次（Pick/分支 5055、Gate 2368、Func 1666、Oper 187）；**insert 仅 10**（Gate 8、Oper 2）、clamp 0 → 真实分支 5055 次零插入，支撑 D-120 退路注释。
- 5 红判：② `opt.inline_cycle::inline_cycle.within_call_no_pass`、③ `transforms::transpose_loop_condition_reads_state` **是 442 表旧红**；④⑤ `with_grad_case_study` nvm/fvm = load 60–72 超时（load-induced）；**① `opt.effects_kept::pass_written.inventory.nvm` 不在 442 的 14 fail、444 在 3aabf328e4 fail 14 同 442 → 尖上绿**；它枝底 `b826493f6c`（批 38 前）→ 令其 **rebase 到 `466a6a7544` 复跑**：新尖仍红 = 其 fix 引入（PassEffectOrder）要修；绿 = 旧底相对。DCE 旧码红证可用；fold 退路例因 DCE 先 abort 未拿红证 → 照实写+计数为据。

## 2027-01-02T14:15+08:00 1498 派给 lane-fact-query（空槽）；1513 两慢扫尾器加 cache root；1439-2 换底新尖 40681a3f4b
- **1498（architecture）→ lane-fact-query**（空出开发槽，按线的次序；旧 lane 久闲；用会话 id 自绑 dev/1498；树 `Camel-wt\rule-registry`、枝 `lane/C-1216-1498-rule-registry` 从 `1d8e3c7a43`；避让 1491/1502 在飞文件）。
- **1513（tools-cleanup）**：guard+runner+自检+docs 就位；唯一写 install 者是慢层 `backend-differential.mjs`/`cml-sweep.mjs`（无 cache root 直写；fast 候选全净、96 快计划 dry-run 净）→ 给两扫尾器 per-case 临时 cache root + 假树主机探针 + enforce-run 点名计划/自检/gate；人工 dev 扫尾器不在任何计划（列名留后续）；整快层不跑（规则 27）。
- **1439-2（p6）**：换底到 `1d8e3c7a43` → 新尖 `40681a3f4b`（range-diff 与 e6b6f9a685 三笔同）；旧底 run `20270102_133453_36948_thez` 1631=1595/2/0+32 xfail+2 NOTCOMPARABLE、NEW 0 vs 442、2 红既有；新尖重跑 14:12:44 起（load 68）；R1 WalkState→session 实 7 行+include（非 3 行，机械替换）。落点后 p6 绑回 1448 开 S1。
- **1465（stream）**：修前探针 (c) 0 命中（4 处打点、4 趟 0）；UAF 定性=求值 check 的 checker 与 scratch 树生命周期错位（非空源回退）；D-112"0→内部错"作后续项；换底 `522961cd30` 枝 `e9f174f7b9`+`c45b45b25b`（6 文件 +491/−41，merge-tree rc 0），ASan 重编中。
- **1491 第一笔** `f5d2a7a610` = 1473 记录落地去掉"缺记录即内部错"收紧（符合 D-128(b)：LeNet 先落、收紧留第二笔且第二笔删回退、不撤收紧）；48 计划快层排队等 build slot。

## 2027-01-02T14:22+08:00 D-0102-142 并进 1448/1439 三条；1439-2 换底重跑中；1528 例① s1 快车道
- **并进 1448 S2/S3（p6）**：分支节点两套写法（`GraphTransaction::pick` 与 `branch_draft.h finishBranch`），后者四使用者 `branch_walk.h:175`、`jvp.cpp:3077`、`rule_expand.cpp:1196`、`transpose/walk.cpp:2290`；迁完删 `branch_draft.h`。
- **并进 1439 后续段（p6）**：`loop_to_each` 半途失败仍提交→应整体放弃；`round_copy.h:41` 每节点线性查找→换位图。
- **单独一笔（p6）**：`split.cpp:1729` 仍按末段名字找被调图→改按规则右边记录的图身份取。
- **1439-2（p6）**：新尖 `40681a3f4b`（底 `1d8e3c7a43`）新尖重跑 14:12:44 已起（~30–40 min），旧底 run NEW 0、2 红既有；落点→p6 绑回 1448 开 S1（R1 行数实为 7 行+include）。
- **1528 例① s1**（pack-params）：枝 `lane/C-1216-1528-showcase-update@84a798582e`（底 `1d8e3c7a43`；只动 `test/plans/feat/showcase_s1.plan.toml` 与 `showcase/s1-stream-fib/README{,.cn}.md`）→ 不编译快车道；四后端 4/4（run `20270102_141342_18112_1x26`，0.1–0.3 s，load 77 时段）；选中规则已有；缺口无。

## 2027-01-02T14:28+08:00 1439-2 四栏齐（新尖 40681a3f4b，重跑中）；S1 R1 实算；次序 S1→②③→S2
- **1439-2 四栏齐**（p6；新尖 `40681a3f4b`，底 `1d8e3c7a43`；range-diff 3/3 同；新尖重跑 14:16 测试起，预计 ~14:45–15:00 出）：**R29 无**（10 文件全 `src/stdlib/transforms/`，无 test/golden/新例）；**R30 净 +112（+851/−739）**，三点各一读者/删除项（`buildLinearClosure` 事务形式；reverse split 改 `GraphBuildSession` 删旧 draft-group 路；split harness/loop cut/tail loop 改 session、两半 builder 先声明后建 commit 一次）；余旧路：split layer inline 仍 1 处 `RuntimeGraphDraftSession`、`session.ruleGroup()` 2 处桥；**D-86** 10 文件全 transforms、`-Changed` 8 目标（6 组 18+ 计划）+`graph_values`；树净、merge-tree rc 0（树 7e7d03717b…）、merge-base=尖、guards 0、AST 0、traces 3 commits 0、doc-links 0。
- **1448 S1 R1 实算更正**：`vmap.cpp` 7 处 11 行（2518–2523、2540/2541/2543、895/2283）+include 2 行；`reinterp_walk.h` 4 行；`reinterp_walk.cpp` 5 行（266/321/336/761/785）+3 注释词；`materializeFunctionValue`/`expandRuleRightSide` 各 1 处 `session.ruleGroup()` 桥（S1 handback 桥清单列明）；全机械替换、无回调化、无 1424 内容。
- **次序**：S1 → ②③（1439 后续：`loop_to_each` 半途失败整弃 + `round_copy.h:41` 位图，一笔；`split.cpp:1729` 按规则右边图身份取，单独一笔）→ S2（① 分支两写法收口+删 `branch_draft.h` 放 S2/S3；S2 接口页先发 DM）；②③ 不挡 1439-2 落点。

## 2027-01-02T14:35+08:00 D-0102-145（审查第二路：内核与执行）：1519 并三条、与 1530 同归 exec-unify；1505 优先；850 两条
- **1519（exec-unify）并三条**：① **提交收尾只留一份**——`replaceNode` 交接效应链段（`graph_replace.cpp:666-720`）与 `GraphDraft::handEffectChainOver` 两份，前者还用 **8192 步截断的 `isComputedAfter`**（截断答"不在其后"→连反）→ `replaceNode` 调 `handEffectChainOver`；`isComputedAfter` 其余五处（`generic.cpp:1058、1129、1453、1536` 等）改 `EffectAfter`，删它。② **`pick`/`loop`/`each` 中途拒绝**留半成品、臂调用挪到外层变无条件执行 → **拒绝什么都不留**（与 `copy` 同承诺）。③ 事务 `replace`/`erase` 只回真假、`stdlib/graph/txn.cpp:381-405、672-683` 重写前置判断 → **交回拒绝原因、判断只留内核一份**。**与 1530 同一人做**（同一段代码）。
- **1505（pack-params）优先级提高**：`ContainmentAnswers` 缓存有错——`reached` 按（图号，版本）存、`footprints` 只按图号存（`pass.cpp:2587、2597-2607`）；A(图5 v10)→B(图5 v20)→回 A 会拿 v20 足迹判 v10；拒绝提前返回留本轮足迹；`thread_local` 不归 Context。事实化后**键带版本**、**加交替小例**、拒绝不留足迹、归 Context。**1500 落点后先做 1505、排在示例改写之前**。
- **850（reds-448）并两条**：`keptRelease` 移出公开计划结构（只有规划器自读）；`forkSharedHolder` 两条件不同（`<= 0` 与 `== 0`）→ 写明有意或改一致。

## 2027-01-02T14:36+08:00 D-0102-157：S2 接口页方向对、改三处直接做；vmap with 形参与三结构节点归 S2；1498/850 同意
- **D-157 对 S2 一页接口页（"不是两种形状"同意）**：① 四个新问题（`liftVariant`/`liftedSignature`/`captureLiftLayout`/`liftPort`）**合成一个"布局"**：host 给该函数本次提升下的**提升后端口表**，每端口写来源位置（普通/`with`/捕获）与值还是方向；签名、体内端口、调用实参次序、`Bind` 捕获次序全从表推出；变体键=哪些位置在动（位置集合、不定宽掩码、>31 形参可）。② 行改三名字：`whole`（整值）、`value`、`direction`，写明哪几个有效；缺的由走法向 host 要一次并记住；`pairsValue`/`valueLegOf`/`directionOf`/`liftedValueOf` 不再是 host 问题；host 只答"类型 T 提升后是什么形"+怎样成对/拆。③ `store()` 不是问题：行表归走法所有；`JvpLift` 旧 store 在 S2 删；过渡不许两份同写。`liftedCalleeOnce` 失败记失败（同 jvp 拒绝丢失写法）。**每段报净行数 + jvp/grad/vmap 编译 CPU**。
- **范围变更**：**vmap 带 `with` 形参**（1536 原①）由 S2 布局自然得到；**成员读取、构造、常量三结构节点**（1536 原②）也归 S2；**1536 那张卡不另做 ①②**，只留 ③ reinterp 用户规则集、④ split 捕获字段函数值（grad-slow）；p6 与 grad-slow 对先后。**1498 照现状交、同意；850 的 101 全在枝上修、不建表认领、先修最大两类再重数、不逐条修（同意）。**

## 2027-01-02T14:55+08:00 1500/1508 读数：12 条 443 表外真回归（压住交回、查根因）
- **107 点名 host run** `20270102_135206_22952_yyl3`（枝 `944dc5aebc`，`-Backends all -Jobs 8 -Build release -Check all`）：total 2936, pass 2902, **fail 23**, skip 11。旧红 3（443 表内：modules.onnx export_each_if、opt.inline_cycle within_call_no_pass、arrangeable_families loops_and_branches）；**36 新红+1497 两条全部回绿**；**新红 12（443 表外）**：`camel_optimize.in_program_fold.{nvm,fvm,jit,prl}` 四后端 **SIGSEGV**（rc139，5–8s）；`modules.rules_picking.{apply_once_at_node,apply_single_rule}.{nvm,fvm,jit,prl}` 八例 **stdout 4 预期 14**（`apply<r>(n)` edit block 一次规则没生效）；**超时 8**（可能负载，复跑中）。
- **归因（本机 Release 可重复）**：两例在本机也红；**底 `466a6a7544` 构建两例全过**（pick=14、fold=q=15.0）；`no1508-rb` 也红；**把 `a87f6d40fa` 的 5 文件 fix 反向打掉后仍红** → 不是 name-read/serial fix、不是 1508，**是 1500 的 1431 重交在 466a 上的语义冲突**（466a 相对旧底只多 1480 builder 记录搬家 + 已量过的 1510/env-key；旧底两例绿）。当前迹象：`in_program_fold` 崩在 `GCGraphManager::programForFacts`（caller `ContextRuntimeFacts::programOfRuntimeGraphForFacts` ← `graph.cmo` 原生算子 ← NodeVM 内程序跑 `opt::optimize`），1500 在 `programForFacts` 顶部加的 `factsCheckProgram->holds(graph)` 最可疑（thread_local 指向已释放 program）；`rules_picking` 是 edit block apply 不生效（值停 4）。
- **计时 C 窗**（终值 vs b478c）：total big_grad −0.7%/−0.9%、stdlib_all −0.2%/−0.4%、fib −0.7%/−3.0%；compile big_grad +1.5%/+1.3%、stdlib_all +2.3%/+1.7%（中位 +2.0%）、fib −0.7%/−4.6%（≤3%，照实）；明细 `D:\Temp\c1500\timing\report-{A,B,C}{1,2}r.txt`。
- **`-Changed` 对 443 表**：base `3aabf328e4`→79 文件选 60 目标，443 表 18 行落选中 6 条全表内 **NEW 0**；merge-tree vs `1d8e3c7a43` rc0（树 `b1f97e595c`）；guards 0、traces 62 文件 0。**交回压住（12 真回归不能进批）；修清后重跑 107 点名 + `-Changed` NEW 0 + C 窗再交；1527/1535 顺延。**

## 2027-01-02T15:00+08:00 D-142① 分支收口：(A) kernel 归 exec-unify、p6 消费；1385 再催维持判定
- **D-142①**：两种拼写（`GraphTransaction` 面 `pick` vs `branch_draft.h` 模板）收口——**留 transaction 面、加"先开后关"句柄**（beginBranch/addArm/setArmResult/finishBranch/discard，pick 保留），**kernel 增量由 exec-unify 落（additive、不碰 replace/handOff/closing），p6 一笔迁 5 处 include 用户 + 3 注释 + 删 `branch_draft.h`**；位置 **S3 开头独立一笔**；`beginBranch(existing)` 无调用则随句柄删；行为零变化、净行粗估 −150。p6 S2 末/S3 时点发 exec-unify 以便排期。
- **1385 再次催（13.4h、落后 126）**：维持 13:07 四问判定——被 1491 挡着，不合并、不撤不删、留队；1491 第二笔落点后 stream 换底+解冲突+复取读数（D-161：1385 等 1491 第二笔）。

## 2027-01-02T15:20+08:00 撤回 (A)：分支收口按 1511 回调口径（p6 纠）；1511 归 p6
- **撤回本日 15:00 的 (A)**：与 1468 裁（defun→`pick`、**`pick` 去 `beginBranch`**；两段式 3 处不改→**1511 回调重写**+补迁+删 `branch_draft.h`；`branch_arms` 保留）相抵，作废；已直接发 exec-unify：**不写 kernel 句柄增量、不加 `beginBranch`**，1519 现有两笔照旧（1519②③ 碰 `graph_txn.*`）。
- **1511 归 p6**：① S3 里 jvp 分支处理改 `GraphTransaction::pick` 回调、`branch_walk.h` 随 `reinterp_walk` 整删、`beginBranchesIn`/`branchOfPick` 随 S3 离开 jvp.cpp；② `rule_expand.cpp` 与 `transpose/walk.cpp`（`BranchScope`）两处也归 p6 改 pick 回调（两段式 3 处一人收口）；③ exec-unify 在 1519/1530 落完后一笔删 `branch_draft.h` + `draft.h`/`draft_regions.cpp`/`draft_session.cpp` 的 `note*Branch`/begun/finished/discarded 挂钩 + compile `draft_graph_builder.h` 三个转发器（`branch_arms` 不动），p6 交回"无 include 无用户"后它删、p6 复核。次序：S1→②→S2→[1519 落点]③→S3(含①)→2 两处→交回→exec-unify 删头挂钩→p6 复核。

## 2027-01-02T15:30+08:00 D-0102-175：(A) 定稿（决策者），加两条；1511 卡面随之改
- **决策者裁 (A) 同意**（上一轮"撤回 (A)、全按 pick 回调重写"作废）：kernel `graph_txn.*` 加"先开后关"分支句柄（`beginBranch([existing])`/`addArm`/`setArmResult`/`finishBranch(type,cond)`/`discard()`），**① `pick` 改成在句柄上的薄层**——臂/归并/检查只一套、不许两份；**能用 `pick` 的用户迁 `pick`，只有臂内容要跨函数逐步写的才直接用句柄**；**② 句柄未关即析构=放弃**：删净自造节点，与"拒绝什么都不留"同一条路。**`draft.h` 的 `note*Branch` 接口先留**（句柄/pick 记账要用）。
- **归属**：kernel 增量由 exec-unify（排 1530+1519②③④ 后单独一笔；落点发 p6）；用户迁移+1511 仍归 p6（先给映射：`jvp.cpp#beginBranchesIn`、`rule_expand.cpp`、`transpose/walk.cpp#BranchScope`、`branch_walk.h→reinterp_walk` 哪些迁 pick、哪些直接用句柄）；用户迁完 exec-unify 一笔删 `branch_draft.h`+`draft.*`/`draft_session.cpp` 挂钩+`draft_graph_builder.h` 转发器（`branch_arms` 不动），p6 复核。次序：S1→②→S2→[1519 落点]③→S3（jvp 分支、删 `branch_walk.h`）→`rule_expand`/`transpose`→交回→exec-unify 删头挂钩→p6 复核。
## 2027-01-02T15:45+08:00 D-0102-175 的 1511 映射（p6）：4 处全用句柄、pick 留单回调用户
- **结论**：`reinterp_walk`+`branch_walk.h`、`jvp#beginBranchesIn`（S3 随分支迁入走法）、`rule_expand.cpp`、`transpose/walk.cpp#BranchScope` **四处全用"先开后关"句柄**（臂内容由走法主循环/复制循环/第二轮逐节点写，跨函数逐步写）；`pick` 只留一次调用内建完臂的既有用户（pullback/defun/split/members、jvp terminalBranch 2835），改成句柄薄层。
- **`branch_walk.h` 保留、不整删**：`BranchRegions`/`openRegions`/`branchOf`/`count`/`openCount`/`discardAll` 仍作 arm 区映射/Pick↔branch 表；`using Handle` 换 transaction 句柄、`beginBranch(draft_)`→`transaction.beginBranch()`、收尾 `finishBranch`/`discardBranch` 用句柄；**只去掉 include `branch_draft.h`**；`transpose/walk_member.h:54` include 删；`rule_expand` 保留 `discardBranches` 或靠析构放弃；**不改成回调**。
- **给 exec-unify 的 kernel 四条**：① `beginBranch(existing=kInvalidNodeRef)` 可移动句柄，pick()/addArm/setArmResult/finishBranch/discard 同名同义，节点建在当前 insert region；② 析构未关=放弃：删自造 Pick（existing 非自造不删）+ `retireRegion` 自造 arm 区（区内用户节点留块），encoder begun⊆finished∪discarded 仍过；③ pick 改句柄薄层；④ `branch_draft.h` 留到删头那笔（连同 `draft.*`/`draft_session.cpp` 挂钩+`draft_graph_builder.h` 转发器；`branch_arms` 不动，`note*Branch` 接口先留）。时序：kernel 增量在 1530+1519②③④ 之后、S3 开之前（S3≈1439-2 落点+5–6h）。**1511 到时时另绑 p6**；docs 批 `fe05186644` 已落。
## 2027-01-02T14:56+08:00 D-0102-177 最终定稿：(A) 与 D-175 两条句柄要求作废，只留 pick 回调
- **决策者**：撤回 (A) 是对的，按早先裁定只留 `pick` 的回调写法、不加先开后关句柄；**D-0102-175 关于句柄的两条作废**。唯一新增要求：**`pick` 被拒绝时把已造的节点删净**（kernel 侧，归 exec-unify 并入 1519② 拒绝不留 / 或 pick 小笔）。
- 本日 15:30/15:45 两条（(A) 定稿、4 处全用句柄映射）**作废**；1511 回到 1468 口径：两段式 3 处（jvp beginBranchesIn、rule_expand、branch_walk→reinterp）+ transpose BranchScope 改 `pick` 回调；`branch_walk.h` 迁完整删；用户迁完 exec-unify 一笔删 `branch_draft.h`+`draft.*`/`draft_session.cpp` 挂钩+`draft_graph_builder.h` 转发器（`branch_arms` 不动），p6 复核；1511 卡面已改回回调口径 + pick 拒绝删净。p6 若某处无法写成回调先报。

## 2027-01-02T15:04+08:00 1511 重排与 transpose 阻塞（p6）；默认 (a) 待决策者
- **1511 回调版次序**：S1→②→S2→[1519 落点]③→S3（`branch_walk.h`+`reinterp_walk` 改 `pick` 回调、jvp `beginBranchesIn` 分支并入走法 host 钩子、`beginBranchesIn`/`branchOfPick`/`liftPick` 从 jvp 删、`branch_walk.h` 整删、`BranchRegions` 不留）→`rule_expand.cpp`（`pick` 回调+递归 `copyNode`）→`transpose/walk.cpp#BranchScope`→交回→exec-unify 删 `branch_draft.h`+`note*Branch` 挂钩+`draft_graph_builder.h` 转发器→p6 复核。走法改法：节点提升抽 `liftNode`；主循环跳过 Arm 区节点；Pick 处 `transaction.pick(...)`，臂前 host 答"接不接/join 类型/selector"、臂后答"用 pick 或换自己的值（删 pick）"——只动 transforms 的 `WalkHost` 钩子。kernel 侧唯一：`pick` 被拒删净已造节点/臂区（`graph_txn.cpp:604-610` 现只 `eraseNode(made)`）归 1519②。
- **transpose 真阻塞**：`walk.cpp:2332-2462` 臂 yield 形状依赖所有臂跑完后的逃逸并集（`armEscapes` 2399、2414-2421 并、`answerType` 2436-2440、各臂 tuple 2442-2457、`setArmResult` 2460），而 `pick` 回调返回时冻结臂结果与 pick `dataType`（`graph_txn.cpp:581-646`）。选项：(a) `pick` 加可选"臂后钩子"（所有臂回调跑完、pick 定型前调一次，可设臂结果与 pick 类型；仍回调、无句柄，随 1519②）；(b) transpose 保留两段式、`branch_draft.h` 为它留；(c) 逃逸改静态读集（发射图多 zero 分量/节点、可观察变化要批）。**我默认按 (a) 报决策者并开工**（p6 倾向 (a)）；否 (a) 只回退 transpose 这一层；transpose 排最后、单独一笔。

## 2027-01-02T15:30+08:00 D-0102-180：改 transforms 的枝点名计划须加 rq3 两例所在计划 + GRU/LeNet
- 444 的 2 个新 SIGABRT 出在 benchmarks.rq3 两例，改 transforms（切分/反向图造图）的枝常规点名没覆盖到；**今后改 transforms 的枝，点名计划跑 benchmarks.rq3 这两例所在计划 + GRU/LeNet 那条，写进交回单**（规则 29 不涉；属点名清单）。归因先看 1439-2（split_loop_cut.cpp 反向图登记）；修好先合再起 445。
## 2027-01-02T15:55+08:00 关卡 C-1216-1439（40681a3f4b）：1439-2 已落批 41（40681a3f4b）；余下两笔另开 1554（after 1549）；若 1439-2 被整笔撤，重做另开卡

## 2027-01-02T15:55+08:00 1439 关（1439-2 已落批 41）；余下两笔开 1554（after 1549）；若 1439-2 被整笔撤则重做另开卡
- 提醒"枝已合入、卡还开着：C-1216-1439"：1439-2 枝 lane/C-1216-1439-2@40681a3f4b 已落批 41 → **1439 于 40681a3f4b 关**（结果：1439-2 已落批 41；余下另开）。**注意**：1439-2 是 1549（444 两例新崩溃）的归因对象，16:30 前无把握修则由决策者定整笔撤回；**若被撤，1439-2 的内容重做另开卡**。
- 新卡 **C-1216-1554**（architecture，after 1549）：1439 余下两笔——① loop_to_each 半途失败整弃 + ound_copy.h:41 换位图（一笔）；② split.cpp:1729 按规则右边图身份取（单独一笔）。S2/S3 归 1448（另卡）。
## 2027-01-02T16:16+08:00 关卡 C-1216-1498（37d055e7f8）：1498 已落批 43（37d055e7f8）；无余步

## 2027-01-02T16:16+08:00 关卡 C-1216-1517（3e889d105d）：1517 已落批 43（3e889d105d）；无余步

## 2027-01-02T16:16+08:00 提醒处理：1498/1517/1531 关（批 43）；1385 过 12h 维持四问判定、催 fmt 报 1491② ETA；1549 撤回放行
- **关三卡**（批 43 9afee603b6 已合入）：1498 37d055e7f8、1517 3e889d105d、1531 e4df203246；余下新例已另卡 1544/1545（c1b）。
- **1385 提醒（15h、超 12h 上限）**：维持 13:07/13:4x 四问判定——还在做（等 1491② 落点后换底+解冲突+重取读数）、被 1491② 挡、不丢、不作废 → **不排批、不合、不删**；已催 fmt 报 1491② 现况（second5 $resources、BodyReader 删进度、LeNet 时长、还差什么+ETA）；落点出来立即换底。合并位不必按"没进队列"处理。
- **1549 撤回放行**：p6 读数齐（四后端直跑 rq3 两例 rc=0 同 443 值、-Changed fast 1473=755/1/712 唯一红 transpose_loop_condition_reads_state 既存 NEW 0、benchmarks/smoke 39/0/0 四后端、GRU pass、slow modules.autodiff/benchmark_gradients_vs_torch 与 443/S1 基线同红既存）→ seat-1 立即单独成批落 290465e69a，落点报 seat-2 起 445。归因：闭包程序表条目图 A/B 不一致（rulesets.transpose::last_axis_first #248 程序持 A、表条目 B；FVM whole-table 编 B → heldSame=0 → 守卫）；责任窗＝1439-2 三笔。
- **850 暂不落**：reds-448 在 9e8025 同树 ASAN 3/3 挖出 850 自身确定性 UAF（unFaultBoundaryNested 持 owSitesAtPc span、compileLate 追加 ownRowSites_ 扩容悬垂；RowSite 由其首笔 441f250131 引入；两例时红时绿 ~50%：comprehension_context.expected_delivery_loop.fvm、graph_describe.no_op_edit_returns_original.jit；基线/旧 install 全绿）→ 卡 **1558**（修 UAF，reds-448；枝 lane/C-1216-1558-row-site-uaf 从 c1b 换底后的 65557b7200 起）+ **1557**（3 新红，查同根）；修后 c1b 叠栈换底到撤回落点重取再交；c1b 继续 1544。
## 2027-01-02T18:46+08:00 1519 的 `fold_keeps_recursion_arm_effect.opt.prl` 缺边定位（D-0102-190 ⑤）：主线同有 → 开卡 1564
- jgir canonical（`-RunCamel 'test/cases/opt/effects/fold_keeps_recursion_arm_effect.cml std::opt std::jgir canonical=true std::nop'`）：优化后 12 节点，`n8`(println "visit 1")→`n9`(println "twice 1")→`n10`(println "total 30")；`n3`(println "visit 2")→`n4`(println "twice 2")→`n5`(GATE 30) 只经数据边供 `n10`，**缺 `n9→n3` 的 sync/order 边**（n3 无任何 sync 前驱）→ prl 可先跑 visit2/twice2 → `visit 1,visit 2,twice 2,twice 1` 的来源；期望 `n9 twice 1→n3 visit 2`。
- **61a 底（`61a2b16517`）同命令逐节点相同** → **非 1519 带来**；已发布 443/445/447 图待取（预估同有：61a 在 443/445 后、447 前）；`std::opt growth_budget` 60/100 链完好、160（第二次递归内联、`visit(1)` 内联进第一个 else 臂）链已断 → 断点在第二次递归内联 splice（`draft_inline.cpp` `inlineCallableInDraft` 的链锚 handEffectChainOver:3541 / takeStatementPlace:3573 / handChainPlaceTo:3634）或 `fold` 的 `pruneBranch`（generic.cpp:607+ joinBlockFragments/armPlaceable）；逐遍复现中。
- **处置**：开 **C-1216-1564（defects）**优先修；**1519 不必等它**（1519 进批 48）；1519 的 `-Changed`（11055 例=95%≈整层）按 D-0102-187 作废、改点名集。
## 2027-01-02T19:01+08:00 关卡 C-1216-1448（ca8e9f5ac9）：落 ca8e9f5ac9（批 48，S1 e0a5d75492）：jvp 建图收成共用走法/提升成员经 GraphBuildSession；-Changed all 1652=1616/4/32（4 红全既存）；点名 all 1048=1015/1/32；smoke 39/0/0；rq3 8/8；traces/doc-links 0；R29 无、R30 残留列清；树净/mt。

## 2027-01-02T19:01+08:00 批 48 落 `ca8e9f5ac9d0`：S1/1448（jvp 共用走法）落；1519 换底 `a0e698657d`；1564 待修
- S1/1448（p6）：`e0a5d75492` → 批 48 落 `ca8e9f5ac9`（p1 `7b8d91dd5d21`）；`-Changed` all 1652=1616/4/32 known（4 红全既存）、fast 764=758/1、点名 all 1048=1015/1/32、smoke 39/0/0、rq3 8/8、traces/doc-links 0；R30 残留读者 `buildRuleTangent`/`session.adopt` 列清；卡 1448 关。
- 1519：已换底 `668f80c448` → 新尖 `a0e698657d`，点名集中（缺边 `n9→n3` 归 1564 既有红，非 1519）；**1564**（defects，优先修）归 exec-unify：修在"臂链首接上入口"那一处、不用"有分支就不化掉"躲（D-0102-195 ④）；定位待补 `branchChainPreds`/`inlinedBodyWait`/来源提交。
## 2027-01-02T19:04+08:00 D-0102-196：1448 关早了——落下的只是 S1；补 1566 接 S2/S3（P211 并入 S2）；更正"jvp 建在共用走法"说法
- D-0102-196：1448 落下的是 **S1**（建图入口换成 `GraphBuildSession`，`jvp.cpp` 133 行进出）；`jvp` 自带逐节点复制一行没少，**还没"建在共用走法上"**；P18 判据是两者共用一套走法。**补卡 1566（architecture，after 1448，原车道接着做、不歇）**：S2 逐节点复制换 `ReinterpWalk`、jvp 只答每种节点怎么提升（**并入 P211 函数成员一种摆法**，不另留卡）；S3 删自带复制与 `beginBranchesIn`、改 `pick` 回调；**分段做的卡最后一段落了才关**。S2 先交分段+每段预计删行；净行不降要说原因。
- **更正**：本 history 上条"jvp 建图收成共用走法"说法过宽 → 只有 S1（入口换 session）；S2/S3 未做。**依赖"1448 完成"的卡改指 1566**：1511（branch_draft 收口）、1514（tiles 迁移）、1536（结构体/元组三结构节点归 1566 S2）。
- **S1 带来的不一致（S2 里一并理顺）**：会话建出的图名一律标"不来自源码"，而 split、tail_loop、split_reverse 仍照抄源函数的标记 → 同一种派生名只能有一条规则；**先列 `std::cml`、`std::cpp`、defunctionalize 三处读者受什么影响，再报推荐**。
## 2027-01-02T19:44+08:00 关卡 C-1216-1554（f53c895b11）：Landed f53c895b11 in batch 49.

## 2027-01-02T19:44+08:00 关卡 C-1216-1519（f53c895b11）：Landed f53c895b11 in batch 49.

## 2027-01-02T19:44+08:00 批 49 落 `f53c895b11`：1554、1519 关（另 1534/1547/1313 分记各线）
- 落点 `f53c895b11` = merge(p1 `3d09df74e5` docs, p2 `b4105fd86c` 批树)；5 枝祖先 rc0：1554 `4adf436fe1`、1534 `1a840d76fa`、1547 `4c44e5249e`、1313 `64956548b3`、1519 `a0e698657d`；diff 37 文件 +1730/−711（含 1547 新例、1313 两金样、1519 收尾、1534 读回、1554 vmap/loop）。
- **1554（p6，architecture）关闭**：`4adf436fe1`（基 `ca8e9f5ac9d0`，2 笔 6 文件 +114/−42；`vmap.cpp` 两冲突保留双方：`calleeToLift`=refusedLoop 先→graph==nullptr→`st_.session.adopt`；`ruleCalleeOf`=`calleeGraphOfRuleRightSide`+`st_.session.adopt`）；`-Changed -Tier all` 8 计划/1664=12.5% 合法：1628/4/32 known、`[NEW] 0 vs 447`、4 旧红（with_grad nvm/fvm、transpose_loop、benchmark_gradients_vs_torch）；`vmap_loop_to_each` 50/0/0；四计划 104=92/0/12 known；traces/doc-links/AST 0；mt 对 `debaed4c49` 净。p6 现转 1566。
- **1519（exec-unify，architecture）关闭**：`a0e698657d`（基 `7d4908987dc`，5 笔）；Run A 8 点名计划 509/509（run `20270102_185738_4284_yqke`）；Run C 26 受影响 fast 631=626 过/2 红（block_scheduler、block_identity 既存）/skip 3；**Run B `benchmark_gradients_vs_torch` 在枝前底 `7d4908987dc` 单跑同红**（run `20270102_192703_48884_qdc6`，同 15 违例/同 8 边）→ 既存慢红（慢表 12-31/01-01/01-02 在册、与 1544/1546 旧录同型），非 1519 引入；`-Changed` 作废说明、R29 无、R30、D-86、D-180 齐；mt 对 `ab51799661` rc0 `e3d491fab590`。内容=提交收尾抽一份、新旧两提交面都调它；order-only gate 不再令 encode 报 GATE；p6 split 绕过去掉。
- **1564（exec-unify）**：定位已入 1564 卡（`branchChainPreds=waitsToInheritFrom(pick)=waitInputsOf(pick)=syncInputsOf(pick)` 不滤旁链；`armPlaceable()` 因 join 的 sync 后继真→分支被拆、入口侧 `branchChainPreds` 对 pred 全跳过、`spliceHeir` 无唯一后继、`pickPreds` 的 `open` 因 pred sync 用户还活而为假 → `armChainHead` 无入口边；来源 `07ad971f3a3`/`49e48a55f0a`/`c74bc2c3cad`/`9c357b83880`）；exec 已起枝按令修"臂链首接上入口"（不跳过内联、不靠保枝躲），先 `std::opt std::jgir canonical=true` 验 `n9→n3`，再四后端该例 5 趟×4+effects_kept 点名+`-Changed` NEW 0+checks → 交回 50。**1519 已落 → p6 的 S3 可排（S2 完成后）**。

## 2027-01-02T20:48+08:00 1410 交回（graph-fuse，`54260508f4`，8 笔，底 b0e5）；卡面 done 按 R30 去掉"源码净减"；入批 51
- 枝 `lane/C-1216-1410-graph-fuse` @ `54260508f4`（底 `b0e59eea70a2`；`merge-tree origin/integration HEAD` rc=0，树 `af42fb5f327d`；树净、probes 删、未推远端；`b0e59..ee66` 仅 internal/work 11 文件、src/test/docs 0 变故未再空换底）。
- **33 点名**（D-102-176/180 的 30+smoke+nn+autodiff；`-Build release -Tier all -Backends all -Jobs 8`，run `20270102_201729_8044_qgwn`）：**total 2606, pass 2592, fail 5, skip 9, timed out 2, re-run passed 0**；5 红全既有、无 NEW：`benchmark_gradients_vs_torch`（668f 同红，1385/1441 账不修）、`inline_cycle.within_call_no_pass`（36 got 35；668f `20270102_195130_46636_sjs9` 同）、`transpose_loop_condition_reads_state`（无 skip=state；668f `20270102_195233_21968_ya7o` 同）、`transforms.with_grad_case_study` nvm/fvm（120 s timeout，load 67/65；300 s 下 2/2 过，daily-all 既有慢红）。d9b 上 33 集同 5 红。5 entry：`pass_written.inventory.nvm` PASS、inline_cycle 红既有、transpose 红既有、grad_case_study nvm/fvm 超时既有；4 例：`siamese_shared_encoder.opt` nvm/prl PASS、`grad_captured_var_written.macro.opt` PASS、benchmark 既有红；`edit_write_then_read` 四后端全 PASS 且 `backends_agree`（exit/stdout/diagnostics）；33 集 `-Backends all`。链位 `a_chain_place_and_wait_survive_deleting_its_predecessor` PASS + 新增 `chain_wait_delete.cml`；`camel_inline`/`camel_inline_order_edge`/`read_dependency`/`edges` 全绿（inline_cycle 仅既有红）。
- AST `-Check ast-hashes` run `20270102_204555_14180_ob9q` exit 0（2 checks/0 failed）；守卫 **0 升/0 超帽**；`check-edge-kind-layer` 0；process-traces 8 笔 0 trace；doc-links 0。
- **`-Changed` 未跑（合法）**：旧底选 11073/11716=94%≥2/3 ≈whole layer（D-102-79 禁）→ 33 点名代账；33 集覆盖全部改面（链位/事实/交位：opt/analysis、control、edges、generic、inline(+order_edge)、inline_cycle、splice_place、stream_fuse、camel_optimize、screens；编译建图/编辑块/折叠：collections、edit_ref_write、edit_view_regions、fold_arms、fold_calls、loop_filter(+jit)、pass_call、read_dependency、stream、stream_capture、transforms；stdlib 规则/循环：rules、rules_static_loop、stream_each_by、stream_library；块版本 unitcache；四例与冒烟 smoke、nn、autodiff）。
- **R29**（文件:case 旧→新；依据）：① `test/passes/test/control.cpp` documentOrdering：记录链位覆盖 `reduceDocumentOrdering` 1→0、sync 边保留（无记录 wait 仍 1 且被丢）；依据链位是节点记录的图内容（model 5.2；1410「判据改读字段」）。② `test/passes/test/edges.cpp` `EdgesSyncFork` 夹具：`setSyncInputs(second/third, first)`→`setChainInputs`（SYNCFORK/commit 拒绝期望不变）；依据 §5.2 两个链位后继才是 fork、wait 不是。③ `control.cpp` 新增 `dceHandsPlaceBeforeChainFollower`/`foldHandsPlaceBeforeChainFollower`；`edges.cpp`/`edges.h`/`edges.plan.toml`+`chain_wait_delete.cml` 新增第 5 条与删前条后重算例（新增，不改旧期望）。④ `test/plans/feat/tools/unitcache.plan.toml`（desc 3.7→3.8）、`test/tools/module-cache-constants.test.mjs`（`GRAPH_FORMAT_38`）、`test/tools/unitcache/main.cpp`（拒 3.2 报读 3.8）；依据节点记录加 chainPrev、块版本升一次。⑤ `JgirCanonicalFromACall` golden 节点 canonical JSON 加 `"chain":"n3"/"n4"`。⑥ `ast_hashes.txt` 新增 `chain_wait_delete.cml`。⑦ `each.cpp`/`each_stream_components.cpp`/`commit_checks.cpp` 夹具 `setSyncInputs`→`setChainInputs`（期望不变）；`test/tools/facts/main.cpp` mock 增 `chainPrevOf`；pass_kernels generated 注册新测试。
- **R30**（原 done 的"源码净减"按 D-1223-71 更正**不作验收**，卡面已改）：`src/compile` 全记账——`DraftGraphBuilder::linkChain`（+`builder_support.h::linkChainNodes`，`writeSyncLink` 改走它）只在建链位时 `setChainPrev`；`program.cpp::spliceUnitTopGraphs` 重写节点 id 时重映 chainPrev；compile +45/−3。旧 `chainPlaceOf`/`chainPredsOf` 推断源码已删（grep 仅 internal/work 历史文）；`joinBlockFragments` 不再猜链头，改读节点 chainPrev/Gate；规则读字段；执行计划/后端不读（chainPrev 不在 scheduler/backends）。全 src +958/−372、净 +586（35 文件）——**如实报、不压码**；同一处：记录 `setChainPrev`、判据 `chainPrevOf`。
- **交回后接 1575**（deliver 族 8 图，从届时尖新起，枝名/绑定待我给）；1410 **入 51**（与 1569/1566 a1/1562 等成批）。卡 1410 交回后仍开（等落点关）。

## 2027-01-02T20:57+08:00 关卡 C-1216-1410（49e36c09f0）：landed 49e36c09f02a (merge 4e8184c6ba + regen fbbfbb5fb2); 33 named 2606=2592 pass/5 existing reds/9 skip/2 timeout, no NEW; moved 9463 (+1); R29 7 items; R30 as reported (no line gate).

## 2027-01-02T20:57+08:00 批 51 落 `49e36c09f02a`（1410 单枝；seat-2）；451 起（pin `49e36c09f02a`）；1410 关
- 落点 `49e36c09f02a49a7a5ed7b1fc7faec353d9356b2`：1410 合并 `4e8184c6bae5`=merge(p1 `109236c51f0`, p2 `54260508f4`[1410 尖])，其上 `fbbfbb5fb220`=generated build inputs（单亲，树 `d0bd760d0185`），最终 `49e36c09f02a`=merge(p1 `4e8184c6ba`, p2 `fbbfbb5fb2`) 树同 `d0bd760d0185`。**规则 15**：1410 尖 `54260508f4` ancestor(落点)=0、合并 p2==尖 ✓；b0e5 8 笔全在。
- batch51-1410.log：`compile: 45 of the batch's 52 file(s) reach the build`；builds 1×106.8 s（host build 78.5 s、load 59.88、transfer 23.0、total 102 s；ccache 95%）；regen on host 47.4 s exit 0；checks/guards 全 exit 0；traces 11 提交（9 read、2 merge not read、0 traces）；**moved 9462→9463 +1**（`opt.edges/a_chain_place_and_wait_survive_deleting_its_predecessor`）；merged 1、skipped 0、total 307.6 s、pushed yes。diff `109236c51f0..49e36c09f02a` 52 文件 +1189/−392（枝自身 52/+1188/−391，+1/−1 重生成）。
- **1410 关**（commit `49e36c09f02a`）：33 点名 2606=2592 pass/5 既有红/9 skip/2 timeout、无 NEW；`-Changed` 94% 合法未跑；moved +1。**451 起**（job `20270102-125543-49e36c09`，20:55:41，pin `49e36c09f02a`，预计判词 ~21:12–21:16）。**452 pin = 52 落点**（seat-1 起 52 后报）。
- 现尖 `242690816424`（docs，20:55–20:56）+ 451 记录待落。**各车道最终基统一取 `242690816424`**（代码=49e36c09f0；docs 只动 internal/work+reports，不重编）。

## 2027-01-02T21:03+08:00 决策者 D-0102-202（architecture）：1410 收尾五项 → 开 1579（after 1410；graph-fuse 做完 1575 后接；与 1566 先对接口）
- 决策者读过 1410 落点 `49e36c09f02a`：把链前驱记在节点上、删 `chainPlaceOf`/`chainPredsOf` 推断，方向对、不退。**五处收尾归一张后续卡（1579）**：
  1. `draft.cpp:2624` 附近 `takeStatementPlace` 仍在猜：在留下的前驱里取"链尾编号最大"的当链前驱。被替换节点自己记着 `chainPrev`——先存下来再用；它不在留下的名单里时写清按什么规则定，不用编号大小。
  2. 照抄链前驱的代码手写九处（`jvp.cpp` 五处，`split_internal.h`、`split_loop_cut.cpp` 各一处，`region_extract.cpp` 两处），先抄 sync 再补 `setChainPrev`，漏一处静默丢位置。收成一个入口：抄一个节点的边时 order、sync、链前驱一起抄，映射由调用方给。**1566 正在改 jvp 的逐节点复制 → jvp 五处由它并进共用遍历；1579 做入口 + 其余四处（split_internal/split_loop_cut/region_extract）；两边先对一次接口**。半句已送 p6。
  3. `handChainPlaceTo` 返回"放不下"但 `draft.cpp:2414`、`draft_inline.cpp:3717`、`writings_extract.cpp:510` 三处没看返回值、随后照样删节点。逐处说明放不下时会怎样：不删、或整次改写放弃，不能丢了位置继续；它自己在改了一半后也会返回 false（循环里 `chainTo` 失败），预检既已保证放得下，这里应是内部错误而非普通返回；返回值加 `[[nodiscard]]`。
  4. `redirectWaitsOver` 里同一问题（出口算不算这次读的等待）按目标是不是 `Oper` 分两条路答：说明为何非分不可；能统一就统一成一条。
  5. 开销：`chainPlaceFits` 与 `placeUserInChain` 每次新建 `EffectAfter`（按全图节点数开三张表），`placeUserInChain` 还是每个使用者一次。给 prelude、tensor、GPT 训练步三程序编译时与两函数调用次数，对照落点前；明显变慢就改成一次交接共用一张表。
- **安排**：1579 起卡排队（`architecture`，after `C-1216-1410`），**不打断在做的**；1、3 各带一条最少用例；计划点名，不跑整层。**owner = graph-fuse**（做完 1575 deliver 族 8 图后接；它也是 1410 作者）；**先与 p6/1566 对一次接口**（jvp 五处归 1566、入口+四处归 1579）。已 `oversight_ack` taken。

## 2027-01-02T21:10+08:00 1480 旧枝存档；②-1 放行（归因已结）；1480 现况；1579 排 graph-fuse 1575 之后
- **1480 三条旧枝已存档删除**（kernel-tidy 核 `git cherry origin/integration` 全 `-`、补丁等价已入：`4dcd38b9ab`/`5e602dba52`/`fa48dabd22`/`3263d7de07` 经 `768a2fd36c`；`a94acd1a65` 同题已由 `e5c1ab73dc` 落）：`1480-layer-edges` `95e30c4ac1`、`1480-operator-record` `416e4aea76`、`1480-fact-types` `e73dd5e82e` → 改名 `wip/…`（本地存档）；`c8bffb583e` 非有效对象、不追。
- **②-1 `8e71dce122` 放行**：扣因（444 两新 SIGABRT 归因）已结——1549 撤回落 `f2657281e8`（1439-2 三笔）、445 发布 0 new red/0 new crash、rq3 两例转绿；②-1 非肇因。令 kernel-tidy：rebase 到 52 落点（≈21:20–21:30，sha 另发）→ `-Changed`/点名/AST/traces/guards/moved/layer 读数 + **1480 卡级测**（改 graph.h 后构建机增量编译快一倍以上、fvm 热路径偏差一成内；②-1 前后对照）→ 交回 54；**不挡 1502**（仍等 1491② 落点=53 单枝）。
- **1480 现况**：① 余 handle includers 已了；②-2 布局目标 202 等 850A；③ builder.h 私有成员已落（批 40）；④ 收窄链已落，`check-layer-includes` 现 3 counted includes（`facts.cpp`/`gc_graph_view.h` 仍引 `runtime/graph.h`）→ 归零后删检查；卡级增量编译测随 ②-1；**1504/1506 待排（1480 后）**；1498 已随批 43 落。
- **1579**（D-0102-202）：排 graph-fuse **1575 之后**；p6/1566 接口已送；卡面 190 字、五项全文见上文 D-0102-202 条。

## 2027-01-02T21:15+08:00 1385 提醒（末提交 20：00 前）判读：D-161 四问——仍 hold 等 1491② 落点，非废弃/非可合
- 1385（`56881eac8a`，早 01:12）末提交后 20 h：① 仍是 benchmark slow red 的真活；② 依赖 1491②（effect/record 语义）落地后才可换底重算；③ 非被取代；④ 不挡新批（无编入排队的枝）。**保持 hold，1491② 绿后再换底重读**；1491② 现仍 8 红（fmt：decorated apply 4 + two_loops 4）。不按"20 h 未动"弃。

## 2027-01-02T22:31+08:00 1579 换底 R 在编；1579 item5 口径；1586 起（850 枝）
- 1579（graph-fuse）：rebase 到 R（尖 `bb18eb2f95`，树净），R 上编 1579 代码+新例；item1/2/3/4 已落（item1 最少例 GATE 两 wait 被替换；item3 最少例两写同值后写接不了位）；**item5 口径**：三程序（prelude/tensor/transformer_step，`std::nop --time-phases` 编译相）在 `109236c51f0` vs `49e36c09f02a` 同构建/宿主各 N 次中位，**用 `--no-cache`**（让 stdlib 导入从源码走；单列说明非热缓存口径）；调用次数按等价站点插桩（109236 `handChainPlaceTo`/`chainEndAfter` vs 49e36 `chainPlaceFits`/`placeUserInChain`），临时计数不提交。交回写基=R。
- 1586（rule-engine-b）：从 850 枝（`cc29851250`）切 `lane/C-1216-1586-one-plan` 先起（不依赖 1581）：复现 plan_image AV；一次运行只取一份计划；plan_image 三样从 `backup/1500-b54` 复位；四后端绿。
- 1500 在 R 上做完（`9ea4045fcd`，67 文件）；等 L54。

## 2027-01-02T23:06+08:00 D-0102-239：1385 旧枝退场存档、卡改「先读现状」；1385 慢层红在 R 上单跑；`--allow-stale-tool` 说明
- **1385**：旧枝 `lane/C-1216-1385-benchmark-slow-red` @ `56881eac8a`（3 文件 +246/−79 `draft.h`/`draft.cpp`/`draft_inline.cpp`，`handEffectChainOver` 推断交接）**现在退场存档**为本地 `wip/C-1216-1385-effect-chain`（不删物证、不搬旧代码）；**卡 C-1216-1385 留着改「先读现状」**：在 R（或 453 红表）跑它原来的慢层红 `modules.autodiff/benchmark_gradients_vs_torch`（同族 `check_gru`/`check_lenet` 若红一并点名）——**绿**→以 1410 关卡（落点 `49e36c09f0`）并写明是哪条读数；**仍红**→在 `chainPrev` 底子上重找根因；**不等 1491②**。已令 seat-2 在 R 上单跑（含 `consistency.runner/runner.backend_matrix` 一起核）；seat-1 做存档改名。
- **D-0102-238**：453 以 R `28ce4e02f7` 起 `--publish`；1578 落点 `33e8dd3a75` 改工具文件，pin R 差 2 个工具文件 → 显式 `--allow-stale-tool`（工具=R 自身；仅工具说明与搬移脚本不同，决策者 D-239 明示可用，记录写明）；c1b 在 R 量 L'/probe-e5。
- **D-0102-239**：1385 处置如上；`backend_matrix` 看 R 单跑；1579 点名小集对；盘到 40 GB 报。

## 2027-01-02T23:09+08:00 1385 旧枝退场存档完成（`wip/C-1216-1385-effect-chain` @ 56881eac8a）；R 单跑中
- seat-1 已把 `lane/C-1216-1385-benchmark-slow-red` 改名 **`wip/C-1216-1385-effect-chain`**（本地 ref `56881eac8ab4fbf59b5088ffb4be1362ec5aedda` 不变，无工作树占用，旧名已不存在）；旧枝不删物证、不搬旧代码。
- 卡改「先读现状」已推（`726a5a92829`）；seat-2 在 R 上单跑 `consistency.runner/runner.backend_matrix`（daily-all 3 慢层红之一）→ 随后 `modules.autodiff/benchmark_gradients_vs_torch`（1385 卡红，tier slow，plan `test/plans/feat/modules/autodiff.plan.toml`；不在 451/452 红表）。绿 → 以 1410（`49e36c09f0`）关卡并写明读数；仍红 → `chainPrev` 上重找根因。

## 2027-01-02T23:18+08:00 1566 a1 交回（进 54）；1579 点名小集 750/739/0；1480②-1 照进 54（1.15×，2× 归 ②-2）；1385 待 R 单跑
- **C-1216-1566 a1 交回**（p6，`lane/C-1216-1566-shared-walk-s2-s3` @ **`b35d924c27`**，基 R，4 笔 `719eb1844a`/`da1cfa3728`/`b62c843edc`/`b35d924c27`；17 文件 +248/−46；对现尖 `4c58b10906` mt 树 `3b23a561db` 无冲突；树净、无本机 out/build）：R 上 `-Changed -ChangedBase 28ce4e02f7 -Tier all -Backends all` run `20270102_224013_39184_s6ji`：**`[NEW] 0 new red(s) against promotion 451`**；`total 13735, pass 12552, fail 35, skip 32, skipped by build 28, capped 1084 not run, known failures 32, timed out 2`；35 红全在 451 表 22 行内；**capped 1084 = 30 min 墙未跑（含 `full_pipeline_counts`×4、`fvm_and_full_pipeline`；未跑非红；R A/B 与 1541 读数 4 崩已绿；`gc_pacing.churn_prl` 单跑 572.40 s PASS）**；AST 6935/0 stale；guards 0；traces 0；点名 transforms 1/1、frontend 1/1、rulesets 105/105、smoke 39/39；R29 无既有期望改（新增 1 plan 条目 + 新 `.cml` + 新 test pass + AST golden +1）；R30 派生名 13 处 → 一处 `GraphBuildSession::declareDerived`（`graph_session.cpp:40-52` +15、`.h:67` +9），删 45 生产行；kernel 修 `collectDraftStaticGraphRefs` pending 静态槽置 NullSlot（+10 行，单列；旧路径 UB 靠 id=0 运气）。S2-a 生产 +81/−45 + 测试/用例/plan/AST/内核表 +167/−1；a2=S2-b（est. 净 −700～−1,100）、S3（净 −300～−500）；**卡 1566 不关（到 S3 末段）**。
- **C-1216-1579 点名小集四后端**（graph-fuse，`lane/C-1216-1579-...` @ `d346f164d9`）：run `20270102_230824_39036_f0iw`，13 plan：**750 total / 739 pass / 0 fail / 11 skip**（skip 全 `build=["debug"]`：compile.stream 6、mm.writings 2、modules.rules 3）；backendsRead=fvm,jit,nvm,prl（4/4）；逐 plan opt.edges 9、opt.analysis 10、opt.control 2、opt.generic 72、opt.inline 68、opt.splice_place 17、opt.stream_fuse 101、mm.writings 18、compile.edit_ref_write 18、compile.loop_filter 5、compile.stream 191、modules.rules 225、modules.rules_static_loop 14 全 0 fail；两新例 pass（pass-level，draft API）。`-Changed` 选 10990≈整层按 D-102-79 不跑；run `18796-20270102224938` cancel 前跑 8225（PASS 8220/FAIL 5 全 452 表内、4 崩全 PASS、两新例 PASS）不作整层结论。item5 本地 build `109236` 中，随后 `49e36`。
- **C-1216-1480②-1 照进 54**（kernel-tidy）：R 上同 slot 有效样本——改 `graph.h` 旧树 493 边 `BUILD_SECONDS=30.8`（load 43.7）；②-1 新树 435 边 46.9 s（load 65.7）/64.0（72）/65.6（82）；静态 include 闭包 `graph.h` 415→359 TU（−13.5%，1.15×），`graph_read.h` 415 TU（=旧）；**②-1 单独未达 2×、墙钟同负载未快**；2× 归 ②-2（layout 202 摘 `runtime/draft.h`(238 TU)、`runtime/program.h`(186)、`node_operator.h`(96)、`writings.h`(95)、`reachable.h`(72)、`exec_plan.h`(71) 的 layout 依赖）；交回如实写、不粉饰；fvm 4×5、`-Changed`(底 R)、点名、guards/AST/traces、rename/只读检查、树净/mt 齐后交回 54。

## 2027-01-02T23:24+08:00 1385 移出 architecture（D-0102-240 移到 defects 最前）；1579 item5 在本地 build
- 1385 卡与 `next` 中的项已移 defects 线最前（D-240：仍红在 `std::opt` 边不变量，交 graph-fuse 在 `chainPrev` 上按三底定引入笔→逐遍定位→写出处单入口修）；architecture 不再列 1385。
- 1579（graph-fuse）：点名小集四后端 750/739/0/11 已绿（run `20270102_230824_39036_f0iw`）；item5 本地 build `109236` 中、随后 `49e36`；`-Changed` 10990≈整层已停（D-102-79）；交回 54。
- 1566 a1 已进 54（卡开，a2/S2-b、S3 续）；1579 卡等交回。

## 2027-01-03T00:22+08:00 1579 交回（进 55 第 1 位，需换底）；1480②-1 整理与换底

- **1579 交回**（graph-fuse）：枝 `lane/C-1216-1579-chain-place`，基 R `28ce4e02f7`，尖 `d346f164d9`（4 笔）；R29 0（只新增 `test::edges_take_place_gate`/`edges_place_refused`）；R30 源净 +80（`statement_chain.h` +75 新头；不含则 +5）、测试 +110；点名 13 计划 750 = 739/0/11 四后端（run `20270102_230824_39036_f0iw`）；`-Changed -ChangedBase R` 10990 项≈整层，按 D-102-79 取消（8225 部分证据：5 红全在 452 表、NEW 0）；item3 保守形（`handEffectChainOver` 预检 + post-fail 抛 `std::logic_error`；`writings_extract` 不删；不扩 inline 3717）；item5 `--no-cache --time-phases` 三程序（prelude CPU 78.1→109.4 ms +40%/wall +9.7%；tensor CPU 0%/wall −14.9%；GPT load 41–57 vs 100 不可比；调用次数 `handEffectChainOver` 旧 2/1/1 新 1/1/0 无更多；无明确 >15% 变慢、未改共用表）；guards/AST/traces/mt rc0。**进 55 第 1 位**：对 L54 `merge-tree` rc=1（`pass_kernels.test.generated.h` 与 1566 a1 冲突）→ rebase 到 L54、重生成 kernel 表、重取小集四后端与 `-Changed`（新选择规则）后交回。
- **1480②-1**（kernel-tidy）：`lane/C-1216-1480-incr-new` 整理到 2 笔（`4d680073f8` split、`937dda8807` readers+引用；tree 与量测枝逐字节相等）；`incr-old`/`graph-read`/`dry` 已删；量测（R 基，已定稿）：增量 421→365 TU（493→435 边，1.15×）；fvm 4×5 med 旧 0.150/1.348/3.443/6.763 s vs 新 0.153/1.322/3.612/7.087 s（+2.0/−1.9/+4.9/+4.8%，<10%）；静态闭包在 54 尖 = `graph.h` 416→360 TU（−13.5%）、`graph_read.h` 416（与旧同）。旧底 `c07cc9f85` 的 `-Changed` 已 ~5500 例（2 红皆 453 表旧红）→ **换底到 55 现底重取 `-Changed`+点名**（规则 16），进 55 第 7 枝。
