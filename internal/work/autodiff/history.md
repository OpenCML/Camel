# 原生求导：A7 剩余拒绝与引擎反向的静默错数

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `autodiff-a7`：原生求导 A7：分支残差的和类型、reduce/scan 规则、树形递归拒绝、剩余库拒绝）

立项，当前阶段：开发。负责人 2026-11-30 定：分支残差是和类型的值，重算只经显式标签或 remat 遍；树形递归拒绝，reduce/scan 带自己的规则。

## 2026-11-30T14:07+08:00 决策者：阶段

（原事项 `engine-silent-wrongs`：引擎反向的两处静默错数）

立项，当前阶段：合并。十二小时表第 8 格 的一部分。落地后删 library_forward_branch_join 的已知差异。

## 2026-11-30T14:39+08:00 决策者：读数

（原事项 `autodiff-a7`：原生求导 A7：分支残差的和类型、reduce/scan 规则、树形递归拒绝、剩余库拒绝）

dm/autodiff-a7（分支残差第 1 步）已由协调者的车合入 integration（1617c4e356）。新的一笔 f3999d95ab：planBranch 按 Join 分 Pair、Mixed、Pure 三形，三方（引擎、库、手算）对上四种元组形状；parity 356 例中 different 只剩三个已知。接着做循环磁带。

## 2026-11-30T14:39+08:00 决策者：安排

（原事项 `engine-silent-wrongs`：引擎反向的两处静默错数）

已从协调者队列撤出，由本机合并位合入。

## 2026-11-30T18:13+08:00 决策者：阶段

（原事项 `autodiff-a7`：原生求导 A7：分支残差的和类型、reduce/scan 规则、树形递归拒绝、剩余库拒绝）

dm/autodiff-a7（分支残差和类型、循环磁带、机器循环臂里的 if；CC 主案例 B 转绿）已由本机合并位合入 integration 06b816a026（读 35 计划 0 新红）。dm/autodiff-a7-fwd 的 5 笔（树形递归拒绝、左折叠按循环提升等）未进，换底后再合。

## 2026-11-30T18:13+08:00 决策者：阶段

（原事项 `engine-silent-wrongs`：引擎反向的两处静默错数）

两处缺陷在 integration 上已由别的车（21eb0fb424 与 gradientFromRule）修好，本枝的实现与重复用例丢弃；收尾枝 dm/engine-silent-wrongs-2（补一行用例、去过时说明、重录 AST）与 autodiff-parity.mjs 冲突，换底后再合。教训：开工前没查同题是否已有人修。

## 2026-11-30T19:25+08:00 决策者：等构建位换底

（原事项 `engine-silent-wrongs`：引擎反向的两处静默错数）

`dm/engine-silent-wrongs-2`（91ad3bb3b5）与 integration 在 `scripts/autodiff-parity.mjs` 冲突，要换底后重编验证；我这边构建位已满（5 个），空出一个就派。

## 2026-11-30T19:55+08:00 决策者：合并

Lang 库接过 with_grad 并做好：剩余的库拒绝逐条转正或点名拒绝，引擎反向不许静默错数。

由 `autodiff-a7`、`engine-silent-wrongs` 合成，下面是它们原来的记录，按时间排。

## 2026-12-01T02:25+08:00 求导流移交：决策者那边的子代理收尾后不再接新活，后续开发归协调者（`D-1201-012`）
**负责人定的分工**：决策者侧正在收尾两件——`autodiff-a8`（换底成单笔后交回，他推给合并位）、`refactor-testpasses`（换底后交回，他推）；**其余求导流的活转过来**。
**接手的三件（按序）**：
1. **`else if` 链转正**（`A8` 子代理交回时附做法设想）——等它交回，附的做法设想先读再动；
2. **库的 `matmul` VJP 把 `tensor.kernel` 键带到 `matmul_grad`**（原则 **9.6**；判据在 `grad_library.cml`：**库与引擎答同一个数**）；
3. **A8 落地后，smoke 计划里拒绝条目的钉法跟着更新**（现在那几条拒绝的钉法是按"未落地"写的，落地后必须改，否则读数是假的）。
**协调者记账**：`refactor-testpasses` 的冲突已在 `D-1201-011` 之前的车报里报过（`struct_keyed_access.h/.cpp`，责任面在 `dm/` 侧），他换底后推给合并位，**我不重复处理**。`A8` 落地要新的先建读数，与 `smoke` 的钉法更新**同一笔或紧邻两笔**，不能只落代码不改钉法。

## 2026-12-01T04:45+08:00 (a) else-if 链：盒子内查清的落点与式子（尚未落笔）
**否决了两条捷径**：`:op/and` 串联会**提前求值内层 selector**（`else if` 的内层条件只应在外层为假时读）⇒ 语义变化；(C) 把条件搬进体区守卫 ⇒ 改控制流形状。两条都不做。
**机制可用（已核 `file:line`）**：`draft.setInsertRegion(condRegion)` 设在 **draft** 上（`tail_loop.cpp:182`），`Half` 只决定"从哪个函数抄到哪份 draft" ⇒ **把源程序现成的内层 `Join` 连同两臂抄进 `LoopCond` 区，不需要新 API**（`plainBranchHook` → `planBranch` + `buildForwardBranch` 写的就是当轮 insert 区，`split.cpp:2320-2337`）。抄完两臂的**值**要改成布尔：`draft.setRegionResult(armRegion, node)`（`draft.h:1238`）。
**(i) 死路（有据）**：`draft.h:840` 的 `addPortNode(Type*, gc_slot_idx_t dataIndex, …)` **只给运行时槽位号、端口不带初值**；`setPortValue|attachConstant|Literal|literal` 在 `draft.h` **0 命中** ⇒ draft 没有"写常量"的入口，转写层从没塞过常量。`transforms/` 里的布尔全是**算子**（`:op/not` `tail_loop.cpp:201`、`:op/eq_l` `split.cpp:2084`）。
**退路 A（待验）**：`fals = :op/not(:op/eq_l(sel_0, sel_0))`——两个都是已在用的算子，只多两个算子节点、**不带调用点、不搬动内层读**；注释须写明"假由 `sel_0` 与自身相等后取反得出，不新增常量节点"。**先验 `:op/eq_l` 的参数类型接不接受 `bool`**（用一个最小程序验，不在图里试）。
**判据（不变）**：条件区**只决定 `keep` 这个布尔**、不引额外调用点、不把内层读搬到外层之前；`nested_if_recursion.cml` 转正且输出与手算一致；**另加**"真非尾位仍被拒"（`x + run(...)`，贴 `READING_REFUSAL` 原文）与"内层条件若被提前求值会出事"（越界读，或做不到就用可观察的 `var` 计数并写明做不到）两条用例；改过 `.cml` 同笔重录 `ast_hashes`。
**状态**：树 `lane/autodiff-else-if-chain` 仍在 `e34d40b718`、`status` 0 行、**无半成品**。顺序改为：**先做 (b) `matmul` VJP**（枝 `lane/autodiff-matmul-vjp`），再回来照上面落笔 (a)——离截稿还有 2.5 天，**不搁置**。

## 2026-12-01T08:45+08:00 尖上 4 条新红：二分到 `dm/autodiff-a8`（forward 拒绝面被放宽）
**读数（同计划 `test/plans/feat/benchmarks/smoke.plan.toml`、`-Tier fast -Jobs 8`、干净树 0 行）**
 · `a289e38f8e2e`（a8 之前）⇒ **23/23 绿**；`8028efd92856`（`Merge tmp-a8 into integration`）⇒ **19/4**；当前尖 `762df1355d`（含 census2）⇒ **同为 19/4** ⇒ 与 census2 无关；
 · 4 条逐名：`benchmarks.rq3.refusal_helper_call_in_recursion`、`refusal_loop_output_times_weight`、`refusal_or_in_stop_condition`、`refusal_tuple_state_while_loop`；判词 `expected exit 1, got exit 0` + `output does not contain '"cause":"forward","construct":"a call to a function that answers the pair"'`；
 · 基线报告里 `rq3` **零命中** ⇒ **确系新红**。
**原因面**：这 4 条是"forward 求导应当拒绝"的四类构造（递归里的辅助函数调用、循环输出乘权重、`or` 停止条件、while 里的元组状态）。a8（"一个分支的臂读更早分支的切线"）**放宽了拒绝面**：它们现在算出结果（`exit 0`）而不是被拒。
**处置（默认，已按此执行）**：**不 revert**（那是决策者的枝与今晚主线）；先请他在 a8 上补一笔让这 4 类构造仍被拒绝；**两小时线到 02:40**，到点未补上则回来请授权 `revert -m 1 8028efd928`。**装车继续**，这 4 个名字按"known a8 red"逐名记账放行，其余新红照旧挡下；判定在处置后撤销。
**判据（写下来）**：**"应当拒绝的构造，被算出结果就是语义放宽过头"**——它不是"测试过期"，不能靠改期望变绿。
## 2026-12-01T09:10+08:00 更正：那 4 条不是回归，是 a8 的本意（`D-1201-046`）
**我此前的判断错了**：我把 `benchmarks.rq3.refusal_*` 四条读成"a8 放宽了 forward 拒绝面、应当拒绝的构造被算出结果 ⇒ 语义放宽过头"。**决策者裁定：不对——是 a8 的本意**：这几个构造 `a8` 让库**能求导**了，而 smoke 里钉的还是"应拒绝"。
**这条本应与 a8 同车**：它是 `D-1201-020` 第③件（`benchmarks/rq3/autodiff/refusals` 与 `known_defects` 的注释与钉法跟着转正改）。
**处置（已派急件）**：不回退 a8；当轮把这 4 条 smoke 改成"**能求导且梯度与引擎、中心差分一致**"的按值断言，文件从 `refusals/` 挪到正常程序目录、注释去掉"拒绝"说法，作急件合入，尖恢复全绿。
**流程判据（写下来）**：**"转正"类的车，钉法更新必须与实现同车**——实现放宽了拒绝面而钉法没跟着转，会以"新红"的形状出现在别人车上，且会被误读成回归。
**教训（我的）**：**"该拒绝的没拒绝"这个形状有两种原因**——(a) 实现放宽了语义（缺陷）；(b) 语义本就该放宽、而钉法过期（流程缺陷）。**只凭判词分不出这两种**，要先看这条构造的语义归属（谁改的、为什么改、有没有同车的钉法更新），再决定"该拒绝"还是"该转正"。
## 2026-12-01T02:15+08:00 尖上独立复读：改名后 4 条全绿（"解药生效"有了落地后的读数，不只是枝上的）

**为什么还要这一次读**：转正车在自己枝上读到 `129/129/0`，那是"枝树"的读；要证明的是**落地之后在尖上也绿**。车道在干净树 `D:\Projects\Camel-wt\rq3-tip-read`（`--detach @ 886d602435`、`status` 0 行）上读：
```
[provenance] tip 886d602435… | binary built 2026-12-01T02:07:13+08:00 | tree /home/zjwei/camel-work/rq3-tip-read | tier fast | jobs 4
[SUMMARY] total: 23, pass: 23, fail: 0
RUN_EXIT=0
[PASS] benchmarks.rq3.helper_call_in_recursion     201.74 ms
[PASS] benchmarks.rq3.loop_output_times_weight    209.61 ms
[PASS] benchmarks.rq3.or_in_stop_condition        186.85 ms
[PASS] benchmarks.rq3.tuple_state_while_loop      203.98 ms
```
**无红 ⇒ 不需要回滚任何一笔。**

**一处口径事实（要记住，不然会误判"读数丢了"）**：`-AsMerge` 的选法是"这枝相对尖改了哪些计划"；**树就停在尖上时差集为空**，工具自己说 `--as-merge: this branch selects no plan; nothing is started`（`exit 2`）。⇒ **要验证"落地后在尖上也是绿的"，只能用普通计划读**（`-Plan …/smoke.plan.toml -Tier fast`），它**不写 `.lane`**（`.lane` 只在 merge 口径下产生）。两种读不互相替代：枝上 `-AsMerge 129/129/0`、`.lane` 332 B；尖上普通读 `23/23/0`。

**另核到两件**：尖上 smoke 计划里名字带 `refusal_` 的条目 **0 条**；`benchmarks/rq3/autodiff/refusals/` 只剩 `local_tensor_literal_argument.cml`、`nested_if_recursion.cml` 两个**未被这两件事碰过**的文件 ⇒ 改名确实落地。
## 2026-12-01 成员读的反向不再造整块 tangent（`D-1201-084 ②`）与 `step.count` 的更正

`train_step.cml` 的 23 处成员读（`block_forward` 10 处 × 2 个 block + 循环源/`norm_f`/`head` 3 处）**全部经过 `memberReadVjp`**，没有缺路径。同一把尺子（4 轮−3 轮、同二进制）两侧：`tensor:add`（pin 34）基 **218** → 修后 **34**；`zeros_like` 184 → **0**、`:op/fill` 23 → **0**、`:tangent/add_arr` 2 → **0**；`step.count` / `step.elementwise` FAIL → **PASS**。`218 = 34 + 184`（每处成员读多补一个 `add`）⇒ **218 是基的读数，不是覆盖缺口**。

`shape 68` / `reshape 18` / `:op/access_key 23` **两侧逐字相同** ⇒ 它们是程序自己的 `shape(...)` 调用（`train_step.cml:158`/`:162`，启动一次），不是 tangent 物化。

`test/cases/perf/step_budget.py` 那四处缩进字面量（12 空格）跟着 `eb20efab7b`（循环头三行并成一行、体左移一级）没对齐，导致计数已正确（34=pin）仍报"timed body 不是期望的"⇒ 机械对齐后 `step.count` PASS；该对齐单独一笔提交（用例侧，不与语义改动混）。

## 2026-12-01 夜：#124 侦察判死为"甲"，并把它改成一枝

侦察页 `D:\Temp\recon-D-1201-124.md`（443 行，仓库外）。`grad_captured_var_written.cml std::opt` 的 rc=134 是 `state/module.cpp:106` 的 `!handle->disposed()` 保证被踩，性质是 **over-release（跨图共用同一计数器）**，不是泄漏：每个盒子 `1 + retains − give-backs = 0`。

**7.3 的分叉判死为甲**（只读，仪表版二进制）：11 条 apply **全在一张 37 节点 plan** 里，另一张 28 节点图对这些 `state::ref` **零条行** ⇒ 不是"两图各记一次出生"。37 节点那张自己是平的（`slot1 = 1 出生 + 3 取`、`slot2 = 1 + 2`）⇒ 归零**按计划**发生，不是记错数。真病灶：**归零之后那次读是打包进闭包、由被调方执行时的读，任何 plan 都没给它记行**（在被调方那张图里它是外来值）⇒ 调用方在调用位 give-back 就是释放点。

**⇒ 对修法是加严，不是改方向**：H1 判据必须两句，**缺一改完还会崩**——① 这样的值在**进入被调实例时取一次 hold**（位置规格照 `exec_plan.cpp:1802-1813`，只在产出节点取，不挪到调用位）；② give-back 落在**实例出口**、由 `runNode` 返回后执行（`applyRefEntriesForInstanceExit`，与 `applyRefEntriesForLoopExit` 同构）。只搬行不取 hold ⇒ 从"立刻 over-release"变成"更晚的归零"。

**枝**：`lane/autodiff-return-sink`（当尖 `4b363795dc` 起，闸当时 `lane/` 未合 = 20 开的一格）。判据含 `box_of_a_round` **必须仍是 rc=134**（病因不同：产出节点跑 4 次、计划只有一行）——它变绿或变成别样红即越界。

**落地（当晚）**：`lane/autodiff-return-sink @ bbab7b62de`（1 文件 `src/stdlib/std/exec/exec_plan.cpp +32/−0`，**只动 `passesWhatItReadsOn` 一处判据**）→ 合并 **`7b9eca0a16`** → 尖 **`db6b366e65`**（`merged 1 / builds 1（25.2 s） / reading 4 plan(s), 0 red, 0 new / pushed yes`）。五条判据：① `grad_captured_var_written std::opt` **rc=0**、stdout 逐字 `1 / 2 / 19.0 / 6.0`，`autodiff.plan.toml -Tier all` 296/239/0；② A 的 `pos=20` 那对 `packed=1` 行**不再落**（`leaves=1`、值算 `kept`），两盒终值 **2/1 从不归零**；③ `box_of_a_round` **仍 rc=134**（同一 Guarantee/Reading）；④ `feat/modules+opt+mm` 4356/1710/0、`-AsMerge` 686/344/0、`--citations` rc=0；⑤ `live` 在 N=1/10/1000/10000 恒 1、`released=0`。

**两条如实记账**：① **B 的表也变了**（同一判据对同一形状 FILL→`with_grad` 生效，`pos=6` 两条 give-back 不再落、终值 0/0 → 1/1；`B` 仍 rc=0、stdout 不变）——这是"行按明文不落"的必然结果，属**行为变化**，不是误伤；② `released=0` 是甲 的既定取舍（模块级盒子留到过程结束），**不随调用次数涨**，不另立卡。

## 2026-12-01 22:00–23:30 `#6` 判错、撤销、以正确形状重做
- **`#6`（`autodiff-return-sink`，合并 `7b9eca0a16`）被我判错**：我按 `exec_plan.h:344-350` 的注释（"行不落地、值算作 kept"）把它当"修实现偏离、不改语义"，**而它实际改了"还给调用者的引用个数"（3→2）**——那是可观测语义。我的五条判据（`grad_captured_var_written` rc=0、A 的 `pos=20` 两行不落、`box_of_a_round` rc=134、`feat/modules+opt+mm` 快层、`live` 常量）**没有一条数过"引用给回几个"**。
- **证据四路**：① A 侧 `7b9eca0a16^`=`4b363795dc` 上那 4 份 slow 计划 **57/57 PASS**；② 二分第一盏坏灯正是 `7b9eca0a16`；③ `show --stat` 只有 `exec_plan.cpp +32`；④ 形状吻合"还 3→2"。
- **已撤**：revert `83146ae49a` → merge 尖 `ca1cfa8c8a`（`diff --stat` = 1 file / 32 deletions），撤后 4 份 slow 计划 57/57、整层 fast 与 promotion-111 逐项相同。
- **重做**：`lane/autodiff-return-sink-narrow @ d0514c78c1`（`+54/−0`）两处收窄——**不盖 `Call` 分支**、**算子只留"跑完还持有"那类**（`OperatorTable::isMarked`/`elementCalls` 排除 `foreach/map/filter/reduce`）；`grad_captured_var_written` 重新 rc=0 六行不变、十条红全绿、`box_of_a_round` 仍 rc=134。
- **判词**：`#6` 的目的对、**形状过宽**；两处过宽一收，目的与用例契约不冲突。

## 2026-12-02（报点 10:00 前）

- **冻结前记法：绿，不是 134。** `boxof-static-hold` 落地后，在当尖 `a49ffdf731` 上：
  `[PASS] grad_captured_var_written.default 53.27 ms`、`[PASS] autodiff.effect_in_callee_of_looped_body.fvm 163.84 ms`；`autodiff.plan.toml` total 296 / pass 239 / fail 0 / skip 56 / known 1（known 1 是既有记账）；`autodiff_library_reverse.plan.toml` 128 / 69 / 0 / 59。
  手跑交叉验证（排除"靠 skip 混过去"）：`grad_captured_var_written.cml` rc=0 stdout `1|2|19.0|6.0|2|6.0`；`library_effect_in_callee_of_looped_body.cml` 在 fvm 与 nvm 上均 rc=0、stdout `(3.71, 2.8)`。
  ⇒ **#6 撤回之后"原则 10.5 与 plan_refs 谁对"仍未定（决策者冻结后定），但这一格今天可以记"绿"**。

- **停留上限（插件提醒 1d10h）处置**：本事项 `owner = "decision-maker"`、经手是 `dm-autodiff`（不在我方名册里可派的那些格子里）⇒ **本班不派车道、不换手**（铁律 28：有人在做就不换手；不是空格能补的活）。冻结前这一格的记法今天已经定死：**绿**（见上一条）。仍在等的一件事是 **`#6` 撤回之后"原则 10.5 与 plan_refs 谁对"**，决策者已明说**冻结后定**，所以它不是"卡住"，是"按裁决排队"。

## 2026-12-10T14:10+08:00 lane-misc：交接

`branches` 记 `lane/autodiff-vjp-parity-table`（原 `B8-vjp-parity-table`；`cmc-readback` 已把它改名到本事项前缀下，旧名在树上已取不到）。枝尚在、未合、待归并。
- 2026-12-17 09:15（协调者）**C-1216-115**：设计稿（`autodiff-nested-loop-cut.cn.md`，34339 B，含 D-1217-15 的五条：循环只切一次/残差进最内层作用域、P1→P2→P3→P4、验收端到端 `grad`/`vjp`、P4a 有限循环+终结读者含 `first`、P4b transpose、P4c 无切向 state）随文档批 8 进 `internal/work/release-0-3-0/`；**P1 在办 lane-on-place（树 `split-branch-ports`，`f00773c550`）**，`LoopSubCut`/loop cut 反复迭代（build1..10 + 读数），落笔时仍在编测；**批 83**；118/119 排其后。
- 2026-12-17 09:34（协调者）**C-1216-115 P1 交回**：`lane/release-0-3-0-nested-loop-cut @ d3099f98d8`（1 笔，3 src + 4 test，+1038/−532；`exit` 外循环切分 + branch-exit）；点名 42 条 `092314_61524_bs40` 36 绿/6 红（全基上红）/0 signal；新 case `split_loop_before_branch.nvm`、`split_loop_value_projected.nvm`、`jvp_of_prelude::fold` `.nvm/.fvm` 绿（新 pin = `jvp_of_prelude::fold` 的"backward/a linear half"拒绝，并随见 `jvp_of_shown__first_with_as_param` `callee`）；六计划子集 395/355/40/0 signal、new fail=0、`transpose_refuses_a_device_value_by_name.nvm` 原红转绿；264 表 fold 2 行因 pin 移动转绿（仍拒绝）；`open_shape_loop_round_counts` 拒绝从 `forward/a loop` 移到 `backward/a linear half`；taped/two_collections 仍红；AST/guards/trace/doc-links 绿；**P1 用了 17 次 Release 构建**（超设计 1 趟；`-NoBuild` 本树不可用）；P2（只做 loop-in-loop）在办，预算 ≤2 迭代构建（`-Entry` 点 2–4 条）+1 趟最终 `-Tier all` 点名；task-135 保持 in_progress；**批 83 候选**。
- 2026-12-17 09:50–10:07（协调者）**115 P2 在办**：`lane/release-0-3-0-nested-loop-cut-p2 @ 262452220f`（基 `d3099f98d8`；loop-in-loop 实现 + case + plan）；4 条点名 2 过 2 红（`open_shape_loop_round_counts.nvm` 基上红；`split_loop_in_loop.nvm` 过 loop 拒绝后撞 `forward/a port` node 4）；已批 1 次诊断+修构建（≤3 迭代 + 1 终读）。P1 `d3099f98d8` 保持给批 83。
- 2026-12-17 10:20（协调者）**D-1217-17 改稿**：终结读者＝算子表声明消费方式（不按名字）；`last`/`last_or` 走终值端口（与 132 同一件；P4a 排其后或共用实现）；`len`/`is_empty`/`first` 按声明；无声明按整条序列拒绝；P1–P3 照做。§1/§3.6/§5 已改。
