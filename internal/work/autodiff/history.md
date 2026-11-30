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
