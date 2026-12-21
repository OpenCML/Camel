# 算子的下标语义：迭代域、访问、归约律

## 为什么

后端与遍要回答的问题常常是"结果的这个元素由哪些操作数的哪些元素算出来"：能不能把两个逐元素算子融合成一次循环，一个归约的求和能不能重排或分块，某个切片是否越界，把一个算子放到设备上要读多大范围，结果的一个分块要用到输入的哪一块。如果每个后端各按算子的名字写一遍，加一个算子就要改所有后端，名字没有覆盖到的算子只能按"读全部、写全部"保守处理。

所以算子**用数据说明自己的下标语义**（`docs/design/op-semantics/README.cn.md` 第 5 节、第 7 节）：一个遍或后端不认识算子的名字，也能读出它的迭代域、各操作数在每个点读哪个元素、结果的元素被哪些点写、归约怎样合并。这份数据只写**逻辑上**的映射，不知道存储；后端把它与自己的存储映射复合（行主序的操作数由 `rowMajorView` 给出偏移与步长，这就是 tiles 所说的重新索引）。

`src/kernel/include/camel/core/index_semantics.h`、`src/kernel/core/index_semantics.cpp`；类型同属 `camel::core::sem`。

## 1. 数据结构

- **表达式**（`ExprPool`、`Expr`、`ExprOp`）：迭代域里的下标表达式是一种拟仿射语言：`Const`、`Dim`（域的第几维）、`Param`（域的第几个符号参数）、`Add`、`Mul`（左边必须是常量或参数，即系数）、`FloorDiv` 与 `Mod`（右边必须是正的常量或参数）。表达式被驻留进池（`ExprId`），同一个表达式只有一份；`affine(id, dimCount, params)` 在参数已知时把它化成各维系数加常数的仿射形（`AffineForm`），化不成则返回空。构造时检查除数合法（`requireDivisor`）。
- **域**（`Domain`）：一组整数元组 `(d0, d1, ...)`，每一维有范围与**角色**（`DimRole`：`Parallel`——各点互相独立；`Reduction`——这一维上的贡献汇合到同一个输出坐标；`Sequential`——这一维上的贡献按顺序进入一个递推）。域有符号参数（`Param`，`ParamSource`：`Extent`——某操作数某轴的长度；`Static`——常量实参，可以是整数或整型数组的某个元素；`Runtime`——只在运行时才知道的标量实参；`Derived`——由别的参数算出，能写成拟仿射时给出表达式），已知时带值；对参数的线性约束（先决条件，由算子在计算前自己检查保证）；一个守卫 `Predicate`（合取，空表示恒真）：盒子里守卫不成立的点**不存在**，既不读、不贡献也不写。点的访问次序是元组的字典序，这就是**规范次序**。
- **访问**（`Access`）：每个操作数一个，按实参顺序；每个点读哪个元素，写成操作数每个轴一条拟仿射表达式；这些坐标有意义的条件（一个 `Predicate`）与条件不成立时发生什么（`OnInvalid`：`Unreachable`——声明断言它在域内恒成立；`Fault`——到达这样的点是故障 `IndexOutOfRange`，在任何写之前；`Excluded`——这个贡献不存在，归约跳过它，写不发生；`Padding`——读出的值是指定的位模式）。另有**间接访问**（`Indirect`）：某一轴的坐标从另一个操作数的元素里读出（gather；对写的坐标是 scatter）；以及"读整个操作数"与"不读任何元素"两种。
- **写**（`Write`）：每个点贡献到结果的哪个元素，以及汇合时怎样（`WriteMode`：`Unique`——不会汇合；`Combine`——按实例的归约律合并；按域的次序后写覆盖前写）。
- **检查**（`OperandCheck`）：进入时操作数必须满足的值（切片的界在轴内、gather 的下标在操作数内），不满足时的故障，以及写出合法区间的表达式。
- **实例**（`IndexedInstance`）：上述内容对**一次调用**的汇总，附参数的值、各维的范围（参数已知时）、一个名字（用于文字形式与诊断，如 `sum_f32_via_f64`），以及归约律的引用。
- **含义**：对域内、守卫内的每个点 `t`，按 `coords(t)` 读每个操作数（有效性不成立时按 `OnInvalid`），算一个贡献，写到结果的写坐标；点按规范次序访问；汇合在同一坐标的贡献按归约律合并。
- **实例化函数**（`InstantiateFn`）：算子不声明一张固定的映射——它的映射依赖每次调用的秩、各轴长度与常量实参（`[m, n]` 与 `[n]` 的 `add` 不是 `[n]` 与 `[n]` 的 `add`）。算子声明一个函数，由算子表保存在算子的语义记录里；在一次调用已知的事实（`InstanceContext`）上调用它，返回一个实例，或者**什么也没有**：秩未知、广播里某轴长度可能是 1 也可能不是（决定：形状未知之前没有实例）、常量实参不是常量，都不给实例，消费者把"没有实例"读成"读每个操作数的全部、写全部结果、对元素一无所知"。`instantiate(oper, context)` 是统一入口。

## 2. 归约律

`ReductionLaw` 说明汇合在同一个结果坐标的贡献怎样合并（设计 7）：运算（`LawKind`）、元素类型、累加类型（贡献先转成累加类型再合并，最后一次舍入成结果类型：求和 `sum_f32_via_f64` 就是 f32 转 f64 累加）、起始值（`LawInit`：常量位模式或某个 `with` 操作数）、空归约的结果（`LawEmpty`）、规范次序（`LawOrder`）、收尾（`LawFinalize`），以及精确的代数事实：结合律、交换律、单位元（浮点加的单位元是 `-0.0`，因为 `+0.0 + -0.0 = +0.0`；最大值的是 `-inf`）。**浮点加与乘从不宣称精确结合。** 自定义的律（`Custom`）指名一个 `with` 操作数存放合并函数。

- **重排自由度**（`reorderFreedom(law, granted)`）：一个后端能否对一个节点的归约重排或重分组，由律的代数事实加上**节点自己的许可**（`granted`，数值许可位，原则 7.2；`#strict` 撤销全部）一起决定，不由算子名决定。同一个律，写了 `#reassociate` 的节点可以重结合，没写的不可以。
- **律的自检**（`checkLaw`，设计 4.4 第 4 项）：常量能放进累加类型；浮点加乘不宣称精确结合；从第一个贡献开始的律在没有贡献时必须有故障；自定义律指名了合并操作数；操作数起始值指名了操作数。有问题返回一句话。
- 文字形式（`toString`）稳定：`sum_f32: add f32 -> f64 -> f32, init 0x0, ascending, empty initial, commutative, identity 0x8000000000000000`，供转储与对照。

## 3. 变换与读出

- **`splitDims(instance, splits)`**：把一维拆成 `(outer, inner)`，`dim = factor * outer + inner`，`inner < factor`；原有的界作为守卫写进新实例（守卫在"声明的"实例里是空的）。这是分块与向量化的基础。
- **`rowMajorView`**：行主序操作数的访问，线性下标是 `offset + Σ strides[d] * t[d]`，后端用它与自己的存储复合。
- **谓词求值**（`holds`）：在已知形状上检查一个条件，给消费者与测试。

## 4. 谁产生、谁读

- **产生**：算子的语义记录（`OperatorSemantics`，`operators-and-resources.cn.md` 第 5 节）里存实例化函数与归约律；张量栈从自己的算子定义产生（`src/stdlib/tensor/ops/indexing.h` 的 `instantiate(OpDef, InferContext)`，`tensor.cn.md`）。
- **读**：资源分析用实例算出一次调用触及的区域（`src/kernel/include/camel/runtime/resources.h#regionBounds`，`src/kernel/include/camel/core/resource_semantics.h`、`resource_set.h` 把操作数的访问写成区域，没有实例就读成整个操作数）；图的事实层把一个节点的实例作为事实保存（`src/kernel/include/camel/runtime/core_facts.h`）；ONNX 导出的降低（`src/stdlib/onnx/lowering.h`）与 tiles 的访问分析（`src/stdlib/tiles/include/tiles/internal/access.h`，`tiles.cn.md`）读它来决定融合、分块与设备上的读写范围。它们都不按算子名分支。

## 5. 不变式

- 一个实例只描述逻辑元素与逻辑坐标，不含存储布局；
- 没有实例等于"什么都不知道"，消费者按最保守处理，从不把"没有实例"读成"没有读写"；
- 点的次序是域的字典序；汇合的结果由归约律与节点的许可共同决定能否重排，不依赖算子名；
- 一个声明过的实例没有守卫，守卫只由 `splitDims` 一类变换加入；
- 律必须通过 `checkLaw`；浮点加乘不宣称精确结合。
