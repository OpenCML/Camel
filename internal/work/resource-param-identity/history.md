# 一个形参的资源身份：量体按 index 合并、resource_semantics 按三元组认，两套规则要并成一套

## 2026-12-04T21:11+08:00 协调者：阶段

立项，当前阶段：设计。

## 2026-12-04 夜（协调者）

- 2026-12-04 21:35（协调者） **来源**：`lane/cc-eval-readings-multi-resource-signature`（`2f9a9f1010`）补“同一形参两种资源”的诊断时，实测撞到一件事：**前端这条路上“一个形参两种资源”到不了那个诊断**——量体在 `builder_resources.cpp:82 uniteReach` 按 index 合并、类不同并成 `Unknown`；`:241 addParamUse` 也按 index 合并、第二个名字直接丢（`found->name` 只在空时才填）。所以 `measured.params` 里每个形参最多一条。
- 2026-12-04 21:35（协调者） **与此同时 `resource_semantics` 侧按（形参、ResourceClass、资源名）三元组认 `ParamUse`**（`covers`/`paramUseBefore`）⇒ **同一件事两条身份规则并存**，一条按 index、一条按三元组。
- 2026-12-04 21:35（协调者） **决策者裁定（`D-1204-290` ③）**：单开本卡；**不是放宽边界**，是把身份规则并成一套。**第一步必须先答一个问题**：语言里一个形参**能否在不同路径上带两种（类, 名）**——能，量体就按三元组各记一条、同一条内只放宽 mode；不能，就把“一个形参至多一条 use”写成**断言**，`resource_semantics` 那边退回按 index。**两条路只取一条，身份规则全程一份。**
- 2026-12-04 21:35（协调者） **多资源签名那笔按“规则一致、零行为变化”收**（同一裁定）：`builder_diagnostics.cpp:806-812` 一处三元组比较照落，交回里附“今天在 `.cml` 层不可观察”的实测证据（`func f(a: Stream, b: Stream)` 只点一个名是对的；同一形参两种资源名写不出来）。
- 2026-12-04 21:35（协调者） **优先级**：在 `opt-impl-bodies` 之后；开枝前先在 history 写清第一步的问答结论。
- 2026-12-04 21:50（协调者） **等闸位，不派车道**：决策者 `D-286` ② 定“除 `opt-impl-bodies` 那一条，其余新活等 `lane/` 未合回落到 20 以下再开”，现未合 63 条。本卡排在 `opt-impl-bodies` → `slow-cases` 之后，闸位一到就开。
- 2026-12-04 23:1x（协调者） **本轮仍不派车道**：插件提醒“空槽 3 个、这两件事项没人经手”，但**分支闸仍在**（`lane/` 未合 32 条，决策者 `D-286` ② 定“除 `opt-impl-bodies` 一条，其余新活等未合回落到 20 以下”）。所以这两件**继续等闸位**，不占槽；闸位一到先开 `resource-param-identity` 的第一步（先在 history 写清“一个形参能否在不同路径上带两种（类,名）”的结论），再开 `prl-element-grain`（它要先并 `internal/reports/cc-prelim/readings-1204/element-grain/README.cn.md` 那页进 integration）。
- 2026-12-04 23:5x（协调者） **第一步的问答结论（只读，未起构建，`lane-kinds-oper` 交回）**：**A＝“能”，但只有一条路，而且全库 0 例。**
  - **唯一写法**：一个**句柄类型的 `var` 形参**同时（a）被交给 clause 里**点了**这个形参的 callee ⇒ 记 `(Handle, "state::Ref")`，（b）被交给 clause **不点**形参的另一个 callee ⇒ 声明侧 `gct/builder.cpp:1428-1441` 补那条 `(Variable, "")`；量体在 `addParamUse`（`builder_resources.cpp:253-260`）把两条并成 `(Unknown, 先到的名字)`。
  - **2026-12-04 23:5x 机制更正（`lane-kinds-oper` 读 `test/plans/feat/modules/resources.plan.toml:68-72` 后提出，我采纳）**：`(Variable,"")` **不是**“给 cell 赋值”产生的——那里的钉住文本是“a `var` parameter is a value handed in and handed back: the body that writes it reaches nothing outside itself”（`RESOURCES footprint bump result fresh` / `countdown none`），即 body 写 `var` 形参**到不了外面**。所以 `(Variable,"")` **只从声明侧来**：有 clause 却没点这个 `var` 形参时补的那条。
  - **反方向写不出**（每条都读到行）：形参被命名时（类,名）**由形参类型定死**（`src/compile/src/gct/builder.cpp:1342-1353`，句柄→`Handle`+`handleResourceName`，非句柄→`Object`+空名）⇒ 同一形参写不出两个句柄名；同一形参在 `uses` 里写第二次**不报错、直接 `continue`、连 mode 都不并**（`:1354-1361`，而相邻 ambient 分支 `:1397-1403` 是并 mode 的——**不对称**）；`var` 形参在 clause 里被命名被 `SemanticDiag::VariableInUses` 拒（`:1336-1341`），**除非类型是句柄**——这就是上面 `h` 合法的原因。
  - **为什么没暴露**：`var` 形参全库都是值类型（`grep 'var \w+ : (Ref|Graph|Node|Op|Region|Tag|TypeRef|Draft)' --include=*.cml` 0 命中），这条路径**语言可写、库里没人写**；量体的 `Unknown` 兜底正好把它吞了。
  - **旁证（支持走 B，而不是 C）**：检查侧本来就按三元组认——`covers`（`src/kernel/core/resource_semantics.cpp:651-663`）逐条比 `(index, cls, name)` + `coversMode`；**记录侧三处仍在按 index 合并**：`builder_resources.cpp:229-261 addParamUse`、`:77-132 uniteReach`、`resource_semantics.cpp:541-560 signatureOf`，加运行期 `src/kernel/runtime/resources.cpp:1582-1598`（**它连 `Unknown` 都不标**、静默保留先到的 (cls,name)，与编译侧不一致）。
  - **B 的改动面（11 项，方向定了才动）**：编译侧 1/2/3/4（`addParamUse` 合并键、`uniteReach`、`gct/builder.cpp:1354-1361` 重复 entry 改“同三元组并 mode／不同三元组报声明错误”、`:1429-1441` 的 `known` 判定）；kernel 5/6（`signatureOf`、`resources.cpp` 运行期）；连带 7/8/9（`toString` 的 `uses #0` 显示、`resourceKeysOf` 顺序键 `p{index}`、`draft_inline.cpp:972-996` 重编号）；头文件与文档 10（六处“一形参一条”的注释）；搬运点 review 11。
  - **C 的备选写法**（若探针翻盘）：把 1/2/5/6 四处合成一条断言（同一 index 出现不同 (cls,name) 是内部不一致），`resource_semantics` 退回按 index 认（`covers` 去掉 `cls`/`name` 比较），并把 `gct/builder.cpp:1354-1361` 的静默丢弃改成诊断。
  - **三条待验探针（要构建机，等窗口批跑；探针文件已放 `D:\Temp\cw-tip` 的 untracked，仓库零改动）**：① 编“同一 `var` 句柄形参交给 `g`（clause 不点形参，出 `(Variable,"")`）与 `hh`（clause 点形参，出 `(Handle,"state::Ref")`）”的程序，看签名打印是一条（撞 `Unknown`）／两条／编译期报错；② `std::gir` 看实参的 Norm 输入是 **Port** 还是 Gate/load（不成立 A 翻回“不能”，依据 `builder_resources.cpp:434-442`）；③ clause 点形参而声明侧补了 `(Variable,"")` 时是否报 `UsesPromiseViolated`。
  - **只记不修的三条缺陷**：① `gct/builder.cpp:1354-1361` 静默丢弃 + 不并 mode（与 `:1397-1403` 不对等）；② `resources.cpp:1582-1598` 不标 `Unknown`、保留先到 (cls,name)；③ B 落地后 `toString` 在两条同 index 时打成 `uses #0, var #0`（同一个 index 两种类，显示口径要先解决）。`uses x, var x` 的 mode 丢失也只记不修。

- 2026-12-05 00:1x（协调者） **探针读数（`lane-kinds-oper`，broker 修好后跑，8 条 entry）：判读反转——A = 能，且不是“量体吞掉”而是真相遇。**
  - **决定性一条 P8**：`calibrate(var r){ return state::get(r) }` 外层若写 `uses var r, var console` **不报错**（形参条目 `(Handle, state::Ref)` 被 `uses var r` 覆盖）；而 `f(var r){ get(r); g1(r) }` **不被覆盖**，唯一一条 `UsesPromiseViolated`（`0x030001F1`）在 `35:1`（`caller_f: return f(r)`）⇒ 同一 index 上确有两条不同 `(cls,name)` 的记录，`addParamUse`（`builder_resources.cpp:241-261`，同 index 合并）把它们并成 `(Unknown, "state::Ref", RMW)`。
  - **读数原文**：P1/P6 的签名都只打 `(var r: Ref<int>) => int uses var r, var console`；P2 `RESOURCES footprint f rmw variable norm 0 whole; rmw ambient console; result fresh; external`、`footprint hh read handle state::Ref norm 0 whole`；P5 `footprint f rmw handle state::Ref`；P7 `footprint f read handle state::Ref norm 0 whole; rmw variable norm 0 whole; rmw ambient console`；P3 `does not keep its resource promise … (UsesPromiseViolated)`。
  - **显示当场失真（缺陷③坐实）**：类型打印器按**形参名**打、`sem::toString` 按 `#index` 打，两者都不带类 ⇒ “同一 index 两类”在输出里看不见。
  - **“声明侧写不出两类”这半仍成立**：clause 点了该形参即把 `gct/builder.cpp:1429-1432` 的 `known`（按 index）置真，`:1436-1440` 的 `(Variable,"")` 被挤掉；`(Variable,"")` 只从声明侧来（P2 `footprint g1 result fresh` 证明体的测量里没有 var 形参）。所以“两类同处”只出现在**无 clause 的函数被测量**时，而这样的签名任何 clause 都覆盖不了。
  - **两条新缺陷（不在本卡修，已记 backlog）**：① `C-1204-105` 串联调用**丢第二个 use**（`g1(r)` 后再 `hh(r)`，`f` 只剩 `rmw variable norm 0`，`hh` 的 handle 读没进签名；`walk.ports.find(operand)` 落空、`builder_resources.cpp:434-442` 丢弃，只剩 `noteValueTouch`）——callee 若写盒子则调用者签名漏写，correctness；② `C-1204-106` `Ref` 作 `var` 形参传再读触发 `state/module.cpp:106 RefBox::boxOf` 的 `!handle->disposed()`（8 条 entry 5 条被 signal 杀），与 `exec_plan.cpp` 的释放点问题同族。
  - **状态**：本卡仍在“设计”阶段，**不开枝**（分支闸未合 34 条>20）；A 的判读已足够落笔，9 处改动面见上一条记录。

- 2026-12-05 00:3x（协调者） **决策者 `D-1204-332`：`C-1204-106` 并进本卡作第二步。** 它与 `C-1204-105` 是**同一条规则的两个落点**——“把变量交给 `var` 形参，传的是调用者的槽（设计原则 `:823`），这次调用是该变量的一次使用，变量身份不因交接而变、之后的读仍是同一个值”；**签名侧**（`builder_resources.cpp:434-442` 的 `walk.ports`）与**释放计划侧**（`exec_plan.cpp:1415 planRefRows` 与喂它的 `ValueUses` 的 `usesAt`）必须按同一条认。
  - **第一步**（在做）：立起 `(形参, 类, 名)` 与“`var` 交接不改身份”的判据（`C-1204-105` 的最小复现 + A 的合并键三元组 + `toString` 带类），修前红/修后绿各贴原文。
  - **第二步**：按判据改 `usesAt`/`planRefRows`；**不动 `GiveBack` 的“末次使用”语义**（设计原则 10.5 定版）。机制：`main` 在 `state::ref(3)` take 一份 hold，`hr(x)` 被当末次使用 ⇒ `GiveBack` 落调用处 ⇒ `1−1=0` ⇒ 返回即 `dispose()`（`foreign.cpp:169-191` 唯一置真点），下一行撞 `module.cpp:103` 的 `!handle->disposed()`（发布构建也活着，主机 `SIGABRT rc=134`）。
  - **用例收进仓库**：`min_var.cml`（四后端都跑）+ 五个对照组（`min_plain`、`min_var_readfirst`、`min_var_alias`、`min_var_nowrite_after`、`min_var_readonly`），它们把“只与 `var` 交接有关”钉住。
  - **守卫文案**在第二步一并改：`state/module.cpp:103` 只说被违反的事实（盒子在最后一个持有者交还之后又被读），不猜原因、不点 LOOP 那条路。

- 2026-12-05 21:30（协调者） **停在设计第一步、等决策者裁**：第一步的问题是“一个形参能否在不同路径上带两种（类,名）”，**这是语言层面的问题，车道读不出来**。已报决策者，问句与**两种落法**一起给出：能 ⇒ 量体（`Builder::addParamUse` / `uniteReach`）按三元组各记一条、同一条内只放宽 mode；不能 ⇒ 把“一个形参至多一条 use”写成**断言**、`resource_semantics` 退回按 index 认。**两条路只取一条**，身份规则全程一份。事项**不换手、不开枝**（`branches = []` 保持），等答复后第一步有了结论再开枝；停留超时按“等裁”处理，不是无人做。
- 2026-12-05 22:07（协调者） **催办（事项停留超一天）**：本件仍停在与负责人之间那一步——“**一个形参能否在不同路径上带两种（类, 名）**”是设计问题，只能由负责人/决策者裁；两条落地选项（A：按路径分化、同一形参带不同（类,名）；B：坚持一形参一（类,名），遇到需要分化的调用点在调用点复制形参）已列在上一行，`branches = []` 未动。**本轮再次用 `oversight_tell` 点给决策者要一句话**；他裁之前不开枝、不写代码（`铁律 1`：按默认开工，但默认不能替他定设计）。
- 2026-12-05 22:50（协调者） **裁决到：B**（`D-1205-065` 末段）。**身份一律按（形参号、类、名）三元组**，记录侧与检查侧同一套；**同一三元组并 mode，不同三元组各记一条**（探针已证同一形参确有两种：`var` 绑定本身与它指向的 `Ref`）；按 index 合并成 `Unknown` 的三处与运行期那处都改；**签名与类型打印带上类**（免得同号两类看不出）；`uses` 里同一形参写两次，同三元组并 mode、不同三元组报声明错误。已派 `lane-editview-commit` 的 `task-718`（排在变换骨架 `task-728` 之后），11 项改面逐项落地并给三条三元组读数。- 2026-12-06 04:35（协调者） **插件报“设计事项停留超一天（1d6h）”，复核后不改判**：本事项 `owner = "decision-maker"`，属他的设计流（`铁律 33`：设计事项不派车道，协调者再写一份就是第二份真相）。**当前的定稿判据仍是他 `D-1205-065` 末段裁的“身份按（形参号、类、名）三元组”**；协调者这边能做的只是只读核查（引用、与代码是否一致），结论交回通道。⇒ **不派新车道、不写 `docs/`，等他的设计定稿**；若他改裁决，改的是记录侧与检查侧同一套。
- 2026-12-06 06:45（协调者） **插件再报“设计超一天（1d9h）”，处置不变**：本事项 `owner = "decision-maker"`，`branches = []`，等的是他设计定稿（`铁律 33`）。当前定稿判据仍是 `D-1205-065` 末段的三元组规则；协调者这边只做只读核查、结论走通道。**不派车道、不写 `docs/`、不催第二遍**。
- 2026-12-06 07:40（协调者） **插件再报“设计超一天（1d9h+）”，处置不变**：本事项 `owner = "decision-maker"`、`branches = []`，等设计定稿（`铁律 33`：设计过程不派车道、不做第二份真相）；协调者只做只读核查、结论走通道。**不派车道、不写 `docs/`、不催第二遍**；设计页若变了，协调者这边按 `history` 里的判据跟。

## 2026-12-06 08:25 协调者：阶段

"设计" → **开发**。**裁决早已有**（D-1205-065 末段：身份按（形参号、类、名）三元组，记录侧与检查侧同一套）；**落地项 	ask-718 已被删除**（	eam_task_get 返回 status: deleted），所以本事项不是"等设计"，是**裁决已定、落地缺经手人**。处置：本阶段改为"开发"，按 	ask-718 原判据重派给 lane-editview-commit（11 项改面 + 三条三元组读数 + 受影响计划不新增红）；设计页不再等，若决策者改裁决则改的是同一处。

## 2026-12-06 09:20 协调者：前提更正（`task-718` 不是没落，是早落了）

本节前面几行说“裁决一直没落地、在等设计”**与树不符，现更正**：`0a729100f7`（2026-12-05，“A var parameter carries the place and what its cell holds”）**已在 integration 里**，把 `D-1205-065` 末段的三元组规则落到了记录侧与检查侧，并收了七条用例（`resources/var_handle_identity`、`…_signature`、`…_promise`、`…_clause`、`…_two_writes`、`…_declaration`、`…_object_cell_promise`，`test/plans/feat/modules/resources.plan.toml:355-482`）。11 项里 1/2/3/4/6/7/10 已在 `0a729100f7`；`lane-editview-commit` 的 `task-749` 落的是**收口**：① 顺序键 `p{index}` → `p{index}:{cls}:{name}`（一个形参的“格”与“格里的句柄”原本共用一个键，会把两个资源当一件东西排序、给两个不同资源连顺序边）；② 四处重建子句只按 index 排（`operator==` 逐成员且对顺序敏感、mangle 按序写）⇒ 改三元组排序：`resource_semantics.cpp:582`、`draft_inline.cpp:997`、`defunctionalize.cpp:383`，并删 `gct/builder.cpp` 里补 `(Variable, "")` 之前那次只按 index 的排序。分支 `lane/resource-param-identity @ 5e2520fed5`（基于 `3912ad958d`，5 文件 +51/−9，porcelain 0）。**三条三元组读数全绿**（两种各记一条、mode 各自对；同号两类在签名里可辨；同三元组并 mode、不同三元组落既有 `SemanticDiag::VariableInUses` 0x0300020D）。**输出文本零变化是量过的**：同程序同用例改前改后逐字相同；`feat/compile/ref.plan.toml` 无 `std::gir`、全库 0 例 var 句柄形参 ⇒ 无 DOT golden 会动；`git grep 'K[0-9]P' test/` 空 ⇒ mangle 无钉。**计划层读数（逐名比 / `-AsMerge`）本轮量不出来**：宿主 `~/camel-work/bin/host-tokens.sh`（mtime 12-06 06:29）**没有 `lease)` 支**，11/11 `[NOTOKEN]`、`RUN_EXIT=2`（不是绿也不是红），三次重跑同一现象 ⇒ 等装机（正在做）后由同一车道补。

## 2026-12-06 13:05 协调者：代码已落尖，读数的缺口是工具缺陷

`lane/resource-param-identity` 已在八车批（`mb-b114`）里作为 `c3055b4597` 合进 `5b05e1ed6453`（六车之一），即 `5e2520fed5` 那笔三元组排序/重建子句改动**已在 integration 上**。本条 09:45 记的"计划层读数本轮量不出来"（`11/11 [NOTOKEN]`）此后也未补——原因仍是取票坏（`D-1206-68`：宽度 >1 的 run 在池空时也拿不到票），**不是代码有疑点**。判词：本事项**代码侧完成**，读数待取票修复后由合并位的整层晋级一次覆盖；不再派新车道。

## 2026-12-06 15:00 协调者：停留上限复核（逐件判，不新开分支）

代码侧完成（`c3055b4597` 已在 integration）；**读数缺口的原因已消除**：票池缺陷（宽度 >1 拿不到票）随 `0493670b84` + install 修掉，本事项的四条读数**由装后第一次整层晋级按名覆盖**，不另派车道。若晋级读数里出现本事项相关新红，再开修复车道。

## 2026-12-06 17:16 协调者：结项（已合入、读数由整层晋级覆盖）

插件按“6h16m 无新提交”点名为超停留上限，逐件复核后**结项**，不再派车道、不再要读数：

- `1ab937af98`（"One order for a parameter's resource entries, and a key that names the resource"，2 文件 +22/−3）**已在 `origin/integration` 里**：`git merge-base --is-ancestor 1ab937af98 origin/integration` exit **0**，出现在 `c3055b4597 Merge lane/resource-param-identity into integration`；`git rev-list --left-right --count lane/resource-param-identity...origin/integration` = **0 ahead / 108 behind** ⇒ 分支上没有任何东西还没合。
- **读数由整层晋级覆盖**：147（尖 `70455175e3`，`fast` 层 7996 测试）正在跑，本事项相关的三元组/顺序键用例都在该层里；**若出账出现本事项相关新红，按“失败用例 + 改动文件”归回来再开修复车道**，否则不再单独要读数。
- **结项口径**：本事项“代码侧完成 + 读数由晋级覆盖”，从“在做”移出；分支 `lane/resource-param-identity` 与工作树都不再有活的经手人（`git worktree list` 无挂载），**分支留本地、不删（无交付风险，等下次清枝时一并处理）**。

