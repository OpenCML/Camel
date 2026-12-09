# 实现说明（internals）

这一组是实现层面的架构设计，写给改编译器、运行时与标准库的人：第一篇是整体的分层与模块边界，其余按代码模块每个模块一篇，讲它解决什么问题、数据结构、流程、不变量，以及与相邻模块的接口。设计的规则与取舍在设计组（`../principles.cn.md` 与各主题目录），这里只引用。改变一个模块的行为或不变量的提交，同一笔改对应的那一篇。

| 文件 | 内容 |
|---|---|
| [overview.cn.md](overview.cn.md) | 总览：内核、`std`、`compiler` 三块与模块，块表、构建强制、登记与安装、产物 |
| [parse.cn.md](parse.cn.md) | 解析：记号、两条版面规则、手写的递归下降解析器、具象语法树、AST 构建 |
| [compile.cn.md](compile.cn.md) | 编译：GCT、模块装载阶段、GIR 建图器的声明、建图、链接三步，捕获、`var` 的降低、编译期展开 |
| [generics.cn.md](generics.cn.md) | 泛型与类型函数：类型变量、模板、调用点求解、实例、泛型函数作为值 |
| [names.cn.md](names.cn.md) | 命名空间与名字解析：唯一的优先级规则、导入与 `using namespace`、歧义、C++ 命名空间约定 |
| [diagnostics.cn.md](diagnostics.cn.md) | 位置映射与诊断：`SourceContext`、origin 的继承、诊断的构造与显示、多错误报告、目录、按位置的语义查询 |
| [graph-model.cn.md](graph-model.cn.md) | 图模型：节点记录与输入表、节点种类表与端口组、区域表、`GraphView` 这一个读面、内容与拼写 |
| [graph-store.cn.md](graph-store.cn.md) | 图的存储：冻结图与草稿两种形态、版本线与编号、编码、编辑记录与撤销、图空间 |
| [facts.cn.md](facts.cn.md) | 事实：种类、锚点、读记录与失效、执行计划与规范顺序等派生数据放在哪里 |
| [rewrite.cn.md](rewrite.cn.md) | 改写：带多种写法的值、规则的编译与引擎、饱和与提取、`graph` 模块的句柄与编辑算子 |
| [commit.cn.md](commit.cn.md) | 提交：会话怎样收口、封印检查查什么、按编辑种类分档的两项检查、遍的驱动在遍前遍后查什么 |
| [values-and-memory.cn.md](values-and-memory.cn.md) | 值与内存：对象头与三态计数、各种值的表示、持有与交还、释放、数据块、图空间的追踪回收、原地更新、生成的程序的句柄 |
| [operators-and-resources.cn.md](operators-and-resources.cn.md) | 算子、登记与资源：算子记录与登记表、URI 与执行器、内建算子与模块的 C++ 算子、算子的契约、定义图、资源的表示与分析 |
| [modules-and-units.cn.md](modules-and-units.cn.md) | 模块、编译单位与模块缓存：模块对象、导入的解析、内核与编译器之间的装载接口、单位的产出与装载、缓存容器 |
| [host-and-install.cn.md](host-and-install.cn.md) | 宿主与安装：命令行程序、环境变量、入口参数、Python 绑定、嵌入的解释器、安装布局与 C++ 运行时 |
