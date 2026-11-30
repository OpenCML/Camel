# 发布 0.3.0 正式版

## 2026-11-30T15:31+08:00 决策者：阶段

立项，当前阶段：讨论。

## 2026-11-30T15:31+08:00 决策者：要求

负责人 2026-11-30：CC 截稿后发布 0.3.0 正式版，发布前要做的事记在这里，一件一行，各自是一个事项。

- cases-layout：用例目录按特性树组织（含测试三类整理留到截稿后的迁移）。

## 2026-11-30T18:15+08:00 协调者：0.2.49 已发布，善后记录在 `internal/reports/2026-11-30-release-0-2-49.cn.md`

事实（已核）：`main` == `v0.2.49^{commit}` == `9ea375b2bc`；远端 tag 在；`release/*` 与 `maintenance/*` 在 `ls-remote` 上 0 条；`integration` **已经含 `main`**（`integration..main` = 0，由 `4529936f9f Merge develop into integration` 带来）、`integration..develop` = 0、尖上 `package.json` = `0.2.50`。闸门每腿 5120 例：win-x64 9 红 / linux-x64 5 红 / macos-arm64 7 红（v0.2.48 是 16/13/54）。

0.2.50 的下一轮第一件事：定位三平台都红的 `frontend.ast_record_changed`（它来自 14:34 之后、没进 tag 的那批 ast record 改动）。
