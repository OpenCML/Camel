# FE-2 ① S3 零构建计划：实参进入/绑定、循环与解包、捕获

状态：**零构建、只读清单**。本文件不改树、不建枝、不推、不跑测试；只交计划。**D-1220-57 已裁**：五件按默认、4 票认（第 5 票先报）、§7.3 认并加“多错例两次逐字节同”。**T3 已交回 @ `46d9de4668`，S3 尚未起票。**

- 票号约定：**S3 自己的票写作 `S3-1`…`S3-4`**；未带 `S3-` 的 `T1`…`T4` 指 **S2 的票**（例：T3 = S2 T3，T2 = S2 T2）。

- 计划写作时读树：`D:\Projects\Camel-wt\merge-seat-1` @ `e946f2f610`（当时 integration 尖；S2 T1 v2 已落，S2 T2 未落尖）。
- 执行时点（T3 交回后）：S2 T2 已落批 27（`68483397ab`）；T3 已交回 `46d9de4668`（`43bff7c7c6` + 一行初始化修复），**未落批 31**；T3 记录时 origin/integration 为 `499a46f5`。S3 的树基线/行号以 lead 给的 T3 落点、rebase 后复点为准；开工前由 lead 确认测试基表（301 若出，否则 300）和 fast 红账。
- 起工（lead 已认 4 点）：S3-1 初配+重试（T3 不补）；range 先 Undecided、不授权从 prelude/类型 oracle 取签名；共享搬移允许、只列文件、先 0 diff；S3-1/S3-4 整树 fast。枝名 `lane/release-0-3-0-fe-s3`，**等批 31 落定后从 integration 尖新切**；工作树等起工令（`new-worktree.ps1`）；不动 `arity-limit`/别树。S3 尚未起票。
- S2 T2 代码树：`D:\Projects\Camel-wt\arity-limit` @ `ef2a649c96`（分支 `lane/release-0-3-0-fe-s2`；T2 最终提交；T2 已落批 27）。T3 事实按 `46d9de4668`；该树是 T3 交回树（`lane/release-0-3-0-fe-s2` @ `46d9de4668`，交回时 clean、未 push），T3 改 9 文件、+968/−119；S3 不修改该树。T3 交回只到 stage 0，见 §4.1/§8-1；S3 不把 T2/T3 的行号当最终，起票时复点。
- 行号口径：建图器/基线行号按 `e946f2f610`；S2 新文件按 `ef2a649c96`；T3 已使 `type_checker.cpp`/`overload_resolver.cpp` 等平移，**S3 起票时先复点**。
- 依据：`D:\Temp\fe2-s2-zero-build-plan.md`（七裁、T1/T2 记录形状、4 票模式）、`D:\Temp\fe2-s1-slice3-scope.md`（§1.2/§6 的 S3 边界、D2/D3 归属）、`D:\Temp\c1216-218-d4-table.md`（20 条，非删/非终态）、`D:\Temp\c1216-254-s2-requirements.md`（算子身份）、`D:\Temp\fe2-s2-t3-notes.md`（T3 交回）、`D:\Temp\fe2-s2-t2-notes.md`、`D:\Temp\fe2-s2-t1-notes.md`、`D:\Temp\fe2-s4-zero-build-summary.md`、`D:\Temp\fe3-zero-build-plan-v2.md`、`agents/refactor.md`。

---

## 0. 一页结论（先看）

### 0.1 一句话

**S3 = 在类型检查器里把「实参进入阶段 1/2、命名/默认/with/partial/rest 绑定、计算复合/spread/`[]`、LOOP/EACH/COMPREHENSION 的类型与状态、解包、var-SSA、窄化、`??` 非 tagged 重开」记录成 S2 既有 `UseSite`/`Resolution`/`TypedTree` 记录，增加 D3 两条捕获报告和 D5 `captured` 标志，并把 S3 能接住的解包数量检查（`TupleUnpackingCountMismatch`，对应旧 GIR 的解包报点）报在类型检查侧。旧建图器及其选择/绑定/进入/推型全部保留，S3 不改其读点、不删旧代码；S4 才翻读点、删旧、迁出 `captures.cpp`。**

### 0.2 票数/读数（D-1220-57：4 票认，第 5 票先报）

- **另加确定性**：多错程序（装好/实例化后）的首报/条数可与旧 builder 不同，但同一输入跑两次必须报出相同诊断、相同顺序、完整输出逐字节相同；§6.2/§7.1/§7.3 为每票验收项。

- **4 票**（S3-1 进入阶段、数据复合与算子初配；S3-2 绑定；S3-3 循环/EACH/解包/SSA/窄化；S3-4 捕获/D5/收敛）。每票 **1 次 Release** + 点名计划 + 本票前后 `fe-snapshot`；**S3-1 共享搬移后同一构建加读整树 fast 层**（全层回归），S3-4 同一构建再读整树 fast 层（退出）。
- 第 5 票只作预备：S3-3 实测超过约 1.5 倍，或 S3-4 的 D3/D5 需要另开修复票时，**先报 lead**，不自行加票。4 票的合计估算约 3000–4250 行（S3-1 含算子初配后上调；§6）。
- 读数口径见 §6：点名计划是“同计划同 fast 层，fail 不增”；S3-1/S3-4 的 fast 是“整棵 `test/plans` 的 fast 层，对照 lead pin 的 fast 红账逐名，slow 跳过不计”。**不把 `-Tier fast` 的 skip 算绿，也不声称 slow/all 层。**

### 0.3 5 件裁定（D-1220-57：按默认）

| # | 事项 | 裁定（按默认） |
|---|---|---|
| 1 | **算子“初配”归属**：S2 计划/T2 笔记把 `adaptLiteralOperands` 的初配（折叠算子）记在 S3；D-1220-57 认归 **T3**（这是算子选择的第一步，且避免 S3 新依赖 `isFoldedOperator`） | **T3 交回只到 stage 0，且 T3 改动未含 `adaptLiteralOperands` 初配（`fe2-s2-t3-notes.md` §7.2/§8）**；按 D-1220-57 的 fallback，**S3-1 拥有初配**（折叠算子；只读调用现行 `isFoldedOperator`，不改），并做失败后的 literal/range/form 重试。T3 不再补；S3 用 T3 同一 resolver 落记录，不另写选择器；初配若会触发 builder 的 `rejectLiteralValue`，S3 不报该错、不把该节点当已选（见 §2.2） |
| 2 | **T3 与 S3 的绑定分界**：T3 是否在算子解析内部补 `with` 默认/`T?`/`T!`/`Match<rules>` with 形参 | T3 交回对 `with` 默认/`with` 类型实参/partial 仍记 Undecided（`fe2-s2-t3-notes.md` §7.2），未在内部补；D-1220-57 的绑定一套生效：**S3-2 统一补 named/default/with/rest/partial，T3 只收补全后的实参**。T3/T2 已有的 `with` 字面量 stage 0 不重复；缺默认、缺 with、rest、形参进入由 S3 补 |
| 3 | **身份/oracle**：`ResolvedOperator` 与 `ConditionOracle` 的名字识别 | T3 已写全身份（group/rule/uri/OperId/negated/规则实体/native/`funcType`）并让 oracle 按身份判 `!`/`&&`/`||`，**oracle 半满足**。调用点 `isOperatorUse`/`walkDRef` 在无 `operRef` 时仍按 operator group 名字识别（D-1220-54 调用点半；`fe2-s2-t3-notes.md` §8-4），归 C-1216-254/T3/S4；**S3 不改身份、不补调用点、不加第二套识别**；S4 不得声称去名已关 |
| 4 | **D2/D5 记录形状**：循环状态/元素、EACH/COMPREHENSION、解包、窄化、var-SSA 的事实，以及 `Binding.captured` | D-1220-57 已批（记录型）：在既有 `TypedTree` 记录上挂可选事实（不另开平行表）：`LoopFacts`、`EachFacts`、`UnpackFacts`、`NarrowingFacts`；`Binding` 加 `bool captured`。S2 只批了 `ResolvedOperator` 可选字段 |
| 5 | **S3 报哪些诊断**：D3 两条必报；`TupleUnpackingCountMismatch`（#17）是否在 S3 报 | D-1220-57 认：S3 报 **D3 两条 + #17 在类型检查侧**（对应旧 GIR 的 5 个解包报点；GIR 侧删除是 S4 前提）+ 解包记录；**只记录不算报**。GCT 声明侧仍留 builder。generic/rest/constas 体不走到，旧 builder 报点保留；S4 **不能**据此删 `captures.cpp:204/328` 或 #17 的 GIR 侧，删除要等 ②/④ |

另两件**不是待裁、是结论**：

- 旧 `visitAccsNode` 目标期望对齐（T1 笔记第 160 行）仍属 **S4 / 下一张碰 `builder_with` 的票**，**不因 S3 改变**；S3 不碰 `builder_with.cpp` 的期望站点，也不碰 `builder_ssa.cpp:360–365` 的 `packVarResults setExitType`。
- `KnownNotNull` 警告在 S3 **仍由旧 builder 报**（`builder_control.cpp:1523`）。S3 只记 `??`/`match` 的非 tagged 重开类型，不报该警告，避免检查器警告 + builder 警告双报。S4 删 `reopenKnownNotNull` 时必须同时接住这条警告（列入 S4 前置，不在 D4 20 条内）。

### 0.4 不做什么（边界）

- 不翻任何建图读点、不删旧选择器/旧绑定/旧进入/旧推型；不删 `expectedValueType_`/`ExpectedValueScope`；不改 `captures.cpp`；不删 D2/D3/D4 任何旧代码。
- 不改 `isFoldedOperator`、`compareExact`（D-1220-47）；S3-1 初配只读调用现行 `isFoldedOperator`（D-1220-57 的 fallback）。S3 不实现常量折叠、不调 `KernelInvoker`、不写第二套求值器/选择器；C-1216-254 的实现不在 S3。
- 不做 ②（泛型实例、类型函数、`match type`、rest 体展开、类型层 evaluator）；不做 ③（静态展开、统一求值器、谓词实例求值）；不做名字层；不做 FE-3，也不把 FE-3 并入 S4。
- 不新增 `SelectedDecl::Kind`、不新增枚举变体、不新增平行于 `TypedTree` 的身份旁表；不读 builder 的 `operatorOverloads_`/`operatorTemplates_`/`graph_vec`/`ensureFunctionBuilt`/`inferTypeOf`。
- 不新增 D3/#17 之外的检查器诊断；不报名字层 4 条、`PackExpansionNeedsOnePack`、`KnownNotNull`、`OperatorOverloadInvalid`、`StaticMatch*` 等。

---

## 1. 基线与 S3 范围

### 1.1 当前落点

- `e946f2f610`：integration 尖；S2 T1 v2（`d6f7353ca2`）已落；S2 T2 未落。
- `ef2a649c96`：T2 最终提交（在 `e946f2f610` 上），已具备 `UseSite`/`Candidate`/`Resolution`、`resolveOverload` 的 stage 0、`ConditionOracle`/`ConstOracle`/`TypeOracle` 的最小接线、`ResolvedOperator` 字段（T2 不写算子）、`with` 具名/字面量的 stage 0。T3 交回 `46d9de4668`（在 `9679651285` 上，9 文件 +968/−119）；T3 未落批 31，S3 等落点后 rebase/复点。
- T2 的已知缺口（`fe2-s2-t2-notes.md` §4）：with 默认补全、rest/with-rest、with 类型实参、partial/left、普通命名实参、默认值补全 → Undecided（S3）；`operatorCandidates` 未接线、`ResolvedOperator` 未填、oracle 名字识别、`TypeOracle` 复合/守卫 → 这些是 T2 时点。**T3 后**：operator 候选、全 `ResolvedOperator`、按身份 oracle 已做；调用点名字跳过半、算子 DREF 值、enum 构造显式类型实参仍留（不属 S3）；with 默认/rest/with 类型实参/partial 仍 stage 0 未做（S3-2）；range 纯类型未提供（§4.2）。
- T2 的读数（探针，事件数不是去重节点）：515 个 `.cml` case，`sites 93282 / selected 4098 / pending 71139 / undecided 71303 / no_match 17876 / ambiguous 5`；30 计划 682 total / 541 pass / 0 fail / 141 skip。S3 不承诺把 71139 个 pending 消掉（多数是泛型/②）；S3 只减少“因进入/绑定而 Undecided”的桶。
- T3 交回读数（`20261220_092933_51040_nj60`，`-Tier fast -Backends all`，点名计划 + 整层同趟）：`[SUMMARY] total: 9166, pass: 8894, fail: 177, skip: 90, skipped by build: 62, known failures: 5, re-run: 7, re-run passed: 7`；177 红全在 300 表内、同名，0 新红/0 崩；2 项未读（`gpu.block_residency::adam_three_rounds_cuda` skip，`tools.facts::facts.inspect_both_libraries` 未运行）；树 clean；5/5 票用满，未 push。见 `D:\Temp\fe2-s2-t3-notes.md` §0/§2。S3-1 的基表由 lead 在 T3 落点后 pin（301 或 300）。

### 1.2 S3 进本片（按 S1-3 scope 的 S3 线，逐项落地）

1. 普通调用的阶段 1/2：字面量/`T?`/`T!`/rank-zero/复合/range 进入；数组→stream 只在阶段 2；按 `builder_call.cpp:1660–1759` 进入规则与 `:2368–2420` 阶段顺序。
2. 算子在第一次解析失败后的进入重试：`adaptLiteralOperands`（命名算子调用）、`rangeEnteredTypes`、`enteredFormTypes`；顺序按 `builder_call.cpp:2806–2913`。算子阶段没有 stream 进入。
3. 绑定：普通实参与 `with` 实参的命名归位、默认值补全、`with` 默认/类型实参/pack/with-rest、普通 rest 与 with-rest、partial application。实现按 `builder_calls.cpp:360/1439/1587/1676` 与 `builder_call.cpp:1134/1244/2167/2380/2737` 的现行行为；只记录，不建图。
4. 计算元素复合（unresolved `CompositeData`）、spread 字面量、`[]` 未标 resolved 的情形：先按 S1 已记的型/期望与 spread 规则给型，再作为实参进入的输入。
5. LOOP/EACH/COMPREHENSION 的类型：`loopExpected`、循环状态型、元素型、carried var/var-SSA 状态、结果型、stream 结果、EACH/COMPREHENSION 的 element/join；解包计数/布局；窄化补全（`collectNullTests`/`reopenKnownNotNull` 的判定在检查器一侧）；`??` 非 tagged 重开（`!!`/`!` 不重开）。
6. D2 的记录侧（上述事实）；D3 的 `StreamCaptured`、`ClosureAssignsCapturedName`；D5 的 `captured` 标志。`CaptureAfterRecursiveCall` 仍是建图内部不变量，S3 不记录、不报。
7. D4 的 #17：S3 解包记录；在**类型检查侧**报拆包数量不符（对应旧 GIR 的 5 个解包报点；GIR 侧删除是 S4 前提；不是只记录）。

### 1.3 不属于 S3

- S4：读点翻转、旧选择器/旧绑定/旧进入/旧推型删除、`expectedValueType_` 删除、`literalDataInType` 类型分支删除、`reopenKnownNotNull` 等 D2 旧码删除、`captures.cpp` 的 D3 迁出、D4 删层、D6 全量基线、FE-3。
- ②：泛型实例（含 rest/with-rest 体展开）、类型函数、`match type`、类型层 evaluator、`PackExpansionNeedsOnePack`（#11）、`TypeFunctionNotApplicable`（#18）。
- ③：静态展开、统一求值器、谓词实例求值、`StaticMatch*`（#14/#15）、常量折叠。
- 名字层：`DuplicateParameter`（#4）、`Redeclaration`（#12）、`RestArgumentNotLast`（#13）、`UnresolvedReference`（#19，只删 GIR 侧，GCT `using` 保留）。
- 其它：FE-5、模块装载、`ExpressionNestedTooDeep`、C-1216-254 的折叠实现。

---

## 2. 逐项做什么

> 记号：`现行` = `e946f2f610` 的建图行为；`S3` = 只记录/必要时报告，不改建图。除非明确写“诊断”，S3 不报错。

### 2.1 普通调用：阶段 1/2 与进入

- **现行**：`visitLinkNode`（`builder_call.cpp:714`）先做 callee/实参准备（`:841–1134`），普通实参 `bindArguments`（`:1134`）、`with` 实参 `bindArguments`（`:1244`）；候选签名（`:1392–1410`）、阶段 0 前的 `with` 默认补全和 `accepts`（`:1777–1818`）；阶段循环 `{0,1,2}`（`:2368–2420`）：`entering = stage != 0`、`streamsEnter = stage == 2`，**某阶段有候选即停，不进入下一阶段**；`enteringTypes`（`:1660–1759`）依次判：`var` 或 assignable 跳过；`entersImplicitly`（`T?`/`T!`）；字面量 `kindEnters`；rank-zero 元素（`rankZeroElementOf`）；复合字面量进入（`compositeLiteralEntersIn`）；range→array（`rangeEntersArray`，以 `rangeArrayType()` 为实参型）；最后 `!with && streamsEnter` 时数组→纯 stream。`accepts` 用 `StaticFuncTypeResolver` + 已进入的实参型；`when` 在选中阶段读 `with` 字面量值；`ensureFunctionBuilt` 只用于建图，S3 不调。
- **S3**：
  - 结束 S2 的“只 stage 0”限制：在 `resolveOverload` 外/内做阶段组合，但**不复制**候选收集、`StaticFuncTypeResolver`、`when`/`constas` 判定。
  - 阶段组合必须保持 builder 的“首阶段有候选即停”，并且**miss-safe 的加强**：阶段 0 若返回 `Undecided`（when 未知/泛型未定/类型未定），**不得**降级去跑阶段 1/2；只有阶段 0 是**确定的无匹配**（`NoMatch`/`UnmetCondition`）才尝试阶段 1；阶段 1 同理。阶段 1/2 内部有 `Undecided` 时整体 `Undecided`，不再往下一阶段。原因是 builder 在 stage 0 已把未知 `when` 的候选视为 fitted（可能直接选/报），S3 不能替它“越过”一个未定候选。
  - 阶段 1 的进入判定与 builder 逐条同序：用 S1 记录的实参型作为输入；`ArgView` 需携带调用点的**源表达式**（`node`）和字面量值（`literalData`/`value`）以判字面量/复合进入；`T?`/`T!` 只按 `entersImplicitly` 方向进入；rank-zero（`rankZeroElementOf`）；复合（`compositeEntersIn`，仅 `resolved()`）；range（`rangeEntersArray`；T3 交回未提供 range 纯类型，按 §4.2 先记 Undecided；lead 已裁不闭 range）；最后 stream（只在阶段 2、且非 `with`）。进入后的实参型作为本轮重算的输入，**不写回 `TypedNode` 的实参型**（实参节点型仍是 S1 记录的型；进入是调用点的适用性事实，不是实参节点被改写）。
  - `declaredArgumentTypes`（block value 的实参按其参数型读）纳入阶段 1；这是 builder 的 `:1766–1776`，S3 要判，避免 `show` 等块实参误判。
  - `with` 实参既参与进入，也参与阶段：builder 对 `with` 也跑 `enteringTypes`，但 stream 只在 `!with` 进入；S3 同。
  - 结果：`selected`（沿用 S2/T2 的 identity 形状）、`type`（仅当选候选结果型可定；普通唯一选中但退出型推不出→selected、type 空、`pending=false`；泛型模板缺型→按 T2 的 `pending` 口径）；`expected` 不改；新增 `typecheck.overload.stage1_selected`/`.stage2_selected`；保留 `undecided_stage` 分桶。
- **记录/诊断**：无诊断；`UseSite` 的命名/left/missing 归 S3-2 先绑定（见 2.3），阶段只处理已绑定/补全的实参。

### 2.2 算子：第一次解析、重试与进入

- **现行**：
  - 第一次解析前：`settleGenericOperatorArguments`（`:2645`）；若 `withInputs.empty() && normInputs.size()==2`，`adaptLiteralOperands(ops->name(), ..., false)`（`:2659`）——只对“可折叠算子”生效（`builder_literals.cpp:170–175` 的 `isFoldedOperator`）；这是“字面量取另一操作数型”。
  - 第一次 `resolveGroupedCall`（`:2705`）；候选规则内部的 `withTypesCompletedFor`（`builder_operators.cpp:1358`）会给规则补 with 默认，`resolveForCall` 后还会在 `:1366–1393` 对 with 实参做 `T?`/`T!` 进入；`resolveGroupedCall` 内还有 `when` 判定（`:1404–1427`）与歧义/不满足条件收集。
  - 失败后按顺序重试：`adaptLiteralOperands(..., true)`（`:2806–2844`，只当重试型有变）；`rangeEnteredTypes`（`:2853–2877`）；`enteredFormTypes`（`:2890–2913`）。每次成功即停；失败的尝试回退原类型。算子**没有** stream 阶段。
  - 选中后 `completeWithFor` 补 `with` 默认（`:2728–2738`），再处理 `constas` 的“必须常量”检查（`:2743–2786`）。
- **S3**：
  - **归属（T3 交回后）**：T3 只到 stage 0（`fe2-s2-t3-notes.md` §7.2/§8 明说），且 T3 改动未含 `adaptLiteralOperands` 初配。按 D-1220-57 的 fallback，**S3-1 拥有初配**（折叠算子；只读调用现行 `isFoldedOperator`，不改）及失败后三次重试。T3 已写全 `ResolvedOperator`/oracle（§4.3），S3 不再补身份，也不改 T3 候选层；见 §4.1/§8-1。
  - **初配的记录口径**：初配只对 `withInputs.empty() && normInputs.size()==2` 的折叠算子组、且无程序算子重载时生效（与 builder 同条件）；S3 以“适配后的类型”调用同一 T3 resolver，若适配改型则该节点的最终记录以这次解析为准（覆盖 T3 先前的 stage 0 记录），计数单列 `typecheck.overload.initial_adapted_selected`；T3 已发生的 stage 0 事件不回滚。若初配会触发 builder 的 `rejectLiteralValue`（如数组/张量元素型装不下的字面量），S3 不报该诊断、不选候选，记 Undecided/不选，由旧 builder 照旧拒绝；这类节点在 S4 前不能被当作“检查器已接住”。
  - S3 初配/重试应把“进入后的类型”交给 T3 的规则解析器（不是自己再选规则）；T3 的 identity/uri/oper/negated/规则实体不变，`ResolvedOperator.funcType`/结果型按 T3 resolver 的返回值落，S3 不另算；若 T3 返回 Undecided（when/泛型未定），不越过到后续重试。
  - `rangeEnteredTypes`/`enteredFormTypes` 的**纯类型部分**与 builder 共用（§3.4）；`adaptLiteralOperands` 的节点构造/`LiteralNotRepresentable` 类诊断仍由 builder 做，S3 只算类型、不报这些错（S3 的新诊断只有 D3/#17）。
  - 重试的 miss-safe：任何一次重试得到 `Undecided`（when 未知/泛型未定）→ 整体 `Undecided`，不再尝试后续重试；只有确定无匹配才按顺序继续。
  - `with` 默认/`with` 的 `T?`/`T!`/`Match<rules>`：见 §4.1。T3 交回对 with 默认/with 类型实参/partial 仍 Undecided，未内部补；S3-2 在调用 T3 前完成 binding，T3 只接收补全后的实参。**只能一套**；T3/T2 已有的 `with` 字面量 stage 0 不重复。
- **记录/诊断**：无；`ResolvedOperator` 字段由 T3 先落（见 §4.3）。

### 2.3 命名实参、默认值

- **现行**：
  - 命名归位是**候选集级**：`bindNamedArgumentsToDeclarations`（`builder_calls.cpp:1439`）在所有候选声明上求“这个名字唯一对应哪个位置”；名字对应多个位置/位置名不一致/未知名/重复 → builder 报 `OverloadParameterNames`/`ParamArgumentUnknown`/`ParamArgumentDuplicate` 等并停。S3 不复制这些诊断；判不了就 `Undecided`/不选。
  - 普通实参：名单中的“空位”只有 `with` 允许由默认补；普通实参有默认也只补**尾部**（builder 对普通命名实参的中间空位是拒绝：`anyDeclarationDefaults` 只在 `isWith` 时放行，`:1557–1566`）。位置调用尾部缺省由 `defaultArgumentAt`/`bindArguments` 补，补进来的型是参数型。
  - `with` 缺位：只要候选集中有声明给该位置默认，`bindNamedArgumentsToDeclarations` 放行（`:1557`）；真正补在 `completeWithFor`（`:1587`），补的是**被选中声明**的默认；`with` 默认值会被 `when` 读取（`withValues`，`builder_call.cpp:2395–2408`）。
  - `constas` 默认（`completeConstasDefaults`，`builder_calls.cpp:1655`）与普通 `constas` 实参的常量性由 T2/T3 的 oracle/检查处理；S3 补进类型，并把已知默认值送 `ConstantBindings`。
- **S3**：
  - 新增 `overload_binding`：在调用候选的 stage 0 之前做一次“归位/补全”预处理；普通与 `with` 共用同一套名字→位置、缺位、默认规则。**不在每个候选上各判一遍名字**。
  - 结果：把“位置实参列表 + 每个位置的实际型 + 是否来自默认 + 默认常量值（若有）”送 T2/T3 的 stage 0；补进来的默认型就是参数型，不额外进入（S3 的进入阶段把默认视为已满足）。
  - 名字未知名/重名/普通中间空位/集合内命名不一致：S3 记 `Undecided`（或确定 `NoMatch`，按能否判）；**不报**；旧 builder 照旧报，S4 才决定名字/调用诊断的归属。
  - 默认值存在但类型不具体、默认常量未知：需要 `when` 判定的候选 → `Undecided`；不需要 `when` 的可用型默认仍可补。
  - 普通实参的尾部默认与 `with` 的默认必须分开：普通实参的中间空位不能因默认而补（与 builder 一致）；`with` 的缺位只有候选给默认时才可补。
  - `named` + 重载：只有当名字在候选集里唯一对应一个位置、且该位置各声明命名一致时才可判；否则不选。S3 不把“按声明过滤”当成 builder 行为。
- **记录/诊断**：无；计数 `typecheck.overload.binding_named`/`.binding_default`/`.binding_with_default`；未裁决入 `undecided_binding`。

### 2.4 `with`：默认、类型实参、pack、with-rest

- **现行**：`with` 实参在 `builder_call.cpp:1244` 绑定；`partialApplicationOf`（`builder_calls.cpp:360`）把 `with` 当值；`completeWithFor`（`:1587`）补默认、检查 `with-rest`（arity = `withTypesCount - hasWithRest`），并在多声明的集合上按选中规则补；`with` 的显式类型实参属于 `TypeApplication`/call 的 `explicitTypes`；`with` 的 pack（`with <..ws>`）与普通 rest 在 `inlineRestCall`（`builder_rest.cpp:686`）展开。
- **S3**：
  - `with` 的**具名归位**与**字面量值**在 T2 已做（stage 0）；S3 不重复，只扩展：
    - `with` 默认的补全（含缺位、默认型、默认常量值）；
    - `with` 类型实参（T2 标 Undecided 的部分）——按 T2 `explicitTypeArguments` 的同一路径补；
    - `with` pack/with-rest 的绑定检查（固定 with 个数 + pack；不展开函数体）；
    - 算子规则的 `with`：按 §2.2/§4.1 的边界，归位/补全在 S3，规则适用性在 T3。
  - `with` 缺失且候选无默认→ `NoMatch`/`Undecided`；多余/重复/未知名→ S3 不选、不报。
  - `with` 默认被 `when` 读取时，S3 把默认常量值放进 `ConstantBindings`；默认不是常量而 `when` 需要它→ `Undecided`。
- **记录/诊断**：无；`typecheck.overload.binding_with`（或合并计数）。

### 2.5 partial application

- **现行**：`partialApplicationOf`（`builder_calls.cpp:360`）把 `f<with>` 变成函数值：
  - 先按 `with` 绑定（含默认？按该函数实现；`completeWithFor` 相关）；**以期望函数型先精确匹配，再按 entering 试**；命名 `with` 实参在值位置拒绝（`WithArgumentInValue`）；`var` 的 `with` 参数拒绝；多个可绑定结果→歧义；运算子的 `fixedSignature` 允许作为函数值；结果型是绑定后的函数型。
  - `left` 空洞用于“部分应用”；`bindArguments` 的 `left` 语义与 `partialApplicationOf` 共用位置规则。
- **S3**：
  - 新增一个 `UseSiteKind::PartialApplication`（或等价的 `Value`+with 专用路径；**不新增 `SelectedDecl::Kind`**），在 `WITH` 节点（`builder_with.cpp:91`）记录：
    - 选中的函数/模板/算子规则（identity 同 T2/T3）；
    - 结果函数型（若可定）；
    - `pending` 仅按 T2 裁定 7（泛型/模板缺型）；普通函数绑定唯一但结果型缺→selected、type 空；
    - 不把 partial 的选择写回被调用点的 `DREF`/`WITH` 子节点以外的记录。
  - 选择顺序按 `partialApplicationOf`：期望函数型优先；`with` 绑定；精确匹配在前、进入在后；命名 `with` in value / `var` with 参数 / 无法绑定 → `Undecided` 或不选，不报；歧义不选。
  - 如果 `partialApplicationOf` 内部对 `when` 不做判定（按现行代码，它在 `partialApplicationOf` 里看的是签名/绑定，不是调用点 `when`），S3 同样不在 partial 处判 `when`；**起票时再复读** `partialApplicationOf` 与 `when` 的交界，若它要 `when` 则按同 oracle 判，不能猜。
  - `with` 的默认值、类型实参、pack 在 partial 上的行为逐条对照 `partialApplicationOf`；不能判的记 Undecided。
- **记录/诊断**：无；`UseSiteKind` 增加是 `typecheck/overload.h` 的形状变化，按 S2 的“改形状先报”登记（不是 `TypedTree` 形状）；若 lead 不同意加 kind，则用 `Value` UseSite 的 `withArgs` 非空 + 无 norm 参数判定，不另开旁表。

### 2.6 rest / with-rest

- **现行**：
  - 普通 rest 与 `with <..ws>` 由 `inlineRestCall`（`builder_rest.cpp:686`）展开；`restTemplate`（`builder_call.cpp:994`）、`fixedCount` 等决定固定参数与 pack；`restBindings_` 防止递归展开；`constas` 默认/实参在展开时去掉（`inlineRestCall:689–740`）。
  - rest 候选在 T2 的 `fitCall` 里仍标 Undecided（`overload_resolver.cpp:443–447`）；with-rest 同。
- **S3**：
  - 只做**绑定/适用性**：固定参数个数、rest 位置、with-rest 的固定 with 数 + pack；对普通 rest，按 `fixedCount = normCount - 1`（或 with-pack 时 `normCount`）检查；pack 的实参型与元素型按 rest 规则；`with-rest` pack 的固定 with 前缀；不满足→不选。
  - **不在 S3 展开 rest 体**：`inlineRestCall` 的展开/`restBindings_`/模板实例化属于 ②；S3 不调 `inlineRestCall`，不建图。S3 选中的 rest 候选的**结果型**只取声明写出的退出型（或已可静态代入的型）；若结果型必须靠展开体/实例化才知道→按泛型/模板的 `pending` 或 selected 且 type 空（按 T2 裁定 7 的泛型/模板口径），不猜。
  - `with-rest`/rest 的 `when`：若需要可变参数的值/类型才能判，T3/T2 的 oracle 可能 Unknown；S3 不把 Unknown 当 no-match。
  - 与名字层 #13 `RestArgumentNotLast` 的分界：S3 的 rest 绑定**不报**该错；名字层/GCT/GIR 仍报；S3 遇到非法位置→不选/Undecided，不复制其诊断。rest 体里的 `PackExpansionNeedsOnePack`（#11）是 ②/③，S3 不碰。
  - rest 的 `with`/`constas` 默认类型在绑定层处理；不调用 `takeConstasValues`（建图侧）。
- **记录/诊断**：无；计数 `typecheck.overload.binding_rest`；结果型缺失的 selected 不写占位型。

### 2.7 计算元素复合、spread、`[]`

- **现行**：
  - S1 已搬：`gct::literalEntersPosition` 及 `gct/literal_entering.*`（`builder_literal.cpp` 的原匿名助手）；已记 resolved 复合/字面量进入；S1-3 scope §1.1 A/§1.2 明确：**unresolved 复合、spread 项、未标 resolved 的 `[]` 留 S3**。
  - builder：`visitDataNode`（`builder_expr.cpp:133`）、`literalDataInType`（`:72–124`）、`compositeLiteralEntersIn`（`builder_literal.cpp:713`）、`compositeEntersIn`（gct 共用）、`visitArrayLiteralWithSpreads`（`builder_rest.cpp:145`）、`spreadItemsOf`/`deferredItemsOf`；`rangeEnteredTypes`/`enteredFormTypes` 已在 §2.2。
- **S3**：
  - 对 S1 未记的 DATA（unresolved `CompositeData`、含 spread 的数组字面量、`[]` 未 resolved）：
    - 先按 S1 的 `expected`/元素记录与 spread 规则定“值型”；spread 的元素型取被 spread 值（数组/元组/stream）的元素型，连接后形成数组/元组型；`[]` 无元素型时保持“无元素”，只当能由位置/后续 append 定元素型时补；
    - 定出型后按 S1 的 `literalEntersPosition`/`compositeEntersIn` 进入位置（不重写其分支次序）；不能定→不记型（miss-safe），进入判定 `Undecided`，不猜。
    - 计算元素复合（如 `[f(), g()]`）的型来自已记元素型/期望；不跑折叠/求值。`[]` 的型若依赖后续 append，S3 的循环/赋值部分读同一事实，不在 DATA 处先塞占位型。
  - spread 的拼接类型/形状若需要 ② 的 pack/实例化才能定→只记可定部分，其余 Undecided；`PackExpansionNeedsOnePack` 不报。
  - 让进入 helper 能读到“复合的 resolved 数据/元素型”，不把计算复合当 literal 常量；`compositeLiteralEntersIn` 的 `resolved()` 门保持；S3 不绕过它。
- **记录/诊断**：无；型记录在 DATA 节点（S1 的 `type` 字段）。

### 2.8 LOOP：`loopExpected`、状态、元素、var-SSA

- **现行**：
  - `visitLoopNode`（`builder_control.cpp:3769`）；循环状态期望/初值/型在 `:3843–3964`；`loopExpected` 约 `:3907`；`collectLoopAppends`（`:6009`，另有 `:5270` 调用）与 `inferLoopStateFromAppend`（`:5954`）从空初值/体尾 append 推状态型；`buildCollectedLoop`（`:5687`）；结果型在 `:4436`/`:4635–4645`；状态/元素名用 `bindHeads`（S1 只记身份、型为空）。
  - `iterableElements`（`:2707`，另 `:3182` 调用）用数组/元组/stream/range/`__iter__` 得元素；`tupleComponentCounts`（`:2611`）处理空间元组/多元素；`var` SSA 状态由 `builder_ssa.cpp`/`ssa_env` 管理；外层 `var` 在体中被写成为 carried 状态。
  - `loopExpected` 依赖消费位置型、状态初值型与循环结果位置；多状态→结果元组；stream 结果；空数组初值由 append 推。
- **S3**：
  - 新增 `loop_types`（纯类型/记录；不建图、不调 builder）：按 builder 的同一分支次序给出：
    - `loopExpected`：单状态取位置型/书面型；多状态取位置元组分量；数组状态取位置数组元素型；初值按进入规则定；不能被状态/位置定的，留空。
    - **状态型**：书面状态型优先；否则初值/期望；空数组/未定初值时用体 append 证据（按 `inferLoopStateFromAppend` 的规则）推；推不出→状态型空，不造占位型。
    - **元素型**：数组→元素；元组/space→分量；stream→元素；range→range 纯类型/`range_nth` 结果（T3 未提供；lead 已裁先 Undecided，§4.2）；自定义 `__iter__`→用 T3 的算子解析结果（同一 resolver、stage 0；需要进入的留给 S3 阶段后）；判不了→元素型空。
    - **carried var / var-SSA**：体中被写的循环外 `var`，按 builder 的 carried/`collectLoopAppends` 规则记入 `LoopFacts.states`（`carried=true`）；类型来自 S1 绑定/写入记录或状态型；无类型→空，不猜。S3 不重建 SSA 图，只记“哪些绑定成了循环状态、状态型是什么、结果型是什么”。
    - **结果型**：单状态→状态型；多状态→元组；无状态→收集元素型（数组/stream 按 builder 的 stream 规则）；stream 结果标 `stream=true`；类型不可定→不写 `TypedNode.type`。
  - 顺序：先走序列与初值（位置由消费点传入）；定状态初型；走体（状态/元素绑定带型）；若状态型依赖 append，先做体尾/append 的类型预扫描，再用推得的状态型重走体（只补型/记录，不重复诊断；S3 的循环部分无诊断）；最后记结果型。重走的计数要标明是事件，避免把一次循环算两次覆盖。
  - **不做**：不生成 loop 图、不分配端口、不推 `loopExpected` 的建图副作用、不实现 `var` SSA 图；只读/记。
- **记录/诊断**：`LoopFacts`（§8-4 的形状）；无诊断；计数 `typecheck.loop.records`、`.states`、`.elements`、`.carried`。

### 2.9 EACH / COMPREHENSION

- **现行**：`visitEachNode`（`builder_control.cpp:3060`）；`buildEachValue`（`:3721`）；元素/空间经 `iterableElements`/`tupleComponentCounts`；EACH 的 element/conditions/body 与结果 join；COMPREHENSION 的 source/guard/body 走相应 `visitComprehension`/`buildCollectedLoop` 路径（S3 起票时逐函数复读；与 `expected_type_loop`/`comprehension_context` 用例对读）。
- **S3**：
  - 记 EACH/COMPREHENSION 的节点 `type`（结果型，join 按 builder 的 element/join 规则）、`expected`（S1 已有）、每个元素名的型（`EachFacts.elements`，按 space 的元素顺序）；space 为元组时按 `tupleComponentCounts` 的分量；stream 源按 stream 元素；range 源按 range 纯类型（T3 未提供，§4.2）。
  - 条件/守卫/体：按 S1 的 `walk` 走；体的期望取 element/结果位置；循环变量/元素绑定带型；EACH 的 results/`buildEachValue` 的 exit 型只在可静态判定时记；需要泛型/实例的→不猜。
  - 解包式 EACH（`let (a,b) in ...` 之类的元素解包）按 §2.10 同一 `UnpackFacts` 记，不另造计数规则。
  - 与 LOOP 共用 `iterableElements`/`tupleComponentCounts` 的纯类型 helper（§3.4）；`__iter__`/`__count__`/`__nth__` 之类走 T3 的算子解析或静态形状，S3 不复制建图器的 `rangeCountGraph_`/`rangeNthGraph_`。
- **记录/诊断**：`EachFacts`（元素型列表/结果型/是否 stream）；无诊断；计数 `typecheck.each.records`。

### 2.10 解包：计数、布局、#17

- **现行**：
  - `TupleUnpackingCountMismatch` 的 GIR 侧 5 处：`gir/builder.cpp:2054`（参数解包）、`gir/builder_control.cpp:3253,3367,4400`（控制/循环/with 等）、`gir/builder_with.cpp:397`（with 实参解包）；GCT 侧 2 处：`gct/builder.cpp:757,889`（声明侧）。D4 #17 归“类型检查（S3 解包）”。
  - `visitAccsNode` 的 `unpackCount`（`builder_with.cpp:324–507`）；`tupleComponentCounts`；解包目标子节点记录了型（S1/some）；builder 在数量不符时依 GIR 位置报 `TupleUnpackingCountMismatch`。
- **S3**：
  - 记 `UnpackFacts`：目标元组的 `count`（书面槽数/`unpackCount`）、目标型、各槽型/布局（哪些是 `_`、哪些嵌套、哪些是叶）；数据来自 S1 的 ACCS/绑定记录与 `tupleComponentCounts` 的纯规则。S3 先确保解包各槽被走/记型，再做数量检查。
  - **D-1220-57 已认**：在检查器 walk 到的解包点（函数参数、循环/EACH、控制、with 实参）报 `TupleUnpackingCountMismatch`（**类型检查侧**），位置与旧 GIR 同源；这 5 个旧 GIR 报点对应的解包点是 S3 要接住的；GCT 声明侧（`gct/builder.cpp:757,889`）不在 S3 报。旧 GIR 侧的删除是 S4 前提，不是“S3 已经删/可删”。若某个 GIR 点只在泛型/rest 体展开后可见，S3 走不到→仍由旧 builder 报，**不声称覆盖**。
  - 不删除任何 GCT/GIR 报点；#17 仍非终态；S4 删层要等 ②/④ 的声明侧/实例体检查接住。S3 交回写清“S3 类型检查侧报的是哪些点、哪些旧 GIR 点仍由 builder 报”。
  - 不把 GCT 的声明侧解包（export 无右值/声明解包数量）混入 S3 报点；不报名字层 `RestArgumentNotLast`。
- **记录/诊断**：`UnpackFacts`；#17 在类型检查侧报，位置按旧 GIR 同名同源；计数 `typecheck.unpack.records`、`.reports`；交回附 #17 报点清单（旧 GIR 5 个报点中 S3 类型检查侧接住哪些、哪些仍留）。

### 2.11 var-SSA、窄化、`??` 非 tagged 重开

- **现行**：
  - var-SSA：`builder_ssa.cpp`（`calleeValueOf:54`、`argumentMayWriteBack:251`、`nameIsSsa:306`）、`ssa_env`、`ssaAssignmentOf`/`pathAssignmentOf`（`builder_operator_writes.cpp`）；S1-3 已记绑定身份/种类/可写，未记 SSA 状态型。
  - 窄化：`collectNullTests`（`builder_control.cpp:1405`）、`nullComparison`（`:1455`）、`isNarrowedName`（`:1499`）、`narrowedValues_`；`visitConditionPickNode`（`:1531`）；S1 已有 `collectNarrowing`/`narrowName`/`walkArm`（T1 的 `type_checker.cpp:1865/1885/1919`）。
  - `??`：`visitTaggedPickNode`（`:948`）；非 tagged 且非 void 的 subject 调 `reopenKnownNotNull`（`:1509`，警告 `KnownNotNull` at `:1523`）；`match` 的非 tagged subject 也调用（`builder_control.cpp:1767`）；`!!` 不重开。S1-3 scope C：subject 非 tagged 时 S1 不记，留 S3。
- **S3**：
  - **var-SSA 状态**：把循环/分支中被写的 outer `var` 作为 LoopFacts 的 carried 状态（§2.8）；记录其写入/读取的型与绑定；不复制 `ssa_env` 的图状态，不实现 SSA 构造。若某个写入使类型只能由 SSA 合并决定，按 S1/S2 的记录与 join；不可定→不记型。S4 读记录后删 `nameIsSsa`/`calleeValueOf` 等。
  - **窄化**：把 `collectNullTests` 的判定在检查器一侧补全：`if`/`match`/`&&`/`||` 的 null 测试、`??` 的 payload 重开后的窄化、`match` 的非 tagged 重开；记录每个臂的窄化名→型（`NarrowingFacts`）；S1 已有的 `collectNarrowing`/`walkArm` 不改语义，只补 `??`/`match` 非 tagged 这两种 S1 明确留下的情形。
  - **`??` 非 tagged**：当 subject 的记录型非 tagged、非 void、且记录型可定（`??` 才重开；`!!` 不），S3 把 subject 视作 `T?`（重开后的型 = 原型的 nullable form）并记录；右臂按 payload 期望走；结果的 plain/chained 判定与 builder `:1006–1018` 同（`payload->unify(fallback)` 或 `entersImplicitly(payload, fallback)`；链式按 `entersImplicitly(subjectType, fallback)`）；不可定→不记。**不报 `KnownNotNull`**（旧 builder 报，S3 只记录；S4 接住警告）。
  - `match` 的非 tagged 重开同样只记型/窄化；静态 match 模式（`StaticMatch*`）是 ③，S3 不碰。
  - `reopenKnownNotNull` 的判定搬入 S3 指的是**事实/记录**；警告报告仍留 builder（§0.3 结论）；S4 删旧时要同时搬警告（S4 前置，不在 D4 20）。
- **记录/诊断**：`NarrowingFacts`、`??` subject 的 reopened type；本段无诊断（#17 见 2.10）；计数 `typecheck.narrowing.records`、`.reopen`；`KnownNotNull` 不报。

### 2.12 D3 捕获与 D5 `captured`

- **现行**（`captures.cpp`）：
  - `captureInto`（`:95`）；`streamReadOnce`（`:35`）判 stream 或“零参且返 stream 的 step function”；捕获处若 `streamReadOnce(nodeTypeOf(origin))`，报 `StreamCaptured`（`:204`），位置为**被捕获值的 origin**：`nodeDraftOf(origin)->nodeOrigin(nodeIdOf(origin))`；
  - `requireCapturedNameWritable`（`:310–330`）在写被捕获名时抛 `ClosureAssignsCapturedName`（`:328`），位置为赋值 origin；
  - `CaptureAfterRecursiveCall`（`:175`）是建图内部不变量，**不搬、不报**；`captureInto` 的其余分析逻辑 S4 随迁出删。
  - 闭包/函数体捕获：S1-3 只记了 binding；`captured` 未记。
- **S3**：
  - 在检查器内做**捕获分析**（`capture_analysis`）：沿函数/模板/lambda 的嵌套，判定一个名字的使用是否跨函数边界捕获外层绑定；记录 use 节点的 `Binding.captured = true`（D5）；同一函数内的使用不算；`var`/局部/参数/循环状态等按 S1 的绑定身份。
  - **`StreamCaptured`**：捕获的值型满足 `streamReadOnce` 等价规则（stream，或零 with/零 norm 且退出型为 stream 的函数）→ 报 `StreamCaptured`，位置=被捕获值的 origin（与旧同）。如果被捕获的值是泛型/未定型的 stream 型，走不到→不报；旧 builder 仍报。
  - **`ClosureAssignsCapturedName`**：对已捕获名字的写（`ASSIGN`）→ 报，位置=赋值 origin（与旧同）；只读不报；写入后仍记录，但检查器报错会阻止 GIR 构建。
  - 函数体覆盖：T1 的 `walkFunction` 对 native/无体/rule/非具体/rest/constas/with-rest/head 类型参数只走条件、不走体（T2 `type_checker.cpp:2540–2552`）；S3 只对**走到的函数体**做捕获分析/报；generic/rest/constas/with-rest 体不报，旧 builder 侧保留（S4 删 `captures.cpp:204/328` 前置，见 §5）。不为了 D3 新增“只走体不报其它诊断”的第二次 walk（会改变检查范围/行为），除非 lead 另批。
  - `CaptureAfterRecursiveCall`：S3 不判、不报；`CaptureAfterRecursiveCall` 仍在 `captures.cpp:175`。
  - 与 S1/S2 接缝：捕获分析用 S1 的 binding 与 S2/S3 的型；不读 `capturedValues_`/`captureOriginOf_`/`streamReadOnce` 源码（可在 gct/typecheck 侧写纯等价判定，属类型规则；`streamReadOnce` 是纯函数，可移/共用到 gct，避免两份）。
- **记录/诊断**：`Binding.captured`；D3 两条（检查器）；计数 `typecheck.capture.uses`、`.stream_reports`、`.write_reports`；交回写“哪些函数体未走→仍 builder 报”。

### 2.13 D2/D5 记录形状（D-1220-57 已批，记录型）

- 不另开并行表；在既有 `TypedTree` 记录模型上加可选事实（由节点 id 挂），`Binding` 加 `captured`。建议最小形状（具体字段名 S3-3 定，先报批）：
  - `LoopFacts`：`states`（每个 `{declaration, type, stated, carried}`，按 builder 的状态/carried 顺序）、`elements`（每个元素/循环名对应的型，按 GCT 元素顺序）、`stream`（结果是否 stream）。结果型仍用 `TypedNode.type`，`loopExpected` 用 `TypedNode.expected`，不重复存。
  - `EachFacts`：`elements`（型列表，按 space 元素顺序）、`stream`；结果型/期望用 `TypedNode`。
  - `UnpackFacts`：`count`、`targetType`、`componentTypes`（按槽位）。
  - `NarrowingFacts`：每个臂的 `{name, type}` 列表；`reopened` 的 subject 型（`??`/`match` 非 tagged）；`after`/`else` 分支的窄化事实。
  - `Binding.captured`：bool。
- 形状若超过“可选事实”范围、或需要新节点类型/新 `SelectedDecl::Kind`，**先停报 lead**；不增 Kind（裁定 5）。

---

## 3. 与 S2 记录/旧 builder 的关系和改动面

### 3.1 保留（不动）

- S2 的 `UseSite`/`Candidate`/`Resolution`、`resolveOverload`（stage 0 的核心、候选收集、`when`/`constas`、`pending`/歧义/无匹配）；T2 的 `ConditionOracle`/`ConstOracle`/`TypeOracle` 接口与最小实现；T3 将补的身份/类型层部分不在 S3 重写。
- `gct/literal_entering.*` 与 `gct::literalEntersPosition`/`compositeEntersIn`（S1 已共用）；`entersImplicitly`；`StaticFuncTypeResolver`；`TypeOracle`/`ConditionOracle`/`ConstOracle`。
- 旧建图器：`visitLinkNode`/`visitAccsNode`/`visitLoopNode`/`visitEachNode`/`visitDataNode`/`visitTaggedPickNode`/`captures.cpp` 等全部保留；S3 不翻读点、不删旧、不改 `expectedValueType_`。
- `TypedTree::Binding` 的 kind/declaration/writable（S1）；`SelectedDecl` 现有 Kind；`ResolvedOperator` 的 T2 字段（T3 填，S3 补）。
- S4 才消费：S3 的记录只为 S4/②/③ 的切换/删除做底；S3 不声称行为已切换。

### 3.2 搬移/共用（一处规则，不两份）

- **进入规则**：builder 的 `enteringTypes`（`builder_call.cpp:1660–1759`）与 S3 的普通调用阶段 1/2 必须共用一份纯判定；建议新增 `gct/argument_entering.*`（或扩 `gct/literal_entering`），把无副作用的型判定（字面量/复合/rank-zero/range/stream/`T?`/`T!`）从 builder 提出，builder 的 lambda 改为调用；S3 调用同一份。builder 的图构造/诊断/manifest 不进 helper。
  - `compositeLiteralEntersIn`（`builder_literal.cpp:713`）保留其 builder 侧 `node`/`dataIndex` 门；其中纯的 `compositeEntersIn` 共用；S3 只对 `resolved()` 复合用它。
  - `rangeEntersArray`（`:234`）需要 range 值/数组类型；由 T3 的候选源给出（§4.2），不把 `readRangeConversion`/`preludeOperatorOverloadsOf` 的图读取搬进 S3。
  - `adaptLiteralOperands`（`builder_literals.cpp:170`）、`rangeEnteredTypes`（`builder_literal.cpp:266`）、`enteredFormTypes`（`:321`）的**类型部分**也建议提出共用；builder 仍负责节点构造/拒绝诊断；S3 只算型。若第一步只做 `enteringTypes`，则后三者至少抽类型判定，不能各写一份。
- **循环/元素/解包的纯型判定**：`iterableElements`（`builder_control.cpp:2707`）/`tupleComponentCounts`（`:2611`）/解包计数的纯 type 部分可提为共享 helper，供 `loop_types` 与 builder 同用；带图/实例/诊断的部分留 builder 至 S4。`rangeCountGraph_`/`rangeNthGraph_` 不搬；range 纯类型 T3 未提供，按 §4.2 先 Undecided（lead 已裁）。
- **`streamReadOnce`**：是纯类型判定（`captures.cpp:35`），D3/S3 与 builder 可共用（放 gct/typecheck 可包含处）；避免 S3 写第二份并以注释维持等价。
- **`captures.cpp` 不动**：S3 的捕获分析是新位置；S4 才把 `captures.cpp` 的判定迁出、删 `:204/:328` 两处报告，并在 S4 验证“同源、同位置、无双报”。
- **`builder_call.cpp` 的 stage loop / `accepts`**：S3 只读对照，不重写；共享的只有纯进入规则。`accepts` 的 `T?`/T! 与 with 默认由 builder 保留；S3 的 resolver 只复现其选择语义。
- **一句话**：能无副作用提出的纯判定共用（S1 先例）；带图、带实例、带诊断、带 builder 状态的部分留在旧建图器至 S4；不新增第三份。

### 3.3 文件/函数改动面（初估）

| 文件（e946 / T3 46d9 预读；T3 落点后复点） | S3 改动 | 票 | 说明 |
|---|---|---|---|
| `src/compile/include/camel/compile/gct/argument_entering.h`（新） | 纯进入/重试类型判定声明 | S3-1 | 与 builder 共用；具体文件名 S3-1 定，原则是不重写 |
| `src/compile/src/gct/argument_entering.cpp`（新） | 上述实现（含 range/stream/composite 纯部分） | S3-1 | 不诊断、不建图 |
| `src/compile/src/gir/builder_call.cpp` `:1660–1759` | builder 的 entering lambda 改调共用 helper；行为不变 | S3-1 | 若共用提取有行为差→停报；不动 stage loop/`accepts` 的其它逻辑 |
| `src/compile/src/gir/builder_literal.cpp` `:234–264`,`:321+`、`builder_literals.cpp:170–235` | 纯类型判定改调共用；节点/诊断仍留 builder；含 `adaptLiteralOperands` 的纯类型部分（初配由 S3-1 使用） | S3-1 | 先复读再改；`isFoldedOperator`/`compareExact` 不改，`isFoldedOperator` 只读调用 |
| `src/compile/src/typecheck/overload_resolver.cpp`（T2 新；T3 已改 +250，行号复点） | S3-1：初配 + 阶段 1/2 + 算子重试；S3-2：绑定接入、rest/with-rest/partial；不复制候选层 | S3-1/S3-2 | 现有 stage 0 不重写；T3 的 identity/oracle 衔接 |
| `src/compile/src/typecheck/overload.h`（T2 新，`UseSite`/`Resolution`/`ArgView`；T3 未改） | 绑定结果字段按需；partial 优先用现有 `Value`+`withArgs` 记录，若 S3-2 确认必须新增 `UseSiteKind` 则开工首步报（D-1220-57 未含此形状）；`Resolution` 可选 stage/result；不增 `SelectedDecl::Kind` | S3-2 | 形状变化先报；不另开 identity 旁表 |
| `src/compile/src/typecheck/overload_binding.h/.cpp`（新） | 命名/默认/with 补全/rest 适用性；纯函数，无诊断 | S3-2 | 单测可在后续加；不调 builder |
| `src/compile/src/typecheck/type_checker.cpp`（T3 已改 +411；T2 旧点 `walkData:1747`、`walkLink:2056`、`walkLoop:2212`、`walkRepetition:2260`、`walkFunction:2540`、`recordResolution:806`，起票复点） | 调绑定/阶段；补 `walkData` 计算复合/spread/`[]`；`walkDRef`/`walkWith` partial；循环/EACH/解包/窄化/`??`；捕获/D5；D3/#17 报告 | 各票 | 不改变现有 S1/S2 记录；`walkFunction` 过滤不扩 |
| `src/compile/src/typecheck/loop_types.h/.cpp`（新） | 循环状态/元素/`loopExpected`/EACH/解包纯型与记录 | S3-3 | 不建图、不读 builder 表 |
| `src/compile/src/typecheck/capture_analysis.h/.cpp`（新） | 捕获边界、stream 判定、写被捕获名；D3/D5 | S3-4 | 不读 builder 捕获表；不报 `CaptureAfterRecursiveCall` |
| `src/compile/include/camel/compile/gct/typed_tree.h` | D2 可选事实 + `Binding.captured`（D-1220-57 已批，记录型）；`ResolvedOperator` 不重定义 | S3-3/S3-4 | 不增 Kind；不另开平行表 |
| `src/compile/src/gir/builder_call.cpp` 的 `adaptLiteralOperands` 初配、stage loop | 初配归 S3-1（D-1220-57 fallback；T3 只 stage 0）；S3 只在检查器用共用纯类型，不改 builder 的初配调用顺序/stage loop | — | S3 的初配记录见 §2.2；builder 的节点构造/拒绝仍在原位 |
| `src/compile/src/gir/builder_control.cpp`、`builder_with.cpp`、`builder_ssa.cpp`、`captures.cpp` | **0 改动**（`builder_with.cpp` 的 `visitAccsNode`、`builder_ssa.cpp:360–365` 均留 S4/D8） | — | 共用 helper 需要时通过 gct 头调用；不翻读点 |
| **T3 已改、S3 只读依赖**：`condition_oracle.*`、`overload_candidates.*`、`candidate_source.h`、`type_oracle.cpp`、`gir/builder.h` | **0 改动**（T3 完成 `ResolvedOperator`/oracle/候选；S3 不改身份、不补候选、不改类型 oracle） | — | 若发现必须改，先报 lead；不把调用点名字跳过半/算子 DREF 值拉进 S3 |
| `src/compile/CMakeLists.txt` | 0（新 `.cpp` 随 `GLOB_RECURSE CONFIGURE_DEPENDS` 入单元） | — | 与 S1-3 相同 |

- 估算：S3-1 ~700–1000 行（其中共享搬移 ~300–500）；S3-2 ~800–1100；S3-3 ~900–1300；S3-4 ~450–650；合计约 **2850–4050** 行。S3-3 最大；若 S3-3 超过 1.5 倍，先报 lead 再决定第 5 票。
- 不写 `src/` 的测试/探针到仓库；S3 实现票可加目标用例（按 `agents/test.md`），但本零构建计划不新增用例、不改 golden/baseline。

### 3.4 共用机制的取舍（按 `agents/refactor.md`）

- **共用**：进入/重试的纯型判定、`streamReadOnce`、`iterableElements`/`tupleComponentCounts` 的纯 type 部分、解包计数的纯 type 部分——这些规则在 S4 前同时被 builder 与检查器需要，必须一处实现（S1 的 `literal_entering` 先例）。
- **保留到 S4**：带图构造、实例化、诊断、`ensureFunctionBuilt`/`inferTypeOf`、`expectedValueType_`、`operatorOverloads_`/`operatorTemplates_`、`captures.cpp` 的捕获接线/三处报告；S3 不把这些“搬进检查器”当作已完成。
- **新位置**：绑定、循环/EACH 的事实、捕获分析、D3 报告、D5 标志是 S3 的新 owner；S4 读它们删旧，故 S3 不再在 builder 新加 fallback/第二份逻辑。
- **拒绝的方案**：S3 从 builder 回调/读 `compile_graph_ptr_t`；S3 复制 `enteringTypes`；S3 把算子解析器再包一层“名字/候选”选择；S3 直接调 `captures.cpp` 的 `streamReadOnce`/`captureInto`；S3 在检查器里建图/实例化来取型；S3 把 `KnownNotNull` 双报；S3 把 `isFoldedOperator`/`compareExact` 改动或替换。使用 `agents/refactor.md` 的“一处事实一处实现”，不再新增过渡层。

---

## 4. 与 S2 T3 的边界、算子身份、旧 `visitAccsNode` 裁定

### 4.1 T3 与 S3 的分界（T3 交回后的实际）

| 项 | T3（S2 4/4，交回 `46d9de4668`） | S3 |
|---|---|---|
| 候选收集/层序/`when`/`constas`/歧义/无匹配 | 已做（算子候选接线、规则/`exactFor` 具体性、`!=`、下标读、复合写、枚举构造/匹配、`typeof` 收口） | 不重做；只消费 |
| 第一次解析（含折叠算子的初始字面量适配） | **只到 stage 0；未做初配**（`fe2-s2-t3-notes.md` §7.2、§8） | **S3-1 做初配**（只读 `isFoldedOperator`，不改）+ 失败后重试；同一 T3 resolver；见 §2.2 |
| 失败后的字面量适配重试、range、tagged form | 不 | 是（按 builder 顺序）；调 T3 的规则解析 |
| 普通 stage 1/2 | 不 | 是 |
| 命名/默认/with 补全/类型实参/pack/rest/partial 的**绑定** | 不；with 默认/with 类型实参/partial 仍 Undecided | 是（stage 0 之前统一 binding，S3-2） |
| 绑定后的规则适用性（`resolveForCall`、`when` 读默认值） | 是 | 传给 T3；不自己选 |
| `ResolvedOperator` 身份字段 | **已做**（URI/`OperId`/rule index/negated/group/规则实体/native/result `funcType`） | 只补因初配/stage 1/2/绑定才定的结果/`funcType`；不改身份 |
| `ConditionOracle` 的 `!`/`&&`/`||` | **已按身份**；调用点名字跳过半未做（C-1216-254/T3/S4） | 不新增按名识别；用 T3 的同一 oracle |
| 预置 range/iteration 类型（`range->array`、`range_nth`、range 值型） | **交回未提供**（§4.2） | 用于 `rangeEnteredTypes`/EACH range；不能读图/复制 `readRangeConversion`；先 Undecided（lead 已裁不闭） |
| 枚举/静态 match/`typeof` | T3/③；S3 不碰 | S3 不碰；不新增 Kind |
| 结果型/`pending` | T3 的 stage 0 结果型；T2 裁定 7 | S3 初配/阶段 1/2 重算候选的结果型；普通缺型→selected/type 空，泛型→按 pending |
| `operatorCandidates` 覆盖与算子测试 | T3 | S3 只加初配/进入/绑定后的覆盖；不修改算子候选层序 |

**T3 交回后的初配归属**：T3 只到 stage 0，未做 `adaptLiteralOperands(..., false)` 初配（`fe2-s2-t3-notes.md` §7.2/§8）。按 D-1220-57 的 fallback，**S3-1 拥有初配**（折叠算子；只读调用现行 `isFoldedOperator`，不改）及失败后三次重试。S3 用同一 T3 resolver；初配/重试与 builder 同条件、同顺序；T3 不再补，两边不能各做一套。初配改型时覆盖该节点 stage 0 最终记录、计数单列；初配会触发 builder 拒绝时 S3 不选/不报（口径见 §2.2）。

### 4.2 T3 应给 S3 的两个“只读输入”（交回核对）

1. **算子身份**：**T3 已交回完成**。`ResolvedOperator` 全字段由 `resolveOverload` 填入并写入节点记录（`fe2-s2-t3-notes.md` §7.2）；`ConditionOracle` 的 oracle 半已改为按身份。调用点 `isOperatorUse`/`walkDRef` 的名字跳过半仍在（known remaining，归 C-1216-254/T3/S4），不影响 S3 消费已选身份。S3 不再补身份、不写新 oracle；`ResolvedOperator.funcType` 的稳定性以 T3 交回为准，S3 保留/按 T3 返回写入。
2. **range/iteration 类型**：**T3 交回未提供**。S3 的 `rangeEntersArray` 与 EACH/LOOP over range 需要 range 值型、`range->array` 数组型、`range_nth` 结果/`range_count`；这些在 builder 里来自 `preludeOperatorOverloadsOf("range_nth"...)`/`kRangeToArray` 的**图**（`builder_literal.cpp:144–217`）。S3 不能读图或复制 `readRangeConversion`。T3 交回没有 range 纯类型查询。按 §8-7 的 lead 已裁：
   - S3-1 的 range entering 与 S3-3 的 EACH over range **先记 Undecided**，在交回单列“range 未覆盖”；不读图、不按名字复制 `readRangeConversion`。
   - **不首票闭 range，不授权从 prelude 声明/类型 oracle 取签名**；以后要闭 range 时另报，由决策者裁（T3 补纯类型或另一票）。

这两项是 S3 能否覆盖“range entering / EACH over range”的前置；第一项已解决，第二项仍开；见 §4.4 风险与 §8-7。

### 4.3 C-1216-254 的“按算子身份识别”定在哪

- **字段与 stage 0 的规则级身份识别 = S2 T3**：`ResolvedOperator` 是 T2 加在 `gct/typed_tree.h` 的可选载荷（`group`/`ruleIndex`/`uri`/`OperId oper`/`funcType`/`ruleEntity`/`declaration`/`native`/`negated`）；**T3 交回已写全**（经既有 `Resolution`/`SelectedDecl`，未新开旁表），并让 `ConditionOracle` 按身份判。**不是 S3 定，也不是 S4 定。**
- **S3 = 补因初配/进入/绑定而未定的算子记录**：T3 只做 stage 0；对需要 stage 1/2、绑定或折叠算子初配的调用，S3 用同一 T3 解析器重算/重试，最终记录以 S3 为准（identity 字段原样来自 T3，结果型/`funcType` 按 T3 返回）。S3 不重新定义 group/rule/`OperId`，不新建第二身份表，不做“检查后纯查询”。
- **S4 = 消费**：S4 翻读点读同一记录；C-1216-254 的翻/折叠实现在 S4 之后或 FE-2 ③ 的统一求值器，按 `ResolvedOperator` 身份调用 kernel；S3/S4 **不修改 `isFoldedOperator`/`compareExact`**（D-1220-47），C-1216-254 也不得把这两个名字判定当成新的折叠入口。常量折叠/内核调用不在 S3 记录切片。
- **oracle 的名字识别**：**T3 已删按名分支，oracle 半满足**（`fe2-s2-t3-notes.md` §7.2/§8-4）；`ConditionOracle` 现按 `ResolvedOperator` 身份判 `!`/`&&`/`||`，未知条件保持 Unknown。**调用点跳过半未满足**：`isOperatorUse`/`walkDRef` 在无 `operRef` 时仍按 operator group 名字识别（D-1220-54 调用点半），归 C-1216-254/T3/S4。**S3 不补调用点半、不改身份、不新增按名识别**；S3 的默认 `with` 值只作为 `ConstantBindings` 喂给 T3 同一 oracle。S4 不得声称“去名已关”。
- **结论一句话**：**per-operator 身份由 S2 T3 立字段、写 stage 0、接 oracle；S3 补初配/stage 1/2/绑定后的记录；S4 消费；C-1216-254 的折叠实现在 S4/③ 之后，不在 S3。旧 `visitAccsNode` 裁定不变。**

### 4.4 T2/T3 接缝风险（S3 起票前逐条核）

1. **T3 已交回、未落批 31**：S3 不能从 T2 `ef2a649c96` 起；等 T3 落定、lead pin 新基后 rebase。T3 已改 9 文件（见 §3.3 末行与 `fe2-s2-t3-notes.md` §7.1）；S3 的 line 需复点。`ResolvedOperator` 与 oracle 身份已交回，不停报；range 纯类型仍缺（§4.2）。
2. **初配/重试的归属（已按 fallback 定）**：T3 只 stage 0、未做初配（`fe2-s2-t3-notes.md` §7.2）。S3-1 做初配 + 失败后重试；两边不能各做一套。初配改型时 S3 以同一 T3 resolver 重算并覆盖该节点最终记录，T3 stage 0 计数事件不回滚、S3 单列；初配会触发 builder 拒绝时 S3 不选/不报，由旧 builder 拒绝。**lead 已认 T3 不补（已冻、5/5 票）；S3-1 初配不走回头。**
3. **`with` 默认/with 形参**：T3 交回对 with 默认/with 类型实参/partial 仍 Undecided，未内部补；S3-2 统一补 named/default/with/rest/partial，T3 只收补全后的实参。builder 的算子 `resolveGroupedCall` 内部补 with 默认/`T?`/`T!`（`builder_operators.cpp:1358–1393`），普通调用在外面补（`builder_call.cpp:2379–2381`）；S3 只复现其选择语义，不重复补。
4. **range 类型来源（T3 未提供；lead 已裁）**：S3 的 range 进入/EACH over range 按 §4.2 先 Undecided，不能读图/复制 `readRangeConversion`；**不授权从 prelude 声明/类型 oracle 取签名**，不首票闭 range；要闭时另报决策者（T3 补纯类型或另一票）。
5. **结果型/生命周期**：T3 交回已填 `ResolvedOperator.funcType` 并称一次写满；S3 保留/按 T3 返回值写入，不缓存临时指针。T3 的候选 `resolveForCall` 若每次新建 `FunctionType*`，T3 交回的稳定持有需在 S3-1 首步核对；S3 的重试结果型同理。S3 不另开 result 旁表。
6. **`pending` 与 D8**：S3 阶段 1/2 可能选中一个 T1/D8 无法推退出型的普通函数（例如体依赖未走的泛型）；按裁定 7，普通函数 = selected + 无 type + pending=false；泛型模板/缺绑 = pending=true。S3 不能为了补型去调 builder/`ensureFunctionBuilt`；D8 的 `body_pair` 事实只读。
7. **D8/`ensureFunctionBuilt`/旧 builder**：S3 不建图、不调 `ensureFunctionBuilt`/`inferTypeOf`；T3 也不应调。T3/ S3 的记录不影响旧 builder 的选型；S3 行为零变。若 S3 记录与 builder 选择不符，S3 无名；S4 才会暴露。S3-4 用计数/对照探针对账，不把差异当通过。
8. **枚举/`!=`/下标**：T3 的 `!=` 规约、下标读、复合写、枚举构造/匹配（不选 overload）在 S3 不重做；S3 只用记录。`SelectedDecl::Kind` 不变（无 `EnumVariant`）；S3 不因 partial 增 Kind。
9. **`when` 的默认值**：T2 的 `knownFor` 只读写出的 with/`constas` 值；S3 补默认后必须把默认值送 `ConstantBindings` 并让 T3 的 oracle 看到，否则“默认 + when”的候选会被 T3 误记 Undecided 或 S3 误选。若默认值不是字面量、但 T3 的 oracle 可以读 `constas` 默认，需在 binding 层给值；不可定→Undecided。
10. **诊断首报/多报**：旧 GIR 首错即停；S3 检查器可能报多条/先报 D3/#17，见 §7.3。这不是 T3 的代码缝，但 S3-4 的读数要按同一口径与 lead 对账。

---

## 5. D4 20 条与 S3 的验收关系

> D4 表 `D:\Temp\c1216-218-d4-table.md` 现状：20 条均**非删/非终态**；目标层分布：类型检查 11、名字层 4、③ 2、FE-5 1、模块装载 1、前端/GCT 深度限 1。S2 本片 0 删/0 移动。S3 仍不做任何删除；下表只写 S3 的“记录/报告/前置”贡献。

| # | 诊断 | D4 目标 | S3 做什么 | S3 不能声称/删除前置 |
|---:|---|---|---|---|
| 1 | `CollectionKeyNotAllowed` | 类型检查（集合键/实例） | 不做 | ②/④；S3 不碰 |
| 2 | `ConstasValueNotConstant` | 类型检查（constas 适用/求值） | S3 绑定时补 `constas` 默认/已知值，送 `ConstantBindings`；**不报**该诊断 | ②/④；S3 不报 |
| 3 | `DimensionMismatch` | 类型检查（extent/维度） | 不做 | ②/④；S3 不碰 |
| 4 | `DuplicateParameter` | 名字层 | 不实现名字层；partial/with 绑定只记，既存名字层/旧 builder 仍报 | **S4 删层前置**：名字层覆盖生成名/`with` 实参等后删 GCT+GIR 两侧；S3 不使之前置成立 |
| 5 | `ExpressionNestedTooDeep` | 前端/GCT 深度限（非类型检查） | 不做 | 待实测；S3 不碰 |
| 6 | `ImportedModuleHasErrors` | 模块装载 | 不做 | 模块装载票；S3 不碰 |
| 7 | `InvalidTypeArgument` | 类型检查 | S3 进入/绑定可能遇到类型实参，但只按 T2/T3 解析；**不报** | ②/④；S3 不报 |
| 8 | `LambdaParameterWithoutType` | 类型检查 | S3 不扩大 lambda 体检查；不报 | ②/④；S3 不碰 |
| 9 | `LiteralNotRepresentable` | 类型检查（字面量进入） | S3 进入的共享 helper 只算型，**不报**该诊断；builder 仍报 | ②/④；S3 不报 |
| 10 | `OperatorOverloadInvalid` | 类型检查（重载/`!=`；GCT 声明形状另核） | T3 的算子候选/`!=` 归 T3；S3 只做进入/绑定后的记录；**不报** | T3/后续；S3 不报，不拆归 |
| 11 | `PackExpansionNeedsOnePack` | 类型检查（rest/pack；**②/③**） | **不因 S3 的 rest 绑定而进 S3**；S3 不报；D4 草稿“move into S3”不采用 | ②/③ 接住后删两份（GCT+GIR）；S3 只做绑定/适用性，不做 pack 展开检查 |
| 12 | `Redeclaration` | 名字层 | 不做；S3 不报 | **S4 删层前置**；GIR 7 处含函数/泛型/局部/导入/native 实体；名字层覆盖后删两份；S3 不使之前置成立 |
| 13 | `RestArgumentNotLast` | 名字层 | S3 的 rest 绑定不报；非法位置→不选/Undecided；GCT 半/GIR 半（含 with）仍由原层报 | **S4 删层前置**；名字层覆盖 GCT 半与 GIR 半（含保留 spread/with）后删；S3 不使之前置成立 |
| 14 | `StaticMatchPatternCannotMatch` | ③ | 不碰；`??`/`match` 非 tagged 重开不是 static match 模式 | ③ 接住后删 GCT+GIR；S3 不报 |
| 15 | `StaticMatchUnreachableCase` | ③ | 不做；S3 不报 | ③ 接住后删；S3 不报 |
| 16 | `TaggedTypeNesting` | 类型检查 | S3 的 `??`/`match` 重开不使用嵌套 `T??` 为合法；不报 | ②/④；S3 不报 |
| 17 | `TupleUnpackingCountMismatch` | 类型检查（解包；**S3**） | **S3 记 `UnpackFacts`；在类型检查侧报**（检查器走到的解包点，对应旧 GIR 5 个解包报点），位置同旧 GIR；GCT 声明侧（`gct/builder.cpp:757,889`）不报 | 仍**非终态**：GCT 声明侧与 ②/③ 展开后的解包未全接；S3 不删 GCT/GIR 任一侧；S4 删 GIR 侧须等 ②/④；见 §8-5 |
| 18 | `TypeFunctionNotApplicable` | 类型检查（类型函数；**②**） | 不碰 | ② 接住后删；S3 不报 |
| 19 | `UnresolvedReference` | 名字层 | 不实现名字层；S3 的 partial/with 不报；GCT `using` 保留 | **S4 删层前置**：名字层接住值/算子/静态引用后只删 **GIR 侧**；GCT `using` 不作删除对象；S3 不使之前置成立 |
| 20 | `UsesPromiseViolated` | FE-5 | 不做 | FE-5 接住后删；S3 不碰 |

- **#21 `ValueWhereTypeRequired`**（20 外）：不属 S3。
- **名字层 4 条**（#4/#12/#13/#19）：S3 的记录（命名/with/rest/partial）帮助名字层知道“哪些调用形状/生成名是合法数据”，但**不实现名字层、不使删层前置成立**；S4 删除必须另等名字层票，且 `with`/②/③ 展开后的名字也需覆盖。
- **③ 两条**（#14/#15）：S3 的 `??`/`match` 非 tagged 重开是运行时值的重开，不是 static match 模式；T3 也不应把 static match 归 S3。
- **#11**：S3 **不接管**；`PackExpansionNeedsOnePack` 的 GCT/GIR 都在 rest/pack 语义（②/③）；S3 只绑定 rest/with-rest，不展开，不报。
- **D3 两条**（`StreamCaptured`/`ClosureAssignsCapturedName`）在 20 条外：S3 报（只走到的体）；S4 才迁出 `captures.cpp:204/328`；`CaptureAfterRecursiveCall` 留 builder。
- **#17 S3 报点与删除口径**：D4 说“S3 解包 + 类型检查接住后删 GCT+GIR 两份”，但 S3 只走到非 generic/rest 的函数体与已记录的 ACCS；GCT 声明侧与泛型/rest/实例体展开后的解包不在 S3。因此 S3 的“接住”是**部分**：S3 报到的 GIR 点可由 S3 接；未报到的 GIR 点与 GCT 侧仍留；删除要等 ②/④ 的类型检查接住，**S3 不删**。
- S3 交回时应附本表“S3 实际报点/记录点/未覆盖点”的逐条更新；不得把“计划做”写成“已做”。

---

## 6. 票、读数、里程碑

### 6.1 票与依赖

| 票 | 内容 | 依赖 | 估算 | 构建读数 |
|---|---|---|---:|---|
| **S3-1（1/4）** | 阶段 1/2 普通调用 + **算子初配**与失败后重试 + 计算复合/spread/`[]`；共用进入/初配/重试纯判定从 builder 提出；记录型/计数 | T3 落定；S3-1 初配归 S3（T3 只 stage 0，lead 已认不补）；共享搬移先做、0 差证明；range 按 §4.2 先 Undecided（lead 已裁不闭） | ~850–1200 | 1 Release + 点名计划 + **整树 fast** + 快照 |
| **S3-2（2/4）** | 绑定：命名/默认/`with` 默认/类型实参/pack/with-rest/普通 rest/partial；`when` 默认值；`UseSiteKind`/`overload_binding` | S3-1 | ~800–1100 | 1 Release + 点名计划 + 快照 |
| **S3-3（3/4）** | LOOP/EACH/COMPREHENSION、解包、var-SSA、窄化、`??` 非 tagged；D2 记录形状；#17 类型检查侧 + 解包记录 | S3-1/S3-2；D2/D5 记录形状（已批）；range 元数据（T3 未提供，lead 已裁先 Undecided） | ~900–1300 | 1 Release + 点名计划 + 快照 |
| **S3-4（4/4）** | D3 捕获、D5 `captured`、计数收敛、临时探针撤除、D4 状态表；整树 fast 层 | S3-1–S3-3 | ~450–650 | 1 Release + 点名计划 + 快照 + 整树 fast |
| 合计 | | | ~3000–4250 | 4 Release |

- 4 票已认（D-1220-57；第 5 票先报）。若 S3-3 的循环/状态推断超出上限，或 D3/D5 需要单列，先报 lead 申请第 5 票（预计拆“循环/SSA”与“EACH/解包/捕获”或“D3 收口”）；不自行加。S3-1 的初配归 S3 后估算上调；若实际超过 1.5 倍先报。
- S3-1 的共享搬移若出现行为差，**先停**（可能是搬移不忠实）；不计为通过；修正后再走本票。共享搬移与 S3 逻辑尽量分提交/分小步，便于 bisect。

### 6.2 每票读数

**共同**：
- 构建照 S2：构建机 Release；每票 1 次；点名计划用 `<本票起点 build> vs <本票 build>` 的同计划同 fast 层读数；`[SUMMARY]` 原文、`fail` 不增、无新崩。只有提交尖有读数（lane 工具量的是提交）。
- 点名计划前后 `fe-snapshot take --plan ...`（仓库外目录），`compare`：图/输出/诊断 0 意外 diff；S3 移动的诊断（D3/#17）逐例列（§7.3）。S3-1 的共享搬移必须先得 0 diff，再做 S3-1 逻辑。
- **确定性（D-1220-57）**：每票对多错程序（模块装好/实例化后）用同一 Release、同一输入跑**两次**，两次诊断名、顺序、位置及完整 stdout/stderr **逐字节相同**，`diff` 为空；这是每票验收项，不是只 S3-4。单错例仍按 §7.3 的 0 差；多错首报/条数允许与旧 builder 不同。
- 计数：同一 Release 安装用 `--time-phases`/探针（不占构建票）读 `typecheck.overload.*` 等；事件数不是去重节点；对“selected 增加/undecided 减少”给绝对值与口径，不把 0 当覆盖证明。
- **整树 fast**：S3-1 在共享搬移/初配后读一次整树 fast（同一 Release；对照 lead pin 的 fast 红账逐名，0 新红/0 崩）；S3-4 退出时再读一次。S3-2/S3-3 不跑整树，只点名计划。**不跑 slow/all**；不把 `-Tier fast` 的 skip 算绿。
- 不加/改 golden、`known_fail`、`baseline.json`；目标负例若需要在已有计划里加条目，按 `agents/test.md` 同票落；本计划本身不加。

**点名计划**（全部在 `test/plans/feat/` 下；以实际存在的 `.plan.toml` 为准；运行层 `fast`，slow 条目不计）：
- **S3-1**：`compile/expected_type_through_calls`、`compile/literal_context`、`compile/contextual_empty_array`、`compile/collections`、`compile/conversions`、`compile/range_as_array`、`compile/comprehension_context`、`compile/operators`、`compile/equality`、`compile/rulesets`、`compile/rules_angle_args`、`compile/stream`、`compile/module_operators`、`compile/spread_literal`、`compile/join`；**同一 Release 另读整树 fast**。
  - **S3-1 重点用例（现有）**：`compile.literal_context/context.operand_out_of_range`（算子初配会拒绝；旧 builder 仍报，S3 不选/不报）、`compile.expected_type_through_calls/expected.parameter_holes`（计算复合）、`compile.contextual_empty_array/context.all_literal`（`[]`）、`compile.spread_literal/array_spread`、`array_spread_runtime_length`（spread）、`compile.range_as_array/range.as_array`、`compile.stream/stream.range_value`、`stream.range_value_map`（range→stream 阶段 2）、`compile.module_operators/operator_in_declaring_module`、`compile.operators/tensor_add_assign`、`compile.equality/equality.negates_the_whole_comparison`、`compile.join/join_stream_spread`。range 未由 T3 提供时，range 两例先按 §4.2 记 Undecided 并单列。
- **S3-2**：`compile/param_defaults`、`compile/with_defaults`、`compile/with_arguments`、`compile/with_overloads`、`compile/function_values`、`compile/function_value_positions`、`compile/rest_params`、`compile/call_arity`、`compile/call_syntax`、`compile/when_overloads`、`compile/overload_guard`。
- **S3-3**：`compile/expected_type_loop`、`compile/loop_value_stateless`、`compile/loop_value_states`、`compile/loop_filter`、`compile/state_escape`、`compile/ssa_lowering`、`compile/var`、`compile/tagged`、`compile/nullable_assign`、`compile/array_alias`、`compile/blockscope`、`compile/comprehension_context`、`compile/lambda_tuple_param`、`compile/collections`、`compile/spread_literal`。
- **S3-4**：`compile/capture_order`、`compile/var_closure`、`compile/escapes`、`compile/lambda_inference`、`compile/var_param_alias`、`compile/var_param_function`、`compile/refwrite`、`linear/closures_and_state`；以及**整树 `test/plans` 的 fast 层**（同一构建；`node test/tools/run-tests.mjs --tier fast`/等价；对照 lead pin 的 fast 红账逐名，slow 跳过不计；不拿 skip 当绿，不声称 slow/all）。
- 计划若在某票起点已红（非 S3 引入），交回写明“基已红”；不把新红混进去；目标负例（D3/#17）单列“由 checker 报”的证据，不以计划全绿代替。

**每票的验收增量**：
- **所有票（含）**：多错例同一输入两次运行逐字节同（§7.3）；单错例 0 差；点名前后快照。下列增量另加：
- S3-1：`stage1_selected`/`stage2_selected` 有非零；`undecided_stage` 在点名计划上下降或转为 `selected`；stage 2 只在 stage 0/1 确定无匹配后出现（计数/抽样核对）；`initial_adapted_selected` 有非零且与 builder 的初配结果一致（抽样/对照探针）；共享搬移 0 图差；**整树 fast 对照 lead pin 红账逐名 0 新红/0 崩**。
- S3-2：`binding_named/default/with/partial/rest` 计数非零；点名计划中因绑定而 Undecided 的桶归零或列出剩余；partial/with-rest/rest 的 selected 型/空型符合口径；无新红。
- S3-3：`loop/each/unpack/narrowing` 记录计数非零；`loopExpected`/状态/元素/解包布局可核对；#17 类型检查侧报点与旧 GIR 同源；无新红。
- S3-4：`capture.uses`/D3 报告/`captured` 计数；整树 fast 0 新红/0 崩；D4 表逐条更新；临时探针撤除、树干净。

### 6.3 里程碑（可验）

| 里程碑 | 完成判据 |
|---|---|
| **M0（T3 后、S3 起票前）** | T3 已交回 `46d9de4668`；等批 31 落定、lead pin 新基；S3 树 rebase；`ResolvedOperator` 完整、oracle 按身份已核；调用点名字跳过半已知（不属 S3）；**初配归 S3-1、range 先 Undecided、共享搬移、整树 fast 均已由 lead 认**；§8 7/8/9 已答复。S3 不改树前先交“复点 + 开工核对”；等起工令 |
| **M1（S3-1 后）** | 点名计划 0 新红；共享搬移 0 图差；整树 fast 0 新红/0 崩；普通 stage 1/2、算子初配/重试有非零记录；计算复合/spread/`[]` 记录；`undecided_stage` 下降 |
| **M2（S3-2 后）** | 命名/默认/with/rest/partial 记录非零；`undecided_binding` 归零/列清；D3/#17 尚未做（只 S3-1/S3-2）；0 新红 |
| **M3（S3-3 后）** | D2 记录（loop/each/unpack/SSA/narrowing）可核对；`#17` 类型检查侧报点；`??` 非 tagged 记录；0 新红；S4 旧码仍全在 |
| **M4（S3-4 后，S3 退出）** | D3 报告、D5 `captured`；整树 fast 0 新红/0 崩（对 lead pin 红账逐名）；D4 20 条状态表、D3 未走体清单、S4 前置清单交回；临时探针撤除、树干净；无删除/无读点翻转 |

### 6.4 计数/对照建议

- 沿用 T2：`typecheck.overload.selected/pending/undecided/no_match/ambiguous/unmet_condition`；S3 加 `typecheck.overload.stage1_selected`/`.stage2_selected`、`typecheck.overload.binding_named/default/with_default/with_type/rest/partial`、`typecheck.overload.undecided_binding`（或现有 `undecided_s3` 分桶）；`typecheck.loop.records/states/elements/carried`、`typecheck.each.records`、`typecheck.unpack.records/reports`、`typecheck.narrowing.records/reopen`、`typecheck.capture.uses/stream_reports/write_reports`。不加常驻表；不把事件数当节点覆盖。
- 对照探针（临时、不提交）：S3-1/S3-2 可在开发期比较“S3 记录的 selected”与旧 builder 实际选择（同计划同 case），逐条列一致/不一致/未定；只读、不改行为、S3-4 前撤；交回声明“探针已撤、树无探针”。若探针需要临时改代码，只在 HOLD/本地，不随提交。S3-3/S3-4 的对照重点：`ResolvedOperator` 字段与旧 `OperatorIndex`、D2 记录与旧 builder 的 loop/each/unpack 值、D3 位置与旧 `captures.cpp` 位置。
- S3-1/S3-4 整树 fast 用 `-Tier fast` 的 `[SUMMARY]`（total/pass/fail/skip）逐名对 lead pin 红账；不把 `skip` 算 `pass`；fast 层的结论只对 fast 层。S3-1 的整树 fast 与点名计划同一 Release；不另加构建。

---

## 7. 验收

### 7.1 行为与读数

1. 每票 1 次 Release（构建机），点名计划同 fast 层不增 fail、不增崩；**S3-1 与 S3-4** 整树 fast 层 0 新红/0 崩（对照 lead pin 红账逐名）；不声称 slow/all。
2. 快照：图/输出 0 意外 diff；诊断按（名、源位置）比：S3 新增/移动只允许 D3 两条与 #17；逐例列表。S3-1 共享搬移必须 0 diff；否则停。
3. 旧建图器行为不变：无读点翻转、无旧码删除；S3 只增加记录/报告；`expectedValueType_` 不动；`captures.cpp` 不动；`isFoldedOperator`/`compareExact` 不动。
4. S3 新增诊断只有 D3 + #17（类型检查侧）；无 `KnownNotNull`、无名字层、无 #11/#18/#14/#15；不双报；D3/#17 的位置与旧同源。
5. 记录：计数非零且分桶可解释；`pending` 只按裁定 7；普通缺型不写占位型；未知/不可判记 Undecided，不猜、不误选；`selected` 的 identity/结果型与被选候选一致。
6. 共享：进入/重试、`streamReadOnce`、元素/解包纯判定只有一处；builder 调用共用 helper；S3 不复制建图器逻辑；§3.4 的“拒绝方案”未出现。
7. 不越界：不碰 ②/③/名字层/FE-3/FE-5/模块装载；不删 D4 任何条；不新增 Kind；不另开身份旁表；不把 #11 挪进 S3；不把 FE-3 并入 S4。
8. **确定性（D-1220-57）**：多错程序（模块装好/实例化后）用同一输入跑两次，诊断名、顺序、位置及完整 stdout/stderr **逐字节相同**（两次输出 `diff` 为空）；多错首报/条数可以不同于旧 builder，但两次之间必须相同。单错例仍按 §7.3 的 0 差。

### 7.2 D4/诊断验收

- §5 的 20 条逐条更新；S3 只对 #17（部分）与 D3（20 外）有贡献；其余保持原归口。
- 名字层 4 条：S3 不使 S4 删层前置成立；S4 不因 S3 落而删。
- ③ 2 条：未动；S3 的 `??`/`match` 重开不当作 static match 修复。
- #17：S3 类型检查侧报点/未覆盖点分列；GCT 侧不删；GIR 侧不删；删除等 ②/④。
- D3：S3 报到的体、未走到的体（generic/rest/constas/with-rest/head）分列；S4 删 `captures.cpp:204/328` 前置未满足；`CaptureAfterRecursiveCall` 留 builder。
- S4 前置清单至少包括：D3 未走体覆盖；#17 GCT 侧/② 展开；`KnownNotNull` 警告搬移；名字层 4；D3 的 `captureInto` 接线/迁移；S3 记录形状的消费验证。
- 交回不把“计划/未做”写成“已做”；任何未覆盖点列出。

### 7.3 诊断移动口径（D-1220-57 已认，含确定性）

- 旧检查器 0 诊断；S3 是第一次报。检查器在 GIR 建图前运行（`module_source.cpp`：GCT build → `check()` → 有 error 不建 GIR），因此：
  - **错误会提前到检查器**，同源单错负例应报告同名同位置；但**多错程序**的“首报/条数”可能与旧 GIR 不同：旧 GIR 多数在首错即抛，S3 检查器可能收集多条，且可能报旧 GIR 在更晚处才遇到的捕获/解包错。完全保持旧首报需要检查器模拟建图器的错误顺序，既难又与 S4 删旧相悖。
  - **D-1220-57 已认**：同源单错负例要求 0 diff；多错程序（模块装好/实例化后）的首报/条数可以与旧 builder 不同，但必须**确定**：同一输入跑两次，报出同样的诊断、同样的顺序、同样的位置，完整 stdout/stderr **逐字节相同**，两次输出 `diff` 为空。多错例逐例登记（S3 报的 vs 旧首报），并附两次运行输出比较；不以“旧 builder 首报不同”作为放过不确定性的理由。
  - **确定性范围**：包括模块加载/实例化后产生的多错、D3 捕获与 #17 解包交错、以及 checker 提前报告导致新旧首报不同；`when`/默认值等 oracle 路径不引入依赖容器/哈希迭代顺序的遍历（候选/诊断顺序按源码/候选声明顺序稳定）。两次运行必须覆盖这些；不只跑单错。
  - `KnownNotNull` 是警告且旧 builder 仍报；S3 不报，故不产生“检查器警告 + builder 警告”双报；S4 删 `reopenKnownNotNull` 时必须搬该警告。
  - D3/#17 的检查器报错会阻止 GIR 构建，故不会与旧 builder 同点双报；但若旧 builder 原本会报另一条更早错误，首报可能变（见上）。
- 每票交回附“诊断差异清单”：case、旧（名/位置）、S3（名/位置）、原因（D3/#17 或首报）；无差异也写 0。另附**确定性读数**：多错例输入、运行命令、两次完整输出（或 hash）与 `diff` 结果；两次不同即本票不通过。

---

## 8. 裁定记录与开工核对项

D-1220-57 已裁：下面 1–5 按默认、4 票认（第 5 票先报）、§7.3 认并加确定性；6 预算已认。**lead 已认 4 点（起工前）**：1 初配归 S3-1、T3 不补；7 range 先 Undecided/不授权取 prelude；8 共享搬移允许、先 0 diff；6 S3-1/S3-4 整树 fast。枝名 `lane/release-0-3-0-fe-s3`，等批 31 落定后从 integration 尖新切；工作树等起工令。

1. **初配归属（D-1220-57；T3 交回后触发 fallback；lead 已认）**：T3 交回只到 stage 0，且未做 `adaptLiteralOperands` 初配（`fe2-s2-t3-notes.md` §7.2/§8）；T3 已冻、5/5 票、**不补**。**S3-1 做初配**（只读调用现行 `isFoldedOperator`，不改）与失败后重试；初配改型时覆盖节点最终记录、计数单列；初配触发 builder 拒绝时 S3 不选/不报（§2.2/§8-9）。
2. **绑定分界（D-1220-57）**：T3 交回对 with 默认/with 类型实参/partial 仍 Undecided、未内部补；S3-2 统一补 named/default/with/rest/partial，T3 只收补全后的实参。**只能一套**。
3. **身份/oracle 前置（D-1220-57）**：T3 已写全 `ResolvedOperator`、稳定 `funcType`、按身份判 stage 0 的 `!`/`&&`/`||`；**oracle 半满足**。调用点名字跳过半未做（D-1220-54；归 C-1216-254/T3/S4），**S3 不补**；S4 不得假装已“去名字”。
4. **D2/D5 形状（D-1220-57 已批，记录型）**：`TypedNode` 上的可选 `LoopFacts/EachFacts/UnpackFacts/NarrowingFacts` + `Binding.captured`；不另开表、不增 Kind。S3-3/S3-4 按此落，不再等形状审批。
5. **#17 与 D3 报告范围（D-1220-57）**：S3 报 D3 两条 + #17 **类型检查侧**（对应旧 GIR 的 5 个解包报点；GIR 侧删除是 S4 前提）+ 解包记录；只记录不算报。generic/rest/constas/未走体留 builder；S4 删层前置仍不满足。
6. **预算（lead 已认；T3 后更新）**：4 票/4 Release（**S3-1 与 S3-4 各一次整树 fast**，同一个 Release 内）；第 5 票先报。S3-1 初配归 S3 后估算约 850–1200；共享搬移若出现 0 差以外差异，先停不计通过。
7. **T3 range 元数据（lead 已裁，起工前）**：T3 交回未提供 range 纯类型（值/数组/元素/`range_nth`）；**lead 确认 S3-1 不闭 range，不授权从 prelude 声明/类型 oracle 取签名**。S3 对 range 进入/EACH over range 先记 Undecided 并单列；不读图/不复制 `readRangeConversion`。以后要闭 range 时另报，届时由决策者裁（可能 T3 补纯类型或另一票）。
8. **S3 共享 helper 面（lead 已认，起工前）**：允许 S3-1 从 builder 提出纯进入/初配/重试判定并让 builder 改调；**只在列的文件内，不动 `builder.h`**；搬移本身先 0 diff（纯搬不改行为），再写 S3 逻辑；若搬动中发现行为会变，停在搬移前报 lead。S1 先例，以 0 diff 证明。
9. **S3-1 初配记录口径（lead 已认，起工前）**：按 §2.2 以同一 T3 resolver 初配/重算并覆盖该节点最终记录（T3 stage0 事件保留、S3 单列 `initial_adapted_selected`）；初配触发 builder 拒绝时 S3 记 Undecided/不选且不报，旧 builder 照旧拒绝；T3 不补、不再改。

### 风险（除上）

- **T3 已交回、未落批 31；形状以 T3 交回为准**：S3 不能从 T2 `ef2a649c96` 起；等 T3 落定、lead pin 新基后 rebase。T3 已改 9 文件（`type_checker.cpp` +411、`overload_resolver.cpp` +250 等），S3 行号复点；`Resolution`/`UseSite`/`Candidate` 的最终形状以 `46d9de4668` 为准。T3 的 with 默认/rest/partial 仍 Undecided，S3-2 接着做。
- **T3 的 `when` 身份递归**：oracle 已按身份判条件算子（T3 交回）；递归回 `when` 的闭环由 T3 在同一解析器有限递归/Unknown 处理；S3 只喂值，不补 oracle。
- **`ResolvedOperator.funcType` 生命周期**：T3 交回已一次写满；若底层候选 `resolveForCall` 每次新建 `FunctionType*`，需在 S3-1 首步核稳定持有；S3 不缓存临时指针。
- **S3-1 初配记录口径**：初配改型会覆盖 T3 stage0 的最终记录（T3 事件不回滚），lead 已认（§8-9）；若初配触发 builder 拒绝时 S3 选错，必须停/先报；不另写选择器，也不报 builder 的拒绝错。
- **D8 与 S3**：阶段 1/2 选中函数若退出型未知，不能调 builder；普通 selected/无 type 与泛型 pending 要区分。T2 的 `body_pair_miss`/D8 事实可能仍不完整，S3 不把“取不到型”当“无候选”。
- **D3 未走体**：T1 过滤导致 generic/rest/constas/with-rest/head 体不检查；S3 不扩大 walk，否则会改变检查面/诊断面；S4 删除必须等 ② 或另开覆盖。若 lead 要求 S3 就覆盖这些体，需加票并明确只做捕获分析还是完整检查。
- **诊断顺序/多报**：见 §7.3；多错首报/条数允许与旧 builder 不同，但同一输入两次必须逐字节同（D-1220-57）；不以“计划全绿”掩盖不确定的顺序/集合。
- **共享搬移的回归**：引入 `argument_entering`/`streamReadOnce` 等共用后，builder 行为必须 0 差；任何 diff 先停。搬移和 S3 逻辑分开提交/分段读数，避免难定位。
- **循环两遍走**：空初值/append 推状态型需要“先体预扫再重走”；若预扫发生诊断或重复记录，会造成计数/诊断差。S3 循环部分不报诊断；预扫只读型，最终记录一次，计数口径写清。
- **`??` 非 tagged 与 `KnownNotNull`**：S3 只记型，警告仍 builder；若 S3 误报该警告 → 双报；若忘记记录重开 → 右臂/下游型错。两处都要核。
- **`from_tied`/`left`/partial 形状**：`partialApplicationOf` 的 `left`/with/expected 细节多；若无法完全对齐，宁可 Undecided；不为了补覆盖猜一条选择。
- **D4 误读**：#17 的“S3 解包”不等于 S3 全接；#11 的草稿“move into S3”不采用；名字层 4 条不会被 S3 记录代替；#19 GCT `using` 保留；#14/#15 仍 ③；FE-3 仍不并入 S4。
- **时间/预算**：S3-3 是最大票；若 D2 的记录形状需再设计/审批，S3-3/S3-4 可能超；先报，不自行加票。

---

## 9. 交回格式（每票）

- 树路径 + 分支 + rev（提交后）；Release 读数（run id、构建/测试结果、`[SUMMARY]` 原文）、点名计划逐项、快照 compare 行、计数（绝对值与口径）、未决分桶。
- 本票“新增/移动诊断”：0 或 D3/#17 的逐例清单；本票是否触碰 §8 开工核对项；未决项未自行决定。
- **确定性读数（D-1220-57）**：每票对多错程序（装好/实例化后）同一输入跑两次，诊断名/顺序/位置与完整输出逐字节相同（diff 为空）；附输入/命令/两次输出比较。只报“单错 0 差”不满足本项。
- 共享搬移的 0 差证据（S3-1）；临时探针已撤、树 clean 声明（如用）。
- 不 push/不 merge；不删 `captures.cpp`/旧选择器/旧推型；不写 D4 删除。
- 交回控制在一页以内（事实/读数优先）；S3-4 的 D4 状态表与 S4 前置清单可另附页，路径写 `D:\Temp\...`。

**S3 完成时（S3-4）另交**：
1. D4 20 条逐条状态（S3 贡献/未覆盖/归口）+ 名字层 4 条前置 + ③ 2 条 + D3 未走体清单 + #17 类型检查侧报点/未覆盖点；
2. S4 前置：D3 未走体、#17 GCT/②、`KnownNotNull` 警告搬移、名字层 4、D3 `captureInto` 迁移/接线、S3 记录形状消费验证；
3. 整树 fast 读数与红账逐名；
4. 临时探针/临时计划已撤，树 clean；
5. 多错例两次逐字节同的确定性证据汇总（每票已附，S3 退出汇总）。

---

## 10. 参考定位（供实现时复读，不是完整清单）

- 普通调用/进入：`src/compile/src/gir/builder_call.cpp:714,1134,1244,1660–1759,1777–1818,2368–2420`；`builder_calls.cpp:360,1439,1587,1635,1655,1676`；`builder_with.cpp:91`；`builder_rest.cpp:145,686`；`builder_literals.cpp:170–235`；`builder_literal.cpp:234–264,321+,713`。
- 算子：`builder_call.cpp:2644–2913`（初配/重试顺序）；`builder_operators.cpp:744,1318–1432,1446`；`builder_call.cpp:2728–2743`（选中后 with 默认）。
- 数据/复合：`builder_expr.cpp:72–124,133+`；`gct/literal_entering.*`；S1-3 scope §1.1 A/§1.2。
- 循环/EACH：`builder_control.cpp:2611,2707,3060,3721,3769,3843–3964,4436,4635–4645,5687,5954,6009`；`builder_ssa.cpp`。
- 解包/#17：`gct/builder.cpp:757,889`；`gir/builder.cpp:2054`；`gir/builder_control.cpp:3253,3367,4400`；`gir/builder_with.cpp:397`；`builder_with.cpp:324–507`。
- 窄化/`??`：`builder_control.cpp:948,1046,1405,1455,1499,1509,1531,1767`；T1 `type_checker.cpp:1865,1885,1919,2166`（T2 行号平移）。
- 捕获：`captures.cpp:35,95,175,204,310–330,328`；`builder_expr.cpp:851,1091`；`builder_expr.cpp:851/1091` 仅供参考（S3 不读）。
- T2 代码（`ef2a`）：`typecheck/overload_resolver.cpp:260,432,633,680,743,866`；`typecheck/type_checker.cpp:1747,2056,2212,2260,2540,2973`；`overload.h` 的 `UseSiteKind`/`ArgView`/`Candidate`/`Resolution`；`condition_oracle.cpp:219–235`（T2 时名字识别已知项，T3 已改按身份）。
- T3 交回（`46d9de4668`）：9 文件 +968/−119；`overload_candidates.*`、`candidate_source.h`、`condition_oracle.*`、`type_oracle.cpp` 已改；`overload_resolver.cpp`/`type_checker.cpp` 行号按 `46d9` 复点；`ResolvedOperator` 全字段与 identity oracle 已写；stage-0 only；未做初配/range 纯类型；调用点名字跳过半、算子 DREF 值、enum 构造显式类型实参仍留。详见 `D:\Temp\fe2-s2-t3-notes.md` §7/§8。
- 门/阶段：`module_source.cpp` 的 GCT build → `check()` → GIR（错误不建 GIR）；T1/S1 的 `TypeChecker` 诊断 sink 现为 0 报（S3 首用）。
- 裁定/表：D-1220-57（S3：五件按默认、4 票、§7.3 + 确定性）；`D:\Temp\fe2-s2-zero-build-plan.md` §0.3；`D:\Temp\fe2-s1-slice3-scope.md` §1.2/§6；`D:\Temp\c1216-218-d4-table.md`；`D:\Temp\c1216-254-s2-requirements.md`；`D:\Temp\fe2-s2-t1-notes.md:160`；`D:\Temp\fe2-s2-t2-notes.md` §4；`D:\Temp\fe2-s4-zero-build-summary.md` §2/§3。