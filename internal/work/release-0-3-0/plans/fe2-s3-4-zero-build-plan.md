# FE-2 S3-4 零构建设计（B/R1 口径）：正常走到捕获 / D5 / D3 两条 / #17 复核

> 只读设计页。**不构建、不跑测试、不提交、不建枝、不改任何跟踪文件**；本页 R1 版已入库，草稿留在 `D:\Temp`。
> 复点：`origin/integration` = **`6db4e7abbaf27dc744c0dd448b34469e0d0ed563`**（2026-12-20 19:03 复核；docs）。`src/`、`test/` 与 `fe66868a36` 相同；**S4-1/批 49 尚未落点**，落点后重取全部锚点。`type_checker.cpp` blob `a4d7292d9cba10086287344ce9d52a80230666eb`、`captures.cpp` `acaca407656fd0fc43cfa6f47afb7c1dbb6da210`、`typed_tree.h` `00322e133df4b69803545517615ecf3cfee49399`（按 `fe668`，同 `83f6`）；以下源码锚点按这组 blob。
> **本页是 D-1220-100 后的 R1 版**：S3-4 只做**正常走到**的全部形态 + D5 + 计数 + 点名计划；**未走体/实例体、按需捕获通道、GIR 诊断汇接入一律不做，归 ②**（原则 5.5：泛型函数体在实例化时检查；② Q2：每实例克隆子树及记录；C-1216-280 验收）。旧 D-1220-97 / Lead 批准的 2-Release 方案已被 D-1220-100 覆盖，本页不执行；B 的剩余部分不留成 S3-4 待办。
> 仓库内 `internal/work/release-0-3-0/plans/fe2-s3-4-zero-build-plan.md` 在 `6db4e7abba` 时为 full B（524 行）；自 `5de3e0596f` 起仓库内为本 R1 版（505 行）。
> 本页只做设计与报价；**1 票 1 Release** 的报价待决策者认后才开工。

## 结论（给决策者先看）

1. **S3-4 的 R1 可以写全“正常走到”**：直接写、复合写、路径写、`var` 形参、`var`/`with` 实参；stream 的 `let`/参数/局部 `var`/循环/匹配/解包/窄化。这些体由正常 `run()` 走到，`StreamCaptured` 与 `ClosureAssignsCapturedName` 一起转由检查器报；D5 同笔填 `captured`。
2. **正常 walk 之外的未走体/实例体不做，归 ②**：泛型实例、rest、`constas`、`with-rest`、head、open-rank、non-concrete 等由 `walkFunction` 跳过、GIR 才建。按原则 5.5，泛型函数体在**实例化时**检查；② Q2 让每个实例克隆自己的 GCT 子树并持有它的 `TypedTree` 记录。因此实例体/未走体的捕获检查由 ② 承接（C-1216-280 验收已写入），S3-4 不另开按需捕获通道或 GIR `diags_` 钩子——那是第二条路，② 落地后还要拆。
3. **票形：1 票（S3-4）/ 1 次 Release**。R1 = 正常走到全部形态 + D5 + 计数 + 点名计划 + 4 个常驻用例；报价 **1,120–1,680 行**（含常驻用例约 70–130 行，不含生成物），约 **3–4.5 开发日**。**S4 删旧报点的前提是 S3-4 R1 + ② 都落**，不能只看 R1。
4. **R1 要过的硬门**：写点优先级门控不抢旧诊断；stream 的 origin 在可变/循环/匹配/解包上逐类对齐；`let`、`NoMatchingFunction`、`UnusedPureResult` 等控制不被抢；D4 20 条零变动、#17 不动；D5 只填字段。任何一项不成立，停手报，不用旧 builder 留口或硬报。
5. **点名计划**：原 8 份保留，另加 `compile/stream`、`compile/state_escape`（保留 `compile/escapes`，它是词法转义，不是 D3），并新增 `compile/stream_capture`（4 个正常走到常驻用例；见 4.2）。`linear/var_reference` 的三处复合写必须同一次检查里全部由检查器报（首个 `34:9`，正文含 `'v'`/`'out'`/`'total'`）；`compile/var_closure` 的三处 Closure 同样全由检查器报；`let` 仍走旧 `ImmutablePassedToVarParam`，不能被 Closure 抢。
6. **未走体/实例体的常驻用例与探针不在 R1**：泛型实例体、rest 内联体两个用例移出，归 ②（见 4.2/4.5）；R1 的 4 个常驻用例是 stream 的 `var`/循环/`match`/解包，属验收必要条件。D4 20 条一条不动、零删除；#17 仍只多 checker 1 处；D5 只填现有字段，不改记录型。

---

## ① 范围、起手核查与不做的事

### 1.1 起手核查（@`6db4e7abba`；代码同 `fe668`）

| 检查项 | 实测 | 对 S3-4/R1 的含义 |
|---|---|---|
| 当前尖 | `6db4e7abba`（19:03 复核；docs）；`src/test` 与 `fe66868a36` 相同；S4-1/批 49 尚未落点 | 代码锚点仍按 `fe668` blob；49 落点后先重取锚点 |
| 仓库内页 | `6db4e7abba` 时是 full B（524 行，与本页旧版同 blob `73bc524189...`）；R1 版 505 行已入库（`5de3e0596f`） | 本页=仓库内 R1 版；旧 B 页作废 |
| S3-3 落地 | 类型/绑定/循环/解包/窄化记录已有；`src/compile/src/typecheck/capture_analysis.*` 不存在 | S3-4 新建捕获分析；不复用 builder 的捕获表 |
| 检查器 D3 | `type_checker.cpp` 仅 `:754` 一处 `SemanticDiag::`（`TupleUnpackingCountMismatch`）；D3 0 | R1 是 D3 第一次由检查器报（仅正常走到） |
| D5 字段 | `gct/typed_tree.h:83-98`，`BindingRef::captured` 及注释“A use of the declaration from inside a nested function body (S3-4 fills this)”；无写入者、无读者 | R1 填正常走到的该字段；不加字段、不改记录型 |
| 旧 D3 | `gir/captures.cpp:202-207`（Stream）、`:300-330`（Closure，报点 `:328`）；调用点 `gir/builder_operator_writes.cpp:410-412`、`gir/builder_with.cpp:66-68` | R1 不改旧 builder；两处旧报点保留到 S4；未走体/实例体的旧报点继续由旧 builder 报，直到 ② |
| 检查器/GIR 时序 | `module_source.cpp:202-214` 检查器在 GIR 前；`:226` 有错即返回；`buildProgram` `:242-245` 另有 gate | 正常走到的 D3 会在 GIR 前中止；未走体/实例体的 D3 不由本票检查器报（归 ②） |
| 工作树 | 本页只在 `D:\Temp`；未触碰代码。当前 `fn-values` 是 S4-1 车道，S3-4 新树 `D:\Projects\Camel-wt\s3-4-capture` 等 49 落点后建 | 所有代码锚点取提交内容，不取工作树；落点后重取 |

### 1.2 B/R1 的范围（只列正常走到）

**捕获绑定形态（D5 与 stream 判定都覆盖）**：

- 顶层 `let`、局部 `let`、局部 `var`；
- 普通参数、`with` 参数、`var` 参数（含 `with var`）；
- 循环状态（`loop state`）与循环元素（`for`/`foreach`/`each` 体中的元素绑定）；
- `match` 的 case 绑定、解包/元组绑定、窄化后的绑定视图；
- 闭包/嵌套函数、递归闭包、lambda 作为实参时创建的函数体；
- 顶层值、被装饰的当前函数、`#impl`/私有体中的捕获（按旧 builder 各自的豁免规则，见 3.3/3.4）。

**写形态（Closure）**：

- 直接写（Plain `x = e`），`x` 为捕获的局部 `var` 或 `var` 参数；
- 复合写（`x += e`、`x /= e` 等），根为捕获的可写名；
- 路径写（`xs[0] = e`、`xs.f = e`、`xs[i].f = e`），plain 与 compound；
- `var` 参数调用实参（普通调用、`with` 调用、命名实参、缺省/rest 映射后的 `var` 位置、部分应用中的 `var` context 参数，按旧 builder 实际会报 Closure 的路径）；
- 直接写中的就地改写形态（`xs = xs->sort`，`compile/var_closure` 的 `err.an_in_place_operator_on_a_captured_array`）。

**stream（StreamCaptured）**：

- `let` 初始值、参数、局部 `var` 的当前值、循环状态/循环元素、`match`/解包/窄化绑定、顶层值/装饰函数内的绑定。详见 3.3。

**本票不做（归 ②）**：

- **未走体/实例体**：泛型实例、rest、`constas`、`with-rest`、head、open-rank、non-concrete 等被 `walkFunction` 跳过、GIR 才建的体；其捕获检查（D3/D5）归 ②。
- **按需捕获通道**：不新增 `CaptureEvent`、不新增对 GIR `diags_` 的捕获提交、不在 `instanceFunction`/rest build 点挂钩；不设“第二条检查路径”。
- 因此 R1 的 D3/D5 只覆盖正常走到；未走体/实例体的旧 builder 报点在本票后仍在，直到 ② 落地。

### 1.3 明确不做

- 不改旧 builder 的报点、不删 `captures.cpp:204` / `:328`（S4 的事；前提 R1 + ② 都落，见 4.7）。
- **不做未走体/实例体捕获**：不加按需捕获通道、不接 GIR `diags_`、不在 `instanceFunction`/rest build 点挂钩；归 ②（1.2、3.5）。
- 不改 `capture_after_recursive_call`（`:175`，旧 builder 的内部不变量，不是 D3 迁移项）。
- 不引入 SSA 图；不为捕获重建整套数据流。`var` 的“当前值 origin”只用轻量跟踪，不改变类型/绑定决议。
- 不删 Capture port、capture table、`streamReadOnce` 的旧用途；这些等 GIR 捕获后续移除时再处理。
- 不改 D4 20 条、不改 #17 的报点/期望；不改 `compile/escapes`。
- 不在本页阶段写代码、建枝、构建、跑计划；本页不新增仓库内测试/探针。R1 开工后新增 **4 个正常走到常驻用例**（4.2，已批）；临时探针按 4.5。

---

## ② 票数与 Release 预算（D-1220-100 后重报）

### 2.1 票形（已裁）

| 方案 | 票数 | Release | 说明 |
|---|---:|---:|---|
| **D-1220-100（执行）** | **1（S3-4）** | **1** | **R1**：正常走到全部形态 + D5 + 计数 + 点名计划 + 4 个常驻用例。未走体/实例体归 ②，不在本票。 |
| 旧口径（已覆盖，不执行） | 1 | 2 | 旧 D-1220-97 / Lead 批准的 two-Release：R2 做未走体/实例体按需捕获 + GIR 当前诊断汇 + 探针 + 最终验收；D-1220-100 已裁掉，理由见 3.5。 |
| A / S3-5（作废） | 2 | — | A 窄口径把未走体推给 S3-5；已被 D-1220-100 的“R1 + ②”取代。 |

> **S4 删 `captures.cpp:204/:328` 的前提是 S3-4 R1 + ② 都落**；R1 内不删旧报点（4.7）。R1 的完成不等于 S4 的前提完成。

### 2.2 工作量估算（净增/改动，不含已有 S3-3）

| 工作块 | 代码量（行，估） | 说明 |
|---|---:|---|
| 捕获分析核心 + D5 填充（新建 `capture_analysis.*`、类型检查器帧/owner） | 350–500 | 名称集合、声明 owner、使用记录、嵌套函数帧、D5（仅正常走到） |
| 正常走到：写形态（直接/复合/路径/var 实参） | 300–450 | 含解析后实参映射、旧 builder 报点对照、优先级门控 |
| stream 正常形态 + origin 助手 | 250–350 | `let`/参数/var/循环/匹配/解包/窄化；共享 `streamReadOnce`、参数/绑定 origin |
| 共享头/旧路径接线/检查器 plumbing/计数 | 150–250 | 移动 `streamReadOnce`、`parameterPortOrigins` 纯化等 |
| **小计（不含常驻用例）** | **1,050–1,550** | 约 3–4 个开发日；1 次 Release |
| 常驻用例（4 个，已批） | +70–130 | `test/cases/compile/stream/` 4 个 + 新 `stream_capture.plan.toml`；AST/coverage 生成物另计 |
| **合计（R1）** | **1,120–1,680** | 约 3–4.5 开发日；**1 票 / 1 次 Release** |

- **不再含旧 B 的“未走体/实例体按需捕获 + 事件接入”约 250–400 行**；这归 ②，不计入本票。
- **常驻用例从 6 个减到 4 个**：旧 +100–200 的 6 用例（含泛型实例体、rest 内联体）改为 +70–130 的 4 个正常走到用例；两个移出的用例见 4.2/4.5，归 ②。
- **与 A 的关系**：A 约 550–700 行 + S3-5 约 300–450 行；本 R1 约 1,120–1,680 行。多出的主要是全写形态、stream origin 对等和逐类门控；未走体/实例不在本票。**R1 不能单独满足 S4 删除；A/S3-5 的缺口由 ② 承接，不再留 S3-5。**

### 2.3 一次 Release 的边界

- **R1（S3-4 本票）**：正常 `run()` 与 `walkFunction` 能走到的全部形态。含 D5、stream 的 `let`/参数/局部 `var`/循环/匹配/解包/窄化，以及直接/复合/路径/var 实参写；点名计划中的 `compile/var_closure`、`linear/var_reference`（三处复合写全部检查器报）、`compile/state_escape`（五处直接写）、`compile/stream`（顶层 `let` 捕获）应在本 Release 转由检查器报；新增 `compile/stream_capture` 的 4 个常驻用例。**本 Release 不删旧 builder。**
- **不做，归 ②**：未走体/实例体（泛型、rest、`constas`、`with-rest`、head、open-rank、non-concrete）的捕获检查、按需捕获通道、GIR 诊断汇接入、其探针与 2 个常驻用例。**只有 R1 与 ② 都全绿后，才满足 S4 删除的前提。**

---

## ③ 承接设计、每类锚点、判定点与旧 builder 对照

### 3.1 一条通道：正常检查器；未走体/实例体归 ②

**正常走到**：

```
TypeChecker::run
  -> walkFunction / walkFunctionBody
     -> 捕获分析（与 S3-3 的类型/绑定/循环记录同一遍）
     -> D5 写 BindingRef::captured
     -> 直接写入 TypeChecker 的 diagnostics（现有 SemanticDiag 汇）
  -> run() 末尾打印计数
module_source.cpp 在 GIR 前检查错误；有错则不进入 GIR
```

- 规则只在检查器一侧；不再使用 GIR 的 `capturedValues_`/`captureOriginOf_`/`originNames_` 等表。
- 直接写、复合写、路径写、`var` 实参都在正常 walk 里能遇到目标/实参；关键是**判定时点**（3.3–3.4）和**不抢旧诊断**（3.6）。
- **R1 只有这一条通道**：没有 on-demand 捕获、没有 `CaptureEvent`、没有 GIR `diags_` 的捕获提交/abort 路径。

**未走体/实例体：不做，归 ②**：

- `walkFunction:4281-4297` 的 skip：native/no body/rule、`funcType == nullptr`、`!isConcrete(declared)`、`hasRest()`、`hasConstas()`、`hasWithRest()`、`headTypeParamsOf(node) != nullptr`；这些只调用 `walkConditionOf` 后返回，不进入 `walkFunctionBody`。GIR 之后才建它们（泛型实例经 `typedInstanceFunction`，rest 经 `inlineRestCall` 等）。
- **为什么归 ②**：原则 5.5（`docs/design-principles.cn.md:445`）规定泛型函数是子图模板，**每用一组具体类型调用，函数体在这时检查**；② Q2（D-1220-55 Q2=A，`internal/work/release-0-3-0/plans/fe2-2-zero-build-plan.md:25`）规定**只为实际被请求的实例克隆 GCT 子树，克隆子树和它的 `TypedTree` 记录由实例记录持有**。所以实例体/未走体的捕获检查属于 ② 的实例化时检查，已写进 **C-1216-280** 验收。
- **为什么不在 GIR 挂钩子**：那会让同一个检查器绕过正常 `run()`、在 GIR 建出的副本上再跑一遍捕获检查，是给检查器开第二条路；② 的实例克隆/记录到位后还要拆掉。GIR 还有私有 `diags_` 与 speculative 回滚，事件提交或直接 commit 都要额外接一套。**这不是待裁设计，本票不做。**
- **后果**：未走体/实例体的 D3 在本票后仍由旧 builder 报，D5 也不覆盖它们；S4 删旧报点必须等 R1 + ② 都落（4.7）。

### 3.2 D5：每一条捕获使用的 `BindingRef::captured`

- 判定：当前使用的 `BindingRef` 所属声明 owner 与“当前所在函数体 owner”不同，且当前函数体不是被旧规则排除的类，则对该使用节点写 `binding.captured = true`。owner 是**声明所在函数体**，不是使用所在函数体。**本票只在正常走到的函数体上判定。**
- 写入点：`type_checker.cpp:3326` `walkDRef` 取到绑定后、`:3363-3365` `recordBinding` 处；`BindingRef` 的 `captured` 字段在 `typed_tree.h:96-97`。声明节点本身不填（字段注释限定“use”）。
- 嵌套函数帧：`walkFunctionBody:1367` 压栈；`walkFunction:4281` 决定是否走体（`:4292-4294` 的 skip 集合见 3.5）；`instanceFunction:1433-1465` 是实例副本，本票不走。不同函数体中的同名声明分开记录；owner 不因窄化被改。
- 窄化复制（`:4160-4165`）：**保留原 owner，保留 captured 的使用事实**；窄化不是新声明。
- 参数/`var` 参数：`bindValue:1720`、`bindParameter:1733`、`bindTupleParameters:1747-1817` 写入 owner；`var` 可写性仍由现有 `BindingRef.writable` 决定。
- 被装饰的当前函数/顶层值：D5 仍可按“use inside nested function”填；**是否报 Closure 是另一条门**（3.4），不要把 D5 当作 D3 的唯一条件。
- **未走体/实例体**：本票不跑捕获分析，不填其 D5、也不写原模板；归 ②（实例副本的 D5 由 C-1216-280 的实例记录路径承接）。
- 计数：`typecheck.capture.uses` 统计“捕获使用事件”，`bindings` 统计“至少被捕获一次的不同声明”（同一声明多次使用只算一个 binding）；`functions` 统计进入过捕获分析正常走到的函数体。口径在 4.4 展开。

### 3.3 StreamCaptured 的逐类判定

**旧规则（必须对齐的语义）**：

- `streamReadOnce`：`captures.cpp:29-52`，定义 `:35`，默认递归深度 8；真 = `Stream` 类型，或零参/非 with 函数其 exit 递归为 stream；tuple/struct 包着 stream 不算。R1 把该纯函数移到共享头，GIR 与检查器用同一实现（无 builder 依赖）。
- `captureInto`：`captures.cpp:140-210`。先查 late capture（`:168-179`，`:175` `CaptureAfterRecursiveCall`，不是 D3），再建 port、登记 capture table；`StreamCaptured` 在 `:202-207`，origin 是**被捕获的值**的 origin（`nodeDraftOf(origin)`），不是声明名/使用名位置。
- **没有顶层/装饰函数豁免**：`captureInto` 不为 Stream 排除顶层值或当前被装饰图；只有 Closure 的 `closureCapturedName` 排除（`:300-308`，`:302` 当前图被装饰、`:306-307` `program_->topLevelValues_`）。B 必须保留这一不对称。
- 捕获集合键：按（声明、捕获它的函数图）去重；同一 capture port 的重复读不重复报。多个嵌套捕获层各自算一次；顶层值的捕获不因“顶层”而免报 Stream。

**逐类表（正常走到；未走体/实例体归 ②，不在本表）**：

| 绑定形态 | 检查器判定点（@`fe668`，同 `83f6`） | origin（报错位置） | 说明 / 旧 builder |
|---|---|---|---|
| 局部/顶层 `let` | `walkNRef:2891-2932` 记值/声明；`walkDRef:3326` 捕获；`walkFunctionBody:1367` owner | `let` 的值节点；`let x: T` 无值则无 stream 可捕获 | 与旧 `captureInto` 一致；`compile/stream.capture_stream` line 8 col 21 |
| 普通/`with`/rest 参数 | `bindParameter:1733`；`walkDRef:3326` | 形参端口 origin；与旧 `parameterPortOrigins`（`gir/builder.cpp:1256-1292`）同源 | 本表只收正常走到的参数；rest 体未走，归 ②（含 rest pack 内 stream） |
| 局部 `var`（声明初值/再次赋值） | `walkNRef:2891` 初值；`walkAssign:2854`、`walkCompoundWrite:2812`、`recordPlainWrite:2661` 更新当前值；`walkDRef:3326` 捕获 | **第一次捕获时该名字的当前值 origin**；初值来自声明，普通赋值来自写入值节点 | 旧 GIR 取 SSA 当前值；B 只做轻量 value-origin 跟踪，不建 SSA。分支/循环合并无法确定时按“合流点/循环头” origin 记，并用探针打样；见 ⑤ |
| 循环状态（`loop state`） | `walkLoop:3384-3799`；绑定 `:3623`、状态事实 `:3794-3798`；D5 使用 `:3326` | loop state 的初值/携带端口 origin；`LoopStateFact`（`typed_tree.h:104-109`）给状态与 write 事实 | 旧 GIR 在循环头建 port；B 以 S3-3 的事实为输入，不重算循环语义 |
| 循环元素（`for`/`foreach`/`each`） | `walkLoop:3384`；元素绑定 `:3630`、`:3883`；`EachFacts`（`typed_tree.h:122-125`） | 元素源/循环头的 origin；对 derived“each”值取循环读出的元素 origin | 旧 builder 的 loop port；探针覆盖 `foreach`/`each` |
| `match` case 绑定 | `bindCasePattern:4027-4041`、`walkMatchCase:4240`，case 分派 `:4699`；`BindingRef::Kind::MatchBinding` | 被匹配值/投影的 origin（不是模式名字的 origin） | 旧 GIR 的 case port；无现成活例，需探针 |
| 解包/元组绑定 | `bindTupleParameters:1747-1817`；`UnpackFacts`（`typed_tree.h:129-133`）；`recordUnpackFacts:747` | 解包组件值的 origin（尽量取组件源，不取整个元组；不可得时取解包节点并记录差异） | 旧 GIR 逐组件 port；无现成活例，需探针 |
| 窄化视图 | `walkDRef` 的窄化复制 `:4160-4165` | 保留原绑定/value origin；窄化本身不改变 stream 值身份 | 旧 GIR 的 narrow copy 不改变值；探针 |
| 顶层值/被装饰函数内的 stream | 同 `let`/参数/`var`；不套用 Closure 豁免 | 同对应形态；**仍报** | 与旧 builder 一致；不能“顺手”加顶层/装饰豁免 |

**stream 的可变/循环/match/解包细节**：

- 可变：`var` 的**当前值**必须跟踪到“捕获发生的那一刻”，不能一律用声明值。只用轻量的 value-origin 记录（最后一次可确定的写入 / 声明初值；合流用控制点），只影响 origin 位置，不影响 D5/绑定决议；若实现需要完整 SSA 才能对齐 origin，停手报，不偷偷改语义。
- 循环：循环状态属于外层函数体时，闭包捕获它按外层 `var` 的当前值/循环头处理；循环内声明的 `var`/元素在闭包每轮创建时捕获，按该轮的值 origin。`LoopFacts` 已在 S3-3，复用 facts，不重推。
- `match`/解包：没有现成活例；R1 用 4.2 的常驻用例（match/解包各一）钉住；测试未覆盖前不得声称与旧位置逐字一致。

### 3.4 ClosureAssignsCapturedName 的逐类判定

**旧规则（必须对齐的语义）**：

- `closureCapturedName`：`captures.cpp:300-308`。当前图 `nullptr` 或**当前图被装饰**时返回 false（`:302`）；在 `program_->topLevelValues_` 中的名字不视为 captured（`:306-307`）；然后用捕获事实。
- `requireCapturedNameWritable`：`:310-330`。跳过 null/装饰当前图；不在 captured 中则返回；名字优先 `originNames_`，否则原名；在调用方给的 origin 报 Closure；`:328` commit+throw。`originNames_` 是 builder 内的显示名，不是检查器值；R1 的显示名用绑定名（成员 `originNames_` 的等价物只在旧路保留）。
- 两个调用点：`builder_operator_writes.cpp:410-412`（`ssaAssignmentOf`，写要落到捕获名时，**在 RHS 构建之前**）；`builder_with.cpp:66-68`（`requireWritableRoot`，`var` 参数/复合/路径写经过时，报在 `expr->origin()`）。
- 只有**可写的捕获名**（局部 `var`、`var` 参数，或 `var` 的裸名/路径根）才会报 Closure。捕获的 `let` 不是 Closure，旧路报 `ImmutablePassedToVarParam`（`compile/var_closure/err_closure_assigns_let.cml` 的控制）。
- 顶层值/被装饰当前函数在 Closure 上豁免；Stream 不豁免（见 3.3）。

**逐类表（判定点与旧对应）**：

| 写形态 | 检查器判定点（@`fe668`） | 报错位置 | 旧 builder 对应 |
|---|---|---|---|
| 直接 Plain 写：局部 `var` | `walkAssign:2854-2874`（设置/记录目标；`walkDRef:3326` 已标 captured）；目标绑定 `BindingRef.writable` | 赋值节点 `node->origin()`（与旧 `ssaAssignmentOf` 的 `gct->origin()` 对齐；`effects_syntax`/`masking_transition` 的 line/col 固定可对照，`state_escape` 无位置钉、按 code/文本/名字并另比 origin） | `builder_operator_writes.cpp:410-412`，RHS 之前 |
| 直接 Plain 写：`var` 参数 | 同上；目标是 `Kind::Parameter` 且 writable（含 `var` 形参） | 同上；探针验证与旧 `requireWritableRoot` 更靠前的时点一致 | 旧可能经 `builder_with.cpp:66-68`；实测探针 |
| 复合写（`+=`、`/=`, …） | `walkAssign:2854` → `walkCompoundWrite:2812`；根为捕获的可写 `DREF`/路径；`writableTargetRoot:2780` 只给能整体重建的写，不把它当作可报条件 | **写目标表达式的 origin**（`var_capture` line 34/43/54 col 9）；不是 `+=` 运算符 origin | `builder_with.cpp:66-68` 的 `requireWritableRoot`；`compoundAssignmentByRebinding`（`builder_operator_writes.cpp:51-128`）后写；三条必须同批接住 |
| 路径写（plain / compound） | `recordPlainWrite:2661` / `walkAssign:2854` → 目标根 `writableTargetRoot`/绑定；路径根在 `walk` 中记录 | **目标路径表达式（根或整条目标）的 origin**；为与旧 `requireWritableRoot` 的 `expr->origin()` 对齐，先取目标表达式 origin | 旧 `pathAssignmentOf` 后走 `requireWritableRoot`（`builder_with.cpp:49-72`）；根捕获时先拒 |
| `var` 实参（普通调用） | `walkLink:2971-3058` 的 `walk` 子树后，`:3057` `resolveSite`；用 `overload_binding.h:25-64` 的 `BoundArguments`/`planBinding`/`completeForCandidate` 找落在 `var` 参数上的实参与 `var` context 参数；再看实参是否捕获可写名 | 实参表达式的 origin（`compile/var_closure/err_captured_name_handed_to_var_parameter_in_a_closure.cml` 的 `bump(x)` 的 `x`） | `builder_with.cpp:66-68` 经 `requireWritableRoot`；命名/缺省/rest 要按完成后的映射，不能只看位置 |
| `var` 实参（`with` 调用） | `walkWith:3065-3117`，`:3116-3117` 的 partial 分支；同 `BoundArguments` 映射；只对 `withIsVarAt` 的形参 | 实参/with 实参的 origin | 旧 `builder_with.cpp`；部分应用 `f<...>` 与 `VarContextParameterCannotBeBound` 的优先关系需门控（3.6），不得抢报 |
| 就地改写（`xs = xs->sort`） | 同直接 Plain 写的 `walkAssign`；需额外确认 RHS 是会被旧 builder 接受的就地算子（见 3.6） | 赋值/目标 origin；`err_in_place` 只钉 code/文本/名字 | 旧 `ssaAssignmentOf` 的 `:410-412`；测试注释说“rewrite 先于 assignment 结算，rewrite 不跑则成 NoMatchingFunction” |
| `let`/非可写捕获 | 不报 Closure；保留旧诊断（如 `ImmutablePassedToVarParam`） | — | 旧 `closureCapturedName` 只对可写名；`err.assignment_to_a_captured_let_is_refused` 控制 |
| 顶层/被装饰当前函数 | 不报 Closure（`closureCapturedName:302,306-307` 等价门） | — | 与旧同；Stream 不受此豁免 |

**复合/路径/实参的关键语序**：

- `walkAssign` 先走目标/操作数：复合走 `walkAssignOperands:2648`，plain 由 `recordPlainWrite:2661` 内部走目标与 RHS；复合随后走 `walkCompoundWrite:2812`。目标的捕获标记在目标 walk 时已填，写规则在此之后判断“写的是捕获的可写名”。因此 R1 的判定放在**解析后**，不在 walk 目标时抢报；这样 `let`、不可写名、错误路径不会被误判。
- `walkCompoundWrite:2812` 不能因为检查器没有 `Resolution` 或类型不完整就报 Closure；先按 3.6 的门控。
- `walkLink` 在 resolution 前不报 `var` 实参；`BoundArguments` 映射完成后才报，避免把 `let`/常量/非 var 位置报成 Closure。

### 3.5 未走体/实例体：不做，归 ②

**为什么正常 walk 不够**：

- `walkFunction:4281-4297` 的 skip：native/no body/rule、`funcType == nullptr`、`!isConcrete(declared)`、`hasRest()`、`hasConstas()`、`hasWithRest()`、`headTypeParamsOf(node) != nullptr`；这些只调用 `walkConditionOf` 后返回，不进入 `walkFunctionBody`。
- GIR 之后才会建这些体：泛型实例经 `typedInstanceFunction`（`gir/builder_generics.cpp:3165-3181`）调用 `source->instanceFunction(...)`，拿到检查过的副本后 `buildFuncBody`（`:3662-3665`）；实例检查在 `instanceFunction:1433-1465` 的 `PrivateInstanceGuard` 下；speculative 作用域捕获 `BuildAbortException` 后返回 nullptr，否则 rethrow（`:3672-3681`）。rest 体可能走 `restTemplate`/`inlineRestCall`（`builder_call.cpp:990-1001`），不经 `instanceFunction`。
- 检查器只在 `run()` 末尾打印计数（`:5098-5143`），之后才进 GIR；正常 sink 看不到这些体。实例副本的 `PrivateInstanceGuard` 还会把 `captureIdentitiesToTree_` 置 false（`:470-489`），副本上未必有可回放的绑定/值记录。

**为什么本票不做**：

- 原则 5.5（`docs/design-principles.cn.md:445`）规定泛型函数体在**实例化时**检查；② Q2（`fe2-2-zero-build-plan.md:25`）让每个实例克隆自己的 GCT 子树，克隆子树与它的 `TypedTree` 记录由实例记录持有。未走体/实例体的捕获检查因此归 ②；**C-1216-280 的验收已写入这部分**。
- 在 S3-4 里让 GIR 回调检查器、按需跑 `CaptureAnalysis` 并把 `StreamCaptured`/`ClosureAssignsCapturedName` 提交到 GIR 当前 `diags_`，是给检查器开一条**绕过正常 `run()` 的第二条路**；② 的实例克隆/记录到位后还要拆掉，且要额外接 speculative 回滚。**不做；不留成待办，不设 S3-5。**

**本票留下的边界（归 ②，不是 R1 的缺口）**：

- 未走体/实例体的 D3 继续由旧 `captures.cpp` 报；其 D5 不填；R1 的计数不统计它们。**S4 删旧报点必须等 R1 + ② 都落**（4.7）。
- 泛型实例体、rest 内联体的 2 个常驻用例，以及未走体探针（GIR build 路径、speculative、实例 origin），随 ② 的验收做；不在本票（4.2/4.5）。

### 3.6 不抢旧诊断：判定门（R1 的硬要求）

D-1220-57 允许多错数量/顺序不同，但不允许单错程序从旧诊断变成 Closure/Stream。B/R1 的规则是：**只有确认旧 builder 会走到该捕获拒绝时才报**；不能确认则留给旧 builder。若该形态本应正常走到，R1 不得宣称完成（停手报）；若属于未走体/实例体，归 ②，S4 不得删。具体门：

- **直接 Plain 写（局部 `var`）**：旧 `ssaAssignmentOf` 在构建 RHS 前报（`builder_operator_writes.cpp:410-412` 早于 `:419` 的 `visit(written)`）；因此检查器可在目标已解析、绑定为捕获可写名时先报，不必等 RHS 类型完成。**例外**：`xs = xs->sort` 类就地改写，旧 GIR 先结算 rewrite；若 rewrite 不跑，旧报 `NoMatchingFunction`，不是 Closure。B 必须在 S3-3 已有的解析记录里确认该 RHS 会被旧 builder 接受为就地改写；现有 S3 记录没有“in-place rewrite 是否适用”的事实（见 ⑤/5.3），这是 R1 的开放门，不允许用“所有 `xs = xs->sort` 都直接报”糊过去。
- **复合写**：旧 `requireWritableRoot` 在复合操作/写目标达到可写检查时触发；若 `+=` 无对应算子或目标路径不合法，旧先报算子/目标错误。B 只有在 `walkCompoundWrite`/`walkAssign` 的解析与目标路径已按 S3-3 记录成功、且 `var` 根捕获可写时才报；否则留给旧 builder。
- **路径写**：旧 `pathAssignmentOf` 先；路径根捕获时拒。B 只在目标路径的类型/步已成功（`recordPlainWrite` 能落到根或以 `walkAssign` 解析完目标）时报；字段不存在/索引不合法等旧诊断不被抢占。
- **`var`/`with` 实参**：只有调用解析已 `selected`（含普通/命名/缺省/rest/partial 完成映射）且实参落在 `var` 参数上时才报；无匹配/歧义/未定不报。partial 的 `VarContextParameterCannotBeBound` 等旧诊断不能被 Closure 抢。
- **Stream**：只有捕获关系已确定、且该 stream 的类型/值 origin 已确定（正常走到）才报；不要因“可能是 stream”抢报。普通 `let` 的 stream 在值节点已知时与旧同。
- **`let`**：永不报 Closure；保留 `ImmutablePassedToVarParam` 等旧路。测试控制：`err.assignment_to_a_captured_let_is_refused`（case `err_closure_assigns_let.cml`）、`ok.update_reads_a_captured_var`、`ok.a_closure_made_in_each_turn_of_a_loop`、`ok.a_captured_var_assigned_after_the_closure`、`ok.a_captured_var_handed_to_a_var_parameter`（write-back 到不了闭包）、`err.a_discarded_result_of_a_captured_name`、`err.a_captured_nullable_var_is_not_narrowed` 等。
- **就地改写/无匹配/未使用结果控制**：`err.an_in_place_operator_on_a_captured_array`、`err.a_closure_assigns_a_captured_var`、`NoMatchingFunction`、`UnusedPureResult` 的正反例必须逐条跑；若检查器导致单错变名、变码、变位置，停止并报。
- **多错**：检查器可一次报多条（`var_capture` 三处、`state_escape` 五处），但同一输入连跑两次必须字节相同；多错数量/顺序与旧不同可按 D-1220-57 记录，但不能因此丢第二/第三条同一模块的 D3。

### 3.7 文件与行号锚点（@`fe668`，同 `83f6`）

| 文件 | B/R1 中的角色 | 关键行 |
|---|---|---|
| `src/compile/src/typecheck/capture_analysis.h/.cpp`（新） | 捕获分析核心：owner/使用、D5、stream 判定、写规则（正常走到） | 无旧行号；新文件 |
| `src/compile/src/typecheck/type_checker.cpp` | 帧、绑定元数据、walk 接入、D3 报点、计数（正常走到） | `:255` diagnostics；`:348/:452/:478` overlay/guard；`:370-373` 内部 `Binding`；`:445/:470` guards；`:1367-1389` `walkFunctionBody`；`:1433-1465` `instanceFunction`；`:1692` `bindingRecord`；`:1703` `lookupValueBinding`；`:1720` `bindValue`；`:1733` `bindParameter`；`:1747-1817` `bindTupleParameters`；`:2648-2660` `walkAssignOperands`；`:2661` `recordPlainWrite`；`:2780` `writableTargetRoot`；`:2812` `walkCompoundWrite`；`:2854-2874` `walkAssign`；`:2891-2932` `walkNRef`；`:2971-3059` `walkLink`（`:3057` resolve；`:3038-3056` 实参）；`:3065-3117` `walkWith`；`:3326` `walkDRef`；`:3363-3365` `recordBinding`；`:3384` `walkLoop`；`:3623/:3630` loop 绑定；`:3794-3798` loop facts；`:3883` each 元素；`:4027-4041` `bindCasePattern`；`:4160-4165` narrowing copy；`:4240` `walkMatchCase`；`:4259` `walkConditionOf`；`:4281-4327` `walkFunction`（skip `:4292-4294`，条件 `:4325`，body `:4326`）；`:4699` case 分派；`:5036` `run`；`:5098-5143` 计数输出；`:5161` `check`；`:754` #17 |
| `src/compile/include/camel/compile/gct/typed_tree.h` | **不改记录型**；只读 `BindingRef`、`Binding`、`TypedNode`、`LoopStateFact`/`EachFacts`/`UnpackFacts`（`TypedBodySource` 归 ②） | `:83-98` Binding/BindingRef（captured `:96-97`）；`:104-118` loop facts；`:122-125` each；`:129-133` unpack；`:151-169` TypedNode；`:200-208` TypedBodySource（归②） |
| `src/compile/src/typecheck/type_checker.h` | 计数声明（如需要）；不新增按需入口 | 现有公开面；不改 D2 记录 |
| `src/compile/include/camel/compile/gct/stream_read.h`（新）或等价的纯头 | 共享 `streamReadOnce`（从 `captures.cpp:29-52` 移出；GIR/检查器共用） | 无旧行号；移动后旧 `captures.cpp` 调用点改为 include |
| `src/compile/src/typecheck/capture_origin.*`（新，或并入 capture_analysis） | 共享参数/绑定/value origin 纯助手；复用 `parameterPortOrigins`（`gir/builder.cpp:1256-1292`）的规则 | 无旧行号 |
| `src/compile/src/typecheck/overload.h` / `overload_binding.h` | 只读/复用 `Resolution`、`BindingPlan`、`BoundArguments`；不猜位置映射 | `overload.h:67-82` ArgView；`:115+` UseSite；`:150-191` Candidate；`:194-227` Resolution；`overload_binding.h:25-30` BoundArguments；`:36-52` BindingPlan；`:57` planBinding；`:63` completeForCandidate；`:68` signatureNamesReadable |
| `src/compile/src/gir/captures.cpp` | **B/R1 不改旧报点**；共享 `streamReadOnce` 改 include；保留 capture port/table | `:29-52` streamReadOnce；`:140-210` captureInto；`:168-179` late capture；`:175` CaptureAfterRecursiveCall；`:202-207` Stream 报告；`:300-308` closureCapturedName（`:302/:306-307` 豁免）；`:310-330` require（`:328` 报告） |
| `src/compile/src/gir/builder_operator_writes.cpp` | 旧直接写调用点（R1 只读对照） | `:51-128` `compoundAssignmentByRebinding`；`:380` `ssaAssignmentOf`；`:410-412` 直接 Closure 调用；`:471-491` `visitAssignNode` |
| `src/compile/src/gir/builder_with.cpp` | 旧 var 实参/复合/路径调用点（R1 只读对照） | `:49-72` `requireWritableRoot`；`:66-68` Closure |
| `src/compile/src/gir/builder_call.cpp` | 旧写路径对照；rest/generic 归 ② | `:983` assignment 注释；`:2630-2639` compound rewrite |
| `src/compile/src/gir/builder.cpp`（及 builder.h） | 参数 origin 纯助手来源 | `:1256-1292` `parameterPortOrigins` |
| `src/compile/src/module_source.cpp` | 检查器/GIR 时序（只读对照） | `:202-214`；`:226`；`:242-245` |
| `scripts/check-diagnostic-ownership.mjs`、`src/kernel/diagnostics/registry.tsv` | **S4 归属清理**（R1 不改；见 4.7） | 当前 STAGES 无 `typecheck`；D3 registry 归属仍 `gir`（`:648`、`:705`） |

> `type_checker.cpp` 与 `captures.cpp` 的 blob 已复核；上述行号以 `fe668`/`83f6` 代码为准。49 落点后先重取锚点并报差异；本页不据此改语义。泛型/rest build 点（`builder_generics.cpp`、`builder_call.cpp` 的 rest 段、`builder.h`/`TypedBodySource`）归 ②，不在 R1 的改动或接口范围。

### 3.8 D3 诊断文本（原样，S3-4 不改）

| 诊断 | base / 显示 | registry 原文（message） | help 要点 |
|---|---|---|---|
| `StreamCaptured` | `0x0001FA` / `0x030001FA` | `'{0}' cannot be captured: a stream is a region's input, and a closure's body runs outside the region that reads it.` | 写 stream 被读的地方：调用实参/循环 subject；闭包需要就作参数；`f<s>` 的 context 捕获同样拒绝 |
| `ClosureAssignsCapturedName` | `0x000213` / `0x03000213` | `'{0}' is assigned inside a closure, and a closure holds the value the name had when it was made, not the name.` | 三法：返回新值给调用者；写循环状态/`fold`；用 `Ref` |

- `{0}` 的显示名：旧 `captures.cpp` 用 `originNames_` 否则原名；R1 用绑定名（等价）——测试要求名字直接出现在输出（`var_capture` 的 `'v'`/`'out'`/`'total'`；`var_closure` 的 `'xs'` 等）。
- 测试输出 code 是 `0x030001FA` / `0x03000213`（`ast`/layer 前缀由输出格式加，不改 registry base）。`compile/stream.capture_stream` 还断言输出含 `"cannot be captured"`、`"a stream is a region's input"`。

### 3.9 旧 builder → 检查器：逐点对照

| 旧点 | 旧触发/位置 | R1 的新点 | 保持不变 / 注意 |
|---|---|---|---|
| `builder_operator_writes.cpp:410-412`（`ssaAssignmentOf`） | 捕获局部 `var` 的 Plain 直接写；`gct->origin()`；在 RHS 构建前 | `walkAssign` 直接 Plain 规则；赋值节点 origin（或目标同位置） | 同 code/文本/显示名；`state_escape`、`masking_transition`、`effects_syntax` |
| `builder_with.cpp:66-68`（`requireWritableRoot`） | `var` 实参、复合写、路径写绕过 `ssaAssignmentOf` 时；实参/被写表达式 origin | `walkLink`/`walkWith` 解析后规则；`walkAssign` 复合/路径规则；目标/实参 origin | `var_capture` 三处、`var_closure` 的 `bump(x)`；不能按位置猜实参，必须 `BoundArguments` |
| `captures.cpp:310-330`（`requireCapturedNameWritable`） | 共享 Closure 报点，`:328`；`:302/:306-307` 豁免当前装饰图/顶层值 | 检查器的 Closure 规则 + 3.6 门控 + 同豁免 | R1 不改此函数；S4（R1 + ② 后）才删报告；`let` 仍不报 |
| `captures.cpp:202-207`（`captureInto` 的 Stream） | 捕获 stream 值时；值 origin；**无顶层/装饰豁免** | `walkDRef` 的 Stream 规则；同一 value origin 映射；保留无豁免 | `compile/stream` 8:21；顶层 `let` 不能因为 top-level 跳过 |
| `captures.cpp:175`（`CaptureAfterRecursiveCall`） | 捕获发生在递归调用后，builder 不变量 | **不迁移**；R1 不管 | 保留在旧路；不是 D3；S4 不删 |
| `captures.cpp:29-52`（`streamReadOnce`） | stream 类型/exit 递归纯判定 | 移到共享头，两边同用 | 纯函数无 builder 依赖；GIR 行为不变 |

### 3.10 重点用例明细

| 用例 | 旧报告 | R1 后检查器报告 | 验收要点 |
|---|---|---|---|
| `compile/stream.capture_stream` | `StreamCaptured` at `source` 初始值 `count(3)` line 8 col 21；`0x030001FA` | 同一 `StreamCaptured`；顶层 `let` 不是豁免 | line/col、code、输出短语全部不变；D5 标该捕获使用 |
| `compile/state_escape` 五条（`err_escape_return` / `_field` / `_array` / `_stored_by_callee` / `_into_closure`） | 5 条 `ClosureAssignsCapturedName`，均直接写局部 `var acc` | 5 条均由检查器报；同一 run 报全 | 5 条逐条过；无位置钉时仍比 code/文本/名字；多错两次运行一致 |
| `linear/var_reference.var_capture.default` | 3 条 Closure：`nested` 的 `v += by`（line 34 col 9）、`through` 的 `var` 形参 `out += x`（line 43）、`counted` 的 `foreach` lambda 里 `total += x`（line 54） | **3 条全部由检查器同一次报**；首条 line 34 col 9；输出含 `'v'`/`'out'`/`'total'` | 不允许只接住其中一条；不允许 GIR 再报/漏报；两次运行逐字节同 |
| `compile/var_closure` 的 `err.a_closure_assigns_a_captured_var`（case `err_closure_assigns_captured.cml`） | 直接写 `total = total + k`；Closure | 检查器直接写规则 | 同 code/文本/名字 |
| `compile/var_closure` 的 `err.a_captured_name_handed_to_a_var_parameter_inside_the_closure` | `bump(x)`；Closure，报在 `x` | 检查器 `var` 实参规则；`BoundArguments` 知 `bump` 的第一个形参是 `var` | 不能被 `NoMatchingFunction`/其它诊断抢占 |
| `compile/var_closure` 的 `err.an_in_place_operator_on_a_captured_array` | `xs = xs->sort`；Closure | 直接写规则 + 3.6 就地门 | 必须仍是 Closure；若 rewrite 未生成则旧是 NoMatchingFunction，检查器不能误报 |
| `compile/var_closure` 的 `err.assignment_to_a_captured_let_is_refused`（case `err_closure_assigns_let.cml`） | `ImmutablePassedToVarParam`（不是 Closure） | 不报 Closure；保留旧诊断 | 控制用例；不能被检查器规则吞掉 |
| `compile/var_closure` 的 `err.a_discarded_result_of_a_captured_name` | `UnusedPureResult`，带针对 `xs` 的提示 | 不报 Closure；保留 `UnusedPureResult` 与提示 | 控制；说明被丢弃的纯调用仍走旧诊断 |
| `compile/var_closure` 的 `err.a_captured_nullable_var_is_not_narrowed` | `NoMatchingFunction` | 不报 Closure；保留旧诊断 | 控制；`mutableName`/窄化不被 D5 改掉 |
| `effects_syntax.err.capture_escapes` | 直接写局部 `var acc`；Closure | 检查器直接写规则 | line 16 col 9；`compile/escapes` 本身仍绿 |
| `effects.masking_transition.capture_escapes` | 直接写；Closure | 检查器直接写规则 | line 16 col 9 |
| `opt.e9.rc04_seed72`、`opt.inline_cycle` 等 | 各自 D3 直接/复合写 | 检查器对应规则 | 无位置钉的比 code/name；全树快层覆盖 |

---

## ④ 验收、计数、探针、D4 与 S4 撤除

### 4.1 验收判据（R1，1 次 Release）

**共用判据**：

- 点名计划中的 D3 均由检查器报，但**只覆盖正常走到**；检查器不再报不属于它的诊断；旧 builder 在正常走到范围不再抢报（检查器错误在 GIR 前挡住）。若同名正常走到用例仍由 GIR 报，查走漏，不得放行。
- **未走体/实例体**的 D3 仍由旧 builder 报；检查器未报它们**不是** R1 的失败，归 ②（4.7 的删除前提要等 ②）。
- 4.2 的 **4 个常驻用例必须跑过**（不是探针替代）；其余新形态用**临时探针**（4.5），探针在仓库外、带时限、跑后删除；引用时写清 probe 位置、当时运行、之后已撤。
- **阴性/阳性对照**：`err.assignment_to_a_captured_let_is_refused` 不变成 Closure；`ok.*` 控制不变红；`NoMatchingFunction`/`UnusedPureResult` 控制不被检查器抢；旧 `var_capture` 三处不能只剩一处。
- 同一输入连跑两次，输出逐字节相同（至少 `linear/var_reference` 多错、一个混合直接/复合/var 实参的探针、`state_escape`）。
- D4 20 条零变动；#17 不动。
- 不以“编译通过”代替真运行；本票是编译期诊断，验收读诊断输出；若个别探针涉及运行结果，另记真实退出码与输出。

**R1 增量（本票全部）**：

- 正常走到：D5、stream 的 let/参数/局部 var/循环/匹配/解包/窄化（可走到的）、直接/复合/路径/var 实参写。
- 点名：`compile/var_closure`（三处 Closure + let 控制）、`linear/var_reference`（三处复合全检查器）、`compile/state_escape`（五处）、`compile/stream`（顶层 let stream）、`compile/stream_capture`（4 个常驻用例）、`effects_syntax.capture_escapes`、`masking_transition.capture_escapes`；原 8 份控制/回归计划全绿（4.2）。
- 探针：正常形态的路径/var 形参直接写、stream 参数/var/循环/匹配/解包、命名/缺省/with var 实参、就地控制。
- 本 Release 结束仍**不删旧报点**；S4 不开始。

**本票不做（归 ②）**：

- 未走体/实例体按需捕获、GIR 当前 `diags_` 提交/abort、speculative 验收、泛型/rest 探针与 2 个常驻用例；按 ② 的验收（C-1216-280）执行，不在 R1 的判据或完成声明里。
- S4 删除旧报点：**R1 + ② 都落**后才由决策者另行授权；R1 不自行删旧。

### 4.2 点名计划（原 8 份不动，加 3 份，保留 escapes）

**原 8 份（控制/回归，沿用 S3-4 设计页）**：

1. `compile/capture_order`
2. `compile/var_closure`
3. `compile/escapes`（词法转义 8 条，**不是 D3**；保留作控制）
4. `compile/lambda_inference`
5. `compile/var_param_alias`
6. `compile/var_param_function`
7. `compile/refwrite`
8. `linear/closures_and_state`

其中 `compile/var_closure` 同时承担 D3 证据：直接写、`var` 实参、就地写三例由检查器报；`err.assignment_to_a_captured_let_is_refused` 的 `ImmutablePassedToVarParam` 不能被抢。其余控制计划不是 D3 证据，但必须全绿，且 D5/捕获分析不得改 lambda 推断、`var` 别名/形参、`Ref` 写、闭包/状态的正例行为。

**D3 证据/新点名**：

- `compile/var_closure`（原 8 之一）：直接写、`var` 实参、就地写三例 Closure；`err.assignment_to_a_captured_let_is_refused` 仍 `ImmutablePassedToVarParam`；
- **加** `compile/stream`（`capture_stream`：**现有**唯一 `StreamCaptured` 活例；R1 另加 4 个见下）；
- **加** `compile/state_escape`（5 条直接写 D3）；
- `linear/var_reference`（原 8 之外，R1 的**硬判据**）：三处复合写必须同一次检查里全由检查器报，首错 `34:9`，输出含 `'v'`/`'out'`/`'total'`；
- `effects_syntax.capture_escapes`、`masking_transition.capture_escapes`、`opt.e9`、`opt.inline_cycle` 等其余 D3 活例由受影响计划/整树快层覆盖；
- `compile/var_closure` 的控制条目逐条跑：`ok.update_reads_a_captured_var`、`ok.a_closure_made_in_each_turn_of_a_loop`、`err.assignment_to_a_captured_let_is_refused`、`err.a_discarded_result_of_a_captured_name`、`err.a_captured_nullable_var_is_not_narrowed`、`ok.a_captured_var_assigned_after_the_closure`、`ok.a_captured_var_handed_to_a_var_parameter`、`ok.a_captured_var_written_after_its_closure_is_put_into_an_array`。

**常驻回归用例（4 个，R1 新增，已批）**：

- 新计划文件 `test/plans/feat/compile/stream_capture.plan.toml`（计划路径 `compile/stream_capture`），4 条 negative：
  1. `stream_capture.var_origin` ← `test/cases/compile/stream/capture_var_origin.cml`：局部 `var source: int..` 重新赋值后由闭包捕获；钉**捕获时的当前值** origin。
  2. `stream_capture.loop_origin` ← `capture_loop_origin.cml`：循环状态/循环元素上的 stream 在闭包创建时捕获；钉循环绑定的 origin。
  3. `stream_capture.match_origin` ← `capture_match_origin.cml`：`int..?` 经 `match` 的 case 绑定后捕获；钉被匹配值/投影的 origin。
  4. `stream_capture.unpack_origin` ← `capture_unpack_origin.cml`：元组里的 stream 解包成绑定后捕获；钉解包组件的 origin。
- 每条钉 `expect_diagnostic_name = "SemanticDiag::StreamCaptured"`、`expect_diagnostic_code = "0x030001FA"`、捕获名与 line/col；**具体行列在实现时按旧 builder 实测后写入，不先猜**（旧 builder 的 origin 是基准）。四条都必须能对旧代码也复现 `StreamCaptured`，否则该形态不是 R1 的活例，停手报。
- 4 个 `.cml` 的 AST 记录用 `-UpdateAstHashes` 重录；`coverage-table` 由合并批/生成工具重生成；这两类生成物不计手写行数。手写 4 个用例 + 计划约 +70–130 行。
- **移出 R1、归 ②**：泛型实例体、rest 内联体的 2 个常驻用例；R1 不建、不列为验收、不占报价。这两条随 ② 的验收（C-1216-280）补。

**原 8 项不增的限制已解除**：`StreamCaptured` 与 `state_escape` 五条需要点名证据，`compile/escapes` 不能替代 `compile/state_escape`（前者是词法转义）；本页按批准加 `compile/stream`、`compile/state_escape`、`compile/stream_capture`。

### 4.3 验收读数与工具（与既有 S4 口径一致）

- **前后 `fe-snapshot`**：以 S3-4 R1 起跑时的尖为 before、R1 尖为 after；`take --out <dir>`、`compare --before --after`，覆盖点名计划（若工具支持 `--plan`）；D3 诊断文本/位置差异必须能归因：旧 GIR → 新检查器的同一 code/name/position，或经批准的多错差异。
- **全树快层 / 受影响层**：R1 是编译期语义迁移，受影响的是点名计划 + 4 个常驻用例 + 新探针；按车道口令跑受影响层，不自行下整树结论；若最终验收要求全树，另按批准范围跑。读数要贴 `[SUMMARY]` 与真实退出码，不只报“0 致命”。
- **determinism**：同一输入两次 `--diag-format json --color never --max-errors 0`（或计划 runner 的重跑）逐字节 diff；至少 `var_reference`、`state_escape`、一个混合探针。
- **D4 表**：复查 20 条键/归属/报点；R1 不增删。另记 D3 当前检查器/旧 builder 的报点迁移（4.6 之外）。#17 仍 checker 1 / GCT 2 / GIR 5。
- **编译/测试读数**：R1 要真跑受影响计划、4 个常驻用例与探针；探针若需要构建，使用批准后的构建方式；本页阶段没有构建读数。失败先取回 stdout/summary 再归因，不手工复跑同一用例冒充读数。

### 4.4 计数（R1：保留 A 的 7 个名字，增补写形态）

**正常走到（`run()` 末尾打印）**：

| 计数 | 含义 |
|---|---|
| `typecheck.capture.functions` | 进入捕获分析的正常走到函数体数（不含实例副本） |
| `typecheck.capture.uses` | 捕获使用事件数（D5 写入次数） |
| `typecheck.capture.bindings` | 至少被捕获一次的不同声明数 |
| `typecheck.capture.stream_candidates` | 被捕获关系确认、按 `streamReadOnce` 判定为 stream 的候选（正常走） |
| `typecheck.capture.stream_reports` | 实际报出的 StreamCaptured（正常走） |
| `typecheck.capture.write_direct_candidates` / `.write_compound_candidates` / `.write_path_candidates` / `.write_vararg_candidates` | 各写形态候选（正常走；各入口独立计数） |
| `typecheck.capture.write_reports` | 实际报出的 ClosureAssignsCapturedName（正常走合计） |

说明：

- `run()` 的计数在 GIR 之前打印；**本票不统计按需/未走体**，也没有 `unwalked_*` 计数。`stream_reports`/`write_reports` 只统计正常走到；未走体/实例体的 D3 仍由旧 builder 报，计数不覆盖它们（归 ②）。交接时不得把 `stream_reports=0` 解释成“全部 stream 都无报”，必须带“正常走到”的范围。
- 同一绑定多使用去重为 `bindings`；同一（声明、捕获函数）不重复报；多错继续报、不早停（除非旧 builder 本身早停，按旧行为）。
- 这些计数是新的 phase counter 名，不是 D2 记录字段；不改 TypedTree 形状。若实现发现需要新增记录型，先报。
- A 的 7 个候选名全部保留；R1 只增补 `write_compound_candidates`、`write_path_candidates`、`write_vararg_candidates`。以本表为准。

### 4.5 探针清单与撤除

**执行方式（批准后才跑）**：探针放在构建机的独立根（如 `/tmp/fe2-s3-4-r1/`），用临时计划/直接命令，带 `timeout`/`-TimeoutSeconds`；脚本或探针不得放进 `test/cases/` 或计划目录；每轮生成与读取分开调用；跑后删除自己的临时目录，报 `git status --porcelain` 与探针位置/时间。沿用现有 tracked 探针（`probe/refleak`、`runtime/cost_probes*`、`probe/lease-width`）不归本票删改。探针数量/时长由 R1 预算控制，按类选取最小可证伪样例。

**正常形态（R1）**：

1. stream 参数（普通/`var`/`with`）捕获；stream 局部 `var` 赋值后再捕获（当前位置）；循环状态/循环元素 stream；`match` case、解包组件 stream；窄化后的 stream（如语言可写）。其中 `var`/循环/`match`/解包四类另有 4.2 的常驻用例，探针只补参数/窄化/其他组合。
2. 直接写 `var` 形参（非复合）；路径写 plain/compound；命名实参/缺省/`with` 的 `var` 位置；`var` 局部直接写与复合写。
3. 阳性对照：`let` 仍 `ImmutablePassedToVarParam`；无匹配 RHS/就地失败仍旧 `NoMatchingFunction`（或旧行为）；`ok.update_reads_a_captured_var` 不误报；顶层/被装饰当前函数的 Closure 豁免与 Stream 不豁免。
4. 多错：同模块直接写 + 复合写 + `var` 实参；重复两次逐字节相同。

**本票不做（归 ②）**：

- 未走体/实例体的探针（泛型、rest、`constas`、`with-rest`、head、open-rank/non-concrete、speculative 实例、实例副本 origin/name）随 ②；R1 不跑、不列为验收。泛型实例体、rest 内联体的 2 个常驻用例也已从 R1 移出（4.2）。

**撤除**：

- 临时探针目录、临时计划、构建机产物全部由本票删除；删除前先列清单（只删自己建、记过清单的路径）；仓库 `test/` 不新增未跟踪文件；最终 `git status --porcelain` 空（已提交的常驻用例与计划不属临时探针）。
- **R1 的 4 个常驻用例随本票提交到 `test/cases/` 与 `test/plans/`**，按 AST/计划规则处理（4.2）；不删，不当作临时探针。`test/selection/coverage-table.json` 与 AST 记录由生成工具/合并批处理，不手工改。

### 4.6 D4 20 条（一条不动，零删除）

| # | 诊断键 | 目标层/归口 | R1 后动作 |
|---:|---|---|---|
| 1 | `CollectionKeyNotAllowed` | 类型检查 | 不删、不迁；原计划 |
| 2 | `ConstasValueNotConstant` | 类型检查（constas 适用/求值） | 不删、不迁；原计划 |
| 3 | `DimensionMismatch` | 类型检查 | 不删、不迁；原计划 |
| 4 | `DuplicateParameter` | 名字层 | 不删、不迁；原计划 |
| 5 | `ExpressionNestedTooDeep` | 前端/GCT 深度限 | 不删、不迁；原计划 |
| 6 | `ImportedModuleHasErrors` | 模块装载 | 不删、不迁；原计划 |
| 7 | `InvalidTypeArgument` | 类型检查 | 不删、不迁；原计划 |
| 8 | `LambdaParameterWithoutType` | 类型检查 | 不删、不迁；原计划 |
| 9 | `LiteralNotRepresentable` | 类型检查 | 不删、不迁；原计划 |
| 10 | `OperatorOverloadInvalid` | 类型检查（不拆） | 不删、不迁；原计划 |
| 11 | `PackExpansionNeedsOnePack` | 类型检查（rest/pack） | 不删、不迁；原计划 |
| 12 | `Redeclaration` | 名字层 | 不删、不迁；原计划 |
| 13 | `RestArgumentNotLast` | 名字层 | 不删、不迁；原计划 |
| 14 | `StaticMatchPatternCannotMatch` | ③ | 不删、不迁；原计划 |
| 15 | `StaticMatchUnreachableCase` | ③ | 不删、不迁；原计划 |
| 16 | `TaggedTypeNesting` | 类型检查 | 不删、不迁；原计划 |
| 17 | `TupleUnpackingCountMismatch` | 类型检查（S3 解包记录） | 不删、不迁；当前 checker 1 / GCT 2 / GIR 5，R1 不改 |
| 18 | `TypeFunctionNotApplicable` | 类型检查 | 不删、不迁；原计划 |
| 19 | `UnresolvedReference` | 名字层 | 不删、不迁；原计划 |
| 20 | `UsesPromiseViolated` | FE-5 | 不删、不迁；原计划 |

- 第 21 个跨层同键 `ValueWhereTypeRequired` 仍在 20 条之外，R1 不碰。
- D3 不在 20 条内；D5 是字段填充，不是新诊断；`CaptureAfterRecursiveCall` 不在表内。
- **归属读数提醒**：`scripts/check-diagnostic-ownership.mjs` 当前 STAGES 只有 parse/gct/gir/library，`typecheck` 不在其中；`TupleUnpackingCountMismatch` 的 checker 报点与 GCT 两处已因 `gir` 归属被视为 off-stage。R1 把 D3 也从 `gir` 迁到 `typecheck`，在旧 GIR 报点尚未删除前，归属读数会把这 2 个新检查器报点算作 off-stage；**R1 不要求这个读数在迁移期为 0**。S4 删除旧 GIR 报点同笔把 D3 registry 归属改到 `typecheck` 并给 guard 增加 `typecheck` stage（见 4.7）；该 S4 前提是 R1 + ②。这不改变 D4 20 条，也不构成 R1 的失败条件，但不能在 S4 后留着旧归属。

### 4.7 S4 能否删 D3：要 S3-4 R1 + ② 都落

**结论**：R1 全绿后，**S4 还不能删**；必须等 ② 的实例体/未走体捕获检查也落并验收（C-1216-280）。**R1 + ② 都落**后，S4 **可以**删 `captures.cpp:204`（Stream 报告）与 `captures.cpp:328`（Closure 报告）；但这必须是一个有清单的 S4 提交，不能由 S4-1 顺手做，也不能在 R1 或 ② 任一未完成时做。

**前提（全部满足才删）**：

1. **R1 验收全绿**：本页 4.1/4.2 的点名计划 + 4 个常驻用例 + 探针 + determinism + snapshot；正常走到的 D3 全部由检查器报。
2. **② 验收全绿**：泛型实例、rest、`constas`、`with-rest`、head、open-rank/non-concrete 等未走体/实例体的捕获检查由检查器在 ② 的实例化路径上做（按 C-1216-280 验收，含 GIR build 路径证据、speculative 没有泄漏、其常驻用例/探针）；R1 与 ② 合计覆盖所有 D3 活形态。任一未落，S4 不删。
3. 3.6 门控通过：`let`、`NoMatchingFunction`、`UnusedPureResult`、就地改写、partial context 等控制不变成 Closure/Stream；单错不换诊断。
4. Stream origin 对齐：`var` 当前值、循环、match、解包、窄化由 R1 的 4 个常驻用例 + 探针钉住；实例/未走体 origin 由 ② 的验收钉住。不能确定的分支在页面记录，相关形态不得宣称“可删”。
5. D4 20 条不动；#17 不动；`compile/escapes` 保留。
6. S4 删除方式正确（见下）；不删 `CaptureAfterRecursiveCall :175`、capture port/table、`streamReadOnce` helper（R1 已共享）。
7. 归属：S4 同笔将 `StreamCaptured`/`ClosureAssignsCapturedName` registry 归属从 `gir` 改为 `typecheck`，并扩展 `check-diagnostic-ownership.mjs` 的 STAGES；否则归属读数会留下“没有 typecheck stage”的债。若该脚本变更不在 S4 授权范围，则 S4 不得宣称归属清零，须报给决策者另批。
8. 删除后跑受影响计划/探针，确认没有旧 builder 报点残留、没有漏报、没有重复；检查器是唯一报点。

**S4 删除清单（建议）**：

- `captures.cpp:202-207`：删除 Stream 报告块（条件 + commit/throw；至少 `:204` 的 commit 与 `:204-207` 的 throw 不能留）。**保留** `captureInto` 的 port 建立/登记、capture table、`streamReadOnce` 的实现与 include。
- `captures.cpp:300-330`：删除 Closure 的报告/throw（`:328`）；`requireCapturedNameWritable` 如已无其他调用者则删函数与两个调用点（`builder_operator_writes.cpp:410-412`、`builder_with.cpp:66-68`）；`closureCapturedName` 若仍被 `isWritableNameRoot`（`captures.cpp:182`）使用，**保留**，不要误删导致旧 GIR 对捕获名的路径判定改变。
- `CaptureAfterRecursiveCall`（`:175`）**保留**；如 S4 想动 late-capture 逻辑，另开票，不在本删除内。
- `streamReadOnce` 从 `captures.cpp` 移到共享头后，S4 只删报告块，不动共享判定；如果 R1 未采用“共享头”方案，则 S4 不得删 `streamReadOnce` 本体（检查器还会用）。
- 不改 D4 20 条、不改 #17、不改 `compile/escapes`；不改变其它 GIR 行为。
- S4 的最终读数：点名脚本/快照/探针，以及“检查器报点存在、旧 builder 报点不存在”的正反证；R1 的 normal 覆盖与 ② 的 unwalked/instance 覆盖都要有。若旧报点删后出现新红或漏报，回退该 S4 提交并报 S3-4/② 缺陷，不补旧路。

---

## ⑤ 风险、预算与待裁点

### 5.1 关键风险（按优先级）

1. **优先级门控反例**（最高）：为避免抢旧错误，R1 需要知道旧 GIR 会不会到达写/捕获；尤其就地改写（`err_in_place`）、partial context（`VarContextParameterCannotBeBound`）、无匹配/未使用结果。S3 现无“就地改写是否适用”的完整事实（`typecheck` 只做解析/记录，不执行 rewrite）；若不能共享纯判定或新增 S3 事实，`err_in_place` 可能从 Closure 变 NoMatchingFunction 或反向。**处置**：R1 首步把这个门作为探针/实现前置；不得用无条件 Closure 报点硬过。需要一笔很小的 S3 共享判定/记录变化时，先报再改；超出授权就停。
2. **stream origin 对等**：`var` 当前值、循环状态/元素、match/解包/窄化没有现成活例；轻量 value-origin 不是 SSA，合流/多次赋值可能与旧 GIR 的 value origin 不一致。**处置**：4 个常驻用例逐类钉 origin；不能对齐的类停手报，不用“位置差不多”冒充对齐；未对齐的形态不得宣称已验收。
3. **常驻用例的可行性**：4 个 stream 用例（尤其循环状态/元素 stream、`int..?` 的 match、tuple 解包）要能在当前语法下写出，并且在旧代码上确实报 `StreamCaptured`。若某形态语言写不出、旧 builder 不报或只能靠探针，**停手报**；不能用探针替代这 4 个验收项，也不能私自换形态。4 个 `.cml` 需按规则重录 AST、生成 coverage table。
4. **多错/报告顺序**：`var_capture` 三处、`state_escape` 五处必须一次报全；检查器早停或按语句顺序不同会让旧测试失败。**处置**：检查器规则不早停；determinism 连跑；与旧顺序差异按 D-1220-57 记录，不擅自改期望。
5. **范围边界（正常 vs 未走体）**：若某个被列入 R1 的形态实际仍被 `walkFunction` 跳过，它不属于 R1 的正常走到，归 ②；交接必须写清。反过来，未走体/实例体在 R1 后仍由旧 builder 报，不能被误当作“已迁移”。**处置**：R1 验收只对正常走到下结论；S4 等 R1 + ②。
6. **D5 语义边界**：D5 是 use 记录事实，不等于“每一条捕获都报 D3”；`let`、顶层/装饰函数、未走体/实例的区分必须分清，避免把 D5 当诊断条件。R1 只填正常走到。
7. **归属/诊断层**：D3 检查器报点在迁移期被视为 off-stage（guard 无 typecheck stage）；S4 改 registry + guard 的 stage 是必要清理，容易被漏。**处置**：4.7 列前提；S4 若不动 guard，不得宣称归属清零。
8. **S4 误删**：R1 完成后，未走体/实例体的 D3 仍由旧 builder 报；若把 R1 全绿当作 S4 前提，会删掉旧报点后留下缺口。**处置**：4.7 前提写死 R1 + ②；S4 另行授权，不在 R1 顺手删。
9. **计数范围**：`run()` 计数在 GIR 前，只统计正常走到；R1 没有 `unwalked_*`。若把 `stream_reports=0` 当覆盖证据会误判。**处置**：4.4 的 R1 版本 + 明确范围；验收以点名计划/常驻用例/探针为准。
10. **预算超支**：R1 报价 1,120–1,680 行（含 4 个常驻用例）；优先级门控、stream origin 或用例语法可能超支。**处置**：1 次 Release 内报实际读数；出现结构性问题（需改数据流、需 ② 的钩子、S3 小改超授权）停手报，不偷偷缩 R1 的验收项。

### 5.2 估算（与 2.2 对应）

- 净代码：**1,120–1,680 行**（含 4 个常驻用例约 70–130 行；不含 AST/coverage 生成物）；约 **3–4.5 开发日**；**1 票 / 1 次 Release**，1 次构建/测试读数（若工具链/构建排期另计）。
- 关键路径：R1 的 S3 就地门 + 正常写形态 + stream origin 对齐 + 4 个常驻用例；**不含** ② 的 GIR 未走体钩子/speculative 验收。
- 旧 B 报价 1,300–1,950 行、4–6 日、2 Release 已按 D-1220-100 作废；本页以 1,120–1,680 为 R1 报价。② 的未走体/实例体与 2 个移出用例另计，不在本报价内。

### 5.3 待裁点

**D-1220-100 已裁、不再问**：S3-4 只做 R1；按需捕获/GIR 诊断汇接入与未走体/实例体归 ②；4 个正常走到常驻用例；S4 前提为 R1 + ②；D4 20 条/#17 不动、D5 只填字段。

| # | 问题 | 建议 |
|---:|---|---|
| 1 | 就地改写/partial 等优先级门是否允许加一个小的共享纯判定或 S3 事实？ | 允许先报最小形状；否则 `err_in_place` 不能诚实迁移；R1 不得用无条件 Closure 报点硬过 |
| 2 | S4 是否同笔改 D3 registry 归属 + `check-diagnostic-ownership` 的 typecheck stage？ | 建议同笔；前提是 R1 + ② 都落；否则归属读数残留，需另批 |
| 3 | 计数是否接受 4.4 的 R1 版本（只正常走到，无 `unwalked_*`）？ | 建议接受；不改 D2 记录型 |

---

## 附：来源与复核

- 决策依据：**D-1220-100**（S3-4 只做 R1；1 票 / 1 次 Release；未走体/实例体与按需捕获、GIR 诊断汇接入归 ②；常驻用例只留 4 个正常走到；S4 前提是 R1 + ②；D4 20 条/#17 不动、D5 只填字段）。旧的 D-1220-97 与 Lead 的 2-Release 批准已被覆盖。D-1220-57 允许多错数量/顺序差异；原则 5.5（`docs/design-principles.cn.md:445`）；② Q2（D-1220-55 Q2=A，`internal/work/release-0-3-0/plans/fe2-2-zero-build-plan.md:25`）；C-1216-280 验收 + ②-3/②-4（实例体/未走体捕获检查归 ②-3/②-4；S4 前提=R1+②-3+②-4 捕获项）。Lead 的验收修正：`compile/escapes` 是词法、保留；加 `compile/stream` + `compile/state_escape` + `compile/stream_capture`。
- 输入/参照：`D:\Temp\fe2-s3-zero-build-plan.md`（S3 基线，D3/D5 原设计）；`D:\Temp\fe2-s4-review.md`；`D:\Temp\fe2-s4-zero-build-summary.md`；`D:\Temp\c1216-218-d4-table.md`；`D:\Temp\notes-1000-batch.md`；S3-3 落地 `6d46342c58` / develop `55b9d13ce4`；S4-1 实测。
- 代码复核 @`6db4e7abba`（docs；`src/test` 与 `fe66868a36` 相同）：`type_checker.cpp` blob `a4d7292d9c...`；`captures.cpp` `acaca407...`；`typed_tree.h` `00322e13...`；`capture_analysis.*` 不存在；检查器 `SemanticDiag::` 唯一 `:754`（#17）。仓库内 S3-4 页自 `5de3e0596f` 起为本 R1 版（505 行）；`6db4e7abba` 时为 full B（524 行）。
- 工作树：`D:\Projects\Camel-wt\fn-values` 是 S4-1 车道；S3-4 新树 `D:\Projects\Camel-wt\s3-4-capture` 等 49 落点后建。未构建、未跑测试、未提交、未建枝、未修改任何跟踪文件；本页仅写 `D:\Temp\fe2-s3-4-zero-build-plan.md`。