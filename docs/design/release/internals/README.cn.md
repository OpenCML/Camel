# 实现说明（internals）

这一组写给改编译器、运行时与标准库的人：按代码模块每个模块一篇，讲数据结构、各执行器的做法、不变量与模块之间的接口；第一篇是整体的分层与模块边界。改变一个模块的行为或不变量的提交，同一笔改对应的那一篇。

| 文件 | 内容 |
|---|---|
| [overview.cn.md](overview.cn.md) | 总览：内核、`std`、`compiler` 三块与模块，块表、构建强制、登记与安装、产物 |
| [values-and-memory.cn.md](values-and-memory.cn.md) | 值与内存：对象头与三态计数、各种值的表示、持有与交还、释放、数据块、图空间的追踪回收、原地更新、生成的程序的句柄 |
| [operators-and-resources.cn.md](operators-and-resources.cn.md) | 算子、登记与资源：算子记录与登记表、URI 与执行器、内建算子与模块的 C++ 算子、算子的契约、定义图、资源的表示与分析 |
| [modules-and-units.cn.md](modules-and-units.cn.md) | 模块、编译单位与模块缓存：模块对象、导入的解析、内核与编译器之间的装载接口、单位的产出与装载、缓存容器 |
| [host-and-install.cn.md](host-and-install.cn.md) | 宿主与安装：命令行程序、环境变量、入口参数、Python 绑定、嵌入的解释器、安装布局与 C++ 运行时 |
