# 遍即函数与导出一条路（CC 重心）

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `pass-as-function`：遍即函数：3b 与第 4 步（驱动按词分派、删 Camel 遍的转接））

立项，当前阶段：开发。十二小时表第 6 格。camel_pass_reference.cpp 文件头的计划痕迹在删流水线那份时一并删掉。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `export-one-road`：导出一条路：遍只作用于拿到的函数；主案例反向导出）

立项，当前阶段：开发。十二小时表第 7 格。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `module-ref`：模块一级导出按 module::name 与命名导入取值（std::opt 取不到））

立项，当前阶段：开发。缺陷：两段式引用整条不通，三段的 std::cxx::cse 能通。设计原则写明流水线是 f->std::opt 这样的函数组合，按缺陷修，不改写法。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `editview-inline`：变参 inline(at, fn, args...) 与 sec2_log 示例显式拆可空）

立项，当前阶段：开发。exit 的 Node? 是有意的（void 函数没有出口）。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `jit-invoke`：jit::compile 接 invoke）

立项，当前阶段：合并。十二小时表第 4 格。

## 2026-11-30T14:18+08:00 协调者：第 4 步的接线还没做，⑤ 那句痕迹按判据停手

（原事项 `pass-as-function`：遍即函数：3b 与第 4 步（驱动按词分派、删 Camel 遍的转接））

`ReferenceCamelPass`（新）与 `CamelPass`（流水线那份）两份施加器都在、`applyCamelPassLexically` **零调用**、`pass.cpp:1019` 仍注册旧那份 ⇒ 文件头那句「流水线那份会在删掉注册的那一步一并删」**没删、没提交**。默认：`kinds-oper` 做完 238 后同一车道把接线做完（接上新施加器 + 删旧注册），再回来删这一句并附 grep 证明只剩一份。

## 2026-11-30T14:18+08:00 协调者：决策者定性为编译器缺陷，补解析不改写法

（原事项 `module-ref`：模块一级导出按 module::name 与命名导入取值（std::opt 取不到））

`std::print`/`std::nvm`/`std::macro`/`std::opt` 两段引用一律 `ImportNameNotExported`（`:4:13`），`std::cxx::cse` 三段正常；命名导入 `import { opt } from std` 后裸名也被拒。两条路径都要通、各一条用例；`hot.cml` 等解析落地后由决策者改成 `f->std::opt`。同一车道把 `pass.cpp:990` 的 `resolvePassWithModule` 定义移进 `camel::execute`（声明保留为唯一入口）。

## 2026-11-30T14:26+08:00 协调者：病因更正——不是两段式坏了，是遍声明不导出成实体

（原事项 `module-ref`：模块一级导出按 module::name 与命名导入取值（std::opt 取不到））

实测：`json::decode`/`graph::name`/`fs::read_text` 两段都通；`std::cxx::cse` 也通（它的声明带 `#op`）。不通的是**遍声明**：`builder.cpp:1042` 的注释（"A pass is a function the pipeline applies… nothing to export"）与 `builder_modules.cpp:1354`（导出表跳过 passDeclarations）明说不导出 ⇒ `std::opt`/`std::nvm`/`std::macro`/`std::print`/`tiles::compile`/`tiles::census`/`graph::probe_handle` 全报 `ImportNameNotExported`，DESIGN 13.2 那条链今天一处不成立。
**裁定：走 (a)**——按 238① 的精神让遍声明成为可调用函数值并导出（不改 `std.cml` 写法）；语义边界只到"成为值、可被调用（调用=把这个遍应用到当前图）"，若会改变"遍怎么被应用"则停手报协调者。
同路撞出的两条独立缺陷另记卡片：`onnx::export` 的 `KeywordAsIdentifier`（关键字做标识符）、`opt::fold` 的 `GenericFunctionAsValue`（泛型函数当值）。

## 2026-11-30T14:42+08:00 协调者：从 `module-ref` 里切出来的一张卡

（原事项 `module-pass-value`：模块遍成为值：tiles::compile / tiles::census / graph::probe_handle 可当函数值调用）

`lane-kinds-oper` 查清：`std::cxx::{inline,fold,algebra,saturate,cse,dce,order}` 这 7 个遍能当值能调，靠的是 `src/stdlib/std/builtin/executors/std_pass_call.cpp` 里的 `kPassCallUris` 与 `getStdProtocolOpsMap()`；而 `tiles::compile`/`tiles::census`/`graph::probe_handle` **连协议表都没有**（`git grep ProtocolOpsMap` 只有 `std/builtin/executors/*` 与 `std/builtin/modules/globals.cpp`）⇒ 让模块遍可调，要在 tiles / graph 各自模块的 C++ 里新开协议表入口，属别的车道的面。
本事项**不在** `module-ref` 那张卡的范围里（那张卡只做 `std::opt`/`std::nvm`/`std::macro` 三条 + 编译器侧条件化）。等 `module-ref` 落地、`std::opt` 那条链能写成 f->std::opt 之后再排。

## 2026-11-30T15:44+08:00 立项（`lane-block-hash` 的证据链，我裁 (C′)）

（原事项 `onnx-append-reverse`：append 转置对的 ONNX lowering（导出路径只有通用拒绝））

`lane/mrf-width-reduction` 的 `b791979844 onnx: carry a collecting loop's reverse into a model` 让一条既有断言 `export_collect_reverse_refused_by_name` **在枝上变红**（基线 `40486930f6` 无枝时它是绿的：基线 4 条红 `resnetbn_train_step_export`/`pass_export_equals_export_model`/`ort_core_slice`/`export_loop_for` 里没有它）。裁定：**整笔摘下**（`reset` 到 `40486930f6` 只留 `4f6df52321` autodiff 宽度那笔进车），这笔活移到本事项。

### 刻画（三条可复核证据，`lane-block-hash` 交）

1. 断言要的三句话（`':op/idx_arr'`、"needs a constant index"、"only supported for an array of shapes (an int array)"）**只存在于消失的父枝**：`git grep -n 'needs a constant index' 7a4d69f373` → `src/stdlib/onnx/lowering.cpp:952-960`，原文
   `"'{}': reading an element of '{}' needs a constant index; an index the model input decides is only supported for an array of shapes (an int array)"`。
2. **整合侧有意删掉了它**：`git log -S 'needs a constant index' 85f7d0de21..origin/integration -- src/stdlib/onnx/lowering.cpp` → 唯一一笔 **`cca8341166 onnx: an array element read at a position the model computes is one Gather`**；删后实现（枝尖 `lowering.cpp:945-982`）注释写着"`t[i]` on a tensor of the model is the same node whether `i` is a number of the export or a value the model computes"，只在"没有元素类型 / 位置不是整数标量"时拒绝（`:962-973`）。
3. **还差一步、两棵树都没有**：`git grep '":tangent/' <tree> -- src/stdlib/onnx/lowering.cpp` → 父枝只有 `:tangent/scatter_slice_arr`，枝尖多一个 `:tangent/zeros_arr`；**`:tangent/last_arr` / `:tangent/init_arr`（`append` 的转置对）在任何一棵树里都没有 lowering** ⇒ 本枝读数是能力表通用串
   `operator ':tangent/last_arr' has no ONNX lowering at opset 17 but receives a value that depends on the model input`。

### 要做

① 给 `:tangent/init_arr` / `:tangent/last_arr` 各写一条 ONNX lowering；
② **设计问题（归决策者，车道不自行裁）**：是否重写回"模型决定的位置不可读"的拒绝（即撤回 `cca8341166` 的一半）——那与"为让测试绿而改语义"直接冲突，必须先有设计裁定；
③ 断言一字不改、不加 `known_fail`。

## 2026-11-30T16:55+08:00 交接：lane-enter-shape 三笔已排车，② 待下一窗口

（原事项 `editview-inline`：变参 inline(at, fn, args...) 与 sec2_log 示例显式拆可空）

枝 `lane/graph-inline-args@7545c099dc`（3 笔：变参 `inline(at, fn, args…)` + 用例/计划 + 设计页与 `sec2_log` 收窄），`graph_inline` 5/5 绿，`status` 0，未推。**待做**：按 3.8 与设计页例 2，让 `edit` 块的值类型取块外期望（GIR 的 `expectedValueType_` 在 `return`/let 两档实测已拿到 `G!`），**同一笔**加"形参与出口必须与提交出来的图一致、效应只准加不准减（`G ⊇ 图`）"的核对与新诊断，再加三条期望档用例与一条错类型负例。已排除 ①（GCT 建的 `commit::<G>` 调用上显式类型实参被丢，`<>` 空列表为证；程序手写同一写法生效）。GCT 三档接线备份在 `D:\Temp\plumbing-{builder.h,builder.cpp,builder_expr.cpp,builder_func.cpp}.bak`。

## 2026-11-30T17:10+08:00 读数：换底"干净但错"的坑（`lane-block-hash` 实测）

（原事项 `export-one-road`：导出一条路：遍只作用于拿到的函数；主案例反向导出）

`lane/mrf-width-reduction` 换底时出现一次**没有冲突、没有未合并路径、产物树却是错的**：整合侧在 fork 之后新增的 89 个 `internal/work/**` 文件被静默丢掉，`diff --stat origin/integration..HEAD` 从 24 文件变成 115 文件，而区间里没有任何一笔触及那些路径。抓到它的是"`diff --stat` 只含自己文件"这条检查。处理：`reset --hard` 回原尖重做（原尖打 `tmp/pre-mrf-rebase` 标签），第二次产物树完整。⇒ **换底后必做两件事**：① `diff --stat origin/integration..HEAD` 只含自己的文件；② 区间里没有出现别人的路径。

## 2026-11-30T17:46+08:00 协调者：R2（builder_call 的两种口径）

（原事项 `pass-as-function`：遍即函数：3b 与第 4 步（驱动按词分派、删 Camel 遍的转接））

决策者每日审查 R2：uilder_call 里"**会不会调传入函数**"有**两种口径**，要合成一种（出处 `internal/plans/2026-11-30-daily-review.cn.md`，`fsh-dev b5343dac3c`；位置与改法在那一页）。本事项（pass-as-function）的枝进车时一并处理。

## 2026-11-30T18:02+08:00 协调者：阶段

（原事项 `native-decl-unloaded-badalloc`：导出被拒时应报 NativeDeclarationNotLoaded，实测 internal error: std::bad_alloc（operator new sz≈9.4e13））

立项，当前阶段：开发。

## 2026-11-30T18:05+08:00 协调者：立项（来源：`lane-kinds-oper` 的取证）

（原事项 `native-decl-unloaded-badalloc`：导出被拒时应报 NativeDeclarationNotLoaded，实测 internal error: std::bad_alloc（operator new sz≈9.4e13））

位置：`src/compile/src/gir/builder_modules.cpp:518` 与 `:526`（`declareNativeOperator` 的两道门：`execMgr().findWithoutImport(uri)` 与 `OperatorTable::find(uri)`）。门不过时**本该**报 `NativeDeclarationNotLoaded`，实测是：
```
camel: internal error: std::bad_alloc
```
（`operator new` 尺寸 ≈ 9.4e13，栈顶 `declareNativeOperator ← exportDeclarations ← declareModule`）——那条诊断在导出阶段**被反复重试**，把内存吃光。

取证时加了临时 DBG 读到 `entry=0 kernel=1`（`transforms:reinterp`、`graph:probe_handle` 都是），删 DBG 后未提交任何改动。

与 `kinds-oper` 的差别：那是"模块遍能不能当值取"（选定 A：给模块遍登记调用入口）；这是"取不到时诊断为什么会炸"——诊断路径独立，单独立卡。

## 2026-11-30T19:27+08:00 协调者：阶段

（原事项 `module-ref`：模块一级导出按 module::name 与命名导入取值（std::opt 取不到））

→ **完成**。分支已全部合入 integration（现算在尖上），读数在当日合并批与晋级里。

## 2026-11-30T19:55+08:00 决策者：合并

CC 稿的核心：遍是普通函数，模块遍是值，导出只有一条路，jit::compile 走 invoke。相关的诊断与示例也在这里收口。

由 `pass-as-function`、`export-one-road`、`module-pass-value`、`module-ref`、`editview-inline`、`onnx-append-reverse`、`native-decl-unloaded-badalloc`、`jit-invoke` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T19:34+08:00 协调者：裁定

`export-model-one-road` 压笔（21 → 1 笔 `ba672965ff`）后换底撞一处冲突 `test/plans/feat/modules/onnx.plan.toml`（上游 156 条目 / 我方 155，冲突仅 1 处）。**裁 (A)**：保留上游 `known_fail` 整块、只把 `known_fail_ends_when.prints` 的 pin 换成改名后的对应测试名；`timeout_ms` 取上游 300000、我方 120000 丢掉；`cpu_budget_ms = 75000` 一并去掉（我方那笔未引入）。**理由**：`known_fail_ends_when` 一旦匹配不到，跑测器报 `known failure changed its mind`，那是把一次改名伪装成一次修复；而"宿主 onnxruntime 缺 ConvTranspose/MaxUnpool 内核"这条红要宿主读数才能撤。**结果**：pin 旧名→新名 `onnx::export_model equiv: PASS` **未变**（被改的是程序里的请求调用，遍名不变），合并后 0 个冲突标记、155 条目。
另：压后那笔里带进的 `internal/reports/2026-11-29-export-model-one-road-symbols.cn.md` **已 `git rm` + `--amend` 剔除**（`internal/reports` 行数 0）。
## 2026-11-30T21:20+08:00 协调者：交接
opt::inline 抛 PassInternalError（"effect node 1 (':io/println') with neither a read of its value nor a place in its chain"）定位到只剩一个布尔，方法留档：

读段：draft_inline.cpp:2159-2245（入口与前置拒绝）、:2604-2665（	akeStatementPlace／两种 body／callHasChainPlace 开关）、:2694-2754（scanBodyChain／odyHasChain／spliceChainAnchor）、:2754-2806（odyTail 与 handChainPlaceTo／closeChainOver 头）、draft.h:335-372（PlaceHandover 两条注释与默认值那句）、ewrite.h:222-252（keepThroughValue 判据与其点名的错误串）、draft.cpp:1793（handChainPlaceTo 实现）、pass.cpp:1955（拒绝点）、draft_writes.cpp:336（判据一句话）。

待判布尔 = callHasChainPlace（draft_inline.cpp:2623-2625），**答案是假**。std::gir 原文证据（opt::fold opt::cse opt::dce std::gir std::nop）：main 块链是 N09(:io/println) -SYNC→ N0A(FUNC f)；被内联的 w 调用是 N0C(FILL)，只有 N0C→O01[EXIT]、N0A→N0C[WITH]、N0B→N0C[NORM]，**没有任何 SYNC／order 边** ⇒ :2744 那支整段跳过、无链锚；N0C 裸删后 N0A 随之被删，println 的 SYNC 用户消失，只剩 NORM 输入 ⇒ 命中 pass.cpp:1955。报错节点是 println 而不是被内联的调用，正是这条链子的形状。

两条已核的口径：ewrite.h:238-252 的注释**原文就点了这条错误串**并举 	est/cases/opt/effects/dce_effect_under_pure_arithmetic.cml 为实测形状；PlaceHandover::KeepsItsBlock 的注释原文是 "the body an inline splice moved in"，即我们这一种（handChainPlaceTo 两参走默认即是它）。基线：std::nvm 与 std::cxx::inline 两侧都 exit 0、各打一个空行 ⇒ 正确修法是"正常工作"，不是具名拒绝。

修法边界：只在 inline 里修；不许改 old/cse/dce 让调用保住链位（那会同时改掉 std::cxx 侧、两侧又不同），不许给调用节点硬造 SYNC 边（那是伪造"本来有链位"的前提）。
## 2026-11-30T23:05+08:00 协调者：
`opt::inline` 去掉 effect 的链位，定位到内核一层的两个事实
- `opt::inline` 在 `rc29_j.cml` 上抛 `PassInternalError`（`pass.cpp:1955`：`println` 既无值读者又无链位）。三轮补丁全被读数否掉：`(i)` 用 `inCallBlock` 的 `slotsBefore` 守卫只认内联体造出的节点、候选恒空；`(i′)` 改谓词仍空；`(i″)` 把收集提前到 `replaceAllValueUses` 之前、边还在时仍 **0 donors**。
- 探针（`-vv`，四个 `// <DraftInlineTrace>` 点，交回前已退）给出决定性的三行：`takeStatementPlace` 之前 `syncInputsOf(call)=[1]`（1 = `:io/println`）、`syncUsersOf(call)=[]`；**交位之后 `syncInputsOf(anchor)=[]`、`syncUsersOf(anchor)=[]`**；`eraseNode(call)` 前后 anchor 始终无边、`alive` 不变。
- ⇒ **`takeStatementPlace(call, gate)` 是空操作**：它的注释自己写明 "when the replacer is a statement of the block the call was written in"（`draft_inline.cpp:2610-2611`），而 `spliceChainAnchor` 造的是 `GATE`，`occupiesChainPlace` 又明确排除 `GCNodeKind::Gate`（`graph.cpp:2060`）。位置留在 call 上，call 被删，`println` 唯一的 sync 用户随之消失。
- 修法改到 **(b)**：`!bodyHasChain` 那一支用 `handChainPlaceTo(call, result.valueExit, PlaceHandover::KeepsItsBlock)`（`draft.h:344-357` 的枚举文档原话就是 "the body an inline splice moved in"）。落地后实测 `gate == value`（`spliceChainAnchor` 在这一支返回的就是 `result.valueExit`），交位后 `value.syncInputs == [println]`，两条复现都 exit 0。
- 判据（八项）：`rc29_j`/`rc29_j_round1_kept` 两条绿 → A（六行原样跑 `nvm`/`fvm`/不开优化三者逐字节且 `println` 恰好一次）→ B（内层两条效应语句 `a`/`b` 各一次，证明交出去的是整段链）→ 两条反控 → `feat/opt` 新增红 0 → `opt/effects` 整目录 + 单跑 `dce_effect_under_pure_arithmetic` → `-AsMerge`/`.lane`。

不内联"带声明标签的被调者"已过闸，但 C++ 侧没有同一条判据
- `lane/opt-inline-vjp-tag@7ff309c096`（`opt.cml:518-533` 的 `expandable` 加 `&& len(declaration_tags(c)) == 0`，11+/2−）+ 一条 `ast_hashes` 重录并进同一笔。
- 读数：`custom_rule` 三条流水线同输出；`two_cubes` 与 `onerule` 都回到 20.0（原 10.0）；`feat/opt` 530/530、`feat/modules/autodiff` 159/159；`-AsMerge` 4111/4104/1，唯一红是基线族，**新增红 0 有 A/B 证明**（同一新尖退回 `opt.cml` 重编，红集逐名相同）。
- C++ 侧查不到依据（照实记）：`std/cxx/opt/inline/engine.cpp:61-73` 只看小图/分支臂；`std/cxx/**` 全树 `declarationFacts|kGraphRefRule|isDeclaration` **0 命中**；`draft_inline.cpp` 五处拒绝里没有这条。C++ 在 `onerule` 上只是**碰巧**留住 `FUNC` 才答对。规范是设计原则 `:686`（内联保留来源 + 声明标签、读取遍告警）。已在装车与"按 686 完整修法"之间请决策者裁。

## 2026-11-30T22:20+08:00 块体足迹被读成"写一切"——语义缺陷，`D-1130-366` ② 定案走修复
**现象**（`lane-editview-a` 在给 `edit/view` 写"声明覆盖足迹"反控时撞到，`std::nvm`，EXIT=1）：
```cml
func ok(f: (x: int) => int uses var console) => int uses var console sync {
    let g = edit d = f { println('body ran') }
    …
}
```
```
error[SemanticDiag::UsesPromiseViolated]: '(f: ((x: int) => int uses var console)) => int uses var console' does not keep its resource promise: any ambient, any foreign, any handle, any object, any variable.
note: the body reaches past the promise from here on: this is the first use the signature does not name
```
⇒ **块体的足迹被读成"写一切"**，于是**任何 `uses` 子句都不是它的上界**；"声明覆盖足迹就通过"这个反控在当前实现下**写不出任何形态**。

**决策者的判读（`D-1130-366` ②，照此修，不用新裁定）**：块是**静态层面的构造**（块编成对块体闭包的一次调用）；对一个**已知闭包**的调用，**足迹就是这个闭包体的足迹**（这里是 `console` 加"草稿"这个**局部**资源；草稿不外泄就不进签名）。现在的病是 **lowering 把块体当成函数型形参传给通用算子**，承诺检查只看到"形参的实例化"= 任意。**修在 `gct` 块 lowering 与 `bodySignature` 的交界：块体闭包的足迹按它自己的语句算，带到调用处。**

**为什么在 CC 主线上**：**遍就是函数**——一个会打印或写文件的遍必须写 `uses`；现在只要遍里有 `edit/view` 块就过不了承诺检查 ⇒ "遍即函数"的例子写不出来。

**判据（两条）**：① 上面的最小复现 **`exit 0`**；② 反控：块体写了签名**没声明**的资源时，**仍报 `UsesPromiseViolated` 并点名那一个资源**（不是 `any …`）。

**排期**：`pass-as-function` 流内**保格顺序在优化器三笔之后、`prl` 之前**；新枝 `lane/pass-as-function-block-footprint`（按新命名规矩，以事项编号开头）。

**顺带记两条被撤回的结论（防再犯）**：① "`inline` 把被内联函数整条足迹搬进图、比书面声明宽"**已撤回**——反证：`node 9 of graph 'inc' … in a graph whose type declares nothing … (write fs)`，多出来的就是 `fs` 本身，因为**被发布图类型 = head 函数自己的类型**（不是 head 形参上写的 clause）。② 更早一次短名探针的 `exit 1` 来自 **`SyntaxDiag`**（`match` 分支之间多写了一个逗号），**那次读数无效**。

## 2026-12-01T00:40+08:00 报告更正（决策者 `D-1201-001` ①）："遍即函数第 4 步"**未达**，且已降为可停格、不追
我 24:00 报告里把格 6 判成"已达"是错的：`07a43495f7` 是**"覆盖面样本改为公开代码移植"的文档合并**，**不是 step4**；`origin/integration` 上 `pass-as-function` 只有 **3b（`ef32a7981e`）**。
⇒ 格 6 第 4 步判**未达**；按 `2026-12-01-00-to-12.cn.md` 它已降到**可停的一格**，**不追**。已通知该车道冻结，不接后续。
**它交回中仍有用的一条现场**（留给以后接这一步的人当起点）：`applyPassesDetailed` 的读者**是 8 个不是 5 个**——除 `kernel/execute/pass.cpp`、`pass/base.h`、`pass/snapshot.h`、`pass/warnings.h`、`src/stdlib/test/include/camel/passes/test/commit_checks.h` 之外，还有**三个驱动器本身**：`src/tools/camel-cli/main.cpp`、`src/tools/camel-cli/timeit.cpp`、`src/tools/debugger/src/run.cpp`。删适配器时这三个入口要么一并接到同一入口，要么停下报。

## 2026-12-01T01:55+08:00 块体足迹：决策者批 (B)（`D-1201-010`），并给了两条要记的定性
**病根（`lane-editview-a` 实测）**：块 lowering（`gct/builder_expr.cpp:365-380`）把 edit 块写成 **`attempt(closure)()`**；`attempt` 是**函数变换**（`builder_call.cpp:2619`），`attemptFunctionValue`（`builder_operators.cpp:1223`）**另造一张图** `() => G!`，图体是标记调用 `:attempt(f, args…)`。⇒ 包住块的那个值是**新闭包**，它的体里那句是"对函数型普通操作数的调用"，`readFunctionOperandReach`（`builder_resources.cpp:517-530`）对非 `with` 绑定只在 `pure` 时 `Placed`、否则 `CannotPlace` ⇒ 那座图足迹 `nullopt`、签名恒 `Generic` ⇒ 外层读到 `readUnknownValue` = 五个 `any`。**不是块体语句没足迹，是块体被包进 `attempt` 造的 wrapper 图，那张图自己读不出足迹。**
**教训（决策者点名记下）**：**"签名必须由量体得来。"** 车道试过在 `attemptFunctionValue` 里把被捕获闭包的足迹**直接写进 wrapper 签名**，读数把报错对象从外层变成 wrapper 自己（`'() => G! uses var console' does not keep its resource promise: any ambient, …`），因为 `checkInferredResources` 拿签名与**量出来的体**比。那一笔已撤回。
**决策者批的修法 = (B)**：`readFunctionOperandReach` 的非 `with` 分支加"**已知闭包 ⇒ 量它的体、合并足迹**"（`ambient`/`anyOf`/`external`/`spelling` 一起并）。**定性**："**对已知闭包的调用，足迹按闭包体量**"是**一条通用规则**，不是为块开的特例；**零参数闭包只是这一轮的实现范围收窄**——**提交正文必须写明这是范围收窄，不是"规则只对零参成立"**。
**截稿后要补的两件**：
1. **带函数型形参的闭包**：体里**经形参**的调用要按**调用处实参的实例化**来量（这一轮按保守处理，不放开）。
2. **(A) 设计一致性**：设计写的是"**块被编成对块体闭包的一次调用**"，现在**多包了一层 `attempt` 值变换**；把 `attempt` 从**值变换**改成**调用节点上的故障边界标记**。**截稿后单独立项，先列 `attempt` 的全部使用处。**

## 2026-12-01T02:35+08:00 (B) 交回：`lane/pass-as-function-block-footprint@5aa7983200`（两笔，未推）
```
56e66be3f5  gir: a call of a closure the program writes reaches what its body reaches
5aa7983200  parse: record the two .cml rows the block-footprint cases add
diff --stat origin/integration...HEAD: 7 files, +171
  builder.h +17 / builder_operators.cpp +11 / builder_resources.cpp +66
  block_footprint_ok.cml / block_footprint_exceeds.cml / ast_hashes.txt +2 / block_footprint.plan.toml +30
```
**判据 1**：`[PASS] block_footprint.keeps_its_promise`（`expect_exit = 0`），stdout `body ran` / `answer = 3`。
**判据 2**：`error[SemanticDiag::UsesPromiseViolated]: … does not keep its resource promise: fs.`——**点名 `fs` 一个资源**（不是五个 `any`），`[PASS] block_footprint.names_the_one_resource`。
**读数**：本件计划 `2/2`；`probe/editview` `25/26`（唯一红 `editview.sec2_log` 基线红）；`feat/opt` `530/530`；`--changed`（9 计划）`2548/2549`，唯一红 `transpose_loop_escape.two_values_of_two_kinds.nvm`（基线红），**新增红 0**。中间那一次 `frontend.ast_record_changed` 用"只把两条新用例录进 AST 表"消掉（`+ a27b4ab99ff185be`、`+ 18e9628aa445f181`，2 加 0 删）。
**实现（三处，同一条规则、非块特例）**：`attemptFunctionValue` 记下被包的闭包（`faultIsolationBodies_`）⇒ `footprintOf` **从闭包体量**该图；`reachOfCall` 与 `readFunctionOperandReach` 的非 `with` 分支在"**clause 缺失 + body 在手上 + 零参**"时量体并 `mergeKnownClosureReach`（只并 `ambient`/`anyOf`/`allocates`/`external`/`spelling`，**不落位** `params`/`captures`）。
**三条定性**都在提交正文与注释里（"零参是范围收窄、不是规则只对零参成立"原句照写；"签名必须由量体得来"+ 写反的读数教训；`attempt` 未被改动）。

## 2026-12-01T03:10+08:00 抽查 `ab089c1fff`（块足迹）：通用规则认可，`faultIsolationBodies_` 记架构缺陷
**认可的规则**：**"调用一个已知闭包所达，就是闭包体所达"** —— 足迹在调用处看到被调者是已知函数值时，跟过去看它的体，这条是通用的（不认"这是 `attempt(f)`"）。
**记进架构缺陷的**：`faultIsolationBodies_` 是**只为 `attempt(f)` 一种构造开的旁表**（根因写在代码注释里）——**足迹遍历不能顺着捕获口回到它握着的已知函数值**。正确形状与原则同一条（"握着什么，类型就提到什么"）：**捕获口上是已知函数值时，遍历照常跟过去**；做好后**删掉 `faultIsolationBodies_`**（一张只为一种构造存在的旁表就是第二份内容）。
**同条下挂的另一半**：**带形参的闭包按调用处实参读足迹**（调用处的实参才是"这一刻握着什么"，不是声明里的形参）。
**时序**：**截稿前不动代码**；截稿后排进收敛（与 `D-1201-034` 的"块尾提交该在有类型的那一层降级"同一批）。
## 2026-12-01T02:30+08:00 第 4 步的一笔 + **一次更正：`opstats=1` 不是行为变化**

**交回**：`lane/pass-as-function-step4@d373fbc7ff`（1 笔）。`opstats` 这个名字原先由**驱动自己按文本猜**（手工切词、比对 `=` 前是否 `opstats`、**凡是 `false` 以外的词都算"开"**），现在改成**问声明**：规范文本交给规范读取器、参数绑到声明预见的那一个、由**声明类型**决定文本怎么变值（设计原则 9.3）。
**读数**：换底 `c28417c760`、干净树 `-AsMerge` ⇒ `total 4946 / pass 4921 / fail 5 / skip 19`；5 红逐名 = 4 条 `benchmarks.rq3.refusal_*`（转正车在收）+ 基线 `transpose_loop_escape…nvm` ⇒ **新增红 0**。`.lane` 1128 B、`mode=merge`、`dirty=0`。两条 `opstats=true` 用例（`op_stats.table.fvm`、`op_stats.off_by_default.fvm`）仍绿。

**更正（重要）**：我上一版记录写成"`opstats=1` 由可接受收紧为拒绝"——**错的**。车道用两棵树证明：**改动前 `opstats=1` 就已经被拒**（拒绝发生在派发 `bindArgs` 那段，它本来就不认 `1`）；被改掉的那个"猜"只是**抢先翻开内核计时标志位**，紧接着同一句拒绝结束运行 ⇒ **命令行输出、退出码、诊断一字不变**。所以这一笔的性质是"**去掉一处第二读者**"，不是"改变命令行接受面"。教训：**"某处代码改了"不等于"外面看到的行为改了"——要判行为，得在改动前后的两棵树上各跑一遍**；我这次是先信了文字的措辞。

**钉子**：新增 `error.wrong_type_read_before_the_pass_builds`（同一计划文件、复用现成用例程序、未新增 `.cml`：错的是命令行不是程序），钉 `SemanticDiag::ParamArgumentWrongType` + 那句原文 + `expect_output_not_contains = ["camel-ran-marker"]`（证明**没跑到执行**）。按该文件惯例标 `tier="slow"` ⇒ **不进快层闸**，只在 `--tier all` 跑（两侧各 62/62）。**这条"不进闸"要记住**，别以为闸看着它。

**待办（冻结前不做）**：`groupPassWords`（`pass_spec.cpp`）仍按"`=` 前是裸名就是参数"的**语法**分组；要按声明分派，得把分组挪到有 ctx 的地方（`config.cpp` 现在在 ctx 之前就分好了）。⇒ 第 4 步本身仍以这处为未达，本笔只交"最后一处驱动自己猜参数值"。
## 2026-12-01T03:50:00+08:00 `pass-as-function-tangent-arr`：两条红都是**本枝带出的**，根在类型面

**对照（事实）**：当尖 `893be6a1a0` 干净树跑 `-Plan test/plans/feat/modules/onnx.plan.toml -Tier fast -Jobs 4` ⇒ `[SUMMARY] total 123 / pass 123 / fail 0`，`export_tangent_last_arr`、`export_collect_reverse_refused_by_name` 双双 `[PASS]`；本枝同计划两红 ⇒ **不是尖上既存漏网**。
**根因**：`exporter.cpp` **两侧**对 `last_arr`/`init_arr` 的引用数都是 `0`（"新实现 + 旧调用面"不成立）；真报错是 **`IOError: TypeCode not registered!`**（`export_tangent_last_arr.cml:26:1` 导出入口处）⇒ **本枝重写导出器时把尖上已有的类型登记面弄丢了**，指向本枝 `value.h(+6)`/`emitter.cpp(+13)`。
**裁**：算**解冲突收尾**，允许把 `TypeCode` 登记面恢复成尖上语义——只补缺失登记，**不许新登记类型、不许改导出语义**。目标"本枝不引入回归"，不是让本枝新能力成立。
**红二**（第 5 笔期望 vs 第 4 笔实现）：`emitter.cpp:212` 的 `if (facts.dtype.has_value() && *facts.dtype == type::TypeCode::Array) throw ExportError(…)` 实测未触发（`collect_reverse value=9.0` 照常导出）。先只诊断（条件错 / 路径不到 / 第 4 笔漏层），改法由协调者批；若第 4 笔撑不起该诊断 ⇒ **前 4 笔单独落、第 5 笔退回整理**。两条红很可能是同一根（类型面）。
## 2026-12-01T05:45:00+08:00 	angent-arr 车落地（d8c5937de），带出两条新红
**落地读数**（合并位在当尖上补读）：-Plan test/plans/feat/modules/onnx.plan.toml -Backends nvm,fvm,jit,prl ⇒ 123/123/0、[FAIL] 空。
**两条新红**（另一次四层验收读数）：opt 920/918/2——egions.survive_commit_body、egions.owner_refused；两条都断言 ` REGIONS count=5 in_inner=2 in_outer=1 `，实际 ` count=7 in_inner=2 in_outer=2 ` ⇒ **in_outer 1→2**，其余 refused 计数一个没变。基线取 102/103/104 的 durations.tsv（那两条三次都 pass）；**promotion-105-reds.tsv 不存在**（105 未跑），先前"105 已跑"是协调者的错，已更正。
**因果**：真·装车前尖是 **fdd27b2c4**（d8c5937de 的唯一父）；61d762e908 **已含**该车（merge-base --is-ancestor rc=0），不能用来判因果。
**处置**：lane-kinds-oper 并行出机制与候选补丁 lane/pass-as-function-region-count；两小时修不好就 evert -m 1；**不许改 in_outer=1 那条断言**。

## 2026-12-01T05:35:00+08:00 opt/regions 两条红：引进那一笔找到、收窄补丁落地（29224653ce）
**引进那一笔 = 382cf02afa**（4f43e1a02c 的孪生体，内容相同；尖上带的是它）：尖往回 50 笔 9370035045 上 opt/regions **6/6 PASS**（sha256 63ac9dc4512f），当尖 **4/6**（sha256 4ab0edca0426）；这 50 笔里动 src/kernel/runtime/ 的只有它。
**一行定位**：src/kernel/runtime/draft_regions.cpp:126 的 setNodeRegion(ensureDraftNode(port), id) 把"端口清单里列的**每一个**节点"移进区域；	est::regions 交给外层 Block 的端口是**普通取值节点**（	est/passes/test/regions.cpp:593 明确排除 GCNodeKind::Port）⇒ 取值节点被算成 outer，in_outer 1→2（count 不变、拒绝计数不变：所有拒绝规则判的是**表的形状**，没有一条数成员个数）。
**收窄补丁**：lane/pass-as-function-region-count @ 29224653ce（基 29341ecca，1 笔，21 +/6 −，只动 draft_regions.cpp）——循环里先读 kind（draft 里没有该节点时读 aseGraph()->node(port)->kind），**kind != GCNodeKind::Port 就 continue**。读数：egions 6/6、onnx 123/123（两条点名均 PASS）、eat/opt 920/920、smoke 3/3、eat/runtime 37/37、[FAIL] 全空；提交后干净尖再跑 egions 6/6（sha256 200faf520815）。
**没有走 evert** 的理由：车的能力（ONNX 123/123）也要保住，收窄能同时保住两边；**若收窄让 ONNX 那条红回来，那时才 revert 把 382cf02afa 带进尖的那次合并**。
**选单缺口（元层，已报决策者）**：	est/plan-selection.json:408-409（src/kernel/core/ + src/kernel/runtime/）与 :418-419（src/kernel/ + src/stdlib/std/builtin/）的计划清单**都不含 eat/opt** ⇒ 改运行时永远选不到断言区域归属的 opt/regions。

## 2026-12-01T07:0x+08:00 更正：块体足迹那一枝**已作为 `68cabb58f4` 落尖**，不是"仍在队列外"
查证（`lane-enter-shape` 在当尖 `36f95c63bf` 上做）：
- `lane/pass-as-function-block-footprint` 枝已不存在，`5aa7983200` 是 dangling；**但内容已在尖上**：`git merge-base --is-ancestor 68cabb58f4 origin/integration` ⇒ **rc=0**，而 `68cabb58f4 gira: a call of a closure the program writes reaches what its body reaches` 的 stat 就是那 6 文件 `+169`（`builder.h +19`、`builder_operators.cpp +11`、`builder_resources.cpp +69`、两个 `block_footprint_*.cml`、`block_footprint.plan.toml +30`），两行 `ast_hashes` 也在（`:4654/:4655`）；
- 两个用例与计划在尖上与旧笔**逐字相同**（`git diff` 空）；尖上 `builder.h` 之后又被 ≥6 笔改过 ⇒ **换底那笔是回退**。
- 读数：`test/plans/probe/block_footprint.plan.toml -Tier all -Backends nvm,fvm,jit,prl` ⇒ **2/2**（`keeps_its_promise` 与 `names_the_one_resource`），`tip 36f95c63bf`。
⇒ **这一件没有待做项**，之前记的"仍在队列外"作废。

## 2026-12-01T07:3x 结项：这条已交付，内容由 `tmp-tangent-rebased` 进尖

`lane/pass-as-function-tangent-arr @ eac094028c`（8 笔）逐条判过：`git cherry origin/integration eac094028c` **八笔全 `-`**（patch 等价已在尖上）；当尖有 `5b1b22561a Merge tmp-tangent-rebased into integration`，`tmp-tangent-rebased` 已在 `git branch --merged origin/integration` 里。

整理过一次（8 笔 → 2 笔 `f3e29cd69b` + `c48e3f6aaf`，**树与原尖逐字节相同** `35674c3af649…`），但 `git merge-tree --write-tree origin/integration c48e3f6aaf` 只剩两处冲突、**零净增**，其中 `src/kernel/runtime/draft_regions.cpp` 是**倒退**（当尖更晚把 `setRegionPorts` 收窄成"只搬 `Port` 节点"，这枝是更早的无条件版本）⇒ **不合并、不跑 `-AsMerge`**（跑了只会得到一份会被当成"可进队列"的假读数）。

**处置**：`archive/lane-pass-as-function-tangent-arr @ eac094028c` 归档，枝删、工作树移除。**这不是"没人经手"，是"已经做完"**——插件按"pass-as-function 没人经手"报警的口径要改。若论文仍要引这条线，价值只在历史里（含 `b791979844` 那段），要的是归档标记而不是重新压。

## 2026-12-01T08:5x 补一条登记：`lane/pass-as-function-jit-with-arguments`

`internal/work/misc/history.md:193` 的清理记录写着这条枝**已经删过**，但它现在**存在、未合、领先尖 1 笔**（尖 `423da01975`，工作树 `D:/Projects/Camel-wt/resource-eq` 占着）。判定取 **(a) 同名重建、未登记**：那一代已随 `D-1201-022 ③`（with 实参作为 `jit:exec` 的 with 输入）落地并删过，`cc-eval-readings/history.md:372` 记着这条枝对应的事项就是本事项 ⇒ 现在是**同一件事的第二轮**，缺的是这一轮的登记。**已补进本事项 `item.toml` 的 `branches`。** 若装它时 `git cherry origin/integration 423da01975` 全 `-`（即重建了一条 patch 等价的枝），按 (b) 处理：归档、删枝，不动记录。

## 2026-12-01 收口核（协调者摘要，读数取自当尖 `c91bf82dec`）

本事项**三条核心判据全达**，但整张事项不关——它还挂着 `export-one-road`、`module-pass-value` 等判据（那几条本轮未核，`export-one-road` 正在按"改输入再报处理不了"的形状退回重做）。

- **`3b 进 integration`：成立**。`ef32a7981e`（`Merge lane/pass-as-function-3b into integration`，11-30 17:00）是尖的祖先（`merge-base --is-ancestor` rc=0），**6 文件 +239/−99**。
- **`inline` 一族：成立**。`-Plan test/plans/feat/modules/graph_function.plan.toml -Tier all` ⇒ `inline_args / inline_args_arities / inline_args_type_refused / inline_edge_type_refused / inline_edge_type_kept` 全 `[PASS]`，`[SUMMARY] total: 8, pass: 8, fail: 0`。**8 不是 9**：队列里的 `136dc44c2c`（新增负例 `inline_arity_refused`）合入后应成 `9/9`——**待生效，不是缺口**。
- **`feat/runtime` 函数值相关：成立**。`fastvm_invoke.twice` 与 `timed.{fvm,jit,nvm,prl}` 全 PASS，`total: 38, pass: 38, fail: 0`；其中 `ran as written … 3 (nvm)` 是 `lane/backend-copy-record` 已进尖的实证。
- **第 4 步"已判未达、降为可停格、不追"未被重开：成立**。尖上只有一次有界冲刺 `d8744dd4ea`（02:04）带一笔 `7c720c5c42`（4 文件 +40/−23，`std::profile opstats` 改问声明），而 `history.md` 02:30 那条明写"第 4 步本身仍以 `groupPassWords`（`pass_spec.cpp`）为未达"；`ReferenceCamelPass` / `applyCamelPassLexically` 均 0 命中，散落的旧转接不在，也没有对应 `known_fail`。
- **附：施加器只剩一份**。`CamelPassApplier`（`camel_pass_applier.cpp:55`，经 `makeCamelPassApplier` 造）是唯一实现；`pass.cpp` 的 `registerCamelPass` 是注册面。

## 2026-12-01 `export-one-road` 整条归档（协调者摘要）

- 按决策者 `D-1201-072 ②`（pass 能翻译的程序不许为了让这条测试变绿而移出覆盖面；只有 pass 确实拒绝的才移出），车道先回退了枝上对 **20 个 `.cml`** 的改写（保留 `PROGRAMS` 26 条、`known_fail` 留着指向 ORT），判据回来是 **`total: 158, pass: 125, fail: 31, known failures: 2`**，`known failure changed its mind` 没有消失。
- **原因（否决点）**：那 20 个 `.cml` 的改写与同枝里为它们写的约 30 条计划条目、以及 `pass_export.py` 的断言是同一件事；只退文件、条目仍按新形状断言 ⇒ 31 条红。**「只退一半」在物理上不存在。**
- **A 类证据不成立**：所谓 20 个程序 pass 真拒绝，是枝先把它们改成 `main` 里 `onnx:save` / `:io/println`（副作用进 `main`）之后必然被拒；A 类的定义是 pass 本身翻不了，不是我们把它改成翻不了。表留档，标签改为「在改写之后 pass 拒绝它们」。
- **真实的两件事（留档）**：① 尖上 `known_fail` 指向的 `ConvTranspose` / `MaxUnpool` 缺核是真实外部限制，标记活着（`[stderr] NOT_IMPLEMENTED : Could not find an implementation for ConvTranspose`）；② 本枝的一条路迁移没有做成，冻结夜不写它的进展。
- **裁决**：`lane/export-model-one-road @ 14cc423cfd8d` 与 `lane/export-model-one-road-programs-evidence @ e26ddb42d481` 都打存档标签、都不装、枝先不删；重做方向进 backlog（逐程序先用尖的形状实测能否导出，不许先改文件再报结果）。
- 连带：`lane/export-model-one-road-perf-mark` 撤（存档标签、枝已删）——`PROGRAMS` 不收窄 ⇒ perf 层那个标记永远活着，删它就是假绿。

## 2026-12-01 `module-pass-value` 盘点（只读，`task-644`）

`module-pass-value` 的三条判据只有①还站着，且**不存在"给 tiles / graph 写协议表"这项活**：
- ① 机制成立：`graph::probe_handle` 取值 `rc=0`、调用跑完自测序列并以**文档写明的** abort 收尾（`graph.cml:609-612`「the abort the region guard raises」，不是缺陷）；`tiles::census` 在宿主树因缺 `import { is_function } from types` 被 `WhenPredicateNotImported` 拒、当流水线词 `rc=0`（尖上那行 import 已由 `36ed88c471` 补上）⇒ **只差一条重建树上的用例认证**；`tiles::compile` **按规则不可能当值**（`PassDeclarationStatesResources`：它声明 `uses var driver, external`，而值只能走**纯**的通用调用入口）。
- ② **作废**：module-ref 落地后没有"每模块协议表"——通用入口答所有 `registerModulePass` 内核（`std_pass_call.cpp:55-59`、`builder_modules.cpp:1395-1397` 自述）。这条写在 14:42，比 module-ref 落地早六小时。
- ③ **与设计页冲突**：`docs/design-principles.cn.md §9.3` 的合成链里写着 `->tiles::compile`，而它声明了资源 ⇒ 按今天的规则永远不能当值。**这是设计 vs 实现的矛盾，不是车道的活**；原则优先，冲突记为缺陷，另有决策者一行裁定（字面要求 vs 举例）。
- 顺带缺陷候选（不现在动）：`WhenPredicateNotImported` 把声明位置报成**驱动文件**的不存在行（`--> /tmp/…cml:74:58`，而文件只有 10 行），诊断丢了模块文件名。

## 2026-12-01T11:50:00+08:00 决策者 `D-1201-076 ②③`：census 交回程序（现在做）；`PassDeclarationStatesResources` 改规则（冻结后）

**② `tiles::census` 返回 `nullptr` —— 批 (a)，现在做。** 决策者口径："**报告型的遍应当把程序原样交回**（与 `std::gir` 打印后交回同一条，也是论文'翻译阶段交回原图'那句）"。⇒ `src/stdlib/tiles/src/census.cpp:89-92` 由 `return nullptr;` 改为 `return program;`（照 `src/stdlib/graph/probe.cpp:43-48`），并改 `tiles.cml` 里 census "consumes it" 那句描述。**读数不变即收**。卡片 `task-648`，车道 `lane-kinds-oper`。

**③ `PassDeclarationStatesResources`（`0x000223`）—— 改规则，冻结后做。** 决策者判断："**它是实现限制，不是设计**：通用遍调用入口被声明成 `pure`、无资源，于是声明了资源的遍没法当值；按'遍即函数'，当值时值的类型应当带上遍声明的资源。所以改的是**规则**（入口按遍的声明带上 `uses`），不是原则 `:675` 的例子。"
- ⇒ `module-pass-value` 第 ③ 条**保留**为**冻结后判据**，**不摘**。
- ⇒ **论文不写"任何遍都能当值"这类全称句**。

## 2026-12-01T19:55:00+08:00 协调者：`census` 那一格**冻结前合入**了，而且是新工具的第一个真用户

**落尖**：`bc8327cf81edf914eb3aff95ff7184ce01c250bc`（`merged 1`：`lane/pass-as-function-census-value e2a4a03b9716`，按 `0088fc3af0` 起；`builds 1` 22.8 s；`reading 13 plan(s), 0 red, 0 new against 2026-12-01-promotion-106-reds.tsv`；批内 `1399 case(s) read, 0 red`）。

**为什么算"冻结后第一辆"提前落地**：它昨天起不来，是因为 `merge-batch` 的宿主生成步写死 `-NoBuild`、又跑在构建之前（`src/stdlib/tiles.cml` + `tiles/src/census.cpp` 比宿主 `out/latest` 新 ⇒ `-NoBuild refused` ⇒ 整批中止）。今天 `scripts/merge-batch.mjs` 改成"**按这批是否改了构建输入**决定带不带 `-NoBuild`"之后，同一辆车走标准批即可：
```
merge-batch: regenerate on the host (…); the batch changes 2 path(s) the build reads (src/stdlib/tiles.cml, src/…
merge-batch: regenerate on the host took 23.5 s (exit 0)
```
没有 `-NoBuild`、没有 `with the install this tree was built for`；`camel-built/bc8327cf81…` 与 `camel-read/bc8327cf81….lane` **两个记录都在**。

**这辆车的内容**：`tiles::census` 把程序原样交回（`src/stdlib/tiles/src/census.cpp:91` `return nullptr` → `return program`），使"报告型遍"能当值用；`docs/stdlib-reference.md`、`src/stdlib/tiles.cml`、`test/cases/.../take_tiles_census.cml`（带 `ast_hashes.txt` 行）、两份计划、`ast_hashes.txt` 一并跟。

**判据（决策者 `D-1201-076 ②`）**：`-AsMerge` 对 `020f5a2b5f` ⇒ `total 2060 / pass 1391 / fail 0`、`ast hashes 5036 / 0 stale`、四个静态检查 0；合后在尖上 `13 plan(s) 0 red 0 new`。**论文口径不变**：不能写"任何遍都能当值"（`PassDeclarationStatesResources` 仍是实现限制，规则改动冻结后做）。

## 2026-12-01 夜：读了五问，发现"没人经手"其实是"没人在做、但活很清楚"

只读盒（`status` 0 行、未建枝）；成品页 `D:\Temp\pass-as-function-ready.md`。

1. **判据今天全绿**：`item.toml:6` 的三条——`3b 进 integration`（`merge-base --is-ancestor ef32a7981e` rc 0）、"施加器只剩一份"（`CamelPassApplier` 唯一实现 `camel_pass_applier.cpp:55`）、四份计划 `pass_call 5/3/0`、`pass_as_value 15/15/0`、`graph_pass_function 5/5/0`、`pass_function 2/2/0`。第 4 步仍"已判未达"（`pass_spec.cpp:192 groupPassWords`），属 **已裁定的可停格**（`D-1201-001 ①`），不是缺口。
2. **枝的账**：`lane/pass-as-function-r2` **已被取代**（其补丁与 `lane/builder-call-comment` 上的 `474cf87318` **逐字节相同**）⇒ 存档后删、腾一格闸位。真正的活是 `lane/pass-entry-from-tip @ 2b692b0187`（1 ahead / 62 behind、独一份、自带用例）。
3. **病灶**：解析层通、类型层通（`applyPassToFunctionValue`，`pass_call_operator.cpp:129` + 算子表），**只有"执行遍当值"断在调度层**——`pass.cpp:2425 applyRegisteredPass` 总是从程序入口 `__root__` 跑，程序里写 `f->std::fvm` 就变成重跑整个程序直到递归上限；尖上**零覆盖**（`git grep '->std::fvm\|std::nvm\|std::prl\|std::jit' -- test/cases` = 0 命中）。
4. **最小可交付**：换底并落那 1 笔（`applyRegisteredPass` 多收 entry 图、调度遍走 `applyFrom`，默认 `apply` ⇒ 流水线路径逐字节不变；`PassRunResult` 加"执行遍成功无程序可交回"的合法答案；NodeVM 子执行不调 `captureProcessExitCode`）。
5. **属实现、不需新裁定**：设计明文 `design-principles.cn.md:19/:652/:675`，裁定齐（`D-1126-194`/`-196`/`D-1201-076 ②③`）。

**当晚实测**：换底后枝面 `-AsMerge` = `total 5162 / pass 5154 / fail 2 / skip 6`，红 = 一条基线红 + **`fvm_in_program`** ⇒ **只走通一半**（`->run` 已真出 `ok`，trace 在）。**处置：不换底、不落，记"未交付、冻结后接着修"**；崩点已夹到"子跑回来、把答案存进调用者帧之后的紧随一条指令"，`applyFrom` 真进 `entryGraph_` 的两份 trace（6640/6644 行）存档。

## 2026-12-02（报点 10:00 前）

- **`lane/pass-as-function-deep-recursion @ 6458eb2f2c` 内容已在尖上，按存档后删**：落点是 `3e905f699d Merge lane/pass-as-function-deep-recursion-v2 into integration` + `808a0ec694`（"a program that calls the bytecode VM on a function value is refused by name"）+ `bd63acba39`（"a long chain is refused by the stack's usage, not a count"，`--stat` 与原枝那笔逐行相同：11 files `+138/−1`）。三重证据：`git cherry` 对 `6458eb2f2c` 是 `-`（patch-id 等价）；逐行包含只缺"注释 2 行 + `docs/diagnostics.md` 生成计数 1 行"；`pass_call_operator.cpp:143-145` 的守卫在尖上逐字存在（`+17/−15` 只是注释折行）。⇒ 标签 `archive/pass-as-function-deep-recursion-6458eb2f2c`（drop 理由写进标签消息）后删；**不 rebase、不跑空转的 `-AsMerge`**。
- 附带事实：`docs/diagnostics.md` 是生成物、**不由车道提交**（合并时统一重生成）；`long_expression.plan.toml` 的 add/add 两份**语义完全相同**（非注释行各 36 行、逐行无差异），只差文件头注释 2 行。

## 任务板归档（2026-12-03，`D-1202-469` 批量清旧卡）

- `task-205`（owner `lane-editview-a`，`in_progress`）：**C2（CC 六格）：遍即函数 第 3 步（程序里调用遍）+ 第 5 步（调度遍调用诊断）**。删除理由：所属事项 `pass-as-function` **stage = 等冻结**（`node scripts/work.mjs`，2d11h），卡内容已由 `lane/pass-as-function-*` 系列与 `std::run` 那条路收口；本卡要的"程序里调用遍与命令行跑规范 jgir 逐字节相同"读数见 `history.md` 对应条目。

## 任务板归档（2026-12-03，`D-1202-469`/`470` 批量清旧卡，批 1）

删除理由：本事项 stage = **等冻结**（`node scripts/work.mjs`；CC 六格 = 本事项的 C1/C2/C4/C5/C6/C7 各格），各卡的最后读数已在下面的条目里；卡本身的 subject 逐条摘记如下。

- `task-207`（owner `lane-block-hash`，in_progress）：C4（CC 六格）：主案例反向 —— with_grad + 局部优化 + 倒序读残差 + 导出反向 Loop + ORT/nvm 对照
- `task-212`（owner `lane-oper-shape-guard`，in_progress）：C4 续（改判）：循环 tape 收残差的值而非闭包，之后才是导出器的数组→scan
- `task-218`（owner `lane-oper-shape-guard`，in_progress）：C4（A，D-1127-75）：第一步抽 PairShape，槽数仍 2
- `task-230`（owner `lane-editview-commit`，in_progress）：C1 解析面：pass 解析按声明的 #op 找实现
- `task-243`（owner `lane-kinds-oper`，in_progress）：C1 收口：给约 79 条遍声明补 #op，再删 isPassDeclaration 豁免
- `task-250`（owner `lane-witness`，in_progress）：C1 step 2: pass kernels live under the #op URI as an OperId
- `task-252`（owner `lane-parked-rebase`，in_progress）：C4 step 2: a residual slot is read backwards
- `task-261`（owner `lane-backend-speed`，in_progress）：C5 续：lane/abort-fix 七处红按类各一笔（A/B/C），sec2_log 单判平台差异


- `task-324`（owner `lane-block-hash`，`in_progress`）：C2: a pass called from a program is the same pass, byte for byte
- `task-326`（owner `lane-ssa-residue`，`in_progress`）：C7: build an ONNX model inside a program and run it through ORT
- `task-343`（owner `lane-block-hash`，`in_progress`）：C1 step 2 (register passes by URI) and then C2 step 3 (a core pass written as a body-less declaration)
- `task-349`（owner `seat-merge-2`，`in_progress`）：Paper readings: run the two-file pass-as-function program, and show the graph after each pass
- `task-365`（owner `lane-arrangeable`，`in_progress`）：C4: the third source of a loop's round count
- `task-368`（owner `lane-ssa-residue`，`in_progress`）：CC 第二段格 2（C7）：``model``/``save``/``run`` 作为程序里的普通算子 + 五族迁移清单
- `task-447`（owner `lane-oper-shape-guard`，`in_progress`）：D-1128-171②：C2 开工（程序里 f->std::cxx::cse 跑通；程序里调调度遍必须有诊断，五遍逐个）

（同一归档批：删除理由同上——本事项 stage = 等冻结。）

