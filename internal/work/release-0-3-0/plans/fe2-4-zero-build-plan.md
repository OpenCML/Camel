# FE-2 ④（类型检查收口）零构建计划

- 事项：C-1216-218（FE-2 / FE-3）；车道 `lane-kernel-tidy`；Lead `lead`。本页是 ④ 的**计划**，不是派工，不含实现或已做读数。
- 读数基：`origin/integration @ f9eff74777aa`（2026-12-20 13:00 supplement）。**零构建、只读、不改仓、不建枝、不跑测试**。
- 当前状态（f9eff）：S3-1 `0495a20165` 已落（S3 合并 `8d93ae5681`）；T3 `43bff7c7c6` 已在尖；**S3-2 / C-1216-270 在途；②、S4 未落；③ 未整体收口（`gir/builder_static.cpp` 仍在尖）；④ 未落**。类型检查器现在 **0 个 `SemanticDiag` 报点**；GIR 有 **369 个 `diags_->of` 报点、206 个不同键**（grep 口径，见 §1）。
- 预算基线：D-1220-55 已立 ④，2–3 票（建议 3）；②+④ ≤9。本页估计 **④ 需 4 票**（新增 ④-4 普通体收口），**需 Lead 裁**；本页不自行改预算。若维持 3 票，降级口径见 §0.2/§8，不把普通体塞回 ②。**Lead 已收并裁：见 §10；§0.3/§8 的待裁项以 §10 为准。**
- 依据：`D:\Temp\fe2-4-spec-tip.md`；`D:\Temp\fe2-4-audit-tip.md`；`D:\Temp\fe2-2-zero-build-plan.md` §4.1；`D:\Temp\c1216-218-d4-table.md`；`D:\Temp\c1216-218-d4-deletion-side.md` §2–§7；`D:\Temp\fe2-s3-zero-build-plan.md`；`D:\Temp\fe2-s4-zero-build-summary.md`；`D:\Temp\fe-step2-plan.md`；`D:\Temp\fe3-zero-build-plan-v3.md`。
- 行号口径：全部按 `f9eff74777aa` 重新 grep；S3-2/S3-3/S3-4/S4/②/270 落地都会平移，实施开工前必须复点。本页不复述旧行号。

---

## 0. 一页结论（先看）

### 0.1 一句话

**④ 的本体不是“把 D4 的 11 行删掉”，而是把三件仍由 GCT/GIR 决定的类型工作交给类型检查：GCT 书面类型的求值/检查（含类型函数与声明形状）；函数型（结构、退出、资源/捕获分量）按 SCC 一次定型；rule/fact 模板实例化。然后把普通体（非实例体）的类型、重载、转换报告收口到类型检查，并删对应的 GIR 报点。D4 11 行的 GCT 侧是 ④-3，GIR 普通侧是 ④-4；只有 ② 的实例侧、T3/S3/S4 的记录、以及 ③/名字层各自接住的点都到位，11 行（以及 20 行）才逐点结清。**

### 0.2 票数/预算（本页建议 4 票；需裁）

| 票 | 范围/主要文件与锚点（f9eff） | 前置 | 估算 | 读数/验收 |
|---|---|---|---:|---|
| **④-3（建议先做）** | GCT 书面类型求值/检查 + 类型函数 + 行 10 声明形状；`gct/builder_type.cpp`（`visitSpecType` 1473、`visitValueTypeFunctionType` 1336、`visitType` 60）、`gct/builder.cpp`（939/951/962/976）、`gct/builder_data.cpp`；11 行 GCT 侧 32 个报点 | ②/S4 已落；T3 记录；④-1 不前置 | 6–10 文件，约 600–1000 行；1 Release | 点名 plan + 整树 fast + 快照；GCT 11 行 32 点 grep 0；D4 GCT 矩阵；**本票不删 GIR** |
| **④-1** | 函数型结构/退出 + 资源/捕获分量按 SCC 一次定型；`typecheck/type_checker.cpp`（`FunctionFacts`、`exitTypeOfFunction` 1202、`run` 3729）、`gir/effect_analysis.cpp`（`settleInferredResources` 1677、`setResources` 1798、`setExitType` 1615）、GIR `withResources`/`withExitType` 写入点、`builder_cache.cpp` 读回 | ④-3；FE-5 接口先对齐；② 实例身份 | 8–12 文件，约 500–900 行；1 Release | 点名 plan + 整树 fast + 快照；函数型权威写入 grep；递归/互递归/SCC 负例；无双份测量 |
| **④-2** | generic rule/fact 模板实例化、条件判定、实例值从 GIR 懒惰构造搬到类型检查实例表；`gir/builder_generics.cpp` 611/747/803/898/1085/1384；`gir/rule_templates.cpp` 267/413；`gir/builder_call.cpp` 2559/2568/2575；`GenericRuleEntry` / `builder.h` 表 | ④-1；② 模板身份/实例表；T3 | 5–8 文件，约 500–900 行；1 Release | 点名 rules plan + 整树 fast + 快照；GIR 不再懒惰构造 rule/fact 模板；实例表/条件记录 |
| **④-4** | 普通体（非实例体）报告收口 + D4 GIR 普通侧删除；`typecheck/type_checker.cpp`；GIR 369 报点/206 键中属普通体者；D4 11 行 GIR 侧 24 点的普通归属/复核（非 24 点全由 ④-4 删） | ④-3/④-1/④-2；②/S3/S4 已落；T3；③ 对部分点 | 10–15 文件，约 700–1200 行；1 Release | 点名 plan + 整树 fast + 整树全量快照；D4 11 行矩阵；多错两次逐字节同 |
| 合计 | | | **4 票；约 2.3k–4.0k 行；4 Release** | |

- **编号不变、落点顺序建议 ④-3 → ④-1 → ④-2 → ④-4**：先让类型检查的书面类型入口立住，函数型才有单一来源；rule/fact 依赖函数型与模板身份；普通体最后收口。D-1220-55 的归属不变。
- **若维持 3 票**：把 ④-3 与 ④-4 并成一票（GCT 书面类型 + 普通体 + D4 两侧），估算约 1.3k–2.2k 行、1 Release；这会超过 D-1220-55 每票的通常体量，且“删 GIR”与“类型检查报点”无法分票回退。另一种是 ④ 仍 3 票、普通体另立 ⑤（不在 ④ 验收内），但那样 ④ 不能宣称“类型检查收口”，且普通体仍由 GIR 报语言诊断。两种都不是本页推荐。
- **预算冲突**：④ 4 票 + ② 6 票 = 10，超过 D-1220-55 的 ②+④ ≤9；若 ② 实落 5 票，则仍为 9。名字层 N-1（行 19，见 §5.5）另算 1 票。请 Lead 明确：加 1 票，或压 ②，或接受 3 票降级。
- 每票 1 次 Release；每票**同一构建**读点名 plan + 整树 fast + 快照；不跑 slow/all，不把 `-Tier fast` 的 skip 算绿。

### 0.3 五件关键判断（自决/需裁；已裁见 §10）

| # | 事项 | 本页口径 |
|---|---|---|
| 1 | **普通体收口的外延**：只做 D4 11 行的普通残留（窄），还是 GIR 普通体的全部类型诊断（宽）？ | **建议宽**：④ 是类型检查收口，S3 计划已写明 S4 不新增报告、GIR 普通类型诊断仍要有人接。宽口径下需要 ④-4，故 ④=4 票；这是本页**需裁第 1 项**。 |
| 2 | **GCT 书面类型检查的入口**：GCT 先 abort，TypeChecker 才跑；树里没有书面类型表达式的旁表 | 推荐**类型检查的书面类型层在 GCT 构树时被调用**，GCT 不再自己判/报；GCT 仍构树，`TypeChecker::check` 仍树后。**不改树、不加第二种类型真源**。这是**需裁第 2 项**；若 Lead 要求全部报告仍只在 `check()` 后发生，需走书面类型侧表/占位类型，另估票。 |
| 3 | **函数型的资源/捕获分量与效应事实的边界** | 推荐：④-1 的 SCC 定**类型层**分量（结构/退出、书面资源承诺、捕获位置分量）；FE-5 的 `effect_analysis` 继续拥有**实测效应/可达**事实与其图 SCC；不重测、不再写第二份函数型。若 D-1220-55 Q5 要求“实测资源”也写进 `FunctionType`，则 ④-1 必须消费 FE-5 事实且在构树后/与 FE-5 同期，需 Lead/FE-5 对齐时序。**需裁第 3 项**（只裁边界/时序，不重开归属）。 |
| 4 | **行 10 GIR 2 处 `!=`**：T3 已落，但只有 `ResolvedOperator.negated`/`funcType` 记录，类型检查尚不报 `OperatorOverloadInvalid`；GIR 两处仍在 | 建议 **④-4 用 T3 记录接住并删 GIR 2 处**；若 Lead 坚持 D-1220-55 的“T3 接住”，则由 T3 补一笔报告后再删。GCT 声明形状 4 处仍归 ④-3，不在 T3。**需裁第 4 项**。 |
| 5 | **D4 20 行何时算结清**：D-1220-55 写“20 行完整结清要 ②+④”，但行 19 要名字层、11/18 的 GIR 侧要 ③、行 20 要 FE-5、行 6 要模块装载、行 5 要深度实测 | 本页按**报点**计数：GCT 32 点（④-3）与 GIR 24 点（④-4/②/T3/S3/③）都删且目标层接住，行才闭；④ 只对自己的接住/删点负责。**名字层 N-1 与 ③ 不预置在 ④ 预算内**；20 行整体是否在 ④ 后立即闭，请 Lead 排；这是**需裁第 5 项（预算/协调）**。 |

**自决项（不再问）**：

- 捕获**名字**不是函数型的一部分（`src/kernel/include/camel/core/type/composite/func.h:14`）；`ResourceSignature.captures` 只是推断闭包签名的捕获**位置分量**。④-1 只接后者；`captures.cpp` 的捕获名字、图捕获边、D3/S4 归 S3/S4，不搬不删。
- 行 10 的 GCT 声明形状 4 处归 ④-3；行 5/6/21 不并入 ④ 的删侧（行 21 的 GCT 值位检查可由 ④-3 的书面类型层顺带接住，但不计入 20、不宣称结清）；不设永久双层。
- 行 4/12/13/19 不归 ④（19 归名字层）；14/15 归 ③；20 归 FE-5；6 归模块装载；5 归深度。行 21 单列。
- 不写第二个重载解析器、第二个类型/条件/常量求值器、第二个类型表或第二棵树；复用 T3 的 `ResolvedOperator`/`ConditionOracle`、`TypeCallType`/`TypeOracle`、现有 `effect_analysis`。
- D4 按“报点/条件”计数，不按“键已搬”或“行已改”计数；未接住不删。
- 零构建；不动 `fn-values` 的 254 枝和 `D:\Projects\Camel` 主检出。

---

## 1. 现在是什么（f9eff）

### 1.1 流水线顺序决定了两类难点

`src/compile/src/module_source.cpp:185-207`：

1. GCT `build(ast, diagnostics)` 建树；
2. `declareNames` 名字阶段；
3. `TypeChecker(...).check()` 树后类型检查；
4. 有错就不建 GIR；否则 GIR 建图。

因此：

- **GCT 书面类型报点**在今天可能先 `commit()` + `throw BuildAbortException`（`gct/builder_type.cpp` 大量 `throw`）。类型检查此时还没跑，`TypeChecker` 也看不到书面类型表达式（`TypedTree` 无该记录）。**④-3 不能写成“让 check() 再判一遍”**；要么把类型检查的书面类型层在构树时接入（§2.2 A），要么给树加书面类型侧表并让 GCT 用占位类型继续（§2.2 B，明显更大）。
- **普通体的报告**可以在树后 `check()` 里报；一旦有错，GIR 不跑。所以 ④-4 的迁移会改变多错程序的首报/条数（D-1220-57 允许，但同一输入两次必须逐字节相同）。
- GCT 的书面类型层在名字阶段之前运行。它可以使用 GCT 已解析的类型名/作用域，但**不能把名字解析再判一遍**；`using` 的目标验证（行 19）仍归名字层，见 §5.5。

### 1.2 现状读数（grep/文件，不是构建）

| 项 | f9eff 事实 | 含义 |
|---|---|---|
| 类型检查报点 | `src/compile/src/typecheck`：**0 个 `SemanticDiag` 报点**；`TypeChecker` 持有 diagnostics sink | ④-2/④-3/④-4 都是“首次在这里报”；S3 只报 D3/#17（S3-4 尚未落） |
| GIR 报点 | **369 个 `diags_->of`**、**206 个不同键** | ④-4 不是 D4 的小尾巴；GIR 仍广泛报语言诊断 |
| GIR 报点分布（前几） | `builder_control.cpp` 52、`builder_static.cpp` 42、`builder_call.cpp` 39、`builder_generics.cpp` 27、`builder_rest.cpp` 24、`builder_diagnostics.cpp` 23、`builder_modules.cpp` 23、`builder_tags.cpp` 19、`builder_enum.cpp` 18 | 普通体候选很多；静态/实例/模块/规则另有归属；按 §5.3 键清单定，不把 369 全算 ④-4 |
| D4 11 行报点 | 按 `SemanticDiag::` grep：**GCT 32 点、GIR 24 点**（逐行见 §5.4） | 不是 11 行各一处；删侧按站点/条件清；GCT/GIR 条件不同 |
| 20 行现状 | D4 表 20 条：11 行目标类型检查；4 行名字层；2 行 ③；1 行 FE-5；1 行模块；1 行深度；行 21 在 20 外 | “现在一条不删、非终态”；不设永久双层 |
| 普通体覆盖 | `checkFunctionBody` 1175 对 native/无体/ruleBinding/非具体/rest/constas/with-rest/head 类型参数不走体；`exitTypeOfFunction` 1202 按需推退出型 | ②/S3 覆盖的体不在 ④-4 重查；先等 ②/S3/S4 |
| 函数型 | `FunctionFacts` 只存退出型/递归/失败；没有资源分量。`type_oracle.cpp:89` 有 `withExitType`；GIR 有大量 `withResources`/`withExitType`/`setResources`/`setExitType` | ④-1 新工作；不能只搬报点 |
| 效应分析 | `gir/effect_analysis.cpp` 已有 `buildCallGraph` 1803、`settleInferredResources` 1677、`setResources` 1798、`setExitType` 1615、`settleEffects` 1940（Tarjan SCC/worklist） | 资源/效应 SCC **已有**；④-1 复用其事实/接口，不重写测量 |
| rule/fact | `settleGenericRuleMaker` 611、`settleRuleMaker` 747、`settleGenericFactMaker` 803、`instantiateRuleTemplates` 898、`ruleConditionVerdict` 1085、`ruleWithArgumentValue` 1384；`GenericRuleEntry` 在 `rule_templates.h:211` | ④-2 的现有路径；仍在 GIR 懒惰构造 |
| 其余阶段 | S3-1 已落；S3-2 在途；S4/②未落；③ 未整体收口；270 在途 | ④ 全部在 ② 落点后起；读数和行号届时复点 |

> D4 表与 `audit.cn.md` 的“22/24/20”口径差异见 `D:\Temp\c1216-218-d4-table.md` 与 `D:\Temp\fe2-4-audit-tip.md`；本页不重开名单，只按当前 20 条与 D-1220-55 的归属。

### 1.3 本页不接的

不接 ② 的泛型实例体/类型变量绑定/实例键、S3 的进入/绑定/循环/解包/捕获、S4 的读点翻转/删旧、③ 的静态展开/求值器合一、名字层、FE-5 效应测量、FE-3 机械改图。④ 不修改语言规则，不改图的语义，不新建第二棵树。

---

## 2. ④-3：GCT 书面类型/类型构造与声明形状

### 2.1 接什么

④-3 把**有语言判定/求值的书面类型工作**交给类型检查层，具体是：

- **书面类型求值与类型函数**：`gct/builder_type.cpp` 的 `visitSpecType` 1473、`visitValueTypeFunctionType` 1336、`visitType` 60；类型函数应用（`TypeCallType::makeTypeFunctionCall` 1743/1758、`base->applyArguments` 1877）、`constas`/值实参、维度实参、pack/tag/collection-key 等；`ensureValueTypeFunctionsRegistered`/`value_type_functions.cpp` 只保留一套注册与求值。
- **D4 11 行的 GCT 报点**（§5.4 的 32 点），包括行 18 `TypeFunctionNotApplicable`（1700/1798/1805/1833）、行 7 `InvalidTypeArgument`（87/123/1232/1340/1616/1636/1879）、行 1 `CollectionKeyNotAllowed`（1863）、行 11 `PackExpansionNeedsOnePack`（252）、行 16 `TaggedTypeNesting`（176）、行 8 `LambdaParameterWithoutType`（517）、行 2 `ConstasValueNotConstant`（builder.cpp 2236；builder_type 1548/1594）、行 3 `DimensionMismatch`（builder_data 813/1020）、行 9 `LiteralNotRepresentable`（builder_data 138/162/168/631/652 + builder_internal.h 482 辅助）、行 17 `TupleUnpackingCountMismatch`（builder.cpp 757/889）。
- **行 10 声明形状**：`checkOperatorDeclaration` 的 GCT 4 处（`builder.cpp` 939/951/962/976）搬到类型检查的声明侧。条件的判据（重载组 arity/`with` 形参/`var` 形参/`for` 的 stream 返回等）按旧检查逐条对照，报同 key、同条件、同起点，不另造“近似检查”。
- **行 21**：`ValueWhereTypeRequired` 的 GCT 侧（`builder_type.cpp:1532`）可由书面类型层顺带接住；名字层侧（`name_resolver.cpp:282`）归名字层。行 21 不在 20 内，不宣称结清。
- **不做**：结构类型结点（array/struct/tuple/ref 等）的纯构造仍在 GCT；`using` 目标验证（行 19）归名字层；GIR 一处不动（④-3 不删 GIR）。若 Lead 要把“所有类型构造（含结构类型）”都搬进类型检查，这是另一个范围，约 +0.5–1 票，需另裁。

### 2.2 入口：A（推荐）还是 B（大量）

**A（推荐）：类型检查的书面类型层，在 GCT 构树时被调用。**

- 新增/搬出类型检查层的“书面类型”入口（名字可定为 `WrittenType`/`WrittenTypeResolver`，不一定要塞进 `TypeChecker::check`）；GCT 在需要构造书面类型的地方调用它，拿回 `Type*` 或失败。
- 该层拥有求值/检查/报告：类型函数应用、`constas`/值实参、维度/pack/tag/collection-key、声明形状等；GCT 不再调用 `diags_->of` 报这些，也不再自己先 `throw`。
- 失败时由类型检查层报诊断；GCT 按原流程失败/中止，`module_source` 的“有错不建 GIR”不变；**`TypeChecker::check` 仍在树后**，普通体/实例体检查入口不变。
- 不改 GCT 树形、不加书面类型旁表、不造第二份类型真源；类型仍由 `Type`/`TypeTable` 唯一 intern。
- 该层**只做类型构造/检查**，不做名字解析；构树时名字来自 GCT 已解析的作用域。行 19 的 `using` 不在这里。

**B（不推荐）：GCT 记录书面类型表达式/延迟检查，继续用占位类型建树，树后 `TypeChecker` 再判。**

- 需要给树/旁表加书面类型记录，给失败类型一个可继续构造的占位（当前没有 Error 类型；不能靠 `Type::Void` 假装），并保证 GCT 后续降级不崩/不产生新误报；树后还要把最终类型写回节点，涉及 GCT 建图前的类型一致性。
- 这等于另一种“两段类型构造”，估算明显大于 A；除非 Lead 要求“所有报告都必须在树后”，否则不走。

> 结论：④-3 的难点不是 32 个报点，而是**把 GCT 的书面类型判定搬进类型检查层且不把 GCT 的类型构造搬两次**。A 是满足“一诊断一层”和“树仍是 GCT”的最小切口；它改变了“类型检查只在树后”的旧注释（`type_checker.h:7-12`），需 Lead 在开工前确认。

### 2.3 验收（④-3）

- GCT 中 11 行的 32 个报点 + 行 10 四处的 `SemanticDiag::` grep 为 0；不再有 `throw` 被这些检查触发（其余 GCT 检查原样）。
- 类型检查书面类型层：每个报点至少一个负例（同 key、同条件、同起点），正例 0 新报；多错例不新增 cascades（以旧首报/旧集合为对照，允许 D-1220-57 的多错顺序/条数差，必须两次逐字节同）。
- 类型函数/值类型函数的正例通过：类型函数应用、`constas`、维度、pack、tag、collection key；GCT 构树成功路径不变；`TypeCallType`/值类型函数注册仍一套。
- 点名：`compile/type_identity`、`compile/type_array`、`compile/type_packs`、`compile/type_text`、`compile/native_types`、`compile/tagged`、`compile/tags`、`compile/collections`、`compile/enum`、`compile/literals`、`compile/literal_context`、`compile/operators`、`compile/equality`、`compile/return_type`、`compile/overloads`、`compile/generic_head`、`compile/match_type_array`、`compile/match_type_guard`、`compile/lambda_inference`（以实际存在者为准）；另加 D4 GCT 负例；整树 fast + 快照（§6）。本票不删 GIR，所以 D4 11 行在 ④-3 后仍**不是**单层，不得报“行结清”。
- 若 A 失败（需要 B），**停，不悄悄改成侧表方案**；回到 Lead 追加票/范围。

---

## 3. ④-1：函数型（含资源/捕获）按 SCC 一次定型

### 3.1 现有路径与要解决的问题

- 类型检查：`FunctionFacts` 存 `exitType`/`openExit`/`sawRecursion`/`failed`，`exitTypeOfFunction` 1202 在 `checkFunctionBody` 1175 中按需推；递归时 `sawRecursion` 使结果 `inconclusive`。它不是按 SCC 到不动点，函数型也没有资源/捕获分量。
- GIR：`effect_analysis.cpp` 已有调用图/SCC 的效应与资源分析：`buildCallGraph` 1803、`settleInferredResources` 1677、`graph->setResources` 1798、`graph->setExitType` 1615、`settleEffects` 1940。函数型写入点（f9eff，实施时逐点分“权威/局部”）还分布在：`gct/builder_type.cpp:868,870`；`gir/builder.cpp:2161`；`builder_cache.cpp:225,239,723,725`；`builder_calls.cpp:657,885`；`builder_control.cpp:2534`；`builder_generics.cpp:1878,1888,1909,1920,2647,2668,2704,2735,3509`；`builder_modules.cpp:709,716`；`builder_operators.cpp:1096`；`draft_graph_builder.cpp:103,107,117`；`effect_analysis.cpp:1615,1798`；`type_oracle.cpp:89`。`setExitType` 的其余站点按新尖 grep 复点。
- 目标：**同一个声明/函数值在类型检查里只定一次函数型**；按调用图的 SCC/工作队列结算退出型及类型层资源/捕获分量；GIR/FE-5 只读该记录或事实，不再自己 `withResources`/`withExitType` 重定权威函数型。

### 3.2 边界（本页建议）

- **类型层分量**（④-1 的 SCC）：
  - 函数型的结构：参数、`with`、`var`、返回/退出型；
  - 书面资源承诺/能力（声明上的资源条款等类型层内容）；
  - `ResourceSignature.captures` 的捕获**位置**分量（仅位置/形状，不含捕获名字）。
- **效应事实**（FE-5 的 `effect_analysis`）：实测可达、分配、外部/原子等**从图推出的事实**，保留其图调用图/SCC/工作队列与事实表。
- **不重复**：④-1 不重写 `settleInferredResources` 的测量；FE-5 不重写函数型结构/退出 SCC。两边通过一个只读事实接口交接；函数型对外只有一个权威记录。若 Lead/规格要求“实测资源”也是 `FunctionType::resources()` 的一部分，则由 ④-1 在消费 FE-5 事实后写一次，并接受**构树后/与 FE-5 同期**的时序；不得让 GIR 再写一次。该项是 §0.3 #3。
- **捕获名字不是类型**：`func.h:14` 明确捕获名不属于函数型；`GraphDraft::captureNames`/`GCGraph::captureNames` 及 `captures.cpp` 的图捕获接线留在图上。④-1 可以定签名中的捕获位置分量，但不搬、不删捕获名字/边，不碰 D3/S4 的 `captures.cpp` 删除。

### 3.3 GIR 侧要停的写与允许的写

- 要停（权威结算）：`gir/effect_analysis.cpp` 的 `graph->setResources`/`setExitType` 对声明函数型的最终改写；`gir/builder.cpp` 的 `graph->setResources`；`gir/builder_cache.cpp` 以 `prepareCachedGraphEffects` 重建签名并 `withResources`/`withExitType` 的读回路径（需改为读类型检查记录/FE-5 同一事实）；`gir/builder_generics.cpp` 中对实例函数型的退出/资源结算；`gir/builder_control.cpp`/`builder_modules.cpp`/`builder_calls.cpp`/`builder_operators.cpp` 中属于“声明函数型最终改写”的点。
- 允许保留但要列清单：构调用点/局部函数值所需的**从权威函数型派生**（例如 `OpenFunctionType` 的临时关闭、局部闭包/算子实例的构造、缓存格式解码出的候选类型）。验收 grep 不能只写“`withResources`/`withExitType` 全 0”；要列**哪些写是权威结算、哪些是局部派生**，权威结算为 0，局部派生必须只读类型检查记录且不测效应。
- `builder_cache.cpp`（181–245）的读回尤其要核：它现在用缓存的效果数据 `withResources`/`withExitType` 重建签名。④-1 要么让缓存持久化/读回类型检查记录，要么让读回只走同一事实接口；不能出现“缓存重建是第二份函数型”。纳入 `compile/module_cache_readback` 点名。
- 新 SCC 的确定性：节点/边按声明身份和源序稳定排序，工作队列不依赖容器地址/哈希迭代；多错/递归失败两次输出一致。

### 3.4 验收（④-1）

- 函数型权威写入：§3.3 的“权威结算”grep 为 0；其余局部写有清单和理由；类型检查函数型记录被 GIR/缓存读取，不出现第二次结算。
- 用例：直接递归、互递归、前向引用、函数值/thunk、lambda/闭包、算子（含 `!=`/折叠算子）、`with`/默认、资源条款/`inferred_resources`、实例函数型、缓存读回；递归的退出型/资源结果与旧行为一致（不留下 `openExit`/不悄悄退化成 `Void`）。
- 资源/效应：无重复测量（不新增 `measureInferredResources`/第二套 SCC）；FE-5 的现有读数（若已落）不变；若 FE-5 接口未定，④-1 **不得**先写死一个侧路。
- 点名：`compile/inferred_resources`、`compile/effects_syntax`、`compile/capture_order`、`compile/var_closure`、`compile/function_values`、`compile/function_value_positions`、`compile/return_type`、`compile/module_cache_readback`、`compile/lambda_inference`、`compile/var_param_function`、`compile/generic_join`、`compile/operators`；整树 fast；快照。
- 行 10 的 `!=` GIR 不因本票删除（归 ④-4/T3）；④-1 只提供函数型/算子记录的读取。

---

## 4. ④-2：generic rule/fact 模板实例化

### 4.1 现状

`gir/builder_generics.cpp`：

- `settleGenericRuleMaker` 611、`settleRuleMaker` 747、`settleGenericFactMaker` 803：在 GIR 调用/建图期补规则/事实 maker 的实例与类型；
- `instantiateRuleTemplates` 898：懒惰克隆/实例化规则模板；
- `ruleConditionVerdict` 1085：条件判定（依赖类型/条件 oracle）；
- `ruleWithArgumentValue` 1384：规则 `with` 实参值；
- `GenericRuleEntry`（`gir/rule_templates.h:211`）及 `rule_templates.cpp` 的实例表；`builder_call.cpp` 2559/2568/2575 在调用时触发；`rule_templates.cpp` 267/413 再入；
- `builder.h` 329/342/2145/2165/2172/3252 等表与声明。

### 4.2 目标

- 类型检查/声明侧持有**rule/fact 模板描述与实例表**：模板身份（声明模块、限定名、重载序数、头部类型参数、`when`/默认/`with`/rest/constas 形状）、类型/值实参绑定、实例键、实例记录（条件判定结果、`ruleWithArgumentValue`、实例体/失败状态）与条件记录。
- `settleGenericRuleMaker`/`settleRuleMaker`/`settleGenericFactMaker` 的实例选择与 `instantiateRuleTemplates` **不再由 GIR 懒惰建图/克隆**；同一（模板, 实例键）只建一次实例记录；失败缓存；规则引擎只读实例表/条件记录。
- 条件判定复用 T3 的 `ConditionOracle`/常量/类型 oracle；实例值复用同一求值；不新写第三个求值器。若静态条件需要 ③ 的展开，按 ③ 的接口调用，不复制。
- ② 已负责的模板导出/候选源、泛型模板身份、实例体检查边界仍然有效；④-2 只接 Q4 的 rule/fact 模板实例化；不重复 ② 的实例表，不把 rule/fact 体的普通类型检查混入 ④-4。
- 规则引擎仍按旧语义取实例；GIR 不再调用 `settle*`/`instantiateRuleTemplates` 的懒惰路径；`GenericRuleEntry` 旧表若被声明侧记录取代，删除调用者/旧表并列出保留者（如引擎只读视图）。

### 4.3 依赖/风险

- ② 的模板身份与实例表接口必须先定；否则 ④-2 会出现第二套模板表。
- 条件判定如果依赖静态展开/求值（③），④-2 需等相应接口；不要在 GIR 里保留“先建图再判条件”的旧路作为永久回退。
- 规则/事实实例的记录要含类型实参/`constas`/`with`/rest/范围等键；不能以图地址/节点地址作键（与 ② 一致）。
- **rule/fact 实例体的类型检查边界**：若它落在 ② 的实例体检查内，② 负责；若 ② 的实例体规则不覆盖 rule/fact 实例体，则 ④-2 必须接住其记录/报告，不能留给 GIR，也不能归进 ④-4 的“普通体”。开工前与 ② 对清并写进 ④-2 的交接，避免三不管；这属于 §8 的依赖风险。
- 验收语义：generic rule/fact 各正例只实例化一次；条件不成立/失败缓存不重复报；与旧输出/图一致；无 `settle*`/`instantiateRuleTemplates` 的 GIR 懒惰构造。
- 点名：`compile/rulesets`、`compile/rules_angle_args`、`compile/namespace_rules`、`compile/when`、`compile/when_overloads`、`compile/when_import`、`compile/generics`、`compile/generic_join`、`compile/transforms_reverse_rules_scan`、`compile/overloads`、`compile/generic_head`；另按实际模块 plan 补 `modules/rules_conditions` 等（以存在者为准）；整树 fast；快照。

---

## 5. ④-4：普通体报告收口与 D4 GIR 侧

### 5.1 “普通体”的定义

本页把 ④-4 的“普通体”定义为：**类型检查在树后正常走到的、非实例体的具体函数/算子/lambda 体**（`checkFunctionBody` 1175 走到的具体命名函数，以及普通表达式 walk 中的 lambda/非 native 算子函数；以 `run()` 与现有 walk 覆盖为准）。不包括：

- ② 的泛型实例体（含 rest/constas/with-rest 体、类型变量替换后体）；
- ④-2 的 rule/fact 模板实例化及其条件；
- ③ 的静态展开/求值路径；
- 名字层、FE-5 效应、模块装载、深度保护、GCT 声明/类型侧（④-3）。

**为什么需要单独的 ④-4**：S3 计划只让类型检查报 D3 + #17，S4 不改报告；GIR 现有 369 个报点里，除 D4 11 行外还有大量普通体的类型/重载/转换/控制诊断。把它们留给 GIR，等于阶段 4 仍报语言诊断，和“类型检查收口”矛盾。④-4 不是给 ④-3 收尾，而是一条独立工作流；这是本页建议 4 票的理由。

### 5.2 现在能用的记录/缺口

- 类型检查已有 `TypedTree` 的 `type`/`expected`/`selected`/`binding`/`pending` 记录，以及 T3/S3 的 `UseSite`/`Resolution`/`ResolvedOperator`/循环/解包/窄化等事实；`OverloadResolver` 已有 `no_match`/`ambiguous`/`unmet_condition` 等状态（见 `typecheck/overload.h`、`typecheck/overload_resolver.cpp`）；但类型检查目前不把这些变成诊断。
- 需要补的是**报告**与 D4 条件/位置对齐：调用不适用/歧义/条件不满足、参数/返回/赋值/控制条件、枚举/标签/复合/字面量转换、解包/rest/with 等普通路径；不得在 ④-4 新造第二套选择/转换逻辑。若某 GIR 判断没有对应记录，先在 ④-4 的键清单里列为缺口，复用 T3/S3 记录或补记录（补记录属 ④-4 的小改，补检查器属另票）；不把 GIR 的判断复制一份。
- 诊断 sink 已接（`TypeChecker` 持有 diagnostics）；报点要带原起点/位置/名称，按旧行为同 key/同条件/同位置；多错首报/条数可与旧 GIR 不同（D-1220-57），但两次运行逐字节同。

### 5.3 键/报点清单（开工第一件事，零构建）

在 ④-4 开工前（或 ④-3 期间）先产出只读清单：**GIR 每个 `SemanticDiag` 键（206）及其 369 个报点**逐项标注：

- 归属：①/T3、②、③、④-1、④-2、④-3、④-4、名字层、FE-5、模块、深度；
- 条件/调用者：实例专用、普通专用、共享；共享的列出调用者；
- 目标报告：类型检查的哪条记录/哪个报点，位置/条件；
- 删法：④-4 本票删、② 已删、T3/S3/S4 已删、③/名字/FE-5/模块待删（列“仍在”）。

清单不进源码（放 `D:\Temp\fe2-4-<...>`）；用 `git grep`/读码即可。**不要在清单里把 369 个全部认领**：至少排除 `builder_static`（42）、`builder_generics`（27）、`builder_rest`（24）、`builder_when`（12）、`builder_modules`（23）中的 ②/③/模块/规则路径；最终以逐点归属为准。若普通体实际点数/修改量超过一票的约 1.5 倍，按 D-1220-55 的做法**先报 Lead**，申请拆票（可能 ⑤），不自行加。

### 5.4 D4 11 行的删侧（f9eff）

记号：GCT 32 点全归 **④-3**；GIR 24 点按“谁接住”分；行结清要求两侧都清。共享 GIR 点要等所有调用者被接住，不能只看一个调用者。

| # | key | GCT 侧（④-3） | GIR 侧（谁删；条件） | ④-4 备注 |
|---|---|---|---|---|
| 1 | `CollectionKeyNotAllowed` | `builder_type.cpp:1863` | `builder_generics.cpp:3097` + 调用者 `builder_expr.cpp:1348`、`builder_generics.cpp:3183`（② 两个调用者都接住即可整函数删；否则 ④-4 复核后删） | ④-3 + ②；若 ② 未整删，④-4 用普通/实例记录接 |
| 2 | `ConstasValueNotConstant` | `builder.cpp:2236`；`builder_type.cpp:1548,1594` | `builder_call.cpp:2713`；`builder_generics.cpp:1299,1306`（② 实例；④-2 rule/fact；④-4 普通 constas/with 调用） | 按调用者分；④-4 只删普通侧，不抢 ②/④-2 |
| 3 | `DimensionMismatch` | `builder_data.cpp:813,1020` | `builder_call.cpp:1814`（② 实例范围；③/④-4 普通维度/with 绑定） | ④-4 接普通；不删除 ②/③ 未接住的共享点 |
| 7 | `InvalidTypeArgument` | `builder_type.cpp:87,123,1232,1340,1616,1636,1879` | `type_arguments.cpp:382,390`（② 显式/泛型；T3/③/④-4 普通/算子被调用者/静态） | ④-4 只删普通调用者；共享点列剩余 |
| 8 | `LambdaParameterWithoutType` | `builder_type.cpp:517` | `builder.cpp:1542,1549,1564`（② 实例 lambda；S3/④-4 普通） | ④-4 等 S3/②；不重查已覆盖体 |
| 9 | `LiteralNotRepresentable` | `builder_data.cpp:138,162,168,631,652` + `builder_internal.h:482` | `builder_diagnostics.cpp:2488,2568`（②/S3 实例；④-4 普通转换） | ④-4 按普通转换接；不删仍有 ②/S3 调用者的点 |
| 10 | `OperatorOverloadInvalid` | `builder.cpp:939,951,962,976`（声明形状 4 处） | `builder_call.cpp:3722,4044`（`!=`；T3 记录已在，但类型检查尚无报告；建议 ④-4 接住后删；或 T3 补一笔） | **需裁 #4**；GCT 4 处 ④-3，GIR 2 处 ④-4/T3；少一边行不结 |
| 11 | `PackExpansionNeedsOnePack` | `builder_type.cpp:252` | `builder_rest.cpp:990`（③ 静态/rest；④-4 普通 rest） | ③ 依赖；④-4 只接普通，未接住不删 |
| 16 | `TaggedTypeNesting` | `builder_type.cpp:176` | `builder_generics.cpp:3176`（② 实例） | ② + ④-3；④-4 不接 |
| 17 | `TupleUnpackingCountMismatch` | `builder.cpp:757,889` | `builder.cpp:2054`、`builder_control.cpp:3253,3367,4400`、`builder_with.cpp:397`（S3/S4 普通；② 实例） | S3/S4 已接住的由 S3/S4 删；④-4 只复核剩余，不重复报 |
| 18 | `TypeFunctionNotApplicable` | `builder_type.cpp:1700,1798,1805,1833` | `builder_generics.cpp:3963`（② 实例；③/④-4 静态/普通 `resolveTypeNode` 共享） | ③ 依赖；④-4 只接普通，未接住不删；行 18 可能等 ③ |

**非 11 行（不归 ④，只列以避免误认）**：

- **行 4/12/13**：名字层；**行 19**：名字层（含 `using`，见 §5.5）；**行 14/15**：③；**行 20**：FE-5；**行 6**：模块装载；**行 5**：深度；**行 21**：20 外，GCT 值位可顺带、名字层侧另算。
- **20 行整体**：④ 结清自己接住的 GCT/GIR 点；名字层 4/12/13/19、③ 14/15、FE-5 20、模块 6、深度 5 各自有票才整体闭。**“②+④ 完整结清 20 行”只在其余目标层同期接住时成立**；本页不把外部票算进 ④。
- **行 5/6/21**：按 D-1220-55 先不删、实测后定；若同键两层，按 Q7 拆两个诊断/搬目标层；不设永久例外。

### 5.5 行 19/`using` 的跨车依赖（N-1）

D4 行 19 的目标是名字层：GCT `using` 2 处（`gct/builder.cpp:291`、`:2425`）+ GIR 6 处（`gir/builder.cpp:825`、`builder_expr.cpp:1175`、`builder_modules.cpp:1656,1705`、`builder_operators.cpp:1061`、`builder_static.cpp:371`）。D-1220-55 Q7 把 `using` 的解析搬到名字层。

- 名字层现在已有 `usingFrames_`/`throughUsing` 的查找，但没有在**声明处验证 using 目标**；GCT 目前先 `usableNamespace` 验证并报 `UnresolvedReference`/`ValueWhereTypeRequired`（`builder_type.cpp:2184-2196`、`builder.cpp:291/2425`）。这与 §2.2 的 GCT 先 abort 是同一类缝：若名字层树后验证，GCT 不能先报/先 abort 同一个 using。
- 本页建议单列 **N-1（名字层，④ 外，1 票）**：名字层声明处验证 using 目标 + 覆盖 `using` 解析 + 接住/删 GCT 2 处和 GIR 6 处；GCT 的 type scope/using frame 构造仍留，只把验证/报告搬走。它需要 GCT 停止报 using 错误（不是 ④-3 的书面类型入口），并要防止后续未解析名字的级联；验证负例只报 using 错误。
- 若 N-1 不立，行 19 不能闭；④-4 不得把行 19 GIR 6 处算进自己的接住（名字层才是目标）。GIR 其余 `UnresolvedReference`（值/算子/静态）仍归名字层，见 `D:\Temp\c1216-218-d4-deletion-side.md` §5/§6。
- 名字层 4/12/13/19 是否合成一票或拆票，是 Lead 的名字层预算；本页只要求行 19 至少有 N-1，且不与 ④ 混计。

### 5.6 验收（④-4）

- 键/报点清单（§5.3）完成；每个本票负责的键有目标报点与负例；共享点列“仍在/剩谁”。
- 类型检查报点：同 key/同条件/同位置/同名称；单错与旧一致；多错允许首报/条数差，但两次运行 stdout/stderr 逐字节同（D-1220-57）。
- GIR 本票负责的普通报点 grep 为 0；未接住的 ②/③/T3/S3/名字/FE-5/模块点**保留并列出**，不伪称删净；无永久双层。
- D4 11 行：逐行核 GCT 32 点与 GIR 24 点；④ 负责的接住/删点有负例/证据；行结清需两侧/所有调用者都接住。不得因 ④-3 删了 GCT 就说行结清。
- 点名：`compile/literals`、`compile/literal_context`、`compile/enum`、`compile/tagged`、`compile/tags`、`compile/collections`、`compile/spread_literal`、`compile/rest_params`、`compile/with_arguments`、`compile/with_overloads`、`compile/operators`、`compile/equality`、`compile/function_values`、`compile/lambda_inference`、`compile/return_type`、`compile/expected_type_through_calls`、`compile/expected_type_loop`、`compile/type_identity`、`compile/overloads`、`compile/namespace_rules`（以实际存在者为准）；整树 fast；整树全量快照（§6.3）；D4 负例逐条进相应 plan。
- 若清单显示普通体工作量超 1.5 倍，先报 Lead 再拆；不在 ④-4 里偷偷少接/留给 GIR。

---

## 6. 验收与读数（每票）

### 6.1 D4 判据

- **一条诊断只由一层报**：同一 key、同一条件、同一报点/位置只出现在目标层；不保留 GIR→GCT 或 GIR→typecheck 的永久双层。
- 目标层接住 = 条件/位置/名称/文字与旧报一致，且旧报点删除；对共享点，先确认所有调用者都被覆盖，再删。未接住不删。
- GCT 与 GIR 的点**分开计数**（GCT 32/GIR 24 是 11 行的当前点数；D4 20 行的其他行按各自目标层计）；“键搬了”不等于“点删了”。
- 行 10 有两个条件（GCT 声明形状、GIR `!=`），都归类型检查；缺一边则行 10 未结；不能拿 GCT 4 处的完成替代 GIR 2 处。
- 不新增/改 golden、`known_fail`、`baseline.json`；测试若需加负例，按 `agents/test.md` 同票加；新增/修改 `.cml` 要带 AST 记录。

### 6.2 点名计划、整树 fast、每票读数

- **每票 1 次 Release**；`camel-remote.ps1 -Path <树> -Plan ... -Tier fast -Backends all -Jobs 8` 读点名计划；**同一构建**再读整树 `test/plans` 的 fast 层；对照 Lead pin 的最新的 fast 红账逐名：**0 新红/0 新崩**。**skip 不算绿；不读 slow/all，不声称 slow/all 层**。
- 点名计划见 §2.3/§3.4/§4.3/§5.6；整树 fast 对 ④-1/④-2/④-3/④-4 都读（每票在自己的构建上读一次；**同构建不重复读**，照 S3-1/T3/S3-4 先例）。当前 f9eff 的表不是 ④ 的基表：基表由 Lead 在 **② 落点后** pin；若 270/S3-2 改变尖，复点后再 pin。
- 每票交回附 `[SUMMARY]` 原文、失败名、是否新红/新崩、`timedOut`/`crashed`/`notrun`、树 clean、构建/读数 run id；不以“计划全绿”掩盖已知红。

### 6.3 `fe-snapshot`（D6）

- ④ 开始前（② 落点、④-3 起票前）拍**全量**基线：`node scripts/fe-snapshot.mjs take --out D:\Temp\fe2-snapshot\<landing>\full\ --camel <Release 安装> --jobs 8`；基线不进仓库。每票点名计划前后可拍 `--plan` 的小快照；④-4 退出再拍全量 `--after`，`compare --before <基线> --after <after> --json <报告>`。
- 判据（按 D6）：规范形图 + 诊断逐 case 比；**允许的已知差只有** C-1216-241 的 5 个名字、`ExpressionNestedTooDeep` 位置、安装前缀；其余差异逐条归因/修复；**不得 only-after**（旧有 case 不能在 after 消失），不得批量更新快照。多错 case 因报告层前移产生的差异，必须逐 case 登记并确认在 D-1220-57 的允许范围；单错诊断应同名/同位置。
- 当前已知全量读数作参照：FE-2 S0 `df596dd0` = 4422 cases / 3279 graphs / 4422 diag；FE-1 尾 = 4425（4417 same/8 diff）。④ 的实际全量以 ② 落点重拍为准，不把旧数字当结果。
- 若 ④ 的测试新增 `.cml`，按 §6.4 更新 AST 记录；快照全量应包含新增 case，after 不能只补新 case 而丢旧 case。

### 6.4 守卫/AST/树/痕迹

- `node scripts/guards.mjs`：0 guard above baseline、0 over cap、0 unreadable、0 without baseline。
- `node scripts/check-ast-hashes.mjs`：0 stale；若同票新增/改了 `.cml`，按 `test/tools/parsecheck/check.py snapshot --update --only <文件>` 逐个改，不用批量更新。
- `node scripts/check-process-traces-commits.mjs --root . --base <base> --tip <tip>`：0 traces；`git diff --check`、`git status --porcelain` 空、`TREE_STATE=clean`。
- 不提交构建产物；不改 `internal/work` 以外本任务不需改的东西；不推枝（除非 Lead 另派）。

### 6.5 多错确定性与诊断顺序

- 每票对多错程序（模块装好/实例化后、含类型错/实例错/普通错交错）用同一 Release、同一输入跑**两次**：诊断名、顺序、位置及完整 stdout/stderr 逐字节相同，`diff` 为空；这是每票验收项，不是只 ④-4（D-1220-57）。
- 因为类型检查在 GIR 前，④ 后多错的首报/条数可与旧 GIR 不同（允许）；单错仍须与旧一致。差异逐例登记；不能用“多错不同”掩盖单错错位。

### 6.6 交回（每票）

枝上本地提交 + 读数原文 + 卡号 + 本票“新增/移动诊断清单” + 本票未接住/仍在清单 + `git diff --stat`/code-size（若工具已有）+ 守卫/AST/clean 结果。未决定项不自行替 Lead 裁；超过预算/估算先报。

---

## 7. 边界/不做（避免把 ④ 变成无底洞）

- **不重做 ②**：实例体、类型变量绑定、实例键/表、泛型函数实例化、类型函数在实例化上下文求值归 ②；④ 只用其结果。④-4 不把实例体再检查一遍；④-3 只做 GCT 书面类型（不在 ② 的实例上下文）。
- **不重做 S3/S4**：进入/绑定/循环/解包/捕获、D3/#17 报告、读点翻转/删旧归 S3/S4；④-4 不新增第二遍 walk；④-1 不搬捕获名字/边。
- **不做 ③ 的静态展开/求值器合一**：`builder_static.cpp` 的 42 个 GIR 报点、静态展开的 ②/③ 归属不因 ④ 顺手改；④-4 只删自己接住的普通点，**不删 ③ 尚依赖的共享点**。
- **不做名字层**：行 4/12/13/19 归名字层；行 19 另立 N-1（§5.5）；GCT 的 `using` 报告不由 ④-3 顺手改。
- **不做 FE-5 的测量**：不新写第二套资源/效应分析；不把 `effect_analysis` 重写一遍；④-1 只接类型层分量/接口。若需时序调整，先裁。
- **不改语言规则/图语义**：同样的输入同样的图/诊断；图的规范形只允许快照中列明的已知差；不为了通过测试改期望。
- **不留两条路/开关**：不保留旧 GCT/GIR 作为 fallback，不新增“新旧类型检查”开关；错误后不建图/不建 GIR。
- **不把 20 行说成 ②+④ 独立闭**：行 5/6/19/20/14/15 等外部目标层未接住时，如实列“仍在”。
- **不碰 `fn-values` 254 枝**：本页零构建、只读；254 的 C 验收等 Lead 另告 270 落点。

---

## 8. 需裁/风险（按影响排序；已裁见 §10）

| # | 事项 | 需要谁/何时 | 本页建议 | 不裁的后果 |
|---|---|---|---|---|
| 1 | 普通体收口的外延（宽/窄）与 ④ 票数（4/3）；②+④ ≤9 的预算 | Lead，④ 起票前 | 宽口径 + ④ 4 票；若预算必须 ≤9，压 ② 或接受 3 票降级；不建议另立 ⑤ 后仍称 ④ 收口 | ④-4 无预算；普通体仍由 GIR 报；或 ④-3 超大不可回退 |
| 2 | GCT 书面类型检查的入口（A/B）与“结构类型构造是否也搬” | Lead，④-3 开工前 | A：类型检查书面类型层在构树时调用，GCT 不判/不报；结构类型构造仍 GCT；`TypeChecker::check` 不变 | GCT 先 abort 的类型检查后跑不通；或 ④-3 偷加侧表/第二份类型 |
| 3 | 函数型的资源/捕获/效应边界与时序（D-1220-55 Q5 的落地） | Lead + FE-5，④-1 开工前 | 类型层分量由 ④-1 SCC 定；FE-5 保留实测效应事实；不重测；若实测资源入型，按契约定时序并只写一次 | 双份资源测量/两套 SCC；或 ④-1 在构树前拿不到最终资源 |
| 4 | 行 10 GIR `!=` 2 处：T3 已落但不报，谁接住 | Lead，④-4 开工前 | ④-4 用 T3 记录报并删；或 T3 补一笔；GCT 4 处仍在 ④-3 | 行 10 永远两层，或 ④-4 误以为 T3 已接住 |
| 5 | 行 19/名字层 N-1 票 + 名字层 4/12/13/19 的预算；GCT 先 abort 的 using 缝 | Lead/名字层，④ 前或并行 | 单列 N-1（1 票，④ 外）；名字层验证 using、GCT 停报/停 abort；不与 ④ 混计 | 行 19 无法闭；20 行整体一直“未结” |
| 6 | ③ 的共享 GIR 点（行 11/18，及行 3/7/9/17 的静态路径）与“20 行完整结清”时点 | Lead，④-4 验收前 | ④ 只接普通/GCT 自己负责的点；③ 依赖点列“仍在”；20 行整体待 ③/名字层/FE-5/模块/深度 | ④-4 无法删净 11 行 GIR；或误删 ③ 依赖点导致图/诊断回归 |
| 7 | 普通体键清单/工作量（369 报点/206 键）；是否需第 5 票 | ④-4 开工先做清单，超 1.5 倍报 Lead | 先清单后动手；超量先报，不自行加票；④-4 可拆“调用/控制/字面量/类型” | 一票吞 150+ 报点，验收/回退困难 |
| 8 | 缓存读回（`builder_cache.cpp` 181–245 等）与函数型/效应数据 | ④-1 前与 cache owner 对 | ④-1 读回走同一类型记录/事实；不允许缓存重建第二份函数型；`module_cache_readback` 必跑 | 缓存命中时函数型/资源与现场构建不一致 |
| 9 | 当前尖与 ② 落点/表/行号 | ④ 起票时 Lead pin | ② 落点后复点并 pin 表；不拿 f9eff 行号直接开工 | 读数过期、删点错位 |
| 10 | rule/fact 实例体的类型检查归 ② 还是 ④-2 | ④-2 与 ② 开工前对清 | ② 的实例体检查若覆盖 rule/fact，则 ②；否则 ④-2 接住记录/报告；不留给 GIR/④-4 | 三不管，或 GIR 继续报 rule/fact 实例体 |

**待实测/落点（不是待裁）**：行 5 的 GIR 深度保护、行 6 模块装载一处化、行 21 名字层维度知识；④-2/④-3 实际落点与接住证据；A 入口的编译期行为。这些按 D-1220-55 先不删、实测后定，不设永久例外。

---

## 9. 本页未做/限制

- 零构建、未跑 clang/构建/计划/快照；所有“读数”都是**拟验收条件**，不是结果。
- 未改任何仓库文件；未建枝；未碰 254 枝；未动 `D:\Projects\Camel` 主检出。
- 行号是 f9eff 的 grep/读码；D4 表的部分旧锚点已平移，本页按新尖重核的 11 行 32/24 点与主要锚点；实施前仍需按 ② 落点复点。
- 本页只排 ④；②/S3/S4/③/名字层/FE-5 的既有计划和落点不在本页重排；只列依赖与结清条件。
- 结论：**④ 建议 4 票（④-3 → ④-1 → ④-2 → ④-4），4 次 Release；需 Lead 裁“4 票/预算、GCT 书面类型入口 A、函数型资源边界、行 10 `!=`、行 19 N-1、③ 依赖的 20 行结清时点”。不接受把普通体留给 GIR 或把 20 行说成 ②+④ 已闭。**

---

## 10. Lead 裁定（已收；后续票以本节为准）

- **收件/状态**：Lead 已收本页；本页 §0.3/§8 的待裁项以下文为准。**④ 尚未派票；先回待命**。270 落点尚未到 → 先做 254 C 验收；期间不动 254 枝、不另起读数。
1. **票数/范围**：**宽口径 + ④ 4 票**（④-3 → ④-1 → ④-2 → ④-4；4 Release）。②+④=10（② 6 + ④ 4）超出 D-1220-55 的 ≤9；Lead 按默认接受 +1，已报决策者确认；若被压回 ≤9 再定（优先压 ② 或接受 3 票降级，届时另告）。**② 落点前不动。**
2. **入口**：**A**——类型检查的书面类型层在 GCT 构树时调用，GCT 不再自己判/报；结构类型构造仍 GCT；`TypeChecker::check` 仍树后；不改树、不加侧表、不做第二真源（书面类型语义只有一份实现，在 typecheck）；可用 GCT 已解析类型名/作用域，但**不复判名字解析**。行 19 `using` 不在 ④-3 改（归 N-1）。
3. **函数型**：④-1 按 SCC 定**类型层**分量（结构/退出、书面资源承诺、捕获位置分量）；FE-5 的 `effect_analysis` 保留实测效应/可达事实与其图 SCC；不重测、不写第二份函数型、不搬捕获名字/边。**若 D-1220-55 Q5 要求实测资源也入 `FunctionType`，④-1 起票前回通道裁**（与 FE-5 对齐时序）。
4. **行 10**：GIR `!=` 2 处归 **④-4**：用 T3 已有 `ResolvedOperator` 记录在类型检查报 `OperatorOverloadInvalid` 并删 GIR 2 处；GCT 4 处归 ④-3；少一边行不结。
5. **行 19/N-1**：N-1 单列（名字层，④ 外，1 票）：名字层声明处验证 using 目标 + 覆盖解析 + 接住/删 GCT 2 处 + GIR 6 处；不与 ④ 混计；名字层 4/12/13/19 预算另算；N-1 起票由 Lead 另派空位。**GCT 先 abort 的 using 缝在 N-1 处理**：GCT 停报 using 错误，但 GCT 的 scope/using frame 构造仍留；验证负例只报 using 错误。
6. **20 行整体**：④ 只对自身接住/删点负责；③/名字层/FE-5/模块/深度 的依赖点列“仍在”，不宣称整体闭；结清时点随各目标层落点，最晚 02:00/EOD 的报告报“仍未闭的”。
7. **读数/验收**：照本页 §6–§7。每票 1 Release + 点名 fast + **同构建**整树 fast（照 S3-1/T3/S3-4 先例；不跑 slow/all；同构建只一次）+ 点名前后小快照 / 全量基线在 ② 落点后重拍；D6 允许差逐条登记、不得 only-after；一诊断一层、按报点计数（GCT 32/GIR 24 分开）、不多报不改语义、不新增/改 golden、同票加负例+AST、多错两次逐字节同、guards/AST/clean。
8. **起票时机**：② 落点后复点行号并 pin 表再起 ④-3（④ 尚未派）；④-1 起票前回 ③ 的裁；若 Q5 实测资源入型，按第 3 条先回裁。
9. **先待命**：270 落点尚未到；先做 254 C 验收；期间不动 254 枝、不另起读数。