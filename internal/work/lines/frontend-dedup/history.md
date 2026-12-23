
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
