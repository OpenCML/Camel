# 语言参考

这一组是 Camel 的规范性语言参考，给查语言规则的人：每条规则写清语法与含义、边界情况与出错时报的诊断；规则的理由与取舍在设计组，这里只指向原则的节号。

Camel 是图原生的通用编程语言：源码写下的就是计算图，每个语言元素对应图上的一块结构，编译、优化、求导、导出、执行都是对图的变换（遍）。本参考与设计原则冲突时以原则为准。

## 记法

- 语法用近似 BNF 的写法：`*` 零次或多次，`?` 可选，`|` 选择，引号内是字面符号。
- 示例以 `camel` 代码块给出；诊断名写成 `DivisionByZero` 这样的驼峰名：编译期的是错误或警告，运行期的是故障。

| 文档 | 内容 |
|---|---|
| [lexical.cn.md](lexical.cn.md) | 词法：行与分隔、注释、名字、关键字、字面量、运算符与分隔符 |
| [types.cn.md](types.cn.md) | 类型：数值类型、命名与结构类型、`enum`、数组与维度、可空与可失败、引用类型、泛型与类型函数、没有 `any` |
| [expressions.cn.md](expressions.cn.md) | 表达式：运算符与优先级、调用与管道、函数组合、函数与闭包、`with` 参数、下标与切片、推导式、运算符重载、`static` |
| [statements.cn.md](statements.cn.md) | 语句：`let`/`var`、赋值与路径赋值、`:=` 与 `edit`、`if`/`match`、块与 `return`、`sync` 块 |
| [modules.cn.md](modules.cn.md) | 模块：模块与导入、命名空间、名字的优先级、导出、顶层、编译单位与缓存选项 |
| [evaluation.cn.md](evaluation.cn.md) | 求值：按依赖求值、三种边、效应、资源与 `uses`/`pure`、引用、`each` 的竞争与 `do atomic`、取消、时钟与等待 |
| [repetition.cn.md](repetition.cn.md) | 重复：`loop` 与 `each`、重复的值、交付、`each arrived`、`by`、`->first`、库里的重复 |
| [streams.cn.md](streams.cn.md) | 流：类型 `T..`、`->stream`/`->collect`、按需推进与背压、取消、效应与扇出 |
| [errors.cn.md](errors.cn.md) | 错误与故障：`T?`、`T!`、`??`/`!!`/`->`/后缀 `!`、`fail`、`try`、`panic`、标准算子的故障种类 |
| [tags.cn.md](tags.cn.md) | 标签与装饰器：`@`、`#`、标准标签、数值许可、`#impl`、`#on` |
| [graph.cn.md](graph.cn.md) | 图操作：遍与流水线、`#macro`、规则（两边、体形参、函数匹配、性质与意图标签、施加）与事实、`edit`、程序变换 |
| [program.cn.md](program.cn.md) | 程序与入口：`main`、命令行实参、退出与资源上限、完整文法 |
| [tooling.cn.md](tooling.cn.md) | 命令行、诊断与工具：命令的形状与子命令、进程级选项、诊断的种类与格式、多个错误的报告、调试器与语言服务器 |
| [host.cn.md](host.cn.md) | 宿主边界、部署与导出：`std::cpp` 生成的独立程序、宿主调用与 `FaultError`、DLPack、导出遍 |
| [stdlib.cn.md](stdlib.cn.md) | 标准库总览：分层与约定 |
| [stdlib-core.cn.md](stdlib-core.cn.md) | 标准库：前奏、`str`、`bytes`、`array`、`math`、`statistics`、`random`、`types`、`tree` |
| [stdlib-system.cn.md](stdlib-system.cn.md) | 标准库：`time`、`fs`、`io`、`process`、`env`、`json`、`hash`、`re`、`state`、`debug`、图与变换模块 |
| [stdlib-tensor.cn.md](stdlib-tensor.cn.md) | 标准库：`tensor`、`nn`、`optim`，与一个完整的训练循环 |
