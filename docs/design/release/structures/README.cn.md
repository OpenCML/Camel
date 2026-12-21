# 结构：分支、重复与汇合

## 这组回答的问题

图上"跑哪些子图、跑几次、结果怎样交出"是怎样的结构：几段不同的子图挑一段是什么，同一段对很多输入都跑是什么，几段依次交出、一轮放进零个一个或一串又是什么。这组把四种形状放在一起想：

- 同一张子图、跑一次：调用（`CALL`、`FUNC`，属 [图模型](../graph-model/README.cn.md)）；
- 不同的几张、挑一个跑：`PICK`（[pick.cn.md](pick.cn.md)）；
- 同一张、对很多输入都跑，按位置交出：`EACH`、`LOOP`（[repetition.cn.md](repetition.cn.md)）；
- 不同的几张、全都跑，按位置交出：`JOIN`（[join.cn.md](join.cn.md)）。

判据是原则 2.2：决定图的哪一部分何时执行的信息在图的结构上，由引擎直接识别，算子不在运行时回头调用执行引擎。所以这四种是结构，数组的 `concat` 是算子。重复要是写成"把元素函数交给一个内置算子"的黑盒，"怎样逐个元素跑"就藏在各后端的内核里，融合、求导、批处理只能为每个算子单写规则；重复本身是图上的结构，遍才看得见"各轮互不依赖"。

## 读者

- 写程序的人：什么时候写 `loop`、什么时候写 `each`，推导式与 `map` 的区别，`each arrived` 与 `->first` 停在哪里，`...` 摊开怎样落到图上。
- 写库与遍的人：库里的重复怎样用这几样写，`EACH` 由什么组成，什么时候可以把 `LOOP` 改写成 `EACH`。
- 写后端的人：这些结构的执行归 [执行](../execution/README.cn.md)，本组只定义含义。

## 本组文件

| 文件 | 内容 |
|---|---|
| [pick.cn.md](pick.cn.md) | `PICK`：什么落成它；段是区域、只有挑中的执行；遍与执行 |
| [repetition.cn.md](repetition.cn.md) | 两种重复 `each`、`loop` 的语义，推导式，`EACH` 节点，`LOOP` 改写成 `EACH`，库里的重复，归约的分组 |
| [delivery.cn.md](delivery.cn.md) | 重复交出什么：重复的值是各轮的值按位置排成的序列；交付由期望类型定；`each arrived` 与 `->first` |
| [join.cn.md](join.cn.md) | `JOIN`：一轮或一项放进去几个，`...` 摊开，拉取时的子活动，融合与尾展开两个遍 |

## 与相邻组的边界

- [图模型](../graph-model/README.cn.md)：节点种类、区域、端口组的数据模型；本组定义 `PICK`、`JOIN`、`LOOP`、`EACH` 的含义与汇合方式。
- [求值与效应](../evaluation/README.cn.md)："被用到"、冲突判定、`do atomic`、取消；本组用它的冲突判定决定 `LOOP` 能否改写成 `EACH`。
- [流与时间](../streams/README.cn.md)：流是值、拉取、扇出、效应在消费处发生；流可以作 `EACH` 的迭代空间，`merge` 用 `each arrived` 写。
- [执行](../execution/README.cn.md)：各后端怎样跑同一个重复、`std::prl` 的调度、驻留执行；本组只说"结果是什么"。
- [优化器](../optimizer/README.cn.md)、[程序变换](../transforms/README.cn.md)：`LOOP` 改写成 `EACH`、融合与尾展开是优化遍；求导与批处理对这些结构的变换。
- [值与内存](../values/README.cn.md)：`EACH` 收集的结果一次分配、各轮写自己的位置；`pairwise_fold` 靠原地更新复用存储。
