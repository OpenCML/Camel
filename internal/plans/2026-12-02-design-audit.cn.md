# 设计与实现的彻底审计（12-02）

负责人："必须按设计完整实现，你先做彻底的审计。"起因是 SSA：设计原则说 `var` 只是写法、没有可变实体，实现的默认降级却一直在图里建 `cell`，两套降级并存了一个月，难的写法一律"点名拒绝"。同样的"原则定了、实现停在旧样"可能不止这一处。这次把每份设计文档里的规定逐条对到代码上，列出全部差距，再按差距定"冻结前按设计做完"的施工。

## 一、每一条怎么记

每份设计文档里凡是"是什么、必须怎样、不许怎样"的规定，记一行：

| 列 | 写什么 |
|---|---|
| 规定 | 原文摘一句，带文件与小节号 |
| 现状 | 已实现 / 部分实现 / 未实现 / 与规定相反 / 有两套（新旧并存） |
| 证据 | 代码的 `文件:行`，或一条能跑的命令及其输出。没读到代码的写"未核"，不猜 |
| 差距 | 差什么，一句话 |
| 论文 | 论文正文是否陈述了这一条（CC 稿 `CC2027/paper/`，ECOOP 稿），引到哪一节 |
| 规模 | 补齐的大致改动面：涉及的文件、后端、是否动冻结块格式 |

"有两套"单列：新旧两种表示、两条路径、两个开关同时在用，哪怕旧的标着"对照"或"过渡"，也记下是谁还在走旧路。"点名拒绝"一类也记成"部分实现"，写清拒绝了哪些写法、语料里各几例。

## 二、范围与分工

全部设计都审，不挑。决策者自己核核心的图模型与变量、分支、效应几块，其余各组由车道只读审，决策者逐条复核"部分、未实现、相反、两套"四类之后才进总表。

| 组 | 谁审 |
|---|---|
| `docs/design-principles.cn.md` 第 2、3 节（图、区域、`var`、效应、值语义） | 决策者 |
| `docs/design/graph-model/`（目标节点集、节点卡片、语言构造的形状、迁移计划第 7 节各步、第 9 节问题的定案） | 决策者 |
| `docs/design/effects/`、`state/`、`repetition/`、`graph-editing/`、`graph-store/` | 决策者 |
| `docs/design-principles.cn.md` 其余各节 | 车道 |
| `architecture/`、`op-semantics/`、`generic-structure/`、`indexed-computation/`、`arrays-memory/` | 车道 |
| `graph-native-optimizer/`、`rewrite/`、`program-transforms/`、`incremental/`、`defunctionalization/` | 车道 |
| `training/`、`parallel-scheduling/`、`concurrency/`、`io-concurrency-streams/`、`gpu/`、`tiles-route/`、`tiles-targets/` | 车道 |
| `cli/`、`cpp-standalone/`、`stdlib/`、`testing/`、`showcase/`、`public-repo/` | 车道 |

## 三、交付

- 车道每组交一页 `internal/reports/2026-12-02-audit-<组>.cn.md`，表格照第一节，只读、不改代码、不改设计文档。北京 15:00 前全部交齐，做完一组交一组。
- 决策者把复核过的行汇成总表 `internal/reports/2026-12-02-design-audit.cn.md`。第一张表列"论文陈述了、实现不符"的全部条目；第二张列其余差距。每条注明冻结前做还是冻结后做，冻结后做的要负责人点头。
- 总表交负责人之后，再按它排"按设计完整实现"的施工。在那之前，已在做的 SSA、`prl`、N4 不停。
