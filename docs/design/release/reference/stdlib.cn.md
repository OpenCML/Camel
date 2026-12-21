# 标准库参考：总览

标准库是随语言发布的那组模块，与语言同一个版本；它们是普通的单位，规矩与用户的模块一样（原则 10.4、11）。本组分三篇：本篇写分层与约定，[stdlib-core.cn.md](stdlib-core.cn.md) 写前奏与基础模块，[stdlib-system.cn.md](stdlib-system.cn.md) 写系统、资源、数据格式与图操作的模块。领域库（张量、网络层、ONNX、tiles、绘图、嵌入 Python 等）不在本组。

## 1. 分层

- **前奏**：默认可见的那一个单位，是名字优先级里最后一层"内建"（[modules.cn.md](modules.cn.md) 第 4 节）。只放几乎每个程序都要的转换、输出、序列与映射的基本操作、错误与故障，以及默认可见的资源 `console`、`fs`、`clock`、`env`。
- **核心的模块**：`std` 只放核心自带的遍（`std::nvm`、`std::fvm`、`std::jit`、`std::prl`、`std::macro`、`std::opt`、`std::gir`、`std::cpp` 等），参数就是声明上的 `with` 参数。语言特性落在库里的部分各在自己的模块：`types`、`graph`、`rewrite`、`transforms`、`autodiff`。
- **其余模块**：`str`、`bytes`、`array`、`math`、`statistics`、`random`、`time`、`fs`、`io`、`process`、`env`、`json`、`hash`、`re`、`state`、`debug`、`tree`。

## 2. 约定

- **调用风格**：被处理的值是普通参数，配置是 `with` 参数（`'a,b'->split<','>`、`xs->take<3>`）；两个参数地位对等时都是普通参数（`merge(m1, m2)`）。只保留一种写法。
- **错误的分工**：可能没有结果的函数返回 `T?`，用 `??` 处理；只有声明为可能失败的操作返回 `T!`；越界与不在定义域内的实参是故障（原则 3.9）。
- **字符串**：保证是合法的 UTF-8，下标与长度按码点计；字节序列用 `Bytes`，两者之间显式编码、解码。
- **`Json`**：`json::decode` 返回自描述的 `Json!`，坏文本是错误值，太深的文档报 `JsonTooDeep`；访问器接受 `Json?` 与 `Json!`，`decode(text)->get<'a'>` 的类型是 `Json?!`。
- **集合**：映射与集合是内建类型，不新增字面量，用数组字面量加 `as` 构造；操作一律返回新值，不另设就地的版本；纯运算的结果没有被使用是错误（`statements.cn.md` 第 1 节）。
- **输出**：同样的值写成的文字在各平台上是相同的字节；把值写进文字统一用模板字符串；数组只有一种打印形式（嵌套的方括号）。
- **用 Camel 写的库导出泛型函数**，在调用它的模块里按类型实例化；标准库的签名文本用类型变量，不用 `any`。
- **原生算子写成 `native func`**，`#impl(内核)` 标出带函数体的函数的原生内核（`tags.cn.md` 第 6.3 节）。
