# 报告索引

> `internal/reports/` 里的页。**这一页由 `node scripts/reports-index.mjs` 从目录生成，不要手改**；
> 页的正文才是记录，这里只回答"这个目录里有什么、哪一天写的、叫什么"。
>
> 加了一页之后跑一次同一条命令；`--check` 只比较、不写，用来发现有人手改过这一页。

## 索引：11 页（`<日期>-<主题>.cn.md`）

| 日期 | 主题 |
| --- | --- |
| 2026-12-12 | [`2026-12-12-all-backends-supplement.cn`](2026-12-12-all-backends-supplement.cn.md) — 全后端补读（同一选择集，12 个后端）：`fa4f747b88` |
| 2026-12-12 | [`2026-12-12-loop-value-shapes.cn`](2026-12-12-loop-value-shapes.cn.md) — `loop` 的值：形状四格，与 204 红表对账 |
| 2026-12-12 | [`2026-12-12-morning-coordinator.cn`](2026-12-12-morning-coordinator.cn.md) — 2026-12-12 上午协调者报点（北京时间 10:00） |
| 2026-12-11 | [`2026-12-11-1400-coordinator.cn`](2026-12-11-1400-coordinator.cn.md) — 14:00 报点（release-0-3-0 收尾） |
| 2026-12-11 | [`2026-12-11-2200-coordinator.cn`](2026-12-11-2200-coordinator.cn.md) — 22:00 报点（release-0-3-0） |
| 2026-12-11 | [`2026-12-11-midmorning-coordinator.cn`](2026-12-11-midmorning-coordinator.cn.md) — release-0-3-0 协调者报点（188 落定后，09:00） |
| 2026-12-11 | [`2026-12-11-morning-coordinator.cn`](2026-12-11-morning-coordinator.cn.md) — release-0-3-0 协调者报点（10:00） |
| 2026-12-11 | [`2026-12-11-night-coordinator.cn`](2026-12-11-night-coordinator.cn.md) — 12-11 凌晨报点（05:45 北京时间） |
| 2026-12-10 | [`2026-12-10-nocostmodel-extract-runs-the-graph.cn`](2026-12-10-nocostmodel-extract-runs-the-graph.cn.md) — `NoCostModel` 是个错标签：真因是抽取时 run 了正在被抽取的图 |
| 2026-12-08 | [`2026-12-08-array-reduction-counts-replacement.cn`](2026-12-08-array-reduction-counts-replacement.cn.md) — `array_reduction_kernels` 的 50 / 1：测的是什么，删 `:mark/*_arr` 之后从哪读 |
| 2026-12-07 | [`2026-12-07-libcamel-pass-kernels.cn`](2026-12-07-libcamel-pass-kernels.cn.md) — libcamel 的 pass 登记表：一个宏、两条表、四条登记 |

## 格式不合：2 页

> 文件名里没有日期、或正文开头没有 `#` 标题的 `.cn.md` 页。它们照样列在这里，没有静默跳过；
> 上面的索引与这一节合起来，恰好各点一次目录里每一个 `.cn.md` 页。

- `2026-12-12-release-0-3-0-notes-draft.cn.md` — 日期 2026-12-12，正文里（前 40 行）没有 `#` 标题
- `prl-each-readings.cn.md` — 文件名里没有日期

## 其余页：3 页（文件名不是 `<日期>-<主题>.cn.md`）

> 目录里的旧命名页。它们不在上面的两节里，但也不该只靠 `ls` 找，所以一并列出、不并入索引：
> 索引的条数是 `.cn.md` 页数，这一节单独计数。

- 2026-12-11 `2026-12-11-github-ssh-handshake.md` — 工作站到 GitHub 的 SSH 握手：十趟读数
- 2026-12-10 `2026-12-10-extract-cost-reach-repro.md` — 抽取的代价调用与多写法图：最小复现（`C-1210-802` 的附件）
- 2026-12-10 `2026-12-10-release-coordination.md` — release-0-3-0 协调读数（12-10 早）
