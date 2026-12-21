# 标准库里的 C++ 模块：状态、检查点、神经网络原语与其余原生模块

## 为什么

标准库的模块首先是 Camel 文件：签名、文档、能用 Camel 写的函数都在 `src/stdlib/<模块>.cml`（声明模块，原则 6.4）。C++ 只在三种情形里出现：算子的实现是内核（一次文件写、一次矩阵卷积），算子的**事实**只有 C++ 知道（纯不纯、碰什么资源、能不能故障），或者类型由模块提供。把这三样与 Camel 声明分开，是为了每项信息只有一个来源——签名在 `.cml`，实现与事实在 C++，编译器把声明与 C++ 登记的事实逐字对照，对不上就拒绝（`operators-and-resources.cn.md` 第 4、5 节讲通用的模块形状）。

这一篇不重复那个通用形状，讲几个有自己设计内容的模块：`state` 与 `ckpt`（训练状态与可变引用的落地）、`nn`（神经网络原语）、`sim`、`random`（逐位可复现的随机）、`time`（时钟，见 `clock-and-waits.cn.md`），以及外部世界的几个薄模块与只为测试存在的模块。

## 1. 通用的接线

每个模块目录（`src/stdlib/<模块>/`）里：

- `module.cpp`：`BuiltinModule` 的子类与导出的 `camel_module_create_<模块>`；`CAMEL_EXECUTOR_FACTORY(<模块>, "<协议>", 工厂)` 给出协议与执行器工厂；`load()` 用 `loaded_` 判重，调 `installExecutorFactories`，并向算子表声明纯度（`OperatorTable::declare`）与资源（`declareResources`）；类型由构造函数用 `registerNativeType` 登记。
- `operators.cpp`、`executor.cpp`：内核表与执行器（模块不带内核时没有）。
- `registrations.gen.*`：由构建从 `CAMEL_EXECUTOR_FACTORY` 生成的登记表，**不手写**；一个协议只能有一个执行器，第二个模块登记同一协议会让前一张表的算子答"没有这个算子"，且离犯错的模块很远，所以执行器注册表在所有构建里拒绝它（`dup_probe` 模块专为触发这个拒绝而存在，见第 6 节）。
- `signatures/*.cml`：参考用的签名，**不参与编译**——只放签名由实参算出、声明写不出来的算子（`ckpt` 的 `tree_leaves`，`nn` 的各个张量算子）。
- 模块名与协议名不必相同（`random` 的算子答在 `rand:` 上，声明模块从 `operatorProtocols()` 读它）。声明模块旁若有同名的 `.cmo`，`.cml` 是那个原生模块的声明文件，而不是同名的库，这就是为什么原生的检查点模块叫 `ckpt` 而不叫 `tree`：`stdlib/tree.cml` 是 Camel 写的树库。

## 2. `state`：显式可变引用

`src/stdlib/state/module.cpp`，声明在 `src/stdlib/state.cml`。

- **一个引用是一个盒子加指向它的句柄**（原则 3.3 的句柄类型）。`ref(v)` 造盒并返回句柄；`get` 读，`set` 写，`fetch_add`、`set_if_null`、`compare_and_set` 在一次访问里读且写；`update` 是 Camel 写的（一次 `get` 加一次 `set`）。句柄是值：闭包可以捕获它、在造它的调用返回后留着，两个句柄指同一盒就看见同一内容；没有 `var` 被它们捕获（原则 3.5 第二条：越过调用存活的状态的出口是引用）。
- **存储是内核的 `RefBox`**（`camel/core/rtdata/ref.h`）：盒里的内容被追踪与计数，释放时递减内容的计数；句柄的拷贝持有盒，最后一个句柄走了盒才走，模块里没有任何手动释放。盒不能装盒：盒按指向它的句柄计数回收，两个盒互相装对方的句柄会使计数永远不为零，所以编译器在造引用的地方拒绝含 `Ref` 的内容，逐层检查——类型本身、字段、元素、变体的负载、函数的参数与返回、闭包的捕获。
- **资源契约**：每个算子的触碰写在算子契约里（`declareResources`），不藏在调度器看不见的函数体里。`ref` 分配一个 `Handle` 类资源 `state::Ref`，结果是新的（`ResultAlias::Fresh`）；`get` 读句柄所指的资源，结果**可能**别名（它答出盒里的值，可能是引用能到达的对象）；`set` 读改写它，答它拿到的第二个实参（`Same`）；三个原子操作是一次 `AtomicUpdate` 访问，答新值。**一个值一个资源**由这两条一起推出：句柄指名资源，`ref` 的结果是新的，所以同一函数体里造的两个引用是两个资源，没有顺序边连着对它们的操作；同一个引用上的两次操作按书写的次序，因为它们到达同一个值。
- **纯度**：`ref` 分配、`set` 与三个原子操作写，所以有效应；`get` 不写，是对资源的读，按原则 3.3 是依赖而不是效应，声明为读、不声明 `pure`，它与同一个盒子上的写的相对次序由顺序边保证。

## 3. `ckpt`：训练状态的检查点

`src/stdlib/ckpt/`（`include/ckpt/checkpoint.h`、`checkpoint_io.h`，`src/checkpoint.cpp`、`src/checkpoint_io.cpp`，均在该目录下），声明在 `src/stdlib/ckpt.cml`。设计的规则在 `../../training/checkpoints.cn.md` 与原则 13.5；这里讲实现的分层。

- **两层**：`checkpoint.cpp` 做类型导向的**编码与解码**——把一棵值树变成一组文件的字节，或把一组字节验证后重建成值；`checkpoint_io.cpp` 只做**文件系统上的发布**，只接收原生持有的字节快照，不碰 Camel 的堆。分开的目的是保存时先把值复制成原生字节，文件 IO 期间不持有回收堆的裸指针，回收器就可以在 IO 期间照常工作。
- **树与叶子**：什么是树、什么是叶子、路径怎么写，由核心类型模块 `core::type::tree`（`arity`、`childName`、`childPath`、`displayPath`、`isInternal`）统一回答，`tree_paths` 与检查点用同一份，文件名与路径逐字一致（`blocks.0.w`，根的路径为空，树本身是叶子时文件名固定为 `_root`）。叶子是主机上的张量、数值、`string`、`Bytes`；数组、映射、函数、外部对象不是叶子，编译期拒绝并带路径。`T?`、`T!` 是叶子，不当内部节点展开。
- **文件**：张量写精确存储 dtype 的 NPY，`Bytes` 写 `.bin`，其余写 `.txt`（浮点用固定长度的 IEEE 位模式十六进制，保留 NaN 载荷与负零；整数十进制；布尔 `true/false`）；`manifest.json` 记 schema、Camel 版本、树结构、各叶子文件名、字节数、SHA-256、张量 dtype 与形状，可附数据清单的哈希。
- **载入先验后建**：读入全部字节，验证结构、长度、校验和、NPY 格式、目标类型的 dtype 与已知形状，**全部通过后才重建值**；失败返回带路径的 `CheckpointError`，不发布半棵树。`ArgsView::resultType()` 把单态调用的静态结果布局交给原生内核，`load_tree::<T>` 靠它定返回布局，它是 ABI 版本的一部分。
- **发布协议**（`checkpoint_io.cpp` 文件头的注释是权威）：目标 `D`，临时目录 `D.pending-<pid>-<序号>`，上一版 `.<名字>.ckpt-previous`（名字是 D 的目录名），三者同级所以总在同一卷。一、恢复：`P` 在而 `D` 不在，说明上次存到两次改名之间被打断，把 `P` 改回 `D`；两者都在说明上次已发布却没删掉 `P`，删它；符号链接与重解析点一律拒绝，使改名不会移动检查点以外的东西、清理不会跟随链接。二、把所有文件写进新建的 `T` 并刷盘。三、`D` 在则 `D` 改名为 `P`，再把 `T` 以不覆盖的方式改名为 `D`（两次改名各是一次原子的名字空间操作；Windows 不能原地替换目录，POSIX 的 `rename` 拒绝非空目标目录，所以两步是必须的，`P` 使这个窗口可恢复）。四、删 `P`；失败不算保存失败，留给下次保存或被载入忽略。出错时：第三步之前什么都没动；改名链里出错把 `P` 放回并删 `T`；进程在两次改名之间死去，下次保存先恢复，在这期间 `load_tree` 读 `P` 并在标准错误警告。跨卷（目标是挂载点、junction 或指向别的卷的链接）在动手之前拒绝，运行中仍报 `EXDEV` 则明确失败、保留旧检查点，**不退化为复制**——复制会破坏"要么旧、要么新"。
- **单写者**：同一目标同时两次保存不被串行化（没有锁文件），其中一次明确失败，读者始终只看到完整的检查点。`save_tree` 的文档写明这个契约。

## 4. `nn`：神经网络原语

`src/stdlib/nn/`，声明在 `src/stdlib/nn.cml`，参考签名在 `src/stdlib/nn/signatures/nn.cml`。

- **内容**：二维卷积及其三个梯度、最大与平均池化及其梯度、批归一化（推理与训练形式及训练的梯度）、嵌入与嵌入表的梯度、融合的 softmax 交叉熵及其梯度（`layers.cpp`、`losses.cpp`、`tensor_ops.cpp`）；三个优化器 `sgd`、`adam_state`、`adam`（`optim.cpp`）；`save_params`。算子作用在核心的数组类型上，不依赖 PyTorch 或 GPU。
- **签名由实参算出**：除 `save_params`（值与目录，返回空，可以只写成类型变量）外，各算子的结果类型与形状由输入张量的 dtype 与形状推出（元组结果的每个张量的形状亦然），损失按目标的 dtype 选标签重载。声明写不出，所以由 C++ 的解析器给签名，`signatures/nn.cml` 是参考记录，不参与编译；每个已在声明里写出的名字都不由注册表导出（`module.cpp` 的循环据此跳过），避免两个来源。
- **优化器作用在参数树上**（`optim.h`）：模型是普通值——张量、浮点，或它们的结构体与元组，嵌套任意深，可含整数等不可训练成员；梯度（`autodiff.grad` 的结果）有模型的切空间类型，形状同模型、只含可训练成员。优化器把模型与梯度映射为更新后的模型，不可训练成员原样保留。更新是函数式的：返回新张量，不写进旧张量，所以模型值可以随便共享。`OptimizerState`（`state.h`）是一个不透明值，装每参数的树（Adam 的一二阶矩，形状同梯度）与步数，不透明使训练循环能写出它的类型而不管模型是什么形状。只有"优化器图重写"（`optimizer.cn.md`）给这个状态的打包与解包挂事实；Adam 的偏置修正是一份宏（`src/stdlib/nn/adam_correction_steps.h` 的 `CAMEL_ADAM_CORRECTION`，`adam_correction.h` 给它逐步不融合的加、减、乘与 `std::fma`），C++ 的优化器（`src/stdlib/nn/optim.cpp`）与 tiles 的代码生成（`src/stdlib/tiles/src/codegen.cpp`、`scalar_expr.cpp`）共用同一份步骤，所以设备上算出的修正与主机上逐位一致。
- **谁复用存储**：优化器答的就是它拿到的树，所以内存计划把调用当作对那个操作数的一次更新（`optimizerReusingUris`，原则 10.5）；URI 表从内核键生成（`optimizerUris`），不在别处再写一遍。
- **与别的模块的分界**：张量的登记、融合与数据互通在 `tensor.cn.md`；求导在 `autodiff.cn.md`；检查点（保存整棵训练状态）在 `ckpt`，`save_params` 只写树的张量叶子为 `<dir>/<路径>.npy`、忽略其它叶子。

## 5. `random`、`sim`、`para`

- **`random`**（`src/stdlib/random/`，声明 `src/stdlib/random.cml`）：带键的随机是语言里的纯函数——`key(seed)`、`fold(k, i)`、`split(k)`、`uniform`、`normal`、`randint`、`permutation` 都是键的函数，键是 `{hi: int, lo: int}` 的 128 位值，由 Philox4x32-10 的同一份头文件产出（`kernel-support.cn.md` 第 5 节），所以各调度器与 `std::cpp` 译出的程序逐位一致，换并行度不改结果。`shuffle`、`choice`、`sample` 是用键写的 Camel 函数。全局流（`seed`、`next_key`、`rand`、`randn`）是对资源 `rng` 的写，保持在书写次序里，不合并、不折叠；内核答在协议 `rand:` 上。
- **`sim`**（`src/stdlib/sim/`，声明 `src/stdlib/sim.cml`）：两个蒙特卡洛内核 `pi_hits` 与 `asian_call_price`。生成器是内核局部的，由 `seed` 实参播种，所以两者是实参的函数，登记为纯，调度器可以并发地跑、遍可以折叠或合并（`std::prl` 只在元素函数可证无效应时才并行地算 `map` 的各元素）。负的样本数与非正的步数是故障（`panic`）。它是"纯内核可并发"的一个实例与测试用例。
- **`para`**（`src/stdlib/para/module.cpp`，`src/stdlib/para.cml`）：不声明任何算子、没有内核、没有执行器、没有资源。彼此无序的迭代写成 `each`，折叠族在 prelude 里；这个模块只因为 `import para` 要能解析、标准库的模块清单要有这一行而存在，内容全是 `para.cml` 里的文字。

## 6. 外部世界的薄模块与测试用的模块

每个都是"声明在 `.cml`，内核在 C++，事实在 `load()`"：

- **`fs`**：读写文件、问路径、两个删除。每个算子碰外部环境资源 `fs`（`externalAmbient("fs", Read|ReadModifyWrite)`），所以都有效应：只有从 `sync` 块可达才运行，遍不折叠、不合并。`io` 是终端（读 stdin、设终端模式与缓冲；标准流与 `print` 家族在 prelude，经 `console.h` 的锁写出）；`process` 是进程与机器（等多少秒、何时结束、用户是谁、有几个硬件线程；资源 `clock`、`env`、`process`）；`env` 读环境变量与当前目录。
- **`json`**、**`re`**、**`hash`**、**`str`**、**`math`**、**`bytes`**：纯内核。`json::decode` 返回自描述的 `Json` 值，坏文本得到错误值而不是故障（原则 11.2）；`re` 把字符串按码点处理，`.` 与字符类各表示一个码点，ASCII 以上按宽字符匹配；`hash` 的唯一内核是对二进制值的 SHA-256，文本的 `sha256` 是 Camel 里对 UTF-8 字节写的；`str` 的 C++ 只留 Camel 不能说的（字母大小写、码点作为数），`split`、`index_of` 的内核与它们的 Camel 函数体答案严格相同（`#impl`）；`bytes` 是显式的二进制与文本边界，非法 UTF-8 是值层面的解码错误，不是故障。
- **`python`**、**`pyplot`**：嵌入的解释器与绘图，见 `host-and-install.cn.md` 第 5 节。**`jit`**、**`tiles`**、**`onnx`**、**`graph`**、**`rewrite`**、**`transforms`**、**`autodiff`**：分别见 `jit.cn.md`、`tiles.cn.md`、`onnx.cn.md`、`rewrite.cn.md`、`transforms.cn.md`、`autodiff.cn.md`。
- **`debug`**：观察用的通道与两种形式的 `debug::print`（`src/stdlib/debug.cml`），C++ 里只有一个内核——写是内核：值的文本、调用的位置与对标准错误的写，Camel 表达式写不出来。算子的纯度、资源、调用位置与导数规则在模块创建时发布（`registerOperatorMetadata`），前端据此与 `.cml` 的声明逐词对照。**`laws`**：每个原语的切向与余切向用 Camel 写（`src/stdlib/laws.cml`），C++ 只有 `stop_gradient`（内核是恒等，规则是"没有梯度穿过它"）。
- **只为测试存在的模块**：`test_support` 是调度器测试用的设施——`rendezvous`（把到达的调用排好顺序的会合点）、`thread_count`（本进程的线程数）、`cpu_seconds`，都不是纯的：一个等别的调用，一个读进程；它们让调度器的性质（并行度、顺序）变得可观察。`dup_probe` 只为一件事：为协议 `io` 登记一个执行器，而 `io` 模块已经登记过，让"一个协议一个执行器"的拒绝被测试触发；它没有算子，登记的表是故意空的。

## 7. 不变式

- 每个算子的签名只有一个来源（`.cml` 声明，或者在声明写不出时的 C++ 解析器加参考签名）；
- 事实（纯度、资源、能否故障）只在 C++ 登记，由前端与声明逐词对照；
- 一个协议一个执行器，重复登记在所有构建里被拒；
- 有效应的算子的资源登记使它从 `sync` 可达才运行；纯内核的登记使并行与折叠合法；
- 带键的随机、检查点、优化器的数值结果与调度器、平台、并行度无关；
- 引用盒按句柄计数回收，盒不装盒；
- 检查点的发布任何时刻只让读者看到完整的旧版或完整的新版。
