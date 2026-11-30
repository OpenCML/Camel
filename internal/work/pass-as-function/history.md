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
