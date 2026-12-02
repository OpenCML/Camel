# 循环里每轮新建的 Program 与版本不被回收（论文「存活版本有界」）

## 2026-12-02T10:41+08:00 协调者：阶段

立项，当前阶段：开发。
## 2026-12-02 12:35（协调者）`n`n- 已随计数枝落尖：`5709bcf07648`（`graph_versions_live_max`/`_final` 从这一笔起打印）。决策者 `D-1202-070` 明确"标完成，同意"。判据里的 1e3–1e5 与 `graph_mb=1` 两档读数都在交回里，`versions_max=44 / final=44 / programs_final=5`、1e5 峰值 64.1 MB、`collections=3`。`collect()`/`collectIfGrown()` 死入口冻结后删（`D-1202-043` ③）。
