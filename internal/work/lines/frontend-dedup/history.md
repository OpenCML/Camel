
## 2026-12-23T17:17+08:00 关卡 C-1216-484（7779deddd8）：规则侧带 with 的捕获由检查器在声明处报（报点仍一处）；两例各 0x03000213；AST +2；105ab 合 7779deddd8

## 2026-12-23T17:17+08:00 关卡 C-1216-321（30264cead9）：建图器旧捕获报点/审计表删净，捕获诊断只在检查器报；保留形式入清单页各有后续卡（C-483/C-484/C-488）；整层逐名不变；105aa 合 30264cead9

## 2026-12-23T19:41+08:00 关卡 C-1216-488（5e189e0743）：规则右边闭包按规格可用（Constant/Bind 捕获）：rule_rhs_closure.cml 点名 280/0/49、changed 4317/56/2961 本枝 new=0；落 105ae（merge 5e189e0743）

## 2026-12-23T20:43+08:00 关卡 C-1216-481（547d0c26e5）：清单第二版落：62 项（61 函数+1 lambda），13,889 行，A20/B14/C13/D15；行号按当前尖重算，C-482 泛型路径注明未收口；pin f863e210be

## 2026-12-23T20:49+08:00 关卡 C-1216-483（30264cead9）：基上已成立：C-321 的 30264cead9 已报头带守卫/嵌套模板两种捕获（capture_analysis.cpp:212 唯一报点、builder 只余注释），gir/captures.cpp 两处旧报点已删；capture_forms.head_guarded/nested_template 期望在检查器位置 6:9/5:13；无需另做

## 2026-12-24T01:12+08:00 关卡 C-1216-495（3084d16294）：C-495：pass 声明适用性两处收一处（遍的形状检查记入声明）；8 文件 +130/−48；changed 8379/5230/83/3065 全在 336 表 new=0，点名 pass_not_found 8/8、pass_call 5/5、pass_as_value 14/14、graph_pass_function 5/5；落 1223-3

## 2026-12-24T01:12+08:00 关卡 C-1216-507（3084d16294）：C-507：uses 从句打印五处同形收一处；4 文件 +38/−35；changed 5978/3667/43/2268 全在 336 表 new=0；点名慢层 2/2（44.46s、6.75s）；落 1223-3

## 2026-12-24T02:14+08:00 关卡 C-1216-490（e66f397ad1）：落 1223-2 e66f397ad1；规则左/右/条件按语法树标记认（后缀认路删）；用户同名函数不受影响；按 done 关

## 2026-12-24T02:41+08:00 关卡 C-1216-510（cdb6176d5f）：落 1224-3 落点 08d889480ad9（车道合并 cdb6176d5f，p2=e3eb53e6b8）；gir 的 defaultTypeOf 归零（grep 0）、普通/实例/字面量三段 inferTypeOf 归零（余 staticRound/窄回退在 builder_generics 2 处）；TypeOfNotAValue 只由检查器报一次；新增 typeof.in_instance_reported_once 1 例+计划+AST 行、既有期望改动 0；changed 79 fail 全在 338 表 new=0；guards 0/0；moved +1

## 2026-12-24T05:45+08:00 树例归 C-512 静循环 typeof 缺陷（D-1224-30）；撤 C-552
- 树例 = `modules.ckpt/type_directed_map_unzip_and_ordered_fold`（fast 层；339/340 红表均无 ckpt 行）。lane-frontend-typing 在枝 `6c5e908d69` 上报 `error[InternalDiag::UnknownInternalError]: the typeof(first_leaf(r, s)) has no type: the checker recorded neither a type nor a refusal for it.`（tree.cml:81:39）。
- 决策者 D-1224-30：`walkStaticFor/walkStaticLoop` 只走 `kAnyRound`、i 没值 → 体里 typeof 操作数定不下型、无 tags 绑定 → builder `reportMissingType` 报 "recorded neither a type nor a refusal" 内部错误；**已点名 lane-fmt 在 C-525 里验证并修**（操作数是元组、位置数已知时逐位置走、i 绑该轮编译期值；算不出个数才 kAnyRound）。故树例归 C-512/C-525，不归 C-515；**撤 C-552**（刚开的 A/B 方案卡）。lane-frontend-typing 交回把 tree 例列为未完成红项并注明归 C-525。

## 2026-12-24T05:47+08:00 C-515 树例归因（基绿枝红）与定法
- lane-frontend-typing 报：基 `1aa2cd416c` 的 tree 例 `modules.ckpt/type_directed_map_unzip_and_ordered_fold` 绿（run `20261224_052632_6720_5agv`，1/1 pass）；枝 `6c5e908d69` 红（`UnknownInternalError: the typeof(first_leaf(r, s)) has no type: the checker recorded neither a type nor a refusal for it`，tree.cml:81:39）。基靠 `PendingGeneric`→builder `inferTypeOf(first_leaf)` 建体得到型；C-515 删该回退后 checker 侧 `first_leaf` 实例体推不出结果型（`r.[first_field::<S>()]` 两实参 `?`、`InstanceRecord::resultType` null）→ reportMissingType；点 1 只让 fit 由 NoMatch 变 pending，回退点 1 仍 NoMatching。
- 定法：① 留 builder 旧推回退 —— 不取（卡面 done 是 `resolvePlaceholder` 回退 0、旧路不再有）；③ 在 C-515 枝把 first_leaf checker 推型补出来 —— 太大不动；取 **② 等 C-525 静循环 typeof 修（C-512 单枝）落地/拿到 pin，C-515 换底到它上面重跑**：绿且回退 0 → 按“落在 C-525 单枝之上”交回；仍红 → 报最小诊断上通道问决策者。待 `ad53593185`（含 C-512 不含 C-515）读数辨 C-512 vs C-515 归因。**C-552 已撤**（树例归 C-512/C-525 静循环 typeof 缺陷，D-1224-30）。

## 2026-12-24T06:22+08:00 C-525 单枝（C-512 内部错）交回，进 1224-12
lane-fmt 交回 `lane/C-1216-525-static-loop-typeof` @ **`892c3c4dcb`**（基 `4b72edcc0f1d`，未换底；1 文件 `src/compile/src/typecheck/type_checker.cpp` +198/−21；无测试/计划/期望/AST 改动，探针删、未入提交，树干净）：checker 从同一 GCT 静态访问/轮次读类型（SACC 静态键 + `walkStaticFor/walkStaticLoop` 逐位，`kAnyRound` 仅计数未知时）。**读数**：`ts.[i]` 探针修前红 `20261224_055100_22076_jxge`、修后绿 `20261224_055253_4356_bmcv`（`indices_typeof` 1/1）；ckpt 基 `20261224_054247_32672_fosu` 1/1、pin `20261224_060000_42368_ondm` 1/1；changed `20261224_060105_57632_r3a5`（`-NoBuild`，基 4b72）total 5151/pass 3249/fail 18/skip 1884，**18 红全在 340 表、new=0**（`compile.literal_context/context.loop_state.fvm`、`transforms` 15 条、`consistency.entry/entry.error_json.fvm`、`trans.cpp/narrow_argmax`）；guards 0 above/0 over/0 unreadable；AST exit 0；traces 1 commit 0 with traces。规则 29 无；30 一处语义（checker 与 builder 同一 GCT，无第二套登记；旧回退留给 C-515 删）。`static for` 精确探针（`let ts=(1,'a'); static for i in indices ts do { let x: typeof ts.[i]=ts.[i] }`）在 pin 上绿：`20261224_062306_28808_7tbf` 1/1 pass、0 red（`-NoBuild`，探针已删）；**C-525 主枝（tags + 正式回归用例）随后单独交回**。C-512 内部错由 `ts.[i]` 探针坐实；ckpt 树例红归 C-515。

## 2026-12-24T06:32+08:00 C-515 树例在 C-525 单枝上仍红：归 C-525 主枝（默认，已报决策者）
lane-frontend-typing：C-515 枝 `a23de7c1bb`（父 `892c3c4dcb`）7 entries：6 pass、`type_directed_map_unzip_and_ordered_fold` fail（`the typeof(first_leaf(r,s)) has no type`，`tree.cml:81:39`）。最小诊断：红在静态循环**头**操作数 `typeof(first_leaf(r,s))`（`static for j,_ in fields typeof(...)`），不是 body、不是 indices/SACC 格；触发组合是 `tree_unzip` **隐式泛型实参推断**（显式写实参 exit 0、只 R 或只 S 为类型参数也 exit 0）；`builder_generics.cpp:4285-4317` 无记录 fallback=None → reportMissingType；C-515 删 builder 回退才暴露。C-515 停 `a23de7c1bb` 不交。**默认（已报决策者）**：并入 **C-525 主枝**（lane-fmt）修这一格 + 加树例正式回归；C-515 等主枝 pin 再换底验“树绿 + `resolvePlaceholder` 回退 0”。边界：06:26:46 之后落在 543 二进制（`235fe1308c`，不含 C-515/C-525、旧 builder 回退还在）上的探针不作 `a23de` 证据，权威读数按 06:22 run 的 7 entries。

## 2026-12-24T07:05+08:00 D-1224-42：树例根因更正、D-1224-38 ① 作废、键修复归 C-515；C-525 主枝交回（ad871bacac；进 1224-13）
lane-fmt 在干净 `a23de` 上复现并更正：树例红**不是** head typeof 记录路径——`first_leaf` 实例 `resultType=null`，因 `r.[first_field::<S>()]` 的键未定型（`staticAccessKeyText` 只认 DATA 字面量/DREF 常量，纯函数调用键没读）→ 递归调用 `first_leaf(r.[…], s.[…])` 实参无型 → resolution `NoMatching, selected=-1` → 结果空；R3_concrete、E2_explicit、K_callkey、O_key_concrete 在 a23de 上全 exit 1 `typeof(...) has no type`（lane-frontend-typing 探针表里这些“绿”行不复现，只有 ckpt 红是真的）。主枝 `ad871` 只有 C-512、没有 892c 的 `walkStaticAccess`/`Binding::constant`。**决策者 D-1224-42**：D-1224-38 ① 作废；C-525 主枝只交 tags+正式树回归（进 1224-13）；键的修复归 C-515（lane-frontend-typing 交回），且修法改形——检查器取静态键走 `src/compile/src/const_eval.h` 同一求值器（`evalStaticAccess`，在当前实例类型实参绑定下求值），删 `staticAccessKeyText` 的按形状识别，不在其中加“调用键”种类；求不出常量时检查器报与构图端同一条 `StaticAccessNotConstant` 一次，不留空由下游报 `has no type`；若求值器检查阶段用不了先报缺什么与行号。用例：字面量/常量名/纯函数调用/嵌套 fold × 隐式/显式成对 + 一条负例，尽量一个文件。不依赖 tags 就不等主枝。
**C-525 主枝交回**：`lane/C-1216-525-field-tags-registration` @ **`ad871bacacffe72493d13f9a40905ec5e4787357`**（基 `f6c21ee293`，1 笔，5 文件 +372/−70：typed_tree.h、builder_generics.cpp、builder_static.cpp、新 field_tags.h、type_checker.cpp；干净、未 push）。changed run `20261224_062524_33964_fqnz`：total 5151/pass 3249/fail 18/skip 1884（build 6、未选后端 1878）；18 红全在 340 表 new=0、无新红/新崩；`feat.compile.tags`/`static_expansion`/`static_field_tags` 三目标 plan 91 entries 无红；正式树回归 `modules.ckpt/type_directed_map_unzip_and_ordered_fold`（未改期望）run `20261224_070626_56288_50p4` 1/1 PASS；guards 0/0/0/0；AST exit 0；doc-links exit 0；commit traces report-only（1962/47 既有基线）。规则 29：无期望/说明/计划/AST 改动（只 5 个 src 文件）。规则 30：旧路删净——`StaticTags` 从 `TypedNode::TypeOfFallback`、checker 的 `tagsBindings_` 计数/绑定与 builder_generics 的 StaticTags 分支移除；结构 tags 类型只在 `field_tags.h` 一处生成（checker/GIR 共用），值登记只走 `recordFieldTags`。`inferTypeOf` 仍留（`resolvePlaceholder` pending/noMatching 分支）——C-515 未进 integration，按 D-1224-33 现在不删，C-515 后落地者删。`lane/C-1216-525-tree-debug`（a23de 基，`90d0684fb2`）留作物证、不推不删。**进 1224-13**（C-542 补回、C-538、C-540、C-517 同批）。lane-fmt 答：**树例绿不依赖主枝 ad871 的 tags** → C-515 不等主枝；C-515 后落地，按 C-525 卡 done 由它删 `inferTypeOf`（`resolvePlaceholder` pending/noMatching 分支）。lane-fmt 交回后空出（C-481 下一步等决策者派）。

## 2026-12-24T09:15+08:00 C-1216-515 / C-1216-554 卡面过程移入 history（D-1224-62）
C-1216-515：D-1224-45——resolvePlaceholder 的窄回退只留一种情形：静态键要靠调用、算子或序列才算得出时检查器不记类型、不报错、不猜，注明等 C-1216-554 删，其余情形删净；inferTypeOf 归零移到 C-1216-554。
C-1216-554：D-1224-45——先出一页接口与移动清单给决策者看过再写码；诊断归属与文字不变（折叠失败 FoldCall*、其余 StaticAccessNotConstant，一处只报一次），既有 fold_calls 期望一条不动。

C-1216-515（续）：非静态轮 GIR 不再靠 inferTypeOf 的 scratch 报；该要求随卡面收短移此。


## 2026-12-24T11:36+08:00 C-515 落 1224-17（pin `dbaa9ddfb2`；落 `b4f58db449e4`）
lane-frontend-typing 交回 `lane/C-1216-515-checker-operand-record` @ **`dbaa9ddfb2`**（基 `26a801a2d8`；6 笔、15 文件 +737/−86）。checker 报 operand `NoMatchingFunction` 并记（唯一出口 `reportNoMatchingFunction`，`report.cpp:12`；builder 见 `ReportedNoMatching` 即停）；pending 泛型结果型在实例化时定并记（`type_checker.cpp:2167-2173`）；静态 key `StaticKeyNeedsEvaluation` 只在 builder `builder_generics.cpp:4309-4318` 调 `inferTypeOf`（定义 4076、唯一调用 4314）；`StaticTags`/`tagsBindings_`/`PendingGeneric` 在 `src/compile` 0 命中；删 resolvePlaceholder 两处窄回退。目标 10/10（r6/r9 同）；r9 changed run `20261224_102846_57360_v7du`：8358=5231/54/3072，54 红全在 341/342/343 表内、new=0；AST `ast_hashes.txt` 6255 行 +2（sha256 `81a14b4b…`）、`frontend.ast_record_changed` PASS；guards 0、diagnostics-ownership 47、doc-links 60、traces 6/6/0。规则 29：只新增 3 条计划（`typeof.static_key_forms`/_graph/_not_constant）+2 个 .cml，无旧期望改动、无放宽。规则 30：三件事各一处化、旧路 0 命中（见上）。**落**：`a6b8a24d02`（p1=`859aef535a`、p2=`aa3ea1caf090`）→ `b4f58db449e4`（regen）。

## 2026-12-24T11:36+08:00 C-512 收尾判被 C-515 覆盖、不再单独合
`lane/C-1216-512-tags-comment-verify` @ `0822689889` 只改 `src/compile/src/gir/builder_generics.cpp` 一处（resolveTypeNode 的 typeof 注释删掉字段 `tags` 回退）；该段落已在 C-515 `dbaa9ddfb2` 重写为 “The old inference remains for one case: an operand whose…”（无 tags 回退句），无第二 hunk → 覆盖，不从 1224-17 合、不再入批；枝留本地不用。

## 2026-12-24T13:15+08:00 关卡 C-1216-515（dbaa9ddfb2）：落 1224-17（落点 b4f58db449e4）：checker 报 operand NoMatchingFunction 并记、pending 泛型结果型在实例化时定并记、resolvePlaceholder 回退只剩一种（静态键要靠调用/算子/序列，等 C-554 删）；旧路/重复诊断 0、树例绿；inferTypeOf 归零移 C-1216-554

## 2026-12-24T13:15+08:00 关卡 C-1216-512（dbaa9ddfb2）：被 C-515 dbaa9ddfb2 覆盖、不再单独合：收尾枝 0822689889 只改 builder_generics.cpp 的 typeof 注释（删字段 tags 回退），该段已在 C-515 重写（无第二 hunk）；枝留本地不用

## 2026-12-24T13:16+08:00 关卡 C-1216-525（a296056faf）：落（合并 a296056faf，p2 97ee3f7137；pin ad871bacac 已随枝合并）：字段标签事实一处登记（新 field_tags.h）、检查器与 GIR 共用结构类型函数；feat.compile.tags/static_expansion/static_field_tags 绿；changed run 20261224_062524_33964_fqnz 18 红全在 340 表 new=0；inferTypeOf 归零移 C-1216-554

## 2026-12-24T13:36+08:00 C-1216-554 接口与移动清单页（待决策者过目；D-1224-92）
lane-fmt 交出页（`D:\Temp\close-audit-1224-90\C-554-interface-move.md`，未入库：internal 文件数到顶 300，页留宿主路径；P7a 等行内同法）；本轮不写实现、未提交源码。要点：`ConstEvalScope` + `type_bindings_t` 新公开面、四个 `Eval*Resolver/Invoker` 删、三回调移 `const_eval_call`/`const_eval_kernel`/`const_eval_sequence`、选函数只读检查器 `resolveSite`→`resolveOverload` 记录（`TypedNode::selected`+`ResolutionRecord`）、键值由检查器 `walkStaticAccess` 求并写记录、builder 只读、删 `inferTypeOf`/`resolvePlaceholder` 回退与 `staticAccessKeyText`、`typedInstanceFunction` 取体一并移。**顺序：C-482 先合、C-554 换底其后**（重叠文件 `builder.h`、`builder_generics.cpp`、`typed_tree.h`，函数段不同）；C-482 交回须含**泛型选路也读记录/删旧路**（`chooseGenericOverload`/`resolveGenericCall` 现仍在）与取体入口。两点待决策者裁：①顺序（默认 C-482 先合）；②`StaticAccessNotConstant` 由检查器一处报（D-1224-42）是否算“诊断归属不变”（默认：条目/文字/位置/一次不变即算，报出阶段按 D-1224-42）。
## 2026-12-24T13:44+08:00 清理两条无归属旧枝（插件提醒）
- `lane/C-1216-512-tags-comment-verify` @ `0822689889`（C-512 已被 C-515 覆盖、枝留本地不用）与 `lane/C-1216-525-tree-debug` @ `5478e04ecc`（C-525 调试枝，C-525 已落 `a296056faf`）两张卡的卡都已关、车道已收尾；记下 sha 后删本地枝。
- 注：internal/ 文件数到 cap 300，本批新加页文件使推送被钩子拒（301）；页移出仓库（留宿主 `D:\Temp\close-audit-1224-90\C-554-interface-move.md`），本批树保持 300。
## 2026-12-24T14:16+08:00 C-554 页入库、决策者两点默认（D-1224-95）
- 页已放进 `internal/work/lines/frontend-dedup/C-1216-554-interface-move.cn.md`（180 行；含 2.3 搬迁函数文件:行、2.4 grep 0 现状、1.3 `ResolutionRecord` 无已检查体字段→取体走 `TypedBodySource`/实例表；`baseline dc57d79c37`，换底等 C-482 pin，C-509 不进 C-554 基）。
- 决策者默认：① C-482 先合、C-554 换底其后（同意）；② `StaticAccessNotConstant` 由检查器一处报、条目/文字/位置/次数不变即算归属不变（同意）。等决策者看过页再写码；期间只读 prep。
- 同时按 D-1224-95 清旧事项目录（core-edges、core-split-arms、core-ssa、core-jit-classb、refactor、cc-anon-repo、graph-exit-optional；后者的未做完活开 **C-1216-591**（language 线：`graph::exit` 可空节点/void 图得 null/调用处解包/参考页与设计页一致）再删）；`uncarded-reds-trans-and-ledger/item.toml` 的 links 里 core-ssa 项去掉（保留 core-editblocks 引用）。
## 2026-12-24T14:42+08:00 C-554 页更新（lane-fmt 只读；194 行）——两个接口点报决策者
- **取体 handle 缺口**：`TypedBodySource::instanceFunction(function, instanceType, bindings, key, constas, enclosingConstas)` 还要 key/constas/enclosingConstas；`Builder::instanceKeyOf` 用 `GenericTemplate` 的 `localDeclaration/localEnclosing`（`builder_types.h:152/157-158`，`builder_generics.cpp:3480-3490`），而 C-482 `ResolutionRecord.selectedTemplate` 是 `compile::Template*`、无后两项 → 只给 `TypedBodySource`/实例表不够，C-554 仍得回 Builder 算 key（第四个回调）。**默认加进 C-482 交回核项**：记录带“已检查体 handle”（function 节点、instanceType、bindings、key、constas/enclosingConstas）或 checker `checkedBodyOf(selected)`（实例键相关行号 `typed_tree.h:305/314`、`type_checker.cpp:8824`）。
- **外层折叠图 prep 不能搬**：内层 `evaluateCallInsideBody` `buildFirst=false`（`:2835`）、外层 `buildFirst=true`（`:1254/:1466`）；外层图 prep：`foldTargetOfFunction` 的 `ensureFunctionBuilt(graph)` `:2200`、`buildFoldInstance` 的 `instantiateGeneric` `:1998`、`foldTargetOfGeneric` 的 `buildFoldInstance` `:1969`，还有 `brokenBodies_`/`diags_`/导入表定位；`fold_calls.once` 的实例 DATA 可观察。**切三段**：`const_eval_call::resolveFoldTarget`（只读记录/已检查体）→ Builder 外层 `prepareFoldGraph`（ensureFunctionBuilt/instantiateGeneric/错误检查）→ `const_eval_call::evaluateFoldTarget`（读体/求值）；**不整段搬** `foldTargetOfFunction`/`buildFoldInstance`/`evaluateCallAtBuildTime`（否则 `fold_calls` 图期望要改，违反“一条不动”）。纯求值可移：`foldNameCallee :1669`、`foldBuiltinOperator :1695`、`foldCheck*`、`foldRunBody`、map closure、算子核。
- Context 来源：检查器有 `module.context()`（`type_checker.cpp:8165` 等处），不必改 `TypeChecker` 构造器；两端各自构造 runtime。
## 2026-12-24T15:33+08:00 C-1216-482 第二刀交回（lane-kernel-tidy；选路读记录）
- 枝/尖 `c06c055bba74`（base `ad53593185`，`origin/integration..HEAD` 5 笔；pin 保持）。最终读数跑在提交前同内容 dirty=10 上：reading commit `df0d13051c`、tree `a13463a9`、patch `a76416455336`；读后提交、pin=tip、未再重跑。341=6215 系 41 笔不属本基。
- -Changed Release run `20261224_150128_56588_fu08`：total 10150 / pass 6165 / fail 88 / skip 3897；343 表 baseline_rows=115 known=73 **new=15**（原 43 → 15，修 28：前轮 18 + 本 10）。15 归因：NoMatch/候选 fit 6（`feat.compile.edit_ref_write::ref_colon_failure_try`、`trans.cpp::complex_numbers`、`consistency.comprehension::each.range_rounds_are_walked.fvm`、`modules.bytes::binary_io_decoding_and_atomic_replace`、`modules.graph_function::graph_function.open_wants_a_function`、`tools.facts_compare::facts.arrangeable_fill_access`）、known_fail 消息回归 1（`modules.graph::view_node_count_builds`）、internal 3（`modules.definitions::gradients`、`gradients_expanded`、`modules.debug_observation::debug.stream_observes_as_consumed`）、规则结果类型 1（`modules.rules::rules.accuracy_rejects_naive_softmax`）、ONNX/ORT 4（`feat.modules.onnx_cc_backward::cc_backward_export.ort`、`modules.onnx::export_each_map`、`export_each_map_dynamic`、`export_each_range`；341 红 342/343 绿，环境类）。**开卡 C-1216-599**（defects）挂这 15 条，进 1224-21 前补卡表行；C-482 排 1224-21。
- 规则 29：测试期望零改动（`git diff ad53593185 -- test` 空）。规则 30：旧选路符号 `chooseOperOverload|resolveGroupedCall|fallbackOper`、`selectedSignature` 在 gir 0 命中；`reportCollectedBodies` 仅 builder_generics.cpp:2197/2405；普通调用“声明候选空才取声明模块 own native 规则”只在 overload_resolver.cpp:522-550 一处（无“总加再尾丢”）。
- 守卫：reportCollectedBodies render-only（internal 带 name+参数类型）；同分支收 null record 与 Undecided（builder_generics.cpp:2296-2300、2402-2405）；recorded Selected body 不在 set.graphs/templates → internal（builder_generics.cpp:2353-2365）；unmet 两字段 typed_tree.h:121-122；新增 record `candidateCount`/`candidatesAllNative`（typed_tree.h:103-115）、NoMatch 且候选空/全 native 时 Builder 组路径 fallback（builder_call.cpp:3056-3063）。
- `ast-hashes` exit 0；process-traces exit 1 report-only（历史已发布 finding；4 commits read、0 traces）；树净、probe 删、无 C482DBG。snapshot before=`/home/zjwei/c482-fe-snapshot/before-cut2`（2736 cases、revision `3998340bf5f7d8fba4750d1a9ab875f6c9c0fdb1`、dirty=true），after/compare 未取（槽位紧，不谎报已比）。
- 冲突保留：typed_tree.h（integration `bool noMatching=false;` + `shared_ptr<ResolutionRecord> resolution;` + candidateCount/allNative）；overload_resolver.cpp fitCall 保留 integration 具体参数检查 + askRuleResolver(fit)/!accepted Undecided/No + checkWhen；top helpers 保留 explicitTypeWrittenAt + sameSignatureShape；overload_candidates 新增 declaringModuleNameCandidates；candidate_source.h 加默认虚方法。
- **C-554 待用事实**：泛型选路未迁（`chooseGenericOverload` builder_generics.cpp:1936 / `resolveGenericCall`:2247，C-482 仅 :2337 拿已选模板取体）；取体来源 `TypedBodySource::instanceFunction`（typed_tree.h:351-365）→ `Builder::typedInstanceFunction`（:3649/:3677）→ `TypeChecker::instanceFunction`（type_checker.cpp:8231，impl :2441）；**记录未带已检查体 handle**（`selectedTemplate` 仅 typed_tree.h:130，无 key/constas/enclosingConstas；`Builder::instanceKeyOf` builder_generics.cpp:3480-3490 仍用 localDeclaration/localEnclosing）；折叠 prep 全留 Builder（builder_when.cpp 未改）；选函数入口二：`Builder::visitLinkNode`（builder_call.cpp:726；组路径 resolveSelectedOperatorRule builder_operators.cpp:1217 / resolveUnrecordedGroupedCall:1103）与 `Builder::instantiateForCall`（builder_generics.cpp:2261）。
## 2026-12-24T18:10+08:00 C-1216-482 第二刀交回（lane-kernel-tidy）
- 枝 `lane/C-1216-482-operator-select-delete` @ `fb8fbdbc68`（基 `40f05ed711`，6 笔=5 原笔+f1 fix）；对现尖 `a8af6fe4eb` merge-tree 干净；worktree `debug-assertions` 净。
- changed run `20261224_173621_58112_gicp`（base `f1fc47a3ca`，新选择 138 files→56 plans）：total 10763 / pass 6388 / fail 77 / known 2；对 345 表（115 行）：reds 77、known 76、**new 1** = `modules.graph :: view_node_count_builds`（known_fail 行为改变：旧 exit 0 `view_count_ok`+运行期 `breaks its edge invariants`，新 exit 1 `SemanticDiag::GenericArgumentsMismatch`；case `test/cases/modules/graph_view_node_count.cml:11` 的 `nodes(d)->count()` 缺 `with <pred>`；旧 accepts-any 把 `count(r: Range)` 误绑给 `Node[]`）→ 裁定不恢复旧行为、不改期望，开 **C-1216-613**（test-tidy 线）追用例/期望+规则 29 清单。
- 本轮修 4 新红：3 个 `compile.literal_context` + `native.pyplot_declaration_import`（根因：builder 初始字面量适配误把 initialAdapted 当 anyOperatorCall；OperatorRule 去重须只并跨形态同 URI，加 `candidate.form != kept.form`）；探针 run `20261224_172727_42496_wg0j` exit 0。
- 规则 29：未改任何 test/cases、test/plans、期望/描述。规则 30：checker 生成并挂 ResolutionRecord（`type_checker.cpp:1684-1724`）；builder 读记录（`builder_call.cpp:2105`、`:3075` → `builder_operators.cpp:1243 resolveSelectedOperatorRule`）；旧 `chooseOperatorOverload`/accepts-any 已删，`selectedSignature` 不再被 builder 读；选中 body 缺失走 internal error；unmet 条件两字段记录。C-554 四事实：generic 选择仍旧路（唯一 new 即其 hit）、take-body 仍 `typedInstanceFunction`、record 仍缺 checked-body handle、fold 三阶段未拆。
- checks：ast-hashes 0；doc-links 0；process-traces 1（report-only，3 条在已发布历史文本，guard-count 1948）；traces 0。证据：`D:\Temp\c482-full2.log`、`c482-full2-compare.txt`、`c482-full2-reds-attribution.tsv`、`c482-range-diff2.txt`。
- **交回后进 1224-25**；oversight 已解绑（frontend-dedup 名额 2→1 被拒后 force）。

### 2026-12-24T20:20 C-482（第一段）/C-618 交回；C-619 清单；下一张卡 C-1216-624
- kernel-tidy 交回，枝 `lane/C-1216-482-operator-select-delete` @ `abaab694cb`（合 848→8250；`778a44578a` C-618 在集成上）：
  - `-Changed` run `20261224_200951_49560_ix2d`（base 8250，表 345，`-NoBuild`）：`[NEW] 0 new red(s) against promotion 345, 1 more owned by a standing card`（owned 1 = `transforms :: jvp_of_a_transpose.fvm` → C-622）；`[SUMMARY] total: 6196, pass: 3435, fail: 20, skip: 2741`；`RUN_EXIT=1` 仅由 20 条既有红；`[TREE] clean`，binary sha `b7257258b20a`。
  - 点名：`[PASS] view_node_count_builds`；`[PASS] nullable_argument_not_implicit`；`jvp_of_a_transpose.fvm` 红归 C-622。
  - C-618 改 3 文件：`test/cases/modules/graph_view_node_count.cml` `count()`→`count<func (n: Node) => bool { true }>()`；`test/plans/feat/modules/graph.plan.toml` 条目 desc 改、去 known_fail 5 字段；`test/plans/feat/parse/golden/ast_hashes.txt` `11f6ec77a17e89d2`→`76321188a31c8a32`。依据 D-1224-126 二 / array count 要 with-arg。点名 run `20261224_182912_16728_98h5`（10/1/0/9）。
  - D-124② 15 条：14 条由 `fb8fbdbc68` 修码（6 NoMatch/fit、3 internal、4 ONNX/ORT、1 规则结果类型），1 条 C-618 改期望；无既有期望被放宽。C-482 原 6 笔对 test/ 改动 0。
  - checks：ast-hashes pass、doc-links pass、process-traces report-only（预存 6001；guard-count 1940）、guards exit 0（288 文件/80102 行）；trace walk 11 commits 0 traces。
- 卡关：C-618（--commit 778a44578a）；C-482 不关（选重载删旧仍在，见 C-619）。
- C-619 只读清单 9 项（全文见下）；下一张卡 C-1216-624（序 1）。

#### C-1216-619 只读清单（原文）

日期：2026-12-24（C-1216-618 补 pred 后）
代码基准：`lane/C-1216-482-operator-select-delete` 的 C-618 提交 `778a44578a`（C-482 `fb8fbdbc68` 之上），后合入 `origin/integration` 尖（`ce7d630a93`、`848020515d`、`82501000f8`），最终交回枝尖 `abaab694cb`。集成已含 C-554 的 `const_eval_scope/kernel/sequence`、`[NEW]` 工具、C-616 `4a34b2a0d9` 与 C-622 red 卡；C-554 的 `const_eval_call`、C-482 尚未落。行号按该枝文件；已在 `4b689c2d72`、`5a378e765d` 与 `abaab694cb` 复核过下表九个符号的行号（各次合尖均未移动 `src/`），C-482 与 C-554 落点后仍以符号定位为准。
范围：只列**仍在 gir/ 里做选择/类型推断/绑定或默认补全**、因而可能与检查器答案不一致的函数；普通类型转换、图构建、资源推断不列入。本清单不改代码。

## 清单（按“两边答案不一致”的风险降序）

| 序 | gir 文件:符号（现有行） | 还在推断什么 | 检查器哪条记录应回答 | 风险/已知事实 |
|---|---|---|---|---|
| 1 | `builder_generics.cpp:1937 Builder::chooseGenericOverload`，配合 `:1668 Builder::genericCandidateBinds`；调用点 `builder_call.cpp:2417`；旁路 `builder_generics.cpp:2250 Builder::resolveGenericCall`（→ `instantiateForCall`/`:2416 instantiateForCallBinding`，含失败后 `:2289` 重试） | 泛型名字的普通调用仍自己收集模板、按实参推类型变量、选模板；完全不读该调用点的记录。`resolveGenericCall` 再按选中模板推一遍实例绑定/生成实例；重试时还会回 `preludeOperatorOverloadsOf` 重新集候选。 | `TypedNode::resolution`（`ResolutionRecord`）：`status`、`selected`（`SelectedDecl`：`kind=Template`、`selectedNode/selectedTemplate/selectedSourceSignature`、`signature`）、`bindings`/`typeBindings`；另 `SelectedDecl.signature`。 | **最高**。C-482 只把 operator 选路迁入记录，这一路仍是旧实现；C-482 唯一 new `modules.graph::view_node_count_builds` 正是这条路的 hit（`count(Node[])` 缺 `with`），C-618 只改用例。只要检查器与 builder 对同一组实参推的类型变量/模板不同，两边就直接分叉，且没有“记录 Selected、旧路自选”的对账。 |
| 2 | `builder_operators.cpp:1127 Builder::resolveUnrecordedGroupedCall`；调用点 `builder_call.cpp:3114/3143` | 当记录为 NoMatch/Undecided、或 Selected 的 body 在组里找不到时，builder 仍遍历 `ops->resolvers()`，按自己补的 `with`/默认值/规则条件选一条规则。 | `ResolutionRecord`：`status`、`selected.resolvedOperator`（`group/ruleIndex/uri/ruleEntity`）、`selected.nativeUri`、`candidateCount`/`candidatesAllNative`、`unmetConditions`；`SelectedDecl.signature`。 | **高**。这是 C-482 留下的“编译器自己生成的调用/检查器未覆盖调用”的口子；候选集合取自 builder 的 group，和检查器候选源不是同一构造，规则条件/默认值/`with` 补全也各算一次。误选不会报“记录已选”，只会静默换一条 body。 |
| 3 | `builder_generics.cpp:4218 Builder::inferTypeOf`；`builder_generics.cpp:4359 Builder::resolveTypeNode` 内的 `resolvePlaceholder`（`:4394`） | `typeof` 占位符/静态键在记录不足时，builder 建 scratch 图重新推类型或回退；`inferTypeOf` 会 `createCompileGraph("__typeof__")`、走建图流程再丢图。 | `TypedNode::typeofTypes`（`:315`）、`typeofRoundTypes`（`:320`）、`typeofFallbacks`（`:328`）；类型推断结论由检查器一次写成。 | **高**。两套推法（检查器类型层 vs builder scratch 图）可能给出不同结果；scratch 图还带诊断沉底/回放语义。C-554 已把删 `inferTypeOf`、把 `resolvePlaceholder` 收到记录正路列进接口页（`D:\Temp\close-audit-1224-90\C-554-interface-move.md` §1.5/2.1），本清单不另开重复卡；若 C-554 落点后仍有残余，再按本行列。 |
| 4 | `builder_call.cpp:316 Builder::resolveDependentSignature`、`:377 Builder::resolveDependentCallSignature` | 选中之后，builder 按 `with` 值/实参再算一次 dependent 签名（`substituteTypeValues`），供规则/泛型实例绑定与匹配；调用点含 `builder_generics.cpp:2424`、`builder_call.cpp:2621`、`builder_operators.cpp:1151/1322`。 | `SelectedDecl.signature`、`ResolutionRecord.selected.resolvedOperator.funcType`、`bindings`/`typeBindings`。 | **中高**。不是重新选候选，但同一 dependent 签名由检查器选路时算过、builder 又算一次；`with` 值解析（rule set、`Match`）不同会改变最终形参类型。 |
| 5 | `builder_calls.cpp:1581 Builder::completeWithFor`、`builder_operators.cpp:1438 Builder::withTypesCompletedFor`、`:1409 Builder::completeNormDefaultsForUri` | 选中后补缺的 `with` 实参/普通默认值，再拿补全后的参数去 resolve；记录里没有“补全后的向量”。 | `SelectedDecl.signature`、`ResolutionRecord.unmetConditions`、记录里的 `stage`；默认值仍以声明为准。 | **中**。默认值补全参与“是否匹配”，候选选择在检查器、补全在 builder；“该不该补/补哪条”若不同，最终 body/重载会不一致。C-482 用 `stage`/`unmetConditions` 只解决了报告，未交补全结果。 |
| 6 | `builder_literals.cpp:137 Builder::adaptLiteralOperands`（调用点 `builder_call.cpp:2936/2946/3134`） | operator 字面量操作数的初始/重试适配仍由 builder 再跑一次；builder 根据记录的 `initialAdapted`/`literalRetryAdapted` 决定是否重复。 | `ResolutionRecord.stage`、`initialAdapted`、`literalRetryAdapted`（operator 初始/重试适配标记）。 | **中**。C-482 此次亲眼踩到：builder 初始适配把 `anyOperatorCall` 置 true 时，`int[...] * 0.5` 的拒绝被吞掉；修后仍靠两侧各算一次适配。记录只存标记不存适配后的实参/选择，晚一步还会分叉。 |
| 7 | `builder_generics.cpp:3652 Builder::typedInstanceFunction`、`:3622 Builder::instanceKeyOf`、`:3518 Builder::resolveConstasValueApplications` | 选中模板后，builder 仍用 `GenericTemplate` 的 `localDeclaration/localEnclosing` 算实例 key、查 constas 并取检查器 body；记录只有 `selectedTemplate`（`compile::Template*`）。 | 无完整记录：`SelectedDecl` 只有选中身份/签名；取体应走 `TypeChecker::instanceFunction`（`TypedBodySource`）或新增的 `checkedBodyOf(selected)`；键/constas 需记录或检查器给“已检查体 handle”。 | **中**。不是选模板，但 C-554 的“回调移出 Builder”被这个缺口卡住；两侧若一个按 Builder key 查实例表、一个按检查器 key 取体，会取不到或取错实例。C-554 四事实已记此缺口。 |
| 8 | `builder_operators.cpp:1243 Builder::resolveSelectedOperatorRule` | 规则身份已读记录（`selected.resolvedOperator`/`nativeUri`），但选中后仍由 builder 再 resolve 该规则的签名：dependent 签名、`with` 默认、进入形态的参数都在这里再算一遍。 | `ResolutionRecord.selected.resolvedOperator`（group/ruleIndex/uri/ruleEntity/funcType）、`SelectedDecl.signature`、`unmetConditions`、适配标记。 | **中低**。选择本身已不在这里；残留的是“选中规则的参数读取”，风险集中在 dependent 签名/默认值/进入形态与第 4、5 行同源，可随第 4/5 行一起收，不必单开卡。 |
| 9 | `builder_static.cpp:1224 Builder::staticLoopSequenceOf`、`:1230 Builder::staticLoopIntSequenceOf` | 名字仍在 gir，但实现已委托 `const_eval::staticLoopSequenceOf/staticLoopIntSequenceOf`（C-554 的 `const_eval_sequence`）；`SequenceReadScope` 只读记录/常量。 | `Binding::constant`/constas、`LoopStateFact`、`ResolutionRecord`（C-554 后 const_eval 的统一读法）。 | **低**。不是第二套推断；C-554 已移实现，gir 只剩薄包装。列出以说明“gir 仍有同名函数≠还在两边各算”。 |

## 排序理由（为什么 1 比 2/3 先）

1. **第 1 行是唯一已有现成 hit 的整条旧选路**：`view_node_count_builds` 的 `count` 选模板/实例绑定由 `chooseGenericOverload` 决定；C-482 删 operator accepts-any 后它暴露，说明这条老路与检查器不是同一答案。C-554 的接口页也把“泛型选路读记录”列为 C-482 交回后的待用事实，正好接下一张。
2. 第 2 行是“记录不答时 builder 重选”，属于 C-482 有意保留的 fallback；它不会与“记录已选”抢，但候选源不同，是下一类最可能静默分叉的地方。
3. 第 3 行是高风险的 scratch 推断，但 C-554 已经立项要删 `inferTypeOf`，不宜重复开卡；第 4–6 行是选中后的参数读取，等第 1/2 行的选路收口后再一起收，收益更高。
4. 第 7 行是取体/实例键的记录缺口（C-554 另一个前提），不是“选重载”；第 8 行身份已读记录，仅余参数读取；第 9 行 C-554 已移实现，只剩包装。

## 建议下一张删旧卡

**建议下一张：泛型调用选路读检查器记录（frontend-dedup 线）**
- 目标：`builder_call.cpp:2417` 的普通泛型调用不再调 `chooseGenericOverload`/`genericCandidateBinds`；从该调用点的 `ResolutionRecord`（`status`、`selected.kind=Template`、`selectedTemplate/selectedSourceSignature/selectedNode`、`bindings/typeBindings`、`signature`）读模板与绑定，直接进已有的取体/实例路径（`instantiateForCallBinding`/`typedInstanceFunction`），删旧模板候选循环；`resolveGenericCall` 只保留“按记录选中的模板建实例/取体”，不再自己选模板；失败重试若还要留，必须有记录依据，不能回 `preludeOperatorOverloadsOf` 重集候选。
- 判定：`modules.graph::view_node_count_builds` 仍绿；`compile.fold_calls`/`compile.static_expansion`/`feat.modules` 相关泛型用例与 `C-482` 已绿探针不回归；`git grep chooseGenericOverload/genericCandidateBinds` 在 gir 归零；新增/改变的诊断文字逐条对快照；规则 29 无期望改动（若有，逐条列）。
- 前置/边界：C-482 落点后换底；不碰 operator 选路与 `ResolutionRecord` 形状（需要新增字段时先报，不自行扩）；取体 handle 缺口继续按 C-554 事实处理，不把 `buildFirst`/图 prep 搬进 const_eval。
- 下一张（第二优先）：`resolveUnrecordedGroupedCall` 的 fallback 收口（让检查器覆盖编译器生成的调用，或记录给规则身份），之后与 C-554 一起收第 4–6 行的参数读取。
- 不重复开卡：第 3 行 `inferTypeOf`/`resolvePlaceholder` 与第 7 行取体 handle 已记在 C-554 接口/事实中。

## 2026-12-24T20:23+08:00 关卡 C-1216-619（81daef766b）：只读清单 9 项已入 frontend-dedup/history（原文）；风险序：1 chooseGenericOverload/genericCandidateBinds、2 resolveUnrecordedGroupedCall、3 inferTypeOf（C-554 已包）；下一张卡 C-1216-624。

### 2026-12-24T20:46 C-619 关、C-624 开工（kernel-tidy）
- C-619 只读清单已入 history，卡已关（`--commit 81daef766b`）。
- C-624（kernel-tidy）本地提交 `65b820190a`（`refactor: read generic call overloads from the resolution record`；4 文件 +171/−456）：`builder_call.cpp#visitLinkNode` 泛型分支读 `ResolutionRecord`；删 `chooseGenericOverload`/`reportCollectedBodies`/`instantiateForCall`/`preludeOperatorOverloadsOf` 重试；`genericCandidateBinds` 只留 operator 回退一处；`overload_resolver.cpp` 泛型歧义文字改 `name: signature — when …`。待读数（排 348 后，换底到 `2e7bc2560a`；8 笔超限先整理）。

## 2026-12-24T21:19+08:00 关卡 C-1216-482（895a389ec8）：1224-26 批落 177ab30b5a（21:15，build 344.5s，skipped 0）；6 条批之一，读数为 [NEW] 0

### 2026-12-24T21:18 1224-26 批落 177ab30b5a（21:17:05）
- 批：482→895a389ec88c、606→412b4f1ca5a7、600→ed98007abc0b、564→3a9f2bfc14bf、611→078a7c015e46、565→9418b107b240；6/6 merged、skipped 0、build 344.5 s、pushed yes；到达时尖从 09e8616000 移至 707bbe4b9b3d（11 commit 无 build 输入、重 merg 不重编）；host regen 5 文件 current；guards 全过；moved-entries 9178→8986（119 added/334 removed，C-606 去后辍）。C-482/C-618 已关（--commit 895a389ec88c）。

## 2026-12-25T02:51+08:00 关卡 C-1216-554（825288adcb）：ConstantEvaluator one evaluator for checker and builder; callbacks out of Builder; keys from checker records; resolvePlaceholder/inferTypeOf fallback zero; diagnostics unchanged; -Changed NEW=0; guards/AST/traces; rule 29/30
