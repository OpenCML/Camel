# C-1216-1277 交回：gir 仍在推断的函数清单（只读核对）

- 车道：lane-fmt；卡：C-1216-1277（前端去重清点，不码）
- 底/尖：`c320dec11f`（`lane/C-1216-1277-gir-inference-list`，0 提交，树净）
- 范围：`src/compile/src/gir/`；行号均按 `c320dec11f`（下称"当前"）
- 口径："记录" = `gct::TypedTree::TypedNode`（`type`/`expected`/`selected`/`binding`/`resolution`/`loop`/`each`/`typeof*`/`typeMatchRoundCases`）与 `ResolutionRecord`（`typed_tree.h:124` 起）
- 方法：先按 `resolve|fit|select|choose|pick|lookup|name|expected|type|bind|instantiate|overload|candidate|iterable|coerce|adapt|join|generic|when` 全量 grep，再逐文件核 `gir/`；以 1207 的 12 项为底逐项重验，并补 1207 未单列的 `settleGenericOperatorArguments`、`iterableElements`/`walkedElementTypeOf`、`adoptImplKernel`/实例调用 executor、程序调用 fit 的当前状态
- 背景变化：1206、1159 已落（但见第 4 项：1159 后 1240/1224 仍有回退）；1209 未落（停损，余项并入 1235）；862 归 language 线；1235 已开（资源推断）

## 排序清单（按"建图器 vs 检查器最易不一致"降序）

### 1. 泛型调用的类型求解与实例身份（高；1207#1；1209 未落）
- 函数/行号：`builder_generics.cpp:3260` `resolveGenericCall`、`:3440` `instantiateForCallBinding`（绑定计划到 `:4259`）、`:2689` `selectedGenericTemplate`、`:2680` `genericOverloadsOf`、`:2785` `genericCandidateBinds`、`:4753` `instanceKeyOf`、`:4787` `typedInstanceFunction`。
- 应由记录：`ResolutionRecord::bindings`/`typeBindings`、`instanceKey`/`instanceType`/`constas`/`enclosingConstas`/`checkedBody`/`rounds`；`SelectedDecl::selectedTemplate`/`selectedNode`/`selectedSourceSignature`/`selectedModule`/`selectedDeclarationOrdinal`；`TypedNode::type`。
- 依据：调用主路径对记录 **0 读**；只在 `resolveGenericCall` 的失败报告读 `status/ambiguity/unmetConditions`（`:3279-3296`）。`instantiateForCallBinding` 仍自行 `bindTypeVars`/`unifyTypeVars`/`substituteTypeVars`/`evaluateWhenCondition` 重走整份绑定计划，再按自算 key 请检查器做 checked copy。记录为空/Undecided/选中不可建时保留旧绑定路径；检查器不做 checked copy 的形态（when 判不了、别实例体中写的模板、static 展开、constas/open-rank）没有 key/type/checkedBody。
- 量级（1209 历史探针，非本尖复测）：Selected 泛型调用 43769；名字同 44797/异 87/GIR 独有 10396；key 比对 34894 次、同 26736、异 8158；instanceType 异 5330。这是最高风险项。

### 2. 实参中重载名/泛型名的"试选"（高；1207 隐在 #1/#3，本单拆开）
- 函数/行号：`builder_generics.cpp:4261` `settleGenericOperatorArguments`；调用点 `builder_call.cpp:2227`（程序函数/算子重载集路径）、`:3548`（算子组路径）；候选类型探针用 `builder_operators.cpp:584` `walkedElementTypeOf`；配套 `builder_call.cpp:1683-1790` 的实参 settle（`genericValueFor`/`overloadValueFor`）。
- 应由记录：该实参名位置的 `TypedNode::resolution`（`selected`/`bindings`）或 `TypedNode::expected` 给出的函数形；`SelectedDecl::signature`。
- 依据：对一个仍为"名字"的实参（如 `map<abs>`、`fold<max, 0>`、`apply(f, x)`），建图器从其他实参推候选类型（数组元素、set 参数、map 键值、walked 元素等），逐候选 `resolveForCall`/建实例试选，选中的函数值再拿去问算子。记录里检查器已解析过实参名；GIR 不读，而是重建候选并按自己的类型试选。影响普通程序调用与算子调用两路；新拆，风险高。

### 3. 调用实参的期望类型（高；1207#2）
- 函数/行号：`type_arguments.cpp:19` `signatureForArgumentContext`；调用点 `builder_call.cpp:1132`、`builder_with.cpp:113`（with 路径）；`builder_call.cpp:1151-1160` `positionBindings`、`:1232` `ExpectedValueScope argumentScope`；`builder_with.cpp:196`；普通实参期望在 `builder_call.cpp:1205-1230` 一带按参数构造。
- 应由记录：`TypedNode::expected`（检查器逐实参写入）；`SelectedDecl::signature`（已绑定签名）。
- 依据：全 `gir/` 只有 6 处 `typedExpectedOf` 调用点（`builder_control.cpp:5834`、`builder_expr.cpp:193/1660`、`builder_generics.cpp:2193/2229`、`builder_literal.cpp:817`；定义在 `builder_literal.cpp:778`）。**普通调用实参不走 `visitInPosition`、不读 `expected`**；`signatureForArgumentContext` 对多泛型重载名字无公共签名 / 泛型未决时给不出期望，字面量回默认类型。1209 量到普通实参期望位 93109：记录有 1422、GIR 有 29841、both 176、记录独有 1246、GIR 独有 29665、都无 62022。与 1 是同一调用的两份记录，应同卡/紧邻。

### 4. 程序函数调用在记录之外的 fit 回退（高；1159 已落但当前仍在）
- 函数/行号：`builder_call.cpp:2922` `recordAnswered`、`:2932` `recordNoMatch`、`:3250` `recordDecided`、`:3252-3310` 起 `if (!recordDecided && !recordNoMatch)` 三段 fit；`selectedUnresolved` `:3679`，其触发 `:3769`；算子回退另见第 5 项。
- 应由记录：`ResolutionRecord::status`/`selected`/`candidateCount`/`ambiguity`/`unmetConditions`/`conditionProblem`；`SelectedDecl`。
- 依据：1159 曾把有候选的 `NoMatch` 定为最终拒绝；1240 的 `25af36e796` 为"检查器 NoMatch 可能因候选类型晚建/Selected 在 build 不通过"恢复 fit；1224 又加回 `recordNoMatch`（`NoMatch && candidateCount > 0` 为最终）。**当前仍在**：无记录、`Undecided`、`NoMatch` 且 `candidateCount == 0`、`Selected` 但 build 类型不接受，均回三段 fit；fit 自己再 evaluate when、按 built types 选候选。1207 把 1159 列为"已另开卡"，不能按已清零处理；风险仍高。

### 5. 算子组/算子值重选（高；1207#3）
- 函数/行号：`builder_operators.cpp:1236` `resolveUnrecordedGroupedCall`（调用 `builder_call.cpp:3780/3809`、`builder_enum.cpp:239`）；`builder_call.cpp:2448-2550` `operatorOverload == nullptr` 且记录可缺/Undecided/NoMatch 时的自选（组检查 `:2471`，`genericCandidateBinds` `:2506`）；`builder_operators.cpp:1091` `overloadValueFor` 的算子组分支（`:1138` 起按 expected 逐 rule `resolveForCall`；graph 分支 `:1097-1124` 读记录）；`:1354` `resolveSelectedOperatorRule`（记录只给 URI/ruleIndex/ruleEntity 不全时，同 URI 多条规则逐条 `resolveForCall` `:1410-1490`）；`:1025` `settledAnswerOf`（`valueFromTypeArgs` + `resolveForCall` 求答案/类型）。
- 应由记录：`ResolutionRecord::status`/`ambiguity`/`unmetConditions`/`operatorProgram`/`candidateCount`；`SelectedDecl::resolvedOperator`（`group`/`ruleIndex`/`uri`/`oper`/`funcType`/`ruleEntity`/`declaration`/`native`/`negated`）；`SelectedDecl::nativeUri`；`genericCandidateBinds` 在 `builder_generics.cpp:2785`。
- 依据：记录缺失/`Undecided`/`NoMatch` 或 `selectedUnresolved` 时建图器重新按规则/会话自选；`overloadValueFor` 的组值分支没有读记录（与函数值分支不同）；native 选中声明常无 rule 身份，须在同一 URI 的规则里逐个试。候选源仍是两套（见第 16 项）。1224 收敛过组值/记录选择，但以上路径仍在。

### 6. 循环/each/spread 的元素类型与 `__iter__` 选择（中高；1207 未单列）
- 函数/行号：`builder_control.cpp:2733` `iterableElements`（调用 `:3160`/`:3207`/`:3512` 键 each、`:4652` loop；`builder_literal.cpp:386` spread）；`builder_operators.cpp:584` `walkedElementTypeOf`；`builder_control.cpp:4105-4106` 读 `LoopFacts`、`:4709-4712` 仅单元素用 `loopFacts->elements[0]`、`:5140`/`:5555` 读 `LoopFacts.stream`；`visitKeyedEachNode` `:3088`、`visitEachNode` `:3945` 读 `EachFacts`。
- 应由记录：`LoopFacts::{elements, stream, states}`（`typed_tree.h:307`）；`EachFacts::{elements, stream, sources[].element, sources[].stream, pairSpace}`（`typed_tree.h:327` 起）。
- 依据：`iterableElements` 在查记录前就按类型选 `__iter__`（程序声明 graphs → built-in/imported group → 类型声明模块），并构造 `__iter__` 调用节点/算元素类型；EACH 的多源/配对空间仍会调用它；loop 只有单元素时用 `LoopFacts.elements[0]` 覆盖类型、多名字/元组空间仍各自重推；`walkedElementTypeOf` 又按 `__iter__` 签名重算一遍。检查器已给 `LoopFacts`/`EachFacts`，但节点选择和 stream 形状并未完全由记录回答。1252 只把下标元素类型收进检查器 fit，未覆盖本路径。

### 7. 查名字（结构高、现状中；1207#4）
- 函数/行号：`builder_expr.cpp:969` `resolveDRefNode`（`resolveValueName` 调用 `:1155`、enum 变体 `:1111`、导入/内置层 `:1340-1450`）；`name_resolver.cpp:414` `Builder::resolveValueName`、`:45` `lookupTypeByRows`；`builder_expr.cpp:1558` `valueNameExists`；`builder_static.cpp:284` `walkStaticBodyNames`、`:407` 名检查；`builder_enum.cpp:75/107/119` `enumTypeOfName`/`enumTypeOfPrefix`/`enumVariantOfName`；`builder.cpp:844` `resolveNodeByRef`、`:828` `importedModuleVariableCell`；`builder_when.cpp:320` `whenPredicateNamed`；`builder_tags.cpp:306` `tagNamed`、`:1056` `functionGraphNamed`；`program.cpp:2434` `computeResolvedRuleHeads`；`builder_operators.cpp:548` `declaringModulesOf`。
- 应由记录：`Binding`（只记录本地 `let`/`var`/参数/match/loop 绑定，**GIR 对 `TypedNode::binding` 0 读**）；`SelectedDecl`（只写被选中的值位置）；`TypedNode::type`；普通值名/类型名/标签名解析到的实体与层没有记录。
- 依据：名字层顺序在 `name_layers.h` 单一来源，但遍历实现有两份（检查器 `type_checker.cpp:4284-4430`、建图器 `name_resolver.cpp:414`）；声明处对未实例化体的名字存在性检查检查器不做；导入/内置/prelude/类型声明模块/标签层仍由 GIR 查。结构风险高；因顺序表共享且大多路径相同，当前不一致概率记中，但新增层或一处顺序偏差会静默换实体。

### 8. 依赖签名（中高；1207#5）
- 函数/行号：`builder_call.cpp:324` `resolveDependentSignature`、`:404` `resolveDependentCallSignature`；调用点 `builder_generics.cpp:3448`、`builder_operators.cpp:1261/1434`；`genericCandidateBinds` `builder_generics.cpp:2785`；`MetricRuleSetNotKnown` 拒绝在 `builder_call.cpp:426` 一带。
- 应由记录：`SelectedDecl::signature`（已绑定/替换签名）、`selectedSourceSignature`（书写签名）、`ResolutionRecord::bindings`；如要彻底消重，还需每个 `with` 实参对应的 rule-set/value 绑定。
- 依据：GIR 仍从 `writtenWith` 重建 `Match<rules>` 值（`ruleSetValue`/`findMatchType`）并 `substituteTypeValues`；检查器的 rule-set 解出结果只以最终 `signature` 体现。与 1/3/4/5 联动；依赖 `Match` 表达时易不同。

### 9. when 条件求值与谓词重选（中高；1207#6，归 C-1216-862）
- 函数/行号：`builder_when.cpp:579` `evaluateWhenCondition`、`:829` `pickPredicateOverload`、`:320` `whenPredicateNamed`；调用点 20+（`builder.cpp:596/605/725/734/1551`、`builder_modules.cpp:1255/1654`、`builder_call.cpp` fit 内、`builder_generics.cpp`、`builder_operators.cpp:1236` 内等）；`checkedBody` 只有 `builder_when.cpp:1332` 读。
- 应由记录：谓词调用的 `ResolutionRecord`（含 `selected`/`bindings`/`status`，检查器 `publishConditionRecords_`）；`TypedNode::checkedBody`；声明处 when 重叠/候选试编（GIR-only）。
- 依据：GIR 仍在调用点重算条件、按类型/值实参逐个 fit 谓词候选。语言线 862 已卡，本线不动；列此以保证清单覆盖，且与第 4/5 项的 fit 路径耦合。

### 10. 泛型 `#impl` 实例的 executor 规则重选（中高；1207#11 的一处，本单拆开）
- 函数/行号：`builder_modules.cpp:1813` `adoptImplKernel`（`:1865` `resolver->resolveForCall`）；`builder_call.cpp:2754` `kernel->group->resolveForCall`（直接调用实例时再选 executor）；`builder_modules.cpp:1720` `declareRecordedImplKernel` 只读声明事实。
- 应由记录：按实例的 `SelectedDecl::resolvedOperator`/`ResolutionRecord`（选中的 kernel rule/executor）；目前 `ImplKernelDeclaration` 只给非泛型/声明层事实，泛型执行器按实例类型选。
- 依据：`adoptImplKernel` 按实例类型/条件逐个 rule `resolveForCall` 选执行器；`builder_call.cpp:2754` 对调用再按实参/expected 选一次。检查器对实例 checked copy 若选了不同规则，建图器会产生不同 OPER；注释明确"which rule of it runs an instance is decided at instantiation"，是 GIR-side 选择。

### 11. 记录之后的转换/适配（中；1207#7）
- 函数/行号：`builder_literal.cpp:814` `visitInPosition`（`expected` 读 `:817`）→ `:730` `checkValue` → `:524` `coerceTo`；`builder_control.cpp:683` `coerceArmExit`、`:808` `adaptExitValue`、`:89` `enterNodeOf`/`:168` `conversionNodeOf`；`builder_literals.cpp:137` `adaptLiteralOperands`；`builder_expr.cpp:1640-1759` 转换/函数类型位置；分支/集合类型合并 `joinTypes`：`builder_control.cpp:2110`、`builder_expr.cpp:378/487`、`builder_rest.cpp:258`、`builder_generics.cpp:2020`。
- 应由记录：`TypedNode::type`/`expected`；`SelectedDecl::signature`；没有"此处需哪种转换/进入"的记录（插入转换归建图）。类型合并可由 `TypedNode::type`/`expected` 回答。
- 依据：转换/进入/合并规则函数与检查器共享类型层，但 GIR 会按自己推导的 position 再判一次；普通实参/字面量/分支臂的 position 又可能来自第 2/3 项。风险中；`joinTypes` 属于类型合成，另见第 18 项。

### 12. match type 的 case 选择（中；1207#8）
- 函数/行号：`builder_static.cpp:618` `visitTypeMatchNode`；`typeCaseMatches` `:545`；记录分支 `:651-655` 读 `typeMatchRoundCases`；回退 `:754` 起（`:773` 调 `typeCaseMatches`）；相关诊断 `:668/711/728/743`。
- 应由记录：`TypedNode::typeMatchRoundCases`（按 round path；`kAnyRound` 兜底）；`type`/`expected`。
- 依据：记录只覆盖检查器 walk 到的 round；open subject、读不了/无记录的 guard、无实例的声明处仍由 GIR 按 `typeCaseMatches` 选。风险中。

### 13. 调用/返回的 exit 类型（中低；1207#9）
- 函数/行号：`builder_calls.cpp:211` `callExitTypeOf`（使用 `:258`）；`builder_control.cpp:762` `declaredExitTypeHere`、`:797` `expectedExitTypeHere`、`:790` `tailPositionType`、`:808` `adaptExitValue`；`builder_call.cpp:463` `editBlockResultType`。
- 应由记录：调用节点 `TypedNode::type`、`SelectedDecl::signature`（含 `loweredExitType`）；`expected`/exit position。
- 依据：GIR 用刚建好的 callee graph 的 `loweredExitType`/stream 返回重算；调用结果流/错误臂的形态差异会与记录 `type` 不同。风险中低。

### 14. 泛型/模板值选择中未读记录处（中低；1207#10）
- 函数/行号：`builder_generics.cpp:2144` `genericValueFor`（读记录主路径，但留 `bindGenericAs`/`instantiateGeneric` 回退）、`:2031` `genericPartialValueFor`（读记录）、`:949` `filledGenericValueFor`（自 `bindTypeVarsForFilledPosition`+`functionTypeFillsDefaults`，不读记录）、`:3324` `passedTemplateArgumentOf`（`nodeTypeOf` 唯一匹配）、`:1926` `genericFunctionFromContainer`（编译期常量 index 选模板）、`:2007` `genericFunctionListTypeOf`（join 元素类型）、`:783` `bindGenericAs`、`:939` `instantiateGenericAs`。
- 应由记录：`ResolutionRecord::bindings`/`selected`/`filledDefaults`、`instanceKey`/`instanceType`/`checkedBody`；`TypedNode::expected`/`type`。
- 依据：值路径已读部分记录，但记录缺失/Undecided 时仍走自 fit（`bindGenericAs`/`filledGenericValueFor`）；`passedTemplateArgumentOf` 按节点类型在多个泛型中唯一匹配而不读实参名记录；容器 index/列表类型为编译期推断。风险中低（值场景少于调用）。

### 15. 显式类型实参的残余（中低；1206 已落）
- 函数/行号：`type_arguments.cpp:201` `visitTypeApplication`、`:141` `explicitTypeBindingsFor`；`builder_generics.cpp:2689` `selectedGenericTemplate`；`builder_calls.cpp:1827` `bindArguments`（`:1849-1860` 在命名实参使记录 Undecided 时用 `selectedGenericTemplate` 按写出的名字选模板）。
- 应由记录：`SelectedDecl::selectedTemplate`/`bindings`/`selectedNode`/`selectedSourceSignature`；`ResolutionRecord::status`。
- 依据：1206 落地后已优先读检查器选中的模板/绑定；但 `selectedGenericTemplate` 在 `resolution` 缺失/`Undecided`、或显式类型实参 + with 的场景仍回落按写出名字/签名选模板；`bindArguments` 的命名实参重选也仍在。风险中低，但仍是"选模板"。

### 16. 声明层名字/候选源装配（中低；1207#11）
- 函数/行号（建图器自用）：`builder_operators.cpp:70` `operatorOverloadsOf`、`:177` `mergedOverloadsNamed`、`:316` `gatherOverloads`、`:388` `importedOperatorOverloadsOf`、`:449` `preludeOperatorOverloadsOf`、`:548` `declaringModulesOf`、`:634` `addDeclaringModuleOverloads`、`:892` `exportOperatorOverloads`；`builder_generics.cpp:334` `registerGenericTemplates`；`program.cpp:2434` `computeResolvedRuleHeads`、`:2671` `registerDeclaredRules`。
- 检查器候选源（同在 `gir/` 的适配器）：`overload_candidates.cpp:773` `nameCandidates`、`:898` `operatorCandidates`、`:634` `appendCatalogueOperatorFacts`、`:718` `appendModuleProgramFunctions`、`:512` `appendModuleNativeFunctions`、`:826` `functionNodeOf`、`:305` `declarationOf`。
- 应由记录：无——候选集/名字层装配结果没有记录；检查器的候选源由 `OverloadCandidates` 提供，但建图器仍用 `operatorOverloads_`/`gatherOverloads` 自行装配。建议把"候选集装配"作为 1/2/4/5/10 的共同前置记录（层、声明身份、rule entity）。
- 依据：1207 已指出是"另一套候选集"来源；结构上影响第 2/4/5/10 项，单独看不直接产生节点但决定两边看见的候选。

### 17. 宿主入口的泛型选择（真缺口；只有一侧；1207#12）
- 函数/行号：`builder_generics.cpp:1005` `resolveHostEntry`；唯一调用 `module_source.cpp:743`。
- 应由记录：无——宿主入口没有 GCT 调用点，检查器从未 walk，也无解析 API；目标态需检查器提供宿主入口解析/记录（design principles 13.3）。
- 依据：参数类型由宿主给，GIR 自按类型/签名/条件逐候选 fit；与源码调用共享不到任何记录。真缺口，无法仅靠现有记录回答。

### 18. 编译器自造算子/类型合成（低；非两侧选择，但属"仍在选/推"）
- 纯编译器合成调用（无 GCT 记录，检查器不走）：`builder_control.cpp:62` `castNodeTo`、`:89` `enterNodeOf`（`:120` 组 `enter` 选规则）、`:168` `conversionNodeOf`（`:180` 组 `cast`）、`:277` `fillNodeOf`（`:309` 组 `fill`）、`:345/396` `memberReadNodeOf`（组 `access`/`access_key`）；`builder_literal.cpp:472` `streamNodeOf`（组 `stream`）；`builder_variables.cpp:142` `variableOperator`；`builder_annotated_blocks.cpp:325` `applyTagOperatorCall`（合成 GCT 走 `visitLinkNode`）；`builder_operator_writes.cpp:52` `compoundAssignmentByRebinding`；`builder_control.cpp:6129` loop 的 `append` 重定向；`builder_operators.cpp:1614` `plainOperatorAvailableFor`；rule/fact maker：`builder_generics.cpp:1267` `settleGenericRuleMaker`、`:1428` `settleRuleMaker`、`:1508` `settleGenericFactMaker`；合成 `to_range` 在 `builder_composition.cpp:302`。
- 类型求值/合成：`builder_generics.cpp:5613` `resolveTypeNode`（读 `typeofTypes`/`typeofRoundTypes` 后仍算 `TypeCallType::evaluate`/constas）、`:5839` `visitTypeNode`、`:4648` `resolveConstasValueApplications`；`joinTypes`（第 11 项）；`genericFunctionListTypeOf`（第 14 项）。
- 应由记录：这些合成调用没有 GCT 调用记录（检查器未 walk）；应由检查器为"编译期合成算子调用"提供解析记录，或明确保持由建图器按类型层选。类型求值可由 `TypedNode::type`/`typeof*` 回答，但 constas/type call 在实例中仍由 GIR 求值。风险低（多为编译器自身语义、按类型唯一决定），列此仅为覆盖。

## 已另开卡 / 不参与排序
- **C-1216-1206**（已落）：显式类型实参预选；残余见第 15 项。
- **C-1216-1159**（已落）：调用选择读记录；但第 4 项仍有 1240/1224 后回退，建议把它重新纳入下一张或明确由 1240 承接。
- **C-1216-862**（language 线）：when 重叠/候选试编，见第 9 项。
- **C-1216-1209**（未落，停损）：泛型调用读记录；余项并入 **C-1216-1235**（等 S5）。第 1/3/14/15 项是其范围。
- **C-1216-1235**（已开）：资源推断移入检查阶段。当前 GIR 侧：`effect_analysis.cpp:1092` `publishInferredResources`（`program.cpp:2919` 调用）、`builder_resources.cpp:794` `checkInferredResources`；不在本单排序，但与第 1 项的资源类型/checked copy 相关。

## 已读记录、核对无需动的点（抽样）
- `overloadValueFor` 的 graph 分支（`builder_operators.cpp:1097-1124`）；`genericPartialValueFor`（`builder_generics.cpp:2031`）；`resolveTypeNode` 的 typeof 记录（`:5620-5700`）；`visitStaticAccessNode`（`builder_static.cpp:2029`，读 `staticAccessKey`）；`visitTypeMatchNode` 的 recorded 分支（`:651-655`）；`typedExpectedOf` 6 处调用点；`LambdaCompletion`（`builder.cpp:1496`）；`filledDefaults`/`refusedFill`/`filledSlots`（`builder_calls.cpp:426/447/784-787`、`builder_expr.cpp:318`）；`selected.resolvedOperator`（`builder_call.cpp:3574-3588`）；`visitInPosition` 的 `expected`（`builder_literal.cpp:817`）。
- 上述是"已读记录"的点，不等于这些路径完全不推断（例如 `genericValueFor` 仍有回退）；第 1/14 项已列回退。

## 与 1207 清单的差异
1. 行号全部按 `c320dec11f` 重核；1207 的 `builder_generics.cpp`/`builder_call.cpp`/`builder_operators.cpp` 多数行号已漂移（例：`instantiateForCallBinding` 3354→3440，`resolveUnrecordedGroupedCall` 1225→1236，`visitInPosition` 813→814）。
2. 1206、1159 已落；1209 未落并入 1235；862 仍归 language；1235 已开。
3. 补出 1207 未单列的：`settleGenericOperatorArguments`（第 2 项）、`iterableElements`/`walkedElementTypeOf`（第 6 项）、`adoptImplKernel`/实例调用 executor（第 10 项，1207 仅混在 #11）、程序调用 fit 的当前状态（第 4 项，1207 视为已另开卡）。
4. 记录类型以当前 `typed_tree.h` 为准：`ResolvedOperator` 新增/明确的 `ruleEntity`/`group`/`ruleIndex`/`declaration`/`native`/`negated`；`SelectedDecl` 的 `selectedTemplate`/`selectedNode`/`selectedSourceSignature`/`selectedModule`/`selectedDeclarationOrdinal`；`LoopFacts`/`EachFacts`/`LambdaCompletion`/`Binding` 均为当前已有记录字段。

## 建议下一张（按最不一致）
1. **泛型调用与实参期望一起读记录**（第 1+3 项，1209 原意）：Selected+记录非空时先读 `bindings`/`instanceKey`/`instanceType`/`checkedBody` 与每实参 `expected`；仅记录空/未做 checked copy 走旧绑定。量点已有（1209 探针），先做小例再扩。
2. **实参名的记录选择**（第 2 项）：`settleGenericOperatorArguments` 先读实参 `ResolutionRecord/selected`（及 `expected` 函数形），只对记录缺失/Undecided 保留试选；它和 1/3 是同一条调用的三份答案。
3. 第 4/5 项（程序/算子 fit 回退）单独卡，先处理 `Selected` 不可建与 `NoMatch` 有候选的边界；第 10 项（`#impl` executor）可并入该卡或另开。
