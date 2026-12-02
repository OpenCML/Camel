# 工作路线与待办

本文件只记录当前顺序、依赖和尚未完成的工作。完成的条目直接删除，历史见提交记录。语义以 [`docs/design-principles.cn.md`](design-principles.cn.md) 为准，最新裁定以 `fsh-dev` 的 `internal/reviews/` 为准。

## 0. 当前排期

**截至 CC 全文截稿（12-03）**（负责人 2026-11-27 定）：八个开发槽里六格做 CC 要的特性（遍即函数的登记与在程序里调用、CC 主案例的前向与反向、edit/view 的四段），两格做重构阶段 3b（事实存储合一、编辑会话两个入口）；格子与验收见 `internal/plans/2026-11-27-cc-before-deadline.cn.md`；合并照常，决策者定期翻看已合的代码，有架构问题就返工。截稿后回到下面这份排期，3b、3c 满格。

### 截稿后（2026-11-21，负责人定：瘦身重构优先）

ECOOP 已交稿。CC 2027（摘要 12-01、全文 12-03）之前，**第一优先是瘦身重构**：按目标架构 `docs/design/architecture/README.cn.md` 的五条路线。**标准是架构干净健康，不是行数**：每件事只有一处定义与一个读者（四个"唯一"）、层次单向、每个文件说得出自己只管什么、没有按名字的特例与第二份真相、新功能有地方放而不必就近堆。行数、大文件数只是把问题照出来的信号，不是目标；为降行数而压缩、为过阈值而拆搬，都不算。顺序（各自独立成格，可并行）：
1. **求导以库为准**（路线五）：库侧定律覆盖求导引擎 `src/stdlib/autodiff/` 的全部用法，剩下走引擎的 `grad` 用户迁到库。**验收是 62 个名字分成三份互不相交的清单、各自归零**：`engine-only`（库侧无律）＋`forward-only`（引擎有反向、库只有前向）＋`neither-half`（库的律不答微分），每一份都由 `node scripts/vjp-parity.mjs --json` 的对应数组逐名字列出。判据不是「`engine-only = 0`」——那个数可以在反向缺失时达成。**C++ 引擎与它的规则表不删**（负责人 2026-11-26）：冻结、不再加东西，留作表达力与性能的对照，`vjp-parity` 继续两边比；各项做得差不多后集中测试优化一轮，删不删由负责人定。
2. **执行语义一份**（路线一）：四个后端与宏求值器不再各自解释节点，边的种类、尾调用、转换与复制节点各只一处；差分测试守着。
3. **算子定义一份**（路线三）：签名、纯度、故障、读写只在定义里；编译器里按算子名字的特例清零。
4. **事实一份**（路线二）：效应、故障、"是不是语句"同源；建图器与提交共用。
5. **分层与内核接口**（路线四）：引用检查转为硬门槛，模块只引内核接口，测试遍移出 `libcamel`。
6. **前端减负**：GCT 与 GIR 两层各查一遍的诊断只留一层；SSA 与名字的残留清零（原 N 车道）。
7. **测试重构**（负责人 2026-11-24）：测试只往里加、从没系统整理过，也拖慢开发。按用途分层（快层带时间预算、跨后端矩阵、压力与计时、金标），一个用例一个用途、按代码结构摆放、覆盖表出来后去重；合并闸门按用例实际执行到的代码精确选测试，不按目录。计划：`internal/plans/2026-11-24-test-suite-refactor.cn.md`、`internal/plans/2026-11-24-precise-test-selection.cn.md`。

二阶导（`jvp-closure`）保留一格照常推进，其余格让给上面六项。

**账**：完成的标志按目标架构第 5 节各路线的"完成的标志"与第 7 节的守护检查（边的种类只在语义层、效应只经事实层、算子 URI 只在定义与登记表、引用检查为硬门槛）。`pace.sh` 的 convergence 一行（行数、大文件、残留）每次照读，当作哪里还乱的线索。

**重构之后的新特性（已记下，不先做）**：
- 在程序里生成 ONNX 对象并交 ORT 执行（负责人描述的目标用法，CC 稿的运行示例用到）：`onnx::model::<F, E>(fn: F, example: E) => Model<F>! when is_function::<F>()` 把函数译成模型值（翻译规则与 `export_model` 同一张表、同样的拒绝），`with <model: Model<F>> onnx::run::<F, A>(args: A) => ResultOf<F>!`（模型是 `with` 参数，数据走普通参数，调用写 `x->onnx::run<model>`；形参写成单个 `args: A` 而不是 rest —— rest 形参不能写类型，编译器原文 `SemanticDiag::RestParameterTypeNotSupported 0x00018B`："The rest parameter '..args' cannot write a type. A rest parameter is untyped: the tuple of the arguments left over is made at the call, so its element types are decided there."） 交 ORT 执行，`with <out: string> onnx::save::<F>(m: Model<F>) => void!` 写文件。`run` 的意思就是把 `fn` 作用到实参上，ORT 只是怎么跑，所以效应与 `fn` 相同（纯张量函数就是纯的），ORT 不可用走错误值。今天未实现，`export_model` 之外都是目标。
- StableHLO 对接（负责人 2026-11-27 定为目标，排在重构 3b、3c 之后）：一个转译遍，与 ONNX 那条路同形，都是局部重写。输入是纯张量的函数或区域，输出是 StableHLO（MLIR）：算子映射到 StableHLO 的算子，循环与分支译成 `stablehlo.while`、`stablehlo.if` 的区域；交给 XLA 或 IREE 编译执行；张量按"头加共享缓冲"交接，与 ORT 那条路相同；效应（打印、读文件等）留在 Camel 这边执行。命名照 ONNX：模块 `stablehlo`，遍 `stablehlo::export_model`（导出）与执行入口同 ONNX 一侧的写法。对接的先后：ONNX 已有（推理运行时），StableHLO 其次（XLA、IREE 与 TPU），TOSA 以后（端侧 NPU）。
- CC 主案例：轮数由数据决定的循环 → 对 `loss` 局部组合（`with_grad` 再接局部优化）→ `onnx::export_model` 把前向与反向循环导出成 ONNX `Loop` → ORT 与 `std::nvm` 数值对照，进测试。已知卡点：导出器拒绝"每轮收集一个值的循环"（`modules/onnx/exporter.cpp` 约 2476 行）；做法按原则 9.9（残差作 `Loop` 的逐轮输出，反向倒序读）。

## 0′. 上一版排期（2026-11-18，论文优先期间，已结束）

**第一优先：论文（ECOOP）需要的**，按车道图 `internal/plans/2026-11-18-lane-map.cn.md`：提交检查六项与按编辑分档（设计稿 `docs/design/graph-editing/` 8.1）、看不到写法与 (a)(b)(c) 测量（A、B）、变换嵌套验收（C、D：`grad(grad(f))`、带效应的 `split`）、规则带访问（K）、图编辑块与动作规则（J、L、M）。

**同时并行：收敛**（不让路给功能车道的下一步以外的任何事；与论文车道动的文件冲突时让论文先合）：
- **N · SSA 收尾**：S3b 就地更新（随 I 车道"实参归谁"）→ S4b 删 `var` 形参单元 → S5 其余形状 → S7 删整套单元机制（`internal/plans/2026-11-16-direct-ssa-construction.cn.md`）。生成器旧的单元路径不再修补，随 E 车道换到 GIR 后删除。
- **O · 事实与算子定义各一份**（目标架构路线二、三）：写谓词收成一个、赋值按 `ASSIGN` 建图不经 `__assn__` 名字、去掉前缀判断、`GATE` 布局一个访问函数、计数的故障归还收进执行层一处（每日审查 11-18 第 3–8 条）。
- **P · 中心文件与两套实现**：超 2500 行的文件按部件拆、要求净减；两套求导在变换嵌套验收后收成一套。C++ 版优化遍**不删**（负责人 2026-11-18）：用命名空间与 Camel 原生版隔开（C++ 版归 `cxx::`，如 `std::cxx::fold`、`std::opt`；Camel 原生版在 `opt` 模块），默认流水线 `std::opt` 暂留在 C++ 版；做对比实验（同一语料与基准上：输出图是否规范相等、不等处逐例归因，优化耗时，优化后程序的运行时间），确定 Camel 原生版能挑大梁后，再另行决定换默认与是否删除。

**账**：决策者每次检查读 `pace.sh` 的 convergence 一行（C++ 总行数对 11-13 审计的 342546、一周净增、超 2500 行文件数、SSA 与名字特例的残留数）。一周净增为正而 N/O/P 两小时无提交，当轮催办；每笔合并报 C++ 净增。

## 1. 当前基线

- 编译器、图 IR、泛型与类型包、规则语言、多后端执行、ONNX/C++ 导出、Python 绑定及编辑工具已经具备。
- 最近一轮完整快层没有非预期失败；已有 `known_fail` 仍是需要逐项消减的真实欠账。
- 开发分支已收束到本地 `develop`。已合内容保留归档标签；负责人专用引用、探针和仍被工作树使用的分支不按普通已合分支删除。

当前重点不是继续铺新功能，而是关闭内存安全、自动微分迁移和图语义三类结构性缺口。

## 2. 近期顺序

### 1. 关闭 GC 根持有窗口（最高优先级）

- 找全 pass 运行期创建、只被 C++ 持有的 `Program` 和图版本，明确每个持有者的 `pin/unpin`。
- 不用“所有 Program 永久 root”掩盖问题，避免图空间、字节码和 JIT 表持续增长。
- 两条 `*_large_bytecode` 在 poison 和移动压力下转绿；修好后加入不依赖 poison 的回归用例。
- 真实程序上的内存安全失败不标 `known_fail`。

入口：`internal/reviews/2026-11-06-who-roots-a-program-a-pass-holds-while-a-call-runs.cn.md`。

### 2. 完成库层自动微分迁移

- 收口反向 `has_aux` 和泛型 `with_grad` 组合，不保留前向实现与反向目标并存的中间态。
- S2 从直接 `vjp` 改为真正的 `grad`，权重放回第一个 `with` 参数；复杂 Transformer 继续暴露缺规则和函数值调用问题，不绕开。
- 删除 `GCNode::tangentArgs`，切向实参身份改由类型和端口内容推导。
- 库层与旧引擎在全部自动微分用例上对齐后，用户全部走库；`buildGradientGraph`、`GradResolver`、`pullback.cpp` 冻结，留作表达力与性能的对照，删不删由负责人在集中测试优化之后定。
- 后续再做完整 `vmap` 覆盖、组合变换和 `remat`。

依据：`docs/design/program-transforms/README.cn.md` 与 `internal/archive/batches-2026-10-31-72h.cn.md`。

### 3. 收尾 P0-2 图语义

- 完成剩余控制边清理；分支、循环和调用的链位都在拥有节点上（分支只有一个 `BRCH` 节点，没有 `JOIN`）。
- 增加能区分删守卫前后行为的用例，不能拿本来就绿的页面当证明。

依据：`docs/design/effects/edges.cn.md`。

### 4. 形状类型与导出正确性

- `match type` 已能拆数组维度，`ShapeOf<T>`、`ElementOf`、`WithElement`、`RowsOf` 已在库层表达；不要重新加入同类 C++ 原语。
- 继续删除 `sumToInfer`、`shapeListType`、`shapeInfer` 中重复描述形状的代码，让声明和通用类型函数成为唯一来源。
- 让动态 batch 导出用例转绿。秩未知且需要前导轴归约时明确拒绝，不能猜 `Reshape` 后静默算错。
- `match type` 分支守卫已定（负责人 2026-11-14：加守卫，`case _ when <pred>`）：`ShapeOf` 等按守卫改写，`ShapeOf<string>` 不再落进数值的默认臂。

### 5. 工程与性能欠账

- 迁移账本只保留“通过数不下降”，删除硬编码计数和按词分类的重复事实。
- 收敛拒绝诊断、测试选择、重复遍历和中英文文档不一致；真实程序上的编译器内部错误不挂 `known_fail`。
- `std::cml` 往返和标准库换入继续收尾，不另建账本或过程守卫。
- 下一项性能任务是字符串构造热路径 `:op/atos`、`:op/add_s`；`gc_soak` 预算不为此调整。

## 3. 后续批次

上述主线完成后，按依赖继续：

1. `vmap` 覆盖 JAX 对齐清单，`grad(vmap(f))`、`vmap(grad(f))`、`jvp(vjp(f))` 等组合及 `remat`。
2. H7 资源效应、H17 原生多维数组、H49/H50 GPU 收尾。
3. 通用语言线：内存管理、诊断、图优化、公开仓库重组和稳定化。

每项工作都保留当前后端的明确拒绝，不为追求用例通过而放宽语义或改变测试期望。

## 4. 科研与稳定化目标

- 核实并推进论文、软件著作权和专利材料；仓库中的年度进展草稿不能代替实际发表或申请证据。
- 稳定 v1.0 前安排语义冻结、内存安全、全量测试、文档与发布窗口，不把持续增加功能当作稳定化。
- 年度进展报告补齐批准号、实际经费、成果证明和最新、可复现的性能数据。

## 5. 本轮不再重复实施

- 库层 `grad = vjp(first_with_as_param(f))` 及旧 `with` 提升路径删除。
- 零数组冒充形状/值的载体删除，以及 `tree::arity` 统一为可返回“无答案”的单一名称。
- 数组维度拆解、库层 `ShapeOf`、`ElementOf`、`WithElement`、`RowsOf`。
- pass 边界检查和有序操作数匹配。（删除保护开关已按原则 9.7 删除。）
- 动态导出失败不再被 `let _` 静默丢弃；相关用例显式处理拒绝并锁定真实诊断。
