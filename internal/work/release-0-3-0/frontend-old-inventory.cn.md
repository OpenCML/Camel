# 前端去旧清单（第二版）：`gir/` 里仍在作第二次判定的函数

这份清单看的是 `gir/` 里**还在自己作类型推断、重载选择、查名字、报语言诊断**的函数。目的不是统计删多少行，而是找出**同一件事被两边各判一次**的位置，按"两边最容易不一致"的程度排先后。行数只作参考，不是排序依据，也不是验收指标。

文中的 `file:line` 与行数以基准 **`4cf29715d0`** 为准。第一版（`a629989a06`）的读数已被本版取代；C-321/C-483 的捕获旧报点删除、C-482 的 `selected.signature` 与本版的行号刷新均已计入。排序口径不变：A 重载选择 → B 查名字 → C 重复诊断 → D 类型推断。

## 0. 口径与结论

### 0.1 什么算"第二处"

- **只算第二次判定**：checker 已经说过（或 checker 的记录已经能回答）的事情，`gir/` 又自己选一次、推一次、报一次。
- **不算共享底座**：`gir` 的候选源、名字表、构造树同时是 checker 的输入。`module_source.cpp:201-214` 把 `gir::OverloadCandidates`、`nameTables()` 传给 checker；checker 的候选与名字就来自这里。这些不是"第二份真相"，不删（见 §5）。
- **不算图的构造**：把已定的类型/规则做成图、把声明映射到图节点，是 `gir` 的本职，保留。

### 0.2 checker 记录现在能回答什么

一条 use site 的记录在 `src/compile/include/camel/compile/gct/typed_tree.h:206`：

| 记录 | 位置 | 现有 `gir` 读者 |
|---|---|---|
| `.type` / `.expected` | `typed_tree.h:208/210` | `typedTypeOf` / `typedExpectedOf`（`gir/builder_literal.cpp:843/848`） |
| `.selected` | `typed_tree.h:212`，结构 `:67` | `selected.signature` 在 `builder_call.cpp:1412` 读（普通调用位置的 `with` 参数，C-482）；`resolvedOperator` 经 `const_eval.cpp:87` 读；其余字段无读者 |
| `.binding` | `typed_tree.h:215`，结构 `:92` | 未见读者 |
| `.pending` | `typed_tree.h:218` | 未见读者 |
| `.loop` / `.each` / `.unpack` / `.narrowing` | `typed_tree.h:220-223` | `LoopFacts` 在 `builder_control.cpp:4087`，`EachFacts` 在 `:3071`、`:3927`，`NarrowingFacts.reopened` 在 `:1531`；`unpack` 未见读者 |

更完整的判定只在 checker 内部：`typecheck/overload.h:207` 的 `Resolution`（`status`、`candidates`、`selected`、`selectedCandidate`、`resultType`、`instanceBindings`、`instanceConstas`、`resolvedOperator`、`unmetConditions`，以及 C-482 加的 `selectedSignature` `:243`）与 `typecheck/overload_binding.h:25/36` 的 `BoundArguments` / `BindingPlan`。它们**今天没有整份落到树上的读取面**。`BindingPlan` 注释 `overload_binding.h:56` 明说：`unresolved` 记 `Undecided`，**让旧 builder 继续报**。C-482 只把选中的签名放进 `.selected.signature` 并让普通调用位置的 `with` 参数改读它；它不是整份 `Resolution`，泛型析取路径仍自己选（见 A 表 `genericWithParameterAt`）。

checker 现在真正报的语言诊断只有三个键：

- `StreamCaptured`：`typecheck/capture_analysis.cpp:158`；
- `ClosureAssignsCapturedName`：`typecheck/capture_analysis.cpp:212`；
- `TupleUnpackingCountMismatch`：`typecheck/type_checker.cpp` 5 处。

其余键的旧报点都还在 `gir/`（或 GCT）。所以本表的"报告类"绝大多数**不是现在能删**：要么把检查/报点移到 checker，要么先补记录。捕获两个键的 checker 侧已经能报；守卫声明、嵌套模板三形由 C-1216-483 让 builder 请求实例时带回检查器捕获 walk 后，`captures.cpp` 两处旧报点已删并已随 C-321/C-483 并入本页基准（§7）。其他 checker 不走的实例形（③/④、函数参数、`constas`、head/open-rank）没有专门捕获用例，见 §7.1，本表不替它们声称覆盖。

### 0.3 排序与读数

排序按"两边最容易不一致"：**A 重载选择 → B 查名字 → C 重复诊断 → D 类型推断**。同类内也按这个顺序排，不按行数。

- A 重载选择：20 项（19 个顶层函数 + `visitLinkNode` 内的 `genericWithParameterAt` lambda），3,471 行
- B 查名字：14 个函数，1,099 行
- C 重复诊断：13 个函数，8,010 行
- D 类型推断：15 个函数，1,309 行
- **主表合计：62 项（61 个顶层函数 + 1 个 lambda），13,889 行**

"行数"是函数体起止行（含括号）的跨度，只作参考。`visitLinkNode`、`visitLoopNode` 这类大访客包含多个报点，**不是一个删除单位**；表里把它们标出来，是为了不把整函数当一行评估。C 类少了 C-321/C-483 已删除的两处捕获旧报点；它们现在只保留建图拒绝，见 §7。

## A. 重载选择（最易不一致）

判据的关键不是"候选从哪来"（候选集由 `OverloadCandidates` 共享），而是**在候选里选哪一个、怎样绑定实参、`when` 成立不成立**，checker 和 `gir` 各算一次。checker 的 `SelectedDecl` 留了声明身份、`resolvedOperator`、`nativeUri` 与 `signature`（C-482），没有留完整 `Resolution`；`BindingPlan`/`BoundArguments` 也没有落树。C-482 只让普通调用位置的 `with` 参数改读 `selected.signature`；泛型 dref 仍走 `genericWithParameterAt`，不能把 C-482 当作已经收口。

| 函数 | `file:line` | 行数 | 旧路在做什么 | 可答的 checker 记录 / 缺什么 | 处置建议 |
|---|---|---:|---|---|---|
| `chooseOperatorOverload` | `builder_operators.cpp:745-961` | 217 | 在算子组里按实参、`when`、字面量入口选规则；报 `WhenConditionUnmet`、`CallingIncompleteFunction` | `selected`（`Kind::Operator`、`resolvedOperator`）+ `Resolution.selected/status/resolvedOperator`（`overload.h:220/239`）；缺完整 `Resolution` 落树、`unmetConditions` | 先读 `selected`/`resolvedOperator` 删"选哪个"；`when` 与候选拒绝留到 `Resolution` 可读 |
| `resolveGroupedCall` | `builder_operators.cpp:1321-1447` | 127 | 算子组调用选 resolver、收集 `unmet`/`ambiguous` | `Resolution` 的 `unmetConditions`/`ambiguity`/`selected`；缺组 resolver 身份与 `Resolution` 的对应 | 同上；图上的分组调用保留 |
| `overloadValueFor` | `builder_operators.cpp:1216-1319` | 104 | 把名字位置的重载函数/规则变成值图，按 expected 选 | `selected` + `Resolution.selectedCandidate`；缺 selected 到图声明的映射（映射可留 `gir`） | 选哪个改读记录；建值图保留 |
| `chooseGenericOverload` | `builder_generics.cpp:1889-2053` | 165 | 泛型候选按实参、`when` 选；报 `ArgumentsRejected`、`NoMatchingFunction`、`WhenConditionUnmet` | `selected`（`Kind::Template`）+ `Resolution.instanceBindings/instanceConstas/status`；缺整份 fit 与 `unmetConditions` | 读 `selected`；拟合与拒绝留到 `Resolution`；C-482 |
| `genericCandidateBinds` | `builder_generics.cpp:1622-1888` | 267 | 为每个泛型候选做参数绑定、`constas`/with 适配 | `Resolution.instanceBindings`/`instanceConstas`（`overload.h:225/226`）；缺 use site 的 `BindingPlan`/`BoundArguments` | 绑定改读记录；泛型体实例保留 |
| `instantiateForCallBinding` | `builder_generics.cpp:2227-2964` | 738 | 调用点的泛型实例：key、`constas`、rest/with、body 请求 | `Resolution.instanceBindings/instanceConstas` + `GenericsState`/`InstanceTable`（`typecheck/generics.h:87`）+ `TypedBodySource::instanceFunction` | 读记录里的绑定和实例身份；只保留建体/请求 |
| `instantiateForCall` | `builder_generics.cpp:2164-2225` | 62 | `instantiateForCallBinding` 的入口包装 | 同上 | 小，随上一行一起收 |
| `settleGenericOperatorArguments` | `builder_generics.cpp:2966-3309` | 344 | 泛型算子实参试配、试体、结果定型；`quiet` 在 `:3167` | `Resolution.selected`/`instanceBindings`；缺试配过程中的候选 fit | C-482；`quiet` 归 ④（§7） |
| `genericValueFor` | `builder_generics.cpp:1302-1425` | 124 | 泛型函数作值/`constas` 绑定；报 `ConstasFunctionNeedsCall`、`RestFunctionNeedsExpansion` | `selected`（`Kind::Template`）；缺值位置的 `Resolution` | 读 `selected`；constas/rest 报点等目标层 |
| `genericWithParameterAt`（lambda，在 `visitLinkNode` 内） | `builder_call.cpp:1292-1364` | 73 | 泛型 dref 的 `with` 形参仍逐个模板按 `genericCandidateBinds` 试配，选中模板给形参类型；必须与 `chooseGenericOverload` 选同一个 | checker 已把选中的 `selected.signature` 落树；普通调用位置已读（`:1412`），泛型 dref 路径未读；缺该路径的 `Resolution`/`instanceBindings` 可读面 | C-482 留口：泛型析取路径也改读 `selected.signature`，删这里的候选重算；建图保留 |
| `genericOverloadsOf` | `builder_generics.cpp:1605-1612` | 8 | 从名字表取泛型候选 | checker 的候选源只覆盖 name/operator 的声明与实体；泛型候选是否同源需对 `OverloadCandidates::appendTemplate` 核 | 先核候选是否同源；不同源则保留到 C-482 统一候选源 |
| `pickPredicateOverload` | `builder_when.cpp:731-766` | 36 | 在多个 `when` 谓词中按类型/arity 选一个 | 谓词 use 的 `selected`（`recordResolution` 对 `Predicate` 只记选择，且在私有 overlay）+ `ConditionOracle`；缺可读的谓词选择记录 | C-482；需先把谓词选择落树 |
| `whenOfPredicateCall` | `builder_when.cpp:768-904` | 137 | 调谓词、求 `when` 的结果 | `ConditionOracle`（`condition_oracle.h:36`，`Holds/Fails/Unknown`）只是查询，不是记录 | 用 checker 的判定记录；现在不能删 |
| `whenOfPredicateInstance` | `builder_when.cpp:924-994` | 71 | 实例体里谓词的 `when` 求值 | 同上，加 `Resolution` 的谓词选择 | 同上；归 ④ |
| `ruleVerdictForCall` | `builder_modules.cpp:1307-1379` | 73 | 规则调用的 `when` 裁决：建图器 `evaluateWhenCondition` 返回 `Applies`/`ConditionUnmet`/`NotThisRule`；调用方报 `WhenConditionUnmet`，条件未知时报 `reportWhenProblem` | `Resolution.status`（`UnmetCondition`/`unmetConditions`）+ `selected`（`Kind::Rule`）/`resolvedOperator`；缺规则条件体判定记录 | 读 `Resolution`；规则/事实体归 ④-2 |
| `ruleConditionVerdict` | `builder_generics.cpp:1224-1299` | 76 | 实例化条件模板求值；`quiet` 在 `:1262` | `Resolution` 的规则选择 + `ConditionOracle`；条件体实例不落树 | ④；`quiet` 归 ④（§7） |
| `bindArguments` | `builder_calls.cpp:1670-1837` | 168 | 按位置绑定普通/with 实参，补默认；报 `ParamArgument*`、`WithArgument*` | `BindingPlan`（`overload_binding.h:36`）+ `BoundArguments`（`:25`）+ `Resolution.selectedCandidate`；缺落树 | 把 binding plan 改由 checker 报并留记录；图实参构造保留 |
| `bindNamedArgumentsToDeclarations` | `builder_calls.cpp:1433-1579` | 147 | 命名实参绑定、重名/缺名/未知名诊断 | 同上；`BindingPlan.unresolved` 现在故意 `Undecided`，让旧 builder 报（`overload_binding.h:56`） | 同上；C-482 的绑定层落定后删报点 |
| `evaluateDefaults` | `builder_calls.cpp:1065-1237` | 173 | 求默认值并检查常量/类型；报 `*DefaultNotConstant`/`*DefaultWrongType` | `BindingPlan` 的 `ordinaryDefaults`、`BoundArguments` 的 `filled*Default`；缺默认值节点/求值记录 | 默认值判定移到 checker 后再删求值旧路；图节点构造保留 |
| `partialApplicationOf` | `builder_calls.cpp:357-717` | 361 | 绑定部分 `with` 实参、造部分应用图；报 `VarContextParameterCannotBeBound`、`WithArgumentInValue` | `Resolution.resultType`/`partialResultType`（`overload_resolver.cpp:951`）与 `selected`；缺部分应用绑定记录 | 读部分结果类型；部分应用图保留 |

## B. 查名字（第二易不一致）

分两个符号空间看：值/函数名有 checker 的 `.binding` / `.selected`；类型名、枚举名、标签名，checker 没有落树的绑定记录（`UseSite.enumDeclNode` 只在 checker 局部 `overload.h:144` 携带）。因此 B 类不能一刀切：值名先改读 `.binding`，类型/枚举/标签要么补"类型名绑定"记录，要么留在 `gir`。

| 函数 | `file:line` | 行数 | 旧路在做什么 | 可答的 checker 记录 / 缺什么 | 处置建议 |
|---|---|---:|---|---|---|
| `resolveNodeByRef` | `builder.cpp:679-719` | 41 | 名字→图节点；找不到时查导入模块的顶层 `var`，报 `UnresolvedReference` | `binding.declaration`（`typed_tree.h:88/211`）+ 模块导出；缺 declaration→graph node 映射（`gir` 自己的 `recordDeclaration` 可做） | 读 `.binding`，按声明节点取图；删名字查找与 `UnresolvedReference`（D4 #19 目标在名字层） |
| `resolveDRefNode` | `builder_expr.cpp:760-1310` | 551 | DREF 的大访客：函数/算子/名字/显式类型应用/导入，含多处报点（`ImportNameNotExported`、`ReservedIdentifier`、`RestFunctionNeedsExpansion`、`TagNameAsValue`、`UnresolvedReference`） | 值/函数部分：`.binding` + `.selected`；算子部分：`selected.resolvedOperator`；缺调用点 `Resolution` 与类型名绑定 | **不是单个删除单位**：按名字/算子/类型拆；先读 `.binding`/`.selected`，报点随 D4 #19、名字层走 |
| `visitNRefNode` | `builder_expr.cpp:510-667` | 158 | NREF 名字使用：查局部/导入/top-level，报 `Redeclaration`、`EmptyArrayWithoutType` | `.binding`（kind/declaration/writable）；`EmptyArrayWithoutType` 用 `.type`/expected；缺数组字面量类型记录 | 读 `.binding`；声明名冲突交名字层（D4 #12）；图节点构造保留 |
| `valueNameExists` | `builder_expr.cpp:1312-1384` | 73 | 问某个名字是否已声明/在作用域 | `.binding`（有声明时）或名字表；缺"无声明"的显式记录（空 binding 也说明未解析） | 可删（用 `.binding`）；若用于语法消歧，先确认 checker 总走该节点 |
| `moduleLevelName` | `names.cpp:71-89` | 19 | 名字→模块顶层声明 | 共享 `ModuleNames` 表（checker 也读）；值名另有 `.binding` | **保留**（名字表是共享底座）；不要按旧路删 |
| `declaredLocally` | `names.cpp:44-61` | 18 | 在当前模块/局部作用域查声明 | 共享 `ModuleNames`；GIR 局部作用域与图节点绑定需本地判断 | 保留；若只用于值名，可改读 `.binding` |
| `declaredAtTopLevel` | `names.cpp:63-69` | 7 | 判断声明是否模块顶层 | 共享 `ModuleNames`；checker `.binding.kind` 也区分 Local/Variable/Parameter | 可改读 `.binding`；短，随 `moduleLevelName` 收 |
| `preludeEntity` | `names.cpp:91-114` | 24 | 在 prelude 表里按名字找实体 | 共享 `ModuleNames`/`exports`；checker 候选源也用 | 保留（共享） |
| `enumTypeOfName` | `builder_enum.cpp:74-94` | 21 | 枚举名→枚举类型/声明 | 无树记录；`UseSite.enumDeclNode`（`overload.h:144`）只在 checker 局部；`TypedNode.type` 可用但需先解析名字 | 缺"类型/枚举名→声明"记录；补名前保留 |
| `enumVariantOfName` | `builder_enum.cpp:108-143` | 36 | 变体名→枚举/字段；报 `EnumPatternMismatch` | 同上；`selected` 对枚举构造不是重载选择（`overload.h:142` 注释） | 缺枚举绑定记录；报点归枚举/名字目标 |
| `tagNamed` | `builder_tags.cpp:342-361` | 20 | 标签名→标签值/声明 | 无树记录（标签不在 `Binding`/`SelectedDecl` 的 value/function 类） | 缺标签名绑定记录；保留 |
| `tagTypeNamed` | `builder_tags.cpp:363-470` | 108 | 标签/类型名→带标签的类型 | 无树记录；`TypedNode.type` 只给结果类型，不给声明身份 | 缺标签类型绑定记录；保留 |
| `importedOperatorGroupNamed` | `builder_operator_writes.cpp:130-140` | 11 | 导入模块里的算子组按名字取 | 共享 `ModuleNames`/`exports`；checker 候选源经 `OverloadCandidates` 也取 | 保留（共享候选/名字表） |
| `builtinOperatorGroupNamed` | `builder_operator_writes.cpp:142-153` | 12 | 内置层算子组按名字取 | 共享内置层；checker 候选源也取 | 保留（共享） |

## C. 重复诊断（同一条件两边都说）

这里按"一个报点/一个键"来看，不按整个访客函数。重复的来源有三类：**checker 已报**（`TupleUnpackingCountMismatch`；捕获两键的旧报点已删，见 §7）、**GCT 与 GIR 各报**（D4 20 条）、**GIR 内部多个检查路径同键**（如 `When*`、`Literal*`）。"现在不删"不是永久不删；每一行都写出目标层或前置记录。

C-321/C-483 已把 `captureInto` 的 `StreamCaptured` 与 `requireCapturedNameWritable` 的 `ClosureAssignsCapturedName` 两处旧报点删除；这两个函数不再入表，只保留建图拒绝/端口构造，见 §7。

| 函数 / 报点 | `file:line` | 行数 | 旧路报什么 | checker 记录 / 缺什么 | 处置建议 |
|---|---|---:|---|---|---|
| `visitLinkNode`（报点容器） | `builder_call.cpp:719-4143` | 3425 | 多个直接报点，含 `ConstasValueNotConstant`、`DimensionMismatch`、`OperatorOverloadInvalid`、`RestArgumentNotLast`、`ArgumentsRejected` 等 | 调用选择/绑定看 `Resolution`/`BindingPlan`；C-482 后普通调用的 `with` 参数已读 `selected.signature`；各键目标层见 D4（#2/#3/#7/#10/#13 等） | **不可整函数删**；按报点拆，逐个等目标层接住；图构造保留 |
| `buildFuncBody` | `builder.cpp:1798-2273` | 476 | `TupleUnpackingCountMismatch` 在 `:2095`；另有 `BodyGivesNoValue` 等 | #17：checker 已有 5 处 `TupleUnpacking`；D4 #17 不删；`BodyGivesNoValue` 目标在类型检查 | 只读解包记录，不删报点；D4 #17 保持 |
| `visitEachNode` | `builder_control.cpp:3368-4025` | 658 | `TupleUnpackingCountMismatch` 在 `:3558`、`:3672`；另有 `LoopNameRepeated`、`ReturnTypeMismatch` 等 | `EachFacts` 已读（`:3927`）；#17 保持 | 不删 #17；类型/循环名声报点按目标层走 |
| `visitLoopNode` | `builder_control.cpp:4076-5787` | 1712 | `TupleUnpackingCountMismatch` 在 `:4725`；另有 `LoopState*`、`ConditionNotBool` 等 | `LoopFacts` 已读（`:4087`）；#17 保持 | 不删 #17；循环状态事实继续从 `LoopFacts` 读 |
| `visitAccsNode` | `builder_with.cpp:324-508` | 185 | `TupleUnpackingCountMismatch` 在 `:397`；另有 `TypeNotIndexable`、`EnumFieldAccess` 等 | #17 保持；索引/字段访问目标在类型检查 | 不删 #17；访问图构造保留 |
| `completeLambdaSignature` | `builder.cpp:1461-1714` | 254 | 推断未写类型的 lambda 参数；报 `LambdaParameterWithoutType`（`:1490/1497/1512`） | `.expected`/函数类型可答参数类型；D4 #8（GCT+GIR→类型检查）；缺 lambda 绑定记录 | 推断先读 `.expected`；报点搬 checker 后再删（D4 #8） |
| `inlineRestCall` | `builder_rest.cpp:751-1260` | 510 | rest/with-rest 展开；报 `DuplicateParameter`（`:1188/1197`）、`PackExpansionNeedsOnePack`（`:1055`） | D4 #4/#11；名字层/类型检查的展开后记录；缺展开后参数名记录 | 展开保留；报点等名字层/②后删，不先删 |
| `takeConstasValues` | `builder_generics.cpp:1427-1549` | 123 | 取/校验 `constas` 实参；报 `ConstasValueNotConstant`（`:1472/1479`） | `Resolution.instanceConstas`（`overload.h:226`）+ `BindingPlan`；D4 #2 目标在类型检查 | 读实例记录；报点等 checker 接住；rule/fact 留 ④-2 |
| `rejectInvalidCollectionKey` | `builder_generics.cpp:3311-3327` | 17 | map/set 键类型检查；报 `CollectionKeyNotAllowed` | D4 #1；目标类型检查（含实例化）；缺实例后键类型的记录 | 报点搬类型检查后删；调用点保留 |
| `visitTypeApplication` | `type_arguments.cpp:127-394` | 268 | 显式类型应用；报 `InvalidTypeArgument`（`:382/390`）、`WhenConditionUnmet` 等 | D4 #7；`Resolution`/`selected`（Template）；缺显式类型实参与应用后的记录 | 选择读 `Resolution`；`InvalidTypeArgument` 等目标类型检查后再删 |
| `visitTypeMatchNode` | `builder_static.cpp:657-845` | 189 | 静态 match 穷尽/不可达；报 `StaticMatch*` | D4 #14/#15；目标 ③；缺静态匹配解释记录 | 保留到 ③；不先删 |
| `reportResourceViolation` | `builder_diagnostics.cpp:446-597` | 152 | 资源 `uses only`/promise 违规；报 `UsesOnlyViolated`、`UsesPromiseViolated` | D4 #20；目标 FE-5（声明/效应两半）；缺资源覆盖记录 | 保留到 FE-5；不在本轮删 |
| `reportWhenProblem` | `builder_when.cpp:3030-3070` | 41 | 报 `WhenConditionNotBool/Constant`、`WhenPredicate*`、`WhenTypeQuery*`、`WhenUnknownName` | `ConditionOracle` + `Resolution.status`（`UnmetCondition`）；缺条件判定/词句记录 | C-482 统一条件判定后搬；现在保留 |

## D. 类型推断

这些函数大多能从 `.type`/`.expected` 得到输入或结果，但"怎么把类型放进图"仍是 `gir` 的活。能直接删的是**纯推断**（如 `inferTypeOf`、`defaultTypeOf`）；与图构造/转换绑在一起的先改读记录，不能整函数删。

| 函数 | `file:line` | 行数 | 旧路在做什么 | 可答的 checker 记录 / 缺什么 | 处置建议 |
|---|---|---:|---|---|---|
| `inferTypeOf` | `builder_generics.cpp:4028-4167` | 140 | 为 `typeof e` 建一张丢弃的图来推 `e` 的类型；若 `e` 只在 `typeof` 里写，把丢弃图的第一条错误（可能是 `TypeOfNotAValue`）转报给调用方 | 操作数的 `.type`（checker 在 `type_checker.cpp:2534` 的 `typeOfExpression` 已求）；若 void/无值仍需报 | 先读 `.type` 删丢弃图；`TypeOfNotAValue` 待搬；不要建第二张图 |
| `resolveTypeNode` | `builder_generics.cpp:4169-4337` | 169 | 解析书写类型：`constas` 应用、类型函数、`typeof`；报 `TypeFunctionNotApplicable`（`:4331`）、`TypeOfNotAValue`（`:4203`）、`TypeOfNotWholeType`（`:4309`） | `typeof` 用操作数 `.type`；类型函数结果不落树（D4 #18）；缺类型函数求值记录 | `typeof` 先读 `.type`；类型函数/③/④ 保留；报点随 D4 #18 目标层 |
| `callExitTypeOf` | `builder_calls.cpp:192-235` | 44 | 从被叫图的 `loweredExitType` 求调用出口（结果+`var` 终值） | `Resolution.resultType`（`overload.h:230`）+ `FunctionType`；图上的 lowered 形态仍需 `gir` | 类型部分读 `Resolution`；图出口构造保留 |
| `coerceTo` | `builder_literal.cpp:594-786` | 193 | 把已造的节点转到目标类型；报 `UsesOnlyViolated`、`LiteralNotRepresentable` | `.expected`/目标类型；缺转换记录（D4 #9/#20）；checker 的 `Resolution.resultType` 可给结果型 | 读 `.expected` 删纯检查；转换/资源报点等 checker 记录 |
| `convertStructValue` | `builder_literal.cpp:71-148` | 78 | 结构字面量按目标类型转换 | `.expected`/字段类型记录；缺逐字段转换记录 | 读 `.expected`；图构造保留 |
| `compositeWithHolesInType` | `builder_literal.cpp:1089-1336` | 248 | 带 FILL 的字面量按位置类型补洞 | `.expected` + `.type`；缺洞位记录（`UnpackFacts` 不等价） | 读 `.expected` 减推断；图构造保留 |
| `literalElementInType` | `builder_literal.cpp:1338-1406` | 69 | 字面量元素按目标类型适配 | `.type`/`.expected`；无转换记录 | 可删纯适配；节点构造保留 |
| `literalInType` | `builder_literals.cpp:91-109` | 19 | 字面量进目标类型；不可表示时 `rejectLiteralValue`（D4 #9） | `.type`/`.expected`；D4 #9 缺转换记录 | 可读 `.type`；`LiteralNotRepresentable` 等目标层 |
| `defaultTypeOf` | `builder_literals.cpp:77-89` | 13 | 字面量无上下文时的默认类型（int/float/c128） | `.type`（checker 对字面量已填） | 可直接删（用 `.type`） |
| `rangeEnteredTypes` | `builder_literal.cpp:272-325` | 54 | range 在算子实参位置的数组入口类型 | `Resolution.stage`/`initialAdapted`（`overload.h:234/237`）；缺每实参入口类型记录 | C-482；先等入口记录，不能直接删 |
| `enteredFormTypes` | `builder_literal.cpp:327-378` | 52 | `T?`/`T!` 形参位置的进入类型 | 同上；缺逐位置进入记录 | 同上 |
| `readRangeConversion` | `builder_literal.cpp:150-224` | 75 | 读 prelude 的 `to_array(Range)` 声明签名 | 共享名字表；checker `Resolution` 对 `to_array` 的选择；缺预置转换声明身份记录 | 保留（读共享表）；不要按旧推断删 |
| `resolveDependentSignature` | `builder_call.cpp:308-367` | 60 | 依 `constas` 值求依赖参数类型 | `Resolution.instanceBindings/instanceConstas`；4d 已传 constas；缺依赖签名记录 | 读实例记录；类型替换保留 |
| `resolveDependentCallSignature` | `builder_call.cpp:369-404` | 36 | 调用点上按实参/`constas` 求依赖签名 | 同上；缺调用点依赖绑定记录 | 同上 |
| `literalDataInType` | `builder_expr.cpp:100-158` | 59 | 数据字面量按目标类型成型 | `.expected`/`.type`；缺元素级记录 | 读 `.expected`；图构造保留 |

## 5. 共享底座（不删，先说明白）

这些函数/表也在 `gir/`，也"查名字/收候选"，但 checker 的候选和名字就是从这里拿的。它们是**一处**输入，删掉不会减少第二处，只会让 checker 失去候选源。

| 函数 / 表 | `file:line` | 行数 | 为什么保留 |
|---|---|---:|---|
| `OverloadCandidates` 适配器 | `overload_candidates.cpp:66-568` | 503 | `module_source.cpp:201-214` 把它交给 checker；`candidate_source.h:10` 明说它交出声明级候选、不交图 |
| `operatorOverloadsOf` | `builder_operators.cpp:69-155` | 87 | 算子候选/名字层的共享组装；checker 的 `OverloadCandidates` 通过 `gatherOverloads`/`preludeOperatorOverloadsOf` 使用 |
| `mergedOverloadsNamed` | `builder_operators.cpp:157-257` | 101 | 按名合并层的候选；`gatherOverloads`/值查找共用 |
| `overloadsOfLayer` | `builder_operators.cpp:260-288` | 29 | 单层候选，`gatherOverloads` 的底层 |
| `gatherOverloads` | `builder_operators.cpp:290-325` | 36 | `OverloadCandidates::appendEntity` 直接调用（`overload_candidates.cpp:227`） |
| `importedOperatorOverloadsOf` | `builder_operators.cpp:362-420` | 59 | 共享候选层的导入算子部分 |
| `preludeOperatorOverloadsOf` | `builder_operators.cpp:423-479` | 57 | 共享候选层的内置算子部分；checker 的候选源也用 |
| `addDeclaringModuleOverloads` | `builder_operators.cpp:584-636` | 53 | 声明模块的算子候选，供选择/候选共用 |
| `hasProgramOperatorOverloads` | `builder_operators.cpp:678-694` | 17 | 程序内是否有该算子组（字面量/转换判断）；共享表查询 |
| `typedRecordOf` / `typedTypeOf` / `typedExpectedOf` | `builder_literal.cpp:801/843/848` | 41/4/4 | 读 checker 记录的桥，保留并扩大使用面 |
| `pushCaptureCheckerOrigins` / `popCaptureCheckerOrigins` / `captureCheckerOriginOf` | `captures.cpp:210/215/221` | 4/5/30 | 捕获 coverage 的 origin 映射；保留（§7） |
| `generics()` / `typedInstanceFunction` | `builder_generics.cpp:3371/3463` | 10/26 | checker 的实例表（`GenericsState`）与 GIR 的实例体请求桥；4d 已用；C-483 在三形的请求上带 Checker origin（§7.1） |

注意：本节不计入 A–D 小计。`moduleLevelName`、`declaredLocally`、`preludeEntity`、`importedOperatorGroupNamed`、`builtinOperatorGroupNamed` 在 B 表里，也是共享表上的查询；标"保留"。

## 6. 还没逐行评估的候选（机器索引）

下面这些是脚本按"函数名/直接报点"抓出的其余候选（已去掉主表和 §5 的名字），**没有逐行判断**，只给位置和直接出现的诊断键，供下一版接着评估。它们不是"可删名单"；其中不少是共享底座或纯图构造。抓取口径：`gir/*.cpp` 内函数体含 `diags_->of`/`report*`/`SemanticDiag::*`，或名字含 select/choose/resolve/type/name/infer 等词；同一函数名的重载按文件位置各列一行。本版的起点与行数按 `4cf29715d0` 重算，并补入 C-482 之后新增的报点函数；`callCandidateSignatures` 已随 C-482 删除，不再列出。

| `buildEntryCall` | `builder.cpp:112` | 151 | EntryModuleMissingMain |
| `rejectRedeclaredFunction` | `builder.cpp:399` | 206 | Redeclaration,WhenDeclarationOverlap |
| `visit` | `builder.cpp:845` | 44 | ExpressionNestedTooDeep |
| `visitDeclNode` | `builder.cpp:1071` | 104 | NativeDeclarationNotLoaded |
| `visitFuncNode` | `builder.cpp:1254` | 206 | BodyGivesNoValue |
| `visitExecNode` | `builder.cpp:2286` | 355 | StatementAfterReturn |
| `buildDecoratedGraph` | `builder_annotated_blocks.cpp:67` | 79 | ArgumentsRejected |
| `overloadsOfDecorated` | `builder_annotated_blocks.cpp:266` | 13 | — |
| `lowerDecoratedGraphValue` | `builder_annotated_blocks.cpp:280` | 18 | ArgumentsMismatch |
| `reportCacheBodyLoadFailure` | `builder_cache.cpp:1633` | 5 | CacheBodyLoadFailed |
| `containsDeferredMatch` | `builder_call.cpp:99` | 42 | — |
| `checkReferenceWriteSource` | `builder_call.cpp:455` | 25 | ReferenceWriteRootNotReference |
| `visitFollowedBy` | `builder_call.cpp:535` | 182 | ArgumentsMismatch,ArgumentsRejected |
| `valueNodeOf` | `builder_calls.cpp:60` | 20 | StaticTupleEscapes |
| `ruleBindingValueOf` | `builder_calls.cpp:753` | 105 | RuleWithArgumentNotConstant,RuleWithParameterUnbound |
| `buildCompositionWith` | `builder_composition.cpp:138` | 84 | CompOperandGenericWithoutType,CompOperandMismatch,CompOperandNotUnary |
| `castNodeTo` | `builder_control.cpp:58` | 26 | ConversionNeededWhereTheCompilerWouldInsertOne |
| `enterNodeOf` | `builder_control.cpp:85` | 77 | OperatorSignatureUnresolved |
| `conversionNodeOf` | `builder_control.cpp:164` | 60 | DynamicCastForbidden,OperatorSignatureUnresolved |
| `visitTaggedPickNode` | `builder_control.cpp:949` | 90 | TaggedOperandMismatch |
| `visitUnwrapPickNode` | `builder_control.cpp:1047` | 59 | TaggedOperandMismatch |
| `visitTaggedMatch` | `builder_control.cpp:1196` | 154 | TaggedMatchCases |
| `nullComparison` | `builder_control.cpp:1456` | 43 | NullTestNeverNull |
| `reopenKnownNotNull` | `builder_control.cpp:1510` | 28 | KnownNotNull |
| `visitConditionPickNode` | `builder_control.cpp:1539` | 191 | LogicalOperandNotBool |
| `visitPickNode` | `builder_control.cpp:1731` | 73 | IdentifierPatternNeedsNullableOrErrorType |
| `requireMatchDefault` | `builder_control.cpp:1805` | 45 | MatchWithoutDefault |
| `buildCaseChain` | `builder_control.cpp:1875` | 78 | ConditionNotBool |
| `buildGuardedMatch` | `builder_control.cpp:1954` | 60 | MatchCaseTypeMismatch |
| `buildBranch` | `builder_control.cpp:2015` | 416 | BranchElementTypeMismatch,BranchReturnTypeMismatch,ConditionNotBool,MatchCaseTypeMismatch |
| `reportEachRoundsWritingOutside` | `builder_control.cpp:2935` | 121 | EachRoundWritesOutside |
| `visitKeyedEachNode` | `builder_control.cpp:3068` | 299 | ByKeyNotInPattern,ByKeyReadsOutsidePattern,CoGroupKeyNotShared,ComprehensionSourceRefused |
| `setBodyResult` | `builder_control.cpp:6662` | 42 | BodyGivesNoValue |
| `reportSpellingNotDeclared` | `builder_diagnostics.cpp:599` | 36 | SpellingNotDeclared |
| `reportResourceConflict` | `builder_diagnostics.cpp:636` | 40 | ResourceInferenceConflict |
| `reportDroppedEffects` | `builder_diagnostics.cpp:688` | 454 | FailNotExecuted,StatementAfterFail,StreamConsumedTwice,StreamWritesUnread,UnusedAssignedValue |
| `reportEffectfulConditions` | `builder_diagnostics.cpp:1507` | 107 | EffectInRuleAction,EffectInRuleCondition |
| `reportEffectInRuleInstance` | `builder_diagnostics.cpp:1615` | 48 | EffectInRuleCondition |
| `reportUnusedFallibleValues` | `builder_diagnostics.cpp:1682` | 138 | UnusedFallibleValue |
| `reportUnusedWaits` | `builder_diagnostics.cpp:1821` | 111 | UnusedWait |
| `rejectNameWithoutValue` | `builder_diagnostics.cpp:1933` | 43 | FunctionNameAsValue |
| `rejectUnusedPureResult` | `builder_diagnostics.cpp:2004` | 77 | UnusedPureResult |
| `rejectAmbiguousCall` | `builder_diagnostics.cpp:2082` | 5 | — |
| `rejectAmbiguousCallAt` | `builder_diagnostics.cpp:2088` | 16 | AmbiguousCall |
| `rejectAmbiguousCall` | `builder_diagnostics.cpp:2105` | 11 | — |
| `rejectUnappliedBinding` | `builder_diagnostics.cpp:2117` | 85 | PartialApplicationRefused |
| `describeTypeForReport` | `builder_diagnostics.cpp:2203` | 51 | — |
| `rejectLiteralValue` | `builder_diagnostics.cpp:2383` | 41 | LiteralNotRepresentable |
| `rejectLiteralData` | `builder_diagnostics.cpp:2458` | 49 | DeclaredTypeMismatch,LiteralNotRepresentable |
| `reportConversionGaps` | `builder_diagnostics.cpp:2532` | 86 | ArgumentNeedsConversion |
| `checkDeclaredReturn` | `builder_diagnostics.cpp:2619` | 64 | BodyGivesNoValue,ReturnNeedsConversion,ReturnTypeMismatch |
| `visitEnumConstruction` | `builder_enum.cpp:178` | 98 | EnumConstructionMismatch,EnumFieldTypeMismatch,EnumTypeArgumentNotInferred,EnumVariantFieldCount |
| `finishEnumConstruction` | `builder_enum.cpp:277` | 58 | EnumFieldTypeMismatch,EnumTypeArgumentNotInferred |
| `visitEnumVariantValue` | `builder_enum.cpp:335` | 196 | EnumConstructionMismatch,EnumPatternMismatch,EnumVariantNameNotConstant,UnresolvedReference |
| `visitEnumMatch` | `builder_enum.cpp:531` | 464 | EnumMatchNotExhaustive,EnumPatternMismatch,EnumVariantCaseRepeated,MatchWildcardRedundant |
| `visitDataNode` | `builder_expr.cpp:160` | 314 | ElementTypeMismatch |
| `nativeValueNode` | `builder_expr.cpp:475` | 34 | NativeValueMismatch,NativeValueNotLoaded |
| `visitCastNode` | `builder_expr.cpp:1386` | 311 | DeclaredTypeMismatch,DynamicCastForbidden |
| `registerGenericTemplates` | `builder_generics.cpp:310` | 215 | GenericFunctionUnsupported |
| `typeParameterNames` | `builder_generics.cpp:526` | 11 | — |
| `rejectGenericValue` | `builder_generics.cpp:601` | 7 | GenericFunctionAsValue |
| `instantiateSelectedGeneric` | `builder_generics.cpp:709` | 28 | CallingIncompleteFunction |
| `settleGenericFactMaker` | `builder_generics.cpp:942` | 94 | GenericArgumentsMismatch |
| `ruleWithArgumentValue` | `builder_generics.cpp:1557` | 47 | RuleWithArgumentNotConstant |
| `describeGenericCandidate` | `builder_generics.cpp:1614` | 7 | — |
| `resolveGenericCall` | `builder_generics.cpp:2150` | 13 | — |
| `resolveConstasValueApplications` | `builder_generics.cpp:3329` | 20 | — |
| `instantiateGeneric` | `builder_generics.cpp:3501` | 526 | GenericInstantiationCycle,GenericInstantiationTooDeep,GenericTypeArgumentGrows,TaggedTypeNesting |
| `checkHandleScopes` | `builder_handles.cpp:146` | 89 | EditNeedsEditBlock,HandleLeavesBlock,HandleOutsideBlock |
| `reportImportNameConflicts` | `builder_modules.cpp:239` | 161 | ImportNameConflict |
| `checkFunctionParameterUses` | `builder_modules.cpp:653` | 39 | UnsupportedFunctionInUses |
| `declareNativeOperator` | `builder_modules.cpp:692` | 435 | InvalidOperatorURI,NativeDeclarationForeignOperator,NativeDeclarationNotLoaded,NativeDeclarationOverlap,NativeResourceMismatch,Redeclaration,WhenDe... |
| `exportNativeOperators` | `builder_modules.cpp:1128` | 70 | NativeDeclarationNotLoaded,Redeclaration |
| `checkNondeterministicImplementation` | `builder_modules.cpp:1237` | 26 | NondeterministicImplementationNotGranted |
| `resolveImplDeclarations` | `builder_modules.cpp:1490` | 273 | ImplKernelForeign,ImplKernelNotBodyless,ImplKernelUnknown,ImplOnBodylessDeclaration,ImplSignatureMismatch |
| `exportDeclarations` | `builder_modules.cpp:1780` | 158 | UnresolvedReference |
| `ssaAssignmentOf` | `builder_operator_writes.cpp:380` | 75 | NoMatchingFunction |
| `rejectOperatorConflict` | `builder_operators.cpp:963` | 63 | OperatorOverloadConflict |
| `exportOperatorOverloads` | `builder_operators.cpp:1027` | 46 | UnresolvedReference |
| `checkRefContents` | `builder_refs.cpp:527` | 152 | RefContentHoldsRef |
| `checkPendingAnnotationResources` | `builder_resources.cpp:538` | 22 | DeclaredTypeMismatch,DynamicCastForbidden |
| `checkInferredResources` | `builder_resources.cpp:561` | 125 | — |
| `expandRestArgument` | `builder_rest.cpp:99` | 45 | RestArgumentNotTuple |
| `visitArrayLiteralWithSpreads` | `builder_rest.cpp:145` | 605 | ArrayLiteralSpreadElementType,ArrayLiteralSpreadNotSequence,ElementTypeMismatch |
| `resolveStaticBodyNames` | `builder_static.cpp:206` | 4 | — |
| `resolveGenericTemplateNames` | `builder_static.cpp:237` | 49 | — |
| `walkStaticBodyNames` | `builder_static.cpp:325` | 258 | UnresolvedReference |
| `typeCaseMatches` | `builder_static.cpp:584` | 72 | — |
| `staticFieldTagsNode` | `builder_static.cpp:934` | 45 | TagFieldNameAmbiguous |
| `visitStaticForNode` | `builder_static.cpp:980` | 207 | StaticComprehensionVoidElement,StaticForNotComposite,StaticIndicesNotTuple,StaticTypeNotConcrete |
| `staticLoopSequenceOf` | `builder_static.cpp:1189` | 206 | RangeStepZero |
| `visitStaticLoopNode` | `builder_static.cpp:1421` | 345 | LoopBodyTypeMismatch,LoopNameRepeated,LoopStateTypeMismatch,LoopStateTypesPartial,LoopStateWithoutType,StaticForNotComposite,StaticIndicesNotTuple,... |
| `visitStaticComprehensionNode` | `builder_static.cpp:1767` | 97 | SameShapeComprehensionMismatch,SameShapeComprehensionNotComposite,StaticTypeNotConcrete,StructComprehensionWithoutFields |
| `visitStaticAccessNode` | `builder_static.cpp:1978` | 116 | StaticAccessIndexOutOfRange,StaticAccessNotConstant,StaticAccessNotInternal,StaticAccessUnknownField |
| `expandStaticCall` | `builder_static_expand.cpp:87` | 428 | DuplicateParameter,ReturnTypeMismatch |
| `namesTypeParameter` | `builder_tags.cpp:82` | 9 | — |
| `conditionSelectsFunction` | `builder_tags.cpp:98` | 4 | — |
| `tagValueOf` | `builder_tags.cpp:618` | 457 | TagArgumentCount,TagArgumentNotConstant,TagArgumentNotValue,TagArgumentType,TagParameterType,TagUndeclared |
| `tagArgumentValue` | `builder_tags.cpp:1076` | 131 | TagFunctionArgumentNotReadable |
| `addTagFacts` | `builder_tags.cpp:1256` | 79 | TagNotAtPosition,TagUndeclared,TagValueConflict |
| `reportNamespaceTagNotAtPosition` | `builder_tags.cpp:1384` | 34 | TagNotAtPosition,TagUndeclared |
| `whenPredicateAmbiguous` | `builder_when.cpp:167` | 54 | — |
| `whenPredicateNamed` | `builder_when.cpp:222` | 195 | — |
| `whenPredicateElsewhere` | `builder_when.cpp:418` | 20 | — |
| `logPredicateCounts` | `builder_when.cpp:906` | 17 | — |
| `holdsCallCandidate` | `builder_when.cpp:1147` | 19 | — |
| `foldCheckResultType` | `builder_when.cpp:2272` | 17 | — |
| `reportFoldRefusal` | `builder_when.cpp:2996` | 33 | FoldCallArgumentNotConstant,FoldCallHasEffects,FoldCallNotEvaluable,FoldCallResultNotConstant,FoldCallTooDeep |
| `requireWritableRoot` | `builder_with.cpp:49` | 24 | ImmutablePassedToVarParam |
| `visitWithNode` | `builder_with.cpp:91` | 232 | FactArgumentNotConstant,RestArgumentNotLast |
| `resolveOpenReturnStream` | `effect_analysis.cpp:2930` | 3 | — |
| `resolveRepetitionStreamResources` | `effect_analysis.cpp:2934` | 3 | — |
| `reportValueCycle` | `program.cpp:912` | 28 | ModuleValueCycle |
| `reportTopLevelValueEffect` | `program.cpp:1019` | 30 | TopLevelValueHasEffect |
| `buildFrom` | `program.cpp:2243` | 291 | DuplicateRuleForOperator,ImportedModuleHasErrors,RuleLeftIsNotAnOperator,RuleRightUsesOuterVariable |
| `addCandidate` | `rule_templates.cpp:464` | 8 | — |
| `dataOfMatchedConstant` | `rule_templates.cpp:935` | 3 | — |
| `expandTreeCall` | `tree.cpp:30` | 68 | ArgumentsRejected |

## 7. 捕获旧报点的当前状态（C-321/C-483 后）

`captures.cpp` 的两处旧报点已删，C-321 与 C-483 已并入本页基准 `4cf29715d0`。在 `src/compile/src/gir/` 里已搜不到这两个键的报点（只剩 `builder_calls.cpp:529` 一句说明文字）；因此它们不再是 C 类重复诊断，只保留建图行为。

| 旧报点 | T_v 位置 | 现在 | checker 侧 |
|---|---|---|---|
| `captureInto` 的 `StreamCaptured` | `captures.cpp:208` | 删除；命中 `CaptureCoverage` 时只加“捕获值在这里”的相关位置并继续 | `capture_analysis.cpp:158` 报，`:161-165` 注册 coverage |
| `requireCapturedNameWritable` 的 `ClosureAssignsCapturedName` | `captures.cpp:382` | 删除；函数只保留“闭包不能写捕获名”的拒绝（`captures.cpp:354-371`） | `capture_analysis.cpp:212` 报 |

保留的 GIR 行为不是第二条诊断：`closureCapturedName` 的判定、`captureInto` 的端口构造、递归捕获 `CaptureAfterRecursiveCall`；写拒绝是建图前置条件（`captures.cpp:354-371`）。

### 7.1 覆盖边界

- 覆盖形与 guarded/nested 三形由 C-483 的 checker 捕获 walk 报（builder 决定实例存在时，请求带 checker origin）；`test/plans/feat/compile/capture_forms.plan.toml` 有这三条用例。
- checker 捕获 walk 没有覆盖的形——③ 静态展开体、④ 规则/事实/泛型算子试体，以及函数参数、`constas`、head/open-rank 等 builder 实例形——没有专门捕获用例；不声称已覆盖。旧兜底删除后这些形不再有 builder 捕获诊断，按各自目标层走；本页不把它们列为待删重复报点。
- `TupleUnpackingCountMismatch`（#17）与 D4 20 条不在 C-321/C-483 范围；C 表中的位置只作后续删除坐标。
- 编译期求值（`fold*` / `reportFoldRefusal` / `reportWhenProblem`）不在本票；`When*` 归 C-482 的条件判定，`fold*` 归编译期求值器那一项。
