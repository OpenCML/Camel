> 本页并入旧页 `core-operator-uri.cn.md`、`core-status-survey.cn.md`（旧名保留，供检索）。

**原文页与行数**：`work/release-0-3-0/core-operator-uri.cn.md`（58 行，其中正文 57 行） + `work/release-0-3-0/core-status-survey.cn.md`（120 行，其中正文 119 行） = 178 行；本页 190 行 = 各旧页正文照搬 176 行 + 结构 14 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 核心层：算子 URI 的裁定与现状调查

## 算子的 URI 是谁的身份：0.3.0 的做法 —— 旧页 `work/release-0-3-0/core-operator-uri.cn.md`（58 行，下文原文照搬）
第一节是裁定与执行口径：一个算子的 URI 归谁、代码与测试怎么摆——裁定原话照搬，不转述。


这一页写的是"一个算子的 URI 归谁"这件事定下来之后，代码与测试怎么摆。裁定本身由决策者给，本页只写**执行口径**与**已经拿到的读数**，免得下一个人拿半句裁定去改第二份契约。

## 一、裁定（在效）

- **URI 是实现的身份。** 一个算子叫什么，由**登记它实现的模块**决定；不是调用方起的名字。
- **`std:` 属于核心**：`std:op/…`、`std:struct/…`、`std:mark/…` 这类前缀，只由核心登记。
- **冒号前的前缀必须是登记它的那个模块。** 一个模块不能替另一个模块声明算子，也不能给自己的平名起一个不属于自己的前缀。
- **空协议的 `:op/…` 不保留。** 没有模块前缀的算子 URI 不再是一个合法的身份。
- **平名只在核心有一份，糖是别名。** `std::kernels` 里的平名是核心对算子的唯一命名；标准库里用起来更顺手的写法（糖）指向它，不另立声明。
- **`#impl(f)` 标出实现它的原生内核 `f`**（本模块一条私有的无体声明）；**一个模块 = `.cml` + `.cmo`（原生内核）**。所以"Camel 模块给自己的函数配原生内核并真的跑起来"是**现行规则**，不是遗留。

第二条的直接后果：**一个算子可以有多种调用形**（同一个算子、不同的元数/参数摆法）。今天 `std:op/idx_arr` 有 2 元与 3 元两种形、`std:op/slice_sub` 有 4/5/6 元、`std:struct/concat_arr` 2 元——**这是事实，不是 bug**；迁移时按"同元数重载"在 `std::kernels` 里并列声明，不要把它们拆成不同名字。

## 二、代码怎么摆

- `src/stdlib/std.cml` 里新增 `namespace kernels`：核心算子的平名在这里各出现**一次**（含 `#op('std:struct/copy_arr')` 这类 11 个平名；`panic` 是保守答案——它没有 C++ 对应体）。
- `src/stdlib/rulesets/` 里原先 19 处 `#op('std:…')` 全部搬到核心侧；判据是
  ```
  git grep -n "#op('std:" -- src/stdlib/rulesets   ⇒ 0 命中
  ```
- 规则键表按 **(URI, 元数, 平名)** 登记（`src/kernel/core/forward.cpp`），所以"同元数同名重载不许"这条语言规则在这里是硬约束：**一个算子要多种形，就在平名里并列出几种元数**，不要指望同名同元数重载。

## 三、诊断（现役四条，引用时用原文）

| id | 名字 | 说的是什么 |
|---|---|---|
| `0x181` | `NativeDeclarationForeignOperator` | 一个声明命名了**另一个模块**的算子（本裁定禁掉的那件事） |
| `0x17C` | `NativeDeclarationNotLoaded` | 声明命名了一个**没有任何已加载模块实现**的算子（无体声明只代表"某个已加载 C++ 模块的算子"） |
| `0x1DA` | `ImplKernelForeign` | `#impl` 指到的东西不属于本模块 |
| `0x1DB` | `ImplSignatureMismatch` | `#impl` 指的声明与实现签名不一致 |

## 四、测试集的 62 处怎么分（`test/cases/**`）

| 类 | 处数 | 原状 | 改法 |
|---|---|---|---|
| 甲 | 15 | 调用核心算子，但按旧办法"借一个本地名" | **导入 `std::kernels` 的平名**，调用处保留本地名（`export func at(...) { return index_into(xs, i) }`），图里还是同一个算子节点。13 处可这样改；2 处（`overloads/op_body_overloads`、`native/private_module`）要另判 |
| 乙 | 3 | 重复/重叠声明（`array_sort_redeclaration`、`overlap`、`when_shape_overlap`） | **期望改成 `0x181`**：这正是新规矩的正面用例 |
| 丙 | 29 | `#op('std:…') func add_kernel(...)` + `#impl(add_kernel)`：**借核心算子当自己的内核** | **不整族转乙**。用 `src/stdlib/test_support` 里**本模块私有**的内核算子（`test_support:op/add_l`、`:op/sub_l` 等，C++ 侧一行登记一个），Camel 侧同模块写无体声明 + `#impl` 函数，18 条 `runs=true` 的用例改调它们；另挑 3–4 条代表性改成乙（`0x181`），覆盖普通算子/泛型算子/`when` 臂三种形状 |

丙类为什么不能"改标签保留意图"：**给它换成本模块的 URI 之后，没有任何已加载模块实现这个算子** ⇒ 直接 `0x17C`，或运行期无执行体。`#impl` 不产生执行体，它只把本模块的一个函数指给**本模块登记的**内核。所以"保留意图"的唯一办法就是**给它一个真正属于它自己的原生内核**（第一段那条规则的用法）。

**现尖核对（12-09 夜，`git grep` 在 `origin/integration` 上量的）**：上表与本节按"迁移前"写的口径已部分过期——尖上 `test/cases` 里 `0x181` 字面 **0 处**（乙类改成了 `expect_diagnostic_name = "SemanticDiag::NativeDeclarationForeignOperator"`，`native_declarations.plan.toml:356/372/431/462` 四条），`std::kernels` 导入只有 **3 个文件**，`src/stdlib/test_support` 已删 ⇒ **"62 处按甲/乙/丙分"这一节只能当历史口径读**；要收尾测试面，得先按现尖重写判据。另：测试面里 `:op/…` 旧拼写仍成片存在（核心算符 URI 已改成 `std:op/…`），那是**另一件事**，由拼写迁移收口，不改这里的甲/乙/丙判据。

## 五、判据（迁移完成的样子）

```
· `library: … not compiling` 这一行整行消失（该字段只在 >0 时印）；
· `git grep -n "#op('std:" -- src/stdlib` = 0（核心侧的登记在 std.cml，糖与规则集里不再有 `std:` 声明）；
· 每个有平名的算子在 `std::kernels` 里出现一次，多种调用形按元数并列；
· `test/cases/**` 的 62 处：甲改导入、乙预期 `0x181`、丙用 `test_support` 的私有内核且 `runs=true` 的用例真跑起来；
· `check-operator-uri-literals` 的计数只升不降（新增字面量要登记，不放宽这道闸）。
```

## 六、一处别踩的坑

`std::kernels` 曾经"在 integration 上还不存在"——**别人报"已改完"不等于"已在尖上"**。迁移期间，任何"这块已经好了"的判断都要落到 `git grep` 在**现尖**上的读数，不要看枝上的读数。

## 核心层重构现状调查（只读） —— 旧页 `work/release-0-3-0/core-status-survey.cn.md`（120 行，下文原文照搬）
第二份是只读现状调查：核心层重构走到哪一步，基准与前提写在节内。


读数基准：`gh/integration` @ `938fb4d810`（2026-12-06 23:25 +0800，刚 fetch）。工作树 fsh-dev 与它是 20 ahead / 7 behind，事项页取自 integration。没有构建、没有跑测试，所以"红是否清零"这类读数没有，只有静态 grep 与 git 事实。计数口径：`git grep` 在 `src/`，按匹配次数，括号里是文件数。

## 0. 总判断

1. **八件事项页的阶段全是 12-06 清理线统一写的"等第二/第三阶段"，与代码不符**：节点种类、三种边、JOIN 并入 BRCH、SSA 降级这四件的主体 12-02、12-03 已经合进 integration（见第 3 节），事项页里的 `branches`、判据还停在 12-04 搁置时的样子。真正剩的是各件的**尾巴**，不是整件。
2. **远端 dm/ 枝：20 条未并入的，全部基于 12-02/12-03 的旧底（落后 2700–3700 笔，其余 12-05 起的三条落后 950–1300 笔）。** 整枝复用没有一条值得；能复用的是少数几笔提交与设计页。
3. 真正还没动的大件只有四个：**覆盖层草稿（草稿仍整张解码）、`Program`/`GraphId` 退场与环境表、语义层的"发布/比较并交换"、改图句柄接口删除**。

## 1. 八件加 jit-classb：事项页读数

| 事项 | stage（item.toml） | history 末条 | 与代码的关系 |
|---|---|---|---|
| core-ssa | 等第二阶段 | 12-06 清理线改阶段；之前 12-04 22:4x 搁置；12-04 21:50 `lane-ssa-residue` 在做多资源签名那笔 | 事项名是"cell 时代退场后的慢层红清零"。SSA 降级本身 12-02 已落（`ad626f3ce3`），`dm/core-ssa-2` 12-03 并入。剩：18 条尖侧存量红（history 12-03 07:40 列的 `var_param_jit`、`order_edges_regions.gir`、`new_values.sort_rebinding.graph` 等）与 cell 残留（第 3 节） |
| core-node-kinds | 等第二阶段 | 同上 | 节点集已是十种（见第 3 节）。事项页判据"全语料 cell 计数为 0"未达（TupleType 的 `cell_`） |
| core-edges | 等第二阶段 | 同上；12-02 的"未跑 5145 项"名单在 `D:\Temp\edges-capped-*.tsv` | 控制边已删、四组输入已落（`dm/core-edges` 12-02 并入 `3944ba0f72`）。判据"全树 grep 不到旧边表示"基本成立，尾巴见第 3 节 |
| core-brch-regions | 等第二阶段 | 12-04 07:16 "分支落后 >100 笔、定版前不改语义" | JOIN 已并入 BRCH（`d13a8236e9`，12-03）。无剩余主件 |
| core-split-arms | 等第二阶段 | 12-03 01:22 并入 core-transforms，本项不单独经手 | 空壳事项，随 core-transforms |
| core-editblocks | 等第三阶段 | 12-04 夜搁置；12-06 改阶段 | `dm/core-editblocks-2` 已并入（ahead 0）。view/edit 块可用（诊断 `EditNeedsEditBlock`、`EditBlockTypeNotAFunction`）。剩：公开句柄接口、`opt::optimize` 不动点（`opt.cml` 内已有 fixpoint 轮，需核判据）、~80 个用例迁移的余量（`graph_of` 仍被 5 个用例用） |
| core-no-publish | 等第三阶段 | 同上；`dm/core-no-publish`、`core-release` 已删（标签在） | **没做**。第 3 节计数 |
| core-transforms | 等第三阶段 | 12-05 00:2x 判 loop-cuts 已被 review 枝取代；12-04 夜搁置 | loop-cuts（FUNC 不带写掩码）已落（`WriteMask` 全树 1 处）。C++ 引擎 `src/stdlib/autodiff/` 仍在（311 KB），`transforms/` 库 1.85 MB，`jvp.cpp` 295 KB、`split.cpp` 229 KB，jvp 还没用 Camel 写 |
| core-jit-classb | 已分派 | 12-04 夜：`lane/core-jit-classb-rebase` 判删，因为那笔把 `jit:exec` 改成回放原图，与已裁定契约相反 | 主件 `79ad383de7`（原生循环）12-03 以 `7db192604d` 并入。事项应改"完成/验收"。剩余 4 笔见第 2 节 |

## 2. 远端 dm/ 枝（相对 gh/integration）

方法：`rev-list --left-right` 给 behind/ahead，`--no-merges` 给独有提交数，`merge-base --is-ancestor` 给是否并入，`merge-tree --write-tree` 试合并数冲突文件。diff 量级取自 merge-base 到枝尖。判一笔是否已在尖上不用 `git cherry`：这些枝多是重做后落尖，patch-id 对不上会报成独有；以尖上有同题提交、新增行逐字存在为准。

已并入（ahead 0，可直接删或留标签）：core-node-kinds、core-edges、core-brch-regions、core-ssa-2、core-editblocks-2、core-attempt-loop、core-each-concurrency、core-hot-opt、core-release、docs-ssa、review-tiles-postfreeze，以及 11-30 的一批（autodiff-a8、autodiff-silent、bench-smoke、refactor-*、等）。

未并入，逐条（behind / 独有提交 / 冲突文件 / 末笔日期 / diff 量级 / 判）：

- **dm/core-no-publish-2**：behind 3172 / 5 / 9 / 12-02 / 32 文件 +202 −519。内容："函数值就是它的图、提交返回新程序不发布"（`3f78d16c71`）、"pass 产出的程序一出手就被持有"（`9046bbc27f`）。**可复用，是语义层半边的现成答案**，重放而非合并。
- **dm/core-program-tables**：behind 2931 / 9 / 9 / 12-02 / 39 文件 +519 −609。含 `no-publish-2` 的三笔，另加稀疏程序表、原生内存图计数。**可复用**，与上一条同批重放。
- **dm/core-transforms**：behind 3010 / 56 / 41 / 12-02 / 128 文件 +8775 −6484。已被 `review-transforms-loop-cuts` 等分头取代大半；**当作取料库，不整枝合**。
- **dm/core-transforms-2**：behind 2881 / 4 / 18 / 12-03 / 63 文件。jvp 经事务取草稿、var 参数具名拒绝、split 闭包调用切法。这几笔都已在尖上（尖上有同题重做的提交，源码与用例逐字相同）。
- **dm/core-split-arms**：behind 3357 / 31 / 32。内容已在 core-transforms 线上。**过时，删**（留标签）。
- **dm/core-branch-library**：behind 3357 / 42 / 34 / 82 文件。并入 core-transforms 的取料枝。**过时**。
- **dm/core-edges-storage**（6 笔）、**-s3**（12 笔）、**-autodiff-cycle**（61 笔）：behind 2688–3164，冲突 54/42/46 个文件。内容是"退休控制边、同步/顺序边成输入表的组"与随之而来的位置、门、链修复；integration 上该机制已以另一种形态落地（`graph.h:322-332` 的 `withOff/syncOff/orderOff`，`draft_view.h:28`）。**过时**；但 `edges-s3` 与 `autodiff-cycle` 里是按提交写的缺陷修复（"一个闸门替它的语句交出值""fold screen 合并事实"），要逐笔判是否仍成立，**不要合**。
- **dm/core-editblocks**（第一代，13 笔，21 冲突）：被 `-2` 取代。**删**。
- **dm/core-one-repetition**（15 独有、43 冲突、261 文件 +2188 −2553）与 **dm/core-repetition-fixes**（3 独有、9 冲突、14 文件）：EACH 的"一套重复"与条件 EACH 修复（"带条件的 EACH 先测有无轮"、`std::cpp` 把 EACH 写成循环、`std::macro` 求值 EACH）。fixes 的 3 笔已在尖上；one-repetition 261 文件的面太大且落后，**取其设计，重做**。
- **dm/core-macro-transforms-2**：behind 2864 / 2 / 4 冲突。只剩两笔测试与一笔编译小修（"经参数算出的句柄写草稿"）。已在尖上。
- **dm/core-jit-classb**：behind 3430 / 4 / 12 冲突 / 28 文件 +660 −177。独有的 4 笔：`22c0695da4` #jit 函数启动时编译、`87ecdab77e` 机器码阶段作 profile span、`df32c076ea`+`7885823c8b` int→float 与 sqrt 成机器指令、`cac19807fd` 带帧码直接调无帧码。**`3abf79865b`（jit:exec 回放原图、删拒绝）与已裁定契约相反，丢弃**，其余已在尖上。
- **dm/core-ssa**：behind 3151 / 3 / 6 冲突。只有再生成覆盖表一类的提交。**过时，删**。
- **dm/core-ref-fields**（独有 0）、**core-ref-giveback**（独有 1，标"WIP, not for merge"）：**删**。
- **dm/access-atomic**：behind 5541 / 5 / 37 冲突 / 91 文件 +2309。atomic 块的锁、整次写、python 模块说明。11-30 的旧枝，属"块修饰符与 atomic"小项，不是核心层。**重做时参考**。
- **dm/import-transforms-refusals**：behind 3715 / 6 / 9 冲突 / 411 文件。主要是 `from autodiff` 改 `from vjp` 的批量迁移加库缺口修补。**取料**，迁移批量要重新机械生成。
- **verify/core-transforms-vjp**：behind 3715 / 1 / 403 文件。同上的机械迁移，**重新生成比合并快**。
- **dm/review-module-cache**：behind 948 / 1 / 1 冲突（仅 README）。已在尖上：设计页 `docs/design/module-cache/environment-table.cn.md`，是 `Program` 退场与环境表的施工依据。
- **dm/review-multi-resource**：behind 1284 / 1 / 4 冲突 / 4 文件 +39 −23。"参数的使用就是该参数与它命名的资源"。已在尖上。
- `dm/review-tools` 是本地枝，不在远端。

## 3. 今天在代码里做到哪一步（gh/integration）

**节点种类（做完）**。`GCNodeKind` 已是：Data、Port、Brch、Call、Bind、Func、Oper、Gate、Loop、Each（十种，加 Dead）。`FILL`、`ACCS`、`JOIN`（并入 BRCH）、`SYNC`、`DREF`、`CAST`、`COPY` 都已删，编号不复用（`src/kernel/graph/include/camel/graph/stored_kinds.h:27-90`）。`OpCode::FILL/ACCS/JOIN` 只剩 fvm 字节码的 21 处（`src/stdlib/std/fvm/bytecode.cpp:18,24`、`compile.cpp:398`），那是执行层的指令，不是图节点。DREF 成了建图器自己的标记。`GraphView` 的 `NodeKind` 也是十种（`src/kernel/graph/graph_view.h:148`）。

**节点种类的尾巴（没做完，量大）**：读者没有全迁到 `GraphView`。`scripts/node-kinds-baseline.json` 记着"按存储种类 switch"277 处（`graph.cpp` 48、`taskflow.cpp` 40、`pullback.cpp` 25、`onnx/exporter.cpp` 16、`resources.cpp` 14、`macro/eval.cpp` 14 等 28 个文件），另有按视图 switch 3 处。`GraphView` 全树 257 次（81 个文件）。全树 `switch (… kind` 213 处（115 个文件）。

**边（主体做完）**。控制边已删：草稿边只有 Data/Sync/Order（`draft.h`），冻结图输入表四组 norm/with/sync/order（`graph.h:322-332`），`ControlEdge` 全树 0 处，`draft_view.h:28` 写明 ctrlInputCount 不再是边。视图的边种类有 Data/Sync/Order/Wait 四种（`graph_view.h:166`）。
尾巴：`GCReturnKind::LastCtrlInput` 名字还在（`graph.h:115`）；`orderInputsOf/syncInputsOf/waitInputsOf` 全树 299 处（47 个文件），守护 `check-edge-kind-layer` 基线 147 处越界（`scripts/guards-baseline.json`）；`LinkType::` 77 处（12 个文件，建图器内部）；`graph.h:1021` 与 `stored_kinds.h:58,69`、`loop.h:13` 的注释还写"Ctrl inputs"。

**BRCH 与区域（做完）**。区域种类 Root/Arm/LoopCond/LoopBody/EachBody/EachCond/Inline（视图）与 `GCRegionKind` 另有 Block/Atomic/Dead（存储）。JOIN 并入已落（`d13a8236e9`）。

**SSA（主体做完，cell 有残留）**。SSA 降级 12-02 落。残留：`TupleType::cell_` 标志仍在（`tuple.cpp` 15 处，`tuple.h:107,178`），`isCell()/makeCell` 全树 50 处（23 个文件，含 `cml.cpp` 8、`builder_func.cpp` 5、`typevar.cpp` 4、`text.cpp` 3）；`std::cpp` 导出器还写 `rt::Cell<…>`（`cpp_types.cpp:480`、`function_emitter.cpp:353`、`standalone/fn.h:13`）；`var_param` 相关 56 处（27 个文件）。

**覆盖层草稿（没做）**。设计在 `docs/design/architecture/abstractions.cn.md` 第 2 节（"会话 = 基版本 + 覆盖层，不先整张解码"）。现状：`GraphDraft::decode` 整张解码（`draft.cpp:857`），调用点 `draft_inline.cpp:1207,1784`、`draft_session.cpp:1319`（经 `GraphTransaction::decode`）、`writings_extract.cpp:443`、`pullback.cpp:4589,4602,5134,5279`、`graph/read.cpp:1046`、`gir_canonical.cpp:492`、`tiles/placement.cpp:398`，共 12 处。`GraphDraft` 全树 801 次（kernel 619、stdlib 171、compile 11），`GraphTransaction` 389 次（72 个文件）。

**Program / GraphId 退场（没做）**。`Program` 类在 `src/kernel/include/camel/runtime/program.h`，全树 `\bProgram\b` 1349 次（268 个文件，含前置声明；按类型用法计 1136：kernel 443、stdlib 669）。`GraphId` 679 次（116 个文件：kernel 392、stdlib 226、compile 56、tools 5）。`Function` 仍是 `{Program*, GraphId, closure}`（`core/rtdata/func.h`）。语义层"当前运行程序"相关：`installRuntimeProgramIfCurrent`、`currentRuntimeProgram`、`retargetFunctions`、`adoptMissing`、`settleRuntimeGraphs` 共 35 处，调用点 `core/context/context.cpp:1177,1186`、`execute/camel_pass_applier.cpp:211`、`execute/pass.cpp:2503,2569`、`runtime/draft_session.cpp:1149,1657,1820`、`program.h:436`。`fold_clone_limit` 在 src 里没有出现（该用例在 test/，判据里的段错误要在构建机上复现才知道是否仍在）。

**改图句柄（部分）**。`view`/`edit` 块与类型检查诊断在位（`compile/src/gct/builder_expr.cpp:327`、`gir/builder_handles.cpp:19,205`）。但块仍被降成 `open`/`commit`/`graph_of`，这些算子仍注册在 `stdlib/graph/module.cpp:256-267`，`graph_of`/`graphs_of` 仍被 5 个用例用，`benchmarks/cc/paper-data/training-residual-chain-inproc.cml` 用 open/commit。

**变换**。见第 1 节。`jvp`/`vmap` 仍是 C++（`transforms/jvp.cpp`），不是 `reinterp<规则集>`。

**守护基线**（`scripts/guards-baseline.json`）：edge-kind-layer 147、operator-uri-literals 380、layer-includes 64、effect-facts 0、internal 文件 300 / 行 85000 上限。

## 4. 依赖与先后

- **core-ssa 已不挡别的**：节点种类、边、区域都已先后并入，不再等它。剩下的 SSA 尾巴（cell 标志、18 条红）可与任何不碰 `tuple.cpp`/`builder_func.cpp` 的活并行；只有"全语料 cell 计数为 0"的判据要它先做完，建议并入下一条。
- **必须先做**：
  1. 视图读者迁移（277 处 stored-kind switch、147 处边越界）要先于**流的核心**与**故障是值**落进内核，因为它们都要新增节点/区域种类或帧规则，若读者还在按存储种类 switch，每加一种就要改 277 处。两者抢文件：`graph.cpp`、`taskflow.cpp`、`exec_plan.cpp`、`resources.cpp`、`macro/eval.cpp`。
  2. 语义层半边（删"当前运行程序"、比较并交换、`retargetFunctions`）要先于环境表与 `GraphId` 退场；环境表设计页（`dm/review-module-cache`）先合。
  3. 覆盖层草稿要先于 `core-editblocks` 的句柄接口删除（块的发布路径要读覆盖层）；也先于规则引擎"两边写结构、工作表"那批（排期第 2 周），因为它们都读草稿。
- **可并行（不同区）**：区①内核图与存储：视图迁移 ∥ 覆盖层设计页；区②执行器：流的核心、故障是值（它们自己的车道）；区③前端：`review-multi-resource`、`builder_func.cpp` 的 cell 尾巴；区⑥变换：jvp 摘取、`core-transforms` 第 4/5 步（协调者车道，注意 `jvp.cpp`、`split*.cpp`）。
- **抢同一批文件的**：
  - **流的核心**：`exec_plan.cpp`、`taskflow.cpp`、`graph.h` 的区域种类与帧、`stored_kinds.h`。与视图迁移直接相撞。
  - **故障是值**：`exec/*`、`facts`、各后端的故障路径、`rules`。与视图迁移部分相撞，与 `pass.cpp` 的发布路径也相撞（`pass.cpp:2503-2569`）。
  - **编译前端按阶段重写**：`compile/src/gir/builder*.cpp`（`builder_control.cpp` 单文件超 4500 行）。与 core-editblocks 的块降级（`builder_expr.cpp`、`builder_handles.cpp`）与 SSA 尾巴（`builder_func.cpp`）相撞。**先做 core-editblocks 与 cell 尾巴，再重写**，排期第 3 周的次序本来就是如此。
  - **`libcamel` 拆分**：`Context`、`Program`、`execPlanOf`、`graphCaller` 上行依赖。与 Program 退场直接相撞；排期把拆分放第 2 周、Program 退场放第 3 周，**但语义层半边（删发布路径）应当先于拆分**，否则拆出的内核库要带着 `Context` 的"当前程序"一起走。

## 5. 建议顺序

规模按"小≈1–3 天一个代理、中≈一周一个代理、大≈两周或两个代理分区"。同时改代码要编译的至多 5 个。

**第 1 周（12-07–13）**
1. 旧枝摘取：已核，`core-repetition-fixes`、`core-macro-transforms-2`、`core-jit-classb`、`core-transforms-2`、`review-multi-resource` 要摘的都已在尖上，这一项没有活。
2. SSA 尾巴（中，1 代理）：`TupleType::cell_` 与 `isCell` 50 处、`rt::Cell` 导出器、18 条尖侧存量红（先对照真实 `std::jgir`）。理由：判据"cell 计数为 0"是三件事项共用的收口条件。
3. 视图读者迁移第一半（大，2 代理分区）：A 管 `kernel/runtime` 与 `exec`（`graph.cpp`、`resources.cpp`、`exec_plan.cpp`、`taskflow.cpp`），B 管 `stdlib` 的遍与导出（`pullback.cpp`、`onnx`、`macro/eval.cpp`、`opt/*`）。目标：`node-kinds-baseline` 与 `check-edge-kind-layer` 降到可当硬门槛。**这是流的核心开工前必须过的一关**，所以放最前。
4. 覆盖层草稿的施工规格（设计，我这边，0 编译代理）：把 `abstractions.cn.md` 第 2 节写成可施工页，列出 12 处 decode 调用点各自改法。
5. 事项页清账：core-node-kinds、core-edges、core-brch-regions、core-split-arms、core-jit-classb 改"完成/并入 core-transforms"，其余写明剩余尾巴。理由：`item.toml` 现在误导每个新接手的人。

**第 2 周（12-14–20）**
1. 语义层半边（中，1 代理）：重放 `core-no-publish-2` 与 `core-program-tables` 的 14 笔（各 9 个冲突文件），删 `installRuntimeProgramIfCurrent`、`currentRuntimeProgram`、`retargetFunctions`、比较并交换、合并。理由：它是 `libcamel` 拆分（也在本周）与环境表的前置，而且已有现成答案。
2. 视图读者迁移第二半 + 边尾巴（中，1 代理）：`LastCtrlInput` 更名、注释、`LinkType`、守护改硬门槛。
3. 覆盖层草稿施工（大，2 代理分区）：内核的覆盖层与索引补丁 ∥ 调用点逐个切换（12 处）。**只在流的核心的内核改动落地之后接**，否则两边抢 `draft*.cpp` 与 `graph.h`；若流的核心要先落，把本条挪到第 3 周头。
4. `core-transforms` 摘取（中，协调者车道配合）：`import-transforms-refusals` 取料、`jvp` 用 Camel 写之前先完成第 4 步。理由：这条在排期第 2 周里已是协调者的活，我这边只给取料清单。

**第 3 周（12-21–26）**
1. `Program` / `GraphId` 退场与环境表（大，2 代理分区）：a) 函数值直接持有图，`Function` 去掉 `Program*`/`GraphId`（kernel 392 处）；b) stdlib 与 compile 的 `GraphId` 迁走（226+56 处）。依据 `environment-table.cn.md`。要在 `libcamel` 拆分稳定后做。
2. `core-editblocks` 收尾（中，1 代理）：公开句柄接口删除、`graph_of` 5 个用例迁移、不动点判据。依赖覆盖层草稿已落。
3. 编译前端重写与它抢的区：**在上两条之后**；`builder*.cpp` 在重写前不要再有核心层改动落进来。
4. 分层守护改硬门槛（小）与内核整理瘦身（中，1 代理，每枝附 `code-size.mjs`）。

**不再做**：`dm/core-split-arms`、`core-branch-library`、`core-edges-*`（三条）、`core-editblocks`（第一代）、`core-ssa`、`core-ref-*`、`core-one-repetition`（取设计重做）、`verify/core-transforms-vjp`（重新机械生成）。

## 6. 没有读到、需要实测的

- 18 条 SSA 尾巴红与 `capacity.fold_clone_limit` 的段错误现在是否还在：要构建后才知道。
- `opt::optimize` 的"不动点并带参数"判据是否已满足：`opt.cml` 内有 fixpoint 轮（`src/stdlib/opt.cml:255,454,500`），但"带参数"没核。
- 约 80 个用例迁到块写法的余量：未数。
- `dm/core-edges-s3`、`core-edges-autodiff-cycle` 里的缺陷修复逐笔是否仍成立：未逐笔判。

