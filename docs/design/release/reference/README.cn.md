# 语言参考

这一组是 Camel 的规范性语言参考，给查语言规则的人：每条规则写清语法与含义、边界情况与出错时报的诊断；规则的理由与取舍在设计组，这里只指向原则的节号。

| 文档 | 内容 |
|---|---|
| [lexical.cn.md](lexical.cn.md) | 词法：行与分隔、注释、名字、关键字、字面量、运算符与分隔符 |
| [types.cn.md](types.cn.md) | 类型：基本类型与数值类型、命名与结构类型、`enum`、数组与维度、可空与可失败、泛型与类型函数、没有 `any` |
| [expressions.cn.md](expressions.cn.md) | 表达式：运算符与优先级、调用与管道、函数组合、函数与闭包、`with` 参数、下标与切片、推导式 |
| [statements.cn.md](statements.cn.md) | 语句：`let`/`var`、赋值与路径赋值、`if`/`match`、块与 `return`、`sync` 块 |
| [modules.cn.md](modules.cn.md) | 模块：模块与导入、命名空间、名字的优先级、导出 |
| [evaluation.cn.md](evaluation.cn.md) | 求值：按依赖求值、三种边、效应不静默消失、`sync` 块、资源与 `uses`/`pure`/`uses only`、`Ref`、`each` 的竞争与 `do atomic`、取消、时钟与等待 |
| [repetition.cn.md](repetition.cn.md) | 重复：`loop` 与 `each`、重复的值、交付、按到达编号、`->first`、推导式、`if`/`while` 子句、库里的重复 |
| [streams.cn.md](streams.cn.md) | 流：类型 `T..`、`->stream`/`->collect`、按需推进与背压、取消、效应与扇出、流上的故障 |
| [errors.cn.md](errors.cn.md) | 错误与故障：可空 `T?`、错误值 `T!`、`?`/`!`/`??`/`!!`/`->`、`fail`、故障、`try`、`panic` |
| [tags.cn.md](tags.cn.md) | 标签与装饰器：装饰器 `@`、标签 `#`、标准标签、数值许可 |
| [graph.cn.md](graph.cn.md) | 图操作：遍与流水线、`#macro`、`view`/`edit`、规则与事实、提交检查 |
