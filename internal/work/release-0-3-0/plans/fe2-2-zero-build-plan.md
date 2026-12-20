# FE-2 ②（实例化检查）零构建计划

- 事项：C-1216-218（FE-2 / Q8 / FE-3）；车道 `lane-moved-witness`；Lead `lead`。
- 读数基：原 `e946f2f610`；**D-1220-89 复核 @ `origin/integration` `5e80518e0262221f19f7675042c7bdb9aff7e026`**（复核时尖 `8a6dfcbc67204ad4b76030804135c8abb9103831`，`src/compile` 相同）。**0 构建、只读、不推、不改代码**；本页是已按 D-1220-55 定的计划，不是派工，也不含已做读数。
- 状态（D-1220-89 复核，2026-12-20）：S2 merge `b7c388c402`、S3 merge `8d93ae5681` 已落；S3-1 `0495a20165`、S3-2 `aad418808d` 已落；**S3-3 `90dcea9dc2` 在飞、未并入**；S4 未落；`C-1216-210` 已落；类型检查 @5e **0 诊断**；S3-3 分支仅见 `TupleUnpackingCountMismatch` 1 处，**无 D3 的 `StreamCaptured`/`ClosureAssignsCapturedName`**。
- **复核计数（@5e）**：20 条 GCT/GIR 报点路径 **107**（GCT 59 / GIR 48；行 18 GCT 4 处，新增 `gct/builder_type.cpp:1805`）；21 条 **109**；TSV `D:\Temp\c1216-218-d4-report-sites.tsv` 已重生成：**502 数据行**（GCT 143 / GIR 356 / NAME 3；501→502）。组成变化：+GCT `TypeFunctionNotApplicable`（3→4）、+GIR `CacheBodyLoadFailed`（`gir/builder_cache.cpp:1326`，新键）、−GIR `CallTooManyArguments`（@5e 已无直接报点）。TSV 头改为真制表符（旧头为字面 `` `t ``）。
- 依据：`agents/refactor.md`；`docs/design-principles.cn.md` 5.5/5.6/6.5；`docs/design/architecture/abstractions.cn.md` §8；`internal/work/release-0-3-0/frontend-rewrite-spec.cn.md`；`D:/Temp/fe-step2-plan.md` 的 ② 节（60–74）；`D:/Temp/fe2-s2-zero-build-plan.md`；`D:/Temp/c1216-218-d4-table.md`；`D:/Temp/fe3-zero-build-plan-v3.md`。
- 裁定基线：**D-1220-55 已裁 Q1–Q7**（Lead 转报：Q1 立 ④；Q2 实例 A + 条件；Q3 ②-1 先切模板/候选源；Q4 rule/fact 模板归 ④；Q5 函数型资源/SCC 归 ④/FE-5；Q6 声明模块归属+程序唯一键；Q7 取消永久双层）。本页 §6 记录落地；§0/§5 不再把 Q1–Q7 写成待裁。

## 0. 结论

1. **② 是 ① 收口之后独立的下一切刀，不是 S2 T3 的一部分。** T3 是 ① 侧（算子、`when`、`typeof`/TypeOracle、探针），只冻结类型函数/条件/常量接口；② 用它，不重写它，不新起第二套求值器或重载解析器。顺序按 D-1220-55：**T2→T3→S3→S4→②→④**。
2. **② 只接实例化侧**：模板描述、类型变量绑定、实例键/实例表、泛型调用、实例体检查、类型函数在实例化后的结果、GIR 只读。**GCT 书面类型函数/声明形状、函数类型（含资源/捕获）按 SCC 定型、generic rule/fact 模板实例化、以及 ④ 的体检查收口，不在 ②**；D4 类型检查 11 行的“②/④”是一包，11 行要两刀都落才算逐行结清；其余行按各自目标层。**GIR 的很多报告点不是泛型专用**：`resolveTypeNode`、`inferTypeOf`、字面量转换、`!=`、元组解包等仍服务普通路径；② 只删实例分支/实例专用站点，共享站点要等 ④/T3/S3/③ 把其余调用者也接住后才能删。（`rejectInvalidCollectionKey` 的 GIR 两个调用点按注释都是类型变量替换后的路径，见 §2/§5。）
3. **预算（D-1220-55）**：② 本体 **≤6 票**（每票 1 Release）；④ **已由 D-1220-55 立**，2–3 票（建议 3）；②+④ **≤9 票**。原“④ 不立风险”已由 D-1220-55 消掉；④ 的验收必须完成 GCT 书面侧与 rule/fact 模板，不能再回落到 ②。
4. **D-1220-55 已裁 Q1–Q7，不再写“待裁/永久双层”**：Q2=A+条件（只克隆实际被请求的实例、按（模板,实例键）缓存、同一实例只克隆一次）；Q3 模板导出/候选源由 ② 负责、②-1 先切；Q4 generic rule/fact 模板归 ④；Q5 函数型资源/SCC 归 ④/FE-5；Q6 声明模块归属+程序唯一键；Q7 以“每条诊断只由一层报”为准，**无永久双层例外**：行 10 的 GCT 声明形状 4 处由 ④ 类型检查声明侧接住后删，行 19 的 GCT `using` 2 处由名字层接住后删；行 5/6/21 先不删、实测后定。20 行仍“现在一条不删”。详见 §6 与删侧文件。

## 1. ② 要做什么（验收对象）

按语义顺序，② 必须做到：

1. **模板描述只来自声明侧**：当前模块与导入模块的泛型函数，以声明（模块、限定名、重载组与序数、头部类型参数、声明型、`when`/默认/`with`/rest/constas 形状、函数节点和声明模块的树）描述；不再从 GIR 的 `GenericTemplate`、图的句柄或 `ProgramState` 取模板。导入模板经模块导出读到的是这个声明侧描述。
2. **类型变量与参数绑定**：类型参数按位置/命名/显式 `::<...>` 绑定；`constas`、范围/维度（extent）、`with` 类型和 `with` 值（`with` 默认与实参）进入同一组绑定；绑定必须能查询、能传播到嵌套模板与实例，不依赖"当前 GIR builder 的绑定栈"。
3. **类型函数在实例化上下文求值**：把含类型变量/`typeof`/`match type` 守卫/包的类型表达式在绑定后求成具体类型；使用现有纯类型层（`TypeCallType::evaluate`/`evaluateWithValues` 等）与 T3 的 `TypeOracle`/条件/常量入口，不写出第二个求值器；③ 统一求值器时替换实现而不改接口。具体类型函数在 GCT 书面位置的构造与检查留给 ④（D-1220-55 Q1）。
4. **调用解析与实例键**：按 T2/T3 已选中的候选/使用点做实例化；**不重新跑候选选择**。显式类型实参、从实参/期望类型推导、`constas` 常量、`with`、rest/包、泛型函数值与泛型算子实参都归到模板和键。实例键至少含模板身份（声明模块 + 限定名 + 声明签名 + 重载序数）与类型/`constas`/范围实参；不得以节点地址、图地址、构建顺序或 GIR 模板指针作键。同一程序同一键只有一个实例。
5. **实例表与旁表（D-1220-55 Q2=A+条件）**：实例表为“（模板, 实例键）→ 实例记录”；**只为实际被请求的实例克隆 GCT 子树**，按（模板, 实例键）缓存，**同一实例只克隆一次**；克隆出的子树和它的 `TypedTree` 记录由该实例记录持有，按 `Tree::idOf`/实例键可查。每个实例记录至少能给出：模板身份、实参绑定、实例的结束类型/函数型（可含尚未由 ④ 定下的资源部分）、实例体节点/记录、失败状态与失败诊断、依赖/打开状态。必须是**类型检查的旁表**，随类型完整树一起被 GIR 读取，不是第二棵树或第二套图。克隆只在实际实例化/实例体被请求时发生，不在登记模板或 ②-1 时预克隆。
6. **实例体检查与诊断**：对每个实例体按声明模块上下文检查（类型、重载、`when`、静态分支、退出型按 D8），错误报在实例化处或声明处中现有诊断约定的位置，并带调用链；失败实例缓存为失败，后续同键调用不再重复报；递归、增长、深度设界，防止实例爆炸。诊断只由类型检查这一层报；GIR 不再报同一实例检查。D2 的“体失败回退”不在 ②。
7. **记录与消费**：类型结果、选中的模板/实例、实参绑定、类型函数结果进旁表（`TypedTree` 及实例记录）；GIR 对泛型调用只读“实例是哪个、类型是什么、体从哪来”，不得再推断类型、选重载、求类型函数或为推断建临时图。**被 GIR 读取的实例节点是克隆树里的节点**；原模板树不写实例类型记录。
8. **导出一致**：模块导出的泛型符号从 GIR 的模板载荷换成声明侧描述；单位缓存/清单里的实例行与键、实例归属（声明模块，Q6）与全程序实例表一致；跨模块调用同一实例不重复造、不重复克隆。缓存命中与重载后重新声明必须给同一个键。

**非目标（② 不做）**：改变语言规则；重写资源/捕获/FE-5 效果分析；把函数型按 SCC 一次定下（④/FE-5）；**generic rule/fact 模板实例化（D-1220-55 Q4：归 ④）**；写/改 GIR 的捕获、SSA、静态展开、rest 内联等图机制；搬 ① 的旧选择/旧类型推断（S4）；FE-3 机械改图；③ 的静态展开与求值器合一；D2 回退；D4 删侧收口（归 ④/名字层/③/FE-5/模块/深度）。

## 2. 落点：现在是什么、保留/替换什么

### 2.1 现在（复核 @ `5e80518e`；原基 `e946f2f610`）

| 位置 | 现在做什么 | ② 处置 |
|---|---|---|
| `src/compile/src/gir/builder_generics.cpp`：`registerGenericTemplates` 284、`instantiateGeneric` 3183、`genericValueFor` 1163、`chooseGenericOverload` 1695、`resolveGenericCall` 1928、`instantiateForCall` 1942、`settleGenericOperatorArguments` 2743、`resolveTypeNode` 3839、`visitTypeNode` 4009、`inferTypeOf` 3699 | 模板登记、懒实例化、实例体建图、实例化后类型函数/`typeof` 求值、泛型值/算子实参、错误诊断 | **替换/删除**：实例化移入类型检查；GIR 只留“按实例记录建图”；**实例专用的**类型函数/`typeof` 求值与诊断迁出；`resolveTypeNode`/`inferTypeOf` 仍被普通 cast、`static` 展开、显式类型实参调用（`builder_expr.cpp:1261,1314`、`builder_static.cpp:582,908,1354,1659`），这些共享入口留到 ④/③ 覆盖其余调用者，② 不整函数删 |
| `src/compile/src/gir/builder_types.h`：`GenericTemplate` 126、`GenericInstance` 80、`genericTemplatesOfEntity` 178 | GIR 的模板对象、实例记录、模块实体载荷读取 | **替换**：泛型函数的模板描述和实例记录改声明侧/类型侧；`GenericInstance` 的图字段不再作为实例的事实来源。**rule/fact 模板的 `GenericTemplate` 使用者随 ④ 迁走（D-1220-55 Q4），② 不宣称把 `GenericTemplate` 删净** |
| `src/compile/src/gir/builder.h`：`kMaxOpenInstancesOfOne` 1983、`kMaxInstantiationDepth` 1984、`templateScope_` 1986、`typeBindings_` 1988、`extentBindings_` 1990、`constasBindings_` 1992、`instantiationDepth_` 1993、`genericDrefs_` 2020、`anonymousTemplates_` 2023、`instantiateGeneric` 2414、`resolveTypeNode` 3780、`inferTypeOf` 3789 | GIR 的绑定/模板作用域/实例深度与接口 | **删除或收窄**：泛型函数的绑定/模板栈移走；GIR 不再以这些状态做类型决策。**rule/fact 用的 `templateScope_`/`genericDrefs_` 等留给 ④，不在 ② 删**；极少数只服务建图的状态（如捕获/SSA）保留并改名，不夹带类型事实 |
| `src/compile/src/gir/builder_generics.cpp` 的 rule/fact 部分：`settleGenericRuleMaker` 611、`settleRuleMaker` 747、`settleGenericFactMaker` 803、`instantiateRuleTemplates` 898；`gir/builder.h` 同名声明 2169/2189/2196、`instantiateRuleTemplates` 343、`ruleConditionVerdict` 356；`gir/builder_call.cpp:2559–2575`、`gir/rule_templates.cpp:413` 调用 | generic rule/fact 模板的登记与实例化、规则模板表（`GenericRuleEntry`）与规则条件判定 | **D-1220-55 Q4：归 ④，不归 ②**。② 只处理泛型函数；不删/不改 `settleGenericRuleMaker`/`settleRuleMaker`/`settleGenericFactMaker`/`instantiateRuleTemplates` 及规则模板表。④ 的范围/验收见 §4.1 |
| `src/compile/src/gir/type_arguments.cpp`：`signatureForArgumentContext` 19、`visitTypeApplication` 127；`InvalidTypeArgument` 382/390 | 显式类型实参的取值与错误 | **替换/收窄**：泛型函数调用的显式实参解析/报错归 ②；382/390 也服务内建算子/无类型参数被调用者（T3/④），这些路径接住前不能删 382/390；GIR 不再解释已解析实例的 `::<...>` |
| `src/compile/src/gir/overload_candidates.cpp`：`appendTemplate` 172、`appendEntity` 205、`nameCandidates` 239、`operatorCandidates` 368 | T2 的候选源，借 GIR builder/实体/顶层图 | **② 不依赖它取模板**：模板候选要从声明/名字行/模块导出读取；算子候选仍归 T3（当前 `operator_unwired`）。**D-1220-55 Q3：模板导出/候选源由 ② 负责迁出，②-1 先切；范围=泛型函数；rule/fact 归 ④-2**；见 §2.2 |
| `src/compile/src/typecheck/overload.h`：`UseSiteKind`、`ArgView`、`ConstValue`、`ConstantBindings`、`TypeArgView`、`RowView`、`Candidate` | T2 的声明级用法/候选/裁定记录 | **保留并用**：② 消费 `Candidate`/裁定与 `TypeArgView`，需要时只**加字段**（如实例实参、`with` 绑定位置），不另起候选结构 |
| `src/compile/src/typecheck/type_oracle.*`（T3 在途） | 纯类型函数求值、`typeof` 闭包、包/守卫接口 | **保留并用**：② 给它类型/常量绑定；不能支持含绑定的求值时扩展它，不复制求值器 |
| `src/compile/src/typecheck/type_checker.cpp`：`Impl` 244–、构造 4243、`walkFunction` 3500、`checkFunctionBody` 1272、`exitTypeOfFunction` 1338 | ① 的走树、记录、D8 退出型；0 诊断 | **扩展**：加实例工作项、绑定、实例表、实例体检查与诊断；不重写 walk/重载 |
| `src/compile/include/camel/compile/gct/typed_tree.h`：`TypedNode` 97–110、`Tree::typed()` | 按 `Tree::idOf` 的旁表；注释说副本是另一上下文（实例/展开/降下）的另一个节点 | **扩展（D-1220-55 Q2=A）**：实例表存克隆 GCT 子树的根与记录，按 `Tree::idOf`/实例键索引；保留“一个节点一处记录”的读写不变量；不采用 per-instance overlay |
| `src/compile/src/module_source.cpp`：`UserDefinedModuleFrontEnd` 77–96、类型检查调用 198–213、`declareNames` 197–198、`declareModule` 调用 361–376 | 每模块先建 GCT → 名字 → 类型检查 → 声明；导入按导入序 | **改**：类型检查结果/模板描述保存在前端状态；类型检查仍须在 `declareModule` 之前；导入模块的模板描述必须可用（现导入先生成 GCT，类型检查在各自模块建树时跑）。不能把“类型检查产物”只留在 GIR `Builder` 里 |
| `src/compile/src/gct/builder_type.cpp`：`visitSpecType` 1473、`visitFuncType` 386；`gct/builder.cpp` 类型函数声明 1879–2361；`gct/builder_func.cpp` 类型参数 192/224/336 | 生成声明类型；**具体**类型函数在 GCT 求值/报 `TypeFunctionNotApplicable`、`InvalidTypeArgument` 等；泛型部分保留为类型应用 | **② 不改具体求值**（D-1220-55 Q1：书面类型函数/类型构造归 ④）。**保留**类型表达式/声明形状的构造；② 只读其声明型、类型参数与函数节点；④-3 接住书面类型函数后删 GCT 侧 |
| `src/compile/src/gct/builder.cpp` 的 `GenericTemplate`/类型函数声明辅助；`gir/program.cpp`：`buildFrom` 2167、导入错误 2190、`instanceKeyOf` 2730、实例记录 5353+ | 程序级实例/导出/导入 | **改**：实例键/记录归类型检查的实例表；程序只为图缓存/构建读；导入错误仍属模块装载（D4 row 6），② 不碰其报告层；rule/fact 模板表归 ④ |

原 ② 文件面里未单列的，按下列归口（不另起机制）：

- `gir/builder_when.cpp`：`when` 的候选/分支选择属于 T3/③；② 只消费已判定的条件与实例绑定，GIR 仍按选中的静态分支建图。② 不改 `when` 的真值表，不在实例化里重判。
- `gir/builder_static.cpp`：`match type`/`static for`/`static loop` 仍归 ③；② 的实例体检查要能看到静态分支的记录，但**不在这里展开/复制静态树**。
- `gir/builder_enum.cpp`：枚举/规则相关仍归规则引擎/③；② 只处理泛型函数实例；**rule/fact 模板（含枚举/规则里的）归 ④**，② 不顺手迁规则。
- `gir/builder_calls.cpp`、`builder_call.cpp`：调用图的建法保留；② 让它们读“实例记录/已定选择”，不再自行选泛型候选或求类型函数；显式实参/constas 的旧解释路径按 §5 逐点删。**`builder_call.cpp:2559–2575` 的 rule/fact maker 调度归 ④**。
- `gir/builder_expr.cpp`：`CAST` 的 `resolveTypeNode` 仍服务普通 `typeof`/类型变量替换；② 只走记录后的具体类型，不删普通路径。
- `gct/builder_func.cpp`、`gct/builder.cpp` 的类型参数/类型函数声明：声明侧构造保留（D-1220-55：书面检查归 ④-3）；② 只读模板参数/声明型。`gct/builder_type.cpp:1473` 的书面类型函数求值不改。

### 2.2 建议的新增/边界（不落代码，只定边界）

- 新增类型检查侧单元（名字可调，建议各 1 个职责）：
  - `typecheck/generics.h/.cpp`：声明侧 `Template`、`InstanceKey`、`InstanceTable`、绑定/实参查询；不依赖 `gir::Builder`。
  - `typecheck/instantiation.cpp`：调用/实例化工作项、类型函数与绑定的求值入口、实例体检查、失败链。
  - 旁表扩展在 `gct/typed_tree.h`；实例记录/树的所有权按 **D-1220-55 Q2=A**：只为实际被请求实例克隆子树，按（模板, 实例键）缓存、同一实例只克隆一次；实例树/记录归实例表。GIR 只读克隆树和旁表，不再从原模板树重新降下。 ②-1 副本记录按实际写进 `tree.typed()` 的副本 id（步 0 探针证），不搬位置；建图器经 `InstanceTable` 访问器读（D-1220-96 ②；Lead 裁 Shape A）；迁 overlay/发布归 ②-3/②-5。
  - **A 的实现点（D-1220-96 按 ②-1 细化稿改）**：`Tree::clone` 已克隆整棵子树（`gct/tree.cpp:786–1024`，孩子递归 `:971–973`，元数据 `:916–1006`、默认值 `:1007–1021`）；`TypedBodySource`/`Tree::typedBodySource()`/`TypeChecker::instanceFunction` 已在尖上（`f7c46e2908`；`typed_tree.h:196–208`、`tree.h:502–503`、`type_checker.cpp:1433–1466`），GIR 已用（`builder_generics.cpp:3165–3181,3662–3664`、`builder_when.cpp:941–944,1914–1916`）。**②-1 不补子树克隆、不补实例树的模块上下文切换**（副本本就在声明模块树、由声明模块检查器检查）；这两项改为**核对/收口**（元数据复制齐全、`Tree::of(copy)`/`Tree::idOf(copy)`、副本不带 typed 记录），可在现有需求路径上立即验。（`Tree::clone` 输出不带旧记录；实例化检查随后写入副本记录，以此为准。）
- 模板的**出模块描述**：现在 `core::module::Entity` 的 `generic_payload_t`（`core/module/module.h:84`）里装的是 GIR `GenericTemplate`——搬运写入点 `builder_modules.cpp:1687–1697`、`builder_operators.cpp:1037–1050`；core 只认标记（`module_source.cpp:398–404`、`definitions.cpp:448`）。② 应改成声明侧描述（可放在 `compile` 的公开类型里，core 仍只做不透明载荷），GIR 不再解释它。**D-1220-55 Q3：此迁移由 ② 负责，②-1 先切；范围=泛型函数，rule/fact 的模板/候选归 ④-2**；具体宿主/头文件归属随 ②-1 定。
- 候选源：当前 `gir::OverloadCandidates` 的 `appendTemplate`/`appendGraph` 依赖 GIR 的 `GenericTemplate`、`topLevelFunctions_`、`exports`、`preludeEntity`。**D-1220-55 Q3：② 需要一个不经过 GIR 的模板/声明候选源（至少泛型函数；原语/算子仍按 T3），②-1 先切**；`typecheck/candidate_source.h:35–39` 的算子注释已点名这类缺口。**这个迁移不是 ② 可悄悄略过的依赖**。**②-1 切法**：泛型函数候选迁到声明侧 `DeclarationCandidates`（`typecheck/declaration_candidates.*`，不持 `gir::Builder&`、不读 `topLevelFunctions_`/`ProgramState`/`GenericTemplate`）；普通图/原生/算子候选经组合留现有适配器/T3（计数、明列）；`appendTemplate` 的 name 路关闭，operator 路归 T3。rule/fact 模板候选不在此（归 ④）。

## 3. 与 S2 T2/T3、S3/S4、③、④ 的边界

### 3.1 与 T2/T3

| 归属 | T2/T3 交什么 | ② 接什么 | 不得怎样 |
|---|---|---|---|
| 候选与选择 | T2 的 `Candidate`/`RowView`/`Resolution`；T3 的算子候选/规则、`when`/`typeof` 条件 | ② 取 T2/T3 **已定**的声明/使用点和候选，不重新选；只补实例化需要的绑定字段 | 不新建第二套 `resolveOverload`，不在 ② 重判候选取舍，不用 GIR 的模板/图作候选 |
| 类型函数 | T3 的 `TypeOracle` 负责纯类型函数/`typeof`/包接口；当前 `type_oracle.cpp:133` 调 `TypeCallType::evaluate` | ② 把含类型变量/守卫/`typeof` 的实参绑定传进去，求实例化后的类型；结果进旁表 | 不复制 `TypeCallType::evaluate`；实例化路径不再走 GIR `resolveTypeNode` 作第二求值。`resolveTypeNode` 仍服务普通 `typeof`/静态/显式类型实参，直到 ④/③ 接住，不属于 ② 的“第二实现” |
| `when`/常量 | T2/T3 的条件/常量 oracle；`C-1216-210` 的 `const_eval` | ② 在实例体检查与泛型候选适用性处使用；`with`/`constas` 值走同一入口 | 不在 ② 做第二套常量折叠；③ 未统一前用现有入口，不用新语法/新规则 |
| 泛型算子实参 | T3 选 `ResolvedOperator`，识别泛型实参位置 | ② 实例化被选的泛型函数/实参，并把绑定写进实例键 | ② 不扩大算子候选集，不把“选不出算子”算成实例化错误 |

**边界判据**：② 的输入剖面上，候选选择与 `when` 真假已经由 T2/T3/③ 给出；② 若必须再问“哪个候选/哪个守卫为真”才能定实例，说明切口错了，回到 T2/T3 补字段，不在 ② 加解析。

### 3.2 与 S3/S4、③

- **S3（字面量进入/默认/`with`/rest/包/循环/捕获记录）必须先落**：② 的实例参数绑定要用 S3 的默认实参、`with`、`left` 洞、rest/包和字面量进入结果；在 S3 前做 ② 会把同一套绑定逻辑写第二遍。`with`/rest 的**记录**归 S3，**实例化这些实参**归 ②。
- **S4（① 的旧选择/旧类型推断删旧）先于 ② 落**：S4 删的是 ① 的旧选择读点，不是 GIR 的泛型机制；② 后续删除泛型机制。若 S4 晚于 ②，② 期间会同时存在两套选择/两套类型事实，正是 `agents/refactor.md` 禁止的并行实现。**D-1220-55 已定顺序：T2→T3→S3→S4→②→④**；本页不设“② 先于 S4”的备选。
- **③（静态展开/求值器合一）**：② 只按 T3/现有求值入口实例化；类型函数在 ③ 统一后换实现不改 ② 的接口。`match type`/`static for`/rest 内联仍归 ③/GIR 图机制；② 不在实例体检查里展开静态树，也不删除 GIR 的静态展开。
- **顺序（D-1220-55）**：`S2 T2 → T3 → S3 → S4 → ② → ④`；② 的零构建设计可在 T2/T3 期间做（本页），**实现不抢跑**。② 完后进 ④ 收口，不是并行。

### 3.3 与 ④（D-1220-55：已立）

**④ = 类型检查收口**，已由 D-1220-55 立，2–3 票（建议 3），与 ② 合计 ≤9。范围：

- **④-1 函数型/资源/SCC**：函数类型（含资源/捕获）按调用图 SCC 一次定下；资源分量取现有 `builder_resources`/FE-5 口径，**不重写效果分析/资源测量**；接口先对齐（旧计划 L7/L16）。② 只保证实例的**参数/返回/类型参数/constas/范围**部分具体，资源部分留给 ④/FE-5。
- **④-2 generic rule/fact 模板实例化（D-1220-55 Q4）**：把 `settleGenericRuleMaker`（`gir/builder_generics.cpp:611`）、`settleGenericFactMaker`（803）、`instantiateRuleTemplates`（898）等从 GIR 懒建图迁入 ④；规则模板表/规则条件判定（`GenericRuleEntry`、`ruleConditionVerdict`）与 `settleRuleMaker`（747）一并归 ④（规则模板表要随 `instantiateRuleTemplates` 一起迁，含非泛型 rule 登记；因为 `instantiateRuleTemplates` 读同一张表，不改规则语义；泛型 rule/fact 是 Q4 的核心范围）。**不是“待定/后定”**；落点/验收见 §4.1。
- **④-3 书面类型/类型函数/声明形状 + 普通体检查 + D4 GCT 侧收口**：GCT 在构树期求具体类型函数并报告（`visitSpecType` 1473 等），类型检查在其后跑、GCT 报错即 abort；所以 ④-3 必须接住 GCT 书面类型构造/检查，才能删 11 行的 GCT 侧；其中行 10 的 GCT 声明形状 4 处（`gct/builder.cpp:939,951,962,976`）由**类型检查的声明一侧**接住后删（不再是“另立新检查保留”）。行 19 的 `using` 2 处例外：归**名字层**接住后删，不归 ④。**普通体/非实例体检查的剩余收口**也归 ④-3（与 S3/T3 的接住按 D4 行 8/17 等分工）。
- ④ 的验收须含：**行 10 的 GCT 4 处**、**rule/fact 模板实例化**、11 个类型检查行的 GCT 侧、函数型/资源/SCC；20 行的其余归属见删侧文件。④ 接住前 ② 不删 GCT 侧，也不宣称 GIR 泛型全删。

**④ 不做的**：名字层 4/12/13/19（行 19 的 `using` 归名字层）、③ 14/15、FE-5 20（含资源效果本体）、模块装载 6、深度 5、行 21。

## 4. 票预算（② 本体 ≤6；④ 已立 2–3；②+④ ≤9）

> 每票 = 1 次 Release 构建；不把“修红续票”另开题（续修记在原票；若 Lead 要求每次重跑都计票，另加）。票数上限是建议，不是许可把未验的读数当绿。

| 票 | 内容 | 主要落点 | 票的“完成”判据（建议） |
|---|---|---|---|
| **②-1** | 实例形状/模板描述/绑定基础：**模板描述 `Template`/载荷切换、声明候选源、规范实例键、`InstanceTable` 接管副本缓存与记录；核对克隆/模块上下文（已有）；无行为切换**；绑定数据结构、`when`/默认/`with` 形状读取；模板导出/候选源先从 GIR 迁出（Q3，先切） | `src/compile/include/camel/compile/template.h`、`typecheck/declaration_candidates.*`、`typecheck/generics.*`（`InstanceTable`）、`typed_tree.h`；`typecheck/type_checker.cpp`；`builder_modules.cpp:1687–1697`、`builder_operators.cpp:1037–1050`（两处导出写入）；`builder_generics.cpp:3148–3163`（键）；候选源 | Release 构建通过；`feat/compile/generics*`、`feat/consistency/generic_values` 快照**无差异**；0 新红/崩；新计数器只有类型检查侧；不报新诊断；模板候选不读 GIR 模板（`from_gir==0`、`unbridged==0`）；**Q2 条件入验收：只在请求时克隆、按（模板, 实例键）缓存、同一实例只克隆一次**（此票证明表/键与既有克隆路径收口：克隆计数/键一致、无请求 clone 0、同键一次、表键==清单键且清单键字节不变）；**记录留检查器 overlay，但建图器必须经 `InstanceTable` 读到副本类型记录（D-1220-72 验收“按需体/实例体的算子身份到达建图器”不得退回）**；代码量在预算内，无第二套重载/求值 |
| **②-2** | 泛型调用与实例表：显式/推导类型实参、`constas`/范围、实例键、实例表、同键复用、递归/增长/深度；类型函数在实例化上下文的结果（用 T3/现有类型层）；记录实例选择/类型 | `typecheck/generics.*`、`typecheck/instantiation.cpp`、`typecheck/type_checker.cpp`；GIR 暂时不消费 | 上述快照无差异；实例键在重复构建/重载后一致；**同一（模板,键）只克隆一次、只造一次实例（Q2 条件；**键/表/克隆已在 ②-1 到位，②-2 新增的是类型检查侧发起请求、结构化实参/请求者、同键复用**）**；只克隆实际请求的实例（非请求模板不克隆）；类型函数结果与旧 GIR 对同一批泛型用例等价（只读比对）；无新诊断（或仅探针）；无 GIR 模板读取 |
| **②-3** | 实例体检查与诊断：**声明模块检查器已在（②-1 核对）**；②-3 补诊断/失败缓存/报告点与已检退出型/旁表发布（类型/重载/`when`/D8 退出型）；实例失败缓存/调用链；边界；D4 ② 侧直接行的目标层报告 | `typecheck/instantiation.cpp`、`typecheck/type_checker.cpp`；GIR 旧报告点暂时保留但不再报同一例 | 具名负例（表见 §5）在类型检查报，位置/名与旧诊断同口径；同一例 GIR 不再报（无双报）；正例快照不变；失败/递归不崩；0 新红 |
| **②-4** | 泛型函数值、泛型算子实参、`with`/`constas` 默认、rest/包、实例化中的嵌套模板；删除这些路径的 GIR 决策 | `typecheck/instantiation.cpp`、`gir/builder_generics.cpp`（删/收窄）；T2/T3 候选接口只读 | `with_arguments`、`with_defaults`、`with_overloads`、`rest_params`、`operators`、`module_operators`、`function_values`、`generic_values` 快照无差异；这些路径 GIR 不再推断类型/实例化；0 新红 |
| **②-5** | GIR 读旁表、删旧实例化/实例专用类型函数求值/已覆盖的 `type_arguments` 路径；导出/缓存实例行改声明侧；**rule/fact 模板保留给 ④（Q4），② 不动、不宣称删净** | `gir/builder_generics.cpp`、`builder.h`、`builder_types.h`、`type_arguments.cpp`、`program.cpp`、`overload_candidates.cpp`、`core/module` 载荷 | 整层受影响计划（含泛型/模块/算子/rest/with）通过；快照无差异；`instantiateGeneric`/`instantiateForCall`/`genericValueFor` 等**泛型函数实例专用**符号删除 grep 为 0（范围明列；rule/fact 若共用则保留并明列）；`GenericTemplate`/rule/fact 模板路径仍在（④ 收口）并明列；`resolveTypeNode`/`inferTypeOf`/共享诊断点按 §5 的“仍在”清单保留，不伪称删净；`git diff --numstat` 与预期删除量；0 新红/崩 |
| **②-6** | 收口：② **实例专用**删点/验收、实例前缀/缓存、全层快照、代码量与死代码扫；④ 交接清单 | 同上 + D4 表 | ② 接住的实例专用站点/实例分支 grep 为 0；**共享 GIR 站点列“仍在/剩哪些调用者/归 ④ 或 T3/S3/③”**；20 行逐行有归属（②/④/名字层/③/FE-5/模块/深度）与未结原因；整层 fast+slow 无新红；快照同/异逐条归因；未结项明列 |

### 4.1 ④ 票（D-1220-55；2–3 票，建议 3）

> ④ 已立；**不是“待定/后定”**。以下三票是本页建议的最小切法；④ 的验收必须含行 10 GCT 4 处、rule/fact 模板、11 个类型检查行 GCT 侧与函数型/资源/SCC。若任一票超界，不能在 ② 内消化，只能按 D-1220-55 的 ②+④ ≤9 重新分配。

| 票 | 内容 | 主要落点 | 票的“完成”判据（建议） |
|---|---|---|---|
| **④-1** | 函数型（含资源/捕获）按 SCC 一次定下；资源分量使用现有 `builder_resources`/FE-5 结果，接口先对齐，不重写测量/效果；函数型定型后删 GIR 的按需资源/函数型改写路径 | 类型检查函数型/SCC 工作项；`gir/builder_resources`/函数型改写；FE-5 接口 | 具名函数型/SCC 用例（函数值、递归、互递归、资源/捕获）快照同/异逐条归因；无资源重复测量；`FunctionType::withResources`/`withExitType` 等写入路径只剩类型检查一处；0 新红 |
| **④-2** | **generic rule/fact 模板实例化（Q4；现在归 ④，不再待定/后定）**：把 `settleGenericRuleMaker`（`gir/builder_generics.cpp:611`）、`settleRuleMaker`（747，规则模板表）、`settleGenericFactMaker`（803）、`instantiateRuleTemplates`（898），以及规则条件/实例值（`ruleConditionVerdict`、`gir/builder_generics.cpp:1384` `ruleWithArgumentValue`、`GenericRuleEntry`）从 GIR 懒建图迁入 ④；`builder_call.cpp:2559–2575`、`rule_templates.cpp:413` 的调用改为声明/实例表；规则引擎只读实例记录 | 类型检查/规则声明侧；`gir/builder_generics.cpp`（rule/fact 部分）、`gir/rule_templates.*`、`gir/builder.h:343/356/2169/2189/2196`、`gir/builder_call.cpp:2559–2575`、`gir/rule_templates.cpp:413`、`builder_types.h` 的 `GenericTemplate` 规则使用者 | `feat/compile/rulesets`、`rules_angle_args`、`transforms*`、`feat/modules/rules*`、`graph_facts`、`placement_fact`、`autodiff*`、`feat/transforms/*`、`feat/opt/rewrite_application`、`rule_branch` 快照同/异归因；泛型 rule/fact 每种只实例化一次；无 GIR 懒建 rule/fact 实例；GIR rule/fact 模板路径删除（与 ② 的 `GenericTemplate` 清理合并）；0 新红 |
| **④-3** | GCT 书面类型/类型函数/声明形状接住与删侧：书面 `visitSpecType` 1473 等具体求值/检查迁入类型检查（含 `TypeFunctionNotApplicable`、`InvalidTypeArgument`、`CollectionKeyNotAllowed` 的 GCT 侧）；行 10 的 GCT 声明形状 4 处由类型检查**声明一侧**接住后删；11 行 GCT 侧删除；**普通体/非实例体检查的剩余收口**；D4 GCT 侧与 4 处（10）收口 | `gct/builder_type.cpp`、`gct/builder.cpp`、`gct/builder_func.cpp`；`typecheck/` 声明/类型函数/普通体检查；D4 表/删侧 | 11 行 GCT 侧负例由类型检查报且 GCT 旧点 grep 0；行 10 的 `OperatorOverloadInvalid` GCT 4 处删、GIR 2 处待 T3 后删；20 行“目标层报/旧点删”逐行复核；整层 fast+slow 无新红；快照同/异逐条 |

**总预算（D-1220-55）**：② 本体 **≤6**、④ **≤3**，建议 ② 6 + ④ 3 = **≤9**。不能靠合并 ②-3/②-5 的验收来省：删旧与体检查必须各有可回退的构建读数；④ 三票的验收不能都并进 ②-6。

### 4.2 每票读数（建议；本页未跑）

- **共同**：构建机 Release（`npm run build`/远程工具按车道规则）；具名计划 + 与干净基同目标对照；快照 `fe-snapshot compare` 同/异逐条；`[SUMMARY]` 原文；`[provenance]`（tip、binary built、tier、dirty 空）；新增红 0、崩溃 0；`git diff --numstat`；删除票带删除符号 grep 0 与 `node scripts/code-size.mjs`（或现行代码量工具）前后数。
- **②-1**：`test/plans/feat/compile/generics.plan.toml`、`generics_rank_zero.plan.toml`、`test/plans/feat/consistency/generic_values.plan.toml`；快照**必须同**；`typecheck.candidates.*`/新实例计数只出现预期项；不新增诊断。
- **②-2**：同上 + `function_values.plan.toml`；用 `camel --gir`/快照对同一程序比旧尖；实例键日志（模块/限定名/重载/类型/constas/范围）逐项；同键一次。
- **②-3**：`compile/generics*`、`consistency/generic_values`、`compile/static_expansion`、`compile/function_values`、`compile/module_imports`；正例快照同；§5 的负例逐条在类型检查报；GIR 旧点不报（无双报）；实例失败后同键第二次不再报；深度/递归不崩。
- **②-4**：`compile/with_arguments`、`with_defaults`、`with_overloads`、`rest_params`、`operators`、`module_operators`、`function_values`、`linear/recursion_and_calls`、`consistency/generic_values`；快照同；无第二套 `when`/常量/类型函数。
- **②-5**：`test/plans/feat/compile` 受影响计划 + `feat/consistency` + `feat/modules` 中泛型/模块/缓存计划；全快照；`instantiateGeneric`、`instantiateForCall`、`genericValueFor` 等**泛型函数实例专用**符号逐名 grep（rule/fact 若走同名入口则留并明列）；`GenericTemplate` 以及 rule/fact 模板路径**列“仍在（④-2）”**，不作 grep 0；`resolveTypeNode`、`inferTypeOf`、共享诊断点另列“仍在/剩多少调用者”，不作删净；静态检查（编译/链接）；`--changed` 或受影响整层。
- **②-6**：受影响整层 fast+slow；全快照同/异逐条；D4 20 行当前状态（已接/未接/待 ④）复核；删除点 grep 0；代码量；死代码/注释/说明同步（计数/旧机制说明）。
- **④-1**：函数型/资源/SCC 具名计划（`linear/recursion_and_calls`、`linear/closures_and_state`、`compile/function_values`、`modules/autodiff*` 等，按受影响面点名）；函数型快照 vs 旧尖；资源接口/测量计数；`FunctionType` 写入路径 grep；整层无新红。
- **④-2**：`feat/compile/rulesets`、`rules_angle_args`、`transforms`、`transforms_reverse_rules_scan`；`feat/modules/rules*`（含 `rules_static_for`、`rules_static_loop`、`rules_conditions`、`rules_proofs`）、`graph_facts`、`placement_fact`、`autodiff*`；`feat/transforms/*`；`feat/opt/rewrite_application`、`rule_branch`。快照同/异逐条；泛型 rule/fact 只实例化一次；`settleGenericRuleMaker`/`settleRuleMaker`/`settleGenericFactMaker`/`instantiateRuleTemplates` GIR 路径 grep；整层无新红。
- **④-3**：11 行 GCT 侧负例；行 10 GCT 4 处删/GIR 2 处在 T3 后删；`compile/generics*`、`consistency/generic_values`、`compile/function_values`、`compile/static_expansion`、`compile/operators` 快照；GCT 侧报告点 grep 0；D4 逐行复核；整层 fast+slow；0 新红。

## 5. D4 验收映射（20 行里与 ② 有关的）

D4 的 11 行目标层 = 类型检查：**1,2,3,7,8,9,10,11,16,17,18**。② 的验收**不**把 11 行都说成“② 已结”：

| 行 | 键 | ② 做什么 | 现 GIR 侧（复核 @5e） | ② 接住证据/验收 | ④/他刀 |
|---|---|---|---|---|---|
| 1 | `CollectionKeyNotAllowed` | 实例化后的 key 检查（②-2/②-3） | `gir/builder_generics.cpp:3097`（函数；调用点 3218 泛型实例、`builder_expr.cpp:1348` 类型变量替换后的 cast 路径，注释 1347） | 泛型 `Map<T,...>`/替换后的 cast key 在类型检查报；**两个调用点都在 ② 覆盖后可整个删 3097**；GCT 书面 1863 归 ④ | GCT 书面 1863 归 ④ |
| 2 | `ConstasValueNotConstant` | `constas` 绑定/求值（②-2/②-3；③ 常量入口） | `gir/builder_generics.cpp:1299,1306`；`gir/builder_call.cpp:2713`；`builder_rest.cpp:740` 也走 `takeConstasValues` | 实例化时非恒定 `constas` 在类型检查报；同键失败缓存；泛型函数/rest 路径接住后删；**rule/fact 的 constas 使用随 ④（Q4），② 不删共享路径**，共享函数保留并明列 | GCT 2236/1548/1594 归 ④ |
| 3 | `DimensionMismatch` | 范围/维度绑定（②-2） | `gir/builder_call.cpp:1814`（`bindExtents`，constas/范围路径；1802–1818） | 实例化后范围不匹配在类型检查报；删除前核 `bindExtents` 的调用者都在 ②/③ 内 | GCT 813/1020 归 ④ |
| 7 | `InvalidTypeArgument` | 显式类型实参解析（②-2） | `gir/type_arguments.cpp:382,390`（显式实参；382 还拒内建算子按位置给类型实参，390 拒无类型参数被调用者） | 泛型函数显式实参非法在类型检查报；**382/390 还服务算子/普通被调用者，T3/④ 接住前不能删** | GCT 7 处归 ④ |
| 8 | `LambdaParameterWithoutType` | 不实现；验证实例体沿用（②-3） | `gir/builder.cpp:1542,1549,1564` | 实例体内的 lambda 由 S3/④ 的同一检查报；② 不加第二判据 | 归 S3/④；GCT 517 归 ④ |
| 9 | `LiteralNotRepresentable` | 实例化后的字面量进入/转换（②-3） | `gir/builder_diagnostics.cpp:2482,2562`（普通/实例共用转换） | 泛型参数实例化后的字面量不可表示在类型检查报；**GIR 2482/2562 仍服务普通转换，留到 ④/S3 接住** | GCT 12 处归 ④/S3 |
| 10 | `OperatorOverloadInvalid` | 不实现；验证实例体（②-3） | `gir/builder_call.cpp:3722,4044`（`!=` 一般算子） | 实例体内的 `!=`/重载由 T3 同一检查报；GIR 一般算子路径留到 T3 接住后删，不由 ② 删 | **D-1220-55 Q7：④-3 由类型检查声明侧接住 GCT 声明形状 4 处后删；GIR 2 处在 T3 后删；无永久双层** |
| 11 | `PackExpansionNeedsOnePack` | 包/rest 绑定（②-2/②-4） | `gir/builder_rest.cpp:990`（rest 展开，非仅泛型） | 实例化后包展开不合法在类型检查报；GIR 990 还服务普通 rest/③ 展开，**③/④ 接住前不删** | GCT 252 归 ④；③ 的静态展开不动 |
| 16 | `TaggedTypeNesting` | 替换后的类型检查（②-2/②-3） | `gir/builder_generics.cpp:3211`（`instantiateGeneric` 内，泛型专用） | 实例化后仍嵌套标签在类型检查报；**此站点可在 ②-5 删**（确认无其他调用者） | GCT 176 归 ④ |
| 17 | `TupleUnpackingCountMismatch` | 不实现；验证实例体（②-3） | `gir/builder.cpp:2054`、`builder_control.cpp:3253,3367,4400`、`builder_with.cpp:397` | 实例体内的解包由 S3/④ 的同一检查报 | GCT 757/889 归 ④/S3 |
| 18 | `TypeFunctionNotApplicable` | 实例化上下文（②-2） | `gir/builder_generics.cpp:4001`（在 `resolveTypeNode`，普通 `typeof`/cast/`static` 也走） | 实例化后类型函数不适用在类型检查报；**GIR 4001 还服务普通路径，② 不能删此函数/站点，留 ④/T3** | **GCT 书面 4 处归 ④-3**（`gct/builder_type.cpp:1700/1798/1805/1833`；1805 新增；D-1220-55 已立 ④） |

**11 行结清条件**：② 的实例侧 + ④-3 的 GCT 书面/声明侧；行 10 的 GCT 4 处在 ④-3 验收内。**rule/fact 不属于 20 行，但 ④-2 验收必须含 rule/fact 模板**；不能因为 20 行表里没有 rule/fact 就漏掉 ④-2。20 行完全结清还须名字层 4/12/13/19、③ 14/15、FE-5 20、模块 6、深度 5、21 单列。

**Q7 改动对结清条件的影响（已核）**：
- **11 行**：行数/目标层不变，仍要 ②+④；④-3 的验收加入行 10 的 GCT 4 处，不新增第 12 行；行 19 不在 11 行内。
- **20 行**：行 10 的停等点由“GCT 保留”改为“④-3 接住后删”；行 19 的停等点由“GIR 6 处 + GCT 保留”改为“名字层接住后删 GCT 2 处 + GIR 6 处”。**行 19 因此给名字层增加 `using` 解析搬迁的工作/票，不是 ②/④ 的 11 行工作**；名字层若没有这项，行 19 不能结清（不能退回“保留 GCT”）。
- **④**：3 票内新增 ④-2（rule/fact）与 ④-3（行 10 GCT 4），总票数仍按 ②≤6 + ④≤3 = ≤9；scope 增加，若做不完按上限重排，不能把 ④ 的活回压 ②。

**不属 11 但挂 ② 的**：
- **4 `DuplicateParameter`、12 `Redeclaration`、13 `RestArgumentNotLast`**：名字层最终报；② 必须把实例生成的形参/名字、`with`/rest 实参记录交给名字层，供 S4 前置覆盖；② 不报这些诊断，也不删 GCT/GIR 点。13 的 `with` 路径（`gir/builder_with.cpp:227`）在 ②-4 的实例化记录中要可见。
- **19 `UnresolvedReference`**：名字层最终报；② 的实例体检查使用名字层结果，GIR 6 点在名字层覆盖后删；**D-1220-55 Q7：GCT `using` 2 点由名字层接住后删**（见删侧 §4/§5），不再保留为永久双层。
- **5 `ExpressionNestedTooDeep`、6 `ImportedModuleHasErrors`、14/15 静态匹配、20 `UsesPromiseViolated`**：分别归深度测量、模块装载、③、FE-5；② 只保证实例化不新增/不改变其报告；5/6/19/20 不提前删。
- **21 `ValueWhereTypeRequired`（20 行外）**：类型检查目标；②-2 的类型实参/`constas` 值位置不得把它漏成运行时错误；按 Q7 先不删、实测后再定名字层维度名那一点（不算 20 行）。

## 6. D-1220-55 已裁 Q1–Q7（落地表）

| Q | 裁定 | 本页落地 |
|---|---|---|
| Q1 | 立 ④（类型检查收口；②+④ ≤9；顺序 T2→T3→S3→S4→②→④） | §3.3、§4.1 ④ 三票；原“④ 不立风险”已由 D-1220-55 消掉 |
| Q2 | 实例表示 A + 条件：只为实际被请求实例克隆、按（模板, 实例键）缓存、同一实例只克隆一次 | §1 第 5/7/8 条；②-1/②-2 验收 |
| Q3 | 模板导出/候选源由 ② 负责迁出，②-1 先切 | §2 表、§2.2；②-1 |
| Q4 | generic rule/fact 模板实例化归 ④；② 不得宣称 GIR 泛型删净 | §3.3 ④-2、§4.1；②-5 只删泛型函数实例路径，rule/fact 留 ④ |
| Q5 | 函数型资源/SCC 归 ④/FE-5 | §3.3 ④-1；② 不重写资源/效果 |
| Q6 | 声明模块归属+程序唯一键 | §1 第 4/8 条；②-2 |
| Q7 | 每条诊断只由一层报，无永久双层例外；10 的 GCT 4 由 ④ 声明侧接住后删，19 的 GCT 2 由名字层接住后删；5/6/21 先不删、实测后定 | §5；删侧文件 §4/§5/§7 |

**仍需实测/落点确认（不是待裁）**：
- 行 5：GIR 深度保护是否证明独立覆盖；GCT 709/715 留。
- 行 6：模块装载能否统一到一处；未统一前两侧不删。
- 行 21（20 外）：名字层维度名知识是否保留；先不删。
- 行 10/19 的删点已定，但 ④/名字层接住证据未出前不删；20 行仍“现在一条不删”。
- ④-1 的资源接口与 ④-2 的 rule/fact 落点票内再具体化；本页只定范围/验收，不预写实现。
- **Q4 落地**：`settleGenericRuleMaker` 611、`settleGenericFactMaker` 803、`instantiateRuleTemplates` 898 以及 `settleRuleMaker` 747 已归 **④-2**；② 只做泛型函数，不宣称 `GenericTemplate` 全删。本页不再保留“rule/fact 是否在 ②”的开放问。
- **Q5 落地**：函数型（含资源/捕获）/SCC 归 ④-1/FE-5；② 不读图、不做第二套资源测量。
- **Q6 落地**：实例表按**声明模块**归属、以模板身份 + 实参为键全程序唯一；导入方只请求/读实例记录；缓存行加声明侧模板身份校验。
- **Q7 落地**：无永久双层；10 的 GCT 4 由 ④-3 类型检查声明侧接住后删；19 的 GCT 2 由名字层接住后删；5/6/21 先不删、实测后定。**不再“逐项确认永久”**。

## 7. 风险与不做的清单

- **风险 1（最大）**：原“④ 不立风险”已由 D-1220-55 消掉；改为 **④ scope 风险**：④ 的 3 票要同时装函数型/资源/SCC、rule/fact 模板、11 行 GCT 书面侧；若票超界，不能回压 ②，需按 ②+④ ≤9 重分配。
- **风险 2**：模板导出/候选源仍从 GIR 读，会出现“类型检查做实例化、GIR 还造模板”的双机制；②-1 必须先切，不能留待 ②-5。
- **风险 3**：rule/fact 模板与泛型函数共用 `GenericTemplate`；② 只删泛型函数实例路径，rule/fact 留 ④-2，删旧不彻底要明列，不能宣称“GIR 泛型已删净”。
- **风险 4（D-1220-96 改）**：实例树/模块上下文已在（②-1 核对）；风险改为**键/表归属、副本类型记录未进 `tree.typed()`（检查器 overlay）**须在 ②-1 对齐（建图器经 `InstanceTable` 读到，D-1220-72 验收不退回），否则 ②-3/②-5 返工；A 的“只在请求时克隆、按（模板,键）缓存、只克隆一次”进 ②-1/②-2 验收。
- **风险 5**：`InstanceKey`/实例表若用 GIR 文件指针或构建顺序，跨进程/缓存命中会不一致；键只用声明身份 + 实参，并以重复构建/重载探针验。
- **本页不做**：不构建、不改代码、不写测试、不删诊断；不把任何“建议读数”写成已跑读数；不代替 Lead 决定语言规则；不改 D4 表本身。

## 8. 交付物与下一步

- 本计划 + `D:/Temp/c1216-218-d4-deletion-side.md`（20 行删侧、无永久双层、删除顺序）。
- **已按 D-1220-55 收口 Q1–Q7**；② 不在当前开工队列（S4 后），本页只作 S4 后实施边界与 ④ 交接。**行号本页已按 D-1220-89 重锚到 @5e**；S3-3 并入（batch 44）及后续 S4 落点后再按当时尖重锚。
- ② 开工前：确认 S4 已落、① 收口顺序已到；若 S4 后再转派，按当时尖重核本页与删侧文件。
- **S3-3 落点后再锚的项（单列；现页仍按 @5e）**：
  - `type_checker.cpp`：`Impl` 244→**253**；`checkFunctionBody` 1272→**1406**；`exitTypeOfFunction` 1338→**1472**；`walkFunction` 3500→**4254**；构造 4243→**5108**。
  - `gir/builder_static.cpp`（`resolveTypeNode` 共享入口）：582→**584**、908→**910**、1354→**1357**、1659→**1662**。
  - `typed_tree.h`（本页无行号锚）与新增 `loop_types.*` 只有文件级影响，S3-3 落点后复核；`typecheck` 诊断在 S3-3 分支只新增 `TupleUnpackingCountMismatch`（`type_checker.cpp:754`），**仍无 D3 捕获两条**。
  - 其余 GIR `builder_generics`/`builder_call` 等 ② 锚不受 S3-3 影响，但会受 S4 落点删改影响；② 真正开工前再按 S4 后尖统一重锚。以上未来值来自 `git show 90dcea9d`，**不是已并入行号**。