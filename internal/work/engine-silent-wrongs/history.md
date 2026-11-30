# 引擎反向的两处静默错数

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：合并。十二小时表第 8 格 的一部分。落地后删 library_forward_branch_join 的已知差异。

## 2026-11-30T14:39+08:00 决策者：安排

已从协调者队列撤出，由本机合并位合入。

## 2026-11-30T18:13+08:00 决策者：阶段

两处缺陷在 integration 上已由别的车（21eb0fb424 与 gradientFromRule）修好，本枝的实现与重复用例丢弃；收尾枝 dm/engine-silent-wrongs-2（补一行用例、去过时说明、重录 AST）与 autodiff-parity.mjs 冲突，换底后再合。教训：开工前没查同题是否已有人修。

## 2026-11-30T19:25+08:00 决策者：等构建位换底

`dm/engine-silent-wrongs-2`（91ad3bb3b5）与 integration 在 `scripts/autodiff-parity.mjs` 冲突，要换底后重编验证；我这边构建位已满（5 个），空出一个就派。
