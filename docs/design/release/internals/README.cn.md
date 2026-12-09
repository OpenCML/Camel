# 实现说明（internals）

改编译器、运行时与标准库的人看的实现说明：按代码模块每个模块一篇，写数据结构、各执行器的做法、不变量与模块之间的接口。语言的规则与取舍在设计组（上一级目录的 `principles.cn.md` 与各主题目录），这里引用它们，不重复。

| 文件 | 内容 |
|---|---|
| [transforms.cn.md](transforms.cn.md) | 程序变换：规则集怎样被取用，共用的一份走图，`jvp`、`vmap`、`split`、`transpose` 各自怎样建图，拒绝怎样报告 |
| [autodiff.cn.md](autodiff.cn.md) | 求导库：切空间与求导的类型，`vjp`、`grad`、`with_grad` 的组合，自定义规则的标签，作对照的 C++ 引擎 |
| [optimizer.cn.md](optimizer.cn.md) | 用 Camel 写的优化遍 `opt::`，C++ 的 `std::opt` 与 `std::cxx::` 各遍，两套的对照 |
| [tensor.cn.md](tensor.cn.md) | 张量栈：算子定义的唯一登记、内核、实现选择与融合的记法、数据互通 |
| [onnx.cn.md](onnx.cn.md) | ONNX 导出：导出时的部分求值器、降低表、能力数据、模型值 |
| [cpp.cn.md](cpp.cn.md) | `std::cpp` 转译器：程序、函数、类型、算子译法、故障位置各一步 |
| [tiles.cn.md](tiles.cn.md) | tiles 与 GPU 的编译路径：分段、驻留、降低、缓存、设备资源 |
