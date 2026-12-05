# 0.3.0 的设计文档（重写中）

这里是 0.3.0 发布时要成立的设计：设计原则、目标架构与各主题的设计文档组，全部按 0.3.0 的最终目标从头重写，不在旧稿上修补。写完、核对过、与实现对齐后，整组替换 `docs/design-principles.cn.md`、`docs/design/architecture/` 与 `docs/design/<主题>/` 的旧文档。

## 规范地位

- 这里的一份文档经审定后，就是 0.3.0 施工的依据：设计原则由负责人审定，目标架构与主题文档由决策者审定。审定的文档在下表"状态"一栏写"已审定"。
- 一份文档已审定，它取代的旧文档就只作现状参考，不再是依据；两者冲突以这里为准，冲突本身记为实现欠账。
- 尚未审定的，旧文档照旧是依据。例外：负责人已经逐条裁定、记进 `docs/design-principles-log.cn.md` 的条目即时生效，旧文档里与它相反的句子作废，施工按裁定做。
- 替换时只是把审定过的文档挪到正式位置，内容不再改。

## 写法

- 只写 0.3.0 发布时成立的规则与设计。要落地的特性直接写成规则，不写"暂定""将来""现状"。
- 不写日期、署名与来历；裁定的来历记在 `docs/design-principles-log.cn.md`。
- 设计原则保留现有的节号：代码、测试与文档里按"design principles N.M"引用它。条目可以合并、重写；作废的节保留标题，写"已取消"。
- 层级：设计原则是语言规则，其余都服从它；目标架构写实现的形态；主题文档写一个主题的设计与取舍，引用原则与架构，不重复它们；语言参考与教程最后从这里重写。
- 中文为准；英文译本在中文审定后整篇译出。

## 文档

| 文档 | 取代 | 状态 |
|---|---|---|
| `principles.cn.md` 设计原则 | `docs/design-principles.cn.md` | 起草中（初稿已成，决策者审阅中，待裁项逐条定） |
| 目标架构（写成后放在本目录） | `docs/design/architecture/` | 未开始 |
| 主题文档组（15 组，见下表） | `docs/design/<主题>/` | 开写中 |

主题分组（决策者拟，开写时可再并拆）：

| 主题目录 | 取代的旧组 | 依赖未定的讨论 |
|---|---|---|
| `graph-model/` 图模型与存储（初稿，决策者审阅中） | graph-model、graph-store | — |
| `evaluation/` 求值、效应与资源（初稿，决策者审阅中） | effects、state、concurrency | — |
| `repetition/` 重复与并行调度（初稿，决策者审阅中） | repetition、parallel-scheduling | — |
| `streams/` 流（驻留执行的调度一侧在 `repetition/`）（初稿，决策者审阅中） | io-concurrency-streams | — |
| `types/` 类型、泛型与类型函数（初稿，决策者审阅中） | generic-structure、generic-values | — |
| `operators/` 算子语义与数值（初稿，决策者审阅中） | op-semantics | — |
| `arrays/` 数组、张量与内存（初稿，决策者审阅中） | arrays-memory | — |
| `graph-editing/` 图编辑：规则、事实、`view`/`edit` | graph-editing、rewrite | 图编辑设计讨论（`internal/work/graph-editing-design`） |
| `optimizer/` 用 Camel 写的优化器 | graph-native-optimizer、defunctionalization | 同上 |
| `transforms/` 程序变换与训练（初稿，决策者审阅中） | program-transforms、training | — |
| `backends/` 执行后端与 `std::cpp`（初稿，决策者审阅中） | cpp-standalone | — |
| `gpu/` GPU 与 tiles（初稿，决策者审阅中） | gpu、tiles-route、tiles-targets、indexed-computation | — |
| `modules/` 模块、编译单位与缓存（初稿，决策者审阅中） | module-cache、stdlib | — |
| `pipeline/` 命令行与流水线（初稿，决策者审阅中） | cli | — |
| `testing/` 检验与测试（初稿，决策者审阅中） | testing | — |

不进 0.3.0 设计的：`incremental`（归 0.4.0）；`showcase`、`public-repo`（不是设计，移出 `docs/design`）。
