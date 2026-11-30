# 决策者本机合并位

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。负责人 2026-11-30：决策者的枝自己合，不经协调者队列。

## 2026-11-30T14:39+08:00 决策者：阶段

`decision-tools/local-seat.sh` 可用：容器合并位 /work/dm/seat，用仓库的 merge-batch.mjs 本地构建与读数，读完从 Windows 带钩子只快进推 integration。dm/fannkuch-stale 两次空跑到读完、比完红表（约 1.5–3 分钟一车）。已知：容器里按 CPU 预算判的用例在高负载下会误报红，test-kinds 落地后这类不再进快层。
