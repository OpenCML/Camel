# 仍有两份实现的概念（前十）与 12-22 后三处增行归因

> 只读审计，卡 C-1216-737。工作树 `D:\Projects\Camel-wt\prl-each`，枝 `docsgen/C-1216-737-duplicate-concepts`；读数树尖为 `e9e634a7bcc028b8e6decef5aab2d2595ce811ad`（2026-12-25 13:24 +0800）。   
> 只读：不改 `src`、不改 `internal/work`、不构建、不跑测试。本文中的行号都指这个树尖；树再前进后会漂移，按符号名和 `git grep` 复核。   
> 三处增行的区间取 `9b22bde452..e9e634a7bc`；`9b22bde452` 是 2026-12-21 23:55 的提交，故覆盖 12-22 00:00 之后的全部提交。净增 = 加 − 删，取 `git diff --numstat`。

## 0. 结论摘要

- 仍能指出“同一件事有两份当前实现”的概念，按影响面排了十条（§1）。最重的三条是：**函数值自报所属 Program**、**编译期效应/资源走查**、**泛型调用自己选路**。三者的共同点是新路已经落了，旧路还在，而且调用点不少。
- 三处增行不是一句“旧路没删”能解释的：`typecheck` 的增量主要是把判断搬进检查器、并删掉了旧的 operator 选路和 scratch 推断；`gir` 的增量一半是检查器记录和功能，另一半是效应走查和 C-482 第二刀；`kernel/runtime` 的增量约 43% 来自 C-198 的函数值基座，但 `Function::program()` 仍有 **59 处、19 个文件**在用。
- 旧路确实没删的增量，集中在：C-198 的 `Function::program()`（第 1 条）、C-572 的 `EffectAnalysis`（第 2 条）、C-624/C-619 的泛型与两处 fallback（第 3、6、7 条）、C-554 的构建期调用回退（第 8 条）、C-731 的根 static refs 与 `runGraphs`（第 4、5 条）。其余多数卡是新增功能、记录或用例，不是保留第二份实现。
- 本次量到三处净增为 **+4,195 / +4,135 / +3,592**（typecheck / gir / runtime），不是 +4.2k / +3.1k / +3.4k；gir 的差额大部分可由 C-482 第二刀（+785）和 C-557（+528）解释，详见 §2。`src` 整体净增 **+24,043**，三处占 **11,922**（49.6%）。

## 1. 仍有两份实现的概念（前十）

排序口径：**影响面 = 依赖要删那份的文件/调用点数，加上语义后果**（选错函数体、看错图集、缓存失效比单纯重复更重）。行号是树尖行号；第一列是排序，第二列是概念。每个条目下“留/删/依赖/后果”四行对应卡面要求的四项。

| # | 概念 | 留 | 删 | 依赖要删那份的量 |
|---:|---|---|---|---:|
| 1 | 函数值属于哪个程序与表 | `Function::envTable()` + `EnvTable::lookup` | `Function::program()` / `GraphFunctionTarget::program` | 59 处 / 19 文件 |
| 2 | 效应/资源走查与足迹 | 运行时 `FootprintWalk`、`Resolver` 与 facts 存储 | 编译期 `Builder::EffectAnalysis` | 约 10 文件；`footprintOf` 19 处 |
| 3 | 泛型调用选路 | 检查器 `resolveOverload` + 解析记录 | GIR `chooseGenericOverload` / `genericCandidateBinds` / `resolveGenericCall` | 4 文件；5 个选路入口 |
| 4 | 程序实际运行哪些图 | `Program::reachableFrom` + `collectReachableGraphs` | `graph_walk.h` 的 `forEachRunTarget` / `runGraphs` | 8 文件 / 9 个调用点 |
| 5 | 模块根的 static refs 由谁填 | 运行时提交的 live static slots | 编译器把全程序 static refs 填进模块根 | 8 个图集读者；2 个 false 开关用户 |
| 6 | 选中后的参数/默认值/字面量适配 | 检查器的 selected signature / binding plan | GIR 的 `resolveDependentSignature` 等四套 | 4 文件；约 10 个调用点 |
| 7 | 分组调用没有记录时的 builder fallback | 检查器解析记录 | `resolveUnrecordedGroupedCall` | 2 个调用点 + 1 个实现文件 |
| 8 | 构建期调用求值 | `const_eval_call.cpp#evaluateCall` + `ConstantEvaluator` | `builder_when.cpp#evaluateCallAtBuildTime` 与 `EvalView::callFallback` | 1 文件；5 个入口 |
| 9 | 资源足迹缓存与 facts 存储 | facts 的 `core.resources` 一处分 | `resources.cpp#FootprintCache` / `cachedFootprint` | 2 文件；7 处缓存消费者 |
| 10 | cml 源码打印的效应判定 | facts 的 `core.effects` / `core.nodeEffects` | `cml.cpp#isEffectful` / `isPureOper` | 1 文件（打印器） |

### 1.1 函数值属于哪个程序与表

- **留**：`Function::envTable()`（`src/kernel/include/camel/core/rtdata/func.h:123`）、`EnvTable::lookup`（`src/kernel/runtime/env_table.cpp:141`）、`reachable.cpp#tableReachedByGraph`（`src/kernel/runtime/reachable.cpp:100`）与 `calleeOf`（`:336`）。新的形状是 graph + env table。
- **删**：`Function::program()`（`func.h:118`）与 `GraphFunctionTarget::program`（`func.h:38`）。旧形状让每个函数值自己报一个 Program，再由它去找图/表。
- **依赖要删那份**：`->program()` 在 `src` 下 **59 处、19 个文件**；调用最多的是 `src/stdlib/rewrite/module.cpp`（16）、`src/stdlib/std/nvm/nodevm.cpp`（7）、`src/kernel/execute/pass.cpp`（6）、`src/stdlib/std/fvm/fastvm.cpp`（5）、`src/stdlib/std/exec/graph_runtime_support.*`（4）、`src/compile/src/gir/graph_encode.cpp`（3）。其余散在 `draft_session.cpp`、autodiff、jit、onnx、tiles、transforms、graph handle/txn/facts。另见 `func.h:127` 的 `envTable()` 目前只有 20 处使用，新旧两套并存。
- **后果**：C-198 的 S5/S6 收口点。它决定函数值、闭包、重写器和三个执行后端按哪个表解析名字；只要两个字段还能分别给出答案，程序移动、冻结和 closure 复制就可能看到一个值属于两个程序。影响面最大，且旧路不是一处适配，已渗入 19 个文件。

### 1.2 效应/资源走查与足迹

- **留**：运行时 `src/kernel/runtime/resources.cpp` 的 `FootprintWalk`（`:575`）、`GraphFootprint FootprintWalk::of`（`:705`）、`Resolver::fromSignature`（`:1341`），以及 `src/kernel/runtime/effects.cpp#effectStandingOf`（`:118`）所读的 facts（`core.effects`、`core.nodeEffects`、`core.regionEffects`、`core.resources`）。C-572 卡面写的是“旧路真删”，保留边是运行时/facts 这一侧。
- **删**：`src/compile/src/gir/effect_analysis.cpp` 里的 `Builder::EffectAnalysis`（声明在 `src/compile/src/gir/builder.h:5343`）：`reachOfFunc`（`effect_analysis.cpp:1225`）、`footprintOf`（`:1563`）、`settleInferredResources`（`:2005`）、`buildCallGraph`（`:2148`）。C-572 的段二删 4–9，段三删 `footprintOf` / `settleInferredResources` / `buildCallGraph` 与 R3 桥。
- **依赖要删那份**：`footprintOf(` 在 GIR 有 19 处、涉及 `builder_diagnostics.cpp`、`builder_resources.cpp`、`builder.cpp`、`builder.h`、`effect_analysis.cpp`；`isEffectNode(` 13 处、4 个文件；`callIsChainStatement(` 7 处（`builder_call.cpp`、`builder_static_expand.cpp`、`builder.h`、`effect_analysis.cpp`）；`writesForRegionOf(` 6 处（`builder_diagnostics.cpp` 等）；`settleEffects` / `settleInferredResources` 由 `src/compile/src/gir/program.cpp:2703` 触发；`resource_owner.cpp` 还通过 `cachedFootprint` 接进编译侧适配。
- **后果**：编译期对资源足迹、效应顺序、未用检查和诊断的答案，与运行时句柄、重写器和调度读到的 facts 可以不同。C-572 段一已落（四类视图输入），但段二/段三未落，所以旧走查还在；C-359 的 +438 gir 中相当部分是在继续扩展这条编译期走查，C-572 自己也新增了 +327 gir / +243 runtime。C-569 只把“函数调用实参”那一小段改成共用，不是整条走查收口。影响面仅次于第 1 条。

### 1.3 泛型调用选路

- **留**：检查器 `src/compile/src/typecheck/overload_resolver.cpp#resolveOverload`（`:2802`）和它留下的解析记录（selected template、绑定结果）；类型检查器是选路的唯一答案。
- **删**：`src/compile/src/gir/builder_generics.cpp` 里的 `chooseGenericOverload`（`:2153`）、`genericCandidateBinds`（`:1884`）、`resolveGenericCall`（`:2466`）/ `instantiateForCall`（`:2480`）。调用点：普通泛型调用 `builder_call.cpp:2434` 与 `:2453`；operator/generic 两条旁路 `:2242`、`:2378`；候选检查 `:1334`、`:2348`。`builder_generics.cpp:2430`、`:2556` 还会在内部再次走 `genericCandidateBinds` / `resolveGenericCall`。
- **依赖要删那份**：GIR 4 个文件（`builder_call.cpp`、`builder_generics.cpp`、`builder.h`，以及被解析记录更新的地方）；当前分支 `lane/C-1216-624-generic-call-record` 尖 `ce90ea6344`（“const-eval: bind a static-loop call's type arguments from its round”）尚未并入集成。C-482 已删的是 **operator** 选路（`chooseOperatorOverload`、`resolveGroupedCall` 均为 0 命中），**generic** 选路没有跟着删。
- **后果**：同一个泛型名有多个模板时，builder 的 `when`/参数适配规则若与检查器有一点不同，就会选到不同函数体，或者把“检查器认为不适用”的候选再试一次；`count<Node[]>` 那类因参数个数不同而选错体的缺陷就来自这里。调用点只有 4 个文件，但它是选错体的高杠杆点，故排在第三。

### 1.4 程序实际运行哪些图

- **留**：`src/kernel/include/camel/runtime/program.h#reachableFrom`（`:342`）与 `src/kernel/runtime/reachable.cpp#forEachReachableGraph`（`:27`）/ `collectReachableGraphs`（`:68`）；`Program::traceGraphs`（`program.h:286`）是同一闭包族的 visitor。`pass.cpp#collectEffects` 已经明确用 `program.reachableFrom(roots)`（`src/kernel/execute/pass.cpp:1499-1505`），`program.h:327` 的注释也说“该是同一趟走法”。
- **删**：`src/kernel/include/camel/runtime/graph_walk.h#forEachRunTarget`（`:63`）和 `runGraphs`（`:113`）这套按 live node 再走一遍的运行图集合。只读视图应读 `ExecPlan` 的节点/步，或读 `Program::reachableFrom`，不该保留第三套“哪些图会跑”的遍历。
- **依赖要删那份**：9 个调用点、8 个文件：`src/kernel/runtime/writings_extract.cpp:554`、`src/stdlib/rewrite/module.cpp:3461`、`src/stdlib/std/gir/dot/graphviz.cpp:404`、`src/stdlib/std/gir/json/gir.cpp:106/173/275`、`src/stdlib/std/gir/json/gir_canonical.cpp:135`、`src/stdlib/std/stats/stats.cpp:109`、`src/stdlib/tiles/src/region_pass.cpp:42`。`runGraphs` 还有 `moduleRootValueHeldRefs` 布尔（`graph_walk.h:114`），`writings_extract.cpp:557` 与 `rewrite/module.cpp:3464` 传 false。
- **后果**：dump、canonical 比较、统计、rewrite 和 tiles 的 region pass 对“程序有哪些图”可能各答一套；它与第 5 条同一个根因（编译器把全程序 static refs 填进模块根），C-731 修写侧后这里还应删掉布尔开关。影响面是 8 个读者文件。

### 1.5 模块根的 static refs 由谁填

- **留**：运行时提交时按 live static slots 重新编码根表，`src/kernel/runtime/draft_session.cpp#collectDraftStaticGraphRefs`（`:616`，结果在 `:642` 组装为 `staticGraphRefs`）。冻结/提交后的根表以它为准。
- **删**：`src/compile/src/gir/program.cpp:1279-1280` 把候选图的全部 `staticGraphRefs()` 加进 `program_->rootGraph_`。这是“编译器把全程序的 static refs 都写进模块根”的写侧来源；`src/compile/src/gir/program.cpp:3478` 是模块边界的读取侧，顺带列出以便区分，不是第二个写点。
- **依赖要删那份**：`graph_walk.h` 的 `valueHeldRefs`（`:64`）和 `runGraphs` 的 `moduleRootValueHeldRefs`（`:114`）两个布尔就是为它加的；8 个读者文件同第 4 条。C-731 卡面要求“编译时根的 `staticGraphRefs` 只记根自己节点持有的；做完删 `valueHeldRefs` 开关”。
- **后果**：编码器/提交/打印看到的根表可能包含根节点根本没有持有的图，于是 `runGraphs` 必须绕开根表；同一程序经过一次 commit 后图集会变。它是第 4 条的写侧原因，影响面是同一批 8 个读图/写文件的读者。

### 1.6 选中后的参数/默认值/字面量适配

- **留**：检查器的 selected signature 与 binding plan（`typecheck/overload_resolver.*` 选出的声明、默认值/rest/字面量适配结果）；builder 只消费记录，不再自己算第二遍。
- **删**：四套 builder 侧重算：`src/compile/src/gir/builder_call.cpp#resolveDependentSignature`（`:316`）与 `#resolveDependentCallSignature`（`:377`）；`src/compile/src/gir/builder_calls.cpp#completeWithFor`（`:1581`）；`src/compile/src/gir/builder_operators.cpp#withTypesCompletedFor`（`:1438`）；`src/compile/src/gir/builder_literals.cpp#adaptLiteralOperands`（`:137`）。
- **依赖要删那份**：约 10 个调用点：`builder_call.cpp:2446/2638/2659/2953/2963/3092/3131/3151/3160/3236`，另有 `builder_generics.cpp`、`builder_operators.cpp`（`:1322/1334`）、`builder_calls.cpp`、`builder_literals.cpp` 的声明/调用；`builder.h` 也保留了公开声明。C-619 第 4–6 项就是它们。
- **后果**：检查器已经按 `with`、默认值、rest、字面量重试算过一次，builder 又按自己的规则算一次；参数个数、默认值、`with` 完成和字面量回退可以在两层得到不同结果。调用点比第 3 条多，但它是选中后的补参数，选错体的风险低于第 3 条。

### 1.7 分组调用没有记录时的 builder fallback

- **留**：检查器对 grouped call 的解析记录；builder 生成的 grouped call 也应在检查器落记录，而不是在 GIR 重新解析。
- **删**：`src/compile/src/gir/builder_operators.cpp#resolveUnrecordedGroupedCall`（`:1127`）；调用点 `src/compile/src/gir/builder_call.cpp:3131` 与 `:3160`。
- **依赖要删那份**：`builder_call.cpp` 的 2 个调用点、`builder_operators.cpp` 的实现、`builder.h` 的声明。C-619 第 2 项。
- **后果**：只影响 2 个调用点，但一旦检查器没有记录（例如 builder 自己生成的调用），builder 会用自己的 grouped 规则重选函数体；选错时静默执行另一个体。调用点少、错误后果重，排在第 7，而不是前三。

### 1.8 构建期调用求值

- **留**：`src/compile/src/const_eval_call.cpp#evaluateCall`（`:218`）和 `src/compile/src/const_eval.h#ConstantEvaluator`；它读检查器记录，是构建期求值的唯一入口。
- **删**：`src/compile/src/gir/builder_when.cpp#EvalView::callFallback`（`:151`）与 `#evaluateCallAtBuildTime`（`:1595`），以及 `foldTargetOfGeneric`（`:1881`）/`foldTargetOfFunction`（`:1955`）。`callFallback` 在 `:164` 被调用；`evaluateCallAtBuildTime` 另在 `:1365`、`:1543` 被调用。
- **依赖要删那份**：只在一个文件里（5 个入口），但服务于 `when` 条件、静态展开和 generic 折叠；C-554 已把常量求值器抽成一份、删掉 `inferTypeOf`，C-619 第 3 项也已收口，剩下的就是构建期调用仍走 builder 自己的三项目标折叠。
- **后果**：同一个调用在普通 body 折叠与 `when`/静态展开中可能走不同选择规则；影响面比第 1–4 条小，但属于 C-554 明确留下的 residual。

### 1.9 资源足迹缓存与 facts 存储

- **留**：facts 存储的 `core.resources` 一份，随 facts 的 stamp 失效；这是架构“四套派生缓存并入事实存储”的目标。
- **删**：`src/kernel/runtime/resources.cpp#FootprintCache`（`:429`，全局静态）与 `cachedFootprint`（`:441`），以及 `resource_owner.cpp:261` 对它的接线。缓存消费者在 `resources.cpp:507/513/521/591/592/718/719`。
- **依赖要删那份**：`resources.cpp` 的 `FootprintWalk` / 资源 owner 读取、`src/compile/src/gir/resource_owner.cpp` 的 `cachedFootprint` 字段。
- **后果**：资源足迹由 `closureRevision`/epoch 失效，与 facts 的 stamp 失效是两套时钟；一个图或其闭包修改后，旧缓存可能在某一侧还没失效。它是一份缓存的第二实现，不是完整语义的第二套，故排第九。

### 1.10 cml 源码打印的效应判定

- **留**：facts 的 `core.effects` / `core.nodeEffects`（`cml.cpp` 已在 `:1914`、`:1919` 读 `regionEffectsOf`）。
- **删**：`src/stdlib/std/cml/cml.cpp#isEffectful`（`:1741`）与 `#isPureOper`（`:1817`）这套本地效应定点；打印器不应再自己求一次“这个图/调用有没有效应”。
- **依赖要删那份**：只有 `cml.cpp` 一个文件（打印器），调用进入 `isEffectful` 的路径在 `:1902` 附近。
- **后果**：打印器把调用/区域显示成纯或有效的判断若与引擎 facts 不同，源码 round-trip 看到的效应位置会变；影响面只有一个消费者，故排第十。它是“效果事实两处算”的最上层残留。

## 2. 三处增行：卡、旧路是否删

### 2.1 总量

| 范围 | 加 | 删 | 净增 |
|---|---:|---:|---:|
| `src/compile/src/typecheck` | 4,730 | 535 | **4,195** |
| `src/compile/src/gir` | 7,474 | 3,339 | **4,135** |
| `src/kernel/runtime` | 5,247 | 1,655 | **3,592** |
| 三处合计 | 17,451 | 5,529 | **11,922** |
| `src` 全目录 | 46,268 | 22,225 | **24,043** |
| `src` 其余 | 28,817 | 16,696 | **12,121** |

三处占 `src` 净增的 **49.6%**。与派工时口头数的差别：

- typecheck：测量 **+4,195**，与口头 +4.2k 一致。
- runtime：测量 **+3,592**，与口头 +3.4k 一致。
- gir：测量 **+4,135**，不是口头 +3.1k。12-24 落地的两笔就足以解释大部分差额：4,135 − 785（C-482 第二刀）− 528（C-557）= **2,822**；如果口头数还包含或排除了别的卡，需要另取当时的树尖才能精确对上。本报告不把 +3.1k 当同基线结论，gir 的增量解释以当前树尖的 **+4,135** 为准。

### 2.2 分卡归因（按 lane 合并的首父净差）

只统计 `Merge lane/C-… into integration` 的单枝合并，取首父到合并的净差，再按卡号聚合。这样每个卡的净增可以相加，但不会把“批量合并”里的多条枝硬拆到各卡；批量合并与集成分支上的直接提交留作“未归卡”。“其余”是 lane 合计减去本表前五。

| 范围 | 前五张卡（净增） | 其余卡 | lane 合计 | 实际净增 | 未归卡 |
|---|---|---|---:|---:|---:|
| typecheck | C-482 **1,153**（两刀）；C-554 522；C-515 489；C-525 466；C-389 435 | 992（18 张） | 4,057 | 4,195 | +138 |
| gir | C-482 **785**（两刀）；C-557 528；C-359 438；C-476 421；C-572 327 | 1,607（57 张） | 4,106 | 4,135 | +29 |
| runtime | C-198 **1,536**（13 次合并）；C-572 243；C-454 223；C-682 207；C-361 189 | 1,194（53 张） | 3,592 | 3,592 | 0 |

前五张卡占实际净增的比例：typecheck **73.1%**、gir **60.4%**、runtime **66.8%**。三处都没有“单卡占一半以上”的异常；typecheck 是 C-482 两刀合计占 27.5%，runtime 是 C-198 占 42.8%，gir 最高单卡 C-482 占 19.0%。

“未归卡”来自批量合并和集成上的直接提交：typecheck 的 138、gir 的 29 没有拆到单卡；runtime 的净差正好等于 lane 合计。**这些是净差归因，不是加删绝对量归因**：lane 首父的加/删合计会与最终加/删交叉（后续集成上的删除不会回写到 lane），所以本表只给净增；§2.1 的加/删才是树尖对基线的最终值。

### 2.3 每处增行的性质：新功能还是旧路没删

| 范围 | 主要增在哪 | 旧路状态 |
|---|---|---|
| **typecheck** | 检查器选路与记录（C-482、C-515）、共享类型函数/字段标签（C-525）、each-by 新语法（C-389）、静态 `typeof`（C-512）、C-554 的 constant evaluator 接线 | **主要是新检查器，不是旧路未删**。C-482 删了 operator 选路的旧路（`chooseOperatorOverload`、`resolveGroupedCall` 均 0）；C-554/C-510 让 scratch 推断归零（GIR 的 `inferTypeOf`、`defaultTypeOf` 均 0，`resolvePlaceholder` 现在只读记录）。剩下的旧路在 GIR 侧（第 3、6、7、8 条），不再由 typecheck 增行造成。 |
| **gir** | C-482 第二刀（operator 选路删除，+785）、C-557 资源泛型函数值（+528）、C-359 资源效应（+438）、C-476 枚举变体键（+421）、C-572 段一（+327）；其后是 C-389/C-394/C-379/C-468/C-432/C-380/C-349 等 | **混合**。C-482 第二刀是真删旧 operator 选路；C-572 是明确不删的编译期走查（段二/段三未做）；C-731 的根表写侧也还在；C-557/C-359/C-476/C-389/C-394/C-379/C-468/C-432 多数是新功能或记录，不能当成“两套都在”。**gir 的大头来自新功能 + C-482 第二刀，旧路残留集中在第 2、3、4、5、6、7、8 条。** |
| **runtime** | C-198 函数值基座（+1,536，13 次合并）、C-572 段一（+243）、C-454 escaped constant roots、C-682 function value table、C-361 graph fix、C-545 draft static slot retain、C-652 defun mentions、C-374 why-not facts、C-710 two tables、C-488/C-558 等 | **基座是新路，但旧路未删**。C-198 把 env table/闭包基座加了进来，`Function::program()` 仍 59 处；C-572 只落段一；其余多数是 function-value/图生命周期/事实的新功能或修复，不是“新代码替掉旧代码”的删旧。**runtime 的增量主要应读作函数值基座和配套功能，而不是旧路没删。** |

### 2.4 三处共同点

1. **检查器先行，builder 后到**。typecheck 增行最多的是选路记录（C-482、C-515、C-525），但 builder 仍有 generic 选路、分组 fallback、选中后补参数和构建期调用四套入口（第 3、6、7、8 条）。检查器已经知道答案，builder 还在部分路径上重算。
2. **效应系统是跨层重复**。编译期 `EffectAnalysis`（C-359、C-572 段一、C-569 的一部分工作都在这里）与运行时 `FootprintWalk`/facts 有各自的走查；C-572 段二/段三没落之前，C-572 的增行本身就是“新视图输入 + 旧走查仍在”。
3. **函数值迁移只到了基座**。C-198 在 runtime 增了 1,536，是 runtime 最大头；旧 `program` 指针还横跨 19 个文件。它不是一行没删，而是“新表已建、旧 owner 仍被读”。

## 3. 未列入前十及边界

- **执行语义/后端**：未把“每个后端一套执行语义”放进前十。当前树里 `node_dispatch.h` 已经把节点动作分类集中到一份（nodevm 与 macro 共用），`bytecode_semantics.h` 明确让 gotovm 与 jit trampoline 共用指令体，`ExecPlan::isTailCallAt` 是尾调用的一份答案；`guards` 的 `check-edge-kind-layer` 为 0。剩余的是各后端的策略与拒绝文案，未找到能按“同一语义两份完整实现”给出两个文件:行号的干净一对；若后续要审，应先按尾调用、分支、调用/函数值三个动作逐项对照，而不是把整个后端算作重复。
- **算子定义**：`ops/operator_record.h` 的 `Record` 是“算子的全部内容只说一次”，`OperatorTable::Entry` 是表项/索引，不把它算作第二份定义；Camel 声明与 C++ kernel 两个入口是设计上的两扇门，不是两份语义。未列入。
- **名字解析/诊断重复检查**：typecheck 侧 `Diag::` 只有 8 个 key，GIR 侧 219 个；两边都出现的只有 `NoMatchingFunction`、`RuleSidesResultTypeMismatch`、`StaticAccessNotConstant`、`TupleUnpackingCountMismatch` 四个。早先“21 个诊断同时被两层检查”的说法在这个树尖已不成立；四个重叠 key 中目前没有证据显示两条路径会对同一调用各报一次，故未进前十。
- **函数值与表**：`GCUseIndex`（`src/kernel/runtime/graph.cpp:3835`）仍是图内的单独使用索引；它是读缓存，不是第二份语义答案。它与第 9 条的 footprint cache 同属“派生缓存并入 facts”的方向，但本次没把单独的读索引列为重复实现；如果合并缓存，作为 C-572 之后的独立小卡更清楚。
- **已收口的，不算**：`chooseOperatorOverload`、`resolveGroupedCall`、`inferTypeOf`、`defaultTypeOf`、`selectedSignature` 在 GIR 均 0 命中；`pass.cpp#nodeHasEffect` 读 `core.nodeEffects`，tiles 没有本地效应谓词；`instanceKeyOf` 已委托 typecheck。`resolvePlaceholder` 仍有 3 处，但都在 `builder_generics.cpp:4633` 附近读记录，不是 scratch 推断；`resolveSelectedOperatorRule`（`builder_operators.cpp:1243`）是检查器选中后的规则适配，也不是第二套选路。C-482 卡面自己也把“generic 选路 intentionally 未迁”留给了 C-624，正是第 3 条。

## 4. 读数与复现

本页使用的三个读数命令：

```powershell
git diff --numstat 9b22bde452..e9e634a7bc -- src/compile/src/typecheck src/compile/src/gir src/kernel/runtime src
git log --merges --format='%H%x09%s' 9b22bde452..e9e634a7bc |
    Where-Object { $_ -match '^[0-9a-f]+\tMerge lane/C-.* into integration$' }
# 每个合并对每个目录取：git diff --numstat "<merge>^1..<merge>" -- <dir>，再按 lane/C-… 的卡号聚合
git grep -n -E '\->program\(\)|chooseGenericOverload|genericCandidateBinds|resolveGenericCall|footprintOf\(|isEffectNode\(|runGraphs\(|forEachRunTarget\(' -- src
```

树尖与基线：

- `e9e634a7bcc028b8e6decef5aab2d2595ce811ad`，2026-12-25 13:24:33 +0800。
- `9b22bde452`，2026-12-21 23:55:15 +0800，`Merge lane/C-1216-361-graph-model into integration`。

核对时优先用符号名 `git grep`；行号会随 rebase/合并漂移。本页没有改 `src`，也没有改 `internal/work`。
