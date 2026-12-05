# operators/ 核对记录（给决策者，不进仓库）

基线：`Camel-fsh-dev` 工作树，`3d5bf09508`。路径相对仓库根。只读核对，未构建、未运行。"未查"指没有找到或没有追到。

## 一、与实现的差距（实现欠账）

### A. 算子记录（record.cn.md）

1. **两套登记并存，不是一个合并点。** 旧的 `OperatorTable` 仍有十几个按项分开的入口（`src/kernel/include/camel/core/operator_table.h:469-943`：`set`、`declare`、`setInPlaceForm:600`、`declareConversion:686`、`declareShape:706`、`declareCallForm:831`、`declareSemantics:901`、`declareResources:907`、`declareDefinition:915`、`declareFaults:943`……），再转发进新的 `ops::Registry`（`src/kernel/core/operator_table.cpp:197-241`）。引用 `OperatorTable::instance()` 的文件约 140 个，引用 `Registry` 的约 34 个。`operator_record.h:66` 自己写着"until the table is gone"。
2. **Camel 声明里写的 `panic` 没有进记录。** 解析器认它（`src/parse/include/camel/parse/ast/type.h:263`），前端唯一的读者是 `src/compile/src/gct/builder.cpp:1225`（只用来判断子句是否对资源有承诺）。内建算子的 `panic` 由 C++ 表陈述（`src/stdlib/std/builtin/executors/builtin_semantics.cpp:195-370`）。`scripts/check-operator-panic.mjs:24-29` 自报 378 个算子里 44 个声明了它。
3. **有函数体的函数写 `panic` 不报错**：`src/kernel/core/error/diagnostics/messages/semantic.cpp` 里没有对应诊断（原则 3.9 要求编译错误）。
4. **"会不会故障"有两份说法**：记录上另有故障种类表 `faults`（`operator_semantics.h:328-352`、`:487-493`），内建算子同时陈述 `panic` 与 `{DivisionByZero, 1}` 一类表项（`builtin_semantics.cpp:474-505`），再在 `:361-370` 核对两者一致。文档按原则 3.9 只留 `panic`，种类在故障发生处报。
5. **纯度仍写在注释里**：`src/stdlib/*.cml` 有 116 处 `/// @pure`、`/// @effect`（如 `bytes.cml:15`、`env.cml:12`、`prelude.cml:958`、`:975`），`operator_semantics.h:438-442` 还提到一个核对它们的检查器。原则 3.3：不用注释。
6. **URI 语法不同**：内建算子的模块部分是空的（`:op/add_l`，`prelude.cml` 全篇，如 `:206-235`；`operator_table.h:11`、`:34`），不是 `std:op/add`；模块可以用不是自己名字的"协议"登记（`src/compile/src/gir/builder_modules.cpp:690-705`，`random` 用 `rand:`），文档要求冒号前就是正在登记的模块。
7. **默认的图打印与诊断显示 URI**：`test/plans/feat/compile/golden/sync_ctrl_dedup.dot`（`label=":op/\nadd_l"`）、`test/plans/feat/compile/golden/diag_render/sem_generic_instance.txt`（`<:op/add_l>: (int, int) => int`）。原则 9.3：显示 Camel 名字与类型。
8. **签名在 C++ 里还有一份**：`src/stdlib/std/builtin/modules/globals.cpp` 有 151 处 `StaticFuncTypeResolver::create` 一类（如 `:op/div_l` 在 `:1653-1680`），`prelude.cml` 的声明是去认领这些"核心算出的规则"（`builder_modules.cpp:539-560`）；`src/stdlib/tiles/src/module.cpp` 7 处。张量算子的签名由 C++ 算，`src/stdlib/tensor/signatures/tensor.cml:4-9` 自称"仅供参考、不编译"，里面写着语言没有的并类型 `float[...] | number` 与"元素类型取两边较宽者"（`:40-56`）——后者也是元素类型之间的隐式转换（原则 5.1 不许）。
9. **实现按名字建表**：解释器 `src/stdlib/std/builtin/executors/builtin.cpp:283`、`:308`（`{"op/add_l", …}`）；字节码 `src/stdlib/std/fvm/inline_operators_registry.cpp:30-45`（URI → 指令）；`std::cpp` `src/stdlib/std/cpp/operator_rules.cpp:317-363`（`format(":op/div_{}")`）；张量与 `nn` 按模块名取内核表（`src/stdlib/tensor/module.cpp:187`、`src/stdlib/nn/executor.cpp:21`）。原则 9.10：按算子编号挂在记录上。
10. **softmax 一类仍是"C++ 原子 + 另登记的定义图"**：`softmax`、`log_softmax`、`mean`、`relu`、`sigmoid` 是 `tensor:` 原子，各自用 `declareDefinition` 指向 `tensor_definitions.cml` 里的函数（`src/stdlib/tensor/ops/catalog.cpp:70-84`；定义库在第一次被问到时另行编译）。原则 10.4 要的是反过来：Camel 函数是语义，`#impl` 挂内核。`#impl` 本身已实现（`src/compile/src/gir/builder_call.cpp:1581-1590`、`builder_expr.cpp:928-934`；`src/stdlib/array.cml:169-180`、`:449-470` 是按元素类型分臂的样板），所以这是迁移欠账，`declareDefinition` 这套机制随之退役。
11. **算子契约的检查缺项**：没有 `camel check-module`（`src/tools` 下无此命令）；第 2 条"返回时比一次类型标识"未查到；第 7 条"加载完成后拒绝登记"：新记录有完成与发布（`src/kernel/ops/operator_registry.cpp:869-900`，`operator_record.h:625-657`），旧表的入口没有关闭状态。第 1 条有静态脚本 `scripts/check-operator-uses.mjs`，运行时的调试构建比对未查到。
12. **转换是一个对外可见的 `cast`、且一律 `panic`**：`prelude.cml:963-978` 导出 `cast::<T, U>`（原则 5.1"没有另外的 `cast`"），并因为"一个算子代表所有类型对"而声明 `panic`，于是 `float(i)` 这种不会失败的转换也被当作可能故障，不能自由安排。文档要求按类型对声明。
13. **数值语义只有一份 f32 的**：一个算子跨几种元素类型时，记录只按"float 的情形"写一个计算类型（`operator_semantics.h:169-173`；`src/stdlib/tensor/ops/semantics.cpp:100-103`"f32 when either side is f32"），f64 数组上的同一个算子声明成在 f32 里舍入。比较"在两边的公共元素类型上比"（`semantics.cpp:122-131`），又是元素类型的隐式转换。
14. **记录上有相对代价**：`builtin_semantics.cpp:372-390`（`kCppCostStatements`，除法 8、乘法 3）。原则 9.11 说代价是目标库给的函数值、内核不判断贵贱；这里是 CPU 的知识写进了算子记录。见第三部分第 11 条。
15. **建图期求值是否都走记录上的内核**：C++ 折叠调执行器的内核（`src/stdlib/std/cxx/opt/generic/generic.cpp:1834-1835`），`when` 条件按常量折叠（`src/compile/src/gir/builder_when.cpp:13-16`）；静态循环界、维度表达式的折叠是否同样走内核，未查。

### B. 浮点（floating.cn.md、permissions.cn.md）

16. **浮点除以零仍是故障**（原则 7.1"浮点一律按 IEEE，标量与数组同一条规则"）：
    - 声明：`prelude.cml:206-235` 的 `div_f`、`div_d`、`div_f6`、`div_bf`、`div_c`、`div_z` 都写着 `panic`；`builtin_semantics.cpp:491-495` 的数值说明写"b = +0 or -0 is a fault"并挂 `zeroDivisor`。
    - 解释器：`src/stdlib/std/builtin/operators/ops.cpp:637-650`（`__builtin__div__` 的 f32、f64 分支）、`:372-399`（`/=`）、`:95-98`（复数）；`half_ops.cpp:55-59`（`bf16`、`f16`）。
    - 字节码：`src/stdlib/std/fvm/gotovm.cpp:1112-1113`（`FDIV`、`DDIV` 用带零检查的 `DEF_BIN_DIV_LABEL`，`:151-162`）。JIT 未查。
    - `std::cpp`：`src/stdlib/std/cpp/include/camel/standalone/num.h:107-121`（注释写明"for floats too"）、`complex.h:13`、`:46`；`operator_rules.cpp:327-363`。
    - 过时的注释：`src/stdlib/math.cml:37-38`。
    - 张量的 `divide` 已按 IEEE（`src/stdlib/tensor/ops/semantics.cpp:104-111`）。
17. **复数除以零是故障**（`ops.cpp:95-98`、`complex.h:46`）。文档按"浮点运算一律按 IEEE"写成不故障，见第三部分第 4 条。
18. **epsilon 的定义与名字**：`elementEpsilon`（`src/kernel/include/camel/core/operator_semantics.h:256-280`、`src/kernel/core/operator_semantics.cpp:131-146`）给 bf16 `2^-8`、f32 `2^-24`、f64 `2^-53`——是一次舍入的误差界 `2^-p`，不是原则 7.2 的机器 epsilon `2^(1−p)`；f16 却给 `2^-10`（f16 的机器 epsilon，不是 `2^-11`），同一张表里两种量混着。
19. **库实现的矩阵乘取决于运行时能否找到 OpenBLAS**：先找可执行文件所在目录，再按 `PATH`/`LD_LIBRARY_PATH`（`src/stdlib/tensor/kernels/openblas_library.h:13-25`、`gemm.cpp:10-19`）。同一程序、同样命令行，在有无这个库的机器上走不同的内核、得不同的位；运行记录说明了用的是哪一个。是否算原则 7.6 的"同样配置"，需要定。
20. **后端没有 `safe_fp` 参数**（`src/stdlib/std.cml:198` jit、`:274` nvm、`:291` fvm、`:347` prl）；有它的是 `std::opt`（`std.cml:205`、`opt.cml:741`）、`tensor::fuse`（`tensor.cml:432-434`）、`tiles`（`tiles.cml:79`）。这与文档的设计一致（数值选择在遍里、执行器照图执行），差的是原则 7.4 的措辞，见第三部分第 1 条。
21. 过时的构建注释：`CMakeLists.txt:96-97`"The tensor unary kernels opt back in"，与 `src/stdlib/tensor/CMakeLists.txt:54-70`（已不再打开收缩）相反。

已核对一致、不是欠账的：全项目 `-ffp-contract=off`（`CMakeLists.txt:98`），矩阵乘规范内核是按 k 递增、从 +0 起的显式 FMA 链（`src/stdlib/tensor/kernels/gemm_blocked.inl:11-14`、`:120`）；`max`/`min`/`relu`/`argmax` 按 IEEE 754-2019（`src/stdlib/tensor/kernels/minmax.h:5-26`，共用 `camel/core/math/minmax.h`）；`exp`、`log` 声明 2 ulp（`src/stdlib/math/semantics.cpp:198-227`、`src/stdlib/tensor/ops/semantics.cpp:148-162`）；浮点数组归约在 f64 中累加、`mean` 的规范形、空数组的故障种类（`src/stdlib/array.cml:147-226`）；浮点转文字最短往返、NaN 写 `nan`（`src/kernel/include/camel/utils/number_text.h:10`、`:614`）；半精度在 f32 里算、舍入一次（`src/kernel/include/camel/core/type/base.h:87-95`、`half_ops.cpp:68-80`）。

### C. 整数（integers.cn.md）

22. **没有 `i8`、`i16`、`u8`、`u16`、`u32`、`u64`**：类型编码只有 `Int32`、`Int64`（`src/kernel/include/camel/core/type/base.h:56-107`）；`prelude.cml` 的标量运算只覆盖 `i32`、`int`、`f16`、`bf16`、`f32`、`float`、`c64`、`c128`（如 `:150-235`）；这些名字只在标签参数的类型文本里出现（`src/compile/src/gir/builder_tags.cpp:100`）。原则 5.1 列了它们。
23. **整数加减乘依赖 C++ 的有符号溢出**（未定义行为）：解释器 `ops.cpp:517-527`（`left + right`），字节码 `gotovm.cpp:132-139`、`:1095-1096`；构建没有 `-fwrapv`（`CMakeLists.txt` 只有 `:98` 的 `-ffp-contract=off`）。`std::cpp` 用显式的回绕函数（`num.h:51-94`），商与余数有共用的 `src/kernel/include/camel/utils/int_div.h:15-29`。JIT 未查。
24. **整数的 `^` 经 `double` 的 `std::pow` 再转回整数**（`ops.cpp:701-714`）：超过 2^53 不精确，超出范围的转换是未定义行为，负指数的结果取决于 `pow` 的舍入；声明没有 `panic`（`prelude.cml:541-546`）。文档：精确的重复乘法、回绕，负指数取截断商，`0 ^ -n` 是 `DivisionByZero`。
25. **`shl`、`shr` 文档写了 `@fails InvalidArgument`，声明却没写 `panic`**（`src/stdlib/math.cml:638-657`）：第 2 条欠账里的一例，优化器会按"不会故障"对待它们。

已核对一致的：转换的故障与种类（`src/kernel/include/camel/core/numeric_convert.h:5-20`，`T(x)` 与 `as` 共用）；字面量的任意精度有理数运算与 `LiteralNotRepresentable`（`src/compile/include/camel/compile/literal.h:4-19`），除数为零不折合、留到运行时（`src/compile/src/literal.cpp:451-455`）；折叠遇到必然的故障不折叠并警告 `ConstantExpressionFaults`、`fail` 除外（`generic.cpp:1836-1849`、`src/stdlib/graph/txn.cpp:534`）；最小整数除以 -1 回绕、对 -1 取余得 0（`int_div.h:11-29`）。

### D. 许可（permissions.cn.md）

26. **`nondeterministic` 没有算子一侧**：记录上没有"这个实现是不确定的"一项（`operator_semantics.h:444-530`），没有"只能在授予了许可的代码里使用"的检查，也没有"没授予就选确定实现、没有就拒绝"的选择。现在只有标签（`src/kernel/core/tags.cpp:107`）与规则检验里的"无法检验"（`operator_semantics.cpp:187`、`src/stdlib/rewrite/module.cpp:4281`）。
27. **算子替调用者授予许可**：归约律有 `LawOrder::Unordered`，读作"自带 `reassociate`"（`src/kernel/include/camel/core/index_semantics.h:383`、`:434`），对应 `para.cml:44` 的 `unordered_reduce`。原则 7.2"模块不能替调用者扩大许可"、3.6"不另设 `unordered_` 一类的变体"。也是 `repetition/` 的欠账。
28. 与本组相邻、不在本组正文的：标准标签 `#independent`（`tags.cpp:183`，`src/kernel/core/node_attrs.cpp:508-516` 称作"a scheduling permission"）不在原则里，归 `repetition/` 核。

已核对一致的：许可标签由核心声明、`finite_math` 是别名组、`#strict` 可贴函数与块（`tags.cpp:87-131`）；每节点的许可列（`src/kernel/include/camel/runtime/graph.h:716-718`）；建图时按词法作用、lambda 取写它处的许可（`src/compile/src/gir/builder.cpp:1571-1583`、`:1952-1957`）；有效许可只有一处实现（`tags.cpp:638-660`）；`#requires` 的解析、诊断与匹配时的过滤（`src/parse/src/ast/builder_rule.cpp:183-267`、`src/kernel/runtime/writings_driver.cpp:210-214`、`:487-489`）；规则检验按许可分命题（`rewrite/module.cpp:995-1016`）；公共子表达式合并把许可放进键（`src/stdlib/opt.cml:162-170`）；展开定义时加上被展开节点的许可（`src/kernel/runtime/definitions.cpp:590-600`）；克隆保留许可（`src/kernel/runtime/draft_clone.cpp:411`、`:602`、`:710`）；库实现的选择记在节点属性上，`#strict` 与 `safe_fp=true` 下写规范实现（`src/kernel/core/node_attrs.cpp:535-554`）。

## 二、旧文档里丢掉的（`docs/design/op-semantics/README.cn.md`）

- 开头的实施状态、各阶段车道、基线提交、【实测】【读码】标注、提出者与分工说明：过程记录。
- 第 0 节摘要的"七个决定"：仍成立的已拆进各页；其中"`OperatorTraits` 五个位作热路径、`OperatorSemantics` 作富信息"的两层结构是实现形态，按"一条记录"收进 record 第 7 节，不再写两层。
- 第 1 节与 IC 稿的对照与 D1–D7：IC 稿不是规范。D1 被原则第 7 节取代；D2（准仿射表达式为主、子图只作退路）、D3（顺序维）、D4（重新分组与置换分开）、D5（实例是事实、许可是图的内容）保留进 properties；D6（调度、降级、代价不进核心）保留为"代价不在记录上"；D7（资源）归 `evaluation/`。
- 第 2 节现状（Tiles 自己写死的东西、CPU 内核的审计）：现状调查。其中 `max`/`min` 的位置相关规则、GEMM 的收缩、softmax 的倒数乘法已改；"标量浮点除零是故障、张量按 IEEE"已被裁定取代。
- 第 3、4 节的 C++ 结构体与 API（`OperatorKey` 的 `major.minor`、`declareSemantics`、`bind`、`declarationEpoch`、登记时的五条检查）：实现细节；跨进程按 URI 加语义版本绑定一句留在 record 第 1 节，细节归 `modules/`；登记检查收成 record 第 2 节"填完时核对自身一致"。
- 4.2 的 `FaultSpec`（故障种类与触发它的操作数）：按原则 3.9 去掉，记录只有 `panic`。Tiles 用它决定"何时插零检查"的需要，改由各后端按算子的定义实现故障路径。
- 第 5 节的五个例子、`substitute`/`splitDims`、`rowMajorView`、`sem::einsum` 简写：只留窗口（填充与排除）、分块尾部两个例子与"逻辑映射与存储映射复合"一句；API 归 `gpu/`。
- 5.4 保守情形表：收成 properties 第 6 节。
- 6.1 关于 `std::cxx::algebra` 默认放宽的段落、`NumericPolicy` 三个取值的来历：被原则 7.3 的默认值取代；三种策略留在 permissions 第 8 节。
- 6.3"每节点一个字节"：现为每节点一列位集（16 位，含 `nondeterministic`、`refine_accuracy`）；存放细节归 `graph-model/`。
- 6.5 `@numeric(...)` 的写法：被标签取代。
- 6.6 `unordered_reduce` 等同于节点上的 `reassociate`：与原则 3.6、7.2 冲突，不写；记为第一部分第 27 条欠账。
- 6.7 `max`/`min` 的候选 B、C，6.9 的 Tiles 与核心审计项：已裁定或已修；仍成立的 Tiles 项（NVRTC 精度选项显式给出并进缓存键、`expf`/`logf` 对照声明上界、正确舍入类改为逐位比较）留在 floating 第 9 节一句，细节归 `gpu/`。
- 第 8 节资源的声明（`Binding`、`Region::Mapped`、`ResultAlias`、`Ambient` 类、`writesOperand`/`touchesClass` 等）：归 `evaluation/`（资源效应系统）与 `arrays/`（原地形式、视图）。
- 第 9 节定义图的登记、延迟编译定义库、`expandDefinition` 的接口与版本：改由 `#impl` 承担（函数体就是定义），"定义图是规范"保留；`declareDefinition` 记为欠账第 10 条。
- 第 10 节图事实（种类登记、印记、`lineage`/`serial`、保守失效与锥散列、持久化三类信息）：归 `graph-model/`（存储与派生数据）与 `graph-editing/`（事实）。本组只用"实例与重排自由度是按版本缓存的事实"一句。
- 第 11 节 `LOOP` 的消费接口与收集输出：归 `graph-model/`、`repetition/`、`transforms/`。
- 第 12–14 节分阶段计划、Tiles 迁移表、给 Tiles 的待办：过程记录。
- 第 15 节 Q1–Q11：都已裁定并写进原则（Q1 选拆成四项、Q2 词法范围含 lambda、Q3 无模块级许可、Q4 逐个声明上界与 `exp`/`log` 2 ulp、Q5 IEEE 754-2019、Q6 `maximum(x, +0)`、Q7 FMA 链、Q8 提高精度也算、Q9 无实例、Q10 定义是规范、Q11 入口不接受许可），按结论写进各页，不留问答。
- 第 16 节最不放心的地方、附录 A 复现：过程记录；第 1 条"声明是代码，靠声明求值器与穷举测试守住"保留在 properties 第 5 节末。

## 三、原则里的问题（只报，不改）

1. **7.4"`std::opt safe_fp=true` 与各后端的同名参数"**，与 3.6"后端照图执行，不改运算的分组"、9.6"换用库实现记在节点属性上"不协调：执行器没有数值选择可收紧。数值选择都在遍里（`std::opt` 的代数阶段、`tensor::fuse`、`tiles::compile`），安全模式应是"做数值选择的遍的同名参数"。文档按后者写。
2. **10.4"每个原子声明它的语义事实（纯度、资源、下标映射、定律、导数规则）"**，与 9.9"规则集……不在导入时挂到算子记录上"、9.11 及架构 2.4 冲突。建议把"导数规则"从这一列表里拿掉，或写成"导数规则写进规则集"。
3. **5.1"值放不进目标类型的转换是故障"**没有区分浮点变窄：`f64` → `f32` 超出范围按 IEEE 得 ±inf（7.1"浮点一律按 IEEE"），实现也是如此（`numeric_convert.h:18-19`）。建议在 5.1 写明这条只管目标为整数（及字符串到数）的转换。
4. **复数除以零**：7.1 与对应的裁定只说"浮点除以零"。复数的分量是 IEEE 浮点，文档按"不故障、分量按 IEEE"写；需要确认。
5. **整数的细则原则没写**：除法向零截断与余数的符号、无符号整数的回绕与移位、一元负号对最小整数、整数 `^` 的负指数。文档写了实现现在的截断规则，并为 `^` 选了"截断商、`0 ^ -n` 是 `DivisionByZero`"（实现现在是 `std::pow`，不能作数）。按原则开头"没有覆盖的问题不自行选定"，这几条需要裁定或确认。
6. **11.5"程序的输出……在各平台上是相同的字节"**与 7.1、7.6（超越函数只承诺上界，默认的 `reassociate`/`contract` 下不同设备不逐位相同）在数值输出上相抵：`println(exp(x))` 在两个平台上可以打印不同的字节。建议 11.5 限定为文字的规则（换行、浮点转文字的规则本身），或写明数值内容按第 7 节。
7. **7.1"NaN 的负载位与信号位不属于值"与 7.7"`max`、`min`、`relu` 得出的 NaN 一律是标准的安静 NaN"**：前者说负载位不可观察、不保证，后者对它作了承诺。不冲突到要改实现，但读起来相抵；建议 7.7 这句说成实现的性质，或删去。
8. **7.3 表里 `change_precision` 写"以较低精度（TF32、BF16 等）计算"**，7.2 的定义是"降低与提高都算"。表的说明窄于定义。
9. **10.5 第 6 条"算子声明 `nondeterministic`"**没有给出声明的写法（像 `panic` 一样的关键字，还是只经 C++ 入口的记录项）。文档写成记录上数值语义的一项，由陈述数值语义的那个入口写。
10. **广播规则原则里没有**：4.2 说 `===`"形状规则与其他逐元素运算相同"，7.1 说"维度可能为 1 的广播在形状确定之前不给出索引映射"，但尾部对齐、长度 1 拉伸的规则本身没写；7.1 这句也是下标语义的事，放在"规范算法"一节里不顺。文档在 properties 第 5 节写了尾部对齐的规则（与实现一致）。
11. **架构 2.4 把"代价，供提取与调度使用"列为算子定义的一项**，与原则 9.11"提取的代价是一个显式的函数值，由目标库提供……内核不判断谁贵谁贱"不一致；实现里记录上有 CPU 的相对代价（第一部分第 14 条）。文档按原则写：记录只给性质，代价函数归目标库。
12. **缺省读法不对称**（观察，不是矛盾）：没写 `uses` 是保守的"写全局资源"，没写 `panic` 却是乐观的"不会故障"承诺。仓库内靠检查脚本、第三方靠运行时检查（契约第 5 条）兜底；原则里两句分在 3.3 与 3.9，读者容易以为两者都保守。
13. **4.2"位运算用函数（`bit_and` 等）"**，而 4.1、5.1 又有一元的按位取反 `~`。小的措辞不一致。
