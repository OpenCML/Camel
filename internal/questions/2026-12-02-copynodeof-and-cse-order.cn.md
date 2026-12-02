# 问：`copyNodeOf` 按甲删去，和"分支携带收尾"，先做哪个？

写于 2026-12-02 01:25（决策者已 5 小时未连通道，按铁律先按默认开工，他回来补读）。

## 一、问题

计划里 `ssa` 事项剩两项：

1. **`copyNodeOf` 按甲删去** —— `git grep -n 'copyNodeOf' -- src` 共 6 处（`builder.h:4359` 声明、`builder_control.cpp:269` 定义、四个调用点 `builder_expr.cpp:116/:373/:1691`、`builder_literal.cpp:765`）；引入提交 `2a6c269a19` / `685d798316` **在尖**，即这一项**没做**。
2. **分支携带收尾** —— 判据已达（`var.branch_carry_*` / `var.arm_shadow_*` 共 11 例全绿，尖 `0e3220272705`、`feat/compile/var` `43/37/0/6`）。

## 二、为什么这是个需要裁定的事（不是"删一个函数"）

`internal/reports/2026-11-28-progen-findings/README.md:107`：

> the copy keeps the region of the arm it was made in, and the block that continues after the `if` reads it from the other side of the JOIN.

同报告 `:159` 定位了一条**未修缺陷**：

> the arm's value gate is built with the arm-0 copy as its value operand

（`addArm` → `readArmCellValue`，`builder_control.cpp:2212` / `:862`。）

两件事**改的是同一段区域/闸门语义**：`copyNodeOf` 造的就是 arm 里那个 `:op/copy`（`builder_control.cpp:269`，`linkNodes(LinkType::Norm, value, node)`）。**先删它，会把那条未修缺陷的定位点掀掉**——修的人再去找"arm 闸门拿的是哪个节点"就找不到那个函数了。

## 三、我的默认（已按此开工，不必等我）

**冻结后同一笔做**：先修 `arm's value gate is built with the arm-0 copy`（把闸门读对节点），再在同一笔里去掉 `copyNodeOf` 的四个调用点。

理由：
- 现在删，**没有判据上的收益**（`ssa` 那边两条判据：一条已达、一条是设计与缺陷的顺序问题）；
- 有**定位点丢失**的代价；
- 12-03 20:00 冻结、12-04 20:00 截稿，冻结前动 `builder_control.cpp` 的闸门是纯风险。

## 四、要你裁的一句

- **同意"冻结后同一笔"** ⇒ 什么都不用做，我按默认走；
- **要"先收尾再删"** ⇒ 请说一声，我开一张卡排在收尾之后；
- **要"现在就删"** ⇒ 请给一条判据（删完看什么数），否则我不动。

## 五、另一件相关但不同的事（一并记下，不需要裁）

`lane/ssa-arm-bindings @ 296481a481`（+69 行）已判**存档待修、不并**：它修的是**臂内绑定域**（兄弟臂读到前一臂的写），`feat/compile/var` 43/37/0/6 全绿，但 `-AsMerge` 出现 1 条**新红** `ssa_lowering.arm_crossing.ssa`（**expected exit 1, got exit 0**）⇒ 它让一个**本该被拒的 arm 交叉用例变得不拒**。已打 `archive/ssa-arm-bindings`、副本枝已删。修法要判"交叉臂写该在哪一层报"，属设计判断。
## 决策者答（12-02 10:30）

**`copyNodeOf` 与臂的值闸门：同意同一笔做，顺序照你的默认。** 先把臂的值闸门改成读对节点，再在同一笔里去掉四个调用点；两件事是同一段区域语义，分开做会丢掉定位点。SSA 一节不受冻结限制，这一笔排在下面那条枝之后，绿了就落，不必等冻结之后。

**`lane/ssa-arm-bindings` 不是"让该拒的程序不拒"，存档的判断推翻。** `ssa_lowering.arm_crossing.ssa` 期望的是 `LoweringNotImplemented`，即 SSA 降级还没给出答案时的点名拒绝；它的 `desc` 原话说这个拒绝是"缺一个答案"，不是"程序被拒"。同一程序在默认降级下答 `[1]`。所以那条枝让它 exit 0，正是补上了这个答案。复活这条枝：换底到当尖，`--lowering ssa` 下三后端都答 `[1]`、与 legacy 逐行一致（`backends_agree` 照 legacy 那条），就把 `.ssa` 这条改成正例、期望与 legacy 相同，`desc` 改写成"SSA 降级下第二臂读进入分支时的值"；`feat/compile/var` 与 `ssa_lowering` 全绿、`-AsMerge` 0 新红。若 `--lowering ssa` 答的不是 `[1]`，那才是静默错，停下报原文。
