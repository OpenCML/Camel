# 分阶段

## 这组回答的问题

哪些事在"源码变成图"的过程中提前做掉、哪些事留给流水线里的遍：标签与装饰器怎样附在声明上，`#macro` 与 `std::macro` 怎样先执行掉动态构造图的那部分，`static` 与 `match type` 怎样在造图时展开，`constas` 怎样让值进入类型，造图时的求值器为什么只有一个。

分界只有一条：编译期只有源码到图；`static`、类型函数与常量形参是语言语义，在造图时由同一个求值器完成；`std::macro` 是流水线里显式写的普通遍，执行程序的一部分，可以有效应，不是编译期，也不是必需的。

## 读者

- 写库的人：怎样用标签声明事实、用装饰器变换函数、用 `#macro` 写动态构造图的部分。
- 写遍与规则的人：标签是遍可以读、加、改、删的图上信息；`static` 在规则右边的含义。
- 写前端与求值器的人：造图时只有一个求值器。

## 本组文件

| 文件 | 内容 |
|---|---|
| [tags.cn.md](tags.cn.md) | 标签与装饰器：为什么是两种机制，标签属于声明，区域上的事实累积，关键字与标签的分界 |
| [macro.cn.md](macro.cn.md) | `#macro` 与 `std::macro`：为什么先执行掉，它做什么，为什么不是编译期，预算与参数 |
| [static.cn.md](static.cn.md) | `static`：同一个意思的三处造图、做不了就是错误、只有一个求值器 |
| [constas.cn.md](constas.cn.md) | `constas`：值进入类型的唯一入口、与 `with` 参数和 `static` 的关系、实例的键、编译期的值为什么是封闭集合 |

## 与相邻组的边界

- [类型](../types/README.cn.md)：`match type`、`fields`、类型函数、泛型实例与实例的键；按结构展开的写法在 [types/structure.cn.md](../types/structure.cn.md)，本组写它们与 `static` 的共同含义。
- [遍与流水线](../passes/README.cn.md)：`std::macro` 在流水线里的位置、遍读标签；[图编辑](../graph-editing/README.cn.md)：规则右边的 `static`、`#requires`。
- [算子与数值](../operators/README.cn.md)：数值许可是标签；[目标与部署](../targets/README.cn.md)：`#on`、`#kernel` 是标准标签。
- [参考](../../reference/README.cn.md)：标签、`static`、`#macro` 的完整写法与诊断。
