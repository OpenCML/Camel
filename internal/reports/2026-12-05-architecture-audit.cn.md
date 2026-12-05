# 0.3.0 架构盘点（第一轮：结构与遗留）

负责人 12-05 定 0.3.0 的目标：清遗留问题、理架构问题，为 0.4.0 打基础，集中重构。本页记下第一轮盘点的结论，作为 0.3.0 规划的依据。盘点由只读审查完成（不构建、不跑测试），尖为 integration 6189227241。行数用 `node scripts/code-size.mjs` 的口径，只是信号；判据是目标架构（`docs/design/architecture/README.cn.md`）各路线"完成的标志"。第二轮（设计原则、实现对原则、测试价值、文档对原则）另记。

## 总判断

| 块 | 现在（千行） | 参照 | 去重能收 | 主要问题 |
|---|---|---|---|---|
| 变换骨架 | 23.4 | 6–8 | 4–6 | "走一遍图"写了多份；转置是 6k 行的单函数；循环与分支在三处各处理一遍 |
| 编译前端 | 52.4 | 15–20 | 12–17 | `gir::Builder` 约 510 个成员函数；24 条诊断两层各报；三套编译期求值；名字特例 20 多处 |
| 内核 | 93.0 | 30–40 | 去重 6–8，换设计 10–14，搬出 12–15 | 冻结图与草稿 14 对同名谓词；五套图校验；`runCommit` 875 行；整张解码的草稿；函数值仍绑定 `Program` |
| 后端 | 53.8 | 30–35 | 删 1–3，口径约 12 | 语义层 `std/exec` 4.4k 与打印导出 7.3k 计在后端；JIT 约 0.5k 死代码；尾调用 4 份、`isolate` 5 份 |
| 库 | 65.7 | 30–35 | 6–7 | 去掉可选的 tiles/onnx/ckpt（32.6k）后其余 33.1k 已在区间；两套优化器；onnx 导出器自带一套执行语义；测试遍放在库里 |
| 事实与效应 | 横跨 | — | 约 1 | 故障节点级与图级不同源；建图器资源走查约 900 行重复 |
| 算子定义 | 横跨 | — | 1–1.6 | 纯度 3 份、故障 4 份、签名约 90–120 个算子写两遍 |

1. 去重各块合计约 2.5–3.4 万行，核心从 30.2 万到约 27 万。到参照区间还要三件按设计重写的事：编译前端按阶段重写（类型检查先产出类型完整的树，建图只做机械翻译）；内核按设计换实现（`internal/work/core-*` 下搁置的八件，加 `Program`/`GraphId` 退场与模块环境表）；变换里循环与分支只处理一次。
2. 守护有洞：`check-operator-uri-literals` 读数 399、基线 383（涨了）；`check-effect-facts` 读数 0，但它数的写法已不存在，真在用的入口不在它的符号表里；`check-layer-includes` 64 条，只报告不拦；`check-edge-kind-layer` 147，没降。
3. 遗留：`internal/backlog.md` 非 done 的 C 卡约 460 张，其中约 250 张是 11-23 至 11-25 夜的调度过程记录或已过时；真问题 150–200 张；23 条晋级红与 62 条尖上红；晋级 134 又出 35 条新红（7 条计时）。

## 变换骨架（src/stdlib/transforms）

规则层已统一：`src/stdlib/rulesets/{jvp,transpose,vmap}.cml` 三张表，索引在 `kernel/core/forward.cpp`，选规则与展开在 `rule_expand.cpp` 一份，三家共用（`jvp.cpp:281`、`vmap.cpp:179`、`transpose/rules.cpp:221`）。

重复的是结构遍历：
- jvp 自己的走图器 `JvpLift::run`（`jvp.cpp:4128–5478`，分派 4588–4645），没用 `ReinterpWalk`（`reinterp_walk.cpp:144–790`，只被 vmap 用，对 Loop 只拒绝 :747、对 Bind 只拒绝 :751）。
- 转置 `buildTransposeMember`（`transpose/walk.cpp:188`）是约 6k 行的单函数。
- 循环："状态变对、取残差、倒序"在 jvp 的 liftLoop（3576）、`split_loop_cut.cpp`、`transpose/walk.cpp:3759–5139` 各一遍；倒序轮数在 `reverse_loop.h` 与 `walk.cpp:3873–3896` 两遍。
- 调用与闭包同一条规则写了四遍；Lift 形状读取三套（`lift.h` 自称唯一）；拒绝载体五个结构（`JvpGraph`、`SplitGraph`、`TransposeRefusal`、`VmapGraph`、`WalkStop`），各 `*_operator.cpp` 各拼句子。
- 名字特例：`jvp.cpp:3703`（transforms:transpose）、`:3934`（:op/cast）、`rule_expand.cpp:574/634/642`（乘积判断）、`tail_loop.cpp:283`（inlined_of_ 前缀）、`split_internal.h:156`。

步骤（净删为量级估计）：1 拒绝载体合一（0.5–0.8k）；2 转置按节点种类拆开、简单节点与 jvp 共用一份节点规则（0.3–0.5k）；3 名字特例改读元数据（约 0.1k）；4 jvp 迁到 `ReinterpWalk` 并补 Loop/Bind/Func（1.5–2k，风险最大，先写设计）；5 split 与转置的循环、分支只处理一次（1–1.5k）；6 形状读取收到 `lift.h`（约 0.3k）。二阶反向 `grad(grad f)` 是沿管线三道墙，第 4 步消去前两道。1–3 已派（D-1205-029）。

## 路线一：执行语义

后端侧已基本只经 `executionPredecessorsOf`（`std/exec/graph_runtime_support.cpp:154`）取前驱；执行计划是唯一的执行关系缓存；类型转换、复制、填充、存取已是算子调用、形状分类一份（`exec/shaped_operators.cpp`）；推导式与 map/filter/fold/foreach 后端无残留。约束：`abstractions.cn.md` 第 13 节（负责人 11-22）允许各后端按目标分派，一致性靠差分测试。

剩下的：
- 语义层实现在 `std/exec/`（`exec_plan.cpp` 2347 行、`graph_runtime_support.cpp` 1503 行），头在 `kernel/include/camel/runtime/exec_plan.h`；守卫的"家"只认 kernel/runtime。归位或改守卫要定。
- 尾调用 4 份：唯一源 `exec_plan.cpp:2016–2148`；nodevm `nodevm.cpp:640` 自己按位或；fvm `compile.cpp:468–475/505` 另一种组合；C++ 生成 `function_emitter.cpp:550–566` 自推（本质不同）。
- fastvm 间接调用重写了一份帧绑定（`fastvm.cpp` 约 520–700），共用的是 `fillFrameForIndirectCall`（`graph_runtime_support.cpp:1387`）。
- `isolate` 5 份：`nodevm.cpp:1052`、`fastvm.cpp:1274`、`taskflow.cpp:3920`、`macro/eval.cpp:1038`、`gotovm.cpp:1082`。
- taskflow `buildStructuredPlan`（`taskflow.cpp:1071` 起约 500 行）重推区域结构，计划里已有 `ExecBranch`/`ExecLoop`。
- 宏求值器分派骨架（`macro/eval.cpp:1244–1365`）是第二份 nodevm，且不在差分测试里。
- 排布遍历四处重复（`graph_runtime_support.cpp:377/466/542/610`）；`fusion_group.cpp:99` 自判语句；`kernel/execute/pass.cpp:1345–1415` 遍排序又走一遍前驱。

步骤：1 单一尾调用口径（约 20 行，统一口径是价值）；2 fastvm 间接调用走共用绑定（0.1–0.15k，性能敏感）；3 `isolate_driver`（0.1–0.15k）；4 语义层归位、排布遍历合一（0.1–0.2k，守卫约降 8–10）；5 taskflow 区域结构改读计划（0.3–0.4k，风险高）；6 宏求值器并入 nodevm 骨架并进差分（0.2–0.3k）。

## 路线二：事实与派生缓存

已收：旧原子 `isPure`/`hasExternalEffect`/`kNeverFaults` 在 src 里不存在；效应摘要、节点效应、区域效应、算子效应、资源、`core.arrangeable`、`std.execPlan` 都是注册的事实种类；效应摘要与节点判定同源（`effect_walk_detail.h:102`）。`facts.h:56–61` 头注释已过时。

没收的：
- 判纯度的入口多头：`effectOf(..)==Pure` 12 处（如 `graph/txn.cpp:501`、`onnx/exporter.cpp:631/4647`、`jvp.cpp:3853`、`builder_control.cpp:496`）、`mayBeRecomputed` 9 处、直读 traits 4 处；`rewrite.cpp:86` 与 `screen.cpp:89` 同一判断写两遍。
- 故障三个答案：节点级 `nodeMayFault`（`graph.cpp:150–194`，带形状与 cast 类型对）、图级 `effect_walk_detail.h:108`（只读记录）、`facts.cpp:1339` 的 `cannotFault`。
- "是不是语句"两份：`graph.cpp:205 is_chain_statement` 与 `facts.cpp:1648 nodeIsStatement`。
- 算子级"对外/写"读法 4 处（`effect_walk_detail.h:75`、`operator_registry.cpp:104`、`operator_semantics.cpp:252`、`resource_semantics.cpp:699–752`）。
- 建图器资源走查（`builder_resources.cpp:391–1340`）与运行时 `resources.cpp`（`FootprintWalk::of` :383、`Resolver` :641–1060）重算，可合并约 700–900 行；`EffectWalkT` 与 `FootprintWalk` 两套走查并行。
- `GCUseIndex`（`graph.h:649`）与足迹缓存（`resources.cpp:222–244` 静态 map）不在事实存储里。

步骤：1 改过时注释与 README 描述；2 守卫符号表补全（`effectOf`+Pure、`mayBeRecomputed`、`traits->pure`、`->mayFault`、`is_chain_statement`），基线如实（约 27 处）；3 故障同源（0.06–0.1k）；4 纯度判定收口（0.08–0.15k）；5 走查合并（0.7–0.9k，风险最高）；6 缓存并入事实存储（依赖 5，`GCUseIndex` 热路径要量 fvm）。

## 路线三：算子定义

已有统一记录 `camel::ops::Record`（`kernel/ops/include/camel/ops/operator_record.h`，带 byCamel/byCpp 来源）；`kNeverFaults` 已不存在。

没收的：
- 三层记录：`OperatorTable::Entry`（`operator_table.h:993–1040`）与 `Record`（:368–411）重复字段，另有 `OperatorSemantics`。
- 纯度三份：`builtin.cpp:523–720` 的名字表 `kAccessFree`、`:745` 的 `registry.set`、`:766–800` 逐个手写，加资源声明。
- 故障四份：`prelude.cml` 32 处 `panic`、`builtin_semantics.cpp:195` 故障表、`kCppPanicStatementsFaulting`、`builtin.cpp` 的 `.mayFault`，加载时互相比较。
- 签名两份：`prelude.cml` 214 个 `#op` 与 `globals.cpp` 139 个登记，两边都写的至少 88 个。以 `:op/div_l` 为例：签名两处、纯度一处、故障三处、代价一处、运算六七处。
- 编译器与内核的名字分支：`builder_control.cpp:5222–5347`（行读取）、`:144/210`、`builder_diagnostics.cpp:1245/1250`、`builder_handles.cpp:130–138/183`、`builder_expr.cpp:283/287/431`、`gir/tree.cpp:36`、`kernel/core/forward.cpp:52–158`、`profile.cpp:961`、`operator_names.h:58`、`operator_table.cpp:127–130`。
- 守卫只认 `":ns/"` 形，看不到 `tensor:`、`nn:`、`graph:` 这类模块命名空间（`tensor:` 在自己目录外 170 次）；白名单漏了各后端的实现登记表。
- 后端一致性按程序比（`consistency/faults` 44 项四后端），不按算子覆盖；cpp/onnx/tiles/verify 不在内。

步骤：A 纯度并进定义、删 `kAccessFree`（约 0.25k）；B 故障合成一份（0.15–0.25k，`check-operator-panic.mjs` 可随之精简）；C 签名只留一个入口（0.5–0.8k）；D 名字特例改属性；E `Entry` 并入 `Record`（0.15–0.3k）；F 按算子生成故障一致性用例（净增）。

## 路线四：分层与内核接口

已收：kernel 引用 compile/parse/stdlib 的环为 0；模块加载已反转（`source_loader.h:39–122`）；src 里的测试遍只剩 0.2k（`std/selftest`）。

没收的：
- `check-layer-includes` 64 条、41 文件，只报告：core→kernel 32（`context.cpp:31–39` 最大头）、stdlib→tools 9（profiler）、facts→kernel 7、compile→stdlib 5（`fault_isolation.h` 放错目录）、core→ops 5、graph→kernel 4。层表把 runtime/execute/profile 并成一层，内部环看不见。
- 模块引内核私有头约 65 处（`graph/graph_view.h` 56 次），compile 与 tools 引 `core/module/entity_internal.h` 23 次等。
- 公开头 43.8k 行，含 selftest 头与 runtime 实现细节头。
- `Context` 未上移。

步骤：1 `fault_isolation.h` 搬回内核；2 降 `Context` 的向上依赖（32 条，牵动面最大，不许用改层表掩盖）；3 facts/graph/ops 小环（11 条）；4 割断 stdlib→tools；5 模块只引内核接口（图视图头转公开）；6 收缩公开头、层表拆细、改硬门槛。建议顺序 1→3→2→4→5→6。

## 编译前端（src/compile）

`class Builder` 声明 `builder.h` 4351 行，约 510 个成员函数、166 个数据成员，分在 32 个 builder 文件（共 44.8k 行），类外定义 494 处。最大的三个：`builder_control.cpp` 5486、`builder_call.cpp` 3430、`builder_when.cpp` 2626。

- 两层都报的诊断 24 个（按枚举名取交集，逐条是否同一检查未核实），如 `AmbiguousName`（`gct/builder_type.cpp:1741` / `gir/names.cpp:202`）、`DeclaredTypeMismatch`、`StaticMatchPatternCannotMatch`。
- 编译期求值三套：`GctConstantEvaluator`（`builder_when.cpp:203` 起）、建图期静态展开（`builder_static.cpp:837/1224/1507`）、字面量折叠分派（`builder_literals.cpp:74–148`，与 `builder_when.cpp:625–707` 同一张算子表）；数值内核 `literal.cpp` 共用且属本质。
- 名字解析两份：`names.cpp` 与 `gct/builder_type.cpp` 的 `lookupType`（`name_layers.h` 自认是未并上的拷贝）。
- 名字特例：算子名（`builder_when.cpp:188–199/625–707`、`builder_control.cpp:1414–1515`）、函数名（`__gen_step__`、`slice`、`__idx__`、`__rule*`、`stream::tee`、`range`）、URI（`graph:*`、`rewrite:rule_*`、`ckpt:tree_leaves`、`rulesets.vmap`）、标签名。
- 效应测量（`builder_resources.cpp`、`program.cpp:1516–1541`）在建图器里，形状上已是独立阶段。
- `Program` 在 src 出现 1321 处、`GraphId` 630 处；函数值仍绑定 `Program`（`core/rtdata/func.h:29/36/38/111` 的 `program()` 与 `rebind`，`gir/static_function.h:77–110`）。设计原则 2.3 未落地。

步骤：A 一诊断一层（1.5–3k）；B 名字解析写一次（0.3–0.8k）；C 求值器合一（1–2k，先做新旧差分）；D 名字特例查表（0.3–0.6k）；E 效应测量移出 `Builder`（Builder 少 80–100 个成员）；F `Program`/`GraphId` 退出函数值（跨层，单独立项，与模块环境表同一件事）。A–E 后约 35–40k；到 15–20k 要按阶段重写前端。

## 库

tiles 21.1k、tensor 13.8k、onnx 10.6k、rewrite 5.2k、graph 3.5k、nn 2.3k、小库 9.2k。tiles/onnx/ckpt 已是可选构建目标（`CMakeLists.txt:304–345`），`code-size.mjs` 仍计入 libraries。

- 两套优化器：`optim.cml`（Camel）与 `nn/optim.cpp` + `adam_correction*.h` + `tiles/adam_decomposition.cpp` + `tiles/src/compiler.cpp:1760–1991`。
- C++ `*Vjp` 求导规则约 756 行在库里，属冻结对照，记账错位。
- onnx 导出器自带第二执行语义（`exporter.cpp:1735–5550`，自有调用可达与尾调用判定）；两个入口各带准备流程（`Preparation::Full` 与 `passes/export.cpp`）。
- 各库各一张按字符串 URI 的算子含义表；OperatorTable 没有按 OperId 挂实现的槽。
- tiles 四处各写一遍不动点分析骨架；`host_jit.cpp` 与 `serial_execute.cpp` 是多出来的 CPU 路径。
- 测试遍在库里：`tensor/passes/index_eval.cpp` 1161、`tiles/src/region_test_pass.cpp` 594、`graph/probe.cpp` 85。
- 小重复：元素字节数、形状打印、广播、动态库加载、节点种类名表。

步骤：1 测试遍与冻结物归位、code-size 分"核心库/可选库"（约 −1.9k，零行为变化）；2 一套优化器（约 −1.3k，或按路线五隔开作对照，需负责人定）；3 onnx 单入口、复用 `fold_loop` 与 `isTailCall`、复合算子由定义图展开（−1–1.5k）；4 算子实现按 OperId 挂到定义上；5 tiles 瘦身（−0.6–1.1k）；6 小重复收口（约 −0.3k）。

## 内核（其余部分）

runtime 一块约 32k（src 26.7k + include 5.3k），最大也最该动。超出的约 53k 分三类：去重与清死码约 6–8k；按设计换实现约 10–14k；搬出内核约 12–15k（重新归类，不算删除，边界要负责人定）；仍有约 15–25k 来源未说清，候选是 core/type（约 10k）、rtdata（7k）、mm（5.6k），未核重复。

- 冻结图与草稿各写一份的同名函数 14 对：`nodeMayFault`（graph.cpp:150/329）、`is_chain_statement`（graph.cpp:205/264）、`liveNodesOf`、`portsOf`、`takesNoOrder`/`nodeTakesNoOrder`、`loopOf` 等，约 2k 可收。
- 统一读接口 `GraphView` 只覆盖一小半：用它的 82 个文件，直接用 `GCGraph` 243 个、`GraphDraft` 86 个；两个适配器 `draft_view.cpp`、`gc_graph_view.cpp` 注明随两种表示一起删。
- 重复辅助函数：`shouldTraverseStaticSlotType`（graph.cpp:539、draft_session.cpp:73 逐字相同）、`remapNodeRef`（draft_clone.cpp:28、draft_inline.cpp:174）、`typesCompatible`（graph_edges.cpp:1103）与 resources.cpp 的 `compatible`。
- 一张冻结图五套校验：`validateRuntimeGraphPayloadImpl`（graph.cpp:618–870）、`graph_edges.cpp` 的 EdgeChecker、`checkGraphCrossReferences`、`verifyDraftDelivery`（graph_build.h:252）、`validateDraftPorts`（draft_session.cpp:1728）。
- `RuntimeGraphDraftSession::runCommit`（draft_session.cpp:1785–2660）约 875 行，冲突检测、闭包收集、编码、校验、特化表携带、比较并交换都在里面。
- 整张解码再整张编码的草稿（`cloneRuntimeGraphWhole` draft_clone.cpp:467、`planDraftPayload`/`emitDraftPayload` graph.cpp:981–1300）；草稿一族约 10.6k + draft.h 1936；克隆、内联（3108 行）、外提各带节点映射；遍历一张图至少四种实现。
- `core/data`（编译期值）与 `core/rtdata` 并行；selftest 四份约 1.5k 在内核；Context 上 `adoptRuntimeProgram`、`clearRuntimeGraphs`、`releaseRuntimeGraph` 无调用者。
- 头文件约 22.8k 代码行中内联体约 9k（39%）；可挪回 .cpp 的约 3–3.5k（`number_text.h`、`token.h`、`install_layout.h`、`escape.h`、`utf8.h`、`node_operator.h`、`graph.h`、`draft.h`、`program.h`、`branch_draft.h`），热路径头（array.h、frame.h、free_list.h 等）不动。
- `Program` 全树 1321 处、`GraphId` 744 处；依赖它们的机制：函数值经表找图、提交的比较并交换与 rebase 与冲突、特化表记账、执行计划与事实以程序版本为键、规范编号。module-cache 的 README 还没接上环境表。
- `execute/pass.cpp` 3224 行一个文件做注册、执行、重试、提交接线、预算、观察、诊断。
- 零引用声明约 48 个（≤2 次出现约 200 个，启发式），估死码 2–3k；内核注释 29.6k 行里有大量"实测：……"式过程叙述。

步骤：1 清零引用声明（1–2k，链接器 `--print-gc-sections` 对照）；2 合并重复辅助函数与成对谓词，写在 `GraphView` 上（1.5–2k，依赖路线二定规则）；3 拆 `runCommit`、五套校验合成按编辑记录分档的一个入口（1.5–2.5k）；4 搬出内核不改行为（selftest、`gc_debug`、诊断消息文本、utils；重写匹配与提取约 2.5k 搬到 rewrite 要负责人定）；5 图模型迁移 `core-node-kinds`、`core-edges`、`core-brch-regions`（`core-ssa` 先落，2–3k，风险最高）；6 覆盖层草稿加 `GraphView` 唯一读面，删整图编解码、两个适配器与 `graph::Graph` 基类（5–8k，与 `core-editblocks` 同落）；7 去 `Program`/`GraphId` 改环境表（`core-no-publish`，净 2–2.5k，依赖 6）；8 头文件内联体挪回 .cpp（不减行，减编译依赖，可穿插）。1、2、4、8 可并行；5、6、7 串行，新旧表示不得长期并存。

## 后端（规模与结构）

std/cxx（冻结对照）已不计入 backends。backends 里混了三类不是"怎么跑"的东西：共用语义层 `std/exec` 4.4k（`exec_plan.cpp`、`graph_runtime_support.cpp`，头文件在内核，按 2.2 节属内核）；打印与导出约 7.3k（`cml` 4.1k、`gir` 3.0k、`tns` 0.2k）；`builtin/operators/derivative.cpp` 约 0.6k（C++ VJP 规则表，属冻结对照）。本质的"怎么跑"合计约 40k：fvm 解释器核约 5.8k、x64 JIT 约 8.7k、nvm 1.0k、prl 4.8k、cpp 生成器约 6.1k + 独立运行时头 4.4k、宏求值 1.6k、builtin 内核函数 8.9k。

- JIT 死代码约 440 行：`trampoline.cpp:208–646` 的 `trampolineFunc/Tail/Oper/Cast/Bytecode`、`prepareDirectJit*`、`finishDirectJitCall*`，`backend.h:49–53` 配置字段无读者（`trampolineFunc/Tail` 是否被间接调用未完全核实）。
- JIT 慢路径 `jitHelperBytecode`（trampoline.cpp:772–928）再写一遍 CAST/COPY/LEN/ACCS/CONSTRUCT 等字节码语义。
- README 第 1 节"fastvm 两个分派循环"已过时：现在只有 gotovm 一个分派循环。
- 图打印器 6 份（`std::cml`、`std::jgir` 三种形态、`std::dot`、`std::tns`、调试器 `debug_json`、prl `tfdump`），dot/tns/展示 JSON 无共用遍历骨架；字节码类转储 4 份。
- 后端内 URI 键表 5 张（globals、builtin、builtin_semantics、`fvm/inline_operators_registry`、`cpp/operator_rules`），属路线三。
- `standalone/case_tables.h` 与 `str/case_tables.cpp` 由同一脚本生成两份。

步骤：1 删 JIT 死代码、慢路径语义与 gotovm 共用内联函数（0.5–0.7k）；2 纠口径与文档（`std/exec` 归内核语义层、`derivative.cpp` 归冻结对照、打印导出另列一行，backends 约 −12k 到约 41.5k；必须在文档写清为什么不是后端，不是改数字过关；负责人定）；3 `exec_plan.cpp` 与 `graph_runtime_support` 物理迁入内核（与路线一第 4 步同一件）；4 `fastvm.cpp` 拆出 JIT 生命周期与调用（只降单文件规模）；5 图打印器共用遍历骨架（0.5–1k，golden 输出逐字节不变）；6 standalone 头与解释器共用生成物。

## 核心层八件（internal/work/core-*，全部搁置）

`core-brch-regions`（JOIN 并入 BRCH，臂一律是区域）、`core-edges`（三种边、删控制边、端口按组）、`core-editblocks`（改图只有 view/edit 块）、`core-no-publish`（语义层没有程序对象）、`core-node-kinds`（FILL/ACCS 并入 OPER、BIND、DREF 移出图模型）、`core-split-arms`、`core-ssa`、`core-transforms`（求导与程序变换做成 reinterp 之上的库）。与上面各路线大面积重叠：`core-transforms` 即变换骨架第 4 步，`core-no-publish` 即 `Program` 退场与环境表，`core-edges` 即路线一的边种类。远端有八条旧的 `dm/core-*` 枝，落后 integration 1700–2200 笔，复用与否要逐条判。

## 遗留问题

- 非 done 的 C 卡约 460：工具与测试设施约 160（11-24 前约 110 多为过程记录）、CC 读数记账约 40、执行语义约 75、算子定义约 45、变换骨架约 35、前端约 30、两套实现约 29、事实约 20、分层约 16、其他约 50（关键词粗分，有重叠）。
- 有硬证据已过时的约 20 张（如 C-1123-56/C-1124-191/239 Range 缺 map/filter、C-1123-64、C-1124-429/431、C-1124-208/211/212、脚本已删的 C-1124-40/131/314/348）；按时间与性质估计可关约 250 张，关前逐张核卡里点名的代码。
- 最要紧的：C-1202-29（prl 裸 `::Array` 跨安全点）、C-1202-31（each 降级的 LOOP 在 prl 上提前释放 Ref 盒）、C-1204-106（Ref 当 var 形参释放点错）、C-1123-24（var 槽野指针）、C-1202-17（`fvm_in_program` Release SIGSEGV）、C-1201-07（macOS `fork_counts` SIGSEGV）、C-1124-56（nvm 图空间 1MB 段错误）、C-1204-42/95（inline 后 GATE 跨区域）、C-1204-56/63、C-1204-90、C-1204-103（变换后故障无源码位置）、C-1124-171/217/218/219（`operTarget` 只判 Oper）、C-1203-1（`Cell<T>` 与 SSA 裁定冲突）、C-1123-19/20（提交闸门不看遍新建的图）、C-1204-123、C-1202-30、C-1202-71/76、C-1124-353/355/401、C-1204-78/79、C-1202-43。
- 红：23 条（晋级 131–133 一致，分 9 组）、尖上另 62 条（多为 prl 超时与 selfchecks）、晋级 134 新增 35 条（7 条计时）。

## 0.3.0 规划草案（待负责人定）

八条主线：1 核心层按设计换实现（八件 core-* + `Program`/`GraphId` 退场与环境表）；2 一件事一套（路线一至三）；3 变换骨架；4 编译前端（先去重，再定是否按阶段重写）；5 分层与头文件；6 库；7 遗留清零；8 守护（扩到能数真违例、基线如实，最后改硬门槛）。

节奏六周：第 1 周清账与低风险（关过时卡、修五个崩溃、守护如实、各线零行为变化的第一步、判旧 dm/core-* 枝）；第 2–3 周中等步骤与核心层前半（节点种类、三种边、JOIN 并入 BRCH、变换第 4 步先设计、算子定义归一、求值器合一、库的优化器与 onnx）；第 4–5 周大步骤（`Program` 退场、建图器走查合并、taskflow 读计划、`Context` 下沉、SSA、按臂拆图、view/edit 块）；第 6 周零红、守护硬门槛、全层读一次，负责人切 0.3.0。

待负责人定：前端按阶段重写进不进 0.3.0；时间到 1 月中还是 1 月底；两套实现（C++ 求导引擎、C++ 优化遍、`nn/optim`）这次做集中对照后删；约 250 张过时卡由协调者逐张核后批量关；巡检改每天早晚两次。
