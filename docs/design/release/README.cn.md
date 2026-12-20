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
- 层级：设计原则是语言规则，其余都服从它。原则只写对整个语言成立的规则与取舍，一句到一小段；具体写法、边界情况、诊断名放在主题文档里，原则一句指过去。主题文档写一个主题的设计与取舍，引用原则，不重复它。实现的形态不写在这里，写在 `docs/internals/`（下节）。
- 中文为准；英文译本在中文审定后整篇译出。

## 文档的四组

0.3.0 的文档按读者分成四组；四组用同一套主题名与模块名，互相链接。

| 组 | 读者 | 内容 | 审定与更新 | 取代 |
|---|---|---|---|---|
| 设计（本目录：`principles.cn.md` 与主题文档组） | 设计与评审语言的人 | 设计原则；各主题的设计细则与取舍 | 按"规范地位"一节审定；只随设计裁定改 | `docs/design-principles.cn.md`、`docs/design/<主题>/` |
| `docs/internals/` | 改编译器、运行时与标准库的人 | 实现层面的架构设计：第一篇是整体的分层与模块边界，其余按代码模块每个模块一篇，写这个模块应当怎样实现——数据结构、各执行器的做法、不变量、模块之间的接口 | 改变模块行为或不变量的提交，同一笔改对应的那篇 | `docs/design/architecture/`、`docs/technical/` |
| `docs/reference/` | 查语言规则的人 | 规范性的语言参考与标准库参考，按主题成篇 | 从设计组写出；设计裁定落地时同步改 | `docs/language/`、`docs/stdlib-reference.md` |
| `docs/tutorial/` | 初学者 | 教程，由浅入深，按主题成章 | 最后从设计与参考重写 | 同目录的旧教程 |

设计组的状态：

| 文档 | 取代 | 状态 |
|---|---|---|
| `principles.cn.md` 设计原则 | `docs/design-principles.cn.md` | 草稿 |
| 主题文档组（16 组，见下表） | `docs/design/<主题>/` | 开写中 |

0.3.0 发布前，`internals`、`reference`、`tutorial` 三组写在本目录的 `internals/`、`reference/`、`tutorial/` 下，与设计组一起审定，发布时挪到上表的正式位置。

施工用的实施稿（分步改哪里、怎样验收）不是这四组的文档，放在仓库根的 `internal/work/`，施工完归档。

主题分组（决策者拟，开写时可再并拆）：

| 主题目录 | 取代的旧组 | 依赖未定的讨论 |
|---|---|---|
| `graph-model/` 图模型与存储（草稿） | graph-model、graph-store | — |
| `evaluation/` 求值、效应与资源（草稿） | effects、state、concurrency | — |
| `pick-join/` 挑与接：`PICK` 与 `JOIN`（草稿） | 分支（原散在 graph-model、evaluation） | — |
| `repetition/` 重复与并行调度（草稿） | repetition、parallel-scheduling | — |
| `streams/` 流（草稿） | io-concurrency-streams | — |
| `types/` 类型、泛型与类型函数（草稿） | generic-structure、generic-values | — |
| `operators/` 算子语义与数值（草稿；`integers.cn.md` 已审） | op-semantics | — |
| `arrays/` 数组、张量与内存（草稿） | arrays-memory | — |
| `graph-editing/` 图编辑：规则、事实、`view`/`edit` | graph-editing、rewrite | 图编辑设计讨论（`internal/work/graph-editing-design`） |
| `optimizer/` 用 Camel 写的优化器 | graph-native-optimizer、defunctionalization | 同上 |
| `transforms/` 程序变换与训练（草稿） | program-transforms、training | — |
| `backends/` 执行后端与 `std::cpp`（草稿） | cpp-standalone | — |
| `gpu/` GPU 与 tiles（草稿） | gpu、tiles-route、tiles-targets、indexed-computation | — |
| `modules/` 模块、编译单位与缓存（草稿） | module-cache、stdlib | — |
| `pipeline/` 命令行与流水线（草稿） | cli | — |
| `testing/` 检验与测试（草稿） | testing | — |

不进 0.3.0 设计的：`incremental`（归 0.4.0）；`showcase`、`public-repo`（不是设计，移出 `docs/design`）。
