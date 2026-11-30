# CC 截稿前的槽位：六格 CC、两格 3b

负责人 2026-11-27 定：CC（摘要 12-01、全文 12-03）之前，八个开发槽里六格做 CC 要的特性，两格做重构阶段 3b；同日又加 C7（在程序里生成 ONNX 模型并交 ORT 执行），排在 3b 之前；截稿后 3b、3c 回到满格。晋级、红的处置、文档同步、3a 残留不占开发槽，交给杂项与缓冲车道，或排在截稿之后。

在跑的非 CC 车道（`task-187`、`task-89`、`task-153`、`task-85`、`task-32` 等）做完手上这一步就交回，交回后这一格不再接非 CC 的卡，改接下表里没人做的那一格。不为腾格子打断正在跑的一步。

## CC 六格

| 格 | 做什么 | 验收（读数） |
|---|---|---|
| C1 遍即函数 · 名字与登记 | 计划 `2026-11-26-pass-as-function.cn.md` 第 1 步收尾（核心里的 `passAliases`，`src/kernel/execute/pass.cpp:97`，以及按"是不是遍"开的特例 `isPassDeclaration`）与第 2 步（遍只在算子表里登记一次） | 第 1、2 步原文的判据：`git grep -n "registerPassAlias\|passAliases" -- src` 为 0；遍注册表的读者为 0；`extract` 的 C++ 入口只剩一个；`stdlib-declarations --check`、`stdlib-reference --verify-ops` 全过 |
| C2 遍即函数 · 在程序里调用 | 第 3 步：程序里写 `f->std::cxx::cse` 编成该算子的节点，运行时内核拿到函数值、交回新的函数值；第 5 步那条诊断（程序里调用调度遍）一并做。C1 第 2 步的登记接口先定下来，C2 照它写，两格共用一个接口、各合各的 | 第 3 步原文：同一个 C++ 遍，程序里调用与命令行上跑，规范 jgir 逐字节相同（nvm、fvm、jit）；作用于闭包、库函数也成立；原函数调用后不变。第 5 步：一条负例钉住诊断 |
| C3 CC 主案例 · 前向 | 轮数由数据决定的循环在图上的表示；导出器"每轮收集一个值的循环"那个拒绝（`src/stdlib/onnx/exporter.cpp`）按原则 9.9 做：残差作 `Loop` 的逐轮输出；`onnx::export_model` 导出前向 `Loop` | 一条主案例用例：同一个程序在 ORT 与 `std::nvm` 上的输出逐值对照（给出容差与依据）；导出的 `Loop` 过 ONNX checker |
| C4 CC 主案例 · 反向 | 对 `loss` 做 `with_grad` 再接局部优化，反向循环倒序读残差，导出反向 `Loop`。可以先在 `std::nvm` 上把梯度做对，再接导出 | 梯度在 `std::nvm` 上与有限差分对照；导出后 ORT 与 `std::nvm` 逐值对照 |
| C5 edit/view · 写法到图与查询面 | 计划 `2026-11-26-edit-view-frontend.cn.md` 的 A 段（在做：`task-181`，剩"延后实例化的体看不到块里的名字层"那一处）与 D 段（第 15 节的查询与编辑面、删 `graph_of`），连同 `task-170` 的 `inline` 节点实参与 `exit(d)` 收窄 | A、D 两段原文的判据；设计页第 2 节四个示例逐字编译、跑出结果；`probe/editview` 全绿 |
| C6 edit/view · 句柄与提交 | B 段（句柄出不了块的四条反例）与 C 段（块尾提交与换出口，接在 D 后） | B、C 两段原文的判据；第 2 节 `log_result` 原样跑通 |

## C7：在程序里生成 ONNX 模型并交 ORT 执行

负责人 2026-11-27 定：截稿前做出来，排在 3b 两格之前（下一个空出来的开发格就给它）。这是 CC 稿运行示例里的那一步：程序把训练好的网络译成 ONNX 模型，再交给 ONNX Runtime 执行。

| 名字与签名 | 做什么 |
|---|---|
| `onnx::model::<F, E>(fn: F, example: E) => Model<F>! when is_function::<F>()` | 把函数译成模型值。`Model<F>` 是 `onnx` 模块的命名类型，一个值，类型里带着来源函数的类型。`dynamic_axes`、`target` 照 `export_model` 作 `with` 参数 |
| `with <model: Model<F>> onnx::run::<F>(...args: ParamsOf<F>) => ResultOf<F>!`（模型是 `with` 参数，数据走普通参数，调用写 `x->onnx::run<model>`） | 交 ORT 执行。意思就是把 `fn` 作用到实参上，ORT 只是怎么跑，所以效应与 `fn` 相同；ORT 不可用、加载失败走错误值 |
| `with <out: string> onnx::save::<F>(m: Model<F>) => void!`（与 `export_model` 的 `out` 同名，调用写 `m->onnx::save<out: "...">`） | 写文件（写文件的效应） |

- **`model`、`run`、`save` 是普通算子**：登记在 `onnx` 模块的 `Executor` 里，内核在运行时拿到实参里的函数值（连同它的图）就地翻译，和程序里调用遍（C2）是同一个机制：算子收函数值、交回值。不在程序里找"导出请求"节点：`model` 的结果可以先绑到名字上、放在分支里、传给别的函数，换成哪种写法都一样能用，`run` 也只能这样实现。现在 `src/stdlib/onnx/passes/export.cpp` 里找请求的那一套（`isRequest`、`holdsRequest`、`requestIsReachable`、`leadsToRequest`、`callLeadingToRequest`，以及"入口图里还有没内联的调用"那条拒绝）随函数形式一起删掉，不改成去认 `model(...)->save` 这个写法，也不扩到嵌套图。拒绝诊断指向函数体里翻不过去的那个节点。
- **翻译只有一条路**：`model` 与 `export_model` 共用同一张算子映射表、同样的拒绝诊断；写文件的函数形式 `export_model::<F, E>(fn, example) => void!` 删掉，写法变成 `onnx::model(fn, example)->onnx::save<out: path>`（不计兼容，用例与文档一并迁）。命令行上的阶段形式 `export_model::<F>(f: F) => F!` 保留。
- **捕获的张量**：训练好的网络通常是捕获了参数的闭包，捕获的张量译成模型的初始值（initializer），不要求用户把参数改成实参。
- **张量交接**：按"头加共享缓冲"，与仓库里已有的跨运行时交接同一套；先找现成的那条路（Python 桥或已有的 ORT 交接），没有再接 ORT 的 C 接口，选哪条在第一笔交回里写清依据。

验收：
- 主案例前向：`run(model(forward, example), x)` 与直接调用 `forward(x)` 在 `std::nvm` 上逐值相同（给出容差与依据）；
- 一个在程序里训练了几步的两层 MLP：训练后的网络 `model` 再 `run`，与直接调用逐值相同，参数走初始值；
- `model` 对一个映射表里没有的算子报原有的拒绝诊断（负例）；`run` 在 ORT 不可用时交回错误值（负例）；
- `save` 写出的文件过 ONNX checker，与原 `export_model` 写出的逐字节相同（同一函数、同一参数）；
- 迁完后 `git grep` 里不再有 `export_model` 的函数形式调用。

### C7 落地备注：程序里写 `model` / `run` / `save` 时先知道这两条

- **`onnx::model` 交回的是错误值 `Model<F>!`，不是裸 `Model<F>`。** `run<model: m>` 与 `save` 的 `with` 参数要的都是裸值，所以模型必须先拆出来：`match model(fn, example) { case error e => { return e } case m => … }`。直接把 `model(...)` 的结果交给 `run` 编不过，诊断是 `SemanticDiag::NoMatchingFunction`「No matching function found for argument types: `<Model<(x: float[4]) => float[4] pure>!>`」。
- **`match` 的两条臂必须给出同一类型，`return` 要写在臂里。** 一条臂给 `Model`/`f32[…]`、另一条臂给外层的 `string!` 并不汇合（`Return type mismatch between branches … expected 'string', found 'Model<…'`），照 `test/cases/modules/onnx/export_fold_save.cml` 那样写 `case error e => { return e }`、`case v => { return '…' }` 最稳。

两条都是写用例时真撞上的，不是推测。

### C7 已有读数

- 正例（`test/cases/modules/onnx/cc/model_and_run.cml`）：`model(forward, x)` 再 `x->run<model: m>`，`direct [5.5, -0.25, -1.5, 3.0]` 与 `via_ort [5.5, -0.25, -1.5, 3.0]` 逐元素相同，无需容差（同为 f64、同序算子）。
- `save` 与 `export_model` 同一函数、同一 example：两个文件都 1745 字节、SHA-256 同为 `14731753ed47f62e49e1baca5ca327277016414139fdc641f796a9b530d0201d`、字节逐一相同，两个都过 `onnx.checker.check_model(..., full_check=True)`（各 28 个节点）。一张算子表、两种写法。

- 训练后的网络（`test/cases/modules/onnx/cc/trained_mlp.cml`）：参数是捕获的结构体（不是实参），`with_grad` 走三步梯度下降后 `model` 成模型、`run` 交给 ORT、`save` 落盘。`direct [0.4719266185916099]` 与 `via_ort [0.4719266185916101]`，**差 2.2e-16（相对 4.7e-16，约 2 ulp）**，不是逐位相同：`tanh` 是 libm 调用，解释器与 ORT 的最后一位不必一致 —— 这一条按 8 ulp 相对容差（约 1.8e-15）钉住，依据就是这句。"参数走 initializer"的确认：保存的模型有 14 个 initializer，程序打印的四个训练张量（6+2+2+1 个数值）**每一个数值都能在 initializer 的数值里找到**；导出器把捕获的矩阵折成一个值一个标量 initializer（`const_1`…`const_10`），`w2` 则是一个 `[2]` 的 initializer。
- 负例（`test/cases/modules/onnx/cc/model_unsupported.cml`）：函数里调用一个映射表没有的算子（`nn::softmax_cross_entropy`）时，`model` 自身就交回 `ExportUnsupported`，原文是导出器那句、没有新诊断：`ExportUnsupported: operator 'nn:softmax_cross_entropy' has no ONNX lowering at opset 17 but receives a value that depends on the model input.`，位置 `model_unsupported.cml:16:13`（错误值走到 `main` 出口、无人处理 ⇒ `RuntimeDiag::UnhandledError` / `0x04000051`）。这一条不经过 `save` 也不经过 `run`。
- 负例（`test/cases/modules/onnx/cc/model_absent_runtime.cml`）：**不可用的运行时在建模阶段就被判掉**，不在 `run` 里。`model<target: 'onnxruntime-absent'>` 走 `CapabilityTable::forTarget` 拿到 `nullptr`（`src/stdlib/onnx/capability.cpp:78-85`），导出器当场拒绝，原文 `unknown export target 'onnxruntime-absent' (known: onnxruntime-cpu, or 'none')`（`src/stdlib/onnx/exporter.cpp:5236-5246`）。也就是说 `run` 交回错误值的那条"运行时不可用 / 会话加载失败"分支（`src/stdlib/onnx/module.cpp:423-426` 在进程内建会话）**用程序文本够不到**：它要 ORT 的库本身不在，那是宿主环境的事（不许动别人的库），所以这一格按"建模阶段拒绝"照实钉住，不为了凑 `run` 的错误值去改行为。
- **写法迁移的两个样本**（`model(...)->save<out: …>` 取代函数形式 `export_model<out: …>(fn, example)`）。判据是"迁移后导出的 `.onnx` 逐字节不变"，做法：把两个用例分别按旧写法还原成临时副本，同一函数、同一 example 各写一次并比字节：
  ```
  backward_collect.cml: new 2987 bytes 5434ac6e6e8f4714, old 2987 bytes 5434ac6e6e8f4714, equal True
  export_branch.cml:    new   896 bytes c8d670ea4c2e5934, old   896 bytes c8d670ea4c2e5934, equal True
  ```
  `cc_backward_export.ort` 与 `cc_backward_residuals.nvm` 迁移后仍绿 ⇒ 迁移没有动模型内容，也没有动程序输出。
- **另有一处不是用例、但必须跟着改的**：`src/stdlib/onnx/passes/export.cpp:255` 的拒绝诊断里写着 `export_model<out: "model.onnx">(fn, example)` 这个写法。全量迁移时要连同它一起改成 `model(fn, example)->save<out: …>`，否则诊断教人写过时的写法。**这一处单独列，不混在用例清单里**；改它会动到断言该诊断文字的用例，属于全量迁移那一笔的活。
- 全量清单的实况（供那一格估量）：`git grep "export_model\s*<"` 命中 97 个文件，其中 `test/cases/…` 的真实调用点 86 个、`src/stdlib/onnx.cml` 的 `@example` 三行、`docs/` 若干、`passes/export.cpp:255` 一处诊断文字；命令行阶段形式 `export_model::<F>` 保留不动。
### 迁移函数形式那件事：口径不足与它的补法（含 5 条红的分类）

**阶段形式与函数形式不是同一件事：前者靠后者作输入。** `onnx::export_model` 这个命令行阶段形式 `apply()` 时要在程序里找 `onnx:export_model` 的**请求节点**（`src/stdlib/onnx/passes/export.cpp:445 isRequest`、`:451 holdsRequest`、`:462 requestIsReachable`、`:473 leadsToRequest`、`:641`），而请求节点就是函数形式 `export_model<out: …>(fn, example)` 的调用。把用例里的函数形式换成 `model(...)->save<out: …>` 之后，那些走阶段形式跑的用例里**再没有请求可找** —— 它们不是"输出值变了"，而是"这个遍没有可导出的东西"。所以：**迁走函数形式会让阶段形式的用例失效**，两件事必须一起做。

**"阶段形式的用例数不等于依赖数：`args` 里看不到的 `.py` 壳也是依赖。"** 按计划条目的 `args` 里有没有 `onnx::export_model` 判定，只得到 12 处；而实际红掉的用例文件是 **19 个** —— 差额里 `ort_*`、`export_loop*`、`opt/inline/*` 是通过 `.py` 壳调用阶段形式的。**按红回退比按 `args` 判定更准**，这是把口径不足补上的实例；下一次同类迁移，先按红回退、再按 `args` 补，别只信 `args`。**但"按红回退"也要在新基线上做** —— 旧尖上的红可能已经修掉，照着旧名单回退就会把"过期的红"当成"阶段形式依赖"退回来。

**5 条红的分类**（基线 = 未打补丁的尖，补丁 = 自足那批 65 文件迁移）：
| 条目 | 基线 | 打补丁 | 分类 |
|---|---|---|---|
| `pass_export_equals_export_model` | 红 | 红 | 既有 |
| `ort_core_slice` | 红 | 红 | 既有 |
| `export_loop_for` | 红 | 红 | 既有 |
| `resnetbn_train_step_export` | 红（exit 2；整层跑时是 259.15 s / 199 s **超预算**） | 红 | 既有/负载，**需安静机器复测，不算通过** |
| `ort_var_parameter` | **绿** | 红 | **迁移导致**：它的 `.py` 壳把同一个模型"由算子导一次、由阶段形式导一次"（`("pass", ["std::macro","std::opt","onnx::export_model"], …)`），属阶段形式依赖，按 (b) 不动期望 |

（上表在换基到 `b72c055dbe` 后重测，结论同：四条基线红、`ort_var_parameter` 仍是"基线绿→补丁红"，故自足批为 **115 处**。**决策者定的阶段形式新形状**（`D-1129-071`）：阶段形式保留，但改成"作用在它拿到的那个函数上"——命令行对根函数（`main`）翻译，源码里 `f->onnx::export_model<out: …>` 翻译 `f`；样例形状取函数参数的声明类型，形状不定处由 `--arg` 绑定的值或 `dynamic_axes` 给出；翻译完照旧把图原样交下去，**不再找请求节点**（那五处与函数形式一起删）。排期：截稿前先保 `model`/`run`/`save` 的正例，阶段形式改造单开一格、CC 空出位子才做。

**覆盖数（旧副本在原地生成后）**：`43 → 12 处`。做法是把旧写法的副本写在**同一个目录**里（`__old_<name>.cml`，跑完删），这样依赖同目录同伴的用例也能跑；128 处里 85 处在迁移后的树上有对应文本，其中 **73 处模型字节相同、12 处退出码不同**，其余 43 处的记录文本不在当前树里（就是没迁的那批）。12 处退出码差异里，`cc/save_matches_export.cml`（两种写法并排的用例，本该排除）与 `ort_argmax.cml`（旧副本自身跑不起来）不算信号；**真正要停下的是 3 处"新写法跑不起来"**：`loops/onnx_exported.cml`、`export_loop_pass.cml`、`export_loop_values.cml`，报的都是
`No matching function found for argument types: <> ((x: float[...], w: float[...]) => float[...] pure, (float[2, 2], float[2, 2]))`
—— 元组形状的 example 配 `model::<F, E>` 不成立，属"改写会改行为"的那类，**不得迁移**。

**中途死了要留下部分读数**：这类探针要打 `已处理 N/128` 的进度行，并把汇总写在 `try/finally` 里；上一版没有这两样，异常一退就只剩半截逐条、拿不到汇总，白跑一遍。
**另一个教训**：判据"逐名 0 新红"不满足时**宁可回滚也不带红** —— 今晚出现两次（`each` 那张 0 红表；这次 128 处全量迁移红了 23 条，回滚 `ac97962f77`）。
核于 `2926c93ea1`。
## 3b 两格

| 格 | 做什么 | 验收 |
|---|---|---|
| B1 事实存储合一（`task-195`） | 两套事实存储（`camel::facts::Store` 与 `runtime::fact::FactStore`）合成一套，留在 `GraphView` 上的那一套 | `runtime::fact::FactStore` 的引用为 0；两套各自的序列化在合并前后读数相同；新增红 0；`code-size` 净减 |
| B2 编辑会话两个入口（`task-194`） | 3b 计划原文：高层编辑算子与底层原语两个入口，记编辑种类与碰过的区域、通知监听者，发布时按编辑记录分档检查。C6 的块尾提交接在这上面 | 3b 计划原文的判据；写图的点位都走这两个入口（计数只减不增） |

`task-196`、`task-197` 与 3a 残留六格（`task-199`–`task-204`）排在截稿之后。

## 每格交回

带四样：本格判据的读数原文、快层逐名比的新增红（0）、`code-size` 的净变化、下一步还差什么。

## 收集循环的反向：导出器现在拒在哪

C4 的读数分两截。**前向与残差这两截已经通了**：`test/cases/modules/onnx/cc/backward_collect.cml` 的循环携带状态、每轮把残差收进数组、loss 读这个数组；同一个程序里

- `with_grad` 的梯度与**手写倒序反传**（从最后一个残差往回读 `residual[j]`，不碰前向状态）差 1.4e-14（相对 2.7e-16，机器精度）；
- 与中心差分差 3.1e-09（相对 5.9e-11，判据界 1e-4）；
- 前向导出过 `onnx.checker` 的 full_check，ORT 上的值与 nvm 的值相对差 **0.00e+00**（`test/plans/feat/modules/onnx_cc_backward.plan.toml` 的两条）。

**没通的是把反向本身导出成 Loop**，落点是一句现成的拒绝（`src/stdlib/onnx/exporter.cpp:4300-4308`），原文：

> `this exporter does not yet lower a collecting loop's reverse into ONNX sequences`

它上面 4290-4299 的注释已经把理由与两条正路写清：反向 replay（`emitLoop` 的倒序 Loop + `linearReplay`，从 `a_0` 重算状态、无 tape、代价对 n 二次）会把前向体里的 append 再走一遍，而 append 没有 ONNX lowering；要么携带 sequence（`SequenceInsert` / `SequenceAt`），要么携带长大的张量（`Concat`）。这是"还没写"，不是"ONNX 做不到"，所以拒绝的是它自己那句，不是通用的 "no lowering at opset N"。

核于 `0b218584fd`。
## 决策者的定期审查

合并照常走，不等审查。决策者定期翻看 CC 六格与 3b 两格已合进 integration 的代码，有问题就开返工格。看的是架构层面：

- 有没有第二份真相：同一件事在别处已有定义或已有判定，这一笔又写了一份；
- 是不是挂在已有的抽象上（`GraphView`、事实框架、算子记录、编辑会话），还是绕开它另走一条路；
- 有没有按名字的特例、后端各自推导语义、为让检查变绿而改语义；
- 接口是不是只加不改（3b 计划的接口纪律），改了的有没有单独一笔；
- 新代码放的层对不对（内核、库、后端、工具），依赖方向是不是单向。

返工意见写清是哪一条、在哪个 `文件:行`、要改成什么形状，作为一张新卡派出，排在同一格的下一步之前。










### 判枝的两条读数纪律

**`git cherry` 干净 ≠ 内容没进 develop。** 三条落后枝用 `git cherry origin/integration <枝>` 都是 0 笔"已在上游"，但其中两条的内容其实已经在 integration 里：`lane/knownfail-vmap-call` 那笔只改 `test/plans/feat/transforms/compositions.plan.toml`，同一件事由 `589e008379` 落地；`lane/rename-resnapshot` 那笔只改 `test/cases/modules/rename/identity.mjs` 与它的计划，由 `0aff8048d4` 落地。它们与 integration 的差不再是"没进"，而是"旧基上的同一段改动"（patch-id 对不上，cherry 就看不出来）。**判枝要按它改的文件去查 integration 的历史，不能只看 cherry。**

**落后笔数是会过期的读数。** 同一批枝，一小时前的读数是 139 / 104 / 127，现在是 **392 / 290 / 356** —— 期间 integration 被连续晋级。**判枝前先 `git fetch`，量现数**；拿旧数下结论会把"早就被取代的枝"当成"还有价值待换底"。

**归档而不删掉的做法**：`git tag archive/<枝名> <枝名>`（tag 指向原尖，`3ae32e3f21` / `5ad6afc003`），`git branch --contains <sha>` 确认没有别的枝依赖它，再 `git branch -D`。内容去哪了要写在页里，别让下一个人再找一遍。

### 一个不可达的诊断：`SemanticDiag::EachAssignsOuterVar`（撤笔留痕）

`b98eaf8054`（EACH body 赋外层变量的独立诊断）在换底时通过了编译、却带着一条**走不到的诊断**：它的触发条件是 EACH body 自己写回外层名字（`src/compile/src/gir/builder_control.cpp:2994-3010` 读 `bodyPart->writes.order()`），而今天 EACH 的唯一来源是推导式，**推导式的 body 是一个表达式** —— 表达式里唯一能产生写入的是"调一个带 `var` 形参的函数"，那条路必然先撞 `src/compile/src/gir/captures.cpp:451` 的 `ClosureAssignsCapturedName`。两条读数合起来：**这条诊断当前不可达，不是用例写错了。**

处理：整笔撤掉（诊断 + 用例 + 计划条目一起去掉），不"改断言迁就"，也不"改诊断先后"（那是语义改动），更不造假绿。`catalog.coverage_zero` / `catalog.pinned_coverage` 因此自动转绿 —— 诊断根本不存在了。

**判词：诊断不是文字，是一条能走到的路；走不到就别先声明。**

**待补的卡**：W4 语法（`each` 与块体）落地后，`EachAssignsOuterVar` 才有触发表面；届时由那一格补诊断 + 用例 + 计划条目，并核 `catalog.*` 两条。
