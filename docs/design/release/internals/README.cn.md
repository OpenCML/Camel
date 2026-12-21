# 实现说明（internals）

这一组是实现层面的架构设计，写给改编译器、运行时与标准库的人：第一篇是整体的分层与模块边界，其余按代码模块每个模块一篇，讲它解决什么问题、数据结构、流程、不变量，以及与相邻模块的接口。设计的规则与取舍在设计组（`../principles.cn.md` 与各主题目录），这里只引用。改变一个模块的行为或不变量的提交，同一笔改对应的那一篇。

| 文件 | 内容 |
|---|---|
| [overview.cn.md](overview.cn.md) | 总览：内核、`std`、`compiler` 三块与模块，块表、构建强制、登记与安装、产物 |
| [parse.cn.md](parse.cn.md) | 解析：记号、两条版面规则、手写的递归下降解析器、具象语法树、AST 构建 |
| [compile.cn.md](compile.cn.md) | 编译：各阶段的分工、GCT 的节点与树、模块的装载阶段、GIR 建图器的声明、建图、链接三步，捕获、类型与字面量的读取、`var` 的 SSA、编译期展开、标签与装饰块、输出 |
| [generics.cn.md](generics.cn.md) | 泛型与类型函数：类型变量、模板、调用点求解、实例、泛型函数作为值 |
| [names.cn.md](names.cn.md) | 命名空间与名字解析：命名空间不是对象、唯一的优先级规则、名字阶段与名字表、导入与 `using namespace`、歧义、模块的身份与导入的查找、失败的声明、C++ 命名空间约定 |
| [typecheck.cn.md](typecheck.cn.md) | 前端检查器：重载解析、检查器发起的泛型实例化、实例键、捕获分析 |
| [diagnostics.cn.md](diagnostics.cn.md) | 位置映射与诊断：`SourceContext`、origin 的继承、诊断的构造与显示、多错误报告、目录、按位置的语义查询 |
| [graph-model.cn.md](graph-model.cn.md) | 图模型：节点记录与输入表、节点种类表与端口组、区域表、`GraphView` 这一个读面、内容与拼写 |
| [graph-store.cn.md](graph-store.cn.md) | 图的存储：冻结图与草稿两种形态、版本线与编号、编码、编辑记录与撤销、图空间 |
| [facts.cn.md](facts.cn.md) | 事实：种类、锚点、读记录与失效、执行计划与规范顺序等派生数据放在哪里 |
| [rewrite.cn.md](rewrite.cn.md) | 改写：带多种写法的值、规则的编译与引擎、饱和与提取、`graph` 模块的句柄与编辑算子 |
| [cost-model.cn.md](cost-model.cn.md) | 代价模型：提取与 `by:` 怎样判断一种写法贵不贵，代价是各目标库给的函数值，被多处读的值只算一次 |
| [commit.cn.md](commit.cn.md) | 提交：会话怎样收口、封印检查查什么、按编辑种类分档的两项检查、遍的驱动在遍前遍后查什么 |
| [exec-plan.cn.md](exec-plan.cn.md) | 执行关系：各后端共用的那份计算、按版本的缓存（执行计划）、位置的值在哪、故障传播的要点、引用计数的行 |
| [nvm.cn.md](nvm.cn.md) | 节点虚拟机：参考执行器的走法、分支与尾调用的帧、对外入口 |
| [fvm.cn.md](fvm.cn.md) | 字节码虚拟机：字节码的格式与指令、编译与链接、解释循环、窥孔优化、给别的调度器执行字节码 |
| [jit.cn.md](jit.cn.md) | 机器码：无帧与有帧两种代码、编译管线、故障出口、与回收器的关系、何时编译 |
| [loops.cn.md](loops.cn.md) | 重复的执行：`LOOP`、`EACH` 在计划里的记录、三个事件、各后端怎样接 |
| [prl.cn.md](prl.cn.md) | 并行调度：一份镜像、分叉点与分叉指令、记号与拿走、汇合、故障与早停、内存与计数 |
| [faults.cn.md](faults.cn.md) | 同步与故障的执行：同步由图上的边表达、失败值 `T!` 是值、故障记在帧上并沿依赖传播、激活的出口决定去向、`try` 块的边界、递归上限 |
| [provenance.cn.md](provenance.cn.md) | 改写之后值在哪：每次改写由编辑接口记下新旧节点的对应与遍的身份，调试器与诊断沿记录读回 |
| [tail-calls.cn.md](tail-calls.cn.md) | 尾调用：判据只在计划里写一遍，各后端怎样兑现 |
| [macro.cn.md](macro.cn.md) | 宏求值器：三层、一轮的次序、求值怎样执行、上限 |
| [streams.cn.md](streams.cn.md) | 流的运行时：配方与活动、拉取协议、暂停与恢复、驻留执行 |
| [values-and-memory.cn.md](values-and-memory.cn.md) | 值与内存：槽与对象头、各种值的表示、内存来源与按大小的造值、持有与交还、区域、释放与分配、并行、图空间与类型空间的追踪回收、数据块与外部内存、原地更新、C++ 写的算子与模块、句柄与生成的程序 |
| [operators-and-resources.cn.md](operators-and-resources.cn.md) | 算子、登记与资源：算子记录与登记表、URI 与执行器、内建算子与模块的 C++ 算子、算子的契约、定义图、资源的表示与分析 |
| [modules-and-units.cn.md](modules-and-units.cn.md) | 模块、编译单位与模块缓存：模块对象、导入的解析、内核与编译器之间的装载接口、单位的产出与装载、缓存容器 |
| [host-and-install.cn.md](host-and-install.cn.md) | 宿主与安装：命令行程序、环境变量、入口参数、Python 绑定、嵌入的解释器、安装布局与 C++ 运行时 |
| [transforms.cn.md](transforms.cn.md) | 程序变换：规则集怎样被取用，共用的走图，`jvp`、`vmap`、`split`、`transpose` 各自怎样建图，拒绝怎样报告 |
| [autodiff.cn.md](autodiff.cn.md) | 求导库：切空间与求导的类型，`vjp`、`grad`、`with_grad` 的组合，自定义规则的标签，作对照的 C++ 引擎 |
| [optimizer.cn.md](optimizer.cn.md) | 优化器：用 Camel 写的 `opt::` 各遍，C++ 的 `std::opt` 与 `std::cxx::` 各遍，两套的对照 |
| [tensor.cn.md](tensor.cn.md) | 张量栈：算子定义的唯一登记、内核、实现选择与融合的记法、数据互通 |
| [onnx.cn.md](onnx.cn.md) | ONNX 导出：导出时的部分求值器、降低表、能力数据、模型值 |
| [cpp.cn.md](cpp.cn.md) | `std::cpp` 转译器：程序、函数、类型、算子译法、故障位置 |
| [tiles.cn.md](tiles.cn.md) | tiles 与 GPU 的编译路径：分段、驻留、降低、缓存、设备资源 |
| [pass-framework.cn.md](pass-framework.cn.md) | 遍的框架：三类遍与错误值、按算子 URI 登记、名字解析与参数绑定、施加一串遍、用 Camel 写的遍、驱动的钩子 |
| [clock-and-waits.cn.md](clock-and-waits.cn.md) | 时钟与等待：到达表、虚拟钟、`arrivesLater` 与到达钩子、各后端怎样等 |
| [tags-and-attributes.cn.md](tags-and-attributes.cn.md) | 标签与节点属性：标签登记、属性的键值与合并规则、各消费者的去向表 |
| [index-semantics.cn.md](index-semantics.cn.md) | 算子的下标语义：迭代域、访问、写、归约律、实例化函数、`splitDims` |
| [profile.cn.md](profile.cn.md) | 运行剖析：`std::profile` 会话的读数与开关，调试构建的事件追踪器 |
| [kernel-support.cn.md](kernel-support.cn.md) | 内核的支撑设施：进程级状态、日志、断言与 `GUARD`、诊断读数、小数据设施 |
| [stdlib-native.cn.md](stdlib-native.cn.md) | 标准库里的 C++ 模块：`state`、`ckpt`、`nn`、`random`、`sim` 与其余原生模块 |
| [tools.cn.md](tools.cn.md) | 随发行的工具：调试器、语言服务器、格式化、代码生成、剖析入口 |
