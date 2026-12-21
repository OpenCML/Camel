# ONNX 导出：把一个函数的图翻译成模型

导出是翻译：把一个函数连同示例输入的类型，翻译成 ONNX 模型（原则 9.8），不执行程序。这件事放在标准库的 `onnx` 模块里（`src/stdlib/onnx/`、`src/stdlib/onnx.cml`）。它要回答三个问题：怎样不依赖输入地把图里能算掉的算掉；怎样把算子译成目标运行时真能加载的节点；译不了时怎样在源码的那一处说出来，而不是等运行时打开模型才失败。本篇写这三件事在代码里的结构。设计层面的入口与遍的关系见设计组 `backends/` 第 9 节；模型里的算子是哪些张量算子见 [tensor.cn.md](tensor.cn.md)。

## 1. 入口

模块导出两类东西（`onnx.cml` 是签名的唯一出处，C++ 只保留内核、执行器与纯度）：

- **作为值**：`model(fn, example)` 把函数翻译成 `Model<F>` 值，`save<out>(m)` 写文件；`supported_operators()` 列出降低表里的算子 URI，只读编进模块的表，不碰文件系统与运行时。`model` 是纯的，只读函数的图；翻译不了与写不出分别是错误值 `ExportUnsupported`（`model`）、`IOError`（`save`）。
- **作为遍**：`onnx::export_model` 是流水线上的最后一遍（`src/stdlib/onnx/passes/export.cpp`）：`camel m.cml std::macro std::opt onnx::export_model`。它翻译前面的遍留下的入口图，即 `main` 的计算；程序里要把别的函数导出成文件，写 `model(fn, example)->save<out: ...>`（上一条）。输出路径可由遍参数 `out` 覆盖。遍不展开宏、不去虚化、不特化、不内联、不展开：图里还留着调用或没展开的宏算子，就以 `TranslationRefused` 在那个节点拒绝，并点名该先跑的遍。它自己只做一件前面的遍做不了的事——需要示例输入才能做的那一步（第 2 节）。它读到的图不改，也不执行程序（它把图消费掉）。

`Model<F>`（`src/stdlib/onnx/model.h`）只是序列化后的字节：`save` 写它，没有别的内容；它复制出自己的缓冲，不借用函数、示例或常量。原因是导出在 `NoCollectionScope` 里读这些，那里把它们当裸槽持有，而这个值的寿命超过那次调用。`F` 只参与类型检查，不在运行时表示里。

两个入口调用同一个翻译：`model` 走 `exportFunction`（自带化简），遍走 `translateEntryGraph`（翻译入口图，不化简）。

## 2. 导出时的部分求值器

`src/stdlib/onnx/exporter.cpp` 里的 `Evaluator` 直接读图，从出口按依赖顺序求值，按节点记忆结果。导出是转译遍，不是执行后端：它需要的是"哪些节点被用到、依赖怎样"，自己从图算出，不依赖执行计划的缓存，也不承载另一份语义，所以读到的图与各后端读到的是同一张。每个节点求出两种值之一（`value.h`）：

- **常量**：具体的运行时值（槽加类型），导出时已知，因为它不依赖导出函数的输入——权重、超参数、形状算术、闭包；
- **符号值**：一个 ONNX 值的名字加静态已知的事实，形态说明它代表哪种 Camel 值：`Tensor`（dtype 与形状事实）、`Scalar`（一个 Camel 的 int/float/bool，作 rank 0 的 ONNX 张量，浮点按 float32 带）、`IntArray`（像动态批的 `shape(x)` 那样的 `int[]`，作一维 int64 张量，已知的元素记在 `elements` 里）、`Aggregate`（含符号成员的元组或结构体，如模型参数或其梯度，自己没有 ONNX 值，成员在 `fields`）。

求值器的各步：

- **化简在前**：`exportFunction` 先把函数当成一个独立的程序，用通用遍（`std::opt` 的内容）化简：捕获变常量，形状特化，调用内联，静态深度的递归展开，与输入无关的都折成常量。遍形式（`translateFunction`）不化简，只做示例才能做的那一步：参数取示例的确切类型（dtype 与形状），重新推断节点类型，由这些类型变成常量的（输入的形状与对它的算术）折掉，死节点删掉，即 `std::cxx::fold` 与 `std::cxx::dce` 的不动点，调用改写的各阶段全关；对绑定了示例的副本做，程序自己的图不动。
- **算子**：常量操作数的算子在导出时用算子自己的折叠算出（一个以常量为实参的视图 `FoldArgsView`）；含符号操作数的算子经降低表（第 3 节）发出节点。
- **分支**：条件是常量就取定的那一臂；条件是符号值，两臂各翻译，成为带每臂一个子图的 `If`；聚合结果按叶逐个合并（`collectArmLeaves`、`rebuildArmAggregate`）。
- **循环与重复**：`LOOP`、`EACH` 翻译成 ONNX 的 `Loop`（`evalLoopNode`、`evalEachNode`，`emitLoopScanning`）：携带的状态按叶摊平，每个收集槽按元素类型分成列，结构类型的元素每个字段一个扫描输出。折叠是数组上的重复，ONNX 没有对应算子，所以先用 `src/stdlib/transforms/fold_loop.h` 把它读成循环形式，再翻译（拒绝前先问这个改写，免得把它当成"没有对应算子"拒掉）。尾递归（递归调用是所在路径最后一件事）读成对参数的循环：携带参数里变化的，体内的决策树合并时用 `Where` 代替 `If`（两侧都算、条件选一，因为导出的算子都纯且全），没有递归调用的分支仍是 `If`，循环之后在终态再算一次结果，不需要初始结果的形状。非尾递归、携带值的 dtype 或形状逐轮变、结果叶既不是张量也不是标量，都带诊断拒绝；一次调用里自调用两处（树形递归）、成环的调用也在这里找出来并拒绝。
- **效应**：可达的非纯算子（数据、控制或同步边上）拒绝，在化简前先判一次（只判不会被化简降掉的）。
- **尺寸**：运行中会决定数组长度的算子（两个追加，连接）在导出时算不出来，拒绝：模型里没有长度由运行时的值决定的数组。
- **函数值**：被保留的函数值（聚合里未被调用的函数元素）以"延后的闭包"带过，没有值，只有函数类型；其所在分支要先合并，否则合并出的函数成员只是占位。

## 3. 降低表与发射器

- **降低表**（`lowering.h/.cpp`、`lowering_grad.cpp`）把算子 URI（`tensor:matmul`、`nn:conv2d`、……）映射到降低函数 `LowerFn`：收到调用的实参（常量或符号值）、静态推断出的结果事实与 Camel 的结果类型，交回结果值（通常是命名了发出节点的输出的符号值，也可以交回常量，如静态形状张量的 `shape`）。表属于后端，不属于算子定义：前端算子不依赖任何导出目标，同一张表还回答"这个算子在这个 opset 上这个后端能不能跑"。除了张量与 `nn`，表里还有内建标量算子（整数与浮点算术、比较、转换）与数组下标，使动态批上的形状算术与由输入算出的分支条件都能导出。降低函数读算子的下标语义实例（切片边界、入口检查），不重述。
- **按目标不同的写法**写在一处（`LoweringTarget`）：同一个算子在不同目标、不同元素宽度上有不同的 ONNX 写法，这是降低内容，不是两种写法的不一致。例：onnxruntime-cpu 的默认会话优化会把 `MatMul(Transpose(a), b)` 融合成一个只有 float 内核的 `FusedMatMul`，f64 的模型会加载失败，所以 f64 上带一个转置操作数的乘积写成 `Gemm`（秩 2）或 `Einsum`（带批）。
- **反向算子也能降低**（`lowering_grad.cpp`）：求导产出的算子（`sum_to`、`matmul_grad_lhs`、`conv2d_kernel_grad` 等）与树优化器（`nn:sgd`、`nn:adam`）有降低，多数分解成数个 ONNX 节点，需要静态秩，由形状特化提供，所以一个训练步导出成一张 ONNX 图。
- **发射器**（`emitter.h/.cpp`）持有正在造的模型图：发出唯一的值名，把节点追加到当前作用域（主图或 `If` 分支体），把导出值变成节点操作数；常量一次物化成主图的 initializer（嵌套作用域可见），dtype 不对的符号操作数按作用域记忆一个 `Cast`；initializer 以捕获它们的结构体字段命名。同一个文件放导出值的辅助：静态事实、推断类型、常量实参的视图。
- **输入与输出的命名**：张量实参是图输入（`input`，多个时 `input0`、`input1`），元组与结构体实参（模型的参数）每个张量一个输入，按字段（`fc1_w`）或路径（`block_q_w`）命名；结果的每个张量或数一个输出，`output`、`output_0`、`output_1_fc1_w`。`dynamic_axes` 指定的轴不把示例的长度烧进图。
- **写出**（`proto/onnx_writer.*`）：不依赖外部库的模型写出器，一个小的 C++ 对象模型镜像导出用到的 `onnx.proto` 子集（ModelProto、GraphProto、NodeProto、AttributeProto、TensorProto、ValueInfoProto），序列化成 protobuf 的线格式。它纯是结构：不查算子模式、不做类型推断与拓扑序检查，序列化时只验每个张量的原始载荷长度与维度和元素类型一致。

## 4. 能力数据

`capability.h/.cpp` 回答"目标运行时能执行什么"：对每个算子，其执行提供者有内核的元素类型与 opset。数据是声明式的 `capabilities/onnxruntime-cpu.json`（由 `benchmarks/tools/probe_ort_capabilities.py` 探测运行时产出，构建时嵌入）：每个算子按元素类型分 `supported`（哪些 opset 能跑）与 `no_kernel`（合法的 ONNX 而提供者没有内核），两者都没有的组合不是合法 ONNX；元素类型是算子第一个输入的（`Where` 取值输入的）。发射器对每个节点都查，所以"合法的 ONNX 而目标运行时加载不了"的模型在导出时就在产生这个节点的源构造处被拒，不等运行时打开才失败。`target: 'none'` 关掉检查，`export_model` 的 `target` 默认 `onnxruntime-cpu`。

默认 opset 是 `kDefaultOpset`，导出选项里可改（`ExportOptions::opset`）。

## 5. 诊断与读数

- 拒绝是 `ExportError`，带类别（如 `CallRemains`）；经 `ExportUnsupported`（入口是值或调用）或 `TranslationRefused`（遍）报告，位置落在产生它的节点或函数。图的名字取源码位置：编译器生成的名字（lambda、分支臂、特化）对读者没有意义。
- 读数由参数决定：`trace=true` 打印每个降低的调用与它实参的事实，`dump=true` 打印被翻译的化简后的图，`prep_stats=true` 打印函数在导出收到时与自己化简后的规模；什么也不要就什么也不打印，只有写出的那个文件。任何请求被拒绝，不写文件。
- 能力数据与降低表由测试对照：`supported_operators()` 与探测文件、各 opset 的降低、与 ONNX Runtime 结果的数值一致（`test/cases/modules/onnx/`）。

## 6. 与相邻模块的接口

- **张量与 `nn`**：按全 URI 向 `OpRegistry` 取算子的推断（带常量实参的那一份），并与定义里的下标语义读同一批事实（[tensor.cn.md](tensor.cn.md)）。节点上的 `tensor.kernel`、`tensor.fusion` 属性是实现选择，导出看到的仍是程序的算子。
- **优化器**：导出依赖前面的化简（`std::macro`、`std::opt`）作主力，自己只做必须有示例才能做的那一步（[optimizer.cn.md](optimizer.cn.md)）。
- **变换**：求导产出的算子由 `lowering_grad.cpp` 降低，所以 `with_grad(loss)` 的导数图可以导出；循环形式的折叠与变换共用 `fold_loop.h`（[transforms.cn.md](transforms.cn.md)）。导出器的求值器是自带的一份对图的求值，与 `reinterp` 的走图分开。
- **后端**：导出是转译遍，与后端守同一个入口条件，实现按算子登记（设计组 `backends/`）。
