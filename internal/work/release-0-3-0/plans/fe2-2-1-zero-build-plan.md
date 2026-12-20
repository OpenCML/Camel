# FE-2 ②-1 零构建细化：模板描述迁回声明侧、候选源不吃 GIR

> **性质**：只读、零构建、未改代码/未提交/未建枝；未改 `fe2-2-zero-build-plan.md`。本页只给 ②-1 的边界、接口、票步、验收口径与待裁点。
> **重锚**：`origin/integration` @ `387e5c671d1410b47b0cb3816c7fe104864c8bbe`（写页时最后 fetch 到；此前为 `826da3e64e0757edf0eff3e71f0d6f10a5543c9c`）。826d→387e 只合并了 prl 车道的 `e6d0142639..9f0c85679b`：`git diff 826da3e64e 387e5c671d -- src/compile src/kernel/include/camel/core/module/module.h src/kernel/core/module/module.cpp src/kernel/runtime/definitions.cpp` **为空**；`test/plans` 仅新增 `feat/para/exec_pred.plan.toml`（+19）与 `feat/parse/golden/ast_hashes.txt`（+1）。**本页所有行号在 826d 与 387e 相同**。本页涉及的编译文件在 `5e80518e0262221f19f7675042c7bdb9aff7e026`（计划页基线）→ `8058b37eab05` → `826da3e64e` 之间，除 `gct/typed_tree.h`（+59 行）与 `typecheck/type_checker.cpp`（+974 行，T2/T3 增量）外没有变化；`git diff 8058b37e 826da3e64e --` 上述路径为空（批 46 的 274 只动 writings/rules）。
> **时间线（用于“是否过时”的判断）**：`f7c46e2908` 提交于 2026-12-20 14:29；计划页基线 `5e80518e` 为 16:07；计划页文件落盘 16:51。**两处前提在计划页写成时（16:51）就已不成立**：`f7c46e2908` 已是 `5e80518e` 的祖先（`git merge-base --is-ancestor f7c46e2908 5e80518e` 退出 0；`5e80518e` 的 `typed_tree.h:141,146`、`type_checker.cpp:286,1299,1313`、`builder_generics.cpp:3148–3181`、`tree.cpp:971–973` 已含相关实现）。

## 0. 摘要（先给结论）

1. **计划页 §2.2 第 67 行的前提不成立，改为“核对/收口”**：`Tree::clone` 已递归克隆整棵子树并带全部元数据；`TypedBodySource`、`Tree::typedBodySource()`、`TypeChecker::instanceFunction` 已在尖上且 GIR 已在用。②-1 **不需要**补子树克隆，也**不需要**新增“实例树的模块上下文切换”（副本本来就在声明模块树里、由声明模块的检查器检查，GIR 用 `Tree::of(func)->typedBodySource()` 取）。②-1 改为：核对克隆不变量与声明模块上下文；把 `TypeChecker` 每检查器的**指针键**克隆缓存换成声明侧**规范实例键 + 全程序 `InstanceTable`**，把副本挂到表上。
2. **换什么键**：`typedInstanceKey`（`builder_generics.cpp:3148–3163`）首字段是 `tmpl->func` 节点指针，其后是 `|类型参数=实参`、`|c:constas=值`。替换为清单侧已经存在的规范键 `instanceKeyOf`（`program.cpp:2719–2746`）的字段与编码：**声明模块身份、限定名、声明签名、重载序号、typeArgs、constArgs、kind=instance**（各字段长度前缀）。只用声明身份 + 实参；不含节点/图/模板对象地址、不含构建顺序；extents 是派生量、不入键（`builder_generics.cpp:3363–3364` 的既有注释）。②-1 让清单行与实例表共用同一个编码函数（清单键字节不变）。
3. **模板描述迁到声明侧**：新增公开类型 `camel::compile::Template`（`src/compile/include/camel/compile/template.h`），由**名字阶段**（`name_table.cpp:494–544`，先于 typecheck）从 DECL/FUNC 配对创建，`ModuleNames`/程序模板存储持有；唯一的两个导出写入点 `builder_modules.cpp:1687–1697`、`builder_operators.cpp:1037–1050` 改发 `Template` 载荷；core 仍只做不透明 `vector<shared_ptr<void>>`（`module.h:84–111`、`entity_internal.h:57–85`、`module.cpp:84–126`），只认 `isGenericTemplate` 标记（`module_source.cpp:398–404`、`definitions.cpp:448`）。GIR 保留 `GenericTemplate` 作构建状态，经**每程序桥**（`Template* → GenericTemplate*`）读，②-5 删桥。
4. **候选源不吃 GIR**：新增 `typecheck/declaration_candidates.*`（不持 `gir::Builder&`、不读 `topLevelFunctions_`/`ProgramState`/`GenericTemplate`）：泛型函数候选从 `Template` 载荷 + 名字行 + 声明读出；普通 Camel 函数/原生/算子候选在 ②-1 仍走现有 `gir::OverloadCandidates`/T3（**组合、计数**），算子路径归 T3。`Candidate` 增 `const compile::Template *templateDecl`。
5. **无行为切换**：GIR 仍实例化、仍写 `GenericTemplate::instances` 与清单行；②-1 不删任何 GIR 路径；rule/fact 模板不动（Q4）；不复制 `TypeCallType::evaluate`、不加解析、不展开静态树；1 次 Release；快照无差异；0 新红/崩。

---

## 1. 计划页已过时的前提（依据 → 对 ② 分票的影响）

### 1.1 P1：`Tree::clone` 不是只克隆单节点

**现状（826d 与 5e 同实现）**
- 头文件注释：`src/compile/include/camel/compile/gct/tree.h:287–290`，`clone(const Node*)` 复制整棵子树。
- 实现：`src/compile/src/gct/tree.cpp:786–1024`；`:971–973` 对每个孩子 `append(*copy, clone(child))`；`:916–1006` 复制 usings/namespace/标签/块头/unwritten 参数/when/head 参数等；`:1007–1021` 复制参数默认值（默认值表达式子树递归 clone）；`:1023` 返回。
- `git diff 5e80518e 826da3e64e -- src/compile/src/gct/tree.cpp src/compile/include/camel/compile/gct/tree.h` 为空；`git show 5e80518e:src/compile/src/gct/tree.cpp` 第 971–973 行已是递归。
- 计划页引的 `typed_tree.h:12` 只说明“副本是另一上下文的另一个节点、不是可共享的同一条记录”，推不出 clone 单节点。

**对 ② 分票的影响**
- ②-1 票里“补子树克隆”“补实例树模块上下文切换”两项**删除**，换成**核对项**，且可立即在现有需求路径上验：
  - 元数据复制齐全（when/默认值/head 参数/unwritten 参数/usings/namespace/tag/模块块头等）；
  - origin 保留；`Tree::of(copy) == 声明树`；`Tree::idOf(copy)` 有效且与原节点不同；副本不带 typed 记录（`typed_tree.h:12–14`）；
  - 副本由声明模块 Tree 的 `typedBodySource` 检查器克隆与检查（`type_checker.cpp:1433–1466` 的 `Tree::of(func) != &tree` 检查；GIR 侧 `builder_generics.cpp:3171–3179`）；
  - 跨模块：模板声明在非入口模块、由导入方调用时，副本与记录仍在**声明模块**树/检查器下。
- ②-2 不再有“等 clone 实现”的前置；Q2 的“只克隆被请求实例、按（模板,实例键）缓存、同一实例只克隆一次”在 ②-1 即可在现有需求路径上读计数（见 §4），②-2 再做“由类型检查发起请求”的切换。
- 计划页风险 4（第 199 行）的“实例树/模块上下文若 ②-1 不按 Q2=A 会返工”要改写：这两项已在；剩余风险只是**键/表归属**与**记录读取路径**（副本记录按实际写进 `tree.typed()` 的副本 id，②-1 不搬；建图器经 `InstanceTable` 访问器读，见 §2-G3/§5-6），不是克隆或上下文切换。

### 1.2 P2：`TypedBodySource`/`TypeChecker::instanceFunction` 已在尖上（`f7c46e2908`）

**证据**
- 接口：`gct/typed_tree.h:196–208`（`TypedBodySource`，注释：实例体副本归检查器所有、builder 读副本）；`tree.h:502–503,550`（`typedBodySource` 存取）；`typecheck/type_checker.h:35,49–54`（类与覆盖的 `instanceFunction`）。
- 实现：`typecheck/type_checker.cpp:1429–1466`；`:1437` 要求 `Tree::of(func) == &tree`；`:1447` `tree.clone(func)`；`:1440–1442` 按 key 查缓存；`:1451–1458` `PrivateInstanceGuard` + `walkFunctionBody(copy, funcType, …, copy)`；`:1429–1432` 注释称“类型留私有 overlay、只把选中的 operator 身份写回副本树记录”；按实际 `PrivateInstanceGuard` 置 `overlayDepth_=0`、`writableRecord` 写 `tree.typed()`（步 0 探针证）、`:545–593`（record 写入）、`:346`（`overlay_`）；`:5152,5157` 构造/析构设/清 `tree.typedBodySource`。
- GIR 调用：`builder_generics.cpp:3148–3163` 键、`:3165–3181` 找声明树 source、`:3662–3664` 实例体；`builder_when.cpp:941–944,1914–1916`（when 谓词实例）。
- 已在 5e：`5e` 的 `typed_tree.h:141,146`、`type_checker.cpp:286,1299,1313`、`builder_generics.cpp:3148–3181`；`f7c46e2908` 为 5e 祖先（退出码 0）。
- 机制要点：副本**就在声明树里**（不是另一棵树）；按实际，副本 type/expected/selected 写进 `tree.typed()` 的副本 id（`PrivateInstanceGuard` 置 `overlayDepth_=0`；步 0 探针证），②-1 不搬；GIR 取副本后在自己的图构建上下文（`currGraph_`/module/scope 切换）里降下。**没有“切换检查器上下文”这一步**——选择即 `Tree::of(func)->typedBodySource()`。

**对 ② 分票的影响**
- ②-1 的 (c) 从“实现实例克隆/上下文”改为“**核对 + 收口**”：
  1. 核对（P1 各项 + 跨模块 + 只请求才克隆）；
  2. 规范键：`typedInstanceKey` → 与 `instanceKeyOf` 同一编码器；
  3. 全程序 `InstanceTable` 接管 `TypeChecker::Impl::instanceFunctions_`（每检查器、按字符串键的副本缓存），记录模板身份、键、绑定、函数型、副本/树/id、状态；按 `Tree::idOf`/实例键可查；
  4. GIR 清单的 `ProgramState::GenericInstanceRecord`/`genericInstances_` 在 ②-1 **保留不动**（②-5 改为读表/导出）；新表在 ②-1 只承接副本缓存与记录，不接管选择/建图。
- ②-3 的“按声明模块上下文检查实例体”里的“上下文”部分已在（今天就是这样）；②-3 新增的是诊断/报告点/失败缓存，不是上下文切换。
- ②-5 才删除 GIR 侧的实例化与 `typedInstanceKey`；②-1 不宣称删净（计划页第 112 行保持不变）。
- ② 票数不变（仍 ≤6）；但 ②-1 的代码量预计从“克隆 + 上下文 + 表 + 载荷 + 候选源”降为“载荷 + 候选源 + 键/表收口”，②-2 吸收“结构化实参/请求者/记录字段补全”，②-3 吸收“已检退出型/旁表发布”，②-5 吸收“拆桥 + 清单改读表”。

### 1.3 顺带一条：计划页 §2.2 第 68 行的引证位置要改

第 68 行说“`generic_payload_t`（`module.h:84`）里装的是 GIR `GenericTemplate`（`module_source.cpp:398–404`）”。`module_source.cpp:398–404` 只是**检查** `isGenericTemplate`，不读 pointee；真正写入在 `builder_modules.cpp:1687–1697` 与 `builder_operators.cpp:1037–1050`，读出在 `builder_types.h:178–189`（`genericTemplatesOfEntity`）及各 GIR 读点，`name_resolver.cpp:461–465,484–488,530–545`。这是引证修正，不改结论。

---

## 2. 线上真正的缺口（现状 → ②-1 目标）

### G1 模板/候选仍是 GIR 载荷，core 只见不透明指针

**现状**
- 载荷：`core/module/module.h:84–86` `generic_payload_t`、`:103–111` `overload_set_payload_t`；`core/module/entity_internal.h:57–85`：`generic_template_list_t = vector<shared_ptr<void>>`、`makeGenericTemplate(s)`、`isGenericTemplate`、`genericTemplates`、`genericTemplate`。
- 写入（仅两处）：`builder_modules.cpp:1687–1697`（函数名组，`genericTemplatePayloadOf`，`builder_types.h:193–202`）；`builder_operators.cpp:1037–1050`（泛型算子重载 `group#k`，`makeGenericTemplate`）。
- GIR 读出点：`builder_types.h:178–189`；`builder_generics.cpp:4022–4029`（`genericSignaturesOf`）；`builder_operators.cpp:282–286,317–322,405–408,455–458,620–623`；`builder_when.cpp:173–176,222–225,233–242,1208–1214,1559`；`builder_ssa.cpp:161–162`；`builder_expr.cpp:1101–1110`；`name_resolver.cpp:461–465,484–488,530–545`（`NameKind::Generic` 绑定与 `annotateBinding`）。
- core/runtime 只认标记：`module_source.cpp:398–404`、`definitions.cpp:448`、`module.cpp:84–126`（合并/去重按 `shared_ptr` 指针）；**不读 pointee**。
- `GenericTemplate`（`builder_types.h:126–162`）混了两类：声明事实（`name`、`func`、`funcType`、`overload`、`headParams`、`outerBindings`、`module`）与 GIR 构建状态（`ownerGraph`、`nodeScope`、`graphScope`、`decoratedScope`、`templateScope`、`attrs`、`namespacePath`、`usingFrames`、`instances`、`openInstances`）。
- rule/fact 模板不在导出载荷里：`GenericRuleEntry`（`gir/rule_templates.h:211`）是 GIR 局部表；`instantiateRuleTemplates`（`builder_generics.cpp:898–910`）把规则侧 `GenericTemplate` 用在同一内部表；导出写入点只有上面两处。→ Q4 不受载荷切换影响。
- 名字层已有声明：`name::Declaration`（`name_table.h:90–102`：kind/name/module/node/signature/when/defaults…）；泛型记录来自 DECL（`name_table.cpp:520–523`，`generics[name]`），顶层泛型 FUNC 在 `:533–542` 被跳过；导出声明 `exportedDeclarations`（`name_table.h:157`）。所以 **`Template` 可在名字阶段建**（typecheck 之前），GIR 的 `registerGenericTemplates`（`builder_generics.cpp:284–414`；调用点 `builder.cpp:2296` 每 EXEC、`program.cpp:775` 根）复用同一对象。

**②-1 目标**
- `compile::Template`（见 §3.2）：只含声明事实；不含 GIR scope/graph/instances。
- 模板对象每（模块, FUNC 节点）一个：顶层在名字阶段建；嵌套泛型在 `registerGenericTemplates` 注册时用同一工厂建；`Declaration::templateDecl` 指向它，`GenericTemplate::decl` 指向它。
- 两个写入点改发 `Template` 载荷；GIR/名字层所有读取经**桥**映射回 GIR `GenericTemplate`（②-1 行为不变）；桥是唯一过渡，②-5 删。
- core 无改动（`module.h`、`entity_internal.h`、`module.cpp`、`definitions.cpp`、`module_source.cpp` 的标记检查保持）。

### G2 候选源仍读 GIR 模板/图

**现状**
- `gir::OverloadCandidates`（`gir/overload_candidates.h:32`；`gir/overload_candidates.cpp`）：ctor 取 `Builder&`（:65–66）；`declarationOf`（:68–118）读 `builder_.nameTables()`；`appendGraph`（:133–171）依赖 GIR 图/`topLevelFunctions_`；`appendTemplate`（:173–204）把载荷 cast 成 GIR `GenericTemplate`；`appendEntity`（:206–238）调 `builder_.gatherOverloads`（`builder_operators.cpp:290–324`，读 `genericTemplatesOfEntity`）；`appendModuleNativeFunctions`（:266–286）读 `program_->units_` 的原生声明；`nameCandidates`（:288–349）用 `user.getNativeEntity`、`builder_.exports().importedEntity`、`builder_.preludeEntity`（`gir/names.cpp:91–109`：读名字表 prelude 行 + `exports_->exportedEntity(*prelude, …)` + `context_->preludeModule()`）；`operatorCandidates`（:444–494）读本地声明、`importedOperatorOverloads`、prelude 的 `exportedOperatorOverloads`。
- 消费者：T2 的 `collectCandidates`（`overload_resolver.cpp:205–281`）：先本地节点/行声明（`candidateFromNode` :110–141、`candidateFromDeclaration` :143–204），再 `candidates->operatorCandidates`（:239）与 `nameCandidates`（:267）；`sameCandidate`（:100–108）按 declaration/rule/node 去重。`TypeChecker` 在 `resolveSite`（`type_checker.cpp:1032–1058`）组 `ResolveEnv`；候选源在 `module_source.cpp:203–212` 用 `Builder::of(context)` 构造，存活在 `UserDefinedModuleFrontEnd::overloadCandidates`（`module_source.cpp:87`）。
- 名字行本身已是声明侧：`RowView::declarations`（`overload.h:104–114`）由 `rowForName`（`type_checker.cpp:790–944`）从名字表 `exportedDeclarations`/本地表取得；**从 GIR 进来的只有实体载荷/图/算子/原生声明这一路**。
- `candidate_source.h:5–12` 的契约：候选源只回声明级候选；图构建器适配器是唯一读图处，且只用来给声明命名。

**②-1 目标**
- 新 `DeclarationCandidates`：只做**泛型函数**（普通名字与 prelude/imported 的模板载荷），从 `ProgramExports::importedEntity`/`exportedEntity`（core，`module.h:524–541`）+ `compile::templatesOfEntity` + 名字行/`Template` 读；不构造/读取 `GenericTemplate`、不读 `units_`/图。
- 其余候选（普通图、原生声明、算子）由现有 `gir::OverloadCandidates` 经**组合**提供（同一 `OverloadCandidateSource` 缝，不是第二套解析器）；旧适配器 `nameCandidates` 的**模板入口关闭**（跳过 `appendTemplate`），`operatorCandidates` 在 T3 落地前保留（经桥读 GIR 模板），计数并明列归 T3/②-4/②-5。
- `Candidate` 增 `templateDecl`；`candidateFromDeclaration` 从 `Declaration::templateDecl` 填；`candidateFromNode` 经 `ResolveEnv::templates`（或 `ModuleNames` 按节点）填；无模板时留空并计数，**不报新诊断**。
- T2/T3 的 `Candidate`/`RowView`/`Resolution`/`TypeOracle` 不改语义；不新建 `resolveOverload`。

### G3 实例键/记录/表未声明侧化

**现状**
- 副本缓存：`TypeChecker::Impl::instanceFunctions_`（`type_checker.cpp:308`）按 `typedInstanceKey` 字符串；键首字段是 `tmpl->func` **指针**（`builder_generics.cpp:3148–3163`）；每检查器一份；只存副本节点，没有模板身份/实参/状态/请求者/结果型等记录。
- GIR 实例状态：`GenericTemplate::instances`/`openInstances`（`builder_types.h:159,161`；push `builder_generics.cpp:3603`）；`instantiateGeneric` 按 bindings/constas 区间匹配（:3261–3301）；`ProgramState::GenericInstanceRecord`（`builder.h:5353–5372`）与 `genericInstances_`（:5373），填充 `builder_generics.cpp:3578–3600`，读于 `program.cpp:2977–2986,3137–3166`。
- 清单键：`instanceKeyOf`（`program.cpp:2719–2746`；原 `row.module` 由 `identityOfModule` :3142 / :2886 = `Context::moduleIdentity`，builtin 为 `@builtin/<name>`；`context.cpp:975–`）；字段：`module`、`templateQualifiedName`、`templateSignature`、`templateOverload`、typeArgs、constArgs、`"instance"`，长度前缀。**这是已有的规范键**，`typedInstanceKey` 是唯一异常点。
- 身份字段来源：`Template` 的模块、限定名（`templateNamespaceOf`/`templateBaseNameOf`/`templateQualifiedNameOf`，`builder_generics.cpp:83–101`）、声明签名（`funcType->toString()`）、重载序号（`overload`，`builder_types.h:132–136`）；typeArgs/constArgs 由 `instanceTypeArgs`/`instanceConstArgs`（`builder_generics.cpp:3340–3357`）按声明顺序取文本；extents 派生、不入键（:3363–3364）。
- 缺失：声明侧 `InstanceKey`/单编码器；全程序 `InstanceTable`/`InstanceRecord`；`typedInstanceKey` 的指针键；副本记录的读取路径未收口——按实际，副本 type/expected/selected 写在 `tree.typed()` 的副本 id（`PrivateInstanceGuard` 置 `overlayDepth_=0` → `writableRecord` 写树；`overlay_` 只用于 `overlayDepth_>0` 的走法；步 0 探针证）；Q2=A 的“记录”在 ②-1 = 表记录 + 副本自身记录；建图器经 `InstanceTable` 访问器读（Shape A）；迁 overlay/发布归 ②-3/②-5。

**②-1 目标**
- `InstanceKey`（字段/编码同 `instanceKeyOf`，单一编码函数）；`InstanceRecord`（模板身份/键/绑定/函数型/副本/树/id/状态）；`InstanceTable`（全程序，`find(key)`、`request`、`findByBody(tree,id)`、计数）。类型在 `typecheck/generics.h`，不依赖 `gir::Builder`。
- `typedInstanceKey` 改调同一编码器（`template + typeArgs + constArgs`）；清单 `instanceKeyOf` 也改调它，字段/顺序/格式不变（清单键字节不变）。
- `instanceFunction` 仍由 GIR 按需调用（无行为切换）；检查器在 `InstanceTable` 里查/建记录，副本一次、`Tree::idOf` 可查；删 `instanceFunctions_`，避免两份副本缓存。
- `ProgramState` 暂持 `std::unique_ptr<typecheck::GenericsState>`（`GenericsState` 含 `InstanceTable` 与 `TemplateStore` 的按节点查询；型归类型检查，GIR 只持指针；②-5 随声明侧程序表迁走）；`TypeChecker` 构造增一个 `GenericsState*` 参数（`module_source.cpp:207–212` 接线）。
- 记录字段以现有请求可得为限：模板身份、键、类型绑定、具体函数型（`instanceType`，含声明结果型）、副本/树/id、状态；**请求者/结构化 constas/extents、已检退出型**由 ②-2/②-3 在类型检查侧发起请求时补（②-1 不假称已有）。

---

## 3. ②-1 票步与接口

> 顺序即票内实施顺序；每步可独立编/验，最后 1 次 Release。步 0 与步 4 不单独开票。

### 3.1 步 0：基线与计数（只加计数，不改行为）

在类型检查侧加临时/长期计数（沿用现有 phase count 读数方式，不新增诊断、不写 stdout 垃圾）：
- `typecheck.candidates.generic.from_declaration`、`typecheck.candidates.generic.from_gir`；
- `typecheck.instance.request`、`.clone`、`.cache_hit`、`.checked`、`.failed`；
- 临时 `gir.templates.bridged_reads`（桥被读次数；②-5 删）、`gir.templates.unbridged`（应为 0）。
记录基线（`fe2` 相关计划 + fast 层）到验收表；`typecheck.resolver.*` 现有计数保持同名同义。

### 3.2 步 1：`compile::Template` + 载荷切换（仍是 GIR 语义）

**新文件**
- `src/compile/include/camel/compile/template.h`（公开头；`namespace camel::compile`）：

```cpp
// 声明侧模板描述：只放声明事实；GIR 的 scope/graph/instances 留在 GenericTemplate。
struct Template {
    const camel::core::module::Module *module = nullptr; // 声明模块
    std::string name;                                    // 书写名
    std::string qualifiedName;                           // 命名空间路径 + 基名（键用）
    std::string overload;                                // 同名同声明签名内的序号（声明顺序）
    const gct::Node *func = nullptr;                     // FUNC：声明/体节点
    camel::core::type::FunctionType *funcType = nullptr; // 声明的函数型（本模板自身外层绑定已代入）
    std::vector<std::string> headParams;                 // 头类型参数，按序
    const gct::Tree::WhenClause *when = nullptr;
    const gct::Tree::ParameterDefaults *defaults = nullptr;
    camel::core::type::type_bindings_t outerBindings;    // 嵌套声明用；顶层为空
};
using TemplatePtr = std::shared_ptr<const Template>;
std::vector<std::shared_ptr<void>> makeTemplatePayload(const std::vector<TemplatePtr>&);
std::vector<TemplatePtr> templatesOfEntity(const camel::core::module::Entity&); // 读不透明载荷
```

字段只按需：`attrs`/`usingFrames`/`namespacePath` 等 GIR 构建状态**不进** `Template`；`when`/默认值/head 参数直接读声明树；需要时再由树取 usings/namespace。

**创建与持有**
- 名字阶段：`Builder::buildModuleNames`（`name_table.cpp:388` 起；DECL 循环 `:494–532`、FUNC 循环 `:533–542`）内，按 `registerGenericTemplates` 同一扫描规则（跳过 native、空名、重声明；`builder_generics.cpp:284–414`）把泛型 FUNC 与 DECL 记录（`generics[name]`）按“同名 + 同声明签名 + 同序号”配对，调工厂建 `Template`；成功则 `Declaration::templateDecl = 模板`；配对失败计数、留空（不报新诊断）。
- 持有：`name::ModuleNames` 增 `std::vector<std::shared_ptr<const Template>> templates`（或按节点索引）；程序级 `TemplateStore`（`ProgramState` 内，`std::unordered_map<const gct::Node*, TemplatePtr>`）供嵌套模板与按节点查；`Declaration` 存裸指针（寿命随 `ModuleNames`/模块）。
- GIR 侧：`registerGenericTemplates`（`builder_generics.cpp:284`）建 `GenericTemplate` 前先按（模块, FUNC 节点）取/建 `Template`，存入新字段 `GenericTemplate::decl`（`builder_types.h:126`），并把 `decl` 登记进桥；`overload`/`qualifiedName`/`funcType` 与 `Template` 的差异用计数报告（实现时应对相等）。
- 嵌套泛型：注册时建 `Template`（工厂；`outerBindings` 由注册现场给出）；不进导出载荷，不用于 ②-1 候选源；其完整声明语义由 ②-2 补。

**载荷切换**
- `builder_modules.cpp:1695–1696`：`makeGenericTemplates(genericTemplatePayloadOf(group))` → `makeTemplatePayload(templatesOfGroup)`。
- `builder_operators.cpp:1047–1048`：`makeGenericTemplate(...)` → `makeTemplatePayload({tmpl->decl})`。
- 删除/停用 `genericTemplatePayloadOf`（`builder_types.h:193–202`）；`genericTemplatesOfEntity` 改为**桥查询**（需要一个 registry/Builder 参数，见步 2）。
- core 不动（`module.h:84–111`、`entity_internal.h:57–85`、`module.cpp:84–126`、`definitions.cpp:448`、`module_source.cpp:398–404`）。

**文件/行号（826d）**：`name_table.h:90–102,157`、`name_table.cpp:377–395,494–544`；`builder_generics.cpp:83–101,284–414`；`builder_types.h:126–162,178–202`；`builder_modules.cpp:1687–1697`；`builder_operators.cpp:1037–1050`；`template.h`（新）；`module_source.cpp` 前端注释（`:77–96`，若需更新）。core 文件不改。

### 3.3 步 2：桥 + 声明候选源

**桥（唯一过渡，②-5 删）**
- `ProgramState`（`builder.h:5329`）增 `std::unordered_map<const compile::Template*, generic_template_ptr_t> girTemplates_`（或 `TemplateStore` 内同表）；`registerGenericTemplates` 登记；helper `generic_template_ptr_t Builder::girTemplateOf(const compile::Template&)`（空则计 `gir.templates.unbridged`）。
- GIR/名字层读点统一走桥：`genericTemplatesOfEntity` 语义保留但改为“声明载荷 → 桥 → GIR 模板”；`builder_generics.cpp:4022–4029`、`builder_operators.cpp:282–286,317–322,405–408,455–458,620–623`、`builder_when.cpp:173–176,222–225,233–242,1208–1214,1559`、`builder_ssa.cpp:161–162`、`builder_expr.cpp:1101–1110`、`name_resolver.cpp:461–465,484–488,530–545`。
- 所有桥读计数；**不得**出现“载荷载了 `Template` 而某读点仍当 `GenericTemplate` 用”的裸 cast（编译期类型会拦住，逐点改完）。
- `name_resolver` 的 `NameBinding`（`NameKind::Generic`）改持 `const compile::Template*` 或继续持 GIR 模板但经桥解析；`annotateBinding`（:530–545）从 `Template` 取 `funcType`/`func`/模块（`program_->units_` 若只是取模块，改从 `Template::module`）。

**新候选源**
- `src/compile/src/typecheck/declaration_candidates.h/.cpp`：

```cpp
class DeclarationCandidates : public OverloadCandidateSource {
  public:
    DeclarationCandidates(const core::context::Context &ctx,
                          const name::NameTable &names,
                          const core::module::ProgramExports &exports);
    std::vector<Candidate> nameCandidates(const core::module::Module &user,
                                          const std::string &name,
                                          bool imported, bool builtin) override;
    std::vector<Candidate> operatorCandidates(const core::module::Module &user,
                                              const std::string &group) override; // ②-1 委托
  private:
    OverloadCandidateSource *rest_ = nullptr; // 现有 gir 适配器（T3/②-5 前）
};
```

- `nameCandidates`：仅泛型模板——`imported` 用 `exports.importedEntity(user, Reference(name))`；`builtin` 用 `names.importedRow(user, NameRow::Prelude, name, false)` 判定后用 `ctx.preludeModule()` + `exports.exportedEntity`/原生实体（与 `rowForName` 的 prelude 行同口径，**以 `user` 模块查**，不用 Builder 当前模块；旧 `preludeEntity` 用 `builder_.module_`，差异在验收里逐项看）；否则当前模块自有实体；载荷经 `compile::templatesOfEntity`；每个 `Template` 生成 `Candidate{form=CamelGeneric, node=func, signature=funcType, module=DeclaringModule, moduleName, layer, genericTemplate=true, headParams, when, defaults, rest/constas/withRest 由签名, templateDecl=&tmpl}`；名字行已有声明时用该声明指针（`sameCandidate` 去重）。
- 组合：`module_source.cpp:203–212` 用 `Builder::of(context)` 取 `exports()`/`nameTables()` 传给新源（接线依赖，不是语义依赖），旧 `OverloadCandidates` 仍以 `Builder::of(context)`/module 构造并作为 `rest_`；`TypeChecker` 只收一个 `OverloadCandidateSource*`（复合体），`GenericsState` 另经构造参给检查器。
- 旧 `gir::OverloadCandidates`：`nameCandidates` 跳过模板（`appendEntity` 加“是否含模板”参数，name 路 false、operator 路 true 直到 T3）；`appendGraph` 保留（普通图候选，归 T2/T3 后续）；`operatorCandidates` 保留（经桥）。计数：`from_declaration`（新源）/`from_gir`（name 路应为 0；operator 路单列）。
- `Candidate`（`overload.h:146–191`）增 `const compile::Template *templateDecl = nullptr;`；`candidateFromDeclaration`（`overload_resolver.cpp:143–204`）从 `Declaration::templateDecl` 填；`candidateFromNode`（:110–141）经 `ResolveEnv` 的模板查询填——`ResolveEnv`（`overload_resolver.h:37–49`）仿既有 `exitTypeOf` 回调（:45–48）增 `const Template *(*templateOf)(void *context, const gct::Node *function) = nullptr; void *templateContext = nullptr;`，由 `TypeChecker::resolveSite`（`type_checker.cpp:1032–1058`）提供（查本模块/程序模板存储）；`overload.h` 不引 `ProgramState`。
- 本地泛型（`localCandidates`/`row.declarations`）与新源对同一声明只会留下 `sameCandidate` 去重后的一个候选；验收用计数确认无重复候选进入求解。
- 文件：`declaration_candidates.h/.cpp`（新）、`overload.h`、`overload_resolver.h/.cpp`、`type_checker.cpp`（构造/`resolveSite`）、`module_source.cpp`（构造/前端字段）、`gir/overload_candidates.h/.cpp`、`gir/builder_operators.cpp`（`gatherOverloads` 的模板入口按调用方区分）、`name_resolver.h/.cpp`、`builder_generics.cpp`、`builder_types.h`、`builder.h`。

### 3.4 步 3：规范实例键 + `InstanceTable` + 现有克隆路径收口

**新文件** `src/compile/src/typecheck/generics.h/.cpp`（不 include `gir/builder.h`）：

```cpp
// 与 program.cpp instanceKeyOf 同一字段/编码；返回文本键。
std::string encodeInstanceKey(std::string_view moduleIdentity,
                              std::string_view qualifiedName,
                              std::string_view declaredSignature,
                              std::string_view overload,
                              const std::vector<std::string> &typeArgs,
                              const std::vector<std::string> &constArgs);

struct InstanceKey {
    std::string text;                 // encodeInstanceKey 的结果
    std::vector<std::string> typeArgs;   // 规范顺序文本
    std::vector<std::string> constArgs;
};

struct InstanceRecord {
    const compile::Template *tmpl = nullptr; // 声明身份（module/qualifiedName/signature/overload/func）
    InstanceKey key;
    camel::core::type::type_bindings_t bindings;   // 类型参数 → 实参型
    camel::core::type::FunctionType *instanceType = nullptr; // 具体函数型（含声明结果型）
    gct::node_ptr_t body;                          // 已检副本根（声明树内）
    const gct::Tree *bodyTree = nullptr;
    gct::Tree::NodeId bodyId = 0;                  // bodyTree->idOf(body)
    enum class State { Pending, Checking, Checked, Failed } state = State::Pending;
    std::string failure;                           // 失败缓存（②-3 填）
    // 请求者/结构化 constas/extents/已检退出型：②-2/②-3 加
};

class InstanceTable {
  public:
    InstanceRecord *find(std::string_view key);
    InstanceRecord &request(const InstanceKey &key, const compile::Template &tmpl);
    const InstanceRecord *findByBody(const gct::Tree *tree, gct::Tree::NodeId id) const;
    // counters: request/clone/cache_hit/checked/failed
};

// 传进 TypeChecker：表 + 按 FUNC 节点查 Template（顶层在 ModuleNames，嵌套在 TemplateStore）。
struct GenericsState {
    InstanceTable table;
    const TemplateStore *templates = nullptr;
};
```

- 编码器共享：`program.cpp:2719–2746` 的 `appendKeyField`/`instanceKeyOf` 改调 `encodeInstanceKey`（字段/顺序/长度前缀不变；`row.key` 字节不变）；`typedInstanceKey`（`builder_generics.cpp:3148–3163`）改调它（传 `identityOfModule(tmpl->module, moduleKey)`、限定名、`funcType->toString()`、`overload`、typeArgs/constArgs 文本）；旧 `|name=...|c:...` 格式停用。**列表来源要同一**：清单的 `instanceTypeArgs`（:3340–3345，从 `bindings` 取、跳过 dependent value）与 `instanceConstArgs`（:3346–3357）是同序文本；`typedInstanceKey` 原从 `typeParameterNames` 取——实现时抽一个 helper 供两处建列表（`type_bindings_t` 是 `vector<pair<string,Type*>>`，顺序按插入），验收按清单键逐字节比对。
- `InstanceTable` 归属：`ProgramState` 增 `std::unique_ptr<typecheck::GenericsState> generics_`（`builder.h:5329` 区），`Builder::generics()` 访问器；`module_source.cpp:207–212` 把 `builder->generics()` 传 `TypeChecker` 新构造参（默认 nullptr 保持旧调用可编）；表随程序存活，记录里的模块/树寿命由 Context 的模块前端（`module_source.cpp:77–96` 注释：树保留至模块卸载）保证；若出现模块卸载而程序存活，由验收/风险项盯住。
- `TypeChecker::instanceFunction`（`type_checker.cpp:1433–1466`）改造：
  - 现有 `instanceFunctions_`（:308）删除；改查/建 `InstanceTable`（键为 `key`，解析 `Template`：从本模块 `ModuleNames` 的模板按 `func` 节点取，或 `TemplateStore::find(func)`；取不到则计 `typecheck.instance.untemplated` 并保持旧行为——不在 ②-1 新报诊断）；
  - 首次：`tree.clone(func)`（现有 :1447）→ `walkFunctionBody`（现有 :1451–1458）→ 写记录（`body/tree/id/instanceType/bindings/state=Checked`）、`clone++`；命中：`cache_hit++`、返已有副本；`Tree::idOf(body)` 由检查器在克隆后填；
  - 键规范化后，同一声明模块下跨入口调用同一（模板,实参）命中同一副本；当前指针键在单次构建内等价，缓存命中集合不变（验收比计数）。
- `TypedBodySource::instanceFunction` 签名（`typed_tree.h:196–208`、`type_checker.h:49–54`）在 ②-1 **保持不变**（key 内容变规范）；结构化 constas/extents/请求者如模型需要，②-2 再加 `InstanceRequest`；这样 GIR 的 3 处调用（`builder_generics.cpp:3662–3664`、`builder_when.cpp:941–944,1914–1916`）只改键的生成，不改接口。
- 模块上下文：不改；核对（见 §3.1/§4）。副本记录按实际写在 `tree.typed()` 的副本 id（type/expected/selected）；**②-1 不搬记录位置（不搬 overlay）**；建图器经 `InstanceRecord`/`InstanceTable` 访问器读该副本记录（D-1220-96 ②、Lead Shape A；D-1220-72 四条计划探针绿）；`InstanceRecord` 提供 `body/tree/id` 与访问器（`instanceTyped(record, node)`；②-1 读副本树，②-3/②-5 搬 overlay/发布时只换访问器实现、调用点不动）。
- GIR `GenericInstanceRecord`/`genericInstances_`/`instanceKeyOf` 调用（`program.cpp:3137–3166`）在 ②-1 保留；但 `instanceKeyOf` 与类型检查表共用编码器；验收比对同一次构建里清单 `row.key` 与表键一致。
- 文件：`typecheck/generics.h/.cpp`（新）、`type_checker.h/.cpp`、`typed_tree.h`（只读核对/若需注释）、`tree.h/.cpp`（不改）、`module_source.cpp`、`builder.h`（`ProgramState`、访问器、`typedInstanceKey` 声明注释）、`builder_generics.cpp`（键）、`program.cpp`（键编码共享）、`gir/builder_types.h`（`GenericTemplate::decl` 来自步 1）。

### 3.5 步 4：核对、探针与读数（见 §4）

- 克隆不变量/声明模块上下文/跨模块/无请求不克隆/键一致/清单键不变/候选来源计数；
- 受影响计划快照、AST、guards、0 新红/崩（表见 §4）。
- 探针尽量用现有 plan/测试机制（`test/plans/feat/compile/*` 或 shell 手动），不新增测试框架；新计数以现有 phase count 输出读；任何“新增诊断”都不允许（探针只计数/日志）。

### 3.6 明确不做 / 边界（验收时按此检查是否越界）

- **不进 GIR**：不删/不改 `instantiateGeneric`、候选选择、图构建；GIR 仍写 `GenericTemplate::instances` 与清单；不把实例化搬进 typecheck；②-1 结束时 GIR 仍按原路工作（只改模板来源与键）。
- **不复制 `TypeCallType::evaluate`**；不新增类型函数求值；T3 `TypeOracle`/`ConditionOracle`/`ConstOracle`（`type_oracle.h`、`type_oracle.cpp:133`）不动，②-1 不调用 T3 新入口。
- **不加解析**、不改 AST；**不展开静态树**；不动 `resolveTypeNode`（`builder_expr.cpp` 等）的普通路径；不动 `TypeCallType`/`when` 求值语义；不碰 `when`/默认值/`with` 的求值规则（只把 `Template` 声明字段带上，供候选/后续用）。
- **rule/fact 模板**（`gir/rule_templates.h:211`、`builder_generics.cpp:611,747,803,898–910` 的 rule maker/fact maker）完全不动；不切其载荷/候选；不宣称 GIR 泛型删净（计划页 §4 ②-5、风险 3 保持）。
- **不新建**第二套 resolver/候选层/实例图/模板表；桥是唯一过渡；GIR 实例图与名字层仍是同一真相（键/字段一致）。
- **不报新诊断**；不改 D4/删侧表；不提交、不建枝（本设计与后续实现均按 camel-lane 走构建主机/车道流程）。
- 工作树/仓库：本设计未改 `fe2-2-zero-build-plan.md`、未改代码；实现时由 ②-1 车道的代码提交携带。

---

## 4. 验收与读数口径（设计口径，**本票未跑**）

> 单次 Release 构建；基线/候选同一构建环境；计划读数为候选 vs 基线逐项比。所有数字待 ②-1 实施后由构建主机读，不写成已跑。

### 4.1 计划集
- 必跑快照（计划页 §4 ②-1 口径 + 载荷/候选受影响面）：
  - `test/plans/feat/compile/generics.plan.toml`、`generics_rank_zero`、`generic_head`、`generic_join`；
  - `test/plans/feat/consistency/generic_values.plan.toml`；
  - 模板导出/读取受影响：`feat/compile/module_imports`、`module_operators`、`module_root`、`module_load`、`module_cache_readback`、`modules_213`、`operators`、`when`、`when_import`、`when_overloads`、`when_arity`、`with_arguments`、`with_defaults`、`with_overloads`、`rest_params`、`rulesets`、`rules_angle_args`、`namespace_rules`、`feat/consistency/operator_overloads`；
  - 身份到达建图器（D-1220-72）四条计划必须绿并在 §4.2 点名：`feat/compile/when`（`when.when.user_predicate_has_field`、`…_has_field_false`）与 `feat/compile/static_expansion`（`static_call_generic.fvm`、`static_accumulate`）；
  - 门槛：整个 `feat` fast 层（与基线同口径）。
- 判据：快照**无差异**；0 新红、0 崩溃、0 超时；已知红保持原编号（计划页基线读数口径）。

### 4.2 计数/探针（类型检查侧新增；GIR 桥计数临时）
| 读数 | 期望（②-1） |
|---|---|
| `typecheck.candidates.generic.from_declaration` | 泛型计划上 > 0，且覆盖 imported/builtin/own 各类（按计划） |
| `typecheck.candidates.generic.from_gir`（name 路） | **0**（模板候选不再读 GIR 模板）；operator 路模板读单列、非 0（T3 在飞，明列） |
| `gir.templates.unbridged` | 0 |
| `gir.templates.bridged_reads` | 与基线读取次数同口径（允许因路径统一略增/略减，差异逐项解释）；②-5 删除 |
| `typecheck.instance.request` / `.clone` / `.cache_hit` | `.clone == 不同（模板,键）请求数`；`.cache_hit` 在重复实参计划 > 0；无泛型实例的计划全为 0 |
| 无请求不克隆 | 含泛型声明但未调用的计划：该模板 `clone == 0`；只克隆实际被请求实例（Q2 条件①） |
| 同键一次 | 同（模板,键）多调用点/多模块调用：副本 1 个、`.clone == 1`、后续 `.cache_hit`（Q2 条件②③） |
| 键一致 | 同一次构建：实例表键与 GIR 清单 `InstanceRow.key` 逐条相等；清单键与 ②-1 前构建**字节相同**（两次不同工作目录/进程构建键集合相同，验证无指针/构建顺序） |
| 候选去重 | 名字行与新源对同一泛型声明：`sameCandidate` 去重后每个声明恰 1 个候选（计数比对） |
| 模板映射 | 顶层每个 `Template` 有对应 GIR `GenericTemplate`/桥项；嵌套模板桥项数 = 嵌套注册数；`Template` 字段与 GIR 注册时计算值一致（不一致计数，期望 0） |
| `gir.instances.table_reads` / D-1220-72 四条计划 | 实例体读点的记录读取经 `InstanceTable` 访问器 > 0；非实例体读点仍走树、计数不变；四条身份计划探针绿 |

### 4.3 结构/卫生/构建
- 1 次 Release；构建日志按既有读法；`out` 工作树 `porcelain 0`（构建后无未跟踪/改动产物）。
- AST 检查：无解析改动，AST 结果与基线同（按 274 口径 0 stale；基线用 387e 的 AST 集合，其中含 prl 新增的 1 行 hash，不属本票）。
- guards 清洁、trace 清洁（同既有口径）。
- 新诊断 0：affected 计划 stderr 诊断与基线一致。
- `git diff --numstat`：只列预期文件，无 core 改动（`module.h`/`entity_internal.h`/`module.cpp`/`definitions.cpp` 不动；若需要动 core，先回裁，不在 ②-1 默认内）。

### 4.4 Q2 条件在 ②-1 的落点（回应原任务）
- 条件① 只克隆被请求实例：读数“无请求不克隆”“请求数=克隆数”。
- 条件② 按（模板,实例键）缓存：`InstanceTable` 主键；旧 `instanceFunctions_` 删除，无双缓存。
- 条件③ 同一实例只克隆一次：同键第二次命中；跨模块由 `find` 先查。
- **不**在 ②-1 实现：由类型检查发起实例（②-2）、失败缓存/调用链/诊断（②-3）、GIR 改读表类型/清单改声明侧（②-5）；**②-1 做**：建图器经 `InstanceTable` 访问器读实例记录（Shape A，D-1220-72 四条计划探针绿）。
- **不在 ②-1 完成**：副本记录的搬迁/重新发布（②-1 不搬：记录留在 `tree.typed()` 副本 id；②-3/②-5 决定是否迁 overlay/发布；见 §5 待裁点 6）。

---

## 5. 待裁点（问题 + 默认 + 原因）

| # | 问题 | 默认 | 理由/备选 |
|---|---|---|---|
| 1 | `Template` 建在哪、谁持有、头文件放哪？ | **名字阶段建，`ModuleNames`/程序 `TemplateStore` 持有；公开头 `camel/compile/template.h`；core 不透明载荷** | 名字阶段先于 typecheck，候选/行/导出/GIR 都能用同一对象；只在 GIR 注册时建会让 typecheck 侧无模板可读（违 Q3）。备选“放 `typecheck/generics.h`”会把名字层/GIR 拉进 typecheck 依赖，不取。 |
| 2 | ②-1 载荷切换是否含**泛型算子模板**（`group#k`）？ | **含**（所有导出泛型模板同一载荷类型） | 否则载荷出现两种 pointee，core 标记无法区分，读写双方都要分叉；算子**候选**路径仍归 T3/②-4，不属此问。 |
| 3 | 候选源 ②-1 是否连**普通导入 Camel 函数/原生/算子**一起切出 GIR？ | **否，只切泛型函数**；其余经组合归现有适配器/T3，计数、明列 | Q3 明写“至少泛型函数；原语/算子仍按 T3”；普通函数候选要从行声明+`funcNode`+退出型重建，属 T2/T3 候选契约，超出 ②-1；若 Lead 要，需另裁并加票。 |
| 4 | `InstanceTable` 放哪？ | **`ProgramState` 暂持 `unique_ptr<typecheck::GenericsState>`（含 `InstanceTable` + 模板按节点查）**，型归 typecheck；②-5 随声明侧程序表迁走 | 不能给 kernel `Context` 加字段（内核不为一个库加字段）；静态全局不可。 |
| 5 | ②-1 是否**替换** `TypeChecker::instanceFunctions_` 并**共用**清单键编码器？ | **是**：删旧缓存、表接管；`encodeInstanceKey` 同供清单/实例表；清单键字节不变 | 避免两份副本缓存与两套键；`instanceKeyOf` 已正确，搬成共享函数风险小。 |
| 6 | 副本记录的读取路径（Q2=A 的“记录”）②-1 怎么定？ | **Shape A（Lead 裁）**：②-1 不搬记录——按实际在 `tree.typed()` 副本 id（步 0 探针证）；`InstanceRecord` 给 `body/tree/id` + 访问器；3 个实例入口由表取记录设“当前实例”，3 个读口经表访问器读；非实例体照旧；D-1220-72 四条计划探针绿；迁 overlay/发布归 ②-3/②-5（只换访问器、调用点不动） | 旧表述“留 overlay”与代码不符（探针证）；计划页 L66 同改。B 方案（②-1 就搬 overlay）再 +150–350 行、const_eval/静态路径风险，不值当；“可留”是许可不是必须。 |
| 7 | 键的模块字段用 `Context::moduleIdentity`（构建主机路径）还是机器无关身份？ | **沿用现有清单口径**（`identityOfModule`/`moduleIdentity`；builtin `@builtin/<name>`） | ②-1 不改缓存/模块身份语义；跨机器缓存可移植性是更大的缓存/模块身份决定，不属 ②-1（计划页风险 5 的“无指针/顺序”已满足）。若决策者要求机器无关，需另裁。 |

> 以上各有“问题+默认+备选”；未裁前按默认写票与验收，裁后只改对应步，不影响步 1 的两处写入点与步 3 的键字段。

---

## 6. 风险与估算

| # | 风险 | 缓解/读法 |
|---|---|---|
| R1 | 载荷切换漏改读点或桥接错：`Template` 当 `GenericTemplate` 用会崩/错 | 读点清单固定（§2-G1/G2 行号）；统一桥函数，逐点清零；编译期类型 + `gir.templates.unbridged==0` + 全套泛型/模块计划快照 |
| R2 | 过渡期双真相：GIR `tmpl->instances`/`genericInstances_` 与类型检查 `InstanceTable` 各存一份实例/字段 | ②-1 表只接**副本缓存/记录**（替代 `instanceFunctions_`），不接管选择/图；GIR 实例缓存不动；键/字段一致性读数；②-2 翻选择、②-5 删 GIR 侧。明列“未删净”，不宣称双真相已消（计划页风险 3 保持） |
| R3 | `Template` 配对（DECL↔FUNC、序号）与 GIR 注册不一致，模板身份/键漂移 | 同一扫描规则/工厂；`overload`/`qualifiedName`/`funcType` 一致性计数；配对失败不诊断但计数；验收对顶层全部模板比 |
| R4 | 键规范化改变副本命中集/数量 | 现存指针键只在单次构建内有效；新键同（模板,实参）跨入口/跨模块复用；比 `.clone`/`.cache_hit` 与快照；若出现行为差异，按 Q2 目的归因并记录，不掩 |
| R5 | 克隆元数据不变量随时间/新元数据漂移（clone 由别人维护） | ②-1 核对项列明所依赖元数据；后续若给节点加元数据需同步 clone（测试/评审项）；不因 ②-1 改 clone |
| R6 | 副本记录读取路径（D-1220-96 ②、Lead Shape A）：建图器必须经 `InstanceTable`/`InstanceRecord` 访问器读；②-1 访问器读实际所在的 `tree.typed()` 副本 id；非实例体仍直读树 | ②-1 记录给 `body/tree/id` + 访问器；3 个实例入口设“当前实例”；**验收=经表访问器读 + D-1220-72 四条计划探针绿**；迁 overlay/发布归 ②-3/②-5（只换访问器） |
| R7 | T3 并行：候选接口/`ResolveEnv`/算子路径改动冲突 | 只加 `templateDecl` 与 `ResolveEnv` 模板查询；不改编排/算子；组合而非重构；与 T3 对表合 |
| R8 | 表/记录的模块/树寿命（模块卸载而程序存活） | 现状模块前端/树随 Context 存活（`module_source.cpp:77–96`）；`ProgramState` 与程序同寿；验收做跨模块用例；若存在卸载路径，②-2 起把记录改弱引用/键查找 |
| R9 | 规则/事实模板被误切（若某规则侧名字进了导出载荷） | 核对导出写入点只有两处；若有规则侧 `Template` 载荷落入，桥仍可读但**不切**其规则表/候选；明列归 ④-2；读点 grep 确认 |
| R10 | 嵌套泛型模板的 `Template` 字段不全（`outerBindings`/限定名） | ②-1 仅在注册时建最小字段；不用于导出/候选；②-2 需时补；一致性计数监控 |

**估算**：②-1 仍为 1 票、1 次 Release。代码量粗估 900–1400 行（新头/候选源/表约 400–600，改点约 400–600，Shape A 的上下文/访问器/探针另约 100–200；Lead 成交），跨约 12–16 个文件；core 预计 0 改。若实施中发现步 3 的表接线超出 1 票预算，**优先保步 1+2 与键编码（表接口+记录骨架），把“表接管副本缓存”的切换留到 ②-2**（届时 ②-2 已自带实例请求，切换更自然）；但 `typedInstanceKey` 指针键必须在 ②-1 换掉，不能把指针键带进 ②-2。② 票数不变（≤6）；②-5 多一项“拆桥 + 清单改读表”。

---

## 附：计划页需改处（给 Lead 回执；本页未改计划页）

1. **§2.2 第 67 行**：整条前提作废。改为：“`Tree::clone` 已克隆整棵子树（`gct/tree.cpp:786–1024`, `:971–973`）；`TypedBodySource`/`TypeChecker::instanceFunction` 已在尖上（`f7c46e2908`；`typed_tree.h:196–208`、`tree.h:502–503`、`type_checker.cpp:1433–1466`），GIR 已用（`builder_generics.cpp:3148–3181`）。②-1 改为核对克隆/声明模块上下文，并把副本缓存收口到声明侧 `InstanceKey`/`InstanceTable`；不再补子树克隆/上下文切换。”
2. **§4 表 ②-1 行（第 108 行）**：“实例形状/模板描述/绑定基础：…旁表记录、绑定数据结构…”改为：“模板描述 `Template`/载荷切换、声明候选源、规范实例键、`InstanceTable` 接管副本缓存与记录；核对克隆/模块上下文（已有）；**无行为切换**”。验收“先证明表/克隆接口”改为“证明表/键与既有克隆路径收口（克隆计数/键一致）”。
3. **§4 表 ②-2 行（第 109 行）**：“同一（模板,键）只克隆一次、只造一次实例”保留，但注明键/表/克隆已在 ②-1 到位；②-2 新增的是类型检查侧发起请求、结构化实参/请求者、同键复用。
4. **§4 表 ②-3 行（第 110 行）**：“按声明模块上下文检查每个实例体”改为“声明模块检查器已在；②-3 补诊断/失败缓存/报告点与已检退出型/旁表发布”。
5. **§2.2 第 68 行**：引证从 `module_source.cpp:398–404` 改为“写入 `builder_modules.cpp:1687–1697`、`builder_operators.cpp:1037–1050`；core 只认标记（`module_source.cpp:398–404`、`definitions.cpp:448`）”。
6. **§2.2 第 69 行**：“`appendTemplate`/`appendGraph` 依赖 GIR…”改为“泛型函数候选 ②-1 迁到声明侧 `DeclarationCandidates`；普通图/原生/算子候选经组合留现有适配器/T3（计数、明列）；`appendTemplate` 的 name 路关闭、operator 路归 T3”。
7. **§7 风险 4（第 199 行）**：“实例树/模块上下文/缓存键”中实例树/模块上下文已在；风险改为“键/表归属、副本记录的读取路径（实际在 `tree.typed()` 副本 id，②-1 不搬；建图器经 InstanceTable 访问器读）”须在 ②-1 对齐，否则 ②-3/②-5 返工。
8. **§2.2 第 66 行**：补一句“②-1 副本记录按实际在 `tree.typed()` 的副本 id（步 0 探针证），不搬位置；建图器经 `InstanceTable` 访问器读（D-1220-96 ②）；迁 overlay/发布归 ②-3/②-5”。