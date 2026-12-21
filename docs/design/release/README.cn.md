# 0.3.0 的设计文档（重写中）

这里是 0.3.0 发布时要成立的设计：设计原则、目标架构与各主题的设计文档组，全部按 0.3.0 的最终目标从头重写，不在旧稿上修补。写完、核对过、与实现对齐后，整组替换 `docs/design-principles.cn.md`、`docs/design/architecture/` 与 `docs/design/<主题>/` 的旧文档。

## 规范地位

- 这里的一份文档经审定后，就是 0.3.0 施工的依据：设计原则、目标架构与主题文档各自逐篇审定。审定的文档在下表"状态"一栏写"已审定"。
- 一份文档已审定，它取代的旧文档就只作现状参考，不再是依据；两者冲突以这里为准，冲突本身记为实现欠账。
- 尚未审定的，旧文档照旧是依据。例外：已经逐条裁定、记进 `docs/design-principles-log.cn.md` 的条目即时生效，旧文档里与它相反的句子作废，施工按裁定做。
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
| 主题文档组（17 组，见下表） | `docs/design/<主题>/` | 开写中 |

0.3.0 发布前，`internals`、`reference`、`tutorial` 三组写在本目录的 `internals/`、`reference/`、`tutorial/` 下，与设计组一起审定，发布时挪到上表的正式位置。

施工用的实施稿（分步改哪里、怎样验收）不是这四组的文档，施工完归档。

主题分组按"一个设计问题一组"切分，组与组之间的接口就是架构里的接口；上半是"程序是什么意思"（语言语义），下半是"程序怎样被处理与执行"（系统）。每组的 README 写明它回答的问题、读者、包含的篇与同相邻组的边界；一个事实只在一处写，别处链接。设计组只写为什么与用户看不见的设计，语言规则的完整写法在 [参考](reference/README.cn.md)。

语言语义：

| 主题目录 | 这组回答的问题 | 取代的旧组 |
|---|---|---|
| [graph-model/](graph-model/README.cn.md) 程序与图 | 图由什么组成、怎样存放与版本化、身份是什么 | graph-model、graph-store |
| [evaluation/](evaluation/README.cn.md) 求值与效应 | 哪些节点执行、按什么先后；资源、引用与状态；`sync`、`atomic` 与并发；故障与取消 | effects、state、concurrency |
| [structures/](structures/README.cn.md) 结构 | 分支、重复与汇合在图上是什么：`PICK`、`each`/`loop`、交付、按到达、`JOIN` 与摊开 | 分支、repetition |
| [streams/](streams/README.cn.md) 流与时间 | 随时间到来的值是什么：来源、拉取、`collect` 边界、到达与等待 | io-concurrency-streams |
| [types/](types/README.cn.md) 类型 | 类型的身份、泛型实例、类型函数、按结构展开、可空与失败 | generic-structure、generic-values |
| [values/](values/README.cn.md) 值与内存 | 数组与张量、值的身份与复制、原地更新、回收、数据块 | arrays-memory |
| [operators/](operators/README.cn.md) 算子与数值 | 算子定义、性质与定律、整数与浮点、数值许可 | op-semantics |
| [staging/](staging/README.cn.md) 分阶段 | 标签与装饰器、`macro`、`static` 与 `constas`、造图时的求值器 | 散在原则第 6、8 节与 types、pipeline 各组 |

系统：

| 主题目录 | 这组回答的问题 | 取代的旧组 |
|---|---|---|
| [passes/](passes/README.cn.md) 遍与流水线 | 遍即函数、流水线的规则、`std::run`、遍的参数与前提 | cli（遍与流水线部分） |
| [graph-editing/](graph-editing/README.cn.md) 图编辑 | 规则、事实、`edit`、写法与饱和、策略组合子 | graph-editing、rewrite |
| [optimizer/](optimizer/README.cn.md) 用 Camel 写的优化器 | `std::opt` 的组成、去函数化、调用与循环优化 | graph-native-optimizer、defunctionalization |
| [transforms/](transforms/README.cn.md) 程序变换 | 前向、转置、批处理、求导、训练 | program-transforms、training |
| [execution/](execution/README.cn.md) 执行 | 执行关系（后端共用的计算）、nvm/fvm/jit/prl、并行调度、驻留执行 | cpp-standalone（执行部分） |
| [targets/](targets/README.cn.md) 目标与部署 | `std::cpp`、tiles 与 GPU、放置、局部改写、宿主边界 | cpp-standalone、gpu、tiles-route、tiles-targets、indexed-computation |
| [modules/](modules/README.cn.md) 模块与编译单位 | 模块、单位、缓存、库与标准库的组织 | module-cache、stdlib |
| [tooling/](tooling/README.cn.md) 命令行、诊断与工具 | 命令行、诊断的格式与登记、调试器 | cli（命令行部分） |
| [testing/](testing/README.cn.md) 检验 | 一致性、差分、规则检验、测试体系 | testing |

不进 0.3.0 设计的：`incremental`（归 0.4.0）；`showcase`、`public-repo`（不是设计，移出 `docs/design`）。
