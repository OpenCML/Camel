# C-1216-554 接口与移动清单（先看页，不写实现）

依据：C-554 卡面 do/done、D-1224-42、D-1224-45、D-1224-92、规则 29/30。  
本页只定接口、搬迁与合入顺序；本轮不写实现、不起实现提交。

## 0. 前置与顺序

- 基 `origin/integration` = `dc57d79c37`；C-554 枝 `lane/C-1216-554-const-eval-shared` 已从该点起，干净，未写代码。
- 前置已满足：
  - C-515 已落 `b4f58db449e4`（含 `dbaa9ddfb2`，`resolvePlaceholder` 只剩静态键求值回退、`inferTypeOf` 只剩唯一调用）。
  - C-525 已落合并 `a296056faf`（p2 `97ee3f7137`，pin `ad871bacac`；字段标签一处）；C-512 已由 C-515 覆盖，不再单独合。
  - 卡面 `after` 只有 C-515，无别的依赖。
- **C-482 是接口/合入顺序前置，不是卡面 `after`**：C-482 未落（`origin/integration` 不含该枝，枝尖 `df0d13051c` 仍在做）。
  - C-482 当前枝尖仍见 `builder_generics.cpp#Builder::chooseGenericOverload` / `#Builder::resolveGenericCall`；`builder_call.cpp` / `builder_operators.cpp` 已大面积改读 `ResolutionRecord`。也就是说“泛型选路也收进检查器记录”尚未见落地，必须作为 C-482 交回前的核项。
  - **结论：C-482 先合，C-554 后合。** C-554 的选函数段不得在 C-482 之前落；非选函数迁移若先备，也要换底到 C-482 落点后再交，且不能在 const_eval 里另起一套选函数。
  - 建议 C-482 交回时明确给出共享入口：选中的 `TypedNode::selected` / `resolution`（`ResolutionRecord`）及检查器已检查函数体的读取方式；C-554 只读这一入口。
  - **换底点**：等 lead 给 C-482 落点 pin 后换底；C-509 落点会先到，但**不进 C-554 的基**，不把当时的 integration tip 当换底点。当前枝相对 `origin/integration` 已 behind 6（其他落点），本轮不 fetch/rebase。

## 1. 接口

### 1.1 两端只交“作用域 + 类型实参绑定”

`ConstantEvaluator` 的公开入口不再接收 Builder 的回调。拟改为：

```cpp
// const_eval.h
struct ConstEvalScope {           // const_eval 定义的只读视图，由检查器/建图器各自用现有状态构造
    const Module *module;         // 词法模块
    const Template *declaring;    // 实例体所属声明模板；模块顶层为空
    const gct::Tree *tree;
    const gct::TypedTree *records; // 检查器记录：选中声明、ResolutionRecord、键值、typeof 记录
    const NameTable *names;       // 名字视图（与检查器同一份）
    const ConstantOverlay *values; // 仅 extent/tag/条件实参这类局部常量覆盖；普通折叠为空
};

struct ConstEvalRuntime {         // 仅算子核使用
    camel::core::Context *context = nullptr;
};

data_ptr_t runFunction(const gct::node_ptr_t &func, const ConstEvalScope &scope,
                       const type_bindings_t &vars, ...,
                       const ConstEvalRuntime *runtime = nullptr);
data_ptr_t runExpression(const gct::node_ptr_t &expr, const ConstEvalScope &scope,
                         const type_bindings_t &vars, ...,
                         const ConstEvalRuntime *runtime = nullptr);
data_ptr_t runClosure(...);
```

- scope 只提供查询（词法模块/模板、名字、检查记录、已检查函数体、局部常量覆盖），不含图、Builder、诊断报告或 `std::function` 回调；两端只构造 scope 并给 `type_bindings_t`。
- `ConstEvalRuntime` 只在算子核用到；核只读 `Context` 与 `OperatorTable::instance()`，不读 Builder。`Context` 来源：Builder 的 `context_`；检查器的 `module.context()`（已在 `type_checker.cpp:8165` 等处使用）；两端各自构造 runtime，不新建/不跨端传 Context。
- `EvalDataResolver` / `EvalCallResolver` / `EvalSequenceResolver` / `EvalKernelInvoker` 从 `const_eval.h` 的公开面删除；`ClosureData` 改存 `ConstEvalScope`、绑定、深度与 runtime，不再存四个回调。
- `whenPredicate`、`runClosure`、`compileTimeExpression`、`constantValueOrNull`、`foldExtentCall`、`tagArgumentConstant` 等现有调用点改用新入口；extent/tag 这类局部值改成 scope 的局部常量覆盖，不再传 `dataResolver` lambda。

### 1.2 三个回调成为 const_eval 旁的函数

| 现在的回调 | 现在在 Builder 里 | 移到 const_eval 后 |
|---|---|---|
| 选函数并取函数体（内层回调） | `Builder::evaluateCallInsideBody` → `evaluateCallAtBuildTime`、`foldNameCallee`、`foldTargetOfGeneric`、`foldTargetOfFunction`、`bindFoldTemplate`、`buildFoldInstance`、`foldRunBody`、`foldCheckPurity` / `foldCheckCondition` / `foldCheckResultType`、`evaluateMapClosure`、`isKnownMapClosure`、`DeclaringScope` 等 | `const_eval_call.{h,cpp}`：读 scope/记录取选中函数与已检查体、执行同一 `ConstantEvaluator`；内层不 `buildFirst`、不建图。**外层 `buildFirst=true` 的图 prep 仍归 Builder**（见 1.4）：`ensureFunctionBuilt`/`instantiateGeneric`/图与导入定位不搬 |
| 调算子核 | `Builder::operatorKernelInvoker`、`Builder::invokeOperatorKernel` | `const_eval_kernel.{h,cpp}`：`invokeOperatorKernel(identity, args, ConstEvalRuntime)`；只读 `Context` + 算子表 |
| 展开静态序列 | `Builder::staticLoopSequenceOf`、`Builder::staticLoopIntSequenceOf`、`StaticSequence` | `const_eval_sequence.{h,cpp}`：从 scope 读常量与类型绑定；`StaticSequence` 成为共享类型，Builder 不再持有副本 |

- `DraftGraphBuilder::makeStaticSlot` 是静态函数，只需 data + allocator，不读草稿图；核可以直接调它，或把同一实现收成 const_eval 的静态转换 helper。无论哪种，都不需要 Builder/草图对象。
- Builder 保留图侧入口与诊断：`foldConstantCall`、`foldStaticCall`、`foldKnownCallInStaticExpansion`、`reportFoldRefusal` 等；它们只构造 scope、调用 const_eval、按结果建节点/报原有诊断。
- 取函数体走检查器已拥有的 `TypedBodySource` / 实例表（`typedInstanceFunction` 现在也只调 `source->instanceFunction` 并请求捕获检查，不建图）；把这段取体机构放到 const_eval/检查器侧，不把 `buildFirst` 搬进 const_eval。取体所需 key/constas 的缺口见 1.3，外层图 prep 的留存见 1.4。

### 1.3 选函数只读 C-482 落地后的唯一入口

- C-482 落地后：唯一选择入口是检查器的 `resolveSite` → `resolveOverload`；答案写进节点的 `SelectedDecl` 与 `ResolutionRecord`（状态、`selectedNode` / `selectedTemplate` / `selectedSourceSignature`、`bindings` / `typeBindings` 等）。
- C-554 的选函数段只读这两个记录取选中函数/模板、绑定与已检查体；不再做候选枚举、重试或二选一，不再使用 Builder 的 `chooseGenericOverload` / `resolveGenericCall` / `bindFoldTemplate` / `foldTargetOfGeneric` 这一套。
- 记录缺失、未决、无匹配：与 Builder 同因停止/拒绝，不自己推一份答案，不新增诊断文字。
- 已核实 C-482 枝尖 `df0d13051c` 的记录形状（`typed_tree.h:70-135`）：`SelectedDecl` 有 kind / declaration / resolvedOperator / signature / nativeUri；`ResolutionRecord` 有 status（NoMatch/Selected/Ambiguous/UnmetCondition/Undecided）、stage、adaptation 标记、ambiguity、unmetConditions、bindings / typeBindings、selectedNode / selectedTemplate / selectedSourceSignature——**没有“已检查函数体”字段**。取体仍须走 `TypedBodySource`/实例表；已列为 C-482 交回核项（lead 已记），C-554 不做 Builder 侧取体回退。
- 若 C-482 的记录只有选中身份、没有已检查体来源，则先由 C-482 补齐检查器侧取体入口；否则只能把建体留回 Builder，本卡做不到“回调移出 Builder”。
- 取体的具体缺口：`TypedBodySource::instanceFunction(function, instanceType, bindings, key, constas, enclosingConstas)` 还需要 key（以及 constas/enclosingConstas）；C-482 记录未带 key/constas。key 现由 `Builder::instanceKeyOf` 用 `GenericTemplate` 的 module/qualifiedName/funcType/overload/outerBindings/localDeclaration/localEnclosing 算出（`builder_generics.cpp:3480-3490`）；而 `selectedTemplate` 是 `compile::Template*`，没有 `localDeclaration/localEnclosing`。若 C-554 要自己取体，C-482 记录还须给“已检查体 handle”（function 节点、instanceType、bindings、key、constas/enclosingConstas）或 checker 的 `checkedBodyOf(selected)`；否则仍要回 Builder 查表/算 key，等于保留第四个回调。

### 1.4 外层折叠的图侧职责不能搬（实现前必须切清）

- `evaluateCallInsideBody` 内层回调传 `buildFirst=false`（`builder_when.cpp:2835`，其内部调用 `evaluateCallAtBuildTime` :2841）；外层调用 `evaluateCallAtBuildTime` 时 `buildFirst=true`（:1254、:1466）。外层图 prep 有：`foldTargetOfFunction` 的 `ensureFunctionBuilt(graph)` :2200、`buildFoldInstance` 的 `instantiateGeneric(target.declaring, ...)` :1998、`foldTargetOfGeneric` 的 `buildFoldInstance` :1969，以及 `brokenBodies_`/`diags_`/图与导入表定位。
- `fold_calls.once` 期望一个 `label` 实例及其 DATA 节点（两调用点读它），所以这些图 prep 是可观察的，必须留在 Builder；`buildFoldInstance` / `foldTargetOfFunction` 不能整段搬到 const_eval。
- 建议切成两段，避免重复选函数：
  1. `const_eval_call::resolveFoldTarget`：只读 C-482 记录与已检查体，得到目标（函数/模板、绑定、签名）；不建图。
  2. Builder 外层 `prepareFoldGraph`：按目标做图/导入定位、`ensureFunctionBuilt` / `instantiateGeneric`、`brokenBodies_` / 错误检查。
  3. `const_eval_call::evaluateFoldTarget`：读体并求值；内层 `evaluateCallInsideBody` 只走 1+3，不建图。
- 纯求值部分可移：`foldNameCallee`（纯 AST，:1669）、`foldBuiltinOperator`（:1695）、`foldCheckPurity`/`foldCheckCondition`/`foldCheckResultType`、`foldRunBody`、`evaluateMapClosure`/`isKnownMapClosure`、`operatorKernelInvoker`/`invokeOperatorKernel`。`isKnownNativeRead`/`foldKnownNativeRead`/`foldKnownRangeRead` 用算子表/Context，随核或共享。
- 这条切分需要 C-554 实现前和 C-482 落点一起确认；否则 `fold_calls` 的图期望会被当成搬迁代价改掉，违反“期望一条不动”。

### 1.5 键值写进节点记录，构图端只读

- 静态访问键：检查器 `walkStaticAccess` 用同一求值器、当前 scope 与类型实参绑定求键；键值写进 `TypedNode` 的记录（有效键文本，或“检查器已报 `StaticAccessNotConstant`”）。Builder `visitStaticAccessNode` 先读记录，不再求键。
- 删除/归零：`TypeChecker::staticAccessKeyText`、`staticKeyNeedsEvaluation_`、`staticKeyCalls_`、`staticKeyFallbacks_` 及 `TypeOfFallback::StaticKeyNeedsEvaluation` / `InstanceRecord::staticKeyNeedsEvaluation`；`Builder::inferTypeOf`（声明、定义、唯一调用）删除；`resolvePlaceholder` 只留按记录查 `typeofTypes` / `typeofRoundTypes` 的正路，`StaticKeyNeedsEvaluation` 回退分支删除（方法本身保留）。
- 键文本转换（`keyTextOfData`）移到 const_eval，checker 与 builder 同一份；`compileTimeKeyData` 不再被 `visitStaticAccessNode` 调用，只保留给 `builder_enum.cpp` 的 enum variant key（本卡不把 enum key 归检查器）。
- 诊断：
  - `StaticAccessNotConstant`：按 D-1224-42 由检查器一处报，origin 仍在 key 节点，文字/一次不变；builder 见记录“已报”即静默停止。它是同一条诊断，报告阶段从 builder 的键求值点移到检查器。
  - `StaticAccessIndexOutOfRange` / `StaticAccessUnknownField` / `StaticAccessNotInternal`：仍由 builder 报，读记录里的键；不重复检查。
  - `FoldCall*`：仍按折叠结果由建图侧报，文字、归属、`fold_calls` 期望一条不动。
- 若把“诊断归属不变”理解为“报出阶段也不得变”，则与 D-1224-42 的“检查器报同一条 `StaticAccessNotConstant` 一次”冲突；本页按“诊断条目、文字、位置、一次不变”理解，请裁。

## 2. 文件/函数清单

### 2.1 C-554 自己动

| 文件 | 动作 |
|---|---|
| `src/compile/src/const_eval.h/.cpp` | 新接口（scope/bindings/runtime）；删四个回调类型与 `ClosureData` 回调字段；入口改 `runFunction` / `runExpression` / `runClosure` |
| 新 `src/compile/src/const_eval_scope.h`（拟名） | `ConstEvalScope` / `ConstEvalRuntime` / 局部常量覆盖；由两端各自构造 |
| 新 `src/compile/src/const_eval_call.{h,cpp}` | 选函数取体、折叠连走；读 C-482 记录；替代 `Builder::evaluateCallInsideBody` 一族 |
| 新 `src/compile/src/const_eval_sequence.{h,cpp}` | 静态序列读法；替代 `Builder::staticLoopSequenceOf` / `staticLoopIntSequenceOf`；共享 `StaticSequence` |
| 新 `src/compile/src/const_eval_kernel.{h,cpp}` | 算子核调用；替代 `Builder::operatorKernelInvoker` / `invokeOperatorKernel` |
| `src/compile/src/gir/builder_when.cpp` | 移出内层/纯求值部分：`evaluateCallInsideBody`、`foldNameCallee`、`foldBuiltinOperator`、`foldCheckPurity`、`foldCheckCondition`、`foldCheckResultType`、`isKnownMapClosure`、`evaluateMapClosure`、`foldRunBody`、`operatorKernelInvoker`、`invokeOperatorKernel`、`DeclaringScope`、`bindFoldTemplate` 的选/绑定部分、`foldTargetOfGeneric` 的选函数部分；**保留外层图 prep**：`evaluateCallAtBuildTime` 外层入口的 `buildFirst`/`ensureFunctionBuilt`（:2200）、`foldTargetOfFunction` 的图/导入表定位、`buildFoldInstance` 的 `instantiateGeneric`（:1998）、`brokenBodies_`/`diags_`；选函数不再由候选循环做，改由 const_eval 的 `resolveFoldTarget` 读 C-482 记录。`whenPredicate`/map closure/`compileTimeExpression`/`foldExtentCall` 等调用点改 scope |
| `src/compile/src/gir/builder_static.cpp` | `staticLoopSequenceOf` / `staticLoopIntSequenceOf` 移出；`visitStaticAccessNode` 读记录、不再调 `compileTimeKeyData`；`keyTextOfData` 移 const_eval（`compileTimeKeyData` 仅留 enum 路径） |
| `src/compile/src/gir/builder_generics.cpp` | 删 `inferTypeOf`；`resolvePlaceholder` 删 `StaticKeyNeedsEvaluation` 分支；`typedInstanceFunction` 的取体实现（只调 `TypedBodySource::instanceFunction` 与捕获请求，不建图）移到 const_eval/检查器侧，Builder 建图调用改调新 helper；不碰 C-482 的 `chooseGenericOverload` / `resolveGenericCall` 区域 |
| `src/compile/src/gir/builder.h` | 删对应声明/参数/成员；`StaticSequence` 移出；`inferTypeOf` 声明删 |
| `src/compile/src/typecheck/type_checker.cpp` | `walkStaticAccess` 调求值器、写 key 记录、报 `StaticAccessNotConstant` 一次；删 `staticAccessKeyText`、`staticKeyNeedsEvaluation_`/`staticKeyCalls_`/`staticKeyFallbacks_` 及相关分支 |
| `src/compile/src/typecheck/generics.h` | 删 `InstanceRecord::staticKeyNeedsEvaluation` |
| `src/compile/include/camel/compile/gct/typed_tree.h` | `TypeOfFallback` 删 `StaticKeyNeedsEvaluation`；`TypedNode` 加静态键记录（有效键/已报）；不改 C-482 的 `ResolutionRecord` |
| `src/compile/src/gir/builder_enum.cpp` | 不改；enum variant key 继续走 `compileTimeKeyData` |

### 2.2 C-482 动（C-554 不碰）

- `gir/builder_call.cpp`：`takeCallResolutionInputs`、`genericWithParameterAt` 等及调用处改读 `ResolutionRecord`；旧 `withParameterOfSelectedEntry` / `callCandidateSignatures` 在本枝已删/改写（以 C-482 最终为准）。
- `gir/builder_operators.cpp`：`chooseOperatorOverload`、`resolveGroupedCall` 已删；C-554 不碰。
- `gir/builder_generics.cpp`：`chooseGenericOverload`、`resolveGenericCall` 及调用处；这是与 C-554 同文件的重叠区，须 C-482 先落，C-554 换底后只删自己的 `inferTypeOf` / `resolvePlaceholder` 段。
- `gir/overload_candidates.{h,cpp}`、`typecheck/overload_resolver.{h,cpp}`、`typecheck/type_checker.cpp` 的 `resolveSite` / `recordResolution`、`gct/typed_tree.h` 的 `ResolutionRecord`：归 C-482。
- `builder.h`、`typed_tree.h`、`builder_generics.cpp` 与 C-554 有文件级重叠，但函数段不同；按“C-482 先合、C-554 换底”走。

### 2.3 搬迁函数定位（基 `dc57d79c37`，文件:行；本轮只读）

- `src/compile/src/gir/builder_when.cpp`：
  - `evaluateCallInsideBody` :2835；`evaluateCallAtBuildTime` :1518；`foldNameCallee` :1669；`foldBuiltinOperator` :1695；`bindFoldTemplate` :1861；`foldTargetOfGeneric` :1938；`buildFoldInstance` :1972；`foldTargetOfFunction` :2012；`foldCheckPurity` :2209；`foldCheckCondition` :2250；`foldCheckResultType` :2279；`isKnownMapClosure` :2437；`evaluateMapClosure` :2463；`foldRunBody` :2617；`DeclaringScope` :2659；`operatorKernelInvoker` :1853；`invokeOperatorKernel` :1720。
  - 新入口调用点：`ConstantEvaluator::runFunction` :960、:2693；`runClosure` :2514、:2587；`runExpression` :2931、:2940、:2983；`ConditionContext` :81（when 条件作用域，仅作调用点核对）。
- `src/compile/src/gir/builder_static.cpp`：`staticLoopSequenceOf` :1163；`staticLoopIntSequenceOf` :1371；`visitStaticAccessNode` :1960；`compileTimeKeyData` :1904；`keyTextOfData` :1894。
- `src/compile/src/gir/builder_generics.cpp`：`typedInstanceFunction` :3510；`inferTypeOf` :4076；`resolvePlaceholder` :4252；`StaticKeyNeedsEvaluation` 分支 :4309-4315。
- `src/compile/src/gir/builder.h`：`StaticSequence` :1966；`staticLoopSequenceOf` :1984 / `staticLoopIntSequenceOf` :1987；`typedInstanceFunction` :2559；`FoldRefusal` :3071 / `FoldedCall` :3080 / `evaluateCallAtBuildTime` :3121 / `FoldRequest` :3131 / `FoldTarget` :3155；`invokeOperatorKernel` :3173 / `operatorKernelInvoker` :3178；`evaluateCallInsideBody` :3212；`inferTypeOf` :3983；`compileTimeKeyData` :4093 / `keyTextOfData` :4096。
- `src/compile/src/const_eval.h`：回调别名 :106-127；`ConstantEvaluator` :255；`runFunction` :262 / `runClosure` :304 / `runExpression` :350；回调字段 :1466-1474。
- 取体/实例键相关：`typed_tree.h:305` `TypedBodySource`、`:314` `instanceFunction`；`type_checker.cpp:8824` `TypeChecker::instanceFunction`；`builder_generics.cpp:3480-3490` `instanceKeyOf`；`builder_types.h:152` `localConstas`、`:157-158` `localDeclaration` / `localEnclosing`（`GenericTemplate`，`selectedTemplate` 的 `compile::Template` 没有后两项）。
- `src/compile/src/typecheck/type_checker.cpp`：`staticKeyNeedsEvaluation_` :469 / `staticKeyCalls_` :470 / `staticKeyFallbacks_` :474；`staticAccessKeyText` :4321；`walkStaticAccess` :4353（调用 :8634）；`staticKeyNeedsEvaluation_.insert` :4375；`staticKeyFallbacks_` 相关 :2675-2677、:3041-3051；`staticKeyCalls_.insert` :2182。
- `src/compile/include/camel/compile/gct/typed_tree.h`：`TypedNode` :231；`TypeOfFallback` :267；`src/compile/src/typecheck/generics.h:74` 的 `InstanceRecord::staticKeyNeedsEvaluation`。

上述是基上的位置；C-482 先合、C-554 换底后行号会移动，实施时以换底后重新定位为准。

### 2.4 grep 0 目标现状（基 `dc57d79c37`；本轮只读）

命令：`git -C <worktree> grep -n --fixed-strings <sym> -- 'src/compile/**'`。

| C-554 目标 | 基命中数 | 现状/目标 |
|---|---:|---|
| `inferTypeOf` | 4 | builder.h 2（注释+声明）+ 定义 + 唯一调用；目标 0 |
| `StaticKeyNeedsEvaluation` | 3 | typed_tree 枚举、builder_generics 分支、type_checker fallback；目标 0 |
| `staticKeyNeedsEvaluation` | 9（含 `_` 4） | 含 `generics.h:74` 字段及赋值/读取；目标 0 |
| `staticKeyCalls_` | 3 | 目标 0 |
| `staticKeyFallbacks_` | 4 | 目标 0 |
| `staticAccessKeyText` | 2 | 定义 + 调用；目标 0 |
| `EvalCallResolver` | 6 | 公开回调面；目标 0 |
| `EvalSequenceResolver` | 7 | 公开回调面（含 builder.h 注释 1）；目标 0 |
| `EvalKernelInvoker` | 6 | 公开回调面；目标 0 |
| `EvalDataResolver` | 13 | 公开回调面；目标 0（若并入 scope 局部覆盖） |
| `evaluateCallInsideBody` | 8 | 迁出实现/旧调用；目标 0（薄包装若留须只转 scope） |
| `operatorKernelInvoker` | 6 | 同上；目标 0（或薄包装） |
| `invokeOperatorKernel` | 4 | 同上；目标 0（或薄包装） |
| `staticLoopSequenceOf` | 8 | 迁出实现/旧调用；目标 0（或薄包装） |
| `staticLoopIntSequenceOf` | 9 | 同上；目标 0（或薄包装） |
| `typedInstanceFunction` | 5 | **搬迁**，不是必然 0；取体实现移到 const_eval/检查器侧，Builder 建图调用改调新 helper |
| `resolvePlaceholder` | 3 | **保留方法**；只删 `StaticKeyNeedsEvaluation` 回退分支，不是 0 目标 |
| `compileTimeKeyData` | 5 | **保留给 enum**；只要求 `visitStaticAccessNode` 不再调用它，不是 0 目标 |

- 以上 C-554 目标在基上都还不是 0（本卡尚未实现）；实现后按上表归零/搬迁。
- C-482 相关（不是 C-554 的 0 目标，仅记现状）：基上 `chooseGenericOverload` 5、`resolveGenericCall` 7、`chooseOperatorOverload` 11、`resolveGroupedCall` 8；C-482 枝尖 `df0d13051c` 上前者仍为 5/9，`chooseOperatorOverload`/`resolveGroupedCall` 已 0，`ResolutionRecord` 24。与 2.2 的“泛型选路仍待收进记录”一致。
- 另有 `withParameterOfSelectedEntry`、`callCandidateSignatures` 在基上已是 0（旧名，C-482 已删/改名）。

## 3. 不动的边界

- 不碰：C-482 的选路与记录实现；`builder_call.cpp`、`builder_operators.cpp`、`overload_candidates.*`、`overload_resolver.*`；`builder_enum.cpp` 的 enum key 路径。
- 不碰：图、边、调度、后端、宏求值器、诊断文字、`fold_calls` 既有期望、C-515/C-525 的用例期望。
- 不把 `ConstOracle` / `ConditionOracle` 答 Unknown 的分支在本枝改掉：按卡面括注“最后单独一枝”，后续单独一枝接同一 scope/求值器；本枝保持其 Unknown 行为，避免同一批改诊断归属。
- 不新开 C-512 枝（未建 `lane/C-1216-512-static-round-typeof`；既有 `lane/C-1216-512-tags-comment-verify` 未动）；不碰 `lane/C-1216-562-parameter-type-source`。
- 不写 `internal/work/`、不 push/merge、不建新工作树。

## 4. 验收读数（C-482 落点之后）

- 目标计划：
  - `compile.fold_calls` 全计划，既有期望一条不改，全绿；
  - `compile.static_expansion` 的 `typeof.static_key_forms`、`typeof.static_key_forms_graph`、`typeof.static_key_not_constant`，以及 `static_access_not_constant`、`static_access_unknown_field`、`static_access_out_of_range`、`static_access_shadowed_key`；
  - `modules.ckpt/type_directed_map_unzip_and_ordered_fold`；`compile.static_expansion` 相关静态展开与 `feat.compile.tags` 回归。
  - 图/诊断逐例比快照：`std::jgir` 与诊断文字、origin 全比；不同逐条归因。`fold_calls.once` 仍是一实例、一 DATA、两调用点。
- 诊断核对：`StaticAccessNotConstant` 只出一次、位置/文字不变；`FoldCall*` 与 `fold_calls` 期望不变；无重复诊断。
- 删旧：
  - `inferTypeOf`、`StaticKeyNeedsEvaluation`、`staticKeyNeedsEvaluation`、`staticKeyNeedsEvaluation_`、`staticAccessKeyText` 0 命中；
  - `EvalCallResolver` / `EvalSequenceResolver` / `EvalKernelInvoker` / `EvalDataResolver` 0 命中；
  - `Builder::evaluateCallInsideBody` / `operatorKernelInvoker` / `invokeOperatorKernel` / `staticLoopSequenceOf` / `staticLoopIntSequenceOf` 0 命中（或只剩薄包装且不传回调）；
  - `Builder::visitStaticAccessNode` 不再调用 `compileTimeKeyData`。
- 同一表达式不求两次值：键只由检查器求一次，builder 读记录；`fold_calls.once` 的“一实例一 DATA 两调用点”不变。
- 编译时间：基（C-482 落点）与 C-554 枝尖各报一次，同命令、同构建机、同条件；只报告，不设门槛。
- 规则 29：期望/说明无改动；若因删回退而改到测试注释或说明，逐条列 `文件:条目` 原文/新文/依据。
- 规则 30：一件事一处（选函数只在检查器；三个回调在 const_eval；键只求一次）；旧路零命中；图与诊断逐例快照。
- 通用自查：changed 一律 Release，对当时红表 new=0；`.cml` 若新增/改动按 `-UpdateAstHashes` 重录并 `0 stale`；guards 0、traces、doc-links；交回写 run ID、pin、`[SUMMARY]`。
