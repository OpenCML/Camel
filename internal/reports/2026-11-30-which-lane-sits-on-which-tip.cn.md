# 哪条车道坐在哪个尖上（2026-11-30 只读核对）

只读：没有改动任何枝、没有 clean/reset、没有起读数。基准 `origin/integration = 3e0e02787e`。

| 枝 | 枝上实际的尖（`log -1`） | 交回时声明的尖 | 声明尖是否包含在枝上（`merge-base --is-ancestor`） | `origin/integration..枝` 落后笔数 | `status --porcelain -uall` 行数 |
|---|---|---|---|---|---|
| lane/ssa-residue | d8e759792b | d8e759792b | yes | 13 | 4（非空） |
| lane/block-identity-case | d41c46118c | d41c46118c | yes | 3 | 无工作树，未测 |
| lane/block-form-order | de44015483 | de44015483 | yes | 7 | 0 |
| lane/scheduler-pass-diagnostic | 32cb4ab9db | 32cb4ab9db | yes | 19（或 0，见注） | 0 |
| lane/arrangeable-one-answer | 130d8a03b9 | c378a75c15 | **NO（rc=1）** | 4 | 0 |
| lane/jit-exec-onto-invoke | b6009eec4b | b6009eec4b | yes | 42 | 0 |
| lane/funcvalue-text | f82236cd20 | （决策者未给） | n/a | 3 | 无工作树，未测 |
三句结论：

① **一条枝的声明尖不是它的尖**：`lane/arrangeable-one-answer` 声明 `c378a75c15`，实际尖 `130d8a03b9`，
   且 `merge-base --is-ancestor c378a75c15 lane/arrangeable-one-answer` 退出码 **1** —— 声明尖根本不在该枝上。
   其余五条（含 `funcvalue-text`，它没有给定尖可比）**都对得上**。
② **没有枝落后超过 100 笔**：最大是 `jit-exec-onto-invoke` 的 42 笔，无需按 r10 换底。
③ **一条枝不干净**：`lane/ssa-residue` 的工作树（`D:/Projects/Camel-wt/review-1127`）里有 4 行改动/未跟踪；
   其余有工作树的枝都是 0。`block-identity-case` 与 `funcvalue-text` 没有工作树，**状态未测**（不猜）。

基准一句话（读表前先看）：**本表基准 `origin/integration = 3e0e02787e`，而当时各枝已换底到更新的尖
（决策者报现在 `13a77a13a1`）⇒ 表里的"落后笔数"是相对本表基准算的，不是相对今晨的尖。**
谁要拿这些数字说"某枝今天落后多少"，必须重新 fetch 再算，不能沿用本表。
