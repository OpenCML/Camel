# 实现说明（internals）

这一组写给改编译器、运行时与标准库的人：按组件写实现应当怎样，每篇讲组件的职责、边界与接口、必须成立的不变式、有语义分量的数据结构。整体的分层与模块边界见 [overview.cn.md](overview.cn.md)；语言的规则与取舍在 `../design-principles.cn.md` 与设计组各目录，这里只引用。逐函数的步骤与字段细节属于代码注释，不在这里。改变一个组件的边界或不变式的提交，同一笔改对应的那一篇。

| 文件 | 回答的问题 |
|---|---|
| [overview.cn.md](overview.cn.md) | 系统分哪几层、哪几块；块表与构建怎样强制边界；内核的进程级设施；各篇之间的依赖方向 |
| [architecture.cn.md](architecture.cn.md) | 哪几件事在整个仓库里只许有一处；哪些检查守着它们；各部分该有多大；头文件牵连与命名空间怎样控制 |
| [graph-store.cn.md](graph-store.cn.md) | 图在内存里是什么、怎样冻结与编辑、版本怎样换代、提交时查什么、改写后值怎样追溯 |
| [facts.cn.md](facts.cn.md) | 效应、资源、故障、可安排等派生信息由谁算、挂在哪、怎样失效；标签与节点属性在事实层的位置 |
| [operators.cn.md](operators.cn.md) | 一个算子的完整定义含什么、实现怎样挂在定义上、资源怎样表示、张量栈与下标语义、代价的分工 |
| [exec-relation.cn.md](exec-relation.cn.md) | 后端共用的那份计算（执行关系）算什么、执行计划是它的缓存、重复、尾调用、故障传播、时钟与流怎样落在其上 |
| [nvm.cn.md](nvm.cn.md) | 参考执行器必须守什么；宏求值器作为同一套的另一个后端 |
| [fvm-jit.cn.md](fvm-jit.cn.md) | 字节码与机器码从哪来、解释循环与 JIT 各必须守什么 |
| [prl.cn.md](prl.cn.md) | 并行调度只管什么、分叉与汇合的协议、并行下结果与故障为何与单线程一致 |
| [values-memory.cn.md](values-memory.cn.md) | 值怎样表示、内存怎样来、怎样持有与释放、图空间与类型空间的回收、原生模块的二进制接口 |
| [slot-ownership.cn.md](slot-ownership.cn.md) | 帧槽持有引用的唯一规则：计划在哪里复制、移动、交还，分支、循环、调用、故障与并行怎样服从它，怎样静态核对 |
| [frontend.cn.md](frontend.cn.md) | 前端分哪几个阶段、各阶段的边界与不变式；位置映射与诊断 |
| [modules-units.cn.md](modules-units.cn.md) | 模块与编译单位是什么、导入怎样解析、单位怎样装载、缓存的容器与键 |
| [passes-rewrite.cn.md](passes-rewrite.cn.md) | 遍怎样登记与施加、写法与规则怎样改写图、优化器的边界 |
| [transforms-tiles.cn.md](transforms-tiles.cn.md) | 前向、转置、批处理变换与求导库怎样建图；tiles、ONNX、`std::cpp` 作为图之上的目标库守什么 |
| [host-tools.cn.md](host-tools.cn.md) | 命令行、Python 绑定与安装怎样与内核相接；调试器等工具对观察者的要求；运行剖析；标准库里 C++ 模块的接线 |
