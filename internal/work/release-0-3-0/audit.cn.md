> 本页并入旧页 `audit-structure.cn.md`、`audit-principles.cn.md`（旧名保留，供检索）。

**原文页与行数**：`work/release-0-3-0/audit-structure.cn.md`（165 行，其中正文 164 行） + `work/release-0-3-0/audit-principles.cn.md`（114 行，其中正文 113 行） = 279 行；本页 291 行 = 各旧页正文照搬 277 行 + 结构 14 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 0.3.0 盘点：两轮只读审查

## 0.3.0 架构盘点（第一轮：结构与遗留） —— 旧页 `work/release-0-3-0/audit-structure.cn.md`（165 行，下文原文照搬）
两轮只读盘点的第一轮：结构与遗留，结论是 0.3.0 规划的输入。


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

## 0.3.0 盘点第二轮：设计原则、实现对原则、测试、文档 —— 旧页 `work/release-0-3-0/audit-principles.cn.md`（114 行，下文原文照搬）
第二轮承第一轮：原则是否自洽、实现是否遵循原则、测试是否都有意义、文档是否与原则对得上。


第一轮（结构与遗留）见 `audit-structure.cn.md`。本轮四个方面：设计原则是否自洽、是否最终且精炼；实现是否遵循原则；测试集里意义不大的项；文档与原则对不上的地方。全部为只读审查（不构建、不跑测试），尖为 integration 6189227241；"原则"指 `docs/design-principles.cn.md`，下文"P:行号"即它的行号。

## 一、设计原则文档本身

**它已经变成日志。** 正文 130 处日期、103 行带署名，夹着车道名与任务编号（5.4 L432）、提交号（9.11 L756）、读数与路径（9.6 L704）、变更史（3.1 L117–118），违反它自己 L36 的"不写裁定日期、不记录已删掉的东西"。日志 `design-principles-log.cn.md` 停在 11-26，正文 11-27 至 12-05 的 21 条裁定在日志里没有条目；日志里 `std::default`（已是 `std::run`）、"模块顶层 `var` 是资源"（已被 3.5 推翻）没有标取代。

**自相矛盾（需裁定的列在第五节，其余是清理）：**
- 2.2 L84 说对外节点"九种"，`EACH` 已是节点（L66、3.6），实为十种；architecture 与 graph-model 跟着写九种。
- 3.5 L201 说梯度经过 `Ref` 读写"直接拒绝"，9.9 L732 说函数内部自己的 `Ref` 可求导、只拒外部也持有的；L740 还引用已取消的"读可微 `var` 即拒绝"。以 L732 为准。
- 7.1 L570 的"各后端各设备逐位相同"要加"不含超越函数"（同节 L573 只承诺 ulp 上界）。
- 10.5 L820/L822（值在分代追踪 GC 堆上）已被 L823（不可变值靠计数回收）取代。
- 5.5 L461–462（可变元数"暂不做"、按结构展开的泛型"另行讨论"）已过时，L464、5.6 L488 已规定 `...ts`、参数包、`static for`。
- 5.6 L479 说新原语"数量固定"列四个，L487 与 9.3 又加六个。
- 4.4 L351 定返回类型"一律 `=> 类型`"，P 自己的示例（L342、L359、L442、L448）、教程 03:57、stdlib-conventions、reference/camel-for-ai 仍写 `): T`。
- 3.9 L284 保留"无返回类型的 `main` 以错误值结尾"特例，9.8 L722 说 `main` 没有特例。
- 3.3 标题"资源分内部与外部"与正文"不再有内部资源"相反。
- 9.1 L659 说编译期要求值的"只有类型函数、`when`、静态循环界"，字面量精确计算、默认值、维度折叠也在编译期求值。
- 4.2 L334 把推导式定为 `filter` 加 `map`，与 L66、L222、L224（推导式是 `EACH` 的糖，`map`/`filter` 是推导式）方向相反；英文版 L337 与 `diagnostics.md:2962` 跟着旧说法。

**冗余：** "效应不静默消失 / 可故障计算交给 GATE"在 3.1、3.3、3.4、9.7、14.1 各一遍；"算子一条记录两个入口"四处；"图是值、原地更新"五处；字面量取类型、空数组 `[]`、泛型函数可传给泛型函数、lambda 写法、规则集显式交给遍、设置不放环境变量、跨卡求和顺序、`#gpu` 与 `--devices` 各两三处。P 里 3.3 并发段、9.12 整段、3.3 L171 分别抄了 concurrency、graph-editing、effects 的设计文档。第 14 节第 1、5、6、7、8、11 条逐字复述正文，第 2 条记录已退役的 `wait`、`sync func`，第 10 条是过程规则。

**不是最终版：** "暂定""暂不""将来""第一期""先出设计说明"散在 4.3、3.8、3.9、5.5、10.1、10.5。第 15 节里 L956（`typeof`）、L957（类型函数求值失败）、L958（自标已裁）、L960–966（重复两遍且 3.6 L232 已定）、L967（是实现描述）已决定或不是原则问题；真未决的只有 L955 类型运算与 L970 流水线写进源码。

**不是原则的内容：** 具体数字与路径（2.4 L98–99、3.9 L287、8 L644、10.3 L796–797、10.5 L822、9.10 L748、3.6 L218、9.6 L704）、现状段（5.4 L432）、缺陷清单（10.6 L829）、实现细节（7.4 L610）、ECOOP 审稿反例出处（3.3 L152/L162、9.5 L694、9.7 L710、10.5 L814）。

**例外成串：** 3.5 L204 闭包提到的 `var` 不得再赋值，后跟四五层例外；3.1 L116–120 四类"用到"例外；3.4 L182"可自由安排"多层括号；9.5–9.7"对遍不做限制"后列三个例外又要求保持含义；7.3 两项默认放宽、四项收紧再叠 `#strict`、`safe_fp`。

**中英不一致：** 10.3 英文版仍是旧说法（缓存未实现、默认关、命中不重放警告、一模块一张以它为根的图），缺"编译单位是模块"；3.6 缺 `each`、`find`/`race`；3.3 缺"竞争只出现在程序声明处"；9.9 缺分支残差用和类型、树形递归不求导；5.2 缺"效应限定是子类型关系"；2.1 缺 `find`/`race` 一行；7.2 多一条旧名 `unordered_reduce`；第 15 节英文版已删重复项，中文版没删。

## 二、实现对原则

约 280 条可检验的规则里，核到代码行的约 190 条：遵循约 115 条，部分遵循约 34 条，违背或无实现约 29 条，其余未核实。骨架落实得扎实：十种节点与三种边、区域出口 GATE 承载写效应、`var` 是 SSA 且交回写到调用方自己的名字或路径、闭包捕获值、顶层 `var` 与同根 `var` 实参等诊断、字面量精确算术、无隐式数值转换、紧贴规则与优先级、IEEE `maximum`/`minimum`、矩阵乘规范算法、规则是 `Rule` 值、`view`/`edit` 块与句柄不出块。

**违背或无实现（按影响排）：**

| 原则 | 规则 | 实现 | 位置 |
|---|---|---|---|
| 2.3 | 不保留 `Program`、`GraphId`，函数值是图加捕获值加环境表 | 函数值是 `(Program*, GraphId, 闭包)`，相等按 `graphId_`；`GraphId` 约 700 处 | `core/rtdata/func.h:25–66`、`runtime/program.h:39/87/260–320`、`graph_id.h` |
| 3.9 | 故障沿依赖传播，不依赖故障的计算（含外部访问）照常执行 | 运行时故障是 C++ 异常，立即展开终止 | `nodevm.cpp:882–909` |
| 3.3、3.6 | `each` 声明不定先后，每次访问原子；竞争只在程序声明处 | 轮次写资源就悄悄降成有序 `LOOP`；提交检查一律拒绝 `EACH` 体里的写 | `builder_control.cpp:2740–2795`、`resources.cpp:2771–2800` |
| 3.1 | `println` 交回 `void`，观察走 `debug::print` | 仍交回第一个实参；无 `debug` 命名空间 | `prelude.cml:844–861` |
| 3.5 | 模块顶层不能有外部写 | 顶层初始化器在 `main` 前执行并输出 | `test/cases/compile/module_root/geometry.cml:9–14` |
| 9.3、9.11 | 规则集显式交给遍：`std::opt` 的 `rules: Rule[]` | `std::opt` 没有 `rules` 参数 | `std.cml:194–216` |
| 9.1 | 是遍还是算子由算子表答，不看类型形状 | 解析层按类型形状加 `when is_function` 认遍 | `src/parse/src/pass_declarations.cpp:87–168` |
| 9.2 | 流水线由用户显式组合 | `std::opt` 前自动插 `std::defunctionalize` | `pass.cpp:2583–2636` |
| 9.3 | 只属于一个遍的设置不是全局选项；设置不放环境变量 | `--max-macro-depth/rounds` 是全局选项；`CAMEL_ERROR_FORMAT`、`CAMEL_STARTUP_PROFILE`、`CAMEL_TIME_PHASES`、`CAMEL_PYTHON_*` 经包装读环境，台账抓不到 | `config.cpp:485/780`、`phase_timer.cpp:219`、`python/embed.h:279–303` |
| 9.9 | 求导是库 | `from autodiff` 的 `grad`/`with_grad` 仍是 5617 行 C++ 引擎；422 个文件导入它 | `autodiff/operators.cpp:205–225` |
| 9.1 | 遍只看图，不调解析器或编译器 | 重写与变换 include 编译层的规则模板与草稿构建器 | `rewrite/module.cpp:28`、`transforms/*` |
| 3.4 | "可自由安排"是一个谓词，处处同用 | 三套：`is_chain_statement` 把所有 CALL/FUNC 当语句、事实层对调用不回答、建图器自走被调体 | `graph.cpp:209–213`、`arrangeable.h`、`builder_diagnostics.cpp:198–262` |
| 3.6 | 名字说结果不说调度，没有 `unordered_` 一类 | `para.cml` 有 `unordered_foreach`、`unordered_reduce` | `stdlib/para.cml:7–40` |
| 3.6 | `find`/`any`/`all`/`first_of` 用 `find for`、`race for` 写 | 用有序 `loop … while`；无 `first_of` | `array.cml:100–136` |
| 3.6 | 并行粒度：有空闲线程才交出去，一条规则 | 仍有静态轻重判断与自递归特例、深度上限 | `prl/taskflow.h:618–640`（prl-element-grain 在做） |
| 3.3 | 算子纯度在签名里声明 | 156 处 `/// @pure` 注释，签名写 `pure` 的 2 处，纯度来自 C++ 注册表 | `bytes.cml:15–33`、`scripts/stdlib-reference.mjs:919` |
| 7.1、7.3 | 浮点按 IEEE；数组与标量同一规则 | 标量浮点 `x/0.0` 报 `DivisionByZero`，张量按 IEEE 得 inf/NaN | `ops.cpp:616–658`、`op-semantics README:129` |
| 5.1 | 整数加减乘回绕 | 直接写 C++ `+`，有符号溢出是未定义行为，全仓无 `-fwrapv` | `ops.cpp:523–527`、`gotovm.cpp:1095` |
| 4.2 | 重载 `===` 即得到 `!==` | `===` 被列为不可重载 | `operator_names.cpp:125–131` |
| 6.2、13.4 | 命名空间块上可贴标签 | `#gpu namespace N {…}` 无语法入口 | `parser.cpp:758–770` |
| 7.5 | 不设模块级默认许可 | 标签位置 `Module` 仍在，把许可标签传给模块里每个函数（无语法入口，是残留） | `tags.h:76`、`builder_tags.cpp:740–890` |
| 5.4 | `range(a,b,s)` 也是 `Range`；示例 `u8[h,w,3]` | `range` 返回 `int[]`；`u8`/`i8`/`i16`/`u32` 不是类型 | `prelude.cml:1066`、`base.h:56–106` |
| 10.3 | 编译单位是模块，`.cmc` 缓存默认开 | 无实现；`--no-cache` 只解析不被读 | `config.cpp:883` |
| 10.5 | `camel check-module` | 无实现 | `config.cpp:1027–1048` |
| 13.4、13.6 | `#shard`、`net`/`http`/`Frame`/`schema` | 无实现（长期方向，只记账） | — |

**库函数不合第 11 节约定（被处理的值是普通参数，其余进 `with`）：** `reduce(xs, op, unit)` 与同族 `fold<f, initial>` 不一致；`save_npy(t, path)`、`plot(data, filename)`、`save_params(params, dir)` 的写出位置；`state::update(r, f)`、`stream::unfold(state, step)` 的函数参数；`tree_reduce(t, init)`、`tree_paths(t, here)`；`hot::executed(profile, graph_name)`。另：`std.cml:445–461` 有合并残片，末行注释停在半句。

**把违背原则的行为钉成期望的用例：** `compile/any_typing/placeholders.cml:8`（`println(41) + 1`）；`higher_order_clause::map.effectful_callback`（若裁定 `map` 要求纯则冲突）；`consistency/comprehension` 的 `each_effect_joins`（`each` 写资源按序输出）；`module_root::root.values*`（顶层初始化器打印）；`opt/defun::defun.fixed_before_opt`（隐式插遍）；`diag_options::info.invalid_format`（从环境变量读诊断格式）；`linear/faults` 的 `float_divide_by_zero_hot`（标量浮点除零是故障）；`opt/fault_preservation` 的 `dce_chained_division.*`（与 9.6 的例子相反）。

## 三、测试集

574 份计划、8052 项（按后端展开约 10159 次运行）、5009 个用例文件。写得认真，`desc` 都讲原因，几乎没有测已删功能的残渣；问题在体量。

- 高价值约 4500–5000 项（55–60%）：核心语义、有输出断言、常带跨后端一致。
- 可删或合并约 1000–1300 项：按后端手写展开 1084 项（名字以 `.nvm/.fvm/.jit/.prl` 结尾，未用 `backends` 字段，合并后约省 650 项）；同用例同参数重复 197 组多出 220 项；`linear/fvm_nvm_diff` 102 项是纯重跑；除零与越界在 `linear/faults`、`consistency/faults`、`faults_optimized`、`stdlib_faults` 四处各一套；`probe/` 25 份计划约 120 项是草稿；`opt/screens` 128 项是同一件事换程序。
- 应改成验语义约 900–1300 项：`--trace` 输出 131 项（`compile/transforms` 63）；图内部结构的 verify_script 约 190 项；整段文本 `out === '…'` 的 verify_script 731 项（就是 `expect_stdout_exact`）；报错句子逐字约 600–830 项；含内部名字约 515 项。
- 断言过弱：只验退出码 274 项（`opt/screens` 128 有意义，`modules/std` 18 项只 `println` 不断言）；极短子串 135 项。
- known_fail 21 项（`transforms/compositions` 7、`transforms/nested` 7 的理由是"墙已移动三次、不再跟踪"）；`skip_unless` 436 项是环境门槛；`stress/` 7 份约 180 项暂停不自动跑。
- 失效路径 13 项（`tools/oprecord`、`tools/facts` 已搬；`stress/gpu/tiles_regions` 9 项多一层 `../`）；`diag_options` 三项 desc 仍写 `--explain`。
- 测仓库流程而非语言约 160 项（合并工具、钩子、oversight、camel_remote、晋级记录、令牌）；一次性遗留：`autodiff_migration_ledger`、`camel_remote_entry`、`build_waiters`、`build_stamp`、`plan_refs*` 与 `selfchecks.entry_without_case` 重复。

精简步骤：1 手写后端展开合并成 `backends=[…]` 加 `backends_agree`（约 −650 项，运行次数不变）；2 删纯重复、`fvm_nvm_diff`（先确认 `linear/*` 都带 `backends_agree`）、并 faults 四套、清 `probe/`（约 −450 项）；3 `--trace`、图结构、整段文本改验语义，报错只留诊断名加行列（项数不变，减少重录）；4 `opt/screens` 收成一个扫描项、`cli_removed_options` 表驱动、流程测试移出语言测试集、`modules/std` 补断言（约 −300 项）；5 修失效路径与过时 desc，known_fail 设期限。

## 四、文档对原则

`docs/language` 与 effects、repetition、graph-editing、concurrency、module-cache、generic-values、cli、program-transforms 的 README 与原则基本一致。偏差集中在 10 月起草的大稿与零散旧写法：

- 过时大稿：`graph-model/README.cn.md`（1911 行，第 1 节自标过时，仍写 `GraphId`、FILL/ACCS/JOIN 卡片与目标集并列）；`graph-store` 第 9 节与 `op-semantics` 事实印记（:826–914）以 `GraphId`、`Program` 为身份；`plan-layering:54` 同；`effects/edges:60–63`、`liveness-fills:128` 仍以 JOIN 配 BRCH；`op-semantics` 的 `@numeric(...)` 与 `#[…]` 自相矛盾、`unordered_reduce`；`effects/analysis:106` 的 `para::unordered_map`；`rewrite/README`（v1）应归档；`arrays-memory:65/177` 仍提"变量单元"；`generic-structure/README` 自称历史稿但被 P:464 当规范链接。
- 各 plan 文件约 8500 行（effects、io-concurrency、gpu、arrays-memory、graph-store、rewrite），基线是 10-21/22，含 `: unit`、`sync func`、`wait`，应移到 internal/archive；gpu/perf-report、testing/ratio-gate-experiment、program-transforms 下三份读数文档归档。
- `docs/handover/` 七个空目录（含 `probe-refcell`）；`roadmap.cn.md` 留着已过的排期、已结束整节、`Program` 的 `pin/unpin`、已完成清单；`internal/ROADMAP.md` 与它重复。
- 教程与 README：`tutorial/03:57` 写 `func square(x: int): int`；`tutorial/10:287` 写 `: unit`；`tutorial.cn.md`（旧 16 章，1086 行）与新教程并存且不一致，含退役的 `sync` 修饰符、默认节点虚拟机（实为 `std::run` 即 fvm）、旧 lambda 写法；README.md:90 与 docs/README.cn.md:90 写"run on the node VM"；`language/07_statements.md:130` 仍说 `sync` 是函数修饰符；`language/06_expressions.md:461/484` 提"可变单元格"；`language/09_rules_and_facts.md:128/390` 标"尚未实现"；`tutorial/17` 把 `std::opt rules=[...]` 写成可用。
- 设计文档的"待定"其实已定：graph-model §9 Q1/Q6/Q7/Q11、rewrite/README §6 十六项、generic-values §4 第 2 项、repetition:178 空标题、program-transforms:192"规则集作为值仍待定"。

## 五、需要负责人裁定的冲突

| # | 冲突 | 推荐 |
|---|---|---|
| 1 | **已裁（12-05 同意推荐）** 泛型实例归谁、顶层根几个：2.1 L77、10.1 L777（归声明模块、全程序一张 `__root__`）对 10.3 L795、3.5 L207、module-cache:18（归请求它的单位、各单位一段顶层） | 以 10.3 为准：实例归请求它的单位，键为模板加类型实参，装载时合并 |
| 2 | **已裁（12-05：`map`/`filter` 用 `each` 写，不要求纯，乱序由 `atomic` 保护）** `map`/`filter` 是否要求元素函数纯（3.6 L218 要求；同节又说 `map` 即推导式、冲突降成有序 `LOOP`；实现不要求，用例钉住带效应的 `map` 合法） | 不要求纯；推导式遇冲突降成有序 `LOOP`。显式写的 `each for` 则按声明不定先后（见第二节，实现要跟上） |
| 3 | **已裁（12-05：开放区间是值，下标按类型、不是特例）** 开放区间 `a..` 是否存在（4.2 L338 无；5.4 L431–432 `Range.stop: int?` 有） | 不存在，`Range.stop` 改必填，先核有无用到空终点 |
| 4 | **已裁（12-05：显式声明的不确定性除外）** 红线 4"冲突节点间有先后、结果确定"与 `each`/`race`/`first_of` | 红线 4 加"程序显式声明的不确定性除外" |
| 5 | **已裁（12-05：`reduce`/`scan` 用 `loop` 套 `each` 写；后端不改分组，改分组要 `reassociate`）** `reduce` 树固定故逐位相同（3.6 L229）与 `reassociate` 默认允许（7.3） | 保留默认允许，3.6 改为不授予 `reassociate`（如 `#strict`）时逐位相同 |
| 6 | **已裁（12-05：允许精化，点名的才必定执行）** 优化能否少出故障：3.4 L182/L190（同步块里可能故障的计算留在原位）对 9.6 L702 例子与 9.7"精化"；用例 `fault_preservation` 钉"不得删" | 允许精化：不多出故障、不改结果，少出故障允许；定义一处，3.4 与用例随之改 |
| 7 | **已裁（12-05：不是语义，是性能承诺）** 原地更新是保证还是优化（10.5 L822 对 9.1 L658、11.3 L861） | 语义永远是新值；原值此后不再被用到时实现保证原地不复制，否则复制——是性能保证，不是语义 |
| 8 | **已裁（12-05：删去，闭包捕获值）** 3.5 L204 闭包提到的 `var` 创建后不得再赋值（后跟多层例外） | 删除：闭包捕获值，之后再赋值不影响闭包 |
| 9 | **已裁（12-05：浮点一律 IEEE，整数除零仍是故障）** 标量浮点除零：7.1/7.3（IEEE、数组与标量同一规则）对实现与 op-semantics:129（标量报故障） | 按原则：浮点一律 IEEE（得 inf/NaN），整数除零仍是故障 |
| 10 | **已裁（12-05：改含义或输出的不放，已安装物的位置可以）** 设置能否放环境变量：9.3"不放"与同节允许的模块搜索路径 `CAMEL_PACKAGES` | 规则写成：改变程序含义的设置不进环境变量；已安装物的位置（包搜索路径）可以 |
| 11 | **已裁（12-05：导出的非泛型函数必须写，其余可省）** 普通函数能否省略返回类型（P:460 必须写，language/07:129 可省） | 以 P 为准，必须写；语言参考改 |
| 12 | **已裁（12-05：补进 6.6）** `#requires` 是否标准标签（`rules.cml:142` 在用，6.6 没有） | 补进 6.6 |
| 13 | P:36"不写日期"的适用范围 | 适用于原则、语言参考、现行设计文档与代码诊断；日期只进日志、internal 与归档 |
| 14 | 第 14 节"容易出现的误读" | 整节删，过程规则移到 AGENTS.md |
| 15 | 英文版 | 中文版清理后整篇重译，不再打补丁 |

不需要裁定、由决策者直接改的：第一节的清理项（日期与来历移日志并补齐断档、冗余合并、过时删除、示例改 `=>`、九种改十种、第 15 节删已决项）；第四节的文档归档与改写；第三节的测试精简；第二节的违背作为 0.3.0"原则欠账"主线逐项排进施工。

