# 张量栈：算子定义、内核与实现选择

张量是数组：元素类型就是 dtype，形状就是数组的各维长度，数据是一块紧凑的数（设计组 `arrays/`）。张量模块（`src/stdlib/tensor/`）要解决的结构问题是：一个张量算子牵涉类型规则、内核入口、反向规则、导出与融合的性质，若各记一份就只能靠人工保持一致，改一处漏另一处。所以一个算子只有一个定义，别的都从它派生。本篇写这个定义、内核怎样组织、实现选择怎样记在图上、与导出和 GPU 的接口。`nn`（卷积、池化、规范化、损失、优化器内核）用同一套机制登记，不另写。

## 1. 类型

- **一种类型**（`type.h`）：张量的类型就是写出元素类型的数组类型 `f32[..]`、`f32[2, 3]`，或类型变量代表的元素类型 `T[..]`，不另设张量的类型码。命名的维（`f32[n, 3]`）把各维的线性形式留在类型里，调用处据此绑定 `n` 并要求各处出现取同一个值；形式参与类型的驻留，不参与相等、可赋值与转换安全。
- **dtype**（`dtype.h`）：`f32`、`f64`、`bf16`、`f16`、`i32`、`i64`、`bool`。写出的元素类型就是存的元素类型，不经"存储类型"替换。`bf16`、`f16` 存两个字节，只由舍入进去的转换写入；每个内核按 f32 算它们的元素、存时舍入一次，各逐元素算子走同一条算术路径。内核每次调用只在 `dispatchDType` 处按类型选一次实例，不逐元素分支；只支持部分元素类型的内核在调用处点名其余的，报 `OperandTypeUnsupported`，不静默转换。
- **视图**：张量视图是源数组块的数组视图，保持块存活并共享，不复制。`tensor.h` 保留模块自己的写法（dtype、shape、numel、取数据）与从 dtype 到数组元素类型的构造器。

## 2. 一个算子，一份定义

`ops/op_def.h` 的 `OpDef` 把系统需要知道的一个算子的一切放在一起：

- URI 后缀（`matmul` 对 `tensor:matmul`）与导出的名字（重载共用一个名字）；参数（`ParamSpec`：名字、可接受的实参类别 `ParamKind`、是否可省）；结果的文字说明；
- **静态类型推断** `infer`：写一次，用在两处：编译（只有实参类型）与导出、图改写（实参类型加常量实参的值，如字面的 `reshape` 目标，`InferContext`）。推断在实参不合时返回空（重载被拒），在实参合而已知形状冲突时抛 `ShapeError`。一个调用的元素类型不在实参里（`zeros::<f32>`）时由调用或所处位置给（`elementFromCall`），都没有就拒绝，元素类型不取缺省；
- **内核** `kernel`、**性质** `OpTraits`（`pure`、`elementwise`）；带 `with` 的算子的实参次序（`withAfterNorm`、`ordinaryParams`）：内核按"普通实参之后接 `with` 实参"读一个列表，图里 `with` 仍在自己的边上；
- **反向规则** `vjp`（给 C++ 引擎用，经 `VjpBuilder` 写，登记进内核的 `DerivativeRegistry`）；前向与转置规则是规则集里的规则，不在这里；
- **从类型折出常量** `foldFromTypes`（如形状已写在类型里的张量的 `shape`），镜像进核心算子表供折叠遍问；
- **算子语义** `semantics`：规范算法、数值类别、受哪些许可影响（`semantics.cpp` 一张表，经 `attachSemantics` 填，版本 1.1 起带下标语义）；**下标语义** `index`（`ops/indexing.cpp`，迭代域、访问映射、写映射、归约律，与推断一起写、读同一批事实）。一个算子声明了就能被 tiles 这类后端据以生成代码；没声明的读作不透明；
- **定义图**：`softmax`、`log_softmax`、`mean`、`relu`、`sigmoid` 的规范定义写在 `src/stdlib/tensor_definitions.cml`，由 `ops/catalog.cpp` 经 `declareDefinition` 声明（定义图的机制见 [operators-and-resources.cn.md](operators-and-resources.cn.md)）；融合内核与手写内核必须与定义逐位一致。

**登记**（`ops/registry.h` 的 `OpRegistry`）：模块按 URI 协议登记（`tensor`、`nn`），登记处派生出三样东西：模块导出的算子组（每个 `OpDef` 一个解析器，同名按登记次序组成重载，所以 `catalog.cpp` 里登记次序是语义）、执行器服务的"URI 后缀到内核"表、性质镜像进核心算子表。导出器与图遍按全 URI 查定义（`find`）。`ops/catalog.h` 按族各一个函数：创建、逐元素、二元、线性代数、归约、布局、下标、工具、梯度。固定签名的写在 `tensor.cml`，随实参算出类型的（`TensorLike`、可选参数、元素类型随实参）写不成声明，由 C++ 计算，记在 `signatures/tensor.cml`（只作参考，不参与编译）。

下标语义的共用词汇是 `IndexBuilder`（`ops/index_builder.cpp`）：操作数的维与常量作参数、各维、访问、广播规则。实例化函数在事实不足以定下映射时一律返回"无实例"：秩未知、轴不是常量、广播处某维可能是 1 也可能不是、内核会拒绝的调用。长度未知的维保持为没有值的参数，特化形状的后端带形状再问一次。`kernels/shape_rules.h` 把"一个长度的跨度落在哪一轴"这一问写一处，内核抛出那句话，声明返回"无实例"，两边不会分叉。

**一致性的检验**（`test/passes/test/index_eval_test.cpp`，仅测试用的遍 `test::test_index_eval`）：声明是代码，登记时没人检查；这个遍对每个声明了的算子只按声明执行（按规范次序走迭代域、经访问映射读操作数、按归约律折叠），生成大量调用（含空、1、广播的轴、负轴、缺省的可选参数，值含 NaN、无穷、有符号零与次正规数），与真实的 CPU 内核逐位比较；同时查映射的健全性（越界读、重复写、没写满）。

## 3. 内核

- **分层**（`kernels/`）：逐元素（一元映射、广播的二元算术与比较、`where`、类型转换）、归约、布局（reshape、permute、concat、slice、创建；张量总是连续的，每次布局改变都物化一块新缓冲）、`gemm`（矩阵乘）、`conv`、梯度（`gradient`：广播的反向 `sum_to`、`gelu`、`layer_norm`、`slice` 与带广播批维的矩阵乘的反向）、`update`（一个融合的参数与两个矩张量的逐元素更新）。布局的形状算术单独暴露，静态推断与 ONNX 导出算出同一个结果形状。
- **按指令集分单元**：GEMM、逐元素与梯度、更新各有 generic、AVX2、AVX512 单元，单元编进各自的目标，运行时按 `kernels/cpu.h` 的检测选（CPU 与操作系统都支持才调用宽的单元）；`--tensor-isa generic` 让所有特征不可见，测试借它验同一个 GEMM 在各单元给同样的位。
- **矩阵乘有两条路**：规范算法（`gemm.h` 的 `sgemm`）是每个输出元素按 k 递增的一条 FMA 链、`alpha`、`beta` 在链之后施加，分块、打包、寄存器分块、按块并行，各处理器同样的位；库实现（`sgemmLibrary`）转给 CBLAS（构建选项 `CAMEL_TENSOR_BLAS`，默认开，没有 CBLAS 时转给 `sgemm`），按自己的顺序累加，不是规范算法。库实现只在节点属性 `tensor.kernel` 为 `library` 且单次调用的乘加数不少于 2^30 时用（更小时没有收益，不为批量注意力里的小乘积付调用开销）；一次乘积就是全部工作时按输出行切给张量线程池（只切行，每个输出元素的和仍在一次调用里），每个分块里库的调用是单线程。
- **并行**（`kernels/parallel.h`）：唯一的线程原语是 `parallelFor`，把下标区间切成连续块交给进程内一个工作池，调用线程自己执行一块；一次只有一个并行区域，池忙时（并行调度器同时跑两个张量算子）后来的调用串行执行，不排队，嵌套与并发都不死锁。小到不够一个工人的区间直接在调用线程上跑，池不为它创建。块体在工人线程上跑，不得分配 GC 对象或碰运行时，输出在区域之前分配。工人数默认是硬件并发，运行的 `-t` 在模块加载时经 `setNumThreads` 一次装入；设置不读环境变量。
- **按算子计时**：流水线写 `std::profile opstats=true` 时，内核表给的是计时包装，退出时打印每个算子的调用数与耗时，与程序总时间相减得解释开销。

## 4. 实现选择记在节点上，图保持程序的算子

融合与库实现的选择是"怎么跑"，不是"算什么"，所以记在节点属性上，图里仍是 `matmul`、`add`、`relu`（原则 9.6）。模块注册两个键（`attrs.h`），核心既不注册也不读：

- **`tensor.kernel`**：`library` 或 `canonical`，写在每个 `tensor:matmul` 与 `tensor:linear` 上，缺省读作规范。`linear` 上它是反向交给 `matmul_grad_lhs/rhs` 的选择，`linear` 的前向内核仍是规范的 `x @ w + b`。
- **`tensor.fusion`**：`linear`、`linear_relu`、`vjp_div_neg`、`vjp_mul_neg`，写在一组节点上，每个节点同值，值名这组节点能形成的最大的一组；后端据属性与节点的用户找出这一组，按一个内核运行。

遍 `tensor::fuse`（`passes/fuse.cpp`）写这两个键：对每个矩阵乘，按节点的有效数值许可（`tag::effectivePermissions`，阶段策略默认放宽即允许 `reassociate`，`#strict` 的节点什么也不给）决定 `library` 或 `canonical`；`safe_fp=true` 用严格策略，乘积一律规范。对 `x @ w + b` 与 `relu(x @ w + b)`，在没有别处观察乘积时标 `linear`/`linear_relu`。除法的反向由规则直接标 `vjp_div_neg`（头与中间只被链内下一个读）或 `vjp_mul_neg`（头同时是被除数的梯度时，链不再私有）；一个键在一个节点上只有一个值，所以标记选的是能跑的那一组。

**一组不授予任何数值许可**：运行一组的后端产出的位必须是各算子在节点的有效许可下产出的位，或逐个运行。除法反向的两组做的就是算子本来的舍入（符号翻转不是舍入），所以在 `#strict` 与安全模式下同样允许；操作数不是同一浮点 dtype 与形状的张量时（标量、没有快路径的广播、整数、f16/bf16），组内核按同样顺序调用算子自己的逐元素内核、写同样的尾值，仍是一次组执行、算子的位、没有快路径。后端无法保证或没有内核就逐个跑，属性本身什么也不授予（接口 `src/stdlib/std/exec/include/camel/execute/fusion_group.h`，各后端共用的取组实现 `src/stdlib/std/exec/fusion_group.cpp`，模块登记的组内核 `src/stdlib/tensor/fusion_group.cpp#registerDivideMulNegFusion`、`registerMulNegFusion`）。组在其末节点处运行，先于它的成员只在组外无人观察时才推迟；被推迟的成员不单独计入调试与读数。

## 5. 与别的值互通

`interop.cpp` 在张量与别的运行时值之间转换：Camel 标量、（嵌套的）Camel 数组、形状数组、DLPack 张量（`dlpack.h`）；`npy.cpp` 读写 NumPy `.npy`：读 1.x–3.x 版、C 序、`float32/float64/int32/int64/bool`、两种字节序，文件的元素类型就是张量的，不转换；程序声明了读入的元素类型时，文件是别的类型就拒绝；写出 1.0 版、按张量存储的 dtype。`binary.cpp` 是与文件格式无关的、保位的小端载荷（张量，以及元素是纯数据结构体或元组的数组，按布局逐字段写，布局里的填充也是元素的字节）；`from_bytes` 与 `load_npy` 是模块导出的入口。

## 6. 与相邻模块的接口

- **导出**：ONNX 导出器按全 URI 查 `OpDef` 取推断（带常量实参的那一份）；降低表在导出器一侧，不放在算子定义里，使前端算子不依赖导出目标（[onnx.cn.md](onnx.cn.md)）。
- **tiles**：从 `OpDef` 登记的语义与下标语义编码，物理算子在 tiles 一侧另登记；一个算子在设备目标上有没有实现挂在算子记录上（[tiles.cn.md](tiles.cn.md)）。
- **求导**：反向规则在 `OpDef::vjp`（给 C++ 引擎）；前向与转置规则在 `rulesets/*.cml`（[autodiff.cn.md](autodiff.cn.md)、[transforms.cn.md](transforms.cn.md)）。
- **优化器**：折叠遍问 `foldFromTypes` 与算子表里的性质；`tensor::fuse` 写属性，不改算子（[optimizer.cn.md](optimizer.cn.md)）。
