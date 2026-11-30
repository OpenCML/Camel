# 杂项

## 2026-11-30T14:07+08:00 决策者：阶段

立项，当前阶段：开发。不值得单独立项的小事各追加一条，办完写一句结果。

## 2026-11-30T14:18+08:00 协调者：枝与远端的清理

13 条 `ahead 0` 的枝逐个「打 `archive/lane/<名>-2026-11-30` 标签 → 核树（status 0、树 HEAD=枝尖、无未跟踪）→ `worktree remove`（未用 force）→ `branch -D` → 复核」，释放 10 棵树、跳过 0 条；判断「无活会话」用 `panel.running` + 宿主 `/proc/<pid>/cwd` 三证。远端非 `dm/`、非 `*-dev` 只剩 `main`/`develop`/`integration`（删 27 条，晋级不再往远端推 `record/*`）。
