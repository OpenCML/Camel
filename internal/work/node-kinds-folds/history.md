# node-kinds 落地后的折叠缺口

## 2026-12-03: 立项

现象两处，都在折叠上。

1. **取刚构造的元组/结构体成员不再被折掉**：`(loop.0, loop.1).0` 这种"成员读取作用在构造上"，node-kinds 把 ACCS/FILL 并进 OPER（成员读取、构造算子）之后，这一步丢了。后果两处：split 的循环切分看到出口经一个构造读，`loops/discrete_loop_state.cml` 被拒（"this loop is on the chain the exit reads and neither half has a value for it"）；ONNX 导出不动点里转置的操作数是 `access(1, <tuple construction>)`，被拒。

   修在一处：成员读取作用在构造算子上就是那个元素，放在原来折它的那一层（查 node-kinds 之前 ACCS-of-FILL 在哪折）。**不让 split 与导出各自补特例。**

2. **`modules/onnx/export_loop_values.cml` 与 `export_train_step_adam_dump.cml` 的库那条腿**：`std::opt check_screens=true failed with an internal error: std::cxx::fold rewrote graph ... which its screen or memo had skipped` —— fold 的筛选/记忆与它实际改写不一致，多半是筛选表还按旧节点种类判断。

判据：这三例回到 node-kinds 之前的结果（autodiff parity 不新增 `different`，库拒绝数不回退），`check_screens` 通过。

`dev-transforms-2` 与 `dev-editblocks` 都撞到 (a)，由这条车道统一修，他们换底即可。

## 2026-12-03: 收口——无缺陷，是分支落后所现

判据三条在当尖（`16f8d4414b`）上全绿：`feat/linear/loops` + `feat/opt/screens`（五后端）`260/260`，`feat/modules/onnx` `124/124`，三例 `loops.discrete_loop_state`、`onnx.export_loop_values`、`onnx.export_train_step_adam_dump` 全 `[PASS]`，`[TREE] clean`。

「改前」的树是 node-kinds 落地笔 `e8458a7ec4`：`total 256, pass 255, fail 1`，唯一红是
`autodiff: a 'loop' state of type 'int[]' has no gradient channel, but its next value depends on a differentiated parameter…`（`src/stdlib/autodiff/pullback.cpp:2545-2549`）。**不是** split 的那句 `this loop is on the chain the exit reads and neither half has a value for it`，也不是 `std::opt check_screens=true failed with an internal error` —— 后两者在这个窗口里两侧都没出现。

修它的不是一笔：把 `820fcd4667`（"Optimizer: expressions that are about to fold, and the names of member reads, merge first"，`mergeIntoEarlier` 被 fold 与 merge 阶段共用）单独 cherry-pick 到 `e8458a7ec4` 上，那条红**仍在**；再叠 `4505097e6c`（"Close the gaps the flip opened"）时有 6 处冲突、无法单笔移植。

⇒ 结论：**现象只在"node-kinds 落地笔 → 收口"那个窗口里成立，换底到当尖（整段）才消**。`dm/core-editblocks@9281210649` 已经含 `820fcd4667`（`merge-base --is-ancestor` 为真、`mergeIntoEarlier` 命中 3 处），所以在那枝上也复现不出来。车道 `lane/node-kinds-folds` 保持 0 改动，不另立修复。
