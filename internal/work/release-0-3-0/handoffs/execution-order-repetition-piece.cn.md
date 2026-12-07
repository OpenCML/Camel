# 执行序：一条重复的节点必须是连续区间（施工交接与当前判据）

读这一页的人要么来重跑读数，要么来接手这条缺陷。它在讲：这一笔改了什么、为什么、护栏的边界在哪、
哪些读数还没取。

## 出发点

- 工作树 `backend-speed`，枝 `lane/release-0-3-0-execution-order-524`；拿到的车道尖是 `c8499b4ac1`，
  它相对 integration 的合并基是 `681def37d`。
- 这一笔是 `88cec8cfc4`，父 `c8499b4ac1`：`1 file changed, 56 insertions(+)`，只碰
  `src/stdlib/std/exec/graph_runtime_support.cpp`。`git status --porcelain` 空，没有任何探针残留
  （探针计划、逐位打印都撤了）。
- 检查器（`src/stdlib/std/exec/exec_plan.cpp` 的 loop tables）与两个用例的期望**一个字未动**：
  错的是执行序，不是检查器，也不是程序。

## 缺陷形状（一次中止的读数）

中止来自 `ExecPlan` 的 loop tables（`exec_plan.cpp:510-535`），原文：

```text
loop #1 is the LOOP node 9 (9615), at position 18, and its nodes are [11, 18) --
the node 5 (0) at position 12 is not one of them
```

逐位读出来是这样（kind 用 view 的 `NodeKind`：`1` 端口、`2` 操作符、`3` 函数值、`9` EACH）：

- 位置 10、11 是这条 EACH 的两个成员（region 3，owner 9：一个是体的元素端口，一个是体里
  `note` 的函数值）；
- 位置 12 是 **这条 EACH 自己的 round 计数槽**：kind 端口、origin `0`、`controlOf` 指向外层
  region 0。它由 `src/compile/src/gir/builder_control.cpp:2833-2840`（LOOP 侧是 `:2461-2470`）
  的 `addRegionPortNode(Type::Int64(), "")` 建在**节点自己所在的 region**，所以既不是 member，
  也不满足 `exec_plan.cpp:453-454`/`:504-505` 的 `regionPort`；
- 位置 13–16 是前面那条 EACH 的整块，17 是 `println`，18 是节点本身。

因果：成员先被区域外的人单独摆出来（成员之间没有边，外面读到它就先摆它），owner 的 piece 后来才
开始摆，它的 with 输入（round 槽）只能落在成员后面 —— 区间因此不连续，plan 被拒。

## 修法（`graph_runtime_support.cpp`，+56 行）

1. `:372-398` 新增 `repetitionPieceOf`：节点是 LOOP/EACH 返回自己；否则 `controlOf` 指向的 region
   若是 `LoopBody`/`LoopCond`/`EachBody`/`EachCond` 之一，返回 `region->owner`；其余 invalid。
   `controlOf` 看穿 annotate 类 region（`Inline`/`Block`），所以套在里面的成员也答得出所属重复。
2. `:431-458` 在 `visit()` 里、紧跟 `branchPieceOf` 那条规则之后，加一条与它同构的规则：
   谁先要到成员，先把 owner 整块摆出来；被要到的节点若已随之摆好就返回。owner 的整块摆法沿用既有的
   LOOP 段（`:566-655`）与 EACH 段（`:657-727`）：先区域外输入，再条件，再体，最后节点。
3. 活性护栏：规则触发前要求 `piece < live.size() && live[piece] != 0`。

## 活性护栏：四条不触发条件（交回时按这个说，不写"加了更强"）

`live` 的口径在 `:200-213`：`used` 是从 exit 沿 data 与 sync 走到的集合；`live` 先等于 `used`，
再吃设计的 seed —— 各 region 的 result，**且只在 owner 已 live 时才 seed**（`:259-282`，
条件在 `:271-275`）。规则不触发，当且仅当：

1. 节点不属于任何重复：`controlOf == 0`，或所在 region 不是那四种；
2. 节点就是 owner 本身（`piece != index`）；
3. owner 已经摆过（`state == 2`），或正在摆（`state == 1`，这条同时挡住嵌套重复的自环）；
4. owner 不在 `live` 里。理由不是"更保险"：owner 不在执行里时摆它的 piece，等于把一条执行不持有的
   重复拉进序里（`visit` 会把 owner 也摆进去），那一轮就真跑了。同一条判据在同文件已经载重：
   `:840-868` 的 sweep 就是"owner 未摆则成员等"，`:842-852` 的注释写的是同一失败形状。

两条观察要分开说：

- 对本事项的两条用例，owner 必在 `live`（`each`/`race` 的值被 `println` 读），所以护栏恒真、不改变
  任何一位顺序；10/11/12/18 那些位是 piece 规则摆出来的，不是护栏的功劳。
- 没有观察过"成员活、owner 死"的实例（造它需要一次运行）。若出现"重复不活却多跑轮次"的报告，
  按缺陷报，不解释成护栏的副作用。

**回退规则**：若放开后读数说那两条用例仍红，第一动作是回退护栏（回到无 `live` 判据的版本）重跑，
不往上叠条件；若回退后变绿，说明护栏判据与这两条用例的前提冲突，写成待决问题，不改绿。

## 判据（四条，全必需）

1. `each.effect_joins_follow_the_word`、`each.range_rounds_are_walked` 在 fvm/nvm/prl 三后端绿；
2. `function_value_sites.callees_at_one_site`、`function_value_sites.callees_built_at_run_time`
   四后端绿；
3. `-Plan test/plans/feat/consistency/comprehension.plan.toml -Tier fast` 的 `[SUMMARY]`：给出
   `fail` 数，并逐名比最新 promotion 表得到"新增红 0"（写明表号、表取自哪棵树、`pushed` sha）；
4. 不改检查器、不改两个用例的期望、不改判据本身。

## 读数状态

已取（修前，车道尖上的全量 fast 层，52 项）：`pass 45 / fail 7`。逐项时长分两簇：六条 contiguity
中止落在 24–112 ms（`each.effect_joins_follow_the_word` 与 `each.range_rounds_are_walked` 的
nvm/fvm/prl），`each.race_with_a_function_value_arm_gives_the_first_round.prl` 是 11,609 ms ——
跑满才不符，另一件事。比对预演：`known: 0, new: 7`（表 146，`pushed 8b58decd5f`；换 147 结果相同）。

未取（等着放开）：

1. 修后那三条 entry × 三后端；
2. jit 覆盖面：先把两条 entry 的 `backends` 放宽到继承计划默认的四后端（独立第二笔），再单独读
   `-Backends jit`；
3. `comprehension` 全量 fast 层（判据 3）；
4. `function_value_sites` 两条（判据 2）。

## 边界（不属于本事项）

`each.race_with_a_function_value_arm_gives_the_first_round.prl` 不并进这条：它跑满 11.6 s 后取值
不符，不是执行序中止；同一用例文件的 `.nvm` 变体（问的是 GIR 里 `EACH[fastest]` 还在不在）在既有
红表里，方向与它相反。另开修复车道，**不动用例期望**；开局先取它的 `stdout.txt`/`stderr.txt`，
三种可能（读到 `double` 的值、读到别的行、读到中断）各指向不同修法。

一条提醒：对照页里"问值那条断言 5 次都是 `1124999250000`"这一行，等改期望那条车道落尖后会过时
——那条 entry 的 `desc` 与期望将改为"取先完成那一轮的值、不断言第一轮"；届时只需把对照页那一格
改成新口径，其余不动（对着当前尖，那一页是准确的）。

## 复跑顺序（放开后）

```powershell
# 1 定向：三条 entry
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path . -Build release -Config Release -Tier fast `
  -Backends all -Jobs 4 -Kind lane -Plan test/plans/feat/consistency/comprehension.plan.toml `
  -Entry consistency.comprehension/each.effect_joins_follow_the_word `
  -Entry consistency.comprehension/each.range_rounds_are_walked `
  -Entry consistency.comprehension/each.race_with_a_function_value_arm_gives_the_first_round

# 2 全量：判据 3
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path . -Plan test/plans/feat/consistency/comprehension.plan.toml `
  -Tier fast -NoBuild -Backends all -Jobs 4 -Kind lane

# 3 callees：判据 2
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path . -Plan test/plans/feat/consistency/function_value_sites.plan.toml `
  -NoBuild -Backends all -Jobs 4 -Kind lane
```

比对用仓外脚本喂 `summary.json`，输出逐名 `IN-TABLE`/`NOT-IN-TABLE` 与 `known/new` 计数；
`known-reds.mjs` 的 `parseRedTable`/`redRowKeys`/`isKnownRed` 与 merge 读数同一条路径。

## 不要做

不 push、不 rebase、不 merge、不 `-Tier all`、不 mark known_fail、不绕过钩子、不为让红变绿去动用例、
检查器或判据。