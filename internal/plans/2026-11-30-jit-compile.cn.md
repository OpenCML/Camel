# `#jit` 与 `jit::compile`：标签选中的函数编成机器码，作为局部改写

CC 稿的运行示例与 RQ2 都要用：程序里把标量重计算的函数标上 `#jit`，流水线里的 `jit::compile` 把对它的调用换成执行机器码的算子，程序照常由默认后端（`std::fvm`）执行。负责人 2026-11-22 的说法："用 Camel 写的标量重计算可以用 `#jit` 标记使其自动编译，需要使用 GPU 的算子可以用 `#gpu` 自动编译……这些全都在一个 Camel 程序加一个默认后端中执行，体现了 Camel 局部图重写的能力。"

## 形状：照 `#gpu` 与 `tiles::compile` 的样子，一处不另起

`tiles::compile` 已经是这个形状（`src/stdlib/tiles/src/region_pass.cpp`，`RuntimeGraphRewritePass`）：读 `#gpu` 标签，把区域换成一个 `OPER tiles:exec`（`with` 0 是区域图的函数常量），交回改写后的图，不执行。`jit::compile` 一样：

1. **标签**：`#jit` 是一个函数位置的标签，写法、登记、作用域与 `#gpu` 同一套（`kernel/core/tags.cpp` 的登记，`readBy = {"jit::compile"}`）；流水线里没有 `jit::compile` 时照 `#gpu` 的做法给 `TagHasNoReader` 警告。
2. **遍**：`jit::compile::<F>(f: F) => F!` 是重写遍：对每个带 `#jit` 的函数，把调用它的节点换成一个 `OPER jit:exec`（`with` 0 是被调函数的函数常量，数据参数照原样接上，同步与顺序输入原样转接，见 `docs/design/effects/edges.cn.md` §4）。交回改写后的图，不执行。
3. **算子**：`jit:exec` 的内核在第一次被调用时用现有的 x64 JIT 把函数编成机器码并按图版本缓存，之后直接调用机器码。与 `std::jit` 用的是同一个编译入口，不另写一套编译器；与"调度遍在程序里调用即局部执行"（`2026-11-26-pass-as-function.cn.md` 第 5 条）也是同一个入口：`jit:exec<f>(args)` 就是在这一处用 JIT 执行 `f`。
4. **效应**：`jit:exec` 的效应就是被调函数的效应（与 `onnx::run` 同一条规则：换一种跑法不改语义），提交检查照常。JIT 编不了的函数（含它不支持的算子）：遍报诊断点出函数与算子，不静默退回解释执行。
5. **模块**：`jit` 是 `std` 之下的一个模块还是独立模块，照 `tiles` 的放法；名字 `jit::compile`。

## 验收

- 一个标 `#jit` 的标量函数：`std::macro jit::compile std::fvm` 与 `std::fvm` 输出逐值相同；`std::gir` 显示调用处换成了 `jit:exec`。
- 计数：带 `jit::compile` 的那一次运行里，`#jit` 函数的执行走机器码（用 `std::fvm counts=true` 或 JIT 的入口计数证明），不带时走字节码。
- 负例：JIT 不支持的算子在 `#jit` 函数里，遍报诊断；只有 `#jit` 没有 `jit::compile`，给 `TagHasNoReader` 警告。
- RQ2 替身程序（`benchmarks/rq2/ablation.py` 的 C1）改成标 `#jit` 再 `jit::compile std::fvm`，与 C0 逐值相同。

## 顺带

`src/stdlib/tiles.cml` 里 `compile` 的文档注释写"compiles them and executes the program"，与实现不符（它是重写遍，不执行），改成"把作用域换成执行设备内核的算子，交回改写后的图"，同步 `docs/stdlib-reference.md`。
