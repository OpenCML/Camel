# FE-2 ① S4 实施前复核（D-1220-89；零构建、只读）

**复核日期**：2026-12-20（Asia/Shanghai）；S4-1 重锚同日。  
**读树**：S4-1 起枝读 `origin/integration` @ `55b9d13ce4f3bd00724c9a21f85839d5996eb332`；起跑前实取尖 **`8058b37eab05e30b1e07875df4afa32dc727805e`**（相对 `55b9` 只加 promotion-307 记录与 `internal/` 文档，`src/compile` 相同），已换底。S4-1 交回时最终换底到 **`fe66868a36`**（其后又并入 writings_extract、S3-accumulate、prl 与 typechecker 区间改动）；本页源码行号仍 @ `55b9`，交回另记实测。旧复核读 @ `5e80518e0262221f19f7675042c7bdb9aff7e026`。`55b9` 相对 `5e` 只动 `type_checker.cpp`、`builder_static.cpp`、`typed_tree.h`、`loop_types.*`、`overload_candidates.*`。  
**S3 状态**：S2 merge `b7c388c402`、S3 merge `8d93ae5681` 已并入；S3-1 `0495a20165`、S3-2 `aad418808d` 已并入；**S3-3 `90dcea9dc2` 经 `dfb49f558e` 并入 `55b9`**。  
**旧读树**：S4 计划 `lane/release-0-3-0-fe-s1-3 @ 64ef794a28`；D4 表 `ffc673bea5`。  
**交付**：本文件新建；`D:\Temp\fe2-s4-zero-build-summary.md` 与 `D:\Temp\c1216-218-d4-table.md` 复核更新。  
**纪律**：本复核沿旧只读记录；S4-1 的实际实现与读数另见其交回。  
**S4-1 重锚**：仅 `type_checker.cpp`、`builder_static.cpp` 的行号在 `55b9` 相对 `5e` 移动；正文和 §2.5 已按 `55b9` 写入，GIR 其余文件行号不变。

---

## 1. 结论

- 所有可解析的源码 `file:line` 已按 @55b9 重锚；S4 计划 §1/§2/§9 与 D4 表 §0/§3/§4/§5/§7 不再保留旧 @64ef/@ffc 行号（文首保留旧读树记录）。
- **S4 计划**：显式锚 70 个，30 个行号变化；**D4 表**：显式锚 90 个（含 4 个外部文档路径），19 个行号变化；两者省略文件名的同类行号 66 个，29 个变化；另人工补 S4-A1 读取点 3 个（`1343/1448/1458 → 1375/1478/1488`）。
- **新事实**：`TypeFunctionNotApplicable` 在 GCT 新增 1 处报点（`gct/builder_type.cpp:1805`，commit `d535eeb770`），GCT 3→**4**；20 条 GCT/GIR 报点路径 106→**107**（GCT **59** / GIR 48）。
- **D-1220-63** 已写入 S4 票表与验收：S4-1 内含 S4-A1，顶层值入口 `buildTopLevelValue`（`program.cpp:911`）必须进入显式空作用域/空参数；机械验收含 `git grep`（入口不再 `= nullptr`）与 `camel-remote -Check` 读数口径（本轮未跑）。
- **D-1220-50** 已逐条写入 20 行删侧表与 ②/④ 票挂点：**S4 对 20 条 0 删**（现在不删、非终态）；目标层分组 11/4/2/1/1/1 不变；第 21 条 `ValueWhereTypeRequired` 与 `ExpressionNestedTooDeep` 单列。
- **一致性修正**：D4 表原第 10/19 行与 D-1220-55 Q7 不一致（“GCT 声明形状另立新检查 / GCT `using` 不作删除对象”）。现行 Q7 是：**10 的 GCT 4 处由 ④-3 接住后删；19 的 GCT 2 点由名字层接住后删；无永久双层**。本复核已把 D4 与 S4 票表统一到 Q7，并在 §6 列出。
- **收口状态**：S3-3 已并入 `55b9`，`type_checker.cpp`、`builder_static.cpp`、`typed_tree.h`、`loop_types.*` 的行号已按该尖重锚；S4-A1 的实现与读数见 S4-1 交回，不在本复核文件。

---

## 2. 行号位移清单与重锚范围

### 2.1 参考点与判定

- 旧→新映射用对象库 `git show` 读取旧树/新树，按“同行文本/SequenceMatcher”核对；S4 计划旧锚 70、D4 旧锚 90。
- 旧 S4 表有一处**标签错误**：`instantiateForCallBinding` 旧行 `1923（:1980 内）` 把调用点写成了定义；旧树定义实际在 `:1980`，当前调用 `:1947`、定义 `:2004`。已改正为“定义 2004（调用 1947）”。
- 旧复核时 `src/compile` 在 @5e 与 @8a 相同；S4-1 重锚后 `55b9` 的 `src/compile` 已含 S3-3，变动集中在 `type_checker.cpp`/`builder_static.cpp`/`typed_tree.h`/`loop_types.*`。

### 2.2 S4 计划显式锚：30 个变化（按文件）

| 文件 | 旧→新（仅列变化的锚） |
|---|---|
| `gir/builder.h` | 1951→2007；1952→2008；3766→3865；5444→5547；1283→1339；2361→2391 |
| `gir/builder_call.cpp` | 4125→4082；578→579；714→715；2156→2092；1623→1624；2391→2327；1134→1135；832→833 |
| `gir/builder_generics.cpp` | 3127→3186（两处）；1671→1695；1421→1445；1923→1947；1404→1428；1139→1163；1904→1928；2719→2743；3632→3699 |
| `gir/builder_when.cpp` | 687→721；1343→1375 |
| `typecheck/type_checker.cpp` | 1117→3623（两处）；199→358；191→255 |

未列出的 S4 锚在 @5e 与旧值相同（如 `builder_control.cpp` 全部站点、`builder_static_expand.cpp:321/353/386`、`captures.cpp:204/328/175/286`、`builder_calls.cpp:532` 等）。

### 2.3 D4 表显式锚：19 个变化（按文件）

| 文件 | 旧→新（仅列变化的锚） |
|---|---|
| `gct/builder.cpp` | 2203→2236；2122→2155 |
| `gct/builder_type.cpp` | 1852→1863；1868→1879（两处） |
| `gir/builder.h` | 1692→1744 |
| `gir/builder_call.cpp` | 2777→2713；1878→1814；3786→3722；1058→1059 |
| `gir/builder_diagnostics.cpp` | 2488→2482；2552→2546 |
| `gir/builder_generics.cpp` | 3073→3097；3159→3218；1275→1299；3152→3211；3934→4001 |
| `typecheck/type_checker.cpp` | 191→255（两处） |

其余 D4 锚未移（如 `gct/builder_data.cpp:813,1020`、`gir/builder_rest.cpp:990`、`gir/builder_static_expand.cpp:416`、`gir/builder_control.cpp` 各行、`gir/builder_modules.cpp:1656,1705` 等）。

### 2.4 省略文件名的同类行号：29 个变化

- S4 计划（26 个）：`191/297→255/537`（2）；`1050→1051`；`1976/2127/2156/2391/2505/2671/2792/2827/2863 → 1912/2063/2092/2327/2441/2641/2762/2797/2833`（9）；`1688→1712`；`1980→2004`；`1908/1918→1932/1942`；`795→829`；`3772→3839`；`1178→1177`；`1244→1245`；`5577→5680`；`1123/1251/1262/1269→3630/4036/4074/4081`（4）；`297→537`。
- D4 表（3 个）：`297→537`（两处）；`1053→1054`（注释区）。
- 另人工补 S4-A1 读取点：`1343/1448/1458 → 1375/1478/1488`（3 个；`832→833` 与 `builder.h:2361→2391` 已在上表显式锚中）。合计 **81 个行号变化点**（49 显式 + 29 内部 + 3 人工补读点；不含新增报点 1805）。

### 2.5 S3-3 已并入 `55b9`：重锚后的行（已写回正文）

S3-3 触及 `type_checker.cpp`、`builder_static.cpp`、`typed_tree.h`、`loop_types.cpp/.h`；`55b9` 为 `dfb49f558e` 合并后的尖。以下按 `55b9` 实测写死。

| 文件/项 | @5e | @55b9 |
|---|---:|---:|
| `typecheck/type_checker.cpp` sink 成员 | 246 | **255** |
| 同一文件注释（S4 计划 §1.1 引用） | 336 | **358** |
| `type_checker.cpp` 构造 | 511 | **537** |
| `walkFunction` | 3500 | **4281** |
| `Impl`（类体起点） | 244 | **253** |
| `checkFunctionBody` | 1272 | **1406** |
| `exitTypeOfFunction` | 1338 | **1472** |
| `Binding` 身份/种类/可写（5 处） | 3158 / 3164 / 3296 / 3334 / 3341 | **3623 / 3630 / 4036 / 4074 / 4081** |
| `gir/builder_static.cpp` 静态引用报点 | 371 | **373** |
| 同上 `StaticMatchUnreachableCase` | 613 | **615** |
| 同上 `StaticMatchPatternCannotMatch` | 656 / 673 / 688 | **658 / 675 / 690** |
| `typed_tree.h` | 无 S4/D4 行号锚 | S3-3 新增约 59 行；已随 `55b9` 落点 |
| 新 `loop_types.cpp/.h` | 不存在 | 新文件；S4 的 D2/③ 点读按新事实复核 |

- 受影响的 S4 计划锚：`type_checker.cpp` 全部行、以及作为 S3 记录读点的 §1/§2；gir 文件行不受 S3-3 影响。
- 受影响的 D4 锚：`type_checker.cpp:255/:537`（§0.1、§5）、`builder_static.cpp:373/615/658/675/690`（§3 行 14/15/19）。D4 表相关行已写 `55b9` 值。
- D4 20 行路径计数（107）仍不含 `type_checker` 0 报；S3-3 落点只重锚，诊断计数不变。

---

## 3. D4 20 条删侧安排（逐条；与 D4 表 §3 / S4 计划 §10.2 同源）

> 全部“现在不删（非终态）”；**S4 0 删**。接住票按 `D:\Temp\fe2-2-zero-build-plan.md` §4/§5 的现行切法；非 ②/④ 行标“删除=目标层票”。行号 @5e。

| # | 诊断键 | GCT 现报点 | GIR 现报点 | 目标层 | 现在 / 何时删哪侧 | ②/④ 挂点 |
|---:|---|---|---|---|---|---|
| 1 | `CollectionKeyNotAllowed` | `gct/builder_type.cpp:1863`（1） | `gir/builder_generics.cpp:3097`（helper 1；调用 `gir/builder_expr.cpp:1348`、`gir/builder_generics.cpp:3218`） | 类型检查 | S4 不删；②/④ 吸收后删 GIR；GCT ④-3 后删 | ②-2/②-3；②-5 删 GIR；④-3 GCT |
| 2 | `ConstasValueNotConstant` | `gct/builder.cpp:2236`；`gct/builder_type.cpp:1548,1594`（3） | `gir/builder_call.cpp:2713`；`gir/builder_generics.cpp:1299,1306`（3） | 类型检查 | S4 不删；②/④ 吸收后删 GIR；GCT ④-3；rule/fact 共享留 ④-2 | ②-2/②-3；④-3 GCT；④-2 共享 |
| 3 | `DimensionMismatch` | `gct/builder_data.cpp:813,1020`（2） | `gir/builder_call.cpp:1814`（1） | 类型检查 | S4 不删；②/④ 吸收后删 GIR；GCT ④-3 | ②-2；④-3 GCT |
| 4 | `DuplicateParameter` | `gct/builder.cpp:2155,2212`；`gct/builder_type.cpp:591,647,713,764,799`（7） | `gir/builder_rest.cpp:1122,1131`；`gir/builder_static_expand.cpp:416`（3） | 名字层 | S4 不删；名字层覆盖声明名 + ②/③ 生成名后删两侧；②-4 交记录 | ②-4；**删除=名字层** |
| 5 | `ExpressionNestedTooDeep` | `gct/builder_expr.cpp:709,715`（2） | `gir/builder.cpp:970,976`（2） | 前端/GCT 深度限 | S4 不删；GCT 留；GIR 实测后转内部保护/删 | ②-3 只验证；**删除=前端/GCT（GIR 实测）** |
| 6 | `ImportedModuleHasErrors` | `gct/builder.cpp:626`（1） | `gir/program.cpp:2190`（1） | 模块装载 | S4 不删；两阶段装载统一后只留一处 | ②-3 只验证；**删除=模块装载** |
| 7 | `InvalidTypeArgument` | `gct/builder_type.cpp:87,123,1232,1340,1616,1636,1879`（7） | `gir/type_arguments.cpp:382,390`（2） | 类型检查 | S4 不删；②/④ 吸收后删 GIR；GCT ④-3；GIR 382/390 还服务 T3/④ | ②-2；②-5 覆盖 `type_arguments`；④-3 GCT；T3/④ |
| 8 | `LambdaParameterWithoutType` | `gct/builder_type.cpp:517`（1） | `gir/builder.cpp:1542,1549,1564`（3） | 类型检查 | S4 不删；②/④ 吸收后删 GIR；GCT ④-3 | ②-3 验证；S3/④；④-3 GCT |
| 9 | `LiteralNotRepresentable` | direct `gct/builder_data.cpp:138,162,168,631,652`；helper `gct/builder_internal.h:482`；callers `gct/builder_data.cpp:642,700,928,939`、`gct/builder_expr.cpp:1723,1730`（12） | `gir/builder_diagnostics.cpp:2482,2562`（2；`gir/builder.h:1744,4955` 注释不计） | 类型检查 | S4 不删；②/④ 吸收后删 GIR；GIR 普通转换仍服务 ④/S3；GCT ④-3/S3 | ②-3；GIR 共享 ④/S3；④-3 GCT |
| 10 | `OperatorOverloadInvalid` | `gct/builder.cpp:939,951,962,976`（4） | `gir/builder_call.cpp:3722,4044`（2） | 类型检查 | S4 不删；GIR 2 点 T3 后删；GCT 4 处由 ④-3 接住后删；不拆、无永久双层 | ②-3 验证；④-3 GCT；GIR T3 后删 |
| 11 | `PackExpansionNeedsOnePack` | `gct/builder_type.cpp:252`（1） | `gir/builder_rest.cpp:990`（1） | 类型检查 | S4 不删；GIR 990 还服务普通 rest/③；接住后删；GCT ④-3 | ②-2/②-4；GIR ③/④；④-3 GCT |
| 12 | `Redeclaration` | `gct/builder.cpp:1099`（1） | `gir/builder.cpp:527,587,713`；`gir/builder_expr.cpp:554`；`gir/builder_modules.cpp:823,888,951`（7） | 名字层 | S4 不删；名字层覆盖后删两侧；②-4 交记录 | ②-4；**删除=名字层** |
| 13 | `RestArgumentNotLast` | `gct/builder_expr.cpp:1499`（1） | `gir/builder_call.cpp:1059`；`gir/builder_with.cpp:227`（2；注释区 `:1054–`、`:220–`） | 名字层 | S4 不删；名字层覆盖 GCT 半 + GIR 保留 spread/`with` 后删两侧 | ②-4（with/rest）；**删除=名字层** |
| 14 | `StaticMatchPatternCannotMatch` | `gct/builder_expr.cpp:2234,2240,2247`（3） | `gir/builder_static.cpp:656,673,688`（3；S3-3 后 658/675/690） | ③ | S4 不删；③ 接住后删两侧 | ②-3 只验证；**删除=③** |
| 15 | `StaticMatchUnreachableCase` | `gct/builder_expr.cpp:2219,2257`；`gct/builder_type.cpp:1028`（3） | `gir/builder_static.cpp:613`（1；S3-3 后 615） | ③ | S4 不删；③ 接住后删两侧 | ②-3 只验证；**删除=③** |
| 16 | `TaggedTypeNesting` | `gct/builder_type.cpp:176`（1） | `gir/builder_generics.cpp:3211`（1） | 类型检查 | S4 不删；②/④ 吸收后删 GIR；②-5 可删 GIR 专用点；GCT ④-3 | ②-2/②-3；②-5；④-3 GCT |
| 17 | `TupleUnpackingCountMismatch` | `gct/builder.cpp:757,889`（2） | `gir/builder.cpp:2054`；`gir/builder_control.cpp:3253,3367,4400`；`gir/builder_with.cpp:397`（5） | 类型检查 | S4 不删；S3 解包 + 类型检查接住后删两侧 | ②-3 验证；S3 解包；④-3 GCT/S3 |
| 18 | `TypeFunctionNotApplicable` | `gct/builder_type.cpp:1700,1798,1805,1833`（**4**；1805 新增） | `gir/builder_generics.cpp:4001`（1） | 类型检查 | S4 不删；② 接住后删 GIR 专用侧；共享路径留 ④/T3；GCT 4 处 ④-3 后删 | ②-2；GIR 共享 ④/T3；④-3 GCT |
| 19 | `UnresolvedReference` | `gct/builder.cpp:291,2425`（2；`using`） | `gir/builder.cpp:825`；`gir/builder_expr.cpp:1175`；`gir/builder_modules.cpp:1656,1705`；`gir/builder_operators.cpp:1061`；`gir/builder_static.cpp:371`（6；S3-3 后 373） | 名字层 | S4 不删；名字层接住后删 GIR 6 点；GCT `using` 2 点同由名字层接住后删（Q7） | ②-3/②-5 用/删 GIR；**删除=名字层** |
| 20 | `UsesPromiseViolated` | `gct/builder.cpp:1388`（1） | `gir/builder_diagnostics.cpp:516`（1） | FE-5 | S4 不删；FE-5 接住声明/效应两半后删两侧 | ②-3 只验证；**删除=FE-5** |

- 合计：GCT 59 + GIR 48 = 107。分组：类型检查 11、名字层 4、③ 2、FE-5 1、模块装载 1、前端/GCT 深度 1。
- 20 条外（单列，照旧）：**#21 `ValueWhereTypeRequired`**（GCT `gct/builder_type.cpp:1532` + 名字层 `name_resolver.cpp:282`；GCT+名字层同键异检，目标类型检查；②-2 的 `constas`/类型参数位置不得漏成运行时错误；S4 不删）；**`ExpressionNestedTooDeep`** 已在第 5 行，但 GCT 深度限/GIR 栈保护候选另列，不并入实例体类型检查族。
- 20 条外另有一条 `ExpressionNestedTooDeep` 的 GIR 侧单列说明；不因此把 5 拆出 20 条，也不新造第 22 条。

---

## 4. 新票表与验收条目（已写入 S4 计划 §10 / §9）

### 4.1 S4 票表（建议；Lead 定是否拆票）

| 票 | 内容 | 验收 / 交回 | 依赖 |
|---|---|---|---|
| **S4-1**（代码；默认 1 票） | S2/S3 旧路删除+点读；S4-A1 状态清理；D3 `captures.cpp` 两处迁出（**仅当 checker 已报 D3 两条；当前/S3-3 均无，未报则剥离或阻塞**）；D2 删旧/点读 | S4-A1 七条全过；旧路删净并读 S2/S3 记录；**D3 仅在 checker 已报后删**；0 新红/崩；D6 无未归因差异；**D4 20 条 0 删** | S3-3 并入、换底、重锚；D3 checker 报点 |
| **S4-2**（读数/收口，按需） | D6 全量基线 + cut 对照；D4 20 条挂账核对（不删） | take/compare 读数；20 条逐条仍有归属/未结原因；不把“S4 0 删”写成已结清 | S4-1 |

### 4.2 S4-A1（D-1220-63）验收补强

- 机制仍二选一：`staticExpansionCall_` 改为**作用域对象**（进入设、离开自动恢复）或**逐层参数**；入口不再各自保存/置空/回写。
- **顶层值入口必须覆盖**：`buildTopLevelValue`（`program.cpp:911`；`buildTopLevelValueNamed` `:1594` 委托）必须进入空上下文作用域（或显式传空参数），不依赖成员默认 `= nullptr`。
- 机械判据（S4 交回附输出；本轮未跑）：
  1. `git grep -n 'staticExpansionCall_' <S4 sha> -- src/compile/src/gir`：读取点只经作用域/参数；旧 `StaticExpansionRestore` 与 `ExpansionState` 的手工保存/恢复字段消失或仅新作用域内部。
  2. `git grep -n 'staticExpansionCall_ = nullptr' <S4 sha> -- src/compile/src/gir`：入口不再出现该赋值；作用域对象实现仅允许在对象内部初始化处；参数实现应为 0。
  3. 顶层/嵌套用例：T3 首读的 `fault.top_level.*`、`top_level_fault_after_devirtualize`、`load.value_self` 中可复跑者 + 至少一个嵌套 static 展开；两类通过才可关闭。
  4. 如当轮已有 `camel-remote.ps1 -Check <name>`（或 `-Check all`）读数，附 `checks: N run, M failed`；不以 `-Check`/构建替代 grep 与用例。
- 范围边界：这是 builder 状态清理，不并入 D4 20 行删除判据；D4 行删完不能视为本项通过。

### 4.3 20 条删侧写入票表的规则

- D4 表 §3.2 20 行逐条新增 ②/④ 票号；S4 计划 §10.2 同表。
- ②/④ 每票验收须列出本票接住的 D4 行号与“接住前不删、接住后删哪侧”；不得提前写“GIR grep 0”或“20 条已结清”。
- ② 只删实例专用报点；共享报点（行 2/7/9/18 等）必须列剩余调用者。第 5/6/21 条先不删、实测后定；第 10/19 条按 Q7 无永久双层。
- 若 ④ 未开/未做，11 行 GCT 侧不能删，D4 不得宣称收口；FE-3 F3-0 仍按 D4 表逐条核。

---

## 5. 差异/一致性发现（需 Lead 知悉）

1. **S2/S3 前提已变**：旧 S4 计划 §0 的“S2/S3 未落”已不成立；S2 merge、S3 merge 与 S3-1/S3-2 均已并入。S4 只剩“等 S3-3 换底”的选择，不再需要在 S1-3 基上补 S2/S3。
2. **D-1220-55 Q7 取代 D4 中 10/19 的旧措辞**：D4 旧版曾保留“10 GCT 声明形状另立新检查”“19 GCT `using` 不作删除对象”；Q7 明确无永久双层。已统一（§6）。若 Lead 认为 D4 旧措辞仍有效，请回退这三处并告知 ②/④ 验收口径——本复核按 Q7 判断。
3. **新 GCT `TypeFunctionNotApplicable` 报点**：`d535eeb770` 增加 `gct/builder_type.cpp:1805`，GCT 3→4，总路径 106→107。D4 表已补；**② 计划已按 @5e 重锚，原第 155 行（行 18）的 GCT 3 处改为 4 处并列出 1700/1798/1805/1833**；`④-3` 行 18 的验收数按 4 处 GCT 计。
4. **S3-3 行已按 `55b9` 落值**：见 §2.5；`type_checker.cpp` 注释 336→358、sink 246→255、构造 511→537、`Binding` 3158→3623 等；`builder_static.cpp` 371→373、613→615、656/673/688→658/675/690。S4/D4 相关行已写 `55b9` 值。
5. **`type_checker` 仍无 D3 报点；D3 尚未被 checker 接住**：@55b9 `typecheck` 只有 1 处 `SemanticDiag` = `TupleUnpackingCountMismatch`（`type_checker.cpp:754`），**无 `StreamCaptured`/`ClosureAssignsCapturedName`**；D4 的 builder↔checker 双重仍为 0。**D3 两条“S3 报”在 55b9 仍不成立，S4 不能删 `captures.cpp:204/:328`，须等 checker 报点或从 S4-1 剥离**；D4/summary 已同步标阻断。
6. **文档工作树状态**：`D:\Projects\Camel-wt\docs` 有本会话开始前既有的 `M internal/backlog.md`（另外其分支状态不是本轮创建）；本复核未改动它，也不宣称该工作树干净。若 Lead 需要干净读树，请用对象库而非该工作树。
7. **旧 S4 计划中的旧引用**：§7 的 `fe-snapshot` 脚本行数已按 @5e 改为 555；旧 `64ef`/`ffc` 仅留在文首“旧读树记录”，不再作为当前锚。

---

## 6. 改了什么（文件/节）

- `D:\Temp\fe2-s4-zero-build-summary.md`：
  - 文首加复核日期/读树/实际尖/S3-3 未并入/旧读树记录。
  - §0 三项改为复核后状态（S2/S3 已落、S3-3 在飞、D4 按 D-1220-50 0 删、TypeFunction +1）。
  - §1.1/§1.2/§1.3、§2、§3、§4、§6、§7、§8 行号与状态更新；§9 S4-A1 事实/验收/机械判据补强。
  - 新增 §10：S4 票表、D4 20 条删侧表、20 条外单列、②/④ 验收口径。
- `D:\Temp\c1216-218-d4-table.md`：
  - 文首读树/复核日期/S3-3 状态/新增 TypeFunction 报点；§0.1、§1、§2 计数（106→107、108→109）；§3 主表逐行重锚与行 10/18/19 更新；§3.1/§3.2 票号与 Q7；§4.1/§4.2/§5 行号与 Q7；§7 TSV 说明（旧 501 → 已重生成 502 数据行；见 §7）、§8/§9 交接（D3 阻断）。
- `D:\Temp\fe2-s4-review.md`：本文件（新建）。
- **D-1220-89 追加（见 §7）**：更新 `D:\Temp\fe2-2-zero-build-plan.md`（重锚到 @5e）、重生成 `D:\Temp\c1216-218-d4-report-sites.tsv`；D4/summary 已把 D3 阻断与 TSV 新计数回填。
- **未改**：`D:\Projects\Camel`、`D:\Projects\Camel-wt\docs`、任何 `internal/`、`c1216-218-d4-deletion-side.md` 等未列入的输入、仓库内任何文件。

### 6.1 机械读法（供复核；本轮 0 构建）

```powershell
# 对象库只读
$r = 'D:\Projects\Camel-wt\docs'
git -C $r rev-parse origin/integration
git -C $r merge-base --is-ancestor 0495a20165 5e80518e; $LASTEXITCODE  # S3-1
git -C $r merge-base --is-ancestor aad418808d 5e80518e; $LASTEXITCODE  # S3-2
git -C $r merge-base --is-ancestor 90dcea9dc2 5e80518e; $LASTEXITCODE  # S3-3 预期非 0
git -C $r grep -n 'staticExpansionCall_' 5e80518e -- src/compile/src/gir
git -C $r grep -n 'TypeFunctionNotApplicable' 5e80518e -- src/compile/src/gct src/compile/src/gir
git -C $r grep -n 'SemanticDiag::' 5e80518e -- src/compile/src/typecheck   # 0
```

本轮实际只执行只读 `git show`/`git grep`/`git log`/`git merge-base`/`git rev-parse` 及临时脚本；**未跑构建、未跑测试、未跑 `camel-remote -Check`**。所有“预期”“通过后”均为交回 S4 实施时的验收条件，不是既成读数。

---

## 7. D-1220-89 追加：② 计划重锚与 TSV 重生成（2026-12-20）

**② 计划**（`D:\Temp\fe2-2-zero-build-plan.md`）：
- 文首改为复核 @55b9（原基 e946）、S2/S3/S3-3 已落、类型检查 0 报、D3 未报；补计数行（20 条 107 = GCT 59/GIR 48；21 条 109；TSV 502）。
- §2.1 全部行号重锚：`builder_generics`（instantiateGeneric 3183、resolveTypeNode 3839、visitTypeNode 4009、inferTypeOf 3699）；`builder.h`（1983/1984/1986/1988/1990/1992/1993/2020/2023/2414/3780/3789）；rule/fact 声明（2169/2189/2196、343、356）、`builder_call.cpp:2559–2575`；`overload_candidates`（239/368）；`type_checker`（Impl 253、构造 537、walkFunction 4281、checkFunctionBody 1406、exitTypeOfFunction 1472）；`TypedNode` 97–110；`module_source`（77–96、198–213、197–198、361–376）；`builder.cpp` 类型函数声明 1879–2361；`program.cpp` 实例记录 5353+；`module_source` 398–404；`type_oracle.cpp:133`。
- §4.1 ④-2：`builder_call.cpp:2559–2575`、`builder.h:343/356/2169/2189/2196`。§5 D4 映射：行 1（GCT 1863、call 3218）、行 2（GCT 2236、GIR 2713）、行 3（GIR 1814，1802–1818）、行 9（2482/2562）、行 10（3722/4044）、行 16（3211）、行 18（GIR 4001；GCT 4 处）。
- §8 按 `55b9` 写入 S3-3 落点后的实际行号；D3 阻断与 TSV 计数回填 summary/D4。

**TSV**（`D:\Temp\c1216-218-d4-report-sites.tsv`）：按 @5e 重生成，**502 数据行（503 行含表头）** = GCT 143 / GIR 356 / NAME 3（SemanticDiag 499 + SyntaxDiag 3）；表头从字面 `` `t `` 改为真制表符。较 @ffc 501 行：+GCT `TypeFunctionNotApplicable`（3→4，`gct/builder_type.cpp:1805`）、+GIR `CacheBodyLoadFailed`（`gir/builder_cache.cpp:1326`，新键）、−GIR `CallTooManyArguments`（@5e 无直接报点）。**不是 501+1 的单纯加法，组成三项变化；总数仍为预期 502。**

**S3-3 已并入 `55b9`，下列为实际行号（② 计划按此更新）**：
- `type_checker.cpp`：`Impl` 244→253、`checkFunctionBody` 1272→1406、`exitTypeOfFunction` 1338→1472、`walkFunction` 3500→4281、构造 4243→537。
- `builder_static.cpp`：`resolveTypeNode` 读点 582→584、908→910、1354→1357、1659→1662。
- `typed_tree.h`/新 `loop_types.*` 无 ② 行号锚，文件级复核；`55b9` 仍无 D3 捕获两条（只有 `TupleUnpackingCountMismatch`）。
- S4 落点会改 GIR 文件，② 真正开工前按 S4 后尖再重锚；上述是 `55b9` 实测值。

*复核性质：D-1220-89 只读预审；不是 S4 起枝、代码修改或删除授权。*