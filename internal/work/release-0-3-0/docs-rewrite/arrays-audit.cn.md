# arrays/ 审计（给决策者，不进仓库）

核对基线：`Camel-fsh-dev` 工作树（HEAD `935dd6795b`）。路径相对 `src/`，另注明的除外。核对由三个只读子代理完成（原始报告 `_helper-A.md`、`_helper-B.md`、`_helper-C.md`，同目录），我复核了其中几处要紧的（GC、前端插复制、循环状态改写、`Range`、`is_plain`）；未复核的照报告转录，标"未逐行复核"的按报告原话。

## 一、与实现的差距（实现欠账）

### 回收与原地（最大的两项）

1. **程序的值由会移动的分代追踪 GC 回收，不是计数**（memory 第 3.1 节，原则 10.5）。数组、结构体、元组、闭包都在分代堆里，会搬家（`kernel/core/mm/gen.cpp:828` 注释、`:1108`、`:1286`、`:1327`）；只有 `Ref` 盒子按计数（`kernel/core/rtdata/foreign.cpp:99`）。数据块的最后一份引用要等 `Array` 被 GC 终结、经延迟队列才放（`kernel/core/mm/block.cpp:168-176`、`kernel/core/mm/deferred.cpp:52`、`kernel/core/rtdata/array.cpp:1186` 起），所以"张量在最后一次使用后立即释放"不成立。已经对上的：图在不移动的图空间里标记清除（`gen.cpp:1101-1108`）；块字节计入 GC 压力与 `--gc heap_limit_mb`（`gen.cpp:46`、`:662-664`、`:678`）。
2. **前端在建图时插复制、改写原地**，与"复制不是图上的计算""原地只在内存规划决定"冲突（memory 第 2.2 节，arrays 第 8 节）：
   - `Builder::secondNameOf` 给每个绑定到数组的第二个名字插 `:struct/copy_arr`（`compile/src/gir/builder_variables.cpp:123-137`）：`let kept = xs` 当场复制，是"起名即复制"，不是"有人要改而旧值还有持有者时才复制"。
   - 循环状态由前端判定并改写成原地形式：`markLoopStateInPlace`/`One`（`compile/src/gir/builder_control.cpp:5004-5180`，`:5094`、`:5129` 直接读 `inPlaceForm`），产出 `:struct/append_arr_owned`（`:4405`、`:5360`），循环入口的非新建首值先复制一次。
   - 运行时 `shareForSecondName` 对内联与槽位数组也是复制（`kernel/core/rtdata/array.cpp:1165-1192`）。
3. **计数不如实**：对数组没有"由内存规划插入加一、最后一次使用后减一"（memory 第 2.2 节）。计划插计数的只有 `Ref` 盒子等（`kernel/include/camel/runtime/exec_plan.h:343-495`）；数组靠上一条的"第二个名字就复制"代替计数。
4. **执行计划的存储复用已有，覆盖不全**：`StorageReuse{None, Input, ByArrayCount, Copy}`（`exec_plan.h:215-229`），`planStorageReuse`（`stdlib/std/exec/exec_plan.cpp:752` 起），`operatorUriFor` 按计划为节点选执行方式（`exec_plan.cpp:1948-1998`），`std::fvm`、`std::nvm`、`std::macro`、`std::prl` 读它（`stdlib/std/fvm/compile.cpp:547`、`stdlib/std/nvm/nodevm.cpp:717`、`stdlib/std/macro/eval.cpp:86`）。`std::cpp` 不读计划。原地形式今天只有 `set_index`、`append`、`array:sort_*`（`stdlib/std/builtin/executors/builtin.cpp:868-873`、`stdlib/std/builtin/operators/array.cpp:336-341`、`:489`）；`filter` 压缩、逐元素运算没有。
5. **`nn:sgd`、`nn:adam` 是"声明复用操作数"，不经计划证明**（`stdlib/nn/module.cpp:94`，`kernel/include/camel/runtime/storage_reuse.h` 注释自承 `declared` 只是算子的声明、没人验证）。本稿的规则是原地只由计划按证明定；算子只声明"能写进哪个操作数"，不声明"一定原地"。
6. **`std::cpp` 没有静态规划**：只有计数（`stdlib/std/cpp/include/camel/standalone/array.h:384`、`stdlib/std/cpp/cpp_types.cpp:655`）与循环参数的 `move`（`stdlib/std/cpp/function_emitter.cpp:874-880`），没有栈上定长值、按作用域整块释放的区域（memory 第 3.2 节，原则 10.5）。`docs/design/cpp-standalone/README.cn.md:31`、`:241-250` 写了静态规划。
7. 过时的名字留在注释里：已删的 `inPlaceRebindingOf`（`kernel/include/camel/core/operator_table.h:595`、`stdlib/std/builtin/operators/array.cpp:358`、`:476`、`compile/src/gir/builder_call.cpp:433`）；`canWriteInPlace`（实为 `Array::writableInPlace`，`exec_plan.h:223`、`kernel/include/camel/profile/profile.h:148`、`operator_table.h:628`）。

### 数据块与交换

8. **纯数据判据有两份**（memory 第 4.2 节，原则 10.4）：块分配与数组布局用 C++ 的 `isPureDataType`/`pureDataLayout`（`kernel/include/camel/core/type/pure.h:66-69`，`kernel/core/type/composite/array.cpp:40`）；DLPack 用标量半边 `isCompactElementType`；Camel 的 `is_plain`（`stdlib/types.cml:469`）只出现在 `to_bytes`、`from_bytes` 的 `when` 里（`stdlib/array.cml:323`、`stdlib/tensor/signatures/tensor.cml:449`）。文字定义相同，没有机制保证是同一份。
9. **数据块的使用者不全**（memory 第 4.1 节）：数组、`Bytes`、读文件、DLPack 导入、`std::python` 的 bytes、tiles 设备块用了（`kernel/core/rtdata/bytes.cpp:34`、`stdlib/fs/operators.cpp:318`、`kernel/core/array/dlpack.cpp:316`、`stdlib/python/operators.cpp:456`、`stdlib/tiles/src/resident_block.cpp:165`）；长字符串、表格的列、内存映射文件、Python 缓冲区协议没有（`kernel/include/camel/core/mm/block.h:14-15` 自注待落地）。
10. **DLPack 只收七种元素、只 CPU、只连续**（memory 第 5.1 节）：`f32/f64/i32/i64/bool/c64/c128`（`dlpack.cpp:56-76`），没有 `i8/i16/u8…u64/f16/bf16`；设备只 CPU（`:167`、`:261`）；只收紧凑连续布局（`:279`），带步长的视图交换不了。已对上的：零拷贝进出、外部块永不原地写（`array.cpp:1138`、`:1193`）、导出带只读标志（`dlpack.cpp:221`）、释放回调恰好一次（`block.cpp:178`）。
11. **Python 宿主边界大半没做**（memory 第 5.2 节，原则 10.7）：执行 Camel 时不释放 GIL；没有 Camel 回调 Python 的路径，也就没有持 GIL 线程执行释放的队列（`std::python` 直接取 GIL，`stdlib/python/operators.cpp:52-63`）；泛型 `export func` 不实例化（`bindings/python/module.cpp:41` 明写只收非泛型）。已对上的：DLPack 零拷贝传数组、标量按形参类型转换、`FaultError`（`bindings/python/module.cpp:99`、`:163`、`:303-395`、`:1000`）。
12. **原生代码不存裸指针的规则只在旧文档里**，代码没有检查（memory 第 5.3 节）；`camel check-module` 不存在。`Block::retain()` 公开（`block.h:88`），`NativeKernelScope`/`RootHandle` 约束内核只碰块字节（`kernel/include/camel/core/mm/native_kernel.h`）。
13. **tiles 另有按块索引的私有侧表 `Owner`**（`stdlib/tiles/src/resident_block.cpp:25-45`），与"设备上的数组就是数据块在显存里的普通数组值、没有私有存放"不完全一致（memory 第 5.4 节）。
14. 转置、改形状作视图（共用数据块、改步长）没找到实现，是否复制未核实（memory 第 4.3 节）。切片、取行、循环元素已是视图（`stdlib/std/builtin/operators/struct.cpp:560`、`array_axis.cpp:314`、`stdlib/std/exec/include/camel/execute/loop_driver.h:169`），视图永不原地写（`array.cpp:1127`）。

### 类型与形状

15. **常量下标、常量切片端点越界没有编译期错误**，只在运行时故障（`stdlib/std/builtin/operators/struct.cpp:384`）（arrays 第 3.1 节，原则 3.9、5.4）。步长为常量 0 已报 `SliceStepZero`（`compile/src/gir/builder_call.cpp:2483-2515`）。
16. **单状态循环的空初值 `loop acc = []` 不报错**，延后由 `append` 定型（`compile/src/gir/builder_control.cpp:2958-2965`）；`[]` 作泛型形参 `T[...]` 的实参没有专门诊断（arrays 第 3.1 节，原则 5.1）。`let` 与多状态循环已报（`EmptyArrayWithoutType`、`LoopStateWithoutType`）。
17. **维度名与运行时变量同名没有检查**（arrays 第 2.3 节）。
18. 命名维度与未定的维长不进实例的键（arrays 第 2.4 节，原则 5.11）：`shapeMangle` 不带维度名（`kernel/core/type/composite/array.cpp:327-352`），但"实参长度不同仍是同一个实例"只在注释里看到（`compile/src/gir/builder_call.cpp:1210-1275`），没有核实实例键。维度表达式：形参处折叠出负数是否报错、维度里调用的函数是否查了纯，也未验证（`compile/src/gct/builder_type.cpp:1395-1530`、`compile/src/gir/builder_call.cpp:220-229`、`:3315-3327`）。
19. **旧写法的残留**：解析器仍有 `const [` 形状的分支（`parse/src/syntax/parser_type.cpp:210-218`、`parser_expr.cpp:670`，另 `kernel/include/camel/core/type/other.h:32`、`stdlib/onnx/exporter.cpp:6166`）——是否仍被接受未实测，原则第 1 节要它是普通的语法错误；`stdlib/tensor/type.h:34-45` 的 `kernelExtents` 仍用 `-1` 表示未知；运行时诊断名仍叫 `TensorDimensionMismatch`（`kernel/diagnostics/registry.tsv:492`）、谓词叫 `isTensorType`，与"不另有类型名"不合，宜改成数组的说法。`TensorType`、`numericUnknown`、`Tensor<` 已删干净。
20. 已对上的（不是欠账，列出备查）：`ArrayType` 带维度、`T[]` 与 `T[?]` 同一对象（`kernel/core/type/composite/array.cpp:205-210`）；`?`、`...s`、裸 `...` 与 `DimensionAfterAnyRank`；自动绑定、`DimensionNameNotBound`、`DimensionNameUsedOnce`；未知维插 `:op/refine_extent` 运行时检查；秩 0 即元素、空包折叠；`var` 同秩放宽；`ElementOf`/`ShapeOf` 在 `stdlib/types.cml:70-115`。

### 下标、范围与语义

21. **下标按写法分派，不按类型**（arrays 第 4.1 节，原则 5.4）：解析器把含 `..` 或 `range(…)` 的维读成切片（`parse/src/syntax/parser_expr.cpp:881-918`），GCT 对切片维建 `__slice__`、其余建 `__idx__`（`compile/src/gct/builder_expr.cpp:911-1066`）；`[]` 没有 `Range` 重载（`stdlib/prelude.cml:286`、`:300`），所以 `let r = 2 .. 5; t[r]` 不是切片。
22. **`Range` 只落了一半**（arrays 第 5 节）：`a .. b` 已造 `Range` 值（`to_range`，`compile/src/gir/builder_composition.cpp:~277`），`for` 不物化（`prelude.cml:1265`），`map` 与按期望类型转数组已有。没有的：`range(a, b, s)` 仍造 `int[]`（`prelude.cml:1057`）；开放的 `a..`、`..b`、`..` 只在下标里能写（`parser_expr.cpp:258-270`）；缺终点只有运行时故障 `RangeWithoutEnd`、没有编译期错误（`prelude.cml:1100`、`:1112`）；没有 `while` 的 `loop for` 遇缺终点会一直数（`prelude.cml:1203-1207`）；`len`、`is_empty` 先 `to_array` 物化（`prelude.cml:1128`、`:1196`），与"在任何位置都不建数组"不符。
23. **沿第一维的语义没落地**（arrays 第 6.2 节）：`map`/`filter`/`foreach`/`fold` 的声明只收 `T[]`，注释写着"the rank-n meaning is P5 work"（`prelude.cml:1349`，也是一处过程痕迹）；秩 ≥ 2 时结果是数组的数组、不堆叠（`compile/src/gir/builder_control.cpp:2810`），形状不一致不是故障；`sort` 要求 `is_ordered::<T>`、不收数组元素，没有按行字典序（`stdlib/array.cml:353`、`stdlib/types.cml:366`）。另：`map`、`filter` 用推导式写（`prelude.cml:1357`、`:1364`），推导式是 `LOOP`，原则 3.6 要 `each for`——归 `repetition/`。
24. **多维路径赋值 `v[i, j] = e` 没处理**（arrays 第 4.4 节）；一维的 `v[i].f = e`、`+=` 已降成 `__set_index__`/`__set_field__`（`compile/src/gir/builder_operator_writes.cpp:~189-330`）。
25. `===`、`!==` 由 `tensor` 模块导出（`stdlib/tensor/ops/elementwise_ops.cpp:756`），不在核心；`int[]` 的逐元素 `+` 是否可用未核实（`builder_operator_writes.cpp:~60` 的注释说 `int[]` 没有 `+`）。
26. 冒号切片 `a:b` 留在注释里：`compile/src/gct/builder_expr.cpp:904-909`、`:939-1058`，`stdlib/std/builtin/operators/struct.cpp:529`、`:570`、`:644`、`:686`，`stdlib/onnx/lowering.cpp:446`；`kernel/core/forward.cpp:86` 写 `t[a..b..s]`，解析器没有第三个 `..`。
27. 稀疏、量化等库类型没有样板（arrays 第 7 节）。0.3.0 的目标是语言特性，库归 0.4.0，列出备查。

## 二、旧文档里丢掉的

旧组是 `docs/design/arrays-memory/README.cn.md` 与 `plan.cn.md`。

- 内存"三层"里的第 3 层"分代追踪回收管结构体、闭包、字符串、元素为引用的数组"及"分代回收器不变、保留它对小型逻辑计算的优势"：被原则 10.5 取代（程序的值一律计数，追踪只管图）。
- `Tensor` 保留为 `Tensor<f32, [n, m]>` 的别名、裸 `Tensor` 是"数值、元素类型未定"的过渡类型、`Tensor<float>` 是 f64：被推翻（原则 5.4 不另有类型名；裁定 10-21 不设裸 `Tensor`）。
- "暂不支持秩 0、`Tensor<*, []>` 报错并建议写 `[1]`"（plan Q8）：被推翻，秩 0 就是元素本身。
- `map` 在秩 ≥ 2 上结果是秩 1 的 `U[d0]`（plan Q3）：被裁定 10-21 改为堆叠成 `E[d0, ...dims]`，本稿按后者。
- 编译期峰值内存估计 `camel inspect --memory`（README 4.1）：原则没有，代码没有，未写。若仍要，宜进 `pipeline/` 的工具或本组第 6.3 节。
- "跨函数按参数推断消费或借用（参照 Lean 4）"：是内存规划的一种做法，本稿只写"由规划或计数证明"，不定做法。
- 原地规则要逐项核对的冲突清单（视图、`std::prl` 的并行读者、GC 移动、字节码槽位复用、GPU 驻留、闭包捕获、循环收集槽、`tee` 的共享缓冲、`#macro` 冻结的常量）：过程清单，未写。其中两条已被规则本身覆盖：视图与外部块不原地写（memory 第 4.3、5.1 节）；图里的常量还被图持有，更新它按规则复制。其余随回收改成计数后多半消失（GC 移动），剩下的（并行读者、`tee` 缓冲）请施工时对照。
- "要求原地的标签以后视需要再加"：未写，没有这样的标签。
- 稀疏样板里的 `#shard` 切分描述：原则里已没有 `#shard`，只写"每卡一块核心数组加切分描述"。
- "按需加入 fp8、int4 等格式，加一种格式就是补一条定义"：数值类型的集合归 `operators/`，未写。
- "结构体数组留给 Arrow 一项"：原则没有 Arrow，只写"结构体数组不经 DLPack"。
- 文件读取直接读进数据块、Python `bytes` 以外部块借用：归为"外部内存"一句，细节未写。
- 跨语言的环"第一期不回收，以后接入 Python 的循环回收"：改写成"不回收"，去掉了"第一期/以后"；见第三部分第 8 条。
- 红线表里的"小型逻辑计算不因新的内存管理变慢；张量程序的时间与峰值内存下降"与 plan 的 P7 基线方法：是验收要求，不是设计，未写；回收改成计数时这条验收仍然要做，建议进 `testing/` 或施工事项。
- plan 的 P1–P7 实施步骤、文件清单、破坏面、`rowView`/`rowCopy`/`appendRow` 等运行时辅助、"每个返回数组的算子要么有原地形式要么在例外清单"的结构测试、分配计数用例的写法：过程与实现细节，未写。分配计数测试的接口 `std::mem::blocks()` 留在 memory 第 6.3 节。
- plan Q9"`sort_by`、`flat_map`、`zip`、`flatten` 保持秩 1"：与"一套语义"相反，未写；按本稿，它们同样沿第一维。
- 裁定 10-21"只收 f32 的算子在元素类型已知时编译期拒绝"：属于算子的签名（`when is_float` 一类），归 `operators/`，未写。
- 日志"DLPack 往返的重复计数接受保守近似"：报告内存的细节，未写。

## 三、原则里的问题（只报，不改）

1. **循环状态的类型前后两说**：3.5"循环状态……没有标注时按各轮值的类型之并"与 3.10"状态的类型取初值的类型，数组形状不自动放宽"。本稿按 3.10 写（arrays 第 3.3 节）。另：`var` 不写标注时"同秩放宽"来自裁定 10-21，原则里没有；本稿写进了 arrays 第 3.3 节，请定是补进 3.5 还是删去。
2. **`append` 的写法两说**：3.10 写 `losses->append(l)`，11.3 写 `xs->append<5>`；代码是 `append<v>`（`stdlib/prelude.cml:1341`）。日志 10-20（续三）定过"值是普通参数 `append(xs, v)`"、说 H19 改，没有改。本稿按 11.3 与代码写 `append<x>`。
3. **维度里能出现哪些已有名字**：5.4 一面说"已有的名字是引用"，一面说"维度里的名字是维度名或 `constas` 参数"，所以模块顶层的常量不能写进形状（旧设计的 `const IN = 784; f32[b, IN]` 不再成立），"已有的名字"实际只指同一签名里已绑定的维度名与 `constas` 参数；"维度名不能与运行时的变量同名"的范围（形参？函数体里的局部？模块顶层？）也没写。代码只认 `constas`（`compile/src/gct/builder_type.cpp:447-458`）。本稿按"同签名的维度名与 `constas` 参数"写。
4. **5.4 L403 的类型写错**：没有注解时 `[[1.0, 2.0], [3.0, 4.0]]` 应是 `float[][]`（5.1 小数字面量默认 `float`），原文写 `f32[][]`。
5. **`f32[3]` 不可追加的含义不清**：5.4"`f32[3]` 不可追加，要可追加写 `f32[]`"。`f32[3]` 可以赋给形参 `T[]`（未知维接受任何长度），所以 `append` 对它照样能调用、交出 `f32[]`；真正不行的是把结果绑回 `f32[3]` 的名字。本稿按后者写（arrays 第 1.1 节）。若本意是"调用都不行"，`append` 的签名要能表达"只收未知长度"，这在现有类型规则里写不出。
6. **每轮交出数组时 `each` 的结果是什么**：3.6 只说"各轮的值按下标排成的数组"。堆叠成 `E[d0, ...dims]`（裁定 10-21）与数组的数组是两种结果；秩 ≥ 2 上 `map` 按行、`sort` 按行字典序也只在日志里。本稿按裁定写（arrays 第 6.2 节），建议补进 3.6 或 5.4。
7. **10.5 与目标架构冲突**：`docs/design/architecture/abstractions.cn.md` 第 2 节"普通的值（张量、元组、闭包对象）照旧在会移动的分代堆里"、第 14 节"小对象在会移动的分代堆里"，与 10.5"程序的值靠计数回收"相反。按原则为准，本稿 README 第 3 节已注明；架构重写时改。连带：10.5"从图出发的引用不指向会移动的对象"在程序的值都按计数、不移动之后，指的是什么会移动，宜写明（若允许某个后端仍移动值，说一句）。
8. **跨语言的环与释放线程**：10.7 没说 Python 对象与 Camel 闭包互相持有成环时怎样，也没说释放 Python 对象的回调在哪个线程执行。本稿写成"不回收，只多占内存，绑定文档写明"与"回调进队列、由持 GIL 的线程执行"（memory 第 5.2 节），请确认是否就这样定。
9. **负数轴**：5.4"不支持负数下标"；而 4.4 的例子写 `softmax(x: T[n, m], axis: int = -1)`，代码的归约 `axis` 也收 `-1`（`stdlib/std/builtin/operators/struct.cpp:391-400`、`:428-438`）。轴是形状里的下标，负数轴与"不支持负数下标"是不是同一类事，原则没说。
