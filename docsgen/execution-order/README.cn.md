# 执行序里"一条重复必须是一段连续区间"：检查器、两条 piece 规则与读数的对照

拿到 `not one contiguous range in the execution order` 这句中止，或者正要改 `computeExecutionOrder`
的摆法时，用这一页对表。它只讲三件事：检查器问的是什么、执行序靠哪两条规则答它、一次中止的读数该
逐位怎么读。文中引用写成 `文件#符号`：行号会跟着每次编辑漂走，符号不会；符号就在当前树的那个文件里。

## 检查器问的是什么

`buildLoopTables`（`src/stdlib/std/exec/exec_plan.cpp#buildLoopTables`）对计划表里的每个 LOOP 和
每个 EACH 各问一次：

- 先扫一遍执行序里这个节点之前的位置，把落在条件 region 与体 region 里的位置收成四个数：
  `condFirst/condLast`、`bodyFirst/bodyLast`；同时收一份把端口排除在外的 `checkCond*`/`checkBody*`。
- 取两个 region 的并：`spanFirst`（优先取端口排除的那一对，空时回落到另一对）到 `spanEnd`。
- 在这个区间里找第一个既不是 member、也不是 regionPort 的位置，它就是 `intruder`。
- 先 `ASSERT`，Release 里再抛一次同样的判词（`ASSERT` 会被编掉，错误值不会）。

判据一句话：**区间是一轮的工作占的位置，从第一个成员开始、到 LOOP/EACH 节点之前结束；谁站在里面，
每一轮都会跑到它。** 计划表的三个事件就是这么落的：`Begin`（`loop.begin`）、`Test`（`condEnd`）、
`End`（`li`，即节点自己的位置）。

## 谁算 intruder：三种节点

`member` 与 `regionPort` 两个布尔说完了全部判定：

| 站在区间里的节点 | `controlOf` | `regionOf == control` | 判定 |
|---|---|---|---|
| 区域里的成员（例如体里那个 `note` 的函数值） | 该 region | 无需 | member，合法 |
| 区域的端口节点 | 该 region | 真 | regionPort，跳过 |
| round 计数槽 | 节点自己所在的 region（顶层图里是 0） | 假 | **intruder** |

第三种是这套图里一个固定形状，不是异常：`Builder::attachLoopParts`
（`src/compile/src/gir/builder_control.cpp#Builder::attachLoopParts`）与 EACH 的语句形
（`src/compile/src/gir/builder_control.cpp#Builder::visitEachNode`）把"the slot the rounds are counted
in" 作为 With 输入的最后一个，用 `addRegionPortNode(Type::Int64(), "")` 建在**节点自己所在的那个
region**，而不是它的 body/cond region。于是它的 `controlOf` 指向外层、`regionOf != control`：既不是
成员，也不满足 `regionPort` 的两个条件。它必须站在区间之前，落在里面就是一次中止。

## 规则一：BRCH 是一个 piece

`computeExecutionOrder` 里的 `branchPieceOf`
（`src/stdlib/std/exec/graph_runtime_support.cpp#branchPieceOf`）：节点是 BRCH 就返回自己；否则看
`controlOf` 指向的 region 是不是 `Arm`，是就返回它的 owner。`visit`
（`src/stdlib/std/exec/graph_runtime_support.cpp#visit`）里这条规则先跑：`visit(piece)` 把整块摆完，
被要到的节点若已随之摆好就直接返回。

原因写在 `visit` 开头那一段：臂的入口与分支落回的地方没有边把它们连起来，所以"谁要到一个成员"这件事
本身就得把整块带出来，否则分支会被打散。

## 规则二：一条重复也是一个 piece

`repetitionPieceOf`（`src/stdlib/std/exec/graph_runtime_support.cpp#repetitionPieceOf`）：节点是
LOOP 或 EACH 就返回自己；否则 `controlOf` 指向的 region 若是 `LoopBody`/`LoopCond`/`EachBody`/
`EachCond` 之一，返回 `region->owner`。`controlOf`
（`src/kernel/include/camel/runtime/control_regions.h#ControlRegions::controlOf`）会看穿只做标注的
region，所以套在 `Inline`/`Block` 里的成员也答得出自己属于哪条重复。

规则本体在 `visit` 里 BRCH 那一段之后，四条不触发条件：

1. 节点不属于任何重复：`controlOf == 0`，或所在 region 不在上面四种里；
2. 节点就是 owner 本身（`piece != index`）；
3. owner 已经摆过（`state == 2`），或正在摆（`state == 1`）——后者同时挡住嵌套重复的自环；
4. owner 不在 `live` 里（见下一节）。

放在 BRCH 之后是有意的：臂里的循环成员先由臂的 piece 收进来。对臂内的节点，`controlOf` 答的是
`Arm` region，`repetitionPieceOf` 返回 invalid，不会误触发，臂也不会因此被打散。

owner 自己怎么摆是它那两段的事（都在 `visit` 里）：LOOP 段与 EACH 段——先区域外的输入
（norm/with/sync/order 与 `liveOrderPredsOutside`），再条件，再体，最后节点。

## 为什么还要"owner 在 `live` 里"

`computeExecutionOrder`（`src/stdlib/std/exec/graph_runtime_support.cpp#computeExecutionOrder`）里
有两个集合，口径写在它们的注释里：`used` 是从 exit 沿 data 与 sync 走到的；`live` 先等于 `used`，再
吃设计的 seed——**各 region 的 result，且只在 owner 已 live 时才 seed**（那一段的 `for (bool grew ...)`
循环）。成员本身不是 seed。

piece 规则因此带第四条：owner 不在执行里时不摆它。否则 `visit(piece)` 会把 owner 也摆进序里，一条
执行不持有的重复就真跑了。这条判据在同函数结尾的 sweep 里已经载重：它逐个节点看 `live`，遇到"owner
未摆"的成员就跳过、让 owner 先摆；而那一处的注释写的是同一失败形状——按 node id 摆会把 region 打散。

## 读到中止时的三步

1. 看报错里 `the node <ref> (<origin>) at position <p>` 的 `<origin>`：`(0)` 表示这个节点不来自
   源程序，是端口或槽，不是语句；
2. 到执行序里看这个位置是什么 kind（`view.kindOf`），再用上面那张表判它该不该在区间里；
3. 该在（member / regionPort）就是检查器读错了；不该在（第三种）就是**执行序错了**：改摆法，
   不改检查器。

判词句式是固定的，原文在 `buildLoopTables`
（`src/stdlib/std/exec/exec_plan.cpp#buildLoopTables`）抛出它的那一处：

```text
Runtime graph 'main' has a loop whose nodes are not one contiguous range in the execution order:
loop #1 is the LOOP node 9 (9615), at position 18, and its nodes are [11, 18) -- the node 5 (0)
at position 12 is not one of them, and it stands between the loop's nodes and the LOOP node that
ends a round. A round begins at the first of the loop's nodes and the LOOP node ends it, so a
plan this table describes would run that node as part of every round. This plan cannot be run.
This is a defect of the compiler, not an error of the program.
```

`[11, 18)` 是 `spanFirst..spanEnd`，`position 12` 是 `intruder`，`(0)` 说明它不来自源程序。按上面
那张表，它是 round 计数槽：该在区间之前，却落在了里面——所以这是执行序的缺陷，不是程序错。

## 同一用例的两条 entry：一条问图，一条问值

`test/cases/consistency/comprehension/race_with_a_function_value_arm_stays_an_each.cml` 被两条
entry 读，它们问的不是同一件事：

| entry | 参数 | 它问什么 |
|---|---|---|
| `each.race_with_a_function_value_arm_stays_an_each` | `std::gir std::nop` | 图里那个 `race` 是否仍是 `EACH[fastest]` |
| `each.race_with_a_function_value_arm_gives_the_first_round` | `--threads 8 … std::prl` | 8 线程下 5 次打印是否都是先写那一臂的值 `1124999250000` |

两点差别要分开记：

- **问的东西不同**：一条读 GIR（形状），一条读 stdout（值）。前者在既有红表里，后者不在；
  一次全量 fast 层上，图那条是绿的（`EACH[fastest]` 还在），值那条是红的（`prl` 不给首轮值，
  而且要跑满 5 次 `spin(1500000)` 才回答）。**修一条不回答另一条。**
- **方向相反**：图那条要 `EACH[fastest]` 留着；值那条要的是"降成有序循环后第一轮的值就是答案"。
  两条同时成立，才说明这一形状两侧都对。

## 一句话收束

区间连续是**执行序的责任**：谁先要到一条重复的成员，谁就先让 owner 把整块摆出来（BRCH 与重复两条
piece 规则），而 owner 只在执行持有它时才摆（`live` 的 seed 口径）。检查器只负责把违反这件事的序
拒绝掉，它不改序。