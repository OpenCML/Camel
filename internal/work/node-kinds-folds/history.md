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
## 2026-12-03 04:40 事项重开：缺陷判定在尖上（不是 dm/core-transforms 引入）

**判定读数**（干净当尖 `d3422733de`，`-Check autodiff-parity -Build release -Jobs 12`，`build 285 s`、`checks 131 s`）：

```
102/361 library-refuses test/cases/loops/discrete_loop_state.cml
284/361 library-refuses test/cases/modules/onnx/export_loop_values.cml
287/361 library-refuses test/cases/modules/onnx/export_train_step_adam_dump.cml
[PARITY] cases=361 different=2 different-text=15 library-refuses=80 engine-refuses=5 both-refuse=37 engine-unrunnable=24 same=198
```

**文案核对**：尖上**有** `Pass 'std::opt check_screens=true' failed … std::cxx::fold rewrote graph '__g_N__', which its screen or memo had skipped`（计数 2）；尖上**没有** `this loop is on the chain the exit reads …`（全册 0 命中）⇒ `discrete_loop_state` 的拒因不是那句，要自己找。

**结论**：三例在尖上全部 `library-refuses` ⇒ 缺陷在尖上；`dm/core-transforms` 那侧不背这条（此前"哪边量的"的争论到此为止）。按决策者 `D-1202-389` 的 ① 处理：事项重开、按原判据修（**成员读构造的折叠**、**fold 的筛选与记忆**），不退回 `dev-transforms-2`。

**交给车道的第一件事**：`-Check autodiff-parity` **不透传** `--case`/`--show`（`camel-remote.ps1:1198` 的 `args=@()`、`camel-remote-checkers.ps1:36-40` 只拼 `--jobs N`）⇒ 直接 `node scripts/autodiff-parity.mjs --jobs N --show` 拿三例逐例拒因原文。这条工具缺口记 backlog，不在本事项修。

**新判据**：三例逐例给修前拒因原文 + 修后新归属；全册 `library-refuses` **80 → 77**（不是 77 要逐例解释）；`different` 仍 **2**；`feat/opt/screens`、`feat/linear/loops`、`feat/modules/onnx` fast 层新增红 0。