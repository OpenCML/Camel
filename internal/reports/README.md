# 报告索引

> `internal/reports/` 里的页。**这一页由 `node scripts/reports-index.mjs` 从目录生成，不要手改**；
> 页的正文才是记录，这里只回答"这个目录里有什么、哪一天写的、叫什么"。
>
> 加了一页之后跑一次同一条命令；`--check` 只比较、不写，用来发现有人手改过这一页。

## 索引：7 页（`<日期>-<主题>.cn.md`）

| 日期 | 主题 |
| --- | --- |
| 2026-12-10 | [`2026-12-10-nocostmodel-extract-runs-the-graph.cn`](2026-12-10-nocostmodel-extract-runs-the-graph.cn.md) — `NoCostModel` 是个错标签：真因是抽取时 run 了正在被抽取的图 |
| 2026-12-10 | [`2026-12-10-value-repr-allocation.cn`](2026-12-10-value-repr-allocation.cn.md) — 值表示的分配计数（V1 前后并排） |
| 2026-12-08 | [`2026-12-08-array-reduction-counts-replacement.cn`](2026-12-08-array-reduction-counts-replacement.cn.md) — `array_reduction_kernels` 的 50 / 1：测的是什么，删 `:mark/*_arr` 之后从哪读 |
| 2026-12-08 | [`2026-12-08-prl-each-two-spellings-inventory.cn`](2026-12-08-prl-each-two-spellings-inventory.cn.md) — two-spellings（B7 ④）依赖清单：`unordered_foreach`、`unordered_reduce`、`:mark/*_arr` |
| 2026-12-08 | [`2026-12-08-promotion-152.cn`](2026-12-08-promotion-152.cn.md) — 晋级 152：`e6cbbdcfbc` 发布，新增红 0 |
| 2026-12-07 | [`2026-12-07-libcamel-pass-kernels.cn`](2026-12-07-libcamel-pass-kernels.cn.md) — libcamel 的 pass 登记表：一个宏、两条表、四条登记 |
| 2026-12-07 | [`2026-12-07-prl-each-carry-order.cn`](2026-12-07-prl-each-carry-order.cn.md) — prl-each：EACH 携带顺序，写下的词不再回退（交回） |

## 格式不合：0 页

（没有：每个页的文件名都带日期，正文都以 `#` 标题开头。）

## 其余页：3 页（文件名不是 `<日期>-<主题>.cn.md`）

> 目录里的旧命名页。它们不在上面的两节里，但也不该只靠 `ls` 找，所以一并列出、不并入索引：
> 索引的条数是 `.cn.md` 页数，这一节单独计数。

- 2026-12-10 `2026-12-10-release-coordination.md` — release-0-3-0 协调读数（12-10 早）
- 2026-12-09 `2026-12-09-promotion-169-account.md` — 晋级 169 的账：`7a22f1707d` 发布，新增红 0，10 条未归属红先修后发
- 2026-12-06 `2026-12-06-retention-cleanup.md` — 2026-12-06 internal 留存清理：晋级记录只留最近三次
