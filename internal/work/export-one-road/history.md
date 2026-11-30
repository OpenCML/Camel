# 导出一条路：遍只作用于拿到的函数；主案例反向导出

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。十二小时表第 7 格。

## 2026-11-30T17:10+08:00 读数：换底"干净但错"的坑（`lane-block-hash` 实测）

`lane/mrf-width-reduction` 换底时出现一次**没有冲突、没有未合并路径、产物树却是错的**：整合侧在 fork 之后新增的 89 个 `internal/work/**` 文件被静默丢掉，`diff --stat origin/integration..HEAD` 从 24 文件变成 115 文件，而区间里没有任何一笔触及那些路径。抓到它的是"`diff --stat` 只含自己文件"这条检查。处理：`reset --hard` 回原尖重做（原尖打 `tmp/pre-mrf-rebase` 标签），第二次产物树完整。⇒ **换底后必做两件事**：① `diff --stat origin/integration..HEAD` 只含自己的文件；② 区间里没有出现别人的路径。
