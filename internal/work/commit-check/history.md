# 编辑块与提交检查：块身份、区域端口、只走改到的图

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `block-identity`：块身份按内容）

立项，当前阶段：合并。十二小时表第 8 格 的一部分。

## 2026-11-30T15:03+08:00 协调者：阶段

（原事项 `commit-walk`：一次提交只走它能改到的图，而不是整个闭包）

立项，当前阶段：开发。

## 2026-11-30T15:03+08:00 协调者：阶段

（原事项 `struct-keyed-access`：结构体的按位读取在提交处被拒绝）

立项，当前阶段：开发。

## 2026-11-30T15:20+08:00 协调者：从 `exit-path-crash` 的归因里挖出来的「未做完的枝」

（原事项 `iv-block-commit`：iv 那 14 笔：编辑块的提交层（draft 记录刷新、exit 交出节点、inline 按位绑参））

`lane/exit-path-crash` 在 `compile/tagged` + `modules/fusion_group` + `parse/frontend` 上 `92/86/6`，六条红（`ast_record_changed`、`ast_record`、`ast_snapshot`、`nullable_argument_not_plain`、`nullable_argument_not_generic`、`fusion_group.profile.none`）。它在 `HEAD~4 = 60790cb590`（即本枝 14 笔之上）用同选择集同 tier 跑，**同样 `92/86/6`、同样六条** ⇒ **六条属本枝，不是修复枝引入**；`fusion_group.profile.none` 相对晋级 96 是**真回归**。

判定：本枝（`lane/iv-draft-identity@fa5ee61c20`，14 笔，与 `exit-path-crash` 比有 14 笔独有内容）是**未做完的车道**，**不删、不推、不硬塞进现有车道**（分支闸 29 条未合，不开新车道）。`exit-path-crash` 的四笔用 `rebase --onto origin/integration 60790cb590` 摘出来单独进车，本枝的 14 笔不进车。
复活条件：有空格时按事项重开，先修 AST 的三条（用工具 wide 重录，`-UpdateAstHashes` 上次 `exit 4` 是同轮计划占锁，不是工具错），再判 `nullable_argument_*`（`D-1130-234` 的守卫，一条不许改）与 `fusion_group`（真回归，期望不许动）是谁的语义面。

## 2026-11-30T15:30+08:00 协调者：走 (A) 整枝一起进——先压平六条红

（原事项 `iv-block-commit`：iv 那 14 笔：编辑块的提交层（draft 记录刷新、exit 交出节点、inline 按位绑参））

`rebase --onto` 失败已按纪律 abort（`lane/exit-path-crash` 回到 `efcfe319b8`、status 0、未推）。失败原因不是文本冲突而是**真依赖**：`GraphDraft::refreshOperRecord`／`refreshOperRecords` 整段是 iv 那 14 笔带进来的（`git grep refreshOperRecord origin/integration -- src` 无命中），`exit-path-crash` 的 runtime 修**长在这套机制上**，离开 iv 无处落；它的 test 用例依赖 iv 新增的 `.cml`，`ast_hashes` 重录在尖上也无所指。

⇒ **裁定 (A)：`iv` 的 14 笔 + `exit-path-crash` 的 4 笔当一个整体进车**，进车前必须把六条红压平：
- `frontend.ast_record` 一族三条：**只许用工具 wide 重录**（`-UpdateAstHashes`；上次 `exit 4` 是同轮占锁、不是工具错），不许手改记录；
- `nullable_argument_not_plain`／`nullable_argument_not_generic`：查 iv 哪一笔动了 nullable 判定（`D-1130-234` 定了这两条是**隐式收窄**的守卫，**一条不许改**）；
- `fusion_group.profile.none`：相对晋级 96 是**真回归**，查 iv 哪一笔改了分配/耗时记录，**期望不许动**。
经手人：`lane-backend-speed`（原经手人 `lane-stdlib-reds` 上下文耗尽交回，枝上无未提交改动）。

## 2026-11-30T15:38+08:00 立项（`lane-backend-speed` 的理由，我采纳）

（原事项 `iv-region-port`：区域参数端口与 regions_ensure_refused 的 debug 判据）

`lane/mrf-width-reduction` 第二笔里混进来的「`draft:` 区域参数端口 + `test/plans/debug/regions_ensure_refused.plan.toml`（判据 4，SIGABRT）」**单开一枝**，不并入 `iv-block-commit`：
1. 铁律 31：一条枝一个事项的一份干净交付；`iv-block-commit` 的判据已定死（六条红 + 三计划绿），塞进来会让判据再长一条、换底更贵；
2. 它自带独立判据（`regions_ensure_refused` 的 `--tier debug`），本来就是能单独验收的一格；
3. 它要 Debug 产物（`-Config Debug`），与 Release 快层跑法不同，混一枝两份读数互相污染。

出活的那条枝是 `lane/mrf-width-reduction`（交回后归档），新枝 `lane/iv-region-port` 从 integration 换底开；**那条枝第二笔不拆**（按 31 在交回里列"不属于本事项"）。
时点：`iv-block-commit` 的 golden 与七次分配两笔落定、三计划转绿之后再接。

## 2026-11-30T16:55+08:00 读数：合体枝 `lane/iv-block-commit` 已建，六条红压到三条

（原事项 `iv-block-commit`：iv 那 14 笔：编辑块的提交层（draft 记录刷新、exit 交出节点、inline 按位绑参））

`lane/iv-block-commit@bbd4ace0e4`（从 `fa5ee61c20` cherry-pick 四笔、`rebase origin/integration` 18 笔干净重放），宿主三计划 `92 total / 89 pass / 3 fail`：**AST 三条已绿**（`-UpdateAstHashes` wide 重录那一笔修掉），剩 `nullable_argument_not_plain`、`nullable_argument_not_generic`、`fusion_group.profile.none`。`nullable` 两条的因是 iv 把 `exit` 从 `=> Node?` 改成 `=> Node`（没有可拒的值），守卫完好（探针实测仍报 `NoMatchingFunction`）；已在用例加类型标注并需补一条隐式来源用例。`fusion_group` 只差一行：`allocations 68→75`、`inside 54→61`、`autodiff:with_grad` 的 `alloc_calls 9→16`，与"freeze 时写记录"同源，等决策者点头后单独一笔重录。

## 2026-11-30T19:55+08:00 决策者：合并

提交按 ECOOP 的条件查结构、类型与冲突访问；块按内容认身份，提交只走它能改到的图。

由 `iv-block-commit`、`iv-region-port`、`block-identity`、`commit-walk`、`struct-keyed-access` 合成，下面是它们原来的记录，按时间排。

## 2026-11-30T19:34+08:00 协调者：读数

`commit-walk` 交回：枝重放到 `f4f1c32855af4ed4f6aac287b9ca87b10839f3fa`（基 `b15c15c5b5`，1 笔、`src/kernel/runtime/draft_session.cpp` +9 行）；`-AsMerge`：`9 plan(s) read whole against b15c15c5b5d2`、`total 752 / pass 750 / fail 0 / skip 2`、`RUN_EXIT=0`、`check-doc-links exit 0`；`reading_record`：`commit=f4f1c32855 / tree=ca1d0d2ec493 / mode=merge / base=b15c15c5b5 / dirty=0 / reds=[]`；记录 `D:\Projects\Camel\.git\camel-read\f4f1c32855….lane`（561 B）。判据只有一条"这条枝进 integration"，只差合入动作。

## 2026-11-30T19:45+08:00 协调者：阶段

\lock-identity\（协调者名下）：机制在位——\src/kernel/include/camel/core/type/intern.h:64\ 的 \
odeContentHash, contentHash, sameContent\、\draft_session.h:352\ 的 \	he same content (sameContent)\；但**钉住的用例没有**：\git grep -ln 'sameContent|nodeContentHash' origin/integration -- test/cases\ **零命中**，而 \lane/block-identity-by-content\ 这条枝**本地与远端都已不存在**。
⇒ 判据"块身份按内容，有钉住的用例"**后半条未落地**，不转完成；记在这里，等 \commit-check\ 流里有车道做 \struct-keyed-access\/\iv-region-port\ 时顺带补一个用例（改内容即换身份、同内容不同位置同身份，各一条 \[PASS]\ 原文），或直接并进那条流的下一次交付——**不新开枝**（\lane/\ 未合已超 20 条）。

## 2026-11-30T19:53+08:00 协调者：struct-keyed-access 的第二读（只读）

排队中的 lane/struct-keyed-access@353298ea9a 做了独立第二读，判词**可以上**：
- 记录 D:\Projects\Camel\.git\camel-read\353298ea9abf….lane（1002 B）：\ase=6bc484a2e4\、\dirty=0\、17 个 target、\	otal 4676 / pass 4669 / fail 1\。
- 唯一红 \	ransforms transpose_loop_escape.two_values_of_two_kinds.nvm\ **是基线族**：\aseline-reds.md\ 的 \	ranspose 族\ 条目；同一条在两条不相干的枝上（基 \60dc9cb399\、\52f47b6df0\）也是唯一 fail；该枝只碰 6 个文件，无一在 \	ransforms\/\utodiff\，它自己的 \opt.struct_keyed_access\ 计划不在红名单。
- 基落后于当尖（\6bc484a2e4\ vs \edb834871\），这段动过 \scripts/**\、\	est/runner.mjs\ 等 ⇒ 合并位按流程换底重读，属常规路径。

## 2026-11-30 21:2x `check-ast-hashes --update --base` 在宿主树上静默退化成 `HEAD~1`

根因（`lane-witness` 核的一手读数）：camel-remote 是把 patch 推到宿主树的，那棵树**没有 `origin/integration` 这个 ref**（`git rev-parse origin/integration` → `fatal: Needed a single revision`，上游只有 `origin/lane/<枝名>`）；而 `scripts/check-ast-hashes.mjs` 的 `--base` **在 ref 解析失败时不报错**，静默落回 `HEAD~1`——于是"整枝对尖"悄悄变成"只比最后一笔"。

同树同批文件、只差 `--base` 写法的对照：
- `--base origin/integration`：`scope 1 of the 1 … against HEAD~1`、`(1 process(es))`、落盘 **3 行**（缺 `jit.cml` 那行）；
- `--base 9509834e75…`（显式 sha）：`scope 4 of the 4 … against 9509834e75…`、`(4 process(es))`、落盘 **4 行**（4+/1−）。

**验收口径（换底后的车道一律照此）**：传**显式 40 位 sha**，并以 `scope N of the N` 与自己 `git diff --name-only <sha>...HEAD` 里 `.cml` 的计数一致作为通过条件。工具自身的这个退化归决策者（元层），协调者只记不改。
## 2026-11-30T23:05+08:00 协调者：
edit/view ①③ 交付，②起枝 sha 已定
- ③ `lane/edit-block-g@3d2cd2625a`（基 `6c973be4d8`，三笔各自可编译）：GCT 新增 `Tree::setBlockValue/isBlockValue`（照 `setBlockHeadModule` 的存法）、`visitBlockHeaded` 给块值节点打标；GIR **只对带标记的实参**把类型换成该候选的形参类型（声明而非转换），`sem::covers`/`assignableFrom` 本体未动。
- 读数：探针 30 条 28 过（余 `sec2_log` 基线、`sec2_log_effect_exceeds_declared` 为 ② 的负例）；全 fast `4979/4954/3`、`-AsMerge` `2577/2574/3`，**新增红 0**；`.lane` 909 B；反控原文 `No matching function found for argument types: <> (int, string)` / `0x0300000F` ⇒ **未标记实参照旧被拒**。
- ② 由 `lane-editview-a` 从 `3d2cd2625a` 起：`commit_declared::<F>(d: Draft<F>) => F!`、`footprintOf(提交图) ⊆ uses` 与两个既有检查**不短路**、`DeclaredSignatureMismatch/DeclaredEffectExceeded` 注册 + `CommitCheck` 两臂、第四条 `var file` 用例；`commit::<F>` 与 `sem::covers` 一行不动。

## 2026-11-30T21:55+08:00 协调者：`DeclaredEffectExceeded` 在 `(i)` 接口下不可达（接口事实，已报决策者）
`lane-editview-a` 按"声明的资源集"写了判据 2 的两条用例，**两条都先被 `PassEffectBeyondType` 拦住**。机制（三段，读源码所得，非猜测）：
1. 块 lowering（`src/compile/src/gct/builder_expr.cpp`）发 `open(f)` + `commit_declared(d)`，`d: Draft<F>`，**`F` 由 `open(f)` 的实参（= head 的类型）推出**；
2. 位置注解（`let g: ((x: float) => float uses var console)! = edit d = f { … }`）只参与外层赋值检查，**没有进 `Draft<F>` 的类型参数**；
3. 内核取声明的方式是 `asFallible(norm.resultType())` 的载荷 = 这个 `F`。
⇒ **"声明 = 块头类型"时，既有检查（块体 ⊆ 图自身类型）与声明检查（块体 ⊆ 声明类型）问的是同一个 clause，后者永远轮不到。** 要让后者有独立价值，必须 **lowering 在 `let` / `return` / 实参三处把位置期望类型 `G` 喂进 `Draft<F>`**（`open::<F, G>` 或 `commit_declared::<F, G>`），这是 `src/stdlib/graph.cml` 的签名面改动。
**决策者 `D-1130-361` ② 的判读与此一致**：块头类型与图自身类型重合时两检查问同一件事 ⇒ `DeclaredEffectExceeded` 的用例**要用位置声明（`let`/`return`/实参）来演示**，这与"检查定在提交处"一致、不是第二份真相。
**今晚的落法**：诊断保留；判据 1（既有检查先报）保持绿；判据 2 写成"记录该限制"（用例头一句 + 交回一段），**不动签名面**（宿主在晋级、且这动公共面）；"位置期望类型接进 `Draft<F>`"记为 `edit/view` 的下一条判据，截稿后第一顺位。

**决策者 `D-1130-362` 的定性（补上，免得以后误会）**：把位置期望类型 `G` 传进提交**不是新决定**，是 `D-1130-337` ② 的后半（`commit_declared` 收 `G`，lowering 在 `let`/`return`/实参三处把期望类型传进去），**那时已点头**；现在不做**只是排期**——编辑块 `G!` 是十二小时表里优先级最低的一格。用例头那句按他的字面写成"**在 commit 收到位置声明之前，本诊断不可达**"（不写成"设计如此"）。

## 2026-12-01T01:35+08:00 块身份：决策者认领并授权走 **(a)**（`D-1201-008` ③）
`lane-stdlib-reds` 的只读结论：机制**不在** `graph.cml`，在 `src/kernel/include/camel/runtime/block_form.h:4-103`（"A block is named after its body"）+ `src/kernel/runtime/block_form.cpp:431-447`；名字**只在** `src/stdlib/test/block_body.cpp:461` 铸成 `block:{:016x}`，经 `block_programs.cpp:11-23` 登记成算子 URI；`graph.cml` 只有 `:93` 的引用与 `:347-351` 的 `RegionKind::Block`。
**读例今天已经能证明"内容同 ⇒ 同一身份"**：`test/cases/runtime/block_body.py:178`（同身体编两次同名）、`:248-249`（**拼写不同、内容相同 ⇒ 同一身份，而 `portable` 缓存键不同**）、`:251`/`:253-268`（结构差/区域内差）、`:188-194`（捕获值不同）；计划 `test/plans/feat/runtime/block_body.plan.toml`，22 个身体、`mismatched=0`。
**缺的只是"一个源文件里写出来的两块"**（今天的身体是 C++ 字符串字面量，`.cml` 读不到）。
**决策者授权 (a)**：`test::block_body` 的身体来源扩到"**从源文件读函数**"，**机制与 `BLOCK_TRAITS` 不改**；用例 = 同一源文件里**拼写不同、内容相同的两块 ⇒ 同一 `block:` 名字**，加一条**内容不同的负对照**；**(b)（builder 用 `blockFormHash` 给 `Block` 区域起名、GIR 印出来）不做**；**保格顺序靠后**。派给 `lane-block-hash`，枝 `lane/commit-check-block-identity-from-source`。

## 2026-12-01T02:50+08:00 块身份 (a) 交回：`lane/commit-check-block-identity-from-source@543fd7b84f`（1 笔，`.lane` 753 B）
**判据两条**：正 = `block_as_written` 与 `block_renamed`（参数改名、两个局部改名、两条独立语句对调）**同一 `block:4c6a3928dacda9db`**、`portable` 不同（`6b2f06d679d0f90d` / `2521fc55a65354dd`）；负 = 只差 else 臂一个常量 ⇒ `block:5b4a652b350246b6` ≠ `block:0e6f7212fb70c94b`。**四条读数逐字钉进计划**（名字漂了就红，不靠人眼）。
`BLOCK_HASH computed=103 cached=1 verified=26 mismatched=0`（缓存对账未被碰）；老用例 22 个身体读数原样成立（新身体**追加在旧表之后**，`blocks[0]/[1]` 不挪）。
**`-AsMerge`**：`total 4197 / pass 4190 / fail 1 / skip 6`，唯一红 `transforms / transpose_loop_escape.two_values_of_two_kinds.nvm`（基线红）；`.lane` `base=a4047973c46f`、`dirty=0`、`[TREE] clean`；`check-doc-links exit 0`（1287 符号 / 2842 路径）。
**注释写实的两条约定**（后来人最容易改坏的地方）：`block_` 前缀是**测试专道 pass 为它自己用例定的约定、不是语言规则**（不许搬进编译器/解析器/计划）；**新身体永远追加在旧表之后、绝不插队**（`blocks[0]` 是插进 `<main>` 出口的那个、`blocks[0]/[1]` 是内核取值两个、`front()` 是读 stated cost 的那个）。
**口径**：`-AsMerge` 那层只判 pass/fail 集合、**不取计时**（`load 29.41` 已如实记录），因此不补安静窗口；`BLOCK_HASH` 不补（26 对 `verified` 已覆盖语义）。

## 2026-12-01T04:15+08:00 ② 的结构结论：`DeclaredEffectExceeded` 今天到不了运行时（不是拖延，是依赖）
**裁决 (A)**：先把 `lane/pass-as-function-block-footprint` 落进 integration，再回 `lane/editview-commit` 做"把位置类型 `G` 送到 commit"。
**四条实测**（在 `lane/editview-commit@ef4822dd8b`、本轮已构建）：
1. 块头 `var console`、块体写文件 ⇒ **块的值读成 `any`** ⇒ 外层先 `error[SemanticDiag::UsesPromiseViolated]: … any ambient, any foreign, any handle, any object, any variable`，**程序跑不到 commit**——这正是 `pass-as-function-block-footprint` 修的缺陷（② 的前置）；
2. 把足迹那两笔 cherry-pick 进同一棵树 ⇒ 编译通过，消息变成 `… does not keep its resource promise: fs.`（点名一个资源），但**仍是编译期**那条；
3. 块头 `var console` / 块体 `fs` / 外层 `var fs`、块头无声明 / 外层 `var console`、加显式位置类型 `let g: ((x:int)=>int uses var console)! = edit …` 四种写法实测：**commit 的声明检查运行时到不了**；
4. 原因两条：**(i) 块的值按 `G` 定型而非按体量** ⇒ "体超出 `G`"在编译期就由外层承诺检查报出（报的是 `G` 里的资源名）；**(ii) 即使外层把两个资源都写上、能跑到运行时，`session.commit(true)` 先按图自己的类型（= head 类型）抛 `PassEffectBeyondType`（点名 `fs`），`DeclaredEffectExceeded` 永远在其后被 shadow**。
**关键结构**：`commit_declared` 拿到的 `F` **只能来自 draft（`open(f)` 的 F = head 类型）**，GCT 里没有显式类型实参（`makeDRef` 只有名字/OperId 两个重载）⇒ "把 `G` 送到 commit"不是搬一个参数，而是**让 draft 本身以 `G` 定型**（`open::<G>(f)` 或等价机制），要么触 `open` 的类型转换语义，要么触 `gct`/`draft_graph_builder` 的公共面。⇒ **(B) 是立项级，(C)（只改消息归属）在 `G ≠ head 类型`时会假报，不做。**

## 2026-12-01T04:25+08:00 一处"未解释的分配上升"（`iv-block-commit` 的 `36d7ce2f7f`）
**现象**：`test/cases/modules/tensor/fusion_group_none.profile.golden.{txt,json}` 被 `36d7ce2f7f` 改了计数列——`allocations 68→75`、`inside operator calls 54→61`、`cpu autodiff:with_grad alloc_calls 9→16`（其余一字未动，`operator calls 88` 不变）。
**为什么不能当"修过期记录"收下**：
1. **把 golden 还原成旧值再跑 ⇒ `[FAIL] fusion_group.profile.none`（`total 8 / pass 7 / fail 1`）**——旧 golden 记的是**旧行为**，不是过期记录；
2. 该条判据原文是"**nullable 两条守卫与 `fusion_group` 的期望一字不许改**"，golden 的计数列**就是期望**；
3. 同一笔提交改了 **18 个 `src/` 文件**（`graph_edges.cpp +103`、`draft_construct.cpp 80/11`、`draft_session.cpp 43/2`、`pass.cpp 20/5`（inline 那一遍）、`graph/txn.cpp 101/15`、`draft_graph_builder.cpp 23/3` …），不是"只加一条用例"。
**状态：待归因**。要求车道**静态归因**（不构建、不占窗口）：从这 18 个文件里指出"不融合"路径上哪一处多出分配、机制与 **+7** 是否对得上。**(a)** 归因成立（如"inline 按位置绑定 ⇒ 每个参数多一个绑定节点"）⇒ 记为**行为变化已归因**，要求补一条钉住该变化的用例；**(b)** 说不清或量级对不上 ⇒ 按**回归**处理：合并位在窗口里二分到那一笔，修不好 `revert -m 1`。**不动 `known_fail`、不改判据。**

## 2026-12-01T01:10+08:00 `G!` 通道：双声明判死、不许按名字特例、库内不留第二入口（`D-1201-025/032/033/034`）
**① 双声明这条路被读数判死**（`lane/editview-a` 实测，`graph.cml:571:1`）：
`[Error]: Two declarations of 'commit' both apply to the type '(x: int) => int'` ——**歧义在调用点解析**：`commit(d)` 只给一个实参时第二条的 `G` 无从推出，解析器不把"未约束的类型形参"当淘汰理由 ⇒ 两条声明接受同一实参形状时**必然歧义**（与 `Redeclaration` 无关）。条件只能写一个：`when` 一条；`&&` 语法通但救不了歧义（`and` 在 `571:71` 是语法错）。
**② 不许在类型检查里给 `graph::commit` 补 `G := F`**（`D-1201-032`）：那是"按名字的特例"，正是要拦的形状；**`commit` 只有一条声明、`G` 必须显式给，类型检查器不认任何算子名**。
**③ `open`/`commit` 退出公开面，库内也不留第二入口**（`D-1201-033`）：`§7` 不是只约束"程序可写的入口"；"静态 `edit` 块表达不了"的前提不成立——块头 `f` 可为任何函数值表达式，块体是普通闭包，循环/规则/带句柄帮助函数照常写。`src/stdlib/opt.cml` 四处按决策者给的改法同枝一起改：`merge_hits` → `edit d = f { graphs(d)->foreach<…> }`；`dead_values`/`inline_rounds` 用**块外创建、块体闭包捕获的 `Ref`** 带出"删了几个/预算还剩多少"（原则 208）；"这一轮什么都没改就放弃"写成块体不编辑或按 `Ref` 判断。**若 `Ref` 撞到设计未定处（如块体里写 `Ref` 的效应怎么记）停手报决策者，不自补规则。**
**④ 无期望类型时的回退（`D-1201-034`）**：a. 回退的声明必须是 **`open` 时记下的 `f` 的类型**，不能从编辑后的草稿图重算（否则改签名的块拿自己当声明、永远通过）；负例：**没写期望类型却改了签名的 `edit` 块必须被拒**（`DeclaredSignatureMismatch` `0x0001CA`）。b. 静态一侧不多出第二条 `commit` 声明，交回要写明"无期望类型时块的静态类型 `F!` 怎么得到"。c. **架构缺陷**：块尾提交该在**有类型的那一层**降级（按构造标记、不按名字），截稿后按此方向修，届时 `nullptr` 回退一并删除——**当前回退是临时形态，不是"设计如此"**。
**⑤ 验收**：同一条 `commitKernel` 与同一段 `session.commit(true, declaration)`（只有一处）；**块尾 `PassEffectBeyondType` 改前有、改后无**；`commit_declared` 全删（内核 + `txn.cpp` 表项 + `module.cpp:254,309` + `graph.cml:584`）；两条负例（`DeclaredEffectExceeded` `0x0001CB`、`DeclaredSignatureMismatch`）；**W6 语料上 `opt` 规范输出逐个与改前相同**（构建机比对输出，计时交工作站）。时间盒 12-02 20:00，`gct` 12-03 上午后不碰。
## 2026-12-01T03:30+08:00 edit/view：`commit` 收成一条、两问变一问的真缺陷
**`D-1201-033/034` 的落地形态**：`commit` 只留一条 `commit::<F, G>(d: Draft<F>) => G!`、`commit_declared` 全删（内核/`txnOps` 表项/`module.cpp`/`graph.cml`），一处 `session.commit(true, declaration)`，`declaration` = 显式 `G` 否则 **`open` 时快照**（`openKernel` 的 `norm.type(0)`，不是编辑后的图）。
**死结与解法**：(丁) 判死——无期望类型时 `declaredResult == nullptr`（`builder_expr.cpp:347-356`），块值就是 `F!`，没有 `G` 可解；**(己)** 落地：gct 给块尾 `commit` 的 DREF **按构造打标**（`Tree::setBlockCommit`）→ GIR `resolveDRefNode` 接标 → **调用点解析处**（`builder_call.cpp:96`）用 **`OtherType::paramsSpan()[0]`**（`Draft<F>` 的 `F`，`kernel/include/camel/core/type/other.h`，**不 include stdlib 头**）**前插 `F`** ⇒ `{F, G}`（有期望）或 `{F, F}`（无期望）；**两个类型实参都显式写**，类型检查器里没有缺省、没有按名字的分支（`grep 'commit'` 在该文件只剩诊断 API 与旧注释）。
**由此暴露的真缺陷（重要）**：`effectBeyondDeclaration` 的 `type` 被从 `graph.funcType()` 换成 `declaration` ⇒ **"替换"而不是"追加"**，于是"提交自己的 body ⊄ F"**再也没人问**（`sec2_log_effect_exceeds_declared` 变成 `exit 0`、`answer = 3.0`）。**修正**：**先 `Effect`（对 `F`），通过后再 `DeclaredEffect`（对 `G`）**——`asDeclaration` 本来就用码字区分（`DeclaredEffect` vs `Effect`，`resources.cpp:1975/2000/2019` + 映射 `2798-2801`）。修后 `probe/editview` **30/30**；站点名改成 `graph::commit`（正文一字未动）。
**记一条教训**：一个"回退/替换"式的改法，**最容易把某条判据整条抹掉而不报警**——两个问题要**都问**，不是用更严的那个替换更松的那个。
## 2026-12-01T06:20+08:00 (iv) 作废、真缺陷命名：块外写的类型没有到达内核
**作废**：上一轮"块尾 `graph::commit` 内核没被调用"是**错的**。真相：**内核进了**——块处在 `attempt` 的故障隔离里，**块内 stdout/stderr 被捕获**，所以三处 `fprintf` 一条都不出来；改用 `throw`（穿得出去）立刻看见 `COMMIT-KERNEL-ENTERED`。
 · **判据（记牢）**：**"看不到" ≠ "没发生"**——与"读不到 ≠ 没变化"是同一类错误。**探针没用 `throw` 之前，任何"没被调用"的结论都不成立**；在故障隔离/捕获 stdio 的区域里更是如此。
 · 另一条同批的错：`payload != nullptr ⇒ 块写了类型` **不成立**——GIR 给标记的 commit 填 `{F, F}`，`payload` 恒非空；正确判据是"**块写的类型与打开的函数不同**才算写了声明"（`typeEqualsIgnoringResources`）。
**真缺陷（与 `D-1201-032`/`D-1201-034` 同条）**：**块写在块外的类型 `G` 没有到达内核**——带块外类型标注的程序里，内核拿到的 `declaration` 仍是被打开函数的类型 `F`（只在 `declaration` 含 `console` 时 `throw` 的探针，整轮 32 项零命中）。⇒ **gct "写 `G`" 这条路在"块外类型标注"位置没生效**；`builder_call.cpp` 的 `{F, G}` 前插只对"gct 真的写出 `G`"的调用有意义。
**后果**：`DeclaredEffectExceeded` 负例**今天不可达**，原因是**声明没到内核**，不是判据不响——`desc` 按此写；修它要的是"块尾提交在有类型的那一层降级"（`D-1201-034`），截稿后修。
**读数**：`commit-check` 车已提交 `08157c4d0f`（P0 五项全绿、`probe/editview` 31/32，唯一的红即本条）；`PassEffectBeyondType` 的成对读数取在 `sec2_log_effect_exceeds_declared`（修前 `expected exit 1, got exit 0`；修后 `'graph::commit' committed a graph that reaches past the effect its own type declares`）。
## 2026-12-01T01:35+08:00 缺口记录：块尾声明的两个类型没有到达内核（`D-1201-043` 的调查结论）

**一句话**：`commit::<F>(d: Draft<F>) => F!` 里的 `F` 与 `!` **只在类型检查层活着**；从 GCT 到内核之间**没有任何一处把声明带着走**，内核按每个节点的算子子句**自己重算**一遍效应。所以"内核看到 `declaration` 就是 `G`"这件事，当前结构里**没有通道**。

**逐站（`file#symbol`，不写行号）**
1. 语法：`src/parse/src/ast/builder_expr.cpp#visitBlockHeaded`（`AST::BlockHeadLoad` / `DataType::EditExpr`）。
2. GCT：`src/compile/src/gct/builder_expr.cpp#Builder::visitBlockHeaded` —— 块头函数求值一次绑成内部名 `<head>$over`，按算子 id 发 `graph:open` 与 `graph:commit`；**块在这里只剩 head 函数的 `F`，没有"两个类型"的字段**。
3. 声明的唯一书写处：`src/stdlib/graph.cml#commit`；块式包装在 `src/stdlib/opt.cml`。
4. GIR 调用装配：`src/compile/src/gir/builder_call.cpp#Builder::takeCallResolutionInputs`（`explicitTypesOf` / `takeExplicitTypesOf`）。
5. 块尾值/类型写出：`src/compile/src/gir/builder_control.cpp` 的 `armList[a]->output/value/type` 与 `setRegionResult`。
6. 内核收：`src/kernel/runtime/draft_session.cpp#verifyDraftDelivery` 与提交期三道校验（`validateRuntimeGraphPayload` / `Calls` / `PortTypes`）。

**丢的站：2/3 与 6 之间。** 证据：`src/compile/src/gct/node.h` 里 grep `effect` 零命中；`src/compile` 全目录无向内核送 effect 的出口。

**内核"再推一遍"是真的**：`src/kernel/runtime/effect_walk.h#ofGraph/ofRegion/ofNode` 自述 *"The one computation of an effect summary"*，从每个节点的算子子句走图；`src/kernel/runtime/core_facts.cpp` 里写着 **"nothing may compute a second one here"**。⇒ 内核给出的 `G` 是它自己推的那个，不是块头声明的那个。

**"放错时会拒"的负例：没有。** `test/cases/**` 与 `src/compile/src` 里 `-i exceeds` 只命中 4 条，全非效应越界（槽位容量、递归深度、复制预算、折叠深度）；名字里带 `effect` 的用例是链式与丢弃诊断，不是"块声明的效应超出块类型"。

**处置（协调者裁定，`D-1201-043` 涉及方向，已报决策者）**：**冻结前不动代码**——它要在 GCT 与内核之间**新开一条通道**，且**没有负例用例**做回归网；现在动，红的会是别人的面。冻结前只把本条当**已知缺口**记着：**论文里若引 `edit/view` 的效应声明，必须写"声明的效应目前只到类型检查层，内核按算子子句重算"**，不能写成"内核读到声明"。方向（通道放哪一层、算子子句是否承载声明）等决策者给。
## 2026-12-01T01:50+08:00 三件事记在案（晋级闸、`commit` 在具体上下文、旧枝覆盖缺口）

**① 晋级闸没有"表外已知红"的口子**：promotion 102 的整层读数 `5718 / 5690 / 6 红`，其中 **4 条 `benchmarks.rq3.refusal_*` 是 `D-1201-046` 的转正面**（表外，promotion 101 时还没落）⇒ 工具判定 `newReds=4`、`[done] new red`、**不发布**，`pushed_develop_sha` 为空。`--accept-missing` 只管"用例不在了"，**管不了"用例还在但红了"**。处置：**等转正车落尖再晋级**（不改工具）；"要不要给工具加'已知新红'入口"归决策者。教训：**转正/改名类改动落地时，必须让"转正面"与"表"同一轮更新**，否则晋级会把它当新红。

**② `commit` 在具体上下文里调不动（缺陷读数）**：`commit::<F, G>` 的 `G` 在程序文本里**无处可来**——
- 直接写 `commit::<(x:int)=>int pure, (x:int)=>int pure>(d)`（用编译器自己报的类型原文）⇒ 仍报 `No matching function found for argument types: <> (Draft<…>)`；
- 去掉类型实参、放进 `match commit(d)` ⇒ 同错；给 `let g: ((x:int)=>int pure)! = commit(d)` **标注期望** ⇒ 同错。
⇒ **显式类型实参根本没进解析**：这不是写法问题，是缺陷；**显式类型实参应当永远绑定得住**。能过的只有"泛型声明里 `commit::<F, F>(d)`"与"块（GIR 注入 `{F,G}`）"两种。
**已做的迁移**：`src/stdlib/opt.cml` 3 处 `commit(d)` → `commit::<F, F>(d)`，`feat/opt` 由 520/530+ 到 **544/544 全绿**；用例侧 68 红 → **21 红**（基线 1 + 同形状 20）。

**③ 旧枝 `lane/multi-exit-join` 的覆盖缺口**：那枝的机制已被尖上 `878049eafc`（"a branch brings its own value out first, and the names its arms wrote after it"）取代，**但它是两条用例的覆盖没跟上**：尖上 `test/cases/compile/var/` 的 33 个用例里**没有"两臂各写一个不同的 `var`"**，也没有"分支外 `if` 里未写的那一个保留进入值"同形用例。⇒ 判：**补这两条**（补在 `lane/ssa-branch-carry-tuple` 上、单列"不属于本事项"、重落 `.lane`），旧枝按取代存档删。
**记一句给以后**：**"机制被更大的枝取代"与"用例逐字节相同"是两种不同结局**——前者代码没了、覆盖也可能跟着没了，只看 diff 会以为"已被覆盖"。
## 2026-12-01T01:55+08:00 `D-1201-043` 结案：**块尾提交本来就查效应**，缺口不存在

**决策者原话（`D-1201-048②`）**："`effect_walk` 照旧只算一次块体的效应；提交要做的是拿这一次的结果去比声明 `G`（覆盖关系）；缺的只是 `G` 作为 `commit` 的操作数到达内核。" 我照此派了一条只读核查，结论是**这句话与实测不符**——链路早就是通的：

1. **`asksEffects` 默认就是真**：`src/kernel/include/camel/runtime/resources.h:554` `bool asksEffects = true`；另有 `src/kernel/runtime/resources.cpp:2617` 在 `signatureChanged` 时把它重新置真（"两个都关、但签名变了"的升级点）。
2. **没有任何人把它关掉**：`src/stdlib/graph/txn.cpp:1273` `const Program *committed = state->session.commit(true);`，而 `txn.cpp` 全文 `grep asksEffects` **零命中**；它一路走到 `src/kernel/runtime/draft_session.cpp:1724 runCommit` → `:2158` 起对每个被改的图问 `commitViolation`，用默认的 `true`。
3. **读它的那一处**：`src/kernel/runtime/resources.cpp:2705-2710` `else if (asksEffects) { if (auto effect = effectBeyondDeclaration(program, graph, walk, table, EffectReader::Publishing)) … }`，拒绝经 `:2742-2756` → `CommitCheck::Effect` → `RuntimeDiag::PassEffectBeyondType`（`0x0001B0`）。

⇒ `graph.cml#commit` → `commitKernel` → `session.commit(true)` → `runCommit` → `commitViolation(asksEffects=true)` → `effectBeyondDeclaration` **全链通**；`commit_effect.cml` 在**默认路与 `--lowering ssa` 两路都拒**（各 `[PASS]`，断言 `RuntimeDiag::PassEffectBeyondType` + *"reaches past the effect its own type declares"*）。

**为什么我之前判它"要做"**：车道第一版结论说 `ResourceSignature` 没有覆盖判定、要新开操作数通道——那是 `git grep` 把不存在的路径 `src/kernel/core/sem/resource.cpp` 写进同一条命令、整条 `exit 1` 而没回看退出码得出的。实际 `src/kernel/core/resource_semantics.cpp:617 bool covers(target, source)` 存在（文档 `resource_semantics.h:420-425`），负例也在跑。**这是本轮第二处"不看 `exit code` 就下结论"的错。**

**结论与后手**：`D-1201-043` 在"块尾提交不做效应检查"这个方向上**没有东西可做**；若决策者的原意是"块尾提交缺一条**负例用例**"（`commit_effect.cml` 只钉了 pass/内核提交那条路），那才是能做的实事——需他一句话确认，我再立案。
## 2026-12-01T02:20+08:00 `D-1201-043` 二次收敛：G 到了内核；真缺口是"位置不给类型时块没有声明"

**只读调查（4 个 `file:line`，车道给的原文）**：
- **程序写法** `commit::<(x:int)=>int, (x:int)=>int>(d)`：`src/compile/src/gct/builder_expr.cpp:1326-1353` 的 `AST::ReservedDataOp::Instantiate` 造 `makeTypeApplication()` → `src/compile/src/gir/type_arguments.cpp:127 visitTypeApplication` → `:379-388` 落到"callee 是 oper group 的 Dref"分支 → **`:387 explicitOperatorTypes_[target] = std::move(types)`**（`{X, Y}` 一次到位）。
- **块尾** `edit d = f { … }`：`gct/builder_expr.cpp:302-313` 只用 `determinedByPosition(expected)` 取**一个**类型（G）→ `makeDRef(*commitOper, "commit", declaredTypeArgs)`（按 **operator id** 而非名字）→ `gir/builder_expr.cpp:1020-1031` 认标记 `blockCommitTargets_.insert` 并把 `{G}` 存进同一张 `explicitOperatorTypes_` → 调用时 `gir/builder_call.cpp:95-121`：`:116 insert(begin, opened)` 把 F 补到最前，`:118` 不足 2 个时补成 `{F, F}`。
- ⇒ **两条路在同一个终点汇合**（同一张表、同一个 `resolveGroupedCall`），实测 `bindable=2 / types=2`。所以"块尾声明的 G 到不了内核"**不是路径问题**；差别只在 `{F, G}` 的**拼装位置**（GCT 造 `{G}`、GIR 补 F）与 **G 的来源**（源码 vs 位置期望）。

**合流改法（不建议在冻结前做）**：`src/compile/src/gir/builder_call.cpp:116` 一带（约 15 行）——把块的 `{F, G}` 拼装搬出 `blockCommitTargets_` 标记分支，改成"`explicitOperatorTypes_` 里已有几个就补几个"的统一规则。**不碰 `effect_walk`**（`CommitCheckWalks`/`effectBeyondDeclaration` 在 `resources.cpp`）。**收益为零**：现状两条路都能绑上、`-Changed` 全绿。

**真缺口（与路径无关）**：块的 G **只在 `determinedByPosition(expected)` 返回函数类型时才有**（`gct/builder_expr.cpp:303-307`）；`expected == nullptr`（或期望不是函数类型）时块**根本没有声明**，报的永远是"声明 = F"。**这就是 `declared_effect_exceeds_block_type` 那条 `known_fail` 卡的地方**——不是"路径不同"，是"有些位置不给类型"。**冻结前不改**；冻结后要决策者拍板"没有期望时块声明的效应是 `Generic` 还是拒绝"。

**三次判词的轨迹（写清楚，免得下次又从头查）**：①"要新开通道、加 `covers`"——**错**（`covers` 与负例早在尖上）；②"缺 G 作为操作数到内核"——**错**（`asksEffects` 默认开、块尾提交确实查效应，`commit_effect.cml` 两路都拒）；③"路径不同"——**不对**（两路汇合）；**对的是**"位置不给类型时没有声明"。
## 2026-12-01T02:33:00+08:00 `declared_effect_exceeds_block_type` 转绿：根因不在 `gct/builder_data.cpp`

**上一轮那条 `known_fail_reason` 的猜测作废**（"块尾降级没带类型"）。四条探针按层读到：GCT 早把块外期望传进 `visitBlockHeaded`（`gct/builder_data.cpp:791-797`）→ G 进了 `explicitOperatorTypes_`（`gir/builder_expr.cpp:1026-1031`）→ `takeCallResolutionInputs` 补成 `{F, G}`（`builder_call.cpp:95-121`）→ 内核里 `payload=(x: float) => float uses var console`、`F=(x: float) => float uses var fs`、**`stated=1`**。**类型一路都到得了内核。**

**真正丢在两处**：
1. `src/stdlib/graph/txn.cpp:1284-1286`：`declarationStated` 用 `!typeEqualsIgnoringResources(payload, F)` 判"有没有声明" ⇒ 本例 G 与 F **只差资源** ⇒ 判成"没声明" ⇒ 效应问题不问。**用"忽略资源"的比较去回答"有没有写声明"，方向反了**；改成比整个类型（G 不等于开草稿的那个类型 ⇒ 就是写了声明）。
2. `src/kernel/runtime/draft_session.cpp:2143-2172`：`asked` 只装 `fresh`（草稿编辑记录里有的图）⇒ 块体**只读不改**时 `edited_` 不含该图、`fresh` 空、`commitViolation` 一次都不被调用。而 `resources.cpp:2630-2634` 的注释明写"块即使什么都不编辑也发布一个函数、也要为它答"——**注释在，调用点不在**。改成：`declarationStated` 且该图没被问过时，把草稿打开的那个图（`runtimeRoot_`，以 commit 自己造整张图的形式）加进 `asked`。

**读数**：`probe/editview` **33 / 32 过 / 0 失败 / 1 known**（剩下那条 `generic_block` 未动）；该用例 `[PASS] … 45.79 ms`；整棵 `test/plans` 快层 `5049 / 5025 / 1 失败 / 21 skip / 2 known`，唯一红是基线；`-AsMerge`（13 个碰到的计划）`937 / 934 / 0 / 2 skip / 1 known`。枝 `lane/editview-commit @ e24e4b1aa6`（2 笔、3 文件 `+23/−8`），trace 预检 `scanned 2 files, 9 comment lines, no trace`。
**教训**：`known_fail_reason` 里写的"某文件没把某类型带下去"是**猜测**，不是结论；派工里引用它必须先证伪（这次车道的四条探针就是这么把猜测推翻的）。
## 2026-12-01T03:24:00+08:00 `graph:inline` 的捕获拒绝：**是设计要的**，但**没有用例钉住**

**① 拒绝点**：`src/stdlib/graph/txn.cpp:910-916`（`site = "graph.inline"` 在同文件 `:899`），条件是 `if (!calleeGraph->closureNodes().empty())`，原文：
`the function value captures variables: run `std::defunctionalize` on it and expand the call it leaves`
（W11 页引的 `:905` 是旧尖行号；`git blame -L 908,916` 显示这段自 `f5ba055fb46`（11-18）未动，当尖是 `:910-916`，同一段。）

**② 设计里两形两套规矩——"有捕获"本身不是拒绝理由**：
- **调用形**（`inline_call`/`opt::inline`）：捕获**随函数值带进来**，闭包提升成尾部实参（`graph/txn.cpp:801-811`）；只拒绝**写**捕获（`opt.cml:518-525` 的 `writes_captures(n) == 0`）；
- **函数值形**（`inline(at, fn)`，W11 撞的就是这一形）：`src/stdlib/graph.cml:489-493` 原文「Only a function value that captures no variable can be expanded: the captures of a function are values of the frame the value was made in, and a splice into another graph cannot name them.」⇒ **拒绝是对的**。

**③ 缺口：没有用例钉住这条拒绝**。最接近的两条钉的是别的拒绝——`graph_inline.plan.toml:76`（"call has no place for a body to take over"）、`camel_inline.plan.toml:256/:281`（`graph.inline_call` 的**写**捕获）。触发这条拒绝的程序在树里（`benchmarks/cc/q_a1_inline_capture.cml:29`），但**只被 `ast_hashes.txt:327` 当 AST 哈希钉住**，没有 plan 跑它、更没断言拒绝。旁证：`test/cases/**` 里 20 处 `inline(...)`，第二实参**全是非捕获函数值**。

**处置**：开 `lane/inline-capture-refusal`（只加用例 + 一条 `kind = "negative"` 的计划条目，断 `'graph.inline'` / `the function value captures variables` / `std::defunctionalize` 三段）。**W11 那句"前提不成立"由此可被一条用例重复出来**，而不是只引一段设计文字。
## 2026-12-01T05:45:00+08:00 docs.snippets_compile 修绿（四条都是"例子写错"）
lane/docs-snippets-compile @ 8364ac0bb3（6 文件 +8/−18）：graph.cml:580 函数**类型**位写了 unc（类型写作 (x: int) => int）；
n/signatures/nn.cml:116 把形状符号 [N,C,H,W] 当成值（xtents 是 int[]）；ulesets/jvp.cml:2533 用了 zeros，但**ulesets/ 的 @example 不享受自由名自动导入**（check-doc-snippets.mjs:1521 的 if (!context.ruleset …)）；06_expressions.md:639 cn+en 两条 PENDING 已过期（6→4 行，PENDING_MAX 未动）。
**读数**：改前 [FAIL]、	otal 27 / pass 26 / fail 1（3 of 783 不编译、2 stale）；改后三次不同基座 [PASS]、27/27；闸门 -AsMerge -Tier fast 4597/3325/1（唯一红=基线）。生成物 docs/stdlib-reference.md 与 st_hashes.txt（2 行）都是重出。

## 2026-12-01T06:05:00+08:00 `int!` 位置的类型拒绝（`D-1201-059` ①）修完：判据本身是 `static_cast`
枝 `lane/editview-block-type @ 0437237a83`（1 笔，基 `f5979008de`）。**根因不是漏检**：`gct/builder_expr.cpp:302-325` 原判据 `tt::as_ptr<FunctionType>(payload) != nullptr` 里 **`as_ptr` 是 `static_cast`**（`src/kernel/include/camel/utils/type.h:33-48`，只有 debug 里 `assert`）⇒ release 下**任何类型的载荷都返回非空** ⇒ `int!` 位置照样提交、块值按"那个类型"读 ⇒ 外来内存当整数——**7 次 `1.29–1.39×10^14` 的机制就是它**（不是随机数）。
**改法**：`is_instance_of<FunctionType>(payload) || containsTypeVar(payload)` 才当函数类型；否则 `isEdit` 时 `SemanticDiag::EditBlockTypeNotAFunction`（**0x000224**）在**块头位置**、带期望类型 `payload->toString()` 提交（生成物经目录 `--write` 更新，未手改）。**类型变量豁免**：`=> F! when is_function::<F>()` 由约束层判（我第一版判据太紧、按"不改期望"退回了）。
读数：四后端 `rc=1`、`stdout` 0 字节、首行诊断相同；`probe.editview` `34/33/0/1`（1 条既有 known failure `editview.generic_block`）；`feat/compile/edit_view` `4/4`；`regions 6/6`；fast 层 `8521` 里只剩基线一条红；`ast_hashes` 重录 `5049 行`；`diagnostics-catalog --check` rc=0。

## 2026-12-01 收口（协调者摘要，读数取自当尖 ce37b82）

三条判据全部核过，事项关。

- 六条红清零：`[PASS] frontend.ast_record_changed / ast_record / ast_snapshot`、`[PASS] nullable_argument_not_plain / nullable_argument_not_generic`、`[PASS] fusion_group.profile.none`；五计划总账 `[SUMMARY] total: 141, pass: 130, fail: 0, skip: 10, known failures: 1`。`feat.compile.edit_view` 4/4、`probe.editview` 31 PASS + 1 个已申报 `[XFAIL] editview.generic_block`。
- 期望有没有被动：`nullable` 两条的 `expect_*` 与引入版 `728c7f09eb` 逐字段相同（用例输入各加过一行 `let out: Node? = exit(d)`，因为 `exit` 的返回变了、隐式来源消失；另补第三条 `nullable_argument_not_implicit`）。`fusion_group` 的 golden 是 `36d7ce2f7f` 的申报过的重录（`allocations 68→75`、`inside operator calls 54→61`、`autodiff:with_grad` 的分配 `9→16`，其余未动）。
- 裁定：判据 ② 的原话改成「`nullable` 两条的 `expect_*` 一字不许改；`fusion_group` 的 golden 只许申报过的重录一次、理由必须落在树里」；理由那句已由 `60061aa241` 补进 `test/cases/modules/tensor/fusion_group_profile.py`（+5 行注释）。
- 块身份：`test/cases/runtime/block_identity.py` + `feat/runtime/block_identity.plan.toml`（`[PASS] runtime.block_identity.a_body_names_its_content`，`block_body` 3/3）⇒ 已有钉住的用例。
- `iv-region-port` 的 Debug 半边：未复核：主机无 Debug 产物（`out/debug` 里 `camel` / `libcamel.so` / `build-info.json` 全缺，`RUN_EXIT=4`）；Release 快层新增红 0（`fail: 0`、`probe/` 在红表 0 行）。除非决策者批一次 Debug 构建，这条只写"未复核"。

## 2026-12-01 Debug 构建（决策者 `D-1201-072 ④`）

- **编排**：`camel-remote.ps1 -Config Debug -Tier debug -Plan test/plans/debug -Jobs 8 -QueueOnTreeLock -SlotWaitSeconds 3600` ⇒ `BUILD_EXIT=0`、build 211.4 s、`run exit 0`；产物留 `out/debug`，`[provenance] binary built 2026-12-01T09:17:10+08:00 | sha256 86f84ebca56d`。
- **`--tier debug` 全绿**：`[PASS] debug.view_escape_aborts 193.79 ms`、`[PASS] debug.view_escape_aborts_alias 221.04 ms`、`[PASS] debug.camel_pass_commit_checks_asked_by_the_build 976.21 ms`、`[SUMMARY] total: 3, pass: 3, fail: 0`。
- **判据 ④ 原文里的 `regions_ensure_refused` 这个仓里不存在**：扫 60 条 `lane/`、`dm/`、`seat/` 枝 `git grep -l 'regions_ensure' <ref> -- test` **0 命中**、尖上 `test/` 下 0 命中，只有本事项两处文字提到它 ⇒ **判据指向一个从来没落进仓的用例**。**真正的 Debug 专用 SIGABRT 用例是 `debug.view_escape_aborts`**（`test/plans/debug/view_escape.plan.toml`：`CAMEL_ASSERT_NOT_VIEW` 在 Debug 里 abort，Linux 上 `signal = SIGABRT`、`exitCode = null`），**已在这次 Debug 产物上通过**。
- **`feat/runtime` / `feat/opt` 的 Debug 读数待补**：第一次用 `-NoBuild` 跑出来的是 **Release** 产物（`binary built 08:50:47`、`sha256 ef749c566697`），按 `camel-remote.ps1:119` 只有 `-Tier debug` 才读 `out/debug` ⇒ 那两份**不算** Debug 读数；改为 `CAMEL_HOME=<tree>/out/debug node scripts/test.js … --tier fast` 重跑，判据是 `[provenance]` 里 `binary built 09:17:10`、`sha256 86f84ebca56d`。

## 2026-12-01 Debug 五条红的分诊（协调者摘要，原文取自 `sha256 86f84ebca56d`）

- **道具**：同一棵树 `3ae12cdec42e`、Debug 产物 `binary built 2026-12-01T09:17:10` / `sha256 86f84ebca56d`、`tier fast`、`jobs 8`。`feat/runtime`：`total: 37, pass: 36, fail: 1, killed by a signal: 1`；`feat/opt`：`total: 1211, pass: 538, fail: 4, killed by a signal: 3`。同一份产物上 `--tier debug` 三条全绿（`total: 3, pass: 3`）。
- **分类结果：2 条口径、3 条真缺陷（2 个根因）**——不是"5 个缺陷"，也不是"环境问题"。
  1. `runtime.invariants.node_body_of_a_node_without_one_is_refused` = **只在 Release 成立的钉子**。Debug 吐 `Camel Debug Assertion Failed` @ `graph.h(1082)`、`Expression : n != nullptr && n->hasPayload()`；条目期望 `GUARD` 的三句。`ASSERT` 在 `GUARD` 之上、`NDEBUG` 下为空 ⇒ Debug 先 `abort`。两构建都按设计 `abort`，**不是实现错**。
  2. `commit_checks.camel_pass_is_asked_when_the_build_asks` = **只在 Release 成立的钉子**（不是 signal）。四条 `output does not contain 'CAMEL_CHECKS …'`；`stderr` 只有一行 `Pass 'opt::cse' returned a program whose call site reaches past the type it declares …`。checks build 自己先问，`asks=0` 的输出必然不出现；`debug/` 那条钉 `asks=1`，**期望互斥**。
  3. `analysis.parallelism.fvm` = **真缺陷**（Release 看不见）。`expected exit 0, got signal SIGABRT (rc=134)`；`Camel Debug Assertion Failed` @ `common/tree.h(66)`、`node->parent_ == nullptr`、`Node already has a parent` ⇒ 同一个 `Load` 节点被挂两个父亲。
  4. `opt.rewrite_application.abandoned_leaves_nothing` = **真缺陷**。`Camel Invariant Violation` @ `runtime/draft_undo.cpp(712)`、`Guarantee : rollbackTo leaves the draft the mark found`、`Reading : … (mark at 3 node(s), draft at 5); a write of that class went round its hook`。
  5. `opt.savepoint.rewrite_and_round` = 同上、**同一根因**（`mark at 7, draft at 8`）。
- **连带事实**：`camel-remote` 不转发 `--build`（`--tier fast × Debug install` 无拼法；`CAMEL_HOME` 写死 `out/latest`，`--tier debug` 又强制只选 debug 层）⇒ 这五条原文只走一次例外路径取得，指纹两次一致。
- **去向**：①② 需要计划格式"按构建限定/多句之一"字段（元层）；③④⑤ 各开一项（`tree.h(66)`、`draft_undo.cpp(712)`），冻结后修；冻结页 §四 第 5 条已按上表改写，禁止笼统写"5 个缺陷"或"环境问题"。

## 2026-12-01 批 A 落地（合并位读数，不是新读数）

- 批 A（基 `6008fd71a8b6`）进尖，tip `60a9c775eccc3c3822c4526ea87f889a930c1616`；本事项的 W6 量具（`lane/case-study-commit`）落地为 `9df9e52931ce`，**这一笔同时带着两页生成物**：`docs/stdlib-reference.md +104`、`docs/reference/camel-for-ai-stdlib-signatures.md +11/−5`——它们是`声明变了、页没跟着重生成`的真修复，不是绕过闸。
- 批读数 `merged 6 / builds 1 (22.4 s) / reading 25 plan(s), 1 red, 0 new / pushed yes`；1 红是基线。


## 2026-12-01T12:45:00+08:00 `draft-undo-audit` 三格齐（Debug 那格已取到），且它已在尖上

**① Debug 两条红转绿 —— 成立（同一棵树、同一份 Debug 产物形态，先红后绿）**
- Debug 产物：本地车道树 `lane/draft-undo-audit @ e3cee818e2`（`build-info.json`：`"config": "Debug"`、`"tag": "debug"`、`"revision": "e3cee818e2…"`、`"dirty": false`）；因本机缺 `python312_d.lib`，按 CMake 自带开关关 python/pyplot（选项写在 `.gitignore` 忽略的 `.camel-opts.json`，不进树、不改构建规则）。
- **红**（旧判据 + 新探针，`sha256 b173106509df`）：`total: 3, pass: 0, fail: 3`、`exit 3`，stderr 原文 `Camel Invariant Violation: … Guarantee : rollbackTo leaves the draft the mark found`（`draft_undo.cpp(731)`），两条逐字相同 ⇒ 与冻结夜那份 Debug 红（`draft_undo.cpp(712)` 同一句 `Guarantee`）**同源同形**。
- **绿**（还原为本枝改动后重建，`sha256 5babb951bc4e`，同一棵树、`dirty=false`）：`pass: 3, fail: 0`、`exit 0`；另 `test/plans/debug --tier debug` ⇒ `total: 3, pass: 3, fail: 0`。
**② Release 不退化 —— 成立**：`feat/opt -Tier fast` `total: 1215 / pass 546 / fail 0`；枝面 `-AsMerge` `total: 7590 / pass 4503 / fail 1`，唯一红是 `promotion-105` 表里那行，**新增红 0**。
**③ 新探针会红 —— 成立（两向都试）**：旧判据 + 新探针 ⇒ `SELFCHECK clean verdict=nodes FAIL`；临时泄漏活节点 ⇒ 同红且 `class=nodes hook=run verdict=nodes FAIL`；还原 ⇒ `[PASS]`。④ `plan-fields findings=0 delta=+0 ratchet=ok`。
**口径（必须随读数一起引用）**：这一轮的 Debug 产物是**关掉 python/pyplot 扩展**的形态，**不是宿主那份完整形态**；三个用例都不 import python、断言在 `draft_undo`/selfcheck 一侧 ⇒ **足以判"两条红是否转绿"，不足以当"整份 Debug 产物健康"的读数**。
**意义**：它已在尖上（`lane/draft-undo-audit e3cee818e2 → 210c5c168076`，随 `poison-stress` 那批落）⇒ **Debug 那 127 条里 `draft_undo` 那一族的 2 条应当已经消失**，冻结后按断言归根时以新尖为准重采。
