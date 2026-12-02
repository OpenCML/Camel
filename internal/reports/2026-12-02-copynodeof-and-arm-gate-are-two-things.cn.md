# `copyNodeOf` 的四个调用点与臂闸门的错副本是两件事

尖 `37cbdc7c0a`。枝 `lane/ssa-copynodeof-evidence`（只这一页，不含代码）。

## 0. 结论

**"臂的值闸门读的是另一个臂的副本"与"按甲删去 `copyNodeOf`"没有依赖关系，也不是同一处语义。**
把它们放进同一笔提交（先补闸门、再删四个调用点）会同时踩两条判据：闸门一修，`ssa_lowering.arm_crossing.ssa` 的 `exit 1` 就没有理由存在；而删四点的判据在变体图（autodiff 轮）的用例上，与臂无关。

## 1. 三段证据

### (a) 四个调用点是同一件事：变体图里的常量复制

```
src/compile/src/gir/builder_expr.cpp:113     if (varied_ && currGraph_->outerGraph().get() != nullptr) {
src/compile/src/gir/builder_expr.cpp:371     if (varied_ && currGraph_->outerGraph().get() != nullptr) {
src/compile/src/gir/builder_expr.cpp:1689    if (varied_ && currGraph_->outerGraph().get() != nullptr) {
src/compile/src/gir/builder_literal.cpp:759  if (varied_ && currGraph_->outerGraph().get() != nullptr) {
```

四处注释同一句话：

> A constant read in a varied graph is copied into the round that reads it, and that copy is a call of `copy` rather than the node kind it used to be (plan 2.3, step 1).

⇒ 删这四点改的是"**变体图里一次常量读是否各自复制到读它的那一轮**"，是实现 autodiff 轮次隔离的那条规矩，与分支臂的值闸门不是同一处语义。甲说的替代（"静态区常量在原地写判定里算作被共享"）落在**共享/复制判定**那一侧，候选实现点是 `secondNameOf` 的 `:struct/copy_arr`（`builder_variables.cpp:145-151`）与 `markLoopStateInPlaceOne`（`builder.h:3682`、`inPlaceRebindingOf` `builder.h:4215`），不是 `readArmCellValue`。

### (b) 闸门那个"错副本"不是 `copyNodeOf` 造的

`readArmCellValue`（`builder_control.cpp:891-921`）只做一件事：`arm->output` 若是 cell，就插一条读那条 cell 的 `:op/var/get`——

```
node_handle_t read =
    variableOperator(camel::core::oper::VarGet, version != nullptr ? version : cell);
...
arm->output = read;
arm->value  = read;
```

臂里那个"副本"来自数组名的自有存储，`secondNameOf` 的原文：

> An array carries storage a write further down the round reaches in place, and there is no count on this path to stop it: **the name leaves with its own storage instead** (`:struct/copy_arr`, the operator the loop rewrite gives a carried array, and the same answer `shareForSecondName` gives for an array the reads do not share).
>
> —— `src/compile/src/gir/builder_variables.cpp:145-151`

⇒ 闸门拿到别的臂的节点，是**臂间绑定域**的问题（臂内的写把区域绑定改掉了，兄弟臂读到前一个臂的值），与 `copyNodeOf` 无关。

### (c) 闸门修好 ⇒ `arm_crossing.ssa` 的 `exit 1` 没有理由存在

`test/cases/compile/ssa_lowering/arm_crossing.cml` 头部原文：

> The arm class with one value crossing it: both arms write `a`, and the write of the second arm reads `a` first, so the value it takes is the node the first arm left instead of the one the name entered the branch with. That node runs only when the first arm is taken, while the second arm reads it whenever it runs: the graph holds a node that belongs to two arms, which the branch-arm invariant refuses (`branch_arms.cpp`, section 4.1 of the graph rewrite contracts). **The default lowering gives each arm its own cell, so it runs and answers `[1]`; the SSA lowering has no answer for the shape and refuses it by name at the `if`.**

这条用例"期望退出 1"的**全部理由**是"SSA 层还没有这个形状的答案"。而"闸门读进入分支时的值"**就是**这个答案：`lane/ssa-arm-bindings` 的 69 行（`SsaEnv::beginArm`/`endArm` 恢复进入值）做出来后，本轮的读数变成

```
[FAIL] ssa_lowering.arm_crossing.ssa      27.74 ms
       expected exit 1, got exit 0
```

（尖 `b0fe320ec26e` 上同一计划是 `ssa_lowering` 27 例 `13/0/14` 全绿；该枝 `-AsMerge` 另有一条基线红 `transpose_loop_escape.two_values_of_two_kinds.nvm`，与这 69 行无关。）它因此被判"存档待修"，标签 `archive/ssa-arm-bindings` → `296481a481`。

## 2. 两条路各自需要什么判据

| 路 | 改什么 | 判据 | 需要的裁决 |
|---|---|---|---|
| 删四个 `copyNodeOf` 调用点 | 变体图里常量读不再各轮复制；改为"静态区常量在原地写判定里算作被共享" | **`feat/opt` 的 round / 变体图用例**（不是 `feat/compile/var` 的 11 例，那 11 例判的是臂与循环的携带） | 无（甲已定），但替代规则的落点要先指到 `secondNameOf`/`markLoopStateInPlaceOne` 那一侧 |
| 修臂闸门 | 臂内绑定域（或闸门读哪个节点） | `feat/compile/var` 的 11 例 **＋** `ssa_lowering.arm_crossing.ssa` 的行为不许放松 | **要批**：把 `arm_crossing.ssa` 的期望改成"给出答案并印 `[1]`"（改用例期望）；**或** 先定义"什么算跨臂、跨臂在该哪一层拒"（设计判断） |

## 3. 一句判词

**两件是两件事：`copyNodeOf` 管的是变体图里常量读的复制，臂闸门的错副本出自 `secondNameOf` 的 `:struct/copy_arr` 与臂间绑定域；前者改了要 `feat/opt` 变体图读数，后者改了要动 `arm_crossing.ssa` 的期望或先定"跨臂"的定义——两笔判据不同，不能合成一笔。**
