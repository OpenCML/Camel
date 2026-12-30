# C-1216-1207 清单：gir 里仍在推/选/查的函数（只读核对，2026-12-30）

依据：C-1216-1207 卡面（线 `next`）；lane-kernel-tidy 交回（枝 `lane/C-1216-1207-gir-inference-inventory`，底=尖 `cb3abea78d`，0 提交，只读）。
口径：`gir/` = `src/compile/src/gir/`；"记录" = `gct::TypedTree` 的 `TypedNode`（type/expected/selected/binding/resolution）与 `ResolutionRecord`（`typed_tree.h:124` 起）。行号按 `cb3abea78d`。
排序按"两侧（建图器 vs 检查器）最易不一致"降序；已另开卡的 1206/1159 不参与排序（见 §二）。

## 一、清单（未开卡）

1. **泛型调用的类型变量绑定与实例身份**（最高）— `builder_generics.cpp:3354` `instantiateForCallBinding`（绑定计划 3608-3729、3827 猜测实例化、3963/4055、4091、4150）、`3175` `resolveGenericCall`（3215/3231）、`4650` `instanceKeyOf`、`4681` `typedInstanceFunction`。**记录**：`ResolutionRecord::bindings`（`overload_resolver.cpp:3977-3979`）、`instanceKey`/`instanceType`/`constas`/`checkedBody` 只在检查器做 checked copy 时填（`type_checker.cpp:2800-2828`）、`selected.signature`。**缺口**：调用路径 0 处读记录（`bindings` 只在泛型值路径读；`instanceKey` 只 2208/2241；`checkedBody` 只 `builder_when.cpp:1332`），GIR 自己重走整份绑定计划、重算 key，再请检查器按该 key 做 checked copy → 两侧绑定只差一处 key 就不同。检查器不做 checked copy 的形态（when 判不了、别的实例体里写的模板、static 展开、constas、open-rank）没有 key/type/checkedBody，回退必须留。约 800 行，gir 最大的"推类型"。
2. **调用实参的期望类型**（高）— `builder_call.cpp:1078-1112`（`signatureForArgumentContext`＋`positionBindings`）、`1143-1183`、`1228` → `builder_calls.cpp:1075`。**记录**：`TypedNode.expected` 由 `type_checker.cpp:6872-6978`（6952/6972）写到每个实参；`selected.signature`。**缺口**：普通实参不走 `visitInPosition`、不读 `typedExpectedOf`（只有 with 实参 `1536`、默认值、条件、loop 初值 `builder_literal.cpp:816-818` 读）；`type_arguments.cpp:19-50` 对多泛型重载名字只在候选签名完全一致时给公共签名，否则实参无期望、字面量取默认类型。与 1 是同一处调用的两份记录，建议同卡或紧随。
3. **算子组/算子值重选**（高）— `builder_operators.cpp:1225` `resolveUnrecordedGroupedCall`（调用点 `builder_call.cpp:3624-3686`、`builder_enum.cpp:238`）、`builder_call.cpp:2397-2522`（`operatorOverload==nullptr` 时 `resolve`＋`ruleVerdictForCall` 自选）、`builder_operators.cpp:1080` `overloadValueFor` 的算子组分支（1126-1187，按 expected 逐条 resolve；graph 分支 1097-1124 是读记录的）。**记录**：`ResolutionRecord` 的 status/ambiguity/unmetConditions/operatorProgram/candidateCount；`resolveSelectedOperatorRule`（1343）读 `selected.resolvedOperator`。**缺口**（`builder_call.cpp:3603-3637` 自认）：native group rule（`graph::name`/`graph::exit`）、类型层 when 条件、maker 组（`__rule*`/`__fact`）、编译器自造调用（复合赋值重写、`to_range`、内建检查；`builder_operators.cpp:1191`）。两侧候选集装配是两套（GIR：`builder_operators.cpp:315/176/387/891`；检查器：`gir/overload_candidates.cpp` 读同一 exports/name table）。
4. **查名字（值名/类型名/声明名）**（结构高、现状中）— `builder_expr.cpp:968-1552` `resolveDRefNode`（`1154` `resolveValueName`、`1340-1450` 导入层/内置层）；`name_resolver.cpp:413` `Builder::resolveValueName`；`builder_static.cpp:283` `walkStaticBodyNames`（`406-407`）、`164/195`；`builder_enum.cpp:74/106/118`；`program.cpp:2389`；`builder_modules.cpp:1818`；`builder.cpp:843`。**记录**：`Binding`（仅本地/模块顶层值绑定，`type_checker.cpp:8422` `recordBinding`）、`SelectedDecl`（只在被选中的值位置写）；名字层顺序表在 `name_layers.h`，但走法写了两份（`type_checker.cpp:4284-4430` 与 `name_resolver.cpp:413`，`4282` 注释：顺序同 `resolveValueName`）。**缺口**：普通值名（模块函数/模板/算子组/导入名、未处在被选中的值位置）记录里没有解析到的实体/层；声明处对未实例化体的名字存在性检查检查器不做。要消需检查器新增"值名解析到的实体"记录字段。
5. **依赖签名（`Match<rules>`/with 值决定参数类型）**（中高）— `builder_call.cpp:320/400` `resolveDependentSignature`/`resolveDependentCallSignature`（252、354-370、426 `MetricRuleSetNotKnown`）；调用点 `builder_generics.cpp:3362`、`builder_operators.cpp:1250/1423`。**记录**：`selected.signature`（已绑定/替换）与 `selectedSourceSignature`（书写签名）。**缺口**：GIR 在 writtenWith 上自己重建 `Match` 值并 `substituteTypeValues`，与检查器 resolve 时解出的 rule set 可能不同。与 1/2 联动。
6. **when 条件求值与谓词重选**（中高，已归 language 线 C-1216-862）— `builder_when.cpp:578` `evaluateWhenCondition`、`863/865/828` `pickPredicateOverload`（按 type 实参个数＋值实参类型逐候选 fit）、`319`；调用点 20+；`builder_helpers.h:1434`；声明处 when 重叠是 GIR-only（`builder.cpp:618/752`、`builder_modules.cpp:1282`）。**记录**：谓词调用也走 resolver（`recordResolution`；`publishConditionRecords_`），`checkedBody` 只在 `builder_when.cpp:1332` 读。**本线不动**，归 862。
7. **记录之后的转换/适配（"值进入位置"重判）**（中）— `builder_literal.cpp:813` `visitInPosition`（读 `expected` ✅）→ `729` `checkValue` → `523` `coerceTo`；`builder_control.cpp:680` `coerceArmExit`；`builder_literals.cpp:137` `adaptLiteralOperands`；`builder_literal.cpp:247/254`。**记录**：type/expected；没有"这里需要哪种转换"的记录（插入转换归建图）。规则函数共享，但 GIR 会再问一遍。
8. **match type 的 case 选择**（中）— `builder_static.cpp:617` `visitTypeMatchNode`（650-655 读 `typeMatchRoundCases` ✅）；`544` `typeCaseMatches`；回退 754+；`668/711/728/743` 诊断。**缺口**：open subject / 读不了的 guard 的 round 无记录、声明处无实例时 GIR 选。
9. **调用/返回的 exit 类型**（中低）— `builder_calls.cpp:210` `callExitTypeOf`（244/246-249）＋`255`。**记录**：调用节点 type、`selected.signature`；GIR 用刚建好的 callee graph 的 `loweredExitType`/returned stream 重算。
10. **泛型/模板"值"选择的未读记录处**（中低）— `builder_generics.cpp:3238` `passedTemplateArgumentOf`（3255-3269 用 `nodeTypeOf` 唯一匹配）、`1929` `genericFunctionFromContainer`。相对地 `2034`/`2147`/`952` 与 `overloadValueFor` 的 graph 分支（1097）都读记录。
11. **声明层名字/候选集装配**（中低）— `builder_operators.cpp:176/315/387/633/891`、`builder_generics.cpp:332`、`builder_modules.cpp:1818`、`program.cpp:2389`、`builder_static.cpp:164/283`、`builder_enum.cpp:74`、`builder.cpp:843`。记录：无；与检查器的候选源是两套装配（是 3 的"另一套候选集"来源）。
12. **宿主入口的泛型选择**（真缺口，只有一侧）— `builder_generics.cpp:1007` `resolveHostEntry`（唯一调用 `module_source.cpp:679`）。**记录**：无——宿主给的参数类型没有 GCT 调用点，检查器从未 walk，也无 API；目标态需检查器提供宿主入口解析/记录（design principles 13.3）。

## 二、已另开卡（不排序）

- **C-1216-1206**：`gir/type_arguments.cpp:127` `visitTypeApplication` 显式 `::<...>` 预选（按类型参数个数＋with 数/名＋无变量 with 形参；多泛型重载皆 fit 即 `GenericArgumentsMismatch`）＋显式调用漏 `<w>` 绑定（`$resources:`/`$template:` 不进实例）→ 改用检查器已选模板与绑定。
- **C-1216-1159**：`builder_call.cpp:2860-3307` `visitLinkNode` 程序函数调用兜底三段（`recordAnswered` 2884-2888、fit 3120-3307、`3152`、`3302`）→ 删前数入口到零（lane-fmt）。
- C-1216-862（language 线）：when 重叠/候选试编（见 6）。

## 三、已读记录、核对过无需动

`overloadValueFor` graph 分支（`builder_operators.cpp:1097-1124`）；`genericPartialValueFor`/`genericValueFor`/`filledGenericValueFor`（`builder_generics.cpp:2047/2186/952`）；`selected.signature`（`builder_call.cpp:1417-1432`）；`filledDefaults`/`refusedFill`（`builder_calls.cpp:426/447/784-787`）；`filledSlots`（`builder_expr.cpp:318`）；`selected.resolvedOperator`（`builder_call.cpp:3574-3588`）；`visitStaticAccessNode`（`builder_static.cpp:2032`）；`visitTypeMatchNode` 的 recorded 分支；`resolveTypeNode` 的 typeof 记录（`builder_generics.cpp:5560-5594`）；`typedInstanceFunction`（4681）；`visitInPosition` 的 expected（`builder_literal.cpp:816-818`）。

## 四、诊断归属旁证

- 当前 `gir/*.cpp` 出现 `SemanticDiag` 218 种；`typecheck/*.cpp+h`＋`name_resolver.cpp` 只 11 种。
- 两侧都出现：`NoMatchingFunction`、`RuleSidesResultTypeMismatch`、`StaticAccessNotConstant`、`TupleUnpackingCountMismatch`——同点是否双报需单独核。
- 由 GIR 替程序做的决定所带的诊断（移决定就要移诊断）：`WhenConditionUnmet`、`CallingIncompleteFunction`、`WhenDeclarationOverlap`、`GenericArgumentsMismatch`、`MetricRuleSetNotKnown`、`UnresolvedReference`、`StaticMatch*`、`AmbiguousCall`。与"两侧不一致"绑定最紧的是 1、2、3、5 的几条。

## 五、下一张建议（最不一致的一处）

**泛型调用的类型求解直接读检查器记录**（`instantiateForCallBinding`/`resolveGenericCall` 对 Selected 的调用先读 `resolution->bindings`/`typeBindings`（有 `instanceKey`/`instanceType`/`constas`/`checkedBody` 则用），仅记录空或未做 checked copy 时走现有绑定；实参期望取记录 `expected`（或 `selected.signature` 的参数）；收缩 GIR 绑定步骤与 3231/3215 的报告路径）。已开 **C-1216-1209**。
