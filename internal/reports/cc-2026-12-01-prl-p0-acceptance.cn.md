# P0（有根交接）五组读数 — D-1201-114 ⑤

读数取自 **不含任何车道枝的 integration 尖**（P0 已由 `f5b38a7248 Merge lane/prl-parallel-handoff-roots into integration` 合入，带进 `3821aa8def`/`ede1a38737`）。

## 四件套
| 项 | 值 |
|---|---|
| 树 sha（detached HEAD） | `91a9e315edb114c0ebb32103ea03b0f567451fc3` |
| `camel` sha256 | `4076f2c8f3beadfcd4fcb17b7e4199595926cf861e0e88b1690a92538dfa94ff` |
| 构建完成时刻（本地） | 2026-12-01 17:19:39（`out/latest/bin/camel` 主机 mtime 2026-12-01T17:19:25） |
| 构建命令 | `camel-remote.ps1 -Path D:\Temp\bh-width -Plan test/plans/smoke/core.plan.toml -Tier fast -Jobs 1`（BUILD_EXIT=0，smoke 3/3） |

构建树：`D:\Temp\bh-width`（Linux 侧 `/home/zjwei/camel-work/bh-width`），构建机 `88zjwei`。
夹具：`test/cases/stress/handoff_prl_poison.cml`，判据 `15729940`（20 轮）。
`-t N` = 工作线程数（不是测试并行数 `-Jobs`）。不计时；只记正确/非正确次数。

## 五组

| # | 组 | 分母 | 正确 | 非正确 | rc=134 | rc=139 | `gave_up` |
|---|---|---|---|---|---|---|---|
| 1 | 开 poison，默认宽度 | 300 | 300 | 0 | 0 | 0 | 0 |
| 2 | 开 poison，`-t 8` | 300 | 300 | 0 | 0 | 0 | 0 |
| 3 | 开 poison，`-t 1` | 300 | 300 | 0 | 0 | 0 | 0 |
| 4 | 不开 poison，默认宽度 | 300 | 300 | 0 | 0 | 0 | 0 |

四组均满 300 次跑完，**非正确一次都没有**，故无"非正确原文"可贴；`rc=134`（检测器）与 `rc=139`（陈旧读）均为 0；每次运行的 stderr 里 `gave_up` 出现次数累计为 0（四组合计 0）。

主机 load 起始 46.85 / 38.34 / 40.79（他人负载）；poison 正确性对负载不敏感，墙钟时间不适用。

## 5. `prl_handoff_functional` 的 `gave_up` 计数

命令：`node scripts/test.js test/plans/feat/para/prl_handoff_functional.plan.toml --tier fast`
结果：`[SUMMARY] total: 4, pass: 4, fail: 0`，rc=0。
日志中 `gave_up` 出现次数：**0**。
（四条时延已在既有记录里，本页不重复。）

## 结论
P0 的五组在尖 `91a9e315ed` 上全绿：poison 三档宽度与无毒共 1200 次全部 300/300 正确，0 信号、0 `gave_up`；functional 4/4 绿且 0 `gave_up`。`poison` 的不变量（每次安全点强制次收集、被逐出的地址在下一次读时必被发现）在这一尖上没有一次被破。
