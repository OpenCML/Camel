> 本页并入旧页 `week1.cn.md`、`handoff-coordinator.cn.md`、`week2.cn.md`（旧名保留，供检索）。**旧页原文不再放在本页**：第一周进度表、协调者交接、第二周开头已在 12-18 压缩，原文在 git 历史（`git log --diff-filter=D -- internal/work/release-0-3-0/week1.cn.md` 等可查）；12-08 旧表读数同在 git 历史。旧页里仍当依据的节（周末判据、S2 前提、值表示与 libcamel 拆分、并行底座、规则引擎地基、12-08 晚间排法）留在本页下半。

# 0.3.0 的周进度与清空前的交接

## 第 3 周计划（12-21 定）

# 0.3.0 本周计划（12-21 负责人认可）

负责人 12-21 定：范围不砍，第 3 周与清单所列全部做；按优先级排先后，不限具体时间；语言特性清单全部实现。
口径：每条写"做什么、谁、完成的标志"；先后按"挡着别人的先做"。重构每一刀交回必须带删旧与 `code-size` 增减，删旧不另开票后推。

## 一、贯穿的规矩（每轮检查都看）

1. 晋级照常：develop 每天前进，新红新崩挡发布、当轮开卡修。
2. 重构路线每轮各报一句"动了没有、卡在哪"（架构五条路线 + 前端五步 + prl 九步 + 值表示）；一条路线一天没提交就问。
3. 每周一次 `node scripts/code-size.mjs` 按部分对照健康区间；中途涨可以，路线停不可以。
4. 车道配法：常驻车道各占一条，不被修缺陷挤掉——前端 1、prl 单路径 1、函数值/GraphId 1、值表示与计数族 2、语言特性 2、架构路线（事实/算子定义/执行语义）1、测试整理 1；其余做缺陷与小卡。

## 二、按优先级

### 第 1 档：挡着别的事的
1. **计数模式内存族收干净**（C-1216-317 重开、325、327、329、310/318/319、323 后续复跑）——V7 切计数的前提，也挡着 C-328 的验收。标志：Count 模式整层没有表外的崩与"空闲块没对齐"。
2. **前端第 0 步收尾：D6 全量快照基线**（已批）。标志：基线入库，之后每刀对它比。
3. **函数值不绑 `Program`、`GraphId` 退场与模块环境表**（规格写明先于前端第 2、3 步）。标志：函数值持自己的图 + 环境表；`GraphId` 从内核接口退场（现 736 处 / 131 文件，按刀报降）；快照重拍。

### 第 2 档：三条大重构（常驻车道，各自顺序推进）
4. **前端重写**（`frontend-rewrite-spec.cn.md`）：
   - 第 2 步收完：③ 静态展开与造图时求值器合一（C-1216-210，核 `GctConstantEvaluator` 是否真合一）、④ 类型检查收尾 4 票；**每刀删掉建图器里被替的推类型/求值/报诊断的旧路**，`C-1216-321`（删旧捕获报点）随 ②-4 收口立刻做。
   - 第 3 步建图机械翻译；第 4 步读 `gir::Builder` 成员数；第 5 步全程序分析剩余（效应成事实、工作队列、删 settle*）。
   - 标志：每步对快照逐例比对、`code-size` 为负；`builder_call/calls/operators/generics/static/when/rest/enum` 推类型部分删净。
5. **prl 单路径**（`prl-single-path-spec.cn.md`）：P4 分叉在多线程上被拿走 → P5 重复惰性二分、删 `runEachInBlocks` → P6 删逐节点路与 Taskflow 依赖 → P7 prl 上 JIT → P8 驻留执行。标志：fib/map_heavy `T_1/T_S ≤ 1.1`、`-t16` 有加速（定版前修回 prl 加速）；`TaskflowFramePool`、`evalGraphTF`、`find_package(Taskflow)` 0 命中。
6. **值表示**：V7 切计数为默认、旧收集器退场；V8 余项；C-313 后续核。标志：默认 `CollectorMode` 是计数，Count 整层与 MarkSweep 时同表。

### 第 3 档：语言特性清单全部实现
7. **先按尖重核 68 项清单**（`language-features.cn.md`，12-05 底：全 24、部 20、无 15、待 8、未核 1），出现状与缺口。
8. 按依赖顺序实现缺的：流 S7（`each … by`、`segments`）；`with_timeout`；摊开余项（范围/字符串/开区间）与 `pick-join` 两个遍（融合、尾展开改写），四例判据；#26 小整数余票；#47 函数值余项；**#22 泛型函数值（先写设计文档组交负责人审，再实施）**；#48 宿主 Python 调泛型 export；今天新定的规则：无人消费的带效应流诊断、`each` 故障报编号最小位置、放弃停在节点、LOOP→EACH 加故障条件（遍侧实现）。
9. 标志：清单每项"全"，参考里有规范写法、有用例。
10. **实现欠账（`impl-debts.cn.md` 第一部分 20 条裁定、D-1221-66；补三条 D-1221-67；卡 C-1216-346–360、375–376）**，按"挡活 → 可见 → 整理"排：C-347 引用类型（一#2/#3、二#45）→ C-354 重复（一#11–#13、二#7/#19/#20/#28）→ C-353 `...`（一#10、二#24）→ C-352 `static for`/`enum`/`const`（一#8/#9、二#52/#53）→ C-356 诊断（一#14/#15、二#21）→ C-343 类型装饰器（一#17，在办）→ C-348 读图（一#4）→ C-349 `edit`（一#5、二#12/#72）→ C-350 赋值是语句（一#6）→ C-351 数组长度/下标（一#7、二#61/#62）→ C-357 `map`/`filter`（一#16）→ C-358 变换拒绝面（一#18、二#29/#80）→ C-359 资源与效应（一#19、二#40–#44）→ C-346 算子与遍的声明（一#1、二#56/#57/#64）→ C-355 流（二#17/#22/#23）→ C-376 `constas` 非编译期值（D-1221-67 ③）→ C-375 调试器 `explain: true`（D-1221-67 ②）→ C-360 节号切换（一#20，内部）。
11. **并进既有卡、不重开**：二#1→C-1216-198（函数值/环境表）；二#18、二#93→C-1210-707（`loop` 值与示例）。**到时才派，不一次铺满车道。**

### 第 4 档：架构路线（目标架构五条，常驻一车道轮转）
10. 执行语义唯一：故障传播、汇合处理收进共用计算（各后端复用，执行计划只是缓存，语义以图为准）；nvm 为参考的差分测试。
11. 事实唯一：两套登记处合一（以 `facts/` 为准）；`isPure||hasExternalEffect` 只在事实层。
12. 算子定义唯一：纯度与故障只声明一次，删按名纯度规则，`kNeverFaults` 与 `builtin_semantics` 合一。
13. 变换骨架：前向、转置、批处理共用遍历骨架的设计（先设计后施工）；库瘦身（tensor/tiles/onnx/rewrite）。
14. 分层守护改硬门槛；L8 测试遍搬出 `src`；`core-editblocks`。
15. **实现欠账（`impl-debts.cn.md` 第二部分 94 条、D-1221-66；补 D-1221-67 ①；按架构路线归卡 C-1216-361–374）**：C-361 图模型收口（二#2/#3/#6/#8/#11/#13/#14）→ C-363 事实层唯一（二#9/#10/#15）→ C-362 编译单位与缓存（二#4/#65–#67）→ C-367 执行语义与后端（二#30–#32/#35–#37）→ C-364 值表示余项（二#34/#60）→ C-366 prl P5–P8（二#25–#27，接 C-340）→ C-368 规则引擎与优化器（二#73–#76/#78/#79）→ C-374 `why_not` 定律点名（D-1221-67 ①）→ C-369 变换与 `represent`（二#77）→ C-365 标准库与语言参考（二#5/#38/#39/#46/#81–#90；**含 D-1221-68 标准库参考改生成**：两页契约补进 `.cml` `///`（英文）后重生成、删两页、`stdlib.cn.md` 留组织与约定并链到生成参考、README/引用改链；到时才派）→ C-371 数值语义（二#58/#59）→ C-372 数组与 DLPack（二#63）→ C-370 前端与类型检查（二#48–#55）→ C-373 其余内部整理（二#16/#33/#47/#68–#71/#91/#92/#94）。

### 第 5 档：发版前的部署与对照
15. `std::opt` 默认切 Camel 版（三门槛：同一张图、闸门持平、编译时间同量级）。
16. `std::cpp` 默认封闭部署、去 `standalone`（libcamel S6–S8）。
17. C++ 求导引擎与库版本集中对照，读数交负责人定删。
18. `.cmc` D4（带顶层值/函数值/对象常量的单元可缓存）与冷热差分读数；并行编译（模块缓存之后）。

### 第 6 档：文档（今天起，不放最后三天）
19. 今天整理的八组过审：决策者能定的当场定，要负责人定的一件件过；原则草稿逐节审定。
20. 中文审定后英文整篇重译（现行原则英文已落后多处）。
21. 发版时按 `docs/design/release/README.cn.md` 挪到正式位置；`AGENTS.md` 对第 14 节的引用随之改。

### 第 7 档：收尾（与上面并行推进，最后集中）
22. 测试整理常驻车道（合并重复、手写后端展开、钉实现细节的改验语义、流程测试移出语言测试集）。
23. 零红：快层、全层在一次晋级边界上无未登记红；"怎样算干净"八条逐条核；负责人切 0.3.0。

## 三、要负责人定的（随做随拿）
- 文档审定里的语言规则问题（`Ref<T>` 与 `T&`、无体声明怎么分算子与遍、`each … by` 是否写 `arrived`、`...` 的含义、`static for` 按 `enum` 展开、`edit` 草稿写法、图编辑几处未定）。
- #22 泛型函数值设计组。
- C++ 求导引擎删不删（对照读数出来后）。

## 12-18 重核：0.3.0 的未落项（按尖 `5ddc602a11ac`）

**口径**（同 12-08 回填）：把树的状态当读数——树里有就是已落尖，只有一半就是部分，树里没有就是未落；每条给 `文件:行`。本表重核 `D-1218-32` 的六项（(a)–(f)，优先次序同该派工）；重核后 **(b) 的 S1 已落尖**（12-18 12:26 `lane-streams` 只读核），(b) 行另列流的核心余项（S6 最早整项未落）；其余五项未落或半落；`.cmc` 行 12:35 核出「上行依赖」旧句过期、缺的是单元链接层。(a)–(f) 以外的旧表余项另见下表「表二」（`lane-misc` 12-18 只读复核，16 项）。旧表（12-08 回填：已落尖 14 项 / 部分 7 项 / 未落 8 项 / 三条大线）由本表与表二替换，旧读数留在 git 历史，history 留一句。表读于 12-18 12:30，尖 = `origin/integration` `5ddc602a11ac`。 12:20–13:20 四格车道只读核回：P1 主体已在、剩三处；值表示 V1–V3 已落、V4 未落；until 第一波在、第二波未落；图视图读者多出 `C-1210-988` 的 6 行；各行的「没有的一半」已按此更新。

| 项 | 树里有的一半（文件:行） | 没有的一半 | 规格页在哪 |
|---|---|---|---|
| (a) prl 单路径 P0–P8 | P0 量具 `benchmarks/parallel/prl_timing.py`；**P1 主体已在**（`exec_plan.h:511-551` `PlanForkPoint`/`forkPoints`/`canSplit`/`why`、`std/exec/fork_points.cpp`、`plan_regions.cpp` 成链、`taskflow.cpp:1162` `buildStructuredPlan` 只读 `shared.regions`/`regionChains`、`plan_print` 打 `FORKPOINT` `fork_points.cpp:178`）；V3 已落（`exec_plan.cpp:2581` `valueIsCounted`、`countedHandleCode` 0）；P2 池 `work_pool.h/.cpp`；P3 分叉指令 `fvm/compile.cpp:202` | **P1 收尾在跑**（`lane-prl-each`；已落首笔 `1bff03986c`：`canSplit` 对 LOOP 体问 `arrangeable`、EACH 出口为流排除、why 文案、`fork_points`/`plan_chains` 八场景点名读数；本行按交回更新）；P2 池在；**P3 已落**（`handoff.cpp:263-285` `P=1` 全图镜像分支、`compile.cpp:388-392` 链指令；`gotovm.cpp:738-780` `FORK/JOINCHAIN/ENDCHAIN` 仍直通、`callChainEntry` 无调用者——=P4 的活）；**P4-0**（`WorkPool` token 分组完成 + gtest）在办（`lane-prl-each`）；`prl` 仍未用 `work_pool`（`src/stdlib/std/prl` 0 命中）；`P>1` 仍走 `handoff.cpp:287-433` 分类、`graphIsHeavy`/`boundedLight` 无调用者；P5 `runEachInBlocks` 仍在（`taskflow.cpp:3374` 定义、`:3162` 调用）；`kLoopCuttable`/`PlanForkPoint::canSplit` 已发无读者；P6 逐节点路仍在（`taskflow.cpp:1895` `evalGraphTF`、`:1905` `evalGraph`；`TaskflowFramePool` 53/33、`evalGraphTF` 7/4、`find_package(Taskflow)` 4/1 `CMakeLists.txt:166`）；P7 无 `jit`、依赖 P6；P8 `StreamRuntime` 只有 `open`/`size`、依赖 P6；前置：V7 未切（`mm.cpp:37` 默认 `MarkSweep`）、V5 部分——P4 不等 V7 须按规格 3.1 交出/拿走各让一次区域门 | `internal/work/release-0-3-0/prl-single-path-spec.cn.md` §5 P0–P8、§1.4、§3.8、§4；本页 §并行底座（`D-1207-46`） |
| (b) 流的核心（S1 已落；S8 已落批 B；S6 已交回排 C 后；S3b 重建 fast 在跑；S4 尾第 3 次） | 可暂停走法：`src/stdlib/std/nvm/nodevm.h:38`（`WalkAnswer{Done,Yielded,Blocked}`）、`:52`（`NodeWalk`）、`nodevm.cpp:1091`（`run(NodeWalk&)`）、`call()` 经它走（`nodevm.cpp:402-444`）；活动帧：`src/kernel/include/camel/core/context/frame.h:829-987` `ActiveFrameStore`（`malloc` 单帧、`adopt` 从池帧逐槽抄、`release`）、GC 根登记 `:862-871`（`registerExternalRootTracer`）；三处创建点 `nodevm.cpp:480-493, 1610-1620, 1775-1780`；`StreamRuntime`/配方 `stream_runtime.h`、`stream_recipe.h`；spec §0:13 自记 S0/S1 已合入。**S2–S5 主体在**：`prelude.cml:1205-1565` 流版本、`each arrived` `:1557`、`graph.cml:688` `fuse`、`stream_fuse.plan.toml`、`stream.h:55` 资源、S5 机制与 `stream_type_resources*`；fvm 半的「消费」也已在（`f9b8d8e01e`：`gotovm.cpp:603-631` 交出并保存 `producerResumePc_`、`:1573-1620` `InterpreterRegionActivity`） | **S6 在跑**（`lane-streams`；构建绿、`try_stream`/`stream_fault_position` 过；两裁已发：`try_stream_outside` 改开流时故障（`StreamCaptured` 使 C9 原形作废，spec 已改）、`advance 2` 应按 `sync` 次序保留（用例 `step` 标 `sync`，不改语义）；四后端 4×4 在跑）；**S3b 修正中**（`lane-stream-s3-fuse`：三裁——到达序改数组、计数/早停改 `ref` 断言、故障序改数组取最小下标故障并改名；只改测试/计划/AST 哈希，不再起 Release；终读 fast 预期 186=181+5 环境红）；**S4 尾在跑**（`lane-stream-type`：`fuse_through_call` 根因=`opt::inline` 后产者 Loop 在 `Inline` 区、`fuseLoopConsumer` 比较 `nodeRegion` 而拒；批用 `controlRegionOf` 比较 + 1 次 Release（共 2），三例同批；不换底、`-AllowStaleTool`）；**S8 已落**（批 B `d451169bc9`，`lane-loop-delivery` `91d338017d`：fast 8902 / 181 红逐名同 279 / 0 新红 0 新崩；点名 13 份 373/344/29（fast 3 全在 279、slow 26 在旧表）；S2 只报现值 nvm 4516.4 / fvm 2072.4 ms（负载 1m 35.45、基线不可比）；JOIN/`followed_by` 仍整程序 NodeVM 回退；S6/S7 未碰）；**S7**：`each … by`/`segments`（`EachKey` 0 命中，等 Q6） | `streams-core-spec.cn.md` §2.8、§7 S1–S8、§2.10（S6 清单默认已批；S3b/S4 尾/S8 各另格，12-18） |
| (c) 值表示（V4a 已交回，待换底成批；V4b 押后） | V0 量具 `benchmarks/value-repr/readings.mjs` 在（`c2816645a7`/`06a0731d5e`）；V1 已落（`794a428f5d`；年轻代/转发/`onMoved`/`CollectorMode::Generational` 0 命中；`GenerationalAllocatorWithGC` 是保留名）；V2 已落（ABI 5、三态 `count_`、`rt::make`、`Count`、`gc-check counts`）；V3 已落（V3-1 `ad39da0566`、V3-2 修复 `b9d897c00d`/`067d527743`/`2da9da6334`/`0e6bee47e0`/`286e8b3d2b`；`refEntriesBalance` 在）；V5 部分（共享位/原子计数、活动帧） | V0 读数页 `value-repr-readings.cn.md` 未落（缺 Release/Debug/profile 分配计数与工作站墙钟）；**V4a 在跑**（`lane-oper-guard`，枝 `lane/release-0-3-0-value-repr@1f21d45e18`：7 条 Count×3 绿、`ref.array_element.count` 钉 released=0 live=4 disposed=4；fast 两红 `benchmarks.rq3.rnn_residual{,_one_round}.fvm`（NVM/JIT 绿、freed m/h0/seq）→ 判真差异继续修（+1 Release）；**V4b JIT 机器码内联 rc** 押后）；V6、V8 未开始；V7 等 V4；默认仍 `MarkSweep`（`mm.cpp:37`） | `internal/work/release-0-3-0/value-repr.cn.md` §5 V0–V9、§5.1、§0.9 |
| (d) until 原语与运行时定时表（前半在批 C；PRL Wait W1 待 P1 后；`with_timeout` 押后待裁） | **第一波在**：`time.cml:31` 原生 `until`、`:43` `sleep = until(now()+d)`；`time/operators.cpp:55-65` `__time_until__` → `ArrivalTable::waitFor`；`std/exec/arrival_table.{h,cpp}`（单 driver 线程、最早到期、`held()`/`stats()`）；未用等待警告 `UnusedWait` 按 `arrivesLater`（`builder_diagnostics.cpp:2136-2204`、`operator_table.cpp:433`）；结构化计划拒绝 `arrivesLater` 节点（`plan_regions.cpp:726-746`）；`time.cml:26` 文档仍写「线程睡着」 | **前半交回（`lane/release-0-3-0-until@354d5f6819`，31 文件 +1787/−929；3 次构建，final2 `-NoBuild` 189/123/0、0 新红 0 新崩；判据 1–7 met：两次虚拟钟同 57B、until 不早于 t、虚拟负/NaN/过去、exit-wait 告警不执行、四后端选中绿、结构化拒绝未改、run 结束清等待；PRL `clock=virtual` 绿；排批 C，host 生成物合并时 regen）**：单钟、Context 所有的 `ArrivalTable`（`WaitId`/`registerWait`/`forget`；**D-1218-36 改 D3：表与钟随 Context 析构**）、D2 算子声明钩子、虚拟钟、nvm/prl `clock=virtual`、表 API 判据；**PRL 的 Wait 未落**（不做另走法 `runWaitWalk`（不要 `runWaitWalk`，那是第二条执行路径），挂 `lane-prl-each` 的 P3/P4：可恢复激活在单字节码走法上（pc+帧；Wait 让出、到点投回（帧, pc）；登记/forget/取消/根规则留用）——改法页 `weeks.cn.md` §until`；重叠判据「N 轮 `sleep(d)` 模拟经过 = d」等 P3/P4 后量；`ticks`（`C-1216-191`）/`with_timeout`（`C-1216-192`）立卡紧接本卡派 | `docs/language/04_execution_model.md` §4.3.5 第 222–245 行（已定稿） |
| (e) `.cmc` 读回补齐链接层（A 已落；B 已开工 `mc-readback-b`：U1 C、U2 A、U3 B、U4 A、U5 A、U6 A） | 读回：`unit_cache.h:251-261`（`readBackUnit`/`recordReadBack`）、`:155`（`containerWouldBeReadBack`）；图块装载核 `unit_body_load.h`（`firstGraphId + localId` 绑定、内部被调者经编号表、邻单位/对象常量/单元根/不可执行图拒绝、装载后校验）；`resolveUnitBody`/`UnitNumbering` 在；`graphCaller`/`execPlanOf` **已在内核**（`kernel/execute/graph_caller.cpp:31,33`、`kernel/runtime/exec_plan_store.cpp:53,63`，`std/install.cpp` 装）——旧「两处上行依赖未做」已过期（12-18 核） | 读回仍停在「只读记录」：写闸因 `importsFingerprint` 未算、`graphFormatVersion==0` 拒写（`unit_cache.cpp:776-805`）；`unitBodyLoadable()` 恒 false（`unit_body.cpp:283`）、带 body 的容器仍只读记录、单位仍从源码重编（`module_source.cpp:235-236`）；**真正的缺的一半是编译期单元链接层**：`loadUnitBodyIntoProgram` 的 owner 留无效（`unit_body_load.cpp:115`）、不接跨单元 callee（`:75-80` 拒 `callee.external`）、`UnitBody` 无顶层段字节（`unit_body_load.h:24-28` 等 later slice、`graph_block.h:47-51` 拒单元 root 图）、`interfaceBytes` 无格式/生产者（`unit_body.h`）、函数值/对象常量在 graph block 被拒、`ProgramState` 侧无 `LoadedUnits` 表；**A（链接核心）在跑**（`lane-rule-engine-b`）：`LoadedUnits` 进 `Builder::ProgramState` + `Builder::loadedUnits()`、`linkUnitBodyIntoProgram`（owner 绑给定 root、跨单元 callee 接、函数值/对象常量拒、`unitBodyLoadable()` 仍 false、缓存不 Hit）；`module_source.cpp` 的 read 调用点在 AST 阶段无 root，**接线留 B**；后续刀：**B** 体格式 v2 顶层段+接口字节、**C** 读键+builder 跳过命中→`unitBodyLoadable()` 为真（终点：从缓存装回跑出同样结果的差分读数）；**D4 已知缺口**：带函数值/对象常量的单元不可缓存（`graph_block.h:47-51` 拒静态区对象常量/单元 root 图） | `docs/design/module-cache/README.cn.md`（「装载」「在单位被编译出来的那一处读与写」两节）、`docs/design/release/modules/cache.cn.md:16,48,53,55,70-72`、`docs/design/release/modules/units.cn.md:86`、`docs/design/graph-model/README.cn.md` §4.8、`docs/design/release/internals/modules-and-units.cn.md`、`internal/work/release-0-3-0/libcamel-split-design.cn.md` §5 S0–S2/S7；**A 链接层交回（`4b356222ee`，9 文件 +654/−60，12-18）**：`LoadedUnits`/`linkUnitBodyIntoProgram`（root owner 绑已有 root、跨单元 callee 经 `resolveUnitBody`+`UnitNumbering`；失败不落表）、`unitBodyLoadable()` 仍 false、cache 仍 `RecordOnly`、B 接线点 `module_source.cpp:236` 未接；读数：主测 2/2、点名 15/15、行为面 0 新红 0 新崩（5 新红为环境红已判、不刷 279 表）；**B（体格式 v2 顶层段+接口字节）零构建清单已交**（U1–U6 六项设计未定，已转决策者；车道做只读影响矩阵等裁） |
| (f) 图视图读者迁移 | 12-18 核（`lane-kernel-tidy`）：`C-1210-988` 的 6 行里 **5 行早已迁完**（`node_operator.h` `6f86cf55a2`、`rewrite/module.cpp` `d5867f2c21`、`fvm/compile.cpp` `543818ce38`、`reinterp_walk.cpp` `47a787ab68`、`cml/cml.cpp` `42c24e090a`/`0b3497b7fd`/`8ed964037d`）；第 6 行 `std/exec/graph_runtime_support.cpp`（`describeNode`，2 臂）**批 1 已落** `63b397b93a`（`+31/−30`，`clang++ -fsyntax-only` 0 诊断，`check-layer-includes` 22/18，core 340.7k→340.6k）；`knownOutside` 8 行 = 6 moves + 2 none（`draft.cpp`、`graph_edges.cpp`）；home 内 2 文件 2 switch 24 臂 | **7 文件 / 15 switch / 117 臂**（不在 `knownOutside`，guard 报 new outside）：`taskflow.cpp` 5/60、`plan_regions.cpp` 1/12、`tiles/compiler.cpp` 1/8、`transforms/split_internal.h` 2/4、`builder_diagnostics.cpp` 5/25、`builder_resources.cpp` 1/5、`builder_atomic.cpp` 1/3；**刀 2a** = compile-gir 3 文件 33 臂（回执后派）、**刀 2b** = stdlib 4 文件 84 臂（等 P1/until 落批）；陈旧 6 行待删（knownOutside 8→2）；谓词收口（`elided` 两实现、`owns regions` 两表、`rowsRunAtRegionExit` 在 home 外）与直接种类读（6 行文件 + 7 文件）记为剩余、不进本格 | `docs/design/release/graph-model/storage.cn.md`（「一个读接口」）、`model.cn.md`、`docs/design/release/internals/facts.cn.md`；`C-1210-988`；**批 1 落 `b71af41e3a`（13:35；280 发布 13:48:53，develop `b71af41e3a`、tag `promotion/280`、记录落 integration `f624ea85ee`）**：`lane/release-0-3-0-view-readers@ad733aead2`（2 笔：`63b397b93a`+`ad733aead2`，基 `5ddc602a11ac`）；builds 1 145.3 s、total 743.6 s、tree `ae0211c8d418`；guards 300/300、84573/85000、layer 22/22、trace 3/0；清树 `view-readers`→archive→删本地枝；刀 2a 待排、刀 2b 等 P1/until |

### 表二：旧表其余项（12-18 复核，`lane-misc` 只读，尖 `5ddc602a11ac`）

**已落 12 项**（旧表 1–10、15 与广播诊断 `C-1210-956`——`42a7699fe3` 12-11 已合，`registry.cpp:229-260` `explainCallRejection` 报 `SemanticDiag::DimensionMismatch` 带两维、`shape_diagnostics` 四条广播期望已是它；`lane-misc` 12-18"0 命中"是把"没有 `DimensionMismatch`"误当"没有检查"，`lane-fmt` 12-18 核出已落）：constas/`has_aux`（`TypeValue` `Kind{Int,Bool,Param,Static}` `typevalue.h:33-34`、`substituteTypeValues` `typevar.cpp:1974`、`bindTypeValueParameters` `builder.cpp:2141`、`has_aux` `autodiff.cml:18-22`）；`#nondeterministic` 诊断（`tags.cpp:93`、`checkNondeterministicImplementation` `builder_modules.cpp:1020`、用例 `nondeterministic_{needs_grant,granted}.cml`）；**libcamel S1–S3**（`60bffde4c9`、`fcbbf706f6`、`081bada547`/`1a9e0ba51b`/`a220ef694c`、`67f9a67352`；`fault_isolation.h/.cpp`、`cmake/components.json`、`components.cmake`、`options.json:29`、`CMakeLists.txt:85/193-197`）；`reduce`→`pairwise_fold`（`prelude.cml:1101/1118`、`fold` `:1056`、`scan` `:1076`，`reduce::<` 语言面 0）；`#leaf`（`tree.cml:31`、`parser_expr.cpp:1472-1495`、`gct/types.h:145-160`）；`std:op/`（`prelude.cml:100`、882 行、`check-operator-uri-literals`）；编译期值封闭集合（`const_value.h:40/88/150/156`）；`fastvm_stats` 写失败（`fastvm_stats.cpp:229-236`、`fvm_config.plan.toml:117/129`）；计时改库函数（`time.cml:18/32/45/76`，`#op('time:timed')` 0）；被动调试观察 `C-1216-152`（`passiveObservation()` `operator_semantics.cpp:342`、`operator_table.cpp:389-401`、`isPassiveObservation` `builder_diagnostics.cpp:2305`、用例 `debug_observation.plan.toml`，落 91 `46038964fc`）；循环状态的类型与标注（**12-11 台账"未落"已反转**：语法 `parser_expr.cpp:1673`、`:1717-1719`，用例 `test/cases/compile/expected_type_loop/stated_state.cml`）。

| 项 | 结论 | 尖上的证据 / 缺的一半 |
|---|---|---|
| 11 规则引擎地基 | 部分 | 在：索引 `rule_index.cpp:101/162/178`；先收齐匹配 `writings_driver.cpp:757-844`（`daf8cc54a9`）；挑选参数 `rewrite.cml:136`（`d0e0f91984`）。缺：`matches`/`apply`/`rewrite<…, at: …>` 公开接口 0 命中（属 rule-engine 第 3 步，在 `internal/work/rule-engine/item.toml` 判据内） |
| 12 重构瘦身 | 部分 | 第 1 周删除有落（`Device<T>`、`#reads` 0）；第 2 周大部已落（`runCommit`、校验合一个入口、JIT 死代码、图打印器共用遍历、selftest/utils 搬出、头文件内联体部分）；**13:25 审计**：core **340.7k**（12-11 310.5k，+30.2k）；S4–S8 全做仅 −4.8k（约 336k）；C++ 优化遍/求导不在 core、不删；`nn/optim` 保留；剩 1–2k 级：`camel-cpp` 内联体 3 个、onnx 单入口、JIT 慢路径、层债 22 处/18 文件。**`D-1218-40` 裁**：行数只是信号、120–150k 当趋势（不改原文）；`item.toml` 的"冻结前不做/不提前"所指 12-04 CC 冻结**已过**——prl 单路径、求值器合一、函数值不绑 `Program`、泛型函数值（设计组先写再实施）、`std::opt` 切 Lang 版按三门槛、编译前端重写**都在 0.3.0 发版前要做**，移出只有负责人能说；onnx 留遍 `onnx::export_model`、删算子入口（`lane-moved-witness` 空档做，卡 `C-1216-205`）；`camel-cpp` 不链运行时、3 个内联体停；**20:38 复量**：core **342.9k**（12-11 310.5k ⇒ 本周 **+32.4k**，尚未转减）；kernel 119.4k、compile 58.6k、变换骨架 25.8k、库 67.8k、backends 54.8k、tools 20.2k、parse 14.8k。`D-1218-68` 一 两常驻车道零构建清单（20:53–21:04）：尖上安全只删/合并 A 0.03–0.1k、B 2.5–3.7k（T4 实测 0.04–0.055k 代码行）；到 30–40k / 6–8k 要骨架/库重写设计，逐项待裁（`C-1216-217`，已报决策者）；**21:48 F 落 `a00d2dbc97`（测试面+工具，core 不变）；T4-A/T5 换底后 code −11（未落；core 342,861→342,850 对 2d 基）** |
| 13 `C-1206-518` / `520` | 部分 | 520 已落（`array.h:148/270`、`builder_helpers.h:1480-1494`）；**518 未修**：`materializeAggregate` `array.cpp:560`、无聚合布局 `pure.cpp:136-138/247-250`、调用面 `view.cpp:122/129` ⇒ 卡 `C-1216-194`，12-18 派 `lane-prl-race` |
| 14 SSA 尾巴 six `knownOutside` | 部分（行陈旧） | 6 行在 `scripts/home-ownership.json` 仍在，但代码 5 行早已迁、第 6 行批 1 `63b397b93a`；余 7 文件/117 臂见 (f) 行 |
| 16 其他仍属未落 | 未落 | ① `time::ticks`/`with_timeout` 0 命中 ⇒ 卡 `C-1216-191/192`；② 摊开尾项（12-18 只读核）：主语义已落（`compile/join` 12 条 + `spread_literal` 6 条；`PICK` 改名）；仍缺范围/字符串/开区间摊开（`builder_rest.cpp:276,283`、`registry.tsv:744` later trip；等 #34）与 §6 两个优化遍；`builder_call.cpp:643` 是 `followed_by` 的 JOIN、非摊开；`pick-join/` 页仍草稿。③ 语言清单 11 项（12-18 13:30 只读核查交回）：已落 3（#3 `first_of` 12-17 `4dc23e4946`、#31 浮点 IEEE 12-06 `2dfdd06fac`、#50 规则双侧语句块 12-17 `3e54a13fa1`）；已取消 1（#4 `cancellable`，12-06 裁定，代码 0 命中）；仍缺 7（#5 流 `merge`、#10 故障沿依赖传播、#22 泛型函数值、#26 小整数、#47 函数值/环境表〔只到读取面〕、#48 宿主 Python 调泛型 export、#51 动作规则）；范围与口径报决策者定（`history.md`）。④ libcamel S4 施工中（`lane-on-place`，S4–S8 只读审计已回：S4–S8 未落，卡 `C-1216-195`） |

**可派余项（12-18 14:10）**：**在跑/已派**：`C-1206-518`（`lane-prl-race`；崩溃点移到 `ending` 终态读取，改 `exec_plan`/`loop_frame`、不碰 `taskflow`；2/4 构建）、libcamel S4（`lane-on-place`）、#51 动作规则（`lane-kernel-tidy`，树 `action-rules`，清单已批、第 5 条 inline/outline 本轮不做记 `C-1216-207`）、#10 故障沿依赖传播（`lane-fmt`，树 `fault-propagation`；PRL 由它改 `taskflow.cpp` 门控/出口，`lane-prl-race` 修复优先）、#26 小整数（`lane-fmt` 同枝排其后）、onnx 单入口（`lane-moved-witness`，树 `onnx-single-entry`）、#47 函数值/环境表（`lane-loop-delivery`，树 `fn-values`，先零构建清单、先核 #46）、`with_timeout`（`C-1216-192`）清单（`lane-misc`，零构建，until 落点后给起手包）、V4a（`lane-oper-guard`），S4 尾 / S6 / S3b / S8 见 (b)；**批队列**：B = `cmc-readback`+`S8`（在合）→ A = `lang-docs` 测试枝（squash 后）→ C = `until` 前半；**待 #51 落点起**：规则引擎甲第 3 步（清单 A/B/C 已批，3 次 Release；`lane-moved-witness`）；**等设计裁**：规则引擎乙 B（U1–U6 已转决策者）；**待 until 落点**：`C-1216-191` ticks（另派）；**排队**：#5（接流核心）→ #22→#48（#46/#47 后）、摊开尾项（等 #34）与 `pick-join` §6 两遍；**瘦身未开工者（`D-1218-40` 发版前要做）**：prl 单路径（P2–P8）、求值器合一、函数值不绑 `Program`、泛型函数值（设计组先写）、编译前端重写；S6–S8 被 V2/V3 与 `.cmc` 卡。
**这一重核同时是车道的开工面**（`D-1218-32`）：(a)、(c)、(d)、(e)、(f) 各一格、各一枝、从尖 `5ddc602a11ac` 起。**12-18 下午（`D-1218-36` 后）在跑**：P1 `lane-prl-each`、V4a `lane-oper-guard`、until 前半 `lane-exec-unify`、`.cmc` A `lane-rule-engine-b`、S6 `lane-streams`、S3b `lane-stream-s3-fuse`、S4 尾 `lane-stream-type`、S8 JIT 收口 `lane-loop-delivery`、图视图读者 `lane-kernel-tidy`；libcamel S4 施工 `lane-on-place`；旧表其余项 `lane-misc` 只读核（已回）；**13:25 后新派**：#51 `lane-kernel-tidy`（树 `action-rules`）、#3/#4 文档 `lane-misc`（树 `lang-docs`）、#10 `lane-fmt`（树 `fault-propagation`）、`lane-prl-race` 诊断（SIGSEGV，≤4）、onnx 单入口 `lane-moved-witness`（树 `onnx-single-entry`）；规则引擎第 3 步已批、待 #51 落点起。规格不够细的先零构建交施工清单；车道交回时以实测为准，本表的「没有的一半」随交回更新。

**12-18 18:00 状态（14:10 清单之后；上两段是当时快照）**：**已落**：批 B `d451169bc9`、批 A `2770a365d7`、批 C `a112ae669005`（until 前半）、批 D `94de72841c`（S6）、`slot-holder` `7e7af417c4`、E `c0ad8a4ac7`（P1 分叉点）、#51 `3c301bac2bc0`、D-1218-55 钩子批 `45e48ecf12e6`、G `e2cc927b166e`（S4 尾）、F `bdd7d91d92cc`（c1206-518）；**晋级**：281 `a112ae6690`、282 `c0ad8a4ac7`、283 `45e48ecf12e6`、284 `42104ae140`（均 `no new red`、181 红同组），285 在跑（17:54 起，起尖 `bdd7d91d92cc`）。**在办**：H（S3b=`lane/release-0-3-0-stream-s3-deletions@a47a8312ae`，换司机 `lane-stream-type`，build5 在跑）、K（#10，`lane-fmt`，D-1218-57 续做，账 4/6，NVM 第一段 7 红全既有）。**交回待落**：W1 PRL Wait `e6d57b3a15`（排 H 后、209 前）、M `d94f502b56`（+docsgen `1b1e900eeb`）、S4 `ec7ecb35a7`。**队列**：H → 286 → W1 → 287 → 209 → B → I → J1 → L → M → S4 → K。**新卡**：`C-1216-212`（D-1218-58：引用行按计划位置挂、nvm 特判随之删；fvm/jit/prl 同族读法只读核中）。**18:21 H 已落 `b7b8cb93b8`、18:24 文档批 `8865044a9a`、18:24:57 起 286；核回：FVM/JIT/PRL 无 head 误用但三后端运行期都按节点名路由、`macro/eval.cpp:1421` 同缺陷；根修已派 `lane/release-0-3-0-ref-rows`**。**18:36 286 发 `8865044a9a`（`no new red`）；18:48 W1（PRL Wait）落 `8d5a7f1226`（moved +14）；队列 B/I/L/M/S4/K 预检 CLEAN、J1 换底中**。**18:50 287 起（`37c5a95f0c`）；`D-1218-60` W1 抽查认（单路径）、`wait_stats` 计数并入 `C-1216-209`**。**18:55 `C-1216-212` 根修交回 `8beb5bc158`（全 fast 0 代码新红/0 崩/0 超时、慢层 15 红均记录家族）**。**19:00 `C-1216-209` 加项完（新尖 `d106787655`；`wait_stats` 收 `CAMEL_PROFILE`、测试拆 12+12、moved +12、账 3/3）**。**19:02 287 发 `37c5a95f0c`（`no new red`；moved +14 全 `para.wait/wait.*`）；19:10 209 落 `907817cd29`（moved +12 `wait.*.counts`；14 文件 +938/−673）**。**19:23 288 发 `53a776a753`（`no new red`；8991/8725/181/80/known 5；skip build 47→61；moved +12；record 落 `5dd3c2936c`；retention 丢 285）；I 起 19:25:3x**。**19:31 I 落 `4c73b42c81`（11 文件 +855/−620；builds 1/93.0 s；moved +6；guards 297/300·84502/85000·layer 22/22；trace 0）**。**19:45 289 发 `f1535c9852`（`no new red`；8995/8725/185 红（181+4 带卡 C-1216-63）/80 skip/known 5；moved +6；record 落 `cc7159f8c4`；retention 丢 286）；`D-1218-61` 12 车道起；B 补队（289 后、290 前）**。

**12-18 20:24 状态（18:00 之后）**：J1 落 `eac4199d49`（onnx 单入口；moved 0/4/2；`coverage-table` 重录 +664/−664；builds 1/149.4 s、total 1283.3 s；guards 297/300·84557/85000·layer 22/22）；文档批八；`D-1218-62/63/64` 接；#26 小整数撞未审设计停报、`C-1216-157` 等规则第 3 步；`C-1216-211`（`.cmc` C）D1–D5 裁；两事项关闭（axis、node-kinds-folds）；新起 `stream-merge`（#5）、`single-writing-entry`（D-1218-62 ⑨）、`rules-actions-backends`（`C-1216-207` 11）；队列：290 → B → 291 → L → 292 → M → 293 → S4 → 294 → K → 295 → refrows → 296。

## 周末判据（12-13）

- 小项全部落地：上表“小项成批”一栏没有“未开/在做”。
- `try` 与故障是值全后端。
- develop 每天前进一次。

## S2 的前提（第 2 周开头开 S2 之前，这四条必须在 12-13 前合并）

S2（流的核心最大一步、横跨区①②③④）的前提是下面四件在第 1 周末前合并：

- `try` 两枝（`try` 语法与 `try` 的语义两半）；
- 故障是值（`lane-witness`，枝 `lane/release-0-3-0-fault-as-value`，已交回 `9a62a9f4b8`）；
- 资源纳入类型（`lane-oper-shape-guard`，区③）；
- 图视图迁移前半（`lane-ssa-residue`，内核区）。

S2 的区①部分（`Local` 端口组、`localPort`、良构三条、编码与哈希）先单独合一小枝；`core-edges`/`core-node-kinds`/校验合一接在它后面（D11）。

## 值表示与 libcamel 拆分（`D-1207-17` 的三行）

- 值表示 V0：本周开，不阻塞任何其它车道。
- 值表示 V1：第 1 周末交回。
- libcamel 拆分 S1：第 1 周末交回。

另：S4 融合用图内核原语 `graph::fuse` 加 Camel 驱动，不先写 C++ 遍；“序列函数两个重载”车道**必须排在 S4 之后**，S4 的链式读数超 10% 它就不能合；穿过流求导在 S4 里做（求导前先融合），不是 0.4.0。

## 本周预估计不完（周初已向决策者报过）

规则引擎地基多半只到“索引 + 收齐匹配 + `matches` + 选参”；`.cmc` 读回只到骨架；图视图迁移只能完成内核区半；计时改库函数顺延到第 2 周初；`循环状态类型`/`整数细则`/`广播编译期错误`/`轴不收负数` 四项大概率顺延。

## 每日审查

- 12-07：`internal/plans/2026-12-07-daily-review.cn.md`（代码 R1–R9、工具 T1–T7）；R1（同步链在内联代码周围放错）与 R2（带写的推导式变成无序）是语义回归，排在本周小项前。

## `has_aux` 三行（决策者 D-1207-15 定，三块都在 0.3.0 做）

- 原则 5.6 已定“类型函数的尖括号里只有类型与编译期的值”，因此②③是落实已定设计、不是扩张；③不新造“类型层按值分支”——类型函数今天已能写多条带 `when` 的声明（`types.cml:225 Gradient<F>` 即 `when is_integer::<T>()`），按值分支即 `when has_aux = GradientAndAux<F>` 与 `when !has_aux = Gradient<F>`，重叠按 `when` 的统一规则判。
- 只剩两件：①普通参数的 `constas` 默认值（小卡，已派前端车道原地换活）；②类型函数收编译期值参数（名字在类型体与 `when` 里可见，按（函数，类型实参，值实参）缓存，值按实例键的相等比；中卡，接在①后，同一条车道）。
- 两件合并后，才把 `grad`/`with_grad` 合成一个声明；在那之前 `signatures/autodiff.cml` 一行不动。
- 卡 ① 交接（树 `front-end-small-b @ 9556c43ecd`，枝 `lane/release-0-3-0-frontend-small-b`，树干净未提交）：①`src/parse/src/syntax/parser.cpp:1497-1500` 去掉 `angled &&`（普通参数列表 `angled == false`），并改 `:1437` 语法注释与 `:1442`“written first”一句；②`src/compile/src/gct/builder_type.cpp:638` 已为每个参数压了 `defaults.norm` 空槽，`:639-665` 的普通参数 `constas` 分支照 `with` 侧 `:594-610`/`:616-617` 补“求默认表达式填进 `defaults.norm.back()` + `:627-630` 的次序检查”；③`src/compile/src/gir/builder_generics.cpp:1162`/`:1747` 的 `ConstasArgumentMissing` 要让“声明里有默认值”豁免，并确认普通参数的默认值填充路径是否覆盖 `constas` 形参（下一轮先读这段 60 行）；④`builder_type.cpp` 的默认值登记牵连 `defaults.norm` 索引语义（`:637` 注释），必须整段读完再改。
## 并行底座读数（`D-1207-42` 的规格基线，12-07）

现尖 `4ac4b9fe4f` 上同一构建、同一窗口，每档 1 热 + 2 轮取 min、三数同源（工作机非净场，`[load]` 2–30%，绝对值标注“不可比”，比值照报；两轮比值差 ≤ 2%）：

| 程序 | `fvm` | `prl -t1` | `prl -t16` | `T_1/T_S` | `T_S/T_P` |
|---|---|---|---|---|---|
| `merge_sort`（叶子为 `array::sort`） | 1,919 | 9,555 | 8,405 | 4.98 | 0.23 |
| `fib(30)` | 146 | 1,074 | 1,305 | 7.33 | 0.11 |
| `map_heavy` | 254 | 2,088 | 1,636 | 8.21 | 0.16 |

- 回归前同一套量具（不同窗口，不混算）：`T_1/T_S` = 1.03 / 1.02 / 1.03。
- 取不到的：每任务成本、锁等待——需 profile 构建，留空不编数。
- 观察：任务今天已建起（`fib`/`merge_sort`/`range_count` 各 3/5/12 个），速度不变；`-t16` 时 CPU 膨胀而墙钟不降，收益被单节点成本吃掉。
- 判据（规格验收用）：`prl -t1` 对 `fvm` 不超过 1.1 倍；`fib(30)`、`map_heavy` 在 `-t16` 上有可报的加速。
- **A/B 验证（同构建 `4ac4b9fe4f`、同窗口、1 热 + 2 轮取 min）**：`fib(30)`/`map_heavy` 今天走**任务图**（各 3 个任务）⇒ `prl -t1` 1,087 / 2,160 ms（**7.17× / 8.30× fvm**）、`-t16` 0.82× / 1.26×；开关拿不到旧路：`linear=true` 反而更慢（1,283 / 2,497 ms、0 任务，判词 `bytecode hand-off is off: … asks for the node-by-node evaluator`）、`bytecode=false` 不动任务图（仍 3 任务）。
- **决定性对照**：今天仍判 `is serial: runs as bytecode` 的程序 —— `mc_pi` fvm 156 ｜ `prl -t1` 159（**1.02×**）｜ `-t16` 70（**2.23×**）；`asian_mc` fvm 448 ｜ 437（**0.97×**）｜ 111（**4.05×**）。⇒ **判据在“字节码交接”这条路上已经满足**，卡的是“走哪条路”：今天三条走法（①字节码交接 ②任务图 ③逐节点解释），`fib`/`map_heavy` 被从 ① 换到了 ②（11-28 那窗口 `fib` 判词仍是 `is serial: runs as bytecode`）。
- 规格要用的追问：`fib`/`map_heavy` 为什么不再被判为字节码交接（判据/阈值/建图变化），查出后并入本栏。

## 并行底座：一条执行路径的排法（`D-1207-46`，规格 `prl-single-path-spec.cn.md`）

- **裁定（规格第 6.3 节，十一条照推荐）**：一份字节码；分叉指令只进 `prl` 镜像；自写工作窃取池替 Taskflow；分叉几段出故障都执行到底；不回退 `8095650245`；速度目标 `T_1/T_S ≤ 1.10`，`-t16` 上 `fib ≥ 6`、`map_heavy ≥ 8`、`merge_sort ≥ 2`。
- **排法**：P0（量具）**现在可开**；P1（分叉点进执行计划，`exec_plan.cpp`，接在 `C-1202-95` → V3 之后）、P2（工作窃取池，只加新文件）第 2 周；P3 起第 3 周、全在区②，与值表示统一的 V5/V7 排先后。
- **车道约束**：**P3 之前不动 `prl` 的执行路径**——本文件所记三条走法（①字节码交接 ②任务图 ③逐节点）今天就是规格第 0 节的现状，任何车道都不许先改它。

| 步 | 做什么 | 窗口 | 区 / 文件组 | 状态 |
|---|---|---|---|---|
| P0 | 量具：合并 `prl_bench.py`、`run.sh`、`prl-timing.ps1`、`prl-window.ps1` 的重复部分，出 `T_S`/`T_1`/`T_P` 与三个比；用它在同一构建上重读五个程序作规格基线 | 现在 | ⑩（`benchmarks/parallel/`） | 在做（读数线） |
| P1 | 分叉点进执行计划 | 第 2 周后半 | ②（`std/exec`） | 未开 |
| P2 | 工作窃取池（只加新文件） | 第 2 周 | ②（`std/exec`） | 未开 |
| P3 | 一份镜像、分叉指令、单线程走字节码 | 第 2 周末—第 3 周初 | ②（`std/fvm`，少量 `std/prl`） | 未开 |
| P4 | 分叉在多线程上被拿走 | 第 3 周 | ②（`std/prl`，少量 `std/fvm`） | 未开 |
| P5 | 重复的惰性二分 | 第 3 周 | ②（`std/prl` + `std/fvm`） | 未开 |
| P6 | 删（逐节点那条路退役） | 第 3 周 | ②、另碰 ⑧⑨⑩ | 未开 |
| P7 | `std::prl` 上的 JIT | 第 3 周 | ②（`std/fvm/jit`） | 已落（12-25 `0ac06e59f6`；`std::prl jit=true`，默认关；`jit_compile.plan.toml:77` `run.exec.under.prl.jit`） |
| P8 | 驻留执行（流的先跑与共享） | 第 3 周 | ②（`std/prl` + `std/exec/stream_runtime`） | 已落（12-24 `dcab077425`／`f1f8e0e528`、12-25 `cf1da6dc91`；`resident_stream.{h,cpp}`；`stream.plan.toml:1701` `stream.shared_map_pair`、`:1791` `stream.fanout_effects_count`） |

- P0 的验收：脚本在构建机跑通；基线表进本页或上面“并行底座读数”一节。上面那张读数表就是 P0 之前的量法（同一窗口三数同源），P0 的表要能与它逐项对得上，对不上要说明量具差在哪。

## 规则引擎地基：第 2 周一笔（`D-1207-47`）

- **现状（合并不挡，先合）**：`with <… rules: Rule[] = []>` 的默认值在 `pass_spec_reader.cpp:590-598` 被读成“要调用的那个函数”（`param.defaultValue = qualified + "()"`），`pass.cpp:876` 的 `bindRuleSetValues` 再用 `libraryFunction`/`graphCaller` 调它一次、扎根、`args.setRuleSet(...)`；`no_rules()`（`rules.cml:402-411`）就是这条路上被调的那一步。
- **要做的一笔（第 2 周，规则引擎地基车道）**：`Rule[]` 的默认值是**声明里的编译期常量**，与其余 `with` 形参的默认值同一性质 ⇒ **`pass_spec_reader` 直接读那个常量**，**删掉 `qualified + "()"` 这条取值路与 `no_rules()`**，`bindRuleSetValues` 只处理**调用处显式给的**规则集。
- **不是**“内核另造空数组”：去掉的是一条只有 `Rule[]` 形参走的特殊路；用户在 `opt.cml` 里照旧写 `rules: Rule[] = []`（`D-1207-19`）。
- 验收：`[]` 与省略默认值两条读数不变（逐字相同）、`[negate]`/`optimizer_rules()` 作默认值仍拒且消息不变、`[int_distribute]` 标准集与额外规则都生效；`camel_optimize` 那一批全绿。

## 12-08 晚间：闸开后这五天的排法

**闸的条件**：未合枝 ≤ 20 才能开新车道的项；12-08 22:00 前判掉两条老枝（`core-operator-uri-kernel` 存档 `wip/` 标签、`tool-reviews` 存档 `wip/` 标签）后为 **20**，闸开。

| 何时 | 派什么（按决策者的次序） | 判据到手的样子 |
|---|---|---|
| **12-09 上午** | ① `reduce`→`pairwise_fold` 等改名（`prelude.cml:1417`，先列清单） | 旧名在 `src/`/`test/` 只剩 0 或 `moved-entries.json` 一条；点名用例 `[SUMMARY]` 逐条同 |
| **12-09 全天** | ② `#leaf` 从形状词退成标签（**一笔做全**：文法 + `TCASE` 扩 API + 匹配 + `tree.cml` 三臂 + 88 处迁移 + golden） | `case #leaf` 只接住真贴标签的类型；未声明标签名有带位置诊断；88 处逐条列 |
| **12-09 并行** | ③ `std:op/`（A 从 `execution-order-524`、B 从 `wip/core-operator-uri-kernel`，B 里守护器与加前缀**同一笔**） | 2027 行/322 文件面逐条；守护器在**旧形态**上仍读 380（不许归 0） |
| **12-09 并行** | ④ 编译期值封闭集合（`design-principles-log.cn.md:928` 的裁定） | 集合一处定义 + 正反两例 + 类型位折不出的 string/浮点**单列缺口** |
| **12-09 顺手** | ⑤ `fastvm_stats.cpp:228` 写失败不静默（misc，十几行） | 不可写路径：退出码不变 + stderr 多一行；正常路径无那一行 |
| **12-10** | ⑥ `#nondeterministic` 无确定版即诊断；⑦ `has_aux` ②（接 `#leaf` 之后） | 被拒消息点名算子与标签；类型函数值实参两个不同值 ⇒ 两个不同类型 |
| **12-10 起滚动** | ⑧ 规则引擎地基（工作表 → 两段式轮 → `matches`/`at:` → 选参） | 每步一条读数；`feat/opt` 全组比改前 |
| **12-11 起** | ⑨ 计时改库函数（六层联动，先测"纯函数能不能传给 `uses var clock`"） | 两条理由：单位 ns→秒、`steady_clock`→`system_clock`（可能被校时倒退） |
| **12-11 ~ 12-12** | 合并两批 + 按晋级出账把新红归到车道，车道向前修 | 新红 0 或每条都有卡 |
| **12-12 晚** | 对“周末判据”逐条核；没到的写进第 2 周开头 | 表里没有"未开"，或未开的每条都有理由与接手人 |
| **12-13** | 周末验收（本页顶部"周末判据"）+ `S2` 四条前提点名 | `try`（两枝）、故障是值、资源纳入类型、图视图迁移前半 |

**排法依据三条**：① 决策者 12-08 的次序（改名 → `#leaf` → 只留 `#kernel` → `std:op/` → 封闭集合 → `fastvm_stats` → 两个部分项），其中"只留 `#kernel`"**当天核出是读错条目、源码侧已完成**（`@kernel` 在 `src/` 0 处，两处测试是负例）⇒ **该项不再占车道**；② 一条车道一次只做一件，`#leaf` 与 `has_aux`② 同车道串行；③ 大件（`#leaf`、`std:op/`、地基）**不排进同一个上午**，避免 12-07 那种"三条大车同时到合并位"的堵点。

## 协调者交接（清空前写）—— 旧页 `handoff-coordinator.cn.md`（90 行）

原文在 git 历史：`git show 145976d9f7^:internal/work/release-0-3-0/handoff-coordinator.cn.md`（12-10 删除）。其内容（下一步、两个合并位、未合枝、开着卡、未回决策者的事）已由 12-18 重核与 `history.md` 接替。

## 第二周（12-14 起）—— 旧页 `week2.cn.md`（53 行）

原文在 git 历史：`git show a98a11e6c2^:internal/work/release-0-3-0/week2.cn.md`；12-14 至 12-17 的读数与交接在 `internal/work/release-0-3-0/history.md`。

## until：等待由运行时持有——定时表、虚拟钟、PRL 的 Wait 挂到单路径（12-18 定稿页）


**状态**（12-18，裁定 `D-1218-36`）：施工分两半。**前半**（`lane-exec-unify` 本卡）：单钟、Context 所有的 `ArrivalTable`（`WaitId`/`registerWait`/`forget`）、D2 算子声明钩子、虚拟钟、nvm/prl `clock=virtual`、表 API 判据。**PRL 的 Wait** 不另开走法，挂到 `lane-prl-each` 的 P3/P4 之后（排期页 `internal/plans/release-0-3-0-plan.cn.md` §「12-18 车道排期与依赖」）。依据：`docs/language/04_execution_model.md` §4.3.5（222–245 行）。

## 1. 硬约束

- PRL 的 `runLinearBody`/`runNodesInRange` 是递归 C++ 栈；`__time_until__` 返回 `slot_t`，没有"未完成"的返回形状；`sleep` 是 CALL 节点，等待在 callee 的线性走法里（`time.cml:43-45`；`plan_regions` 拒的正是 callee 图）。
- 所以只在 `switch` 里加一个 `LinearAction::Wait` 不够：不把线性走法改成可保存/可恢复的激活，就只剩 worker 阻塞（已否）或每条等待占一个线程（已否）两条路。

## 2. 裁定

- **不另造 `runWaitWalk`**：含等待节点的图另走一条走法是 PRL 的第二条执行路径，正撞 prl 单路径（P3 改成单线程走字节码、P6 删逐节点那条路）；在要删的递归走法旁再造显式激活栈，等于给 P6 多删一份。
- **可恢复激活长在单路径上**：字节码走法的状态本来就是 pc+帧（与 fvm `producerResumePc_` 同形）；`Wait` 是一条让出指令，到点把（帧, pc）投回就绪队列。挂 `lane-prl-each` 的 P3/P4；下面第 3 节的登记 / forget / 取消 / 根规则原样留用。
- **表与钟归 Context 所有**（`D-1218-36` 改 D3）：`ArrivalTable` 与时钟源（真实/虚拟）归这次运行的 `Context` 所有、随它析构（与 `C-1216-190` 收回 `FrameActivities` 同一条规则）；"两次 run 各一个 now"自然成立；driver 线程要共用就做成 Context 持有的句柄，共用的只是线程；run 结束或 Context 析构清掉待等、停 driver。
- **时钟只一处**：`__time_now__` 与 `ArrivalTable::clockNow()` 合并；真实模式 epoch 秒 `double`，醒来后重读 now、保证不早于 t；虚拟起点 `0.0`；系统钟跳变不特判。
- **算子声明钩子（D2）**：`OperatorSemantics`/`OperatorTable` 上可选的"开始等待"声明，与 `arrivesLater` 并列，返回 deadline / 等待请求；不做 URI 特判；阻塞 `until` 内核留给顺序后端。
- **表 API**：`WaitId` 稳定，每次节点激活一枚、不复用；`register(deadline, completion/ready queue)`；`forget(WaitId)` 与到期在同一把锁下线性化（忘记赢 → 不回调、不写结果、不投后继；无回调、无结果写、后继永不就绪；已到达后再 forget 是 no-op）；`waitFor` 保留给 nvm/fvm/jit，PRL 不再调它。
- **虚拟钟入口**：pass 参数 `clock=virtual`（无环境变量、无 `test_support` 入口），至少 nvm+prl，fvm/jit 便宜则做。
- **不在本卡**：`ticks`、`with_timeout` 另立卡（`C-1216-191`/`C-1216-192`，紧接本卡派）；结构化计划拒 `arrivesLater` 节点保持；不改执行语义。

## 3. PRL 的 Wait（后半，挂 P3/P4；规则留用）

- 节点状态 `WaitNodeState { Ready, Waiting, Arrived, Cancelled }`；一 `WaitId` 一枚，另存 `activationId`（每次激活递增、不复用）、帧、计划、节点下标；普通节点走原 `LinearAction` 分支。
- 登记由调度器在 Wait 动作里做：D2 钩子返回 `WaitRequest{deadline}` → `registerWait(deadline, WaitId, 回调)`；真实钟 driver 或虚拟钟 `AdvanceVirtualClock`（调度器无可运行节点时调）标到点；表回调只把 `Arrived` 写进该记录并向调度器就绪队列投一个运行项，不执行、不碰后继；后继就绪只在"表标完成且调度器处理完成"之后。
- 取消：每激活 atomic `cancelled`；**每个节点边界**检查（已开始的节点不抢占、不撤销；被取消轮后继不开始、不产出输出，如 `LOSER_RAN`）；race 输家、find 命中、流不再拉只决定何时 forget。
- 根：停住的激活挂外部根（`FrameActivities`/GC gate 运行根）；`region.leave()` 在登记后、离开前；完成/忘记时释放根、归还帧；不改 GC 根协议本身。

## 4. 本卡（前半）的落与判据

- 落：单钟；Context 所有的 `ArrivalTable` 与钟源；`WaitId`/`registerWait`/`forget`；D2 声明钩子；虚拟钟；nvm/prl `clock=virtual`。
- 判据：同一用例两次虚拟钟运行 stdout 逐字节相同；不早于 t；虚拟 sleep 负/NaN/过去值；unused-wait 警告且不执行（虚拟钟不前进）；nvm/fvm/jit 既有用例；结构化计划拒绝保持；run 结束/Context 析构清等待；**"N 轮 `sleep(d)` 模拟经过 = d（不是 N·d）"的重叠判据等 PRL Wait（P3/P4）落地再量**，本卡交回写明未落。
- 读数：fast 层 + 点名用例，对 `internal/reports/2026-12-18-promotion-279-reds.tsv` 逐名比 0 新红 0 新崩；`code-size`。
