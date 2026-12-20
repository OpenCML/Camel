# FE-2 S3-4 零构建设计：捕获分析 / D5 / D3 两条 / #17 复核

> 只读设计页。**不构建、不跑测试、不提交、不建枝、不改任何跟踪文件**；本页在 `D:\Temp`。
> 复点：`origin/integration` = **`fe66868a360fcbff203349e8fbb6ab2f05147621`**（2026-12-20 18:18:27；fetch 后 18:22 复核）。起手尖 `8058b37eab05`；中间 `826da3e64e`（17:55）与 `387e5c671d`（18:09）；从 387e 到 fe668 只多 `5f535e3fd8`（interval 静态循环轮次按整数）及其文档/记录合并，`test/plans`、`test/cases` 无 diff。
> 行号以 **fe668** 为准；`type_checker.cpp` 的 blob 在 8058/826d/387e 为 `a04d0679897ef073ab0dbbd30f9e803aaa0fe9b8`，fe668 为 `a4d7292d9cba10086287344ce9d52a80230666eb`：5f 只在 `:4778` 附近插入 12 行，所有 `<4778` 的锚点未动；`run` 由 `:5024`→`:5036`，计数输出由 `:5086-5131`→`:5098-5143`。`captures.cpp` 仍 `acaca407656fd0fc43cfa6f47afb7c1dbb6da210`，`typed_tree.h` 仍 `00322e133df4b69803545517615ecf3cfee49399`，`capture_analysis.*` 仍不存在。批 46 及随后提交未动捕获/检查器 D3。
> 本页所有“旧 builder”行号是设计依据；实现不得读取 `capturedValues_`/`captureOriginOf_`/`originNames_`/`capturedValues_` 等捕获表。

## 结论（给决策者先看）

1. **S3-3 不够**：fe668 仍无 `src/compile/src/typecheck/capture_analysis.*`（`ls-tree` 无此文件）；`type_checker.cpp` 只有 1 处 `SemanticDiag::` 报告 = #17（`:754`）；D3 两条 0 处检查器报告；`Binding.captured` 只有字段、无写入者、无读者。S3-4 必须新写捕获分析并填 D5。
2. **建议 S3-4 仍单票，但只做窄口径**：D5 全量（已走到的正常函数体）+ `StreamCaptured`（已定值、具体型、`let` 局部/顶层值）+ `ClosureAssignsCapturedName`（直接、Plain `ASSIGN`、捕获的局部 `var`）。**同时报请第 5 票 S3-5（未建）**处理：被捕获名经 `var` 参数/复合写/路径写，以及参数/可变/循环/未走路函数体的 stream 捕获。理由见 ②；这是本页最重要的待裁点。
3. **两条 D3 都还有残余，S4-1 仍不能删 `captures.cpp:204`/`:328`**（fe668 实测 D3 检查器 0，旧 builder 2 个报点+2 个调用点仍在）。窄口径 S3-4 交付后也**不能**把“检查器已报 D3”当作删除前置；S4-1 保持旧路。`capture_after_recursive_call`（`:175`）不碰。
4. **点名计划需补两项**：`compile/escapes` 是**词法转义**（8 条，非 D3）；D3 真正的覆盖缺 `compile/stream`（唯一 `StreamCaptured` 活例 `capture_stream`）和 `compile/state_escape`（5 条直接写 D3）。建议保留 `compile/escapes` 并**加这两份**；`linear/var_reference` 作为多错复合写回归/若 S3-5 覆盖则升为点名判据。
5. **D4 20 条一条不动、零删除**；#17 仍只多 checker 1 处（`:754`），本票不改；D3 不在 20 条内。

---

## ① 范围与前置核查

### 1.1 起手核查（@fe668）

| 检查项 | 实测 | 对本票的含义 |
|---|---|---|
| S3-3 落地 | 6d46342c58（Lead 给）；develop 55b9d13ce4；fe668 已包含 | 类型/绑定/循环/解包记录可复用；捕获部分未做 |
| `capture_analysis.h/.cpp` | `git ls-tree -r fe668 -- src/compile` 无匹配 | 本票新建；不是补现有文件 |
| 检查器 `SemanticDiag::` 报告点 | `type_checker.cpp:754` 唯一一处（`TupleUnpackingCountMismatch`）；D3 0 | S3-4 是 D3 首个检查器报点 |
| `capture_analysis` 相关计数 | 无 `typecheck.capture.*` | 新增计数见 ④ |
| D5 字段 | `gct/typed_tree.h:94-97`：`BindingRef::captured`，注释“A use of the declaration from inside a nested function body (S3-4 fills this)”；无读者 | 字段够用；不增 Kind、不改记录型 |
| 旧 D3 | `gir/captures.cpp:202-207`（`StreamCaptured`）、`:300,:310-330`（`ClosureAssignsCapturedName`）；调用点 `gir/builder_operator_writes.cpp:410-412` 与 `gir/builder_with.cpp:66-68` | 实现必须覆盖两个调用点才能谈宽删除；详见 ③ |
| 检查器错误与 GIR | `module_source.cpp:202-214` 检查器在 GIR 前；`:226` 有错即返回 false；`buildProgram` 在 `:242-245` 另有 gate | **检查器报一条 D3 → GIR 不建 → 旧 builder 少报**；多错口径必须按此写 |
| S4-1 前置 | fe668 D3 0；S4-1 实测（Lead）同；S4-1 树 `lane/release-0-3-0-s4-1-old-paths` @ `27c44469e5` 不属本票 | S4-1 不得删 `captures.cpp:204/:328`；本页不改 S4-1 |

### 1.2 S3-3 是否“够”

**不够，但够作底。** 现有检查器有：

- 完整正常遍历与函数体入口：`walkFunction` `:4281`，`walkFunctionBody` `:1367`，`walkFunction` 调 `walkFunctionBody` `:4326`；函数体已按 native/无体/rule/非具体/rest/constas/with-rest/head 型参过滤（`:4286-4297`）。
- 绑定身份：`BindingRef`（`typed_tree.h:83-98`）、内部 `Binding`（`type_checker.cpp:370-373`）、`bindingRecord` `:1692`、`lookupValueBinding` `:1703`、`bindValue` `:1720`、`bindParameter` `:1733`、`bindTupleParameters` `:1747`。
- 使用记录：`walkDRef` `:3326`（`recordBinding` 在 `:3363-3364`）、`walkNRef` `:2891`、直接写 `walkAssign` `:2854` / `recordPlainWrite` `:2661`、复合写 `walkCompoundWrite` `:2812`。
- 函数/私有覆盖门：`PrivateBodyGuard` `:445-463` 与 `PrivateInstanceGuard` `:470-489`；`overlayDepth_` `:348`、`diagnostics` `:255`。

没有：跨函数 owner、函数帧、捕获门、D5 写入、D3 判据、共享 `streamReadOnce`。故 S3-4 是**新增捕获层**，不是填一个已有空函数。

### 1.3 本票做 / 不做（明确边界）

做：

- 新 `capture_analysis.h/.cpp`：函数帧、捕获判定、D5、`StreamCaptured` 与直接 `ClosureAssignsCapturedName` 的两条规则、计数。
- 内部 `Binding` 增加 **owner function** 与 **单一值节点** 两项捕获元数据（不进入公开 `TypedTree::Binding` 形状）。
- 纯 `streamReadOnce` 搬为 gct 共享头；`captures.cpp` 只删本地定义改包含，**两个 D3 报告点原样保留**。
- `captures.cpp` 旧行为不变；`CaptureAfterRecursiveCall` `:175` 不记录、不报、不搬。
- 更新 `typed_tree.h` 的 “S3-4 fills this” 注释（无形状变化）。

不做：

- 不读/不复制 builder 捕获表（`capturedValues_`、`captureOriginOf_`、`originNames_`）；`streamReadOnce` 是 S3 计划允许的纯函数共用，除此之外不借 builder 实现。
- 不加 `CaptureAfterRecursiveCall` 的 TypedTree 记录或检查器报告。
- 不新增 `BindingRef::Kind`、不改 `ResolvedOperator`、不增/改 `UseSite`/`Resolution` 记录形状。
- 不做第二次 walk（不为了 D3 另开“只走体不报其它诊断”的遍历）；只用现有正常 walk 的遍历点。
- 不翻 builder 读点、不删旧选择器/旧绑定/旧捕获，不改 GIR；不删 `captures.cpp:204/:328/:175`。
- 不把 D5 写进 overlay/私有实例/条件/decorator walk（见 ③）。

### 1.4 D3 覆盖矩阵（本票口径）

| 规则 | 本票覆盖 | 本票不覆盖（仍由旧 builder，除非另票） |
|---|---|---|
| D5 `Binding.captured = true` | 正常 walk 到、函数体 active、跨 owner 的 use 节点；含 `var`/`let`/参数/循环状态/匹配绑定/顶层值被内层函数使用 | 未走到的函数体（generic/rest/constas/with-rest/head/native/无体/rule）；overlay/私有实例；条件、默认/decorator 内的 use；不保证与旧 builder 的“按值/按 cell”完全同集，D5 是“跨函数使用”记录 |
| `StreamCaptured` | 跨函数捕获；绑定 `Kind::Local`（`let`）、具体型、`streamReadOnce(binding.type)` 为真、有**唯一已定值节点**且未被窄化/流改写；位置=值节点 origin；参数/可变/循环等进入 `stream_candidates` 但不报 | 参数、`var`、LoopState/LoopElement/MatchBinding、解包绑定、被窄化值、非具体型、native/无值节点；未走到体；条件/decorator 内；**`var` stream 的旧 cell 语义不作假设** |
| `ClosureAssignsCapturedName` | 正常函数体内；Plain `ASSIGN` 且 target 为 DREF；被捕获绑定 `Kind::Variable`（局部 `var`）、`writable`、owner 非空、当前函数非 decorated；值型不是 `streamReadOnce`；位置=赋值节点 origin | 复合写（`v +=`、`out +=`）、路径写（`x.f =`/`x[i] =`，GCT `Rebuilt`）、`var` 形参作为写入对象、直接写被捕获 `let`（应走 `ImmutablePassedToVarParam`，本票不报 Closure）、顶层值写（owner 空，含顶层块局部这一保守近似）、decorated 当前函数、未走到体 |
| D4 / #17 | 不改 | #17 现有检查器 1 处、GCT 2、GIR 5 全保留；S4 删除条件仍是 ②/④ |

> 这张表是**有意窄于旧 builder**，目的：检查器一旦报错 GIR 即不建，宁可让旧 builder 接住未覆盖形态，也**不误报/不抢报**。代价：S4 的 D3 删除前置仍未满足。若 Lead 要 S4 本轮删 D3，需把本票扩到更大口径或先做 S3-5（②）。

### 1.5 旧 D3 两个调用点（为什么“写到捕获名”不止一条路）

| 旧路径 | 位置 | 触发 | 位置参数 |
|---|---|---|---|
| 直接赋值 / 就地算子改写的最终写 | `builder_operator_writes.cpp:410-412`（`ssa_.valueOf(binding) != nullptr` 且 value 在别的图） | `x = ...`、`xs = xs->sort` 的局部 `var` | `gct->origin()`，即赋值节点 origin |
| `var` 参数实参 / 复合写经算子回写 | `builder_with.cpp:66-68`（`resolveNodeByRef`、`closureCapturedName`、`ssa_.find`） | `bump(x)` 把捕获的 `x` 交给 `var` 参数；`v += by`/`out += x`/`total += x` 的 `var` 算子参数 | `expr->origin()`，即实参/被写表达式 origin |
| 公共拒绝 | `captures.cpp:310-330`（`closureCapturedName` `:300`、`:323`；commit `:328`） | 上面两处汇入；`closureCapturedName` 排除当前 decorated 图（`:302`）与模块顶层值（`:305-307`） | `atOrigin(at)`；`shown = originNames_`（有）或 `name` |

因此 **只做“直接赋值”不可能覆盖 `linear/var_reference.var_capture.default`**：该文件的 `nested`/`through`/`counted` 三处都是复合写 `+=`（`v` 是局部 var，`out` 是 `var` 形参，`total` 是局部 var），旧 builder 三个报点都走 `builder_with`/`var` 参数路径。若 S3-4 只报其中一类，检查器一报错 → GIR 不建 → `var_capture.default` 丢另外两条 `expect_output_contains`，整条红。这是拆分/扩票的核心证据。

---

## ② 票形：单票、扩票还是第 5 票

### 2.1 选项

| 选项 | 内容 | 估算 | 影响 | 建议 |
|---|---|---|---|---|
| A. S3-4 窄口径 + 报请 S3-5 | 本票 D5 + `StreamCaptured`（`let` 定值）+ 直接 `ClosureAssignsCapturedName`；S3-5 做 `var` 形参/复合/路径写与 stream 参数/可变/循环等残余 | S3-4 ~550–700 行；S3-5 ~300–450 行；各 1 Release | S4 的 D3 删除仍被挡；`linear/var_reference` 仍全由旧 builder；D3 覆盖真实但不宣称完成 | **默认推荐** |
| B. S3-4 扩票（单票做宽写路径） | 在 A 上把 `builder_with` 对应的 var 形参/复合路径纳入，S3-4 覆盖 `var_capture.default` 三条；stream 仍只 `let`/值 | S3-4 ~850–1050 行；1 Release | 仍不能删 `captures.cpp:204`（stream 参数/未走体未覆盖）；写路径也只覆盖走到体；多错面扩大 | 仅当 Lead 要 S4 尽快删 `:328` 且愿把票做宽；需先批 |
| C. 第五票单独做 `capture_write_analysis` | 把 var 形参/复合/路径写放进独立票，S3-4 更窄 | S3-4 ~400–500；S3-5 ~400–550 | S3-4 产出更小；S4 仍等 S3-5；票数 +1 | 若 Lead 希望 S3-4 先落 D5/stream 验证，可选 |

**推荐 A**：单票保持“捕获分析/D5/两条 D3 的安全最小面”，把“捕获名写穿 `var` 参数/复合/路径”作为**明确的第 5 票 S3-5 申请**（先报，不自行建）。不建议把 A 的残余藏进“已覆盖”。

### 2.2 为什么不是现在直接扩成 B

- 写穿路径要同时覆盖三类形态：局部 `var` 复合、`var` 形参复合、`foreach` 回调里的复合；`linear/var_reference` 三处必须**同时**由检查器报全（或全不报、留给旧 builder）。任何只接一类的中间态都会因检查器报错阻断 GIR 而**丢诊断**。
- 还要新增 `var` 实参（`bump(x)`）的检测点；其语义来自 `builder_with` 的 `var` 参数/根可写规则，不是单纯 `walkAssign`。
- 位置口径与直接写不同（实参/被写表达式 origin vs 赋值 origin），错误影响 `linear` 的 line 34 col 9 首错钉。
- 这些工作与 D5/stream/直接写无耦合，分票可独立验证；在 S3-4 未确认 D5 正确前扩宽，失败归因难。

### 2.3 S3-4 之后的 S4 前置（必须写进 S4 交接）

- `captures.cpp:204`（StreamCaptured）：S3-4 只覆盖“定值 `let` 的 stream”；参数/可变/循环/未走体仍是旧 builder。**不可删**。
- `captures.cpp:328`（ClosureAssignsCapturedName）：S3-4 只覆盖直接局部 `var`；`builder_with` 的 var 形参/复合路径与路径写仍是旧 builder。**不可删**（且 `builder_operator_writes.cpp:412`、`builder_with.cpp:68` 两处都还在）。
- `captures.cpp:175`（CaptureAfterRecursiveCall）：检查器不判、不记；旧 builder 不变量保留，**不可删/不可当 D3 迁移**。
- 若 S3-5 被批准并完成，S4 仍需逐点证明：generic/rest/constas/with-rest/head/overlay 未走体、条件/decorator、var 形参/decorated/顶层等豁免全部有承接，才谈删除。**本页不授权任何删除。**

---

## ③ 分步：文件、复点行号、改动、诊断读数

### 3.1 文件清单

| 文件 | 动作 | 说明 |
|---|---|---|
| `src/compile/src/typecheck/capture_analysis.h` | 新建 | `CaptureAnalysis`、函数帧/门、`CapturedValue` 视图、事件与计数 API；不暴露 builder 类型/表 |
| `src/compile/src/typecheck/capture_analysis.cpp` | 新建 | 捕获判定、D5 use 判定、stream/直接写规则、计数与去重；不读 builder 捕获表 |
| `src/compile/src/typecheck/type_checker.cpp` | 改 | 新成员/门；`private` guard 保存恢复；内部 `Binding` owner/value 元数据；`walkFunctionBody` 帧；`walkDRef` D5/stream；`walkAssign` 直接写；计数输出 |
| `src/compile/include/camel/compile/gct/stream_read.h`（或同义 gct 头） | 新建 | 纯 `streamReadOnce`（从 `captures.cpp:29-52` 原样搬；默认 depth=8）；只依赖 type |
| `src/compile/src/gir/captures.cpp` | 改 | 删除本地 `streamReadOnce` 定义并 include 共享头；`:202-207` 调用保持；**两个 D3 报告点、`CaptureAfterRecursiveCall`、捕获表全保留** |
| `src/compile/include/camel/compile/gct/typed_tree.h` | 注释改 | `:96` 的“S3-4 fills this”改为已实现说明；无字段/布局变化 |
| `src/compile/src/typecheck/` 的 CMake | 无改动 | 编译源由 `cmake/layout-blocks.cmake:279` 的 `GLOB_RECURSE *_under` 收；头走 include 根 |

> 行号说明：`type_checker.cpp` 的现有锚点见 3.2；新建文件无既有行号。`captures.cpp:29-52` 新共享头的搬移不改 `:202-207` 的语义/位置/文案。

### 3.2 复点锚点（`fe66868a36`）

| 位置 | 用途 |
|---|---|
| `type_checker.cpp:253-255` / `:348` | `Impl`、`diagnostics`、`overlayDepth_`；新捕获 flag/成员附近 |
| `type_checker.cpp:370-373` | 内部 `Binding { Type* type; BindingRef record; }`；加 `ownerFunction`、`valueNode`（不公开；kind 仍用 `record.kind`） |
| `type_checker.cpp:380-401` | `Scope`/`scopes_`/`moduleValues_` |
| `type_checker.cpp:445-463` / `:470-489` | `PrivateBodyGuard` / `PrivateInstanceGuard`；**两者都加 `captureEnabled` 保存/恢复并置 false**（Instance 会把 `overlayDepth_` 置 0，不能只看 overlayDepth） |
| `type_checker.cpp:538` | `Impl` 构造；`CaptureAnalysis` 初始化/计数清零 |
| `type_checker.cpp:1367-1401` | `walkFunctionBody`：帧 push（参数绑定前）、`beginBody`/`endBody`、decorator 循环（不捕获） |
| `type_checker.cpp:1394-1399` | decorator 子节点 walk；在 `endBody` 后，D5/D3 不生效 |
| `type_checker.cpp:1720-1729` / `:1733-1738` / `:1746-1817` | `bindValue`、`bindParameter`、`bindTupleParameters`：新绑定写 owner；`var`/参数保留原 kind |
| `type_checker.cpp:2891` | `walkNRef`：声明节点 `valueNode`（仅 `let` 单一值）；`Binding.record` 保持 captured=false |
| `type_checker.cpp:3326-3379`（记录在 `:3363-3365`） | `walkDRef`：D5 use 标记、stream 捕获事件/报告点 |
| `type_checker.cpp:2661` / `:2854-2874` | `recordPlainWrite` / `walkAssign`：直接 Plain 写；写报告在完成后（target 已 walk） |
| `type_checker.cpp:4146-4165` | 窄化复制（`:4162-4165`）：**owner 保留声明 owner、`valueNode` 清空**；防止 owner 被当前函数覆盖 |
| `type_checker.cpp:4259-4279` | `walkConditionOf`：`++overlayDepth_`；条件内 D5/D3 不生效 |
| `type_checker.cpp:4281-4348`（`:4326`） | `walkFunction`：只走被允许的体；帧由 `walkFunctionBody` 推 |
| `type_checker.cpp:5036`、`:5098-5143` | `run` 与计数输出；在 `:5143` 附近加 `typecheck.capture.*`（`run` 旧 5024、计数旧 5086-5131；5f 插入 12 行后 +12；此区以外 `<4778` 锚点未动） |
| `captures.cpp:29-52` / `:202-207` | 共享 `streamReadOnce` 的来源与旧 stream 报点（不删） |
| `captures.cpp:300-330` | 旧写拒绝/豁免；实现依据，不复制表 |
| `builder_operator_writes.cpp:410-412` | 旧直接写调用点 |
| `builder_with.cpp:66-68` | 旧 var 形参/复合写调用点 |
| `typed_tree.h:94-97` | D5 字段（已存在） |
| `module_source.cpp:202-214,226` / `:242-245` | 检查器错误阻断后续 GIR；多错口径依据 |

### 3.3 分步改动

**Step 1 — 捕获核心与 D5（无 D3）**

- 新 `CaptureAnalysis`：帧栈 = `{function, inBody}`；`currentOwner()` = 栈顶函数；`active()` = 栈非空且栈顶 `inBody` 且独立 `captureEnabled_` 且 `overlayDepth_ == 0`。`PrivateBodyGuard`/`PrivateInstanceGuard` 均保存并置 false（**不是复用 `captureIdentitiesToTree_`，也不是只看 overlayDepth**）；Instance 的 `overlayDepth_ = 0` 不再漏。
- `walkFunctionBody`：push 帧（在 `bindParameters` 前，`Binding.ownerFunction` 可用）→ 走体前 `beginBody`、体后 `endBody` → decorator 循环在 `endBody` 后（D5/D3 不记）。条件不 push 帧，且 `walkConditionOf` 的 overlay 门关。
- 内部 `Binding`：`ownerFunction`（声明所在函数；顶层 null）；`valueNode`（仅 `let` 的单一值节点，取 NREF 的子节点且该子节点不是 TYPE；变量/参数/循环/匹配/窄化副本为空）；窄化副本保留 owner、清 valueNode。`bindParameter` 的 `Parameter` kind、`var` 不可写成 `Local`；直接写规则只认 `Variable`（见 Step 3）。
- `walkDRef`：`recordBinding` 后，若 `active()` 且内部 owner != 当前 active 函数，构造一份 use `BindingRef` 副本 `captured=true`（**不改存储的声明 record**，不改 Narrowing facts）；`capture.uses` 按 use 节点去重计数，`capture.bindings` 按 declaration 去重计数。
- D5 对顶层值 owner null 也成立（`active != null` 即跨函数）；同函数（owner == active）不成立；声明节点不成立。
- 计数：`capture.functions` / `.uses` / `.bindings` 入 `run` 输出。
- 观测：无 D3；D5 通过临时内部 probe（非跟踪）计 `Binding.captured` 与 `capture.uses` 对账；`fe-snapshot` 应无 diff（D5 不进图/诊断）。

**Step 2 — `StreamCaptured`**

- 共享 `streamReadOnce` 原样搬到 gct 纯头，`captures.cpp` 只删本地定义改包含；旧 `:202-207` 不动。
- `walkDRef` 在 D5 之后、同一 use 上：
  - 若捕获成立且 `binding.type` 为具体型且 `streamReadOnce(binding.type)` → 记该 `(declaration, activeFunction)` 事件为 `stream_candidate`（每事件一次）。
  - 仅当 `binding.kind == Local`、`binding.valueNode != nullptr`（且未被清空）时，才是可报事件：检查器报 `StreamCaptured`，位置 `valueNode->origin()`，`commit(valueTypeOf(binding.type)->toString() 或 "a stream")`，`stream_reports++`。
- 事件 key 是 `(declaration, activeFunction)`：同一闭包内多次使用同一捕获只报一次；不同内层函数各算各的（与旧 builder 每个捕获端口各报一次对齐）。
- 残余：`Parameter`/`Variable`/循环/匹配/解包/窄化/无值/非具体型 → 只进 `stream_candidates`，不报；旧 builder 接。`var` stream 的旧 cell 形态不作假设。

**Step 3 — `ClosureAssignsCapturedName`（直接写）**

- 在 `walkAssign` 的 Plain+DREF 路径完成操作数/`recordPlainWrite` 后，取 target 绑定；`active()`、owner 非空且 != active、owner 与记录 kind 匹配；仅当：
  - `target` 是 DREF、`assignmentForm == Plain`；
  - 绑定 `kind == Variable`、`writable == true`；
  - 当前 active 函数不是 decorated（`currentFunction->decoratedBlock()`）；
  - `streamReadOnce(binding.type)` 为假（stream 优先走 Step 2/旧 builder，不抢报）；
  - 该写是跨 owner 捕获（D5 条件）；
  则报 `ClosureAssignsCapturedName`，位置 `node->origin()`（赋值节点），`.commit(moduleLevelName(target->name()))`，`write_reports++`。
- `write_direct_candidates` 记所有跨函数、Plain+DREF、`kind == Variable` 的直接写（含随后因 top-level/decorated/stream 跳过者）；`write_reports` 是它的子集。顶层 owner null 跳过（**保守近似**：旧 `topLevelValues_` 可能只含模块顶层命名值，顶层块局部可能旧 builder 仍报；跳过让旧 builder 报，不抢前）。
- `let`（Local）、`var` 形参（Parameter）、循环/匹配绑定不在此规则；`err_closure_assigns_let` 仍由旧 builder 报 `ImmutablePassedToVarParam`，检查器不报 Closure。
- 复合写 `walkCompoundWrite`、路径 `Rebuilt`、`builder_with` 的 var 实参路径不动；留给旧 builder / S3-5。

**Step 4 — 计数、探针、说明收口**

- `run` 输出新增（见 ④）；`typed_tree.h:96` 注释更新；不新增诊断、不修改 registry。
- 临时探针全部放 `D:\Temp` 或构建机 `/tmp`，不进树；收尾删除并记“已撤、porcelain 0”。
- 重新 `git ls-tree`/`git diff --name-only` 确认无 `fe2-s3*`/probe 进入跟踪树。

### 3.4 D3/#17 报告对照表（本票口径）

| 项 | 旧 builder 报点 | S3-4 新报点 | 名称/代码 | 文本（原文） | 位置 | 计数 | 与旧 builder 的差 | 多错口径 |
|---|---|---|---|---|---|---|---|---|
| `StreamCaptured` | `captures.cpp:202-207`（`captureInto`），throw | `walkDRef` 捕获 D5 后，`capture_analysis` 的 stream 事件；`type_checker.cpp:3363-3365` 调用区 | `SemanticDiag::StreamCaptured`，registry `0x0001FA`（测试显示 `0x030001FA`） | `'{0}' cannot be captured: a stream is a region's input, and a closure's body runs outside the region that reads it.` help 原文 `registry.tsv:648`（“Write the stream where it is read instead… partial application f<s>…”）；不改 | 旧：被捕获值 GIR 节点 origin；新：`Binding.valueNode->origin()`（同一 GCT 值节点） | 新 `typecheck.capture.stream_reports`（候选 `stream_candidates`） | 覆盖范围内名称/代码/消息/位置相同；范围外不报；**检查器报错阻断 GIR**，同一模块其它旧报告不再出现 | 单错同；多错按 D-1220-57 可少于/异于旧；两次同构建需逐字节一致（⑤）。`capture_stream` 钉 line 8 col 21 |
| `ClosureAssignsCapturedName` | `builder_operator_writes.cpp:412`（直接）与 `builder_with.cpp:68`（var 形参/复合）→ `captures.cpp:310-330`，throw | `walkAssign` 直接 Plain 写完成后；`type_checker.cpp:2854-2874` | `SemanticDiag::ClosureAssignsCapturedName`，registry `0x000213`（测试显示 `0x03000213`） | `'{0}' is assigned inside a closure, and a closure holds the value the name had when it was made, not the name.` help 原文 `registry.tsv:705`（return new value / loop state or fold / `Ref`）；不改 | 旧直接：赋值 origin；旧 var 参数/复合：实参/被写表达式 origin；新直接：赋值节点 `node->origin()` | 新 `typecheck.capture.write_reports`（直接候选 `write_direct_candidates`） | 覆盖范围内单错同名同码同位置同 shown 名；仅直接局部 var；var 形参/复合/路径不报（旧接）；不抢 `let` 的 `ImmutablePassedToVarParam`；不抢 stream | 单错同；多错可异；**本票不覆盖 `linear/var_reference` 三处复合写**（旧 builder 全报；检查器 0，GIR 正常走）。S3-5 若接，必须三条同时接住 |
| `TupleUnpackingCountMismatch` (#17) | GCT `builder.cpp:757,889`（2）；GIR `builder.cpp:2054`、`builder_control.cpp:3253,3367,4400`、`builder_with.cpp:397`（5） | `type_checker.cpp:754`（`recordUnpackFacts`，`:747`） | `SemanticDiag::TupleUnpackingCountMismatch`，`0x000004` | `Tuple unpacking requires the same number of references and data nodes, or exactly one tuple data.` help“Ensure the number of variables matches…”；不改 | 解包节点 origin（`node->origin()`） | `typecheck.unpack.records` / `.reports`（已有；fe668 报 1） | 本票不改；检查器只接住已有 1 处，GCT/GIR 全留；不是 S3-4 新报点 | 同现有检查器；检查器报错同样阻断 GIR；D4/S4 条件不变 |
| `CaptureAfterRecursiveCall` | `captures.cpp:175` | 无 | `SemanticDiag::CaptureAfterRecursiveCall` | 不改 | 旧 builder | 无 | 建图内部不变量；S3-4 不判、不报、不记录 | 不适用 |

补：`ClosureAssignsCapturedName` 的 shown 名在旧代码取 `originNames_[origin]` 否则 `name`；新直接用绑定名/`moduleLevelName(target->name())`。单错测试已钉的名称一致；更复杂的同名遮蔽若出现，按 D-1220-57 在 S3-5/S4 复核（当前 D3 活例不涉及）。

### 3.5 多错与 GIR 关系（必须写进实现说明）

- 检查器 D3 报错 → `module_source.cpp:226` 返回 false，GIR 不建；旧 builder 的 D3 不会补报。故**只覆盖部分形态时，任何同程序混有未覆盖 D3 的案例都可能丢诊断**。
- 当前 D3 活例中：
  - 单错：`compile/stream`（stream）、`compile/state_escape` 5 例（直接写）、`var_closure` 三个负例（直接/var 参数/就地）、`effects_syntax`、`masking_transition` 等。
  - 多错：`linear/var_reference.var_capture.default`（三处**全复合**）；本票对复合不报，检查器 0，旧 builder 三条全报 → 不丢；整树 fast 必须验证。
  - `err_closure_assigns_let`（单错，`ImmutablePassedToVarParam`）：本票跳过 let，旧 builder 行为不变 → 保持。
- 需额外留意“**stream 捕获 + 别的 D3 写**”同程序：旧 builder 在捕获处先报 stream 并中止；检查器若先报别的直接写，会改变首错/条数（若 stream 本身未覆盖则旧 builder 仍会 stream）。当前 D3 活例无此混合；整树 fast/`fe-snapshot` 必须按案例分类。
- 若未来发现同程序“直接写 + 复合写”或“stream + 直接写”并在 S3-4 下丢诊断，处置顺序：先缩窄（不报直接）或提前做 S3-5，不改期望掩盖。

---

## ④ 计数收敛与临时探针撤除

### 4.1 新增计数（永久；不是探针）

| 计数 | 定义（收敛到的事件） | 用途 |
|---|---|---|
| `typecheck.capture.functions` | 正常 pass 中进入 `walkFunctionBody` 且捕获门启用（非 overlay/非私有实例）的**函数体**次数 | 说明捕获分析实际覆盖的函数体；与 `walkedBodies_`/facts 对照；不把 overlay 算进去 |
| `typecheck.capture.uses` | D5 写入 `captured=true` 的 **use 节点**去重数（结果 `Binding.captured=true` 的记录数） | D5 收敛的直接读数 |
| `typecheck.capture.bindings` | 至少有一个 captured use 的**声明**去重数 | D5 广度；与 `capture.uses` 互相校验 |
| `typecheck.capture.stream_candidates` | 正常函数体内跨函数的 use，其绑定具体型满足 `streamReadOnce` 的 `(declaration, capturing function)` 事件数（每事件一次） | 表示**应被 stream 规则考虑**的捕获；含不能报的形态 |
| `typecheck.capture.stream_reports` | 上述事件中，S3-4 实际提交 `StreamCaptured` 的数 | 与 candidates 之差 = 留给旧 builder 的已知 stream 残余 |
| `typecheck.capture.write_direct_candidates` | 正常函数体内、Plain+DREF、捕获的 `Kind::Variable` 写点（每节点一次），含随后因 top-level/decorated/stream 跳过者 | 表示直接写规则看到的捕获写；`write_reports` 是其子集 |
| `typecheck.capture.write_reports` | S3-4 实际提交 `ClosureAssignsCapturedName` 的数 | 与直接候选之差 = top-level/decorated/stream 等跳过；**不覆盖**复合/var 形参/路径（另列） |

- 全部在 `run()` 末尾 `phase::count`（fe668 `:5098-5143` 邻域一次）；不改既有计数名/含义。
- `pack` 的 `.write_reports`/`.stream_reports` 语义是“本检查器本模块报了几条”，不是“旧 builder 全部 D3 的替代计数”。回执必须同时给出旧 builder 残余名单。
- 计数去重/集合只用于成员判断和总数；**不按指针/哈希顺序迭代产生诊断或输出**；诊断顺序=正常 walk 顺序，保证确定。计数器总数与事件顺序无关。
- 期望读数（本票口径，具体数值以实现后的 Release 读数为准）：
  - `compile/stream.capture_stream`：`stream_candidates=1`、`stream_reports=1`、`uses>=1`；线 8 列 21。
  - `compile/state_escape`（5 负例）：`write_direct_candidates=5`、`write_reports=5`（每例直接写捕获局部 `var`）。
  - `compile/var_closure`：直接 `write_reports` 覆盖 `err.a_closure_assigns_a_captured_var` 与 `err.an_in_place_operator_on_a_captured_array` 两例；`err.a_captured_name_handed_to_a_var_parameter_inside_the_closure` 为 var 实参（候选不计、报告 0，旧 builder 报）；`err.a_closure_assigns_let` 为 `Local`（不计、不报，旧 `ImmutablePassedToVarParam`）；其余正例不报。
  - `linear/var_reference.var_capture.default`：`write_direct_candidates=0`、`write_reports=0`；旧 builder 报 3（`v`/`out`/`total`），首错 line 34 col 9。
  - `compile/capture_order`：无 D3/stream 语义，`fe-snapshot`/jgir 应字节不变。
  - `#17`：`typecheck.unpack.reports` 不变；D4 不变。
- 若某候选/报告之差的数值与上述预期不符，先回读是否进入 overlay/条件/decorator、是否把 `let`/参数错计为 `Variable`；**不以抬计数代替差异归因**。

### 4.2 临时探针撤除清单

已查 @fe668：

- 树内 **没有** S3-4 之前的跟踪探针；`test/plans/feat/probe/refleak.plan.toml`、`runtime/cost_probes*.plan.toml`、`probe/lease-width/lease_width.plan.toml` 是既有探针，**不删、不动**。
- S3-1/S3-2/S3-3 的探针均只在 `D:\Temp`，未进跟踪树（`git ls-tree ... | Select-String 'fe2-s3'` 无命中）；S3-4 不导回它们。已知可清理的临时物（均在树外，非本票提交；按 Lead 口径可留作读数证据）：
  - `D:\Temp\fe2-s3-loop-probe.mjs`、`fe2-s3-loop-extra-probe.mjs`、`fe2-s3-loop-snapshot.mjs`、`fe2-s3-bind-counters.mjs`、`fe2-s3-bind-determinism.mjs`、`fe2-s3-bind-snapshot.mjs`、对应的 `.plan.toml`/`.cml`；以及 `fe2-s3-277-*` 读数日志。
  - 这些是**树外**临时物；没有跟踪提交，不构成本票 diff。若 Lead 要求物理删除，按这份清单删（不删别人的、不删 `fe2-s3-zero-build-plan.md` 等设计页）。
- S3-4 自己若需 D5/typed-tree 计数探针：放 `D:\Temp` 或构建机 `/tmp/fe2-s3-4-*`，**显式时限**、不提交、不进 `test/cases/`、不在 `test/plans` 留条目；读数记入交回后撤除，交回写“已撤、树内 0 探针、`git status --porcelain` 空”。
- 交回前检查（不构建）：
  - `git -C <S3-4 树> diff --name-only <base>..HEAD -- test | Select-String 'probe|fe2-s3'` 为空；
  - `git -C <S3-4 树> ls-tree -r --name-only HEAD -- test/plans test/cases | Select-String 'fe2-s3'` 为空；
  - `git -C <S3-4 树> status --porcelain` 为空。
- 现有 `test/results/**` 是 ignore 的读数，不是探针；传不到宿主；不拿它当跟踪交付。

---

## ⑤ 验收读数

### 5.1 点名计划

| 计划 | 本票相关 | 期望 |
|---|---|---|
| `test/plans/feat/compile/capture_order.plan.toml` | 无 D3/捕获语义；jgir 确定性 | 字节不变（D5 不输出；若 jgir 有变化先查是否错误改图）；控制组 |
| `test/plans/feat/compile/var_closure.plan.toml` | D3 主体：直接（检查器）、就地（检查器）、var 实参（旧）、`let`（旧 `ImmutablePassedToVarParam`） | 全绿；检查器报告数按 ④；var 实参/let 旧路径不变；不得抢报 let |
| `test/plans/feat/compile/escapes.plan.toml` | **词法转义**（`LexicalDiag::InvalidEscapeSequence`/`UnclosedStringLiteral`，8 条），非 D3 | 全绿；控制组；若 Lead 原意是 `state_escape`，建议加下项而非删除本项 |
| `test/plans/feat/compile/lambda_inference.plan.toml` | lambda 参数推断，非 D3 | 全绿；捕获分析不应改 lambda 推断/报错 |
| `test/plans/feat/compile/var_param_alias.plan.toml` | var 参数/别名，非 D3 | 全绿；`VarArgumentSameRoot` 等不被捕获规则干扰 |
| `test/plans/feat/compile/var_param_function.plan.toml` | var 参数/函数值，非 D3 | 全绿；var 形参不被误报 Closure |
| `test/plans/feat/compile/refwrite.plan.toml` | Ref 写，非 D3 | 全绿；Ref 的合法捕获/写不受影响 |
| `test/plans/feat/linear/closures_and_state.plan.toml` | 闭包/状态行为（12 条），非 D3 | 全绿；正例行为不变 |
| **加** `test/plans/feat/compile/stream.plan.toml` | **唯一 live `StreamCaptured`：`capture_stream`** | 全绿；`capture_stream` 退出 1，line 8 col 21，code `0x030001FA`，输出含“cannot be captured”“a stream is a region's input”；`stream_reports=1` |
| **加** `test/plans/feat/compile/state_escape.plan.toml` | **5 条直接写 D3**（return/field/array/stored_by_callee/into_closure） | 全绿；每例 `ClosureAssignsCapturedName` 由检查器报；输出/位置不变 |
| `test/plans/feat/linear/var_reference.plan.toml`（回归；S3-5 时升为点名判据） | 多错复合写 D3 | 本票：检查器 0，旧 builder 三条全报；退出 1，首错 line 34 col 9，输出含 `'v'`/`'out'`/`'total'` 三句。S3-5：检查器必须同时报全三处 |

说明：`compile/capture_order`、`compile/escapes`、`compile/lambda_inference`、`compile/var_param_alias`、`compile/var_param_function`、`compile/refwrite`、`linear/closures_and_state` 不是 D3 证据，是控制/回归；D3 证据在本票由 `compile/var_closure`、`compile/stream`、`compile/state_escape` 加整树 fast 中的其余 D3 活例承担。若 Lead 坚持原 8 项不增，则 **StreamCaptured 无点名证据**，本页判定验收不完整。

### 5.2 构建、快照、整层与确定性

1. **构建：1 次 Release**（本票唯一构建），经构建机 `camel-remote.ps1`；读数带完整 `[provenance]`（tip、binary built、tier、dirty 空）。S3-4 实现仍按 lane 规则：本机只做语法检查（如做）不构建；不额外起 Debug/Profile。
2. **同一构建整树 fast（退出读数）**：用本次 Release 读 `test/plans` 的 fast 层；与 Lead pin 的基（本票应为 `fe66868a36`）fast 红账按 `plan_id`+用例名逐名比，**新增红 0/新增崩 0**；贴 `[SUMMARY] total/pass/fail/skip` 与真实退出码。`skip` 不算通过；不声称 slow/all。D3 已知活例全在 fast 覆盖内（`compile/stream`、`state_escape`、`var_closure`、`linear/var_reference` 的 fast 条目）。
3. **`fe-snapshot` before/after**：
   - before：基 `fe66868a36` 已有 Release 安装；after：S3-4 的 Release 安装；同一节点、同 `--plan` 集（点名计划 + stream/state_escape；如 S3-5 另加 `var_closure`/`var_reference`）。
   - 命令形如 `node scripts/fe-snapshot.mjs take --out <树外目录> --plan <...>... --camel <install>`；`compare --before ... --after ...`；记录 JSON 结果。
   - 期望：**诊断 name/position 与 canonical jgir 完全一致**（D5 不进图）；覆盖范围内 D3 从 GIR 移到检查器但单错 name/code/position 不变；`linear/var_reference` 三条旧报告不变。若出现差异，逐案例分类（位置错=实现问题；多错数变=范围/多错口径；图变=事故），不能笼统归为“检查器更早”。
   - `fe-snapshot` 用 `--max-errors 0`，会看到全部检查器错误；不能只看第一条。
4. **多错确定性（同一 Release，两次逐字节）**：
   - 必跑 `linear/var_reference` 两次：本票下检查器 0、旧 builder 报 3（`v`/`out`/`total`，line 34 col 9）；stdout/stderr 两次字节一致。
   - 另跑一个**检查器多错**临时程序（树外，带 stdlib 导入/模块已装好；例：两个直接写捕获局部 var 的闭包，或 `state_escape` 风格两例合并）两次；检查器报 ≥2 条 `ClosureAssignsCapturedName`（或一条 D3+一条别的检查器错），两次 stdout/stderr/退出码逐字节一致。探针程序带时限、不提交，读数写进交回后撤除。
   - 若 S3-5：直接用 `linear/var_reference` 两次（检查器 3 条）替代临时程序。
   - 记录 `diff`/hash 结果；**同一 Release、同一模块装好/实例化状态**下重复运行，不重装、不重建。
5. **D4 20 条状态表（本票）**：

| # | D4 诊断 | 目标层（D4 表） | 当前 | S3-4 / S4 |
|---:|---|---|---|---|
| 1 | CollectionKeyNotAllowed | 类型检查（集合键） | GCT+GIR | S3-4 0 站点；S4 仍不删 |
| 2 | ConstasValueNotConstant | 类型检查（constas） | GCT+GIR | 同上 |
| 3 | DimensionMismatch | 类型检查（extent） | GCT+GIR | 同上 |
| 4 | DuplicateParameter | 名字层 | GCT+GIR | 同上 |
| 5 | ExpressionNestedTooDeep | 前端/GCT 深度限 | GCT+GIR | 同上 |
| 6 | ImportedModuleHasErrors | 模块装载 | GCT+GIR | 同上 |
| 7 | InvalidTypeArgument | 类型检查 | GCT+GIR | 同上 |
| 8 | LambdaParameterWithoutType | 类型检查 | GCT+GIR | 同上 |
| 9 | LiteralNotRepresentable | 类型检查 | GCT+GIR | 同上 |
| 10 | OperatorOverloadInvalid | 类型检查 | GCT+GIR | 同上 |
| 11 | PackExpansionNeedsOnePack | 类型检查（rest/pack） | GCT+GIR | 同上 |
| 12 | Redeclaration | 名字层 | GCT+GIR | 同上 |
| 13 | RestArgumentNotLast | 名字层 | GCT+GIR | 同上 |
| 14 | StaticMatchPatternCannotMatch | ③ | GCT+GIR | 同上 |
| 15 | StaticMatchUnreachableCase | ③ | GCT+GIR | 同上 |
| 16 | TaggedTypeNesting | 类型检查 | GCT+GIR | 同上 |
| 17 | TupleUnpackingCountMismatch | 类型检查（S3 解包） | **GCT(2)+GIR(5)+checker(1，`type_checker.cpp:754`)** | 本票不改；D4 仍非终态；S4 不删 GCT/GIR |
| 18 | TypeFunctionNotApplicable | 类型检查（②） | GCT+GIR | 同上 |
| 19 | UnresolvedReference | 名字层 | GCT+GIR | 同上 |
| 20 | UsesPromiseViolated | FE-5 | GCT+GIR | 同上 |

- 20 条**零删除、零终态、零新增报点**；D3 不在 20 条内。#17 的检查器报 1 处自 55b9 起已有，S3-4 不增不减；GCT 2/GIR 5 仍留，S4 删除仍受 ②/④ 约束。
- D4 表来源/逐条状态见 `D:\Temp\c1216-218-d4-table.md`；本页不复制其长理由，只固定“本票不动”。

### 5.3 S4 状态（本票交付后）

| S4 点 | 状态 | 依据 |
|---|---|---|
| `captures.cpp:204` StreamCaptured 删除 | **阻塞** | 本票只 `let` 定值；参数/可变/循环/未走体旧 builder 仍报 |
| `captures.cpp:328` ClosureAssignsCapturedName 删除 | **阻塞** | 本票只直接局部 var；`builder_with.cpp:68`/`builder_operator_writes.cpp:412` 两处与复合/路径/顶层等仍留 |
| `captures.cpp:175` CaptureAfterRecursiveCall | **保留** | 建图内部不变量，本票不迁 |
| S4 的 #17 删除 | **不变** | 仍 ②/④ 前置；本票无动作 |
| S4-1 现树 | **不改** | `lane/release-0-3-0-s4-1-old-paths@27c44469e5` 不在本票授权面；其 D3 处保持“不删或等覆盖” |
| D4 20 条 | **不变** | 无删除/终态 |

---

## ⑥ 待决策点（问题 + 默认）

| # | 问题 | 默认（若未回复） | 影响 |
|---:|---|---|---|
| 1 | S3-4 是走 A（窄口径 + 报请 S3-5）、B（扩到 var 形参/复合写）、还是 C（另开写规则票）？ | **A**；S3-5 先报、不建 | 选 B/C 需重估行数、Release 与多错面；选 A 则 S4 D3 删除仍阻塞 |
| 2 | 是否确认 S4-1 本轮**不删** `captures.cpp:204/:328`，D3 删除继续挂起？ | **是，挂起**；S4-1 保持旧路 | 若要求本轮删，先批 B/S3-5，本页窄口径不满足 |
| 3 | 点名计划是否按 5.1 **加** `compile/stream` 与 `compile/state_escape`（保留 `compile/escapes` 作为词法控制）？ | **加两项，保留 escapes** | 不加则 StreamCaptured/D3 直接写缺 live 点名证据；若 `escapes` 是笔误则说明，建议仍保留作控制 |
| 4 | Stream 覆盖是否接受“仅定值 `let`、具体型、唯一值节点”的本票口径；参数/可变/循环/未走体留 S3-5？ | **接受，列已知残余**；`stream_candidates - stream_reports` 显示残余 | 要 parity 则 S3-4 需参数 origin/可变 cell/循环等，规模更大，建议另票 |
| 5 | 直接写是否接受“仅 `Kind::Variable` 局部 var 的 Plain 直接写”；`var` 形参/复合/路径留 S3-5？ | **接受**；不抢 `let`/stream/顶层/decorated；旧 builder 接残余 | 若要求本轮接手，必须整体做 B，不能只接其中一类 |
| 6 | 计数是否允许在计划点名的 `.uses/.stream_reports/.write_reports` 外，增 `capture.functions/.bindings/.stream_candidates/.write_direct_candidates`？ | **允许**；不涉及 D2 记录形状/Diagnostic 集 | 只留三计数则 D5 收敛与残余不可见；可改为临时 probe |

> 以上均为**问题/默认**，不自行加票、不自行扩口径。第 1/2 项联动；若 2 选“本轮删”，1 就不能选 A。

---

## ⑦ 风险与估算

### 7.1 风险（按影响排序）

1. **部分覆盖抢报导致旧报告丢失/首错改变**：检查器一报错 GIR 不建；若同程序还有本票未覆盖的 D3，旧 builder 不会再报。已知最大风险是混合直接/复合写或 stream+写的程序；当前 `linear/var_reference` 全复合，本票不报，安全。缓解：缩窄规则、运行 `var_capture.default` 与整树 fast、`fe-snapshot` 多错对照。
2. **误报 `ClosureAssignsCapturedName` 在旧 builder 允许处**：顶层块局部（owner null 保守跳过反而不会误报，但范围少）、`var` 形参（本票不接）、decorated（已跳过）、`let`（不接）、stream（跳过）。真实误报若有，优先缩窄/停报，不改期望。
3. **`var` 形参/复合/路径写是被忽略的大头**：本票不覆盖 `linear/var_reference` 三条和 `bump(x)`；若 Lead 以为“S3-4 已覆盖 D3”，会误判 S4 前置。已在 ②/⑤ 显式列残余。
4. **Stream 位置错**：必须用 `Binding.valueNode`（NREF 子节点）的 origin，不是声明名/使用点。`capture_stream` 钉 8:21 是硬校验；用声明/使用 origin 会红。窄化副本清 valueNode，避免拿错 origin；代价是 stream 窄化仍走旧 builder。
5. **owner 元数据被窄化/复制覆盖**：`bindValue` 若在窄化副本上统一按当前函数盖 owner，会把“内层闭包中窄化外层变量”误判为同函数、D5 漏；必须保留声明 owner。实现时在 `:4162-4165` 专门处理并在临时 probe 中检查 `nested` 形态。
6. **私有实例门**：`PrivateInstanceGuard` 把 `overlayDepth_` 置 0；只查 overlayDepth 会在实例体里报 D3/写 D5。必须用独立 `captureEnabled_`/门，并在两个 guard 保存恢复；用临时 probe 校验 generic instance 不增加 `capture.*`。
7. **条件/decorator 漏/误**：条件已由 overlay 门关；decorator 在 `endBody` 后不走捕获。若旧 builder 在 decorator 内捕获/报，D5 少、旧 builder 接 D3；当前无 live 测试，列残余。
8. **头文件搬移**：`streamReadOnce` 从 `captures.cpp:29-52` 搬 gct 头；若 include/符号处理不当会编译错或改变深度上限（depth>8）。必须原样搬，保留默认参数；`captures.cpp:202` 调用不变；构建/整树 fast 验证。
9. **D4/生成物**：不碰 registry/D4 表，不触发生成物；若改 `typed_tree.h` 注释不算生成物；保持 `git diff --stat` 只上述文件。
10. **时间/票预算**：A 方案 1 Release 可完成；B 方案额外实现 + 多错验证，可能需要第 2 次 Release（先报）。S3-5 是另一票 1 Release；不要在本票偷偷带入。

### 7.2 估算（行数=净增，含新文件；不含读数页）

| 方案 | S3-4 估算 | 额外票 | Release/票 |
|---|---:|---|---|
| A（推荐） | ~550–700 行（新 `.h/.cpp` 约 380–480；`type_checker` 约 150–220；共享头/搬移约 20–30；注释/计数约 20） | S3-5 写穿+stream 残余 ~300–450 行 | S3-4 1 Release；S3-5 1 Release |
| B | ~850–1050 行（写穿路径 +250–350） | 若 stream parity 另票 ~300–500 | S3-4 1 Release（若多错返工可能第 2 次，先报） |
| C | ~400–500 行 | S3-5 写规则 ~400–550 | 各 1 Release |

- 工期粗估：A 实现+读数约 1.5–2 个工作日；B 约 2.5–3.5 个工作日；不含排队/评审。S3-5 另计 1.5–2.5 日。
- 本次任务本身（零构建）约 45–60 分钟；本页完成即交回。

---

## 附：来源与复核

- 输入：`D:\Temp\fe2-s3-zero-build-plan.md`（D3/D5 §2.12，`:242-256`；文件/线表、D4、验收、估算）；`D:\Temp\fe2-s4-review.md`；`D:\Temp\fe2-s4-zero-build-summary.md`；`D:\Temp\c1216-218-d4-table.md`；`D:\Temp\notes-1000-batch.md`；S3-3 land `6d46342c58` / develop `55b9d13ce4`；S4-1 实测（Lead）。
- 代码复核 @fe668：`type_checker.cpp` blob `a4d7292d9c...`（与 387e 的 `a04d067989...` 只差 `5f535e3f` 在 `:4778` 附近的 interval 类型 +12 行；`<4778` 锚点及 `:754` 不变）；`captures.cpp` blob `acaca407...`；`gct/typed_tree.h` blob `00322e13...`；`capture_analysis.*` 不存在；检查器 `SemanticDiag::` 唯一 `:754`；`git status --porcelain` 中只有别道在工作树里的 `M type_checker.cpp`（未入页、未触碰）。
- 点名计划复核：`compile/escapes` 8 条词法；`compile/stream.capture_stream` line 8/21 code `0x030001FA`；`compile/state_escape` 5 条直接 D3；`compile/var_closure` 直接/var 形参/就地 + let；`linear/var_reference.var_capture.default` 三处复合、首错 34:9、输出含 `'v'`/`'out'`/`'total'`。
- 本页未构建、未跑测试、未提交、未建枝、未修改任何跟踪文件；当前共享工作树 `git status --porcelain` 只有别道的 `M src/compile/src/typecheck/type_checker.cpp`（本次只读核查时已有，非本页改动；本页未触碰它，也未据此改锚点）。