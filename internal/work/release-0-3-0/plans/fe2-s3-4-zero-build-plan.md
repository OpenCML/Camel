# FE-2 S3-4 零构建设计（B 口径）：捕获分析 / D5 / D3 两条 / #17 复核

> 只读设计页。**不构建、不跑测试、不提交、不建枝、不改任何跟踪文件**；本页在 `D:\Temp`。
> 复点：`origin/integration` = **`83f6bc2653401a596ecf3ffbb224f1b6a74ede8c`**（2026-12-20 18:46:13；18:48 fetch 后复核）。此前本页起稿尖 `bd6e76c9cd`（18:38:33）；相对 `fe66868a36` 全为 docs（`da331395f6`、`bd6e76c9cd` 等），`src/`、`test/` 无 diff。`type_checker.cpp` blob 仍 `a4d7292d9cba10086287344ce9d52a80230666eb`，`captures.cpp` 仍 `acaca407656fd0fc43cfa6f47afb7c1dbb6da210`，`typed_tree.h` 仍 `00322e133df4b69803545517615ecf3cfee49399`。以下锚点按这组 blob（与 `fe668` 相同）。
> **本页是 D-1220-97 后的 B 版**：A 的窄口径与“第 5 票 S3-5”作废，全量由检查器接住，不再留到 S3-5。仓库内 `internal/work/release-0-3-0/plans/fe2-s3-4-zero-build-plan.md` 在 `83f6bc2653` 仍是 A 页；本页尚未搬入，待下一 docs 批替换（本车道不碰仓库内页）。
> 本页只做设计与报价；所有 Release 都**先报、决策者认后才花**。

## 结论（给决策者先看）

1. **B 可以写全**：直接写、复合写、路径写、`var` 形参、`var`/`with` 实参、stream 的参数/可变/循环/匹配/解包/窄化，以及泛型/rest/constas/with-rest/head/open/non-concrete 等**未走体**，全部由检查器一侧的捕获规则判定；`StreamCaptured` 与 `ClosureAssignsCapturedName` 一起转由检查器报。S4 随后可删旧 builder 的两处报点。
2. **B 不是 A 的规则放宽**：正常 `run()` 只走普通函数体；未走体和泛型实例体是 GIR 在检查器结束后才建的。B 必须新增一条**按需捕获**（on-demand capture）通道；否则这些体仍只有旧 builder 报，S4 不能删，等于 A。这条通道是 B 的必要条件，也是本页最主要的待裁设计。
3. **建议票形：1 票（S3-4，B），2 次 Release**。Release 1 做正常走到的全形态 + D5 + 计数 + 点名计划；Release 2 做未走体/实例体按需捕获 + 事件接入 GIR 当前诊断汇 + 新形态探针 + 最终验收。若只给 1 次 Release，仍是一票，但 Release 2 的风险整体前移；不推荐在没有 Release 2 的情况下让 S4 删旧报点。
4. **两条 D3 在 B 下可由 S4 删，但有硬前提**：Release 2 全绿；未走体钩子对 GIR 的每一种建体路径都实测到达；写点优先级门控不抢旧诊断；stream 的 origin 在可变/循环/匹配/解包上逐类有探针；D4 20 条零变动、#17 不动；并且 S4 同笔处理诊断归属（见 4.7）。任一前提不成立，S4 不删，报回来，不用 S4-1 的旧路顶上。
5. **点名计划**：原 8 份保留，另加 `compile/stream`、`compile/state_escape`（保留 `compile/escapes`，它是词法转义，不是 D3）。`linear/var_reference` 的三处复合写必须同一次检查里全部由检查器报（首个 `34:9`，正文含 `'v'`/`'out'`/`'total'`）；`compile/var_closure` 的三处 Closure 同样全由检查器报；`let` 仍走旧 `ImmutablePassedToVarParam`，不能被 Closure 抢。
6. **D4 20 条一条不动、零删除**；#17 仍只多 checker 1 处；D3 在 20 条之外，D5 只填现有字段，不改记录型。

---

## ① 范围、起手核查与不做的事

### 1.1 起手核查（@`83f6bc2653`；代码同 `fe668`）

| 检查项 | 实测 | 对 B 的含义 |
|---|---|---|
| 当前尖 | `83f6bc2653`（18:46:13）；相对 `fe66868a36` 全为 docs，`src/test` 无 diff | 代码锚点仍按 `fe668` blob；本页复点 `83f6bc2653` |
| 仓库内页 | `internal/work/.../plans/fe2-s3-4-zero-build-plan.md` 仍是 A（385 行） | 本页 B 需下一 docs 批替换；本车道不改仓库内页 |
| S3-3 落地 | 类型/绑定/循环/解包/窄化记录已有；`src/compile/src/typecheck/capture_analysis.*` 不存在 | S3-4 新建捕获分析；不复用 builder 的捕获表 |
| 检查器 D3 | `type_checker.cpp` 仅 `:754` 一处 `SemanticDiag::`（`TupleUnpackingCountMismatch`）；D3 0 | B 是 D3 第一次由检查器报 |
| D5 字段 | `gct/typed_tree.h:83-98`，`BindingRef::captured` 及注释“A use of the declaration from inside a nested function body (S3-4 fills this)”；无写入者、无读者 | B 填该字段；不加字段、不改记录型 |
| 旧 D3 | `gir/captures.cpp:202-207`（Stream）、`:300-330`（Closure，报点 `:328`）；调用点 `gir/builder_operator_writes.cpp:410-412`、`gir/builder_with.cpp:66-68` | B 不改旧 builder；两处旧报点保留到 S4 |
| 检查器/GIR 时序 | `module_source.cpp:202-214` 检查器在 GIR 前；`:226` 有错即返回；`buildProgram` `:242-245` 另有 gate | 正常走到的 D3 会在 GIR 前中止；未走体的 D3 必须由 B 的新通道在 GIR 中接住 |
| 工作树 | `D:\Projects\Camel-wt\fn-values` @ `449e075947`，`lane/release-0-3-0-s4-1-old-paths`；起稿时（18:44）`git status --porcelain` 空，交回时（18:48）可见别道未提交修改（`typed_tree.h`、`gir/overload_candidates.*`、`typecheck/overload.h`、`type_checker.cpp`、一个 test case） | 本页只在 Temp，未触碰这些修改；所有代码锚点取 `83f6bc`/`fe668` 的提交内容，不取工作树 |

### 1.2 B 的范围

**捕获绑定形态（D5 与 stream 判定都覆盖）**：

- 顶层 `let`、局部 `let`、局部 `var`；
- 普通参数、`with` 参数、`var` 参数（含 `with var`）；
- 循环状态（`loop state`）与循环元素（`for`/`foreach`/`each` 体中的元素绑定）；
- `match` 的 case 绑定、解包/元组绑定、窄化后的绑定视图；
- 闭包/嵌套函数、递归闭包、lambda 作为实参时创建的函数体；
- 泛型实例、rest、`constas`、`with-rest`、head、open-rank、non-concrete 等正常 `walkFunction` 不进入的函数体；
- 顶层值、被装饰的当前函数、`#impl`/私有体中的捕获（按旧 builder 各自的豁免规则，见 3.3/3.4）。

**写形态（Closure）**：

- 直接写（Plain `x = e`），`x` 为捕获的局部 `var` 或 `var` 参数；
- 复合写（`x += e`、`x /= e` 等），根为捕获的可写名；
- 路径写（`xs[0] = e`、`xs.f = e`、`xs[i].f = e`），plain 与 compound；
- `var` 参数调用实参（普通调用、`with` 调用、命名实参、缺省/rest 映射后的 `var` 位置、部分应用中的 `var` context 参数，按旧 builder 实际会报 Closure 的路径）；
- 上面各类对应的未走体/实例体；
- 直接写中的就地改写形态（`xs = xs->sort`，`compile/var_closure` 的 `err.an_in_place_operator_on_a_captured_array`）。

**stream（StreamCaptured）**：

- `let` 初始值、参数、局部 `var` 的当前值、循环状态/循环元素、`match`/解包/窄化绑定、顶层值/装饰函数内的绑定、未走体/实例体。详见 3.3。

### 1.3 明确不做

- 不改旧 builder 的报点、不删 `captures.cpp:204` / `:328`（S4 的事）。
- 不改 `capture_after_recursive_call`（`:175`，旧 builder 的内部不变量，不是 D3 迁移项）。
- 不引入 SSA 图；不为捕获重建整套数据流。`var` 的“当前值 origin”只用轻量跟踪，不改变类型/绑定决议。
- 不删 Capture port、capture table、`streamReadOnce` 的旧用途；这些等 GIR 捕获后续移除时再处理。
- 不改 D4 20 条、不改 #17 的报点/期望；不改 `compile/escapes`。
- 不在本页阶段写代码、建枝、构建、跑计划；不新增仓库内测试/探针。Release 2 是否加**常驻**回归用例单列待裁（见 4.5）。

---

## ② 票数与 Release 预算（先报）

### 2.1 票形

| 方案 | 票数 | Release | 说明 |
|---|---:|---:|---|
| **B 推荐** | **1（S3-4）** | **2** | Release 1：正常走到 + 全写形态 + D5 + 计数 + 点名计划；Release 2：未走体/实例体按需捕获 + GIR 诊断接入 + 探针 + 最终验收。两 Release 都属于同一票，不另开 S3-5。 |
| B 一 Release | 1 | 1 | 代码量不变，但未走体钩子、优先级门控、stream origin 对等的失败与返工全落在同一次 Release；S4 删除时缺少中间验证点。**不推荐**。 |
| B 拆两票 | 2 | 2 | 票 1 做正常走到，票 2 做未走体；这实际上重建了 S3-5 的缺口，与 D-1220-97 的“S3-4 一次做全”不符。**不推荐**。 |

> 决策者若只认 1 次 Release，本页不改变 B 的范围，但需把 2.2 中 Release 2 的 300–550 行与全部未走体风险前移；S4 删除仍只能在未走体验收完成后进行。

### 2.2 工作量估算（净增/改动，不含已有 S3-3）

| 工作块 | 代码量（行，估） | 说明 |
|---|---:|---|
| 捕获分析核心 + D5 填充（新建 `capture_analysis.*`、类型检查器帧/owner） | 350–500 | 名称集合、声明 owner、使用记录、嵌套函数帧、D5 |
| 正常走到：写形态（直接/复合/路径/var 实参） | 300–450 | 含解析后实参映射、旧 builder 报点对照、优先级门控 |
| stream 全形态 + origin 助手 | 250–350 | `let`/参数/var/循环/匹配/解包/窄化；共享 `streamReadOnce`、参数/绑定 origin |
| 未走体/实例体按需捕获 + 事件接入 GIR | 250–400 | 钩子、私有 guard、事件结构、GIR 当前诊断汇、speculative 语义 |
| 共享头/旧路径接线/检查器 plumbing/计数 | 150–250 | 移动 `streamReadOnce`、`parameterPortOrigins` 纯化等 |
| 小计（不含新常驻用例） | **1,300–1,950** | 约 4–6 个开发日；两 Release 各约 2–3 日 |
| 若加常驻回归用例（待裁） | +100–200 | 见 4.5；不加则只能探针验收或留风险 |

**与 A 的关系**：A 约 550–700 行 + S3-5 约 300–450 行；B 约 1,300–1,950 行，比 A 多出的主要是未走体钩子、全写形态、stream origin 对等和逐类门控。**多出的部分是 B 要的“一次报全”，不是重复工作。**

### 2.3 两次 Release 的边界

- **Release 1**：正常 `run()` 与 `walkFunction` 能走到的全部形态。含 D5、stream 的 `let`/参数/局部 `var`/循环/匹配/解包/窄化（能由正常 walk 记录的），以及直接/复合/路径/var 实参写；点名计划中的 `compile/var_closure`、`linear/var_reference`（三处复合写全部检查器报）、`compile/state_escape`（五处直接写）、`compile/stream`（顶层 `let` 捕获）应在此 Release 转由检查器报。**此 Release 不删旧 builder。**
- **Release 2**：未走体/实例体按需捕获 + GIR 当前诊断汇接入 + 探针 + 最终验收。未走体包含泛型实例与 rest/constas/with-rest/head/open/non-concrete；若 Release 1 的某类正常走到形态实测仍被 `walkFunction` 跳过，则自然归 Release 2。**只有本 Release 全绿后，才满足 S4 删除的前提。**

---

## ③ 承接设计、每类锚点、判定点与旧 builder 对照

### 3.1 两条通道：正常检查器，和 GIR 的按需捕获

**通道 A（正常走到）**：

```
TypeChecker::run
  -> walkFunctionBody / walkFunction
     -> 捕获分析（与 S3-3 的类型/绑定/循环记录同一遍）
     -> D5 写 BindingRef::captured
     -> 直接写入 TypeChecker 的 diagnostics（现有 SemanticDiag 汇）
  -> run() 末尾打印计数
module_source.cpp 在 GIR 前检查错误；有错则不进入 GIR
```

- 通道 A 的规则是 S3-4 的检查器规则；它不再使用 GIR 的 `capturedValues_`/`captureOriginOf_`/`originNames_` 等表。
- 直接写、复合写、路径写、`var` 实参都在正常 walk 里能遇到目标/实参；关键是**判定时点**（3.3–3.4）和**不抢旧诊断**（3.6）。

**通道 B（按需捕获，B 新增）**：

```
GIR 建体（泛型实例 / rest 内联 / 其他被 walkFunction 跳过的体）
  -> 向 TypeChecker 请求该体的捕获事件（不经过普通 run 的 diagnostics）
     -> 同一个 CaptureAnalysis，跑在私有 overlay/副本上
     -> 返回 CaptureEvent { kind, origin, name, owner, capturingFunction, ... }
  -> GIR 把事件提交到**当前** diags_ 汇（并 abort）
     -> 与旧 captures.cpp 的 commit/throw 同一路径，保留 speculative 捕获
```

- 通道 B 不是第二套规则；它调用同一个捕获分析，只是**诊断出口不是 TypeChecker 的普通 sink**。正常 walk 的 D3 仍在 GIR 前报；未走体在 GIR 中报，二者不会对同一体重复。
- 为什么不直接让 TypeChecker 在 GIR 中往自己的普通 sink 报：`instanceFunction` 在 `PrivateInstanceGuard` 下运行（`type_checker.cpp:470-489`，`PrivateInstanceGuard` 注释明说该副本的诊断不报，由 builder 给答案），GIR 有 speculative `diags_` scope；直接报会泄出或绕过回滚。事件交给 GIR 的当前 `diags_` 是该机制的最小扩展。
- **待裁点**：这是“检查器规则 + GIR 当前汇提交”，不是“GIR 重新判断捕获”。如果决策者要求字面意义上“TypeChecker 直接 commit”，则需给 GIR 一个可回滚的捕获 sink，speculative 成本更大；本页推荐事件路由。该设计不新增 TypedTree 记录型、不改 D2 记录；可能只加 `TypeChecker`/`TypedBodySource` 旁路接口，具体 API 在实现首步报。

### 3.2 D5：每一条捕获使用的 `BindingRef::captured`

- 判定：当前使用的 `BindingRef` 所属声明 owner 与“当前所在函数体 owner”不同，且当前函数体不是被旧规则排除的类，则对该使用节点写 `binding.captured = true`。owner 是**声明所在函数体**，不是使用所在函数体。
- 写入点：`type_checker.cpp:3326` `walkDRef` 取到绑定后、`:3363-3365` `recordBinding` 处；`BindingRef` 的 `captured` 字段在 `typed_tree.h:96-97`。声明节点本身不填（字段注释限定“use”）。
- 嵌套函数帧：`walkFunctionBody:1367` 压栈；`walkFunction:4281` 决定是否走体（`:4292-4294` 的 skip 集合见 3.5）；`instanceFunction:1433-1465` 走实例副本。不同函数体中的同名声明分开记录；owner 不因窄化/实例替换被改。
- 窄化复制（`:4160-4165`）：**保留原 owner，保留 captured 的使用事实**；窄化不是新声明。
- 参数/`var` 参数：`bindValue:1720`、`bindParameter:1733`、`bindTupleParameters:1747-1817` 写入 owner；`var` 可写性仍由现有 `BindingRef.writable` 决定。
- 被装饰的当前函数/顶层值：D5 仍可按“use inside nested function”填；**是否报 Closure 是另一条门**（3.4），不要把 D5 当作 D3 的唯一条件。
- 未走体：通道 B 在检查器副本上跑同一规则，填副本的 D5；原模板节点不填，避免把实例体里的使用写到模板声明上。
- 计数：`typecheck.capture.uses` 统计“捕获使用事件”，`bindings` 统计“至少被捕获一次的不同声明”（同一声明多次使用只算一个 binding）；`functions` 统计进入过捕获分析的函数体/副本。口径在 4.4 展开。

### 3.3 StreamCaptured 的逐类判定

**旧规则（必须对齐的语义）**：

- `streamReadOnce`：`captures.cpp:29-52`，定义 `:35`，默认递归深度 8；真 = `Stream` 类型，或零参/非 with 函数其 exit 递归为 stream；tuple/struct 包着 stream 不算。B 把该纯函数移到共享头，GIR 与检查器用同一实现（无 builder 依赖）。
- `captureInto`：`captures.cpp:140-210`。先查 late capture（`:168-179`，`:175` `CaptureAfterRecursiveCall`，不是 D3），再建 port、登记 capture table；`StreamCaptured` 在 `:202-207`，origin 是**被捕获的值**的 origin（`nodeDraftOf(origin)`），不是声明名/使用名位置。
- **没有顶层/装饰函数豁免**：`captureInto` 不为 Stream 排除顶层值或当前被装饰图；只有 Closure 的 `closureCapturedName` 排除（`:300-308`，`:302` 当前图被装饰、`:306-307` `program_->topLevelValues_`）。B 必须保留这一不对称。
- 捕获集合键：按（声明、捕获它的函数图）去重；同一 capture port 的重复读不重复报。多个嵌套捕获层各自算一次；顶层值的捕获不因“顶层”而免报 Stream。

**逐类表（正常走到；未走体走 3.5）**：

| 绑定形态 | 检查器判定点（@`fe668`，同 `83f6`） | origin（报错位置） | 说明 / 旧 builder |
|---|---|---|---|
| 局部/顶层 `let` | `walkNRef:2891-2932` 记值/声明；`walkDRef:3326` 捕获；`walkFunctionBody:1367` owner | `let` 的值节点；`let x: T` 无值则无 stream 可捕获 | 与旧 `captureInto` 一致；`compile/stream.capture_stream` line 8 col 21 |
| 普通/`with`/rest 参数 | `bindParameter:1733`；`walkDRef:3326` | 形参端口 origin；与旧 `parameterPortOrigins`（`gir/builder.cpp:1256-1292`）同源 | rest pack 内的 stream 需要按实际绑定/元素语义算；若 rest 体未走，走通道 B；探针 |
| 局部 `var`（声明初值/再次赋值） | `walkNRef:2891` 初值；`walkAssign:2854`、`walkCompoundWrite:2812`、`recordPlainWrite:2661` 更新当前值；`walkDRef:3326` 捕获 | **第一次捕获时该名字的当前值 origin**；初值来自声明，普通赋值来自写入值节点 | 旧 GIR 取 SSA 当前值；B 只做轻量 value-origin 跟踪，不建 SSA。分支/循环合并无法确定时按“合流点/循环头” origin 记，并用探针打样；见 ⑤ |
| 循环状态（`loop state`） | `walkLoop:3384-3799`；绑定 `:3623`、状态事实 `:3794-3798`；D5 使用 `:3326` | loop state 的初值/携带端口 origin；`LoopStateFact`（`typed_tree.h:104-109`）给状态与 write 事实 | 旧 GIR 在循环头建 port；B 以 S3-3 的事实为输入，不重算循环语义 |
| 循环元素（`for`/`foreach`/`each`） | `walkLoop:3384`；元素绑定 `:3630`、`:3883`；`EachFacts`（`typed_tree.h:122-125`） | 元素源/循环头的 origin；对 derived“each”值取循环读出的元素 origin | 旧 builder 的 loop port；探针覆盖 `foreach`/`each` |
| `match` case 绑定 | `bindCasePattern:4027-4041`、`walkMatchCase:4240`，case 分派 `:4699`；`BindingRef::Kind::MatchBinding` | 被匹配值/投影的 origin（不是模式名字的 origin） | 旧 GIR 的 case port；无现成活例，需探针 |
| 解包/元组绑定 | `bindTupleParameters:1747-1817`；`UnpackFacts`（`typed_tree.h:129-133`）；`recordUnpackFacts:747` | 解包组件值的 origin（尽量取组件源，不取整个元组；不可得时取解包节点并记录差异） | 旧 GIR 逐组件 port；无现成活例，需探针 |
| 窄化视图 | `walkDRef` 的窄化复制 `:4160-4165` | 保留原绑定/value origin；窄化本身不改变 stream 值身份 | 旧 GIR 的 narrow copy 不改变值；探针 |
| 顶层值/被装饰函数内的 stream | 同 `let`/参数/`var`；不套用 Closure 豁免 | 同对应形态；**仍报** | 与旧 builder 一致；不能“顺手”加顶层/装饰豁免 |
| 未走体/实例体 | 3.5 通道 B | 由实例副本/按需分析的 value origin 给出 | 旧 GIR 在 build 时才遇到；B 事件由 GIR 当前汇提交 |

**stream 的可变/循环/未走体细节**：

- 可变：`var` 的**当前值**必须跟踪到“捕获发生的那一刻”，不能一律用声明值。只用轻量的 value-origin 记录（最后一次可确定的写入 / 声明初值；合流用控制点），只影响 origin 位置，不影响 D5/绑定决议；若实现需要完整 SSA 才能对齐 origin，停手报，不偷偷改语义。
- 循环：循环状态属于外层函数体时，闭包捕获它按外层 `var` 的当前值/循环头处理；循环内声明的 `var`/元素在闭包每轮创建时捕获，按该轮的值 origin。`LoopFacts` 已在 S3-3，复用 facts，不重推。
- `match`/解包：没有现成活例；B 的设计是使用源值/组件的 origin，测试未覆盖前不得声称与旧位置逐字一致；Release 2 用探针逐类记录。

### 3.4 ClosureAssignsCapturedName 的逐类判定

**旧规则（必须对齐的语义）**：

- `closureCapturedName`：`captures.cpp:300-308`。当前图 `nullptr` 或**当前图被装饰**时返回 false（`:302`）；在 `program_->topLevelValues_` 中的名字不视为 captured（`:306-307`）；然后用捕获事实。
- `requireCapturedNameWritable`：`:310-330`。跳过 null/装饰当前图；不在 captured 中则返回；名字优先 `originNames_`，否则原名；在调用方给的 origin 报 Closure；`:328` commit+throw。`originNames_` 是 builder 内的显示名，不是检查器值；B 的显示名用绑定名（成员 `originNames_` 的等价物只在旧路保留）。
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
| 未走体/实例体 | 3.5 通道 B，用同一写规则 | 实例副本中对应节点 origin | 旧 GIR 在 build 时；事件由 GIR 当前汇提交 |
| `let`/非可写捕获 | 不报 Closure；保留旧诊断（如 `ImmutablePassedToVarParam`） | — | 旧 `closureCapturedName` 只对可写名；`err.assignment_to_a_captured_let_is_refused` 控制 |
| 顶层/被装饰当前函数 | 不报 Closure（`closureCapturedName:302,306-307` 等价门） | — | 与旧同；Stream 不受此豁免 |

**复合/路径/实参的关键语序**：

- `walkAssign` 先走目标/操作数：复合走 `walkAssignOperands:2648`，plain 由 `recordPlainWrite:2661` 内部走目标与 RHS；复合随后走 `walkCompoundWrite:2812`。目标的捕获标记在目标 walk 时已填，写规则在此之后判断“写的是捕获的可写名”。因此 B 的判定放在**解析后**，不在 walk 目标时抢报；这样 `let`、不可写名、错误路径不会被误判。
- `walkCompoundWrite:2812` 不能因为检查器没有 `Resolution` 或类型不完整就报 Closure；先按 3.6 的门控。
- `walkLink` 在 resolution 前不报 `var` 实参；`BoundArguments` 映射完成后才报，避免把 `let`/常量/非 var 位置报成 Closure。

### 3.5 未走体/实例体：按需捕获（B 的硬要求）

**为什么正常 walk 不够**：

- `walkFunction:4281-4297` 的 skip：native/no body/rule、`funcType == nullptr`、`!isConcrete(declared)`、`hasRest()`、`hasConstas()`、`hasWithRest()`、`headTypeParamsOf(node) != nullptr`；这些只调用 `walkConditionOf` 后返回，不进入 `walkFunctionBody`。
- GIR 之后会建这些体：泛型实例经 `typedInstanceFunction`（`gir/builder_generics.cpp:3165-3181`）调用 `source->instanceFunction(...)`，拿到检查过的副本后 `buildFuncBody`（`:3662-3665`）；实例检查在 `instanceFunction:1433-1465` 的 `PrivateInstanceGuard` 下；speculative 作用域捕获 `BuildAbortException` 后返回 nullptr，否则 rethrow（`:3672-3681`）。
- rest 体可能不经泛型实例：`builder_call.cpp:990-1001` 的 `restTemplate`/`inlineRestCall` 路径；`walkFunction` 因 `hasRest`/`hasWithRest` 跳过它。**因此钩子不能只在 `instanceFunction` 一处**。
- 检查器只在 `run()` 末尾打印计数（`:5098-5143`），之后才进 GIR；晚到的 D3 不可能被那次打印计入。B 用独立 late 计数（4.4）。
- 实例副本的 `PrivateInstanceGuard` 当前把 `captureIdentitiesToTree_` 置 false（`:470-489`）；B 若靠回放副本的 `BindingRef`/owner/值记录，必须确认这些记录在副本上可用；不可用则不能从模板借用，需在副本上重建或调整该 guard（先报，不改 D2 记录型）。

**B 的钩子形状（设计，待裁）**：

1. `TypeChecker` 暴露一个“按需捕获”入口，例如 `captureEventsFor(func, instantiatedType, bindingFacts)`（名称实现时定）；它不经过 `run()` 的 sink，而是返回 `CaptureEvent` 列表。
2. GIR 在**每个会建未走体的入口**调用它：
   - 泛型：`typedInstanceFunction` 拿到检查副本后、`buildFuncBody` 前（`builder_generics.cpp:3165-3181`、`:3662-3665`）；
   - rest/inline：`inlineRestCall`/`restTemplate` 展开前（`builder_call.cpp:990-1001` 及实际 build 体处）；
   - 其他 open-rank/non-concrete/native 内建体的 GIR build 点：以探针找全，不能只按文件名猜；
   - 具体 function body 若在 `buildFuncBody` 之外有旁路，也接到同一入口。
3. 检查器在私有 overlay/guard 下跑同一个 `CaptureAnalysis`，把 normal sink 静音，只产事件；对实例副本，事件基于副本节点，不写回模板 D5。
4. GIR 逐一按事件顺序把 `StreamCaptured`/`ClosureAssignsCapturedName` 提交到**当前** `diags_` 并 `throw BuildAbortException`；与旧 `captures.cpp` 的 `commit`/throw 同一语义。speculative 实例构建由 GIR 现有的 catch 处理，不能改它的回滚。
5. `CaptureAfterRecursiveCall` 不进入事件；保留旧 `captures.cpp:175` 与 recursion/late 捕获的 GIR 逻辑。

**未走体覆盖的前提/探针**：

- 泛型函数内的闭包写局部 `var`/stream（实例化后）；
- rest 函数（普通 rest、`with-rest`、`constas`）内的闭包写/stream；
- `head` 函数、open-rank/non-concrete 体的闭包写/stream（如果语言写得出来）；
- 每个探针必须确认：GIR 是否真的走了所述 build 点；若某类体根本不被 GIR 构建，则它不产生 D3，也不是缺口；若被构建但钩子没到，B 失败，S4 不能删；
- 不能只看“检查器能跑 normal walk”；要看 GIR 的**实际 build 路径**。

### 3.6 不抢旧诊断：判定门（B 的第二个硬要求）

D-1220-57 允许多错数量/顺序不同，但不允许单错程序从旧诊断变成 Closure/Stream。B 的规则是：**只有确认旧 builder 会走到该捕获拒绝时才报**；不能确认则留给旧 builder（并把该形态列为未接住，S4 不得删）。具体门：

- **直接 Plain 写（局部 `var`）**：旧 `ssaAssignmentOf` 在构建 RHS 前报（`builder_operator_writes.cpp:410-412` 早于 `:419` 的 `visit(written)`）；因此检查器可在目标已解析、绑定为捕获可写名时先报，不必等 RHS 类型完成。**例外**：`xs = xs->sort` 类就地改写，旧 GIR 先结算 rewrite；若 rewrite 不跑，旧报 `NoMatchingFunction`，不是 Closure。B 必须在 S3-3 已有的解析记录里确认该 RHS 会被旧 builder 接受为就地改写；现有 S3 记录没有“in-place rewrite 是否适用”的事实（见 ⑤/5.3），这是 Release 1 的开放门，不允许用“所有 `xs = xs->sort` 都直接报”糊过去。
- **复合写**：旧 `requireWritableRoot` 在复合操作/写目标达到可写检查时触发；若 `+=` 无对应算子或目标路径不合法，旧先报算子/目标错误。B 只有在 `walkCompoundWrite`/`walkAssign` 的解析与目标路径已按 S3-3 记录成功、且 `var` 根捕获可写时才报；否则留给旧 builder。
- **路径写**：旧 `pathAssignmentOf` 先；路径根捕获时拒。B 只在目标路径的类型/步已成功（`recordPlainWrite` 能落到根或以 `walkAssign` 解析完目标）时报；字段不存在/索引不合法等旧诊断不被抢占。
- **`var`/`with` 实参**：只有调用解析已 `selected`（含普通/命名/缺省/rest/partial 完成映射）且实参落在 `var` 参数上时才报；无匹配/歧义/未定不报。partial 的 `VarContextParameterCannotBeBound` 等旧诊断不能被 Closure 抢。
- **Stream**：只有捕获关系已确定、且该 stream 的类型/值 origin 已确定（正常走或按需副本）才报；不要因“可能是 stream”抢报。普通 `let` 的 stream 在值节点已知时与旧同。
- **`let`**：永不报 Closure；保留 `ImmutablePassedToVarParam` 等旧路。测试控制：`err.assignment_to_a_captured_let_is_refused`（case `err_closure_assigns_let.cml`）、`ok.update_reads_a_captured_var`、`ok.a_closure_made_in_each_turn_of_a_loop`、`ok.a_captured_var_assigned_after_the_closure`、`ok.a_captured_var_handed_to_a_var_parameter`（write-back 到不了闭包）、`err.a_discarded_result_of_a_captured_name`、`err.a_captured_nullable_var_is_not_narrowed` 等。
- **就地改写/无匹配/未使用结果控制**：`err.an_in_place_operator_on_a_captured_array`、`err.a_closure_assigns_a_captured_var`、`NoMatchingFunction`、`UnusedPureResult` 的正反例必须逐条跑；若检查器导致单错变名、变码、变位置，停止并报。
- **多错**：检查器可一次报多条（`var_capture` 三处、`state_escape` 五处），但同一输入连跑两次必须字节相同；多错数量/顺序与旧不同可按 D-1220-57 记录，但不能因此丢第二/第三条同一模块的 D3。

### 3.7 文件与行号锚点（@`fe668`，同 `83f6`）

| 文件 | B 中的角色 | 关键行 |
|---|---|---|
| `src/compile/src/typecheck/capture_analysis.h/.cpp`（新） | 捕获分析核心：owner/使用、D5、stream 判定、写规则、事件 | 无旧行号；新文件 |
| `src/compile/src/typecheck/type_checker.cpp` | 帧、绑定元数据、walk 接入、D3 报点、计数、按需入口 | `:255` diagnostics；`:348/:452/:478` overlay/guard；`:370-373` 内部 `Binding`；`:445/:470` guards；`:1367-1389` `walkFunctionBody`；`:1433-1465` `instanceFunction`；`:1692` `bindingRecord`；`:1703` `lookupValueBinding`；`:1720` `bindValue`；`:1733` `bindParameter`；`:1747-1817` `bindTupleParameters`；`:2648-2660` `walkAssignOperands`；`:2661` `recordPlainWrite`；`:2780` `writableTargetRoot`；`:2812` `walkCompoundWrite`；`:2854-2874` `walkAssign`；`:2891-2932` `walkNRef`；`:2971-3059` `walkLink`（`:3057` resolve；`:3038-3056` 实参）；`:3065-3117` `walkWith`；`:3326` `walkDRef`；`:3363-3365` `recordBinding`；`:3384` `walkLoop`；`:3623/:3630` loop 绑定；`:3794-3798` loop facts；`:3883` each 元素；`:4027-4041` `bindCasePattern`；`:4160-4165` narrowing copy；`:4240` `walkMatchCase`；`:4259` `walkConditionOf`；`:4281-4327` `walkFunction`（skip `:4292-4294`，条件 `:4325`，body `:4326`）；`:4699` case 分派；`:5036` `run`；`:5098-5143` 计数输出；`:5161` `check`；`:754` #17 |
| `src/compile/include/camel/compile/gct/typed_tree.h` | **不改记录型**；只读 `BindingRef`、`Binding`、`TypedNode`、`LoopStateFact`/`EachFacts`/`UnpackFacts`、`TypedBodySource` | `:83-98` Binding/BindingRef（captured `:96-97`）；`:104-118` loop facts；`:122-125` each；`:129-133` unpack；`:151-169` TypedNode；`:200-208` TypedBodySource |
| `src/compile/src/typecheck/type_checker.h` | 按需捕获入口/计数声明（如需要） | 现有公开面；不改 D2 记录 |
| `src/compile/include/camel/compile/gct/stream_read.h`（新）或等价的纯头 | 共享 `streamReadOnce`（从 `captures.cpp:29-52` 移出；GIR/检查器共用） | 无旧行号；移动后旧 `captures.cpp` 调用点改为 include |
| `src/compile/src/typecheck/capture_origin.*`（新，或并入 capture_analysis） | 共享参数/绑定/value origin 纯助手；复用 `parameterPortOrigins`（`gir/builder.cpp:1256-1292`）的规则 | 无旧行号 |
| `src/compile/src/typecheck/overload.h` / `overload_binding.h` | 只读/复用 `Resolution`、`BindingPlan`、`BoundArguments`；不猜位置映射 | `overload.h:67-82` ArgView；`:115+` UseSite；`:150-191` Candidate；`:194-227` Resolution；`overload_binding.h:25-30` BoundArguments；`:36-52` BindingPlan；`:57` planBinding；`:63` completeForCandidate；`:68` signatureNamesReadable |
| `src/compile/src/gir/captures.cpp` | **B 不改旧报点**；共享 `streamReadOnce` 改 include；保留 capture port/table | `:29-52` streamReadOnce；`:140-210` captureInto；`:168-179` late capture；`:175` CaptureAfterRecursiveCall；`:202-207` Stream 报告；`:300-308` closureCapturedName（`:302/:306-307` 豁免）；`:310-330` require（`:328` 报告） |
| `src/compile/src/gir/builder_operator_writes.cpp` | 旧直接写调用点（B 只读对照） | `:51-128` `compoundAssignmentByRebinding`；`:380` `ssaAssignmentOf`；`:410-412` 直接 Closure 调用；`:471-491` `visitAssignNode` |
| `src/compile/src/gir/builder_with.cpp` | 旧 var 实参/复合/路径调用点（B 只读对照） | `:49-72` `requireWritableRoot`；`:66-68` Closure |
| `src/compile/src/gir/builder_call.cpp` | rest 内联/ generic 调用路径 | `:990-1001` rest template；`:983` assignment 注释；`:2630-2639` compound rewrite |
| `src/compile/src/gir/builder_generics.cpp` | 泛型实例 build 点 | `:3165-3181` `typedInstanceFunction`；`:3662-3665` build body；`:3672-3681` speculative catch |
| `src/compile/src/gir/builder.cpp`（及 builder.h） | 参数 origin 纯助手来源、body build 点 | `:1256-1292` `parameterPortOrigins` |
| `src/compile/src/module_source.cpp` | 检查器/GIR 时序（只读对照） | `:202-214`；`:226`；`:242-245` |
| `src/compile/src/gir/builder.h` / `typed_tree.h` 的 `TypedBodySource` | 按需捕获接口的落点（**实现首步报接口形状**，优先不改记录型） | `:200-208` 现有 `instanceFunction` 接口 |
| `scripts/check-diagnostic-ownership.mjs`、`src/kernel/diagnostics/registry.tsv` | **S4 归属清理**（B 不改；见 4.7） | 当前 STAGES 无 `typecheck`；D3 registry 归属仍 `gir`（`:648`、`:705`） |

> `type_checker.cpp` 与 `captures.cpp` 的 blob 已复核；上述行号以 `fe668`/`83f6` 代码为准。S3-4 实现换底到新尖时，若这些行号移动，先在实现首步重取锚点并报差异；本页不据此改语义。

### 3.8 D3 诊断文本（原样，B 不改）

| 诊断 | base / 显示 | registry 原文（message） | help 要点 |
|---|---|---|---|
| `StreamCaptured` | `0x0001FA` / `0x030001FA` | `'{0}' cannot be captured: a stream is a region's input, and a closure's body runs outside the region that reads it.` | 写 stream 被读的地方：调用实参/循环 subject；闭包需要就作参数；`f<s>` 的 context 捕获同样拒绝 |
| `ClosureAssignsCapturedName` | `0x000213` / `0x03000213` | `'{0}' is assigned inside a closure, and a closure holds the value the name had when it was made, not the name.` | 三法：返回新值给调用者；写循环状态/`fold`；用 `Ref` |

- `{0}` 的显示名：旧 `captures.cpp` 用 `originNames_` 否则原名；B 用绑定名（等价）——测试要求名字直接出现在输出（`var_capture` 的 `'v'`/`'out'`/`'total'`；`var_closure` 的 `'xs'` 等）。
- 测试输出 code 是 `0x030001FA` / `0x03000213`（`ast`/layer 前缀由输出格式加，不改 registry base）。`compile/stream.capture_stream` 还断言输出含 `"cannot be captured"`、`"a stream is a region's input"`。

### 3.9 旧 builder → 检查器：逐点对照

| 旧点 | 旧触发/位置 | B 的新点 | 保持不变 / 注意 |
|---|---|---|---|
| `builder_operator_writes.cpp:410-412`（`ssaAssignmentOf`） | 捕获局部 `var` 的 Plain 直接写；`gct->origin()`；在 RHS 构建前 | `walkAssign` 直接 Plain 规则；赋值节点 origin（或目标同位置） | 同 code/文本/显示名；`state_escape`、`masking_transition`、`effects_syntax` |
| `builder_with.cpp:66-68`（`requireWritableRoot`） | `var` 实参、复合写、路径写绕过 `ssaAssignmentOf` 时；实参/被写表达式 origin | `walkLink`/`walkWith` 解析后规则；`walkAssign` 复合/路径规则；目标/实参 origin | `var_capture` 三处、`var_closure` 的 `bump(x)`；不能按位置猜实参，必须 `BoundArguments` |
| `captures.cpp:310-330`（`requireCapturedNameWritable`） | 共享 Closure 报点，`:328`；`:302/:306-307` 豁免当前装饰图/顶层值 | 检查器的 Closure 规则 + 3.6 门控 + 同豁免 | B 不改此函数；S4 才删报告；`let` 仍不报 |
| `captures.cpp:202-207`（`captureInto` 的 Stream） | 捕获 stream 值时；值 origin；**无顶层/装饰豁免** | `walkDRef`/按需副本的 Stream 规则；同一 value origin 映射；保留无豁免 | `compile/stream` 8:21；顶层 `let` 不能因为 top-level 跳过 |
| `captures.cpp:175`（`CaptureAfterRecursiveCall`） | 捕获发生在递归调用后，builder 不变量 | **不迁移**；B 不管 | 保留在旧路；不是 D3；S4 不删 |
| `captures.cpp:29-52`（`streamReadOnce`） | stream 类型/exit 递归纯判定 | 移到共享头，两边同用 | 纯函数无 builder 依赖；GIR 行为不变 |

### 3.10 重点用例明细

| 用例 | 旧报告 | B 后检查器报告 | 验收要点 |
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

### 4.1 验收判据（按 Release）

**两 Release 共同**：

- 点名计划中的 D3 均由检查器报；检查器不再报不属于它的诊断；旧 builder 不再抢报（在正常走到范围内，GIR 被检查器错误挡住；Release 2 未走体由事件挡）。
- 每一类新形态都要有**临时探针**（4.5），探针在仓库外、带时限、跑后删除；引用时写清 probe 位置、当时运行、之后已撤。
- **阴性/阳性对照**：`err.assignment_to_a_captured_let_is_refused` 不变成 Closure；`ok.*` 控制不变红；`NoMatchingFunction`/`UnusedPureResult` 控制不被检查器抢；旧 `var_capture` 三处不能只剩一处。
- 同一输入连跑两次，输出逐字节相同（至少 `linear/var_reference` 多错、一个混合直接/复合/var 实参的探针、`state_escape`）。
- D4 20 条零变动；#17 不动。
- 不以“编译通过”代替真运行；本票是编译期诊断，验收读诊断输出；若个别探针涉及运行结果，另记真实退出码与输出。

**Release 1 增量**：

- 正常走到：D5、stream 的 let/参数/局部 var/循环/匹配/解包/窄化（可走到的）、直接/复合/路径/var 实参写。
- 点名：`compile/var_closure`（三处 Closure + let 控制）、`linear/var_reference`（三处复合全检查器）、`compile/state_escape`（五处）、`compile/stream`（顶层 let stream）、`effects_syntax.capture_escapes`、`masking_transition.capture_escapes`；原 8 份控制/回归计划全绿（4.2）。
- 探针：正常形态的路径/var 形参直接写、stream 参数/var/循环/匹配/解包、命名/缺省/with var 实参、就地控制。
- 本 Release 结束仍**不删旧报点**；S4 不开始。

**Release 2 增量（S4 删除的必要条件）**：

- 未走体/实例体按需捕获：泛型、rest、`constas`、`with-rest`、head、open-rank/non-concrete（能写出的范围）；每个 GIR build 路径有探针证明到达；speculative 失败路径无泄漏。
- GIR 当前 `diags_` 提交 + abort 与旧行为一致；多错/顺序按 D-1220-57 记录。
- 正常走到与未走体的计数拆开；总覆盖由两类合计 + 探针证明。
- 探针：未走体真实 D3（如泛型内闭包写、rest 内 stream/写）、实例化 speculative 场景、顶层/装饰函数豁免与 Stream 不豁免的对照。
- **最终全量验收**：4.2 的点名计划与 4.5 的探针；4.3 的 snapshot/determinism；4.6 D4 表；4.7 S4 清单。S4 删除由决策者另行授权，B 不自行删旧。

### 4.2 点名计划（原 8 份不动，加 2 份，保留 escapes）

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
- **加** `compile/stream`（`capture_stream`：唯一 `StreamCaptured` 活例）；
- **加** `compile/state_escape`（5 条直接写 D3）；
- `linear/var_reference`（原 8 之外，升为 Release 1 的**硬判据**）：三处复合写必须同一次检查里全由检查器报，首错 `34:9`，输出含 `'v'`/`'out'`/`'total'`；
- `effects_syntax.capture_escapes`、`masking_transition.capture_escapes`、`opt.e9`、`opt.inline_cycle` 等其余 D3 活例由受影响计划/整树快层覆盖；
- `compile/var_closure` 的控制条目逐条跑：`ok.update_reads_a_captured_var`、`ok.a_closure_made_in_each_turn_of_a_loop`、`err.assignment_to_a_captured_let_is_refused`、`err.a_discarded_result_of_a_captured_name`、`err.a_captured_nullable_var_is_not_narrowed`、`ok.a_captured_var_assigned_after_the_closure`、`ok.a_captured_var_handed_to_a_var_parameter`、`ok.a_captured_var_written_after_its_closure_is_put_into_an_array`。

**若 Lead 坚持原 8 项不增**：`StreamCaptured` 与 `state_escape` 五条没有点名证据，B 验收不完整；`compile/escapes` 不能替代 `compile/state_escape`（前者是词法转义）。

### 4.3 验收读数与工具（与既有 S4 口径一致）

- **前后 `fe-snapshot`**：以 B 起跑时的尖为 before、B Release 尖为 after；`take --out <dir>`、`compare --before --after`，覆盖点名计划（若工具支持 `--plan`）；D3 诊断文本/位置差异必须能归因：旧 GIR → 新检查器的同一 code/name/position，或经批准的多错差异。
- **全树快层 / 受影响层**：B 是编译期语义迁移，受影响的是点名计划 + 新探针；按车道口令跑受影响层，不自行下整树结论；若最终验收要求全树，另按批准范围跑。读数要贴 `[SUMMARY]` 与真实退出码，不只报“0 致命”。
- **determinism**：同一输入两次 `--diag-format json --color never --max-errors 0`（或计划 runner 的重跑）逐字节 diff；至少 `var_reference`、`state_escape`、一个混合探针。
- **D4 表**：复查 20 条键/归属/报点；B 不增删。另记 D3 当前检查器/旧 builder 的报点迁移（4.6 之外）。#17 仍 checker 1 / GCT 2 / GIR 5。
- **编译/测试读数**：Release 1/2 都要真跑受影响计划与探针；探针若需要构建，使用批准后的构建方式；本页阶段没有构建读数。失败先取回 stdout/summary 再归因，不手工复跑同一用例冒充读数。

### 4.4 计数（B 版本：保留 A 的 7 个名字，增补写形态/未走体）

**正常走到（`run()` 末尾打印）**：

| 计数 | 含义 |
|---|---|
| `typecheck.capture.functions` | 进入捕获分析的函数体/实例副本数（正常走） |
| `typecheck.capture.uses` | 捕获使用事件数（D5 写入次数） |
| `typecheck.capture.bindings` | 至少被捕获一次的不同声明数 |
| `typecheck.capture.stream_candidates` | 被捕获关系确认、按 `streamReadOnce` 判定为 stream 的候选（正常走） |
| `typecheck.capture.stream_reports` | 实际报出的 StreamCaptured（正常走） |
| `typecheck.capture.write_direct_candidates` / `.write_compound_candidates` / `.write_path_candidates` / `.write_vararg_candidates` | 各写形态候选（正常走；各入口独立计数） |
| `typecheck.capture.write_reports` | 实际报出的 ClosureAssignsCapturedName（正常走合计） |

**按需/未走体（在 GIR 建体时发出，`phase::count`）**：

| 计数 | 含义 |
|---|---|
| `typecheck.capture.unwalked_bodies` | 通过按需钩子分析的未走体/实例副本数 |
| `typecheck.capture.unwalked_stream_reports` | 未走体实际报出的 StreamCaptured |
| `typecheck.capture.unwalked_write_reports` | 未走体实际报出的 ClosureAssignsCapturedName |

说明：

- `run()` 的计数在 GIR 之前打印，**不能包含**按需事件；所以 `stream_reports`/`write_reports` 只统计正常走。最终覆盖 = 正常 + unwalked；探针再给逐类证据。不得在交接里把正常 `stream_reports=0` 解释成“未走体没报”。
- 同一绑定多使用去重为 `bindings`；同一（声明、捕获函数）不重复报；多错继续报、不早停（除非旧 builder 本身早停，按旧行为）。
- 这些计数是新的 phase counter 名，不是 D2 记录字段；不改 TypedTree 形状。若实现发现需要新增记录型，先报。
- A 的 7 个候选名全部保留；B 增补 `write_compound_candidates`、`write_path_candidates`、`write_vararg_candidates` 与 3 个 `unwalked_*`。以本表为准；`stream_reports`/`write_reports` 只算正常走到，未走体看 `unwalked_*`。

### 4.5 探针清单与撤除

**执行方式（批准后才跑）**：探针放在构建机的独立根（如 `/tmp/fe2-s3-4b/`），用临时计划/直接命令，带 `timeout`/`-TimeoutSeconds`；脚本或探针不得放进 `test/cases/` 或计划目录；每轮生成与读取分开调用；跑后删除自己的临时目录，报 `git status --porcelain` 与探针位置/时间。沿用现有 tracked 探针（`probe/refleak`、`runtime/cost_probes*`、`probe/lease-width`）不归本票删改。探针数量/时长由 Release 预算控制，按类选取最小可证伪样例。

**正常形态（Release 1）**：

1. stream 参数（普通/`var`/`with`）捕获；stream 局部 `var` 赋值后再捕获（当前位置）；循环状态 stream、循环元素 stream；`match` case、解包组件 stream；窄化后的 stream（如语言可写）。
2. 直接写 `var` 形参（非复合）；路径写 plain/compound；命名实参/缺省/`with` 的 `var` 位置；`var` 局部直接写与复合写。
3. 阳性对照：`let` 仍 `ImmutablePassedToVarParam`；无匹配 RHS/就地失败仍旧 `NoMatchingFunction`（或旧行为）；`ok.update_reads_a_captured_var` 不误报；顶层/被装饰当前函数的 Closure 豁免与 Stream 不豁免。
4. 多错：同模块直接写 + 复合写 + `var` 实参；重复两次逐字节相同。

**未走体（Release 2）**：

5. 泛型函数（含闭包写局部 `var`/stream），实例化后触发；检查事件是否由 GIR build 点到达。
6. rest 函数（普通 rest、`with-rest`、`constas`）内的闭包写/stream；`head`、open-rank/non-concrete（若语法可写）同类。
7. speculative 实例失败场景：错误实例不应把捕获诊断泄漏到非选中路径；对照检查。
8. 未走体的 Stream 位置/名字；直接、复合、var 实参在实例副本中的 origin/name。

**撤除**：

- 临时探针目录、临时计划、构建机产物全部由本票删除；删除前先列清单（只删自己建、记过清单的路径）；仓库 `test/` 不新增未跟踪文件；最终 `git status --porcelain` 空。
- 若采用常驻回归用例：需另批/另票决定，把文件加入 `test/cases/` 与 `test/plans/`，按该批的 AST/计划规则处理；**本页不把它算作已批范围**。B 的 S4 删除验收优先建议有常驻覆盖（因为现在 stream 参数/var/循环/匹配/解包、路径写、var 形参直接用例缺失）；若决策者只批临时探针，S4 的回归风险由决策者确认。

### 4.6 D4 20 条（一条不动，零删除）

| # | 诊断键 | 目标层/归口 | B 后动作 |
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
| 17 | `TupleUnpackingCountMismatch` | 类型检查（S3 解包记录） | 不删、不迁；当前 checker 1 / GCT 2 / GIR 5，B 不改 |
| 18 | `TypeFunctionNotApplicable` | 类型检查 | 不删、不迁；原计划 |
| 19 | `UnresolvedReference` | 名字层 | 不删、不迁；原计划 |
| 20 | `UsesPromiseViolated` | FE-5 | 不删、不迁；原计划 |

- 第 21 个跨层同键 `ValueWhereTypeRequired` 仍在 20 条之外，B 不碰。
- D3 不在 20 条内；D5 是字段填充，不是新诊断；`CaptureAfterRecursiveCall` 不在表内。
- **归属读数提醒**：`scripts/check-diagnostic-ownership.mjs` 当前 STAGES 只有 parse/gct/gir/library，`typecheck` 不在其中；`TupleUnpackingCountMismatch` 的 checker 报点与 GCT 两处已因 `gir` 归属被视为 off-stage。B 把 D3 也从 `gir` 迁到 `typecheck`，在旧 GIR 报点尚未删除前，归属读数会把这 2 个新检查器报点算作 off-stage；**B 不要求这个读数在迁移期为 0**。S4 删除旧 GIR 报点同笔把 D3 registry 归属改到 `typecheck` 并给 guard 增加 `typecheck` stage（见 4.7）。这不改变 D4 20 条，也不构成 B Release 的失败条件，但不能在 S4 后留着旧归属。

### 4.7 S4 能否删 D3：可以，前提如下

**结论**：B 的 Release 2 全绿后，S4 **可以**删 `captures.cpp:204`（Stream 报告）与 `captures.cpp:328`（Closure 报告）；但这必须是一个有清单的 S4 提交，不能由 S4-1 顺手做，也不能在 B 未完成时做。

**前提（全部满足才删）**：

1. B 两 Release 验收全绿：点名计划 + 探针 + determinism + snapshot；正常走与未走体合计覆盖所有 D3 活形态。
2. 未走体钩子对 GIR 的**每一种**建体路径有证据（泛型 `instanceFunction`、rest inline、其他 open/non-concrete/native 体；探针 + 代码路径）；若有路径未接到，停止。
3. 3.6 门控通过：`let`、`NoMatchingFunction`、`UnusedPureResult`、就地改写、partial context 等控制不变成 Closure/Stream；单错不换诊断。
4. Stream origin 对齐（`var` 当前值、循环、match、解包、窄化）有探针；不能确定的分支在页面记录，相关形态不得宣称“可删”。
5. D4 20 条不动；#17 不动；`compile/escapes` 保留。
6. S4 删除方式正确（见下）；不删 `CaptureAfterRecursiveCall :175`、capture port/table、`streamReadOnce` helper（B 已共享）。
7. 归属：S4 同笔将 `StreamCaptured`/`ClosureAssignsCapturedName` registry 归属从 `gir` 改为 `typecheck`，并扩展 `check-diagnostic-ownership.mjs` 的 STAGES；否则归属读数会留下“没有 typecheck stage”的债。若该脚本变更不在 S4 授权范围，则 S4 不得宣称归属清零，须报给决策者另批。
8. 删除后跑受影响计划/探针，确认没有旧 builder 报点残留、没有漏报、没有重复；检查器是唯一报点。

**S4 删除清单（建议）**：

- `captures.cpp:202-207`：删除 Stream 报告块（条件 + commit/throw；至少 `:204` 的 commit 与 `:204-207` 的 throw 不能留）。**保留** `captureInto` 的 port 建立/登记、capture table、`streamReadOnce` 的实现与 include。
- `captures.cpp:300-330`：删除 Closure 的报告/throw（`:328`）；`requireCapturedNameWritable` 如已无其他调用者则删函数与两个调用点（`builder_operator_writes.cpp:410-412`、`builder_with.cpp:66-68`）；`closureCapturedName` 若仍被 `isWritableNameRoot`（`captures.cpp:182`）使用，**保留**，不要误删导致旧 GIR 对捕获名的路径判定改变。
- `CaptureAfterRecursiveCall`（`:175`）**保留**；如 S4 想动 late-capture 逻辑，另开票，不在本删除内。
- `streamReadOnce` 从 `captures.cpp` 移到共享头后，S4 只删报告块，不动共享判定；如果 B 未采用“共享头”方案，则 S4 不得删 `streamReadOnce` 本体（检查器还会用）。
- 不改 D4 20 条、不改 #17、不改 `compile/escapes`；不改变其它 GIR 行为。
- S4 的最终读数：点名脚本/快照/探针，以及“检查器报点存在、旧 builder 报点不存在”的正反证。若旧报点删后出现新红或漏报，回退该 S4 提交并报 B 缺陷，不补旧路。

---

## ⑤ 风险、预算与待裁点

### 5.1 关键风险（按优先级）

1. **未走体钩子不成立/覆盖不全**（最高）：rest 走 `inlineRestCall` 而不经 `instanceFunction`；open-rank/non-concrete 可能根本没有可由检查器分析的实例副本；实例副本的 `PrivateInstanceGuard` 还会关掉 `captureIdentitiesToTree_`，可能没有可回放的绑定/值记录。若不能对每个 GIR build 点提供同一捕获分析，B 不能做到“全由检查器报”，S4 不能删。**处置**：Release 2 前先做路径探针/代码路径清单，并确认副本记录可用；任一缺口停手报，不用旧 builder 留口。
2. **优先级门控反例**：为避免抢旧错误，B 需要知道旧 GIR 会不会到达写/捕获；尤其就地改写（`err_in_place`）、partial context（`VarContextParameterCannotBeBound`）、无匹配/未使用结果。S3 现无“就地改写是否适用”的完整事实（`typecheck` 只做解析/记录，不执行 rewrite）；若不能共享纯判定或新增 S3 事实，`err_in_place` 可能从 Closure 变 NoMatchingFunction 或反向。**处置**：Release 1 首步把这个门作为探针/实现前置；不得用无条件 Closure 报点硬过。可能需要一笔很小的 S3 共享判定/记录变化，先报再改。
3. **stream origin 对等**：`var` 当前值、循环状态/元素、match/解包/窄化没有现成活例；B 的轻量 value-origin 不是 SSA，合流/多次赋值可能与旧 GIR 的 value origin 不一致。**处置**：逐类探针；不能对齐的类保留旧报点并把该类从 S4 删除范围剔除；或另批改数据流（本页不自行改语义）。
4. **归属/诊断层**：D3 检查器报点在迁移期被视为 off-stage（guard 无 typecheck stage）；S4 改 registry + guard 的 stage 是必要清理，容易被漏。**处置**：4.7 列前提；S4 若不动 guard，不得宣称归属清零。
5. **多错/报告顺序**：`var_capture` 三处、`state_escape` 五处必须一次报全；检查器早停或按语句顺序不同会让旧测试失败。**处置**：检查器规则不早停；determinism 连跑；与旧顺序差异按 D-1220-57 记录，不擅自改期望。
6. **正常/晚到计数**：`run()` 计数在 GIR 前，未走体只能在 GIR 计数；若把 `stream_reports=0` 当覆盖证据会误判。**处置**：4.4 两类拆分；验收合计 + 探针。
7. **speculative 语义**：`instanceFunction` 的 `PrivateInstanceGuard` 阻断诊断；若按需事件直接写普通 sink，可能泄露 speculative 失败或重复。**处置**：事件由 GIR 当前 `diags_` 提交/abort；不修改 catch 语义；释放/回滚测试。
8. **测试缺口**：stream 参数/var/循环/match/解包、路径写、var 形参直接写、泛型/rest 未走体目前无现成活例；只靠临时探针则 S4 后无回归保护。**处置**：建议 Release 2 或 S4 前加常驻用例（另批）；若只批探针，要明确接受回归风险。
9. **预算超支**：B 约 1,300–1,950 行（不含常驻用例），比 A 多；钩子/rest/S3 就地门可能再增。**处置**：两个 Release 分别报实际读数；Release 2 前若出现结构性问题，停手并按“退回 A/S3-5/②”请求新裁，而不是偷偷缩 B。
10. **D5 语义边界**：D5 是 use 记录事实，不等于“每一条捕获都报 D3”；`let`、顶层/装饰函数、未走体副本的区分必须分清，避免把 D5 当诊断条件。

### 5.2 估算（与 2.2 对应）

- 净代码：1,300–1,950 行；开发 4–6 日；两次 Release，各 1 次构建/测试读数（若工具链/构建排期另计）。
- 关键路径：Release 1 的 S3 就地门 + 正常写/stream 形态；Release 2 的 GIR 未走体钩子 + speculative/事件验收。
- 若两票拆 B，总工作量接近，但多一次交接且重新引入 S3-5 缺口，不建议。

### 5.3 待裁点

| # | 问题 | 建议 |
|---:|---|---|
| 1 | 接受 B 为 S3-4 唯一口径、不留 S3-5 缺口？ | 按 D-1220-97 已是；本页按此执行 |
| 2 | 票/Release：1 票 2 Release？ | 建议接受；若只给 1 Release，接受风险前移，但仍不在未走体验收前删旧 |
| 3 | 按需捕获的架构：检查器规则 + 事件经 GIR 当前 `diags_` 提交/abort（speculative 保持）？ | 建议接受；若要求检查器直接 commit，需另设计可回滚 sink，成本上升 |
| 4 | 就地改写/partial 等优先级门是否允许加一个小的共享纯判定或 S3 事实？ | 允许先报最小形状；否则 `err_in_place` 不能诚实迁移 |
| 5 | Release 2/S4 前是否加常驻回归用例覆盖新形态？ | 建议加；若只批临时探针，S4 删除需明确接受残余回归风险 |
| 6 | S4 是否同笔改 D3 registry 归属 + `check-diagnostic-ownership` 的 typecheck stage？ | 建议同笔；否则归属读数残留，需另批 |
| 7 | 计数是否接受 4.4 的 B 版本（含正常/晚到拆分与新写形态计数）？ | 建议接受；不改 D2 记录型 |

---

## 附：来源与复核

- 决策依据：D-1220-97（B 口径：全形态 + 未走体全由检查器报；S4 后续删 `captures.cpp:204/:328`）；Lead 对验收的修正（`compile/escapes` 是词法，保留；加 `compile/stream` + `compile/state_escape`）。
- 输入/参照：`D:\Temp\fe2-s3-zero-build-plan.md`（S3 基线，D3/D5 原设计）；`D:\Temp\fe2-s4-review.md`；`D:\Temp\fe2-s4-zero-build-summary.md`；`D:\Temp\c1216-218-d4-table.md`；`D:\Temp\notes-1000-batch.md`；S3-3 落地 `6d46342c58` / develop `55b9d13ce4`；S4-1 实测。
- 代码复核 @`83f6bc2653`（`src/test` 与 `fe66868a36` 相同）：`type_checker.cpp` blob `a4d7292d9c...`；`captures.cpp` `acaca407...`；`typed_tree.h` `00322e13...`；`capture_analysis.*` 不存在；检查器 `SemanticDiag::` 唯一 `:754`（#17）。仓库内 S3-4 页在 `83f6bc2653` 仍是 A 页；本页为 B 修订，待 docs 批替换。
- 起稿时（18:44）工作树干净；交回时（18:48）工作树有别的车道未提交修改，本页未触碰、未据此改锚点。未构建、未跑测试、未提交、未建枝、未修改任何跟踪文件；本页仅写 `D:\Temp\fe2-s3-4-zero-build-plan.md`。