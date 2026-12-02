# 核心层按设计施工：在做的与排队的（12-02）

负责人："必须按设计完整实现"。依据是设计审计（`internal/reports/2026-12-02-design-audit.cn.md`）。核心层由决策者的开发子代理做（同时至多 5 个），推 `dm/core-*` 枝，协调者在构建机上测、查根因。冻结北京 12-04 12:00，不为赶工牺牲质量。

## 在做

| 事项 | 枝 | 内容 |
|---|---|---|
| core-ssa | `dm/core-ssa` | SSA 成为唯一降级；臂内绑定、`var` 形参写回、捕获按值、确定赋值、分支元组；删 Legacy、`--lowering`、cell、`copyNodeOf` |
| core-node-kinds | `dm/core-node-kinds` | `DREF` 移出图（已推）→ `ACCS`、`FILL` 并入 `OPER` → `BIND` |
| core-brch-regions | `dm/core-brch-regions` | 统一的分支读接口 → 执行计划的分支事件 → 存储翻转、删 `JOIN` |
| core-edges | `dm/core-edges` | 种类表与端口组 → 同步边多前驱 → 控制边并入同步边 → 删旁数组 |
| core-transforms | `dm/core-transforms` | `reinterp` 成为通用算子；`jvp`、`vmap` 是它的一行库写法；删 C++ 求导引擎（用例迁移与对拍由协调者做） |

## 排队（谁先空出来接下一件，按序）

0. **`Ref` 的归还点按依赖边定，不按拓扑下标**（正确性，排第一）：`std::prl` 上只要 `each` 的体碰过一个 `Ref`，之后再读它就中止（`state/module.cpp:106`，`-t 1` 也中止；`nvm`/`fvm` 不中止）。`loopRepeatingOver`（`exec_plan.cpp:1635-1649`）把 `plan.topo` 当执行顺序，判"每轮都跑"就把归还挪到 `loop.position`；可同一文件 `:640-645` 写明只有图的边排序两个节点、`std::prl` 会乱序。改成按"边是否真把这次使用排在循环之后"定归还点。验收例：协调者的 `probe-b7/g_one_round_trailing.cml`。与 `box_of_a_round` 是否同根，定位后并排写。
0b. **Debug 构建里两处核心断言**（正确性，小）：`draft_session` 在 `modules/rewrite/module.cpp` 一侧缺 `RootScope`（8 条用例，断言消息自带修法，把生命周期写清）；`func.cpp:41` 补 `code()==Function` 守卫（4 条）。
1. ~~静态求值在执行器上跑图~~ 撤销（负责人 12-02：编译器是黑盒，只要求产出标准的图；编译期必要的计算不必产出图）。论文 CC 03-design:10 那句由论文一侧放宽。
2. **图的释放只有一条路**（`capacity.fold_clone_limit` 退出时 SIGSEGV）：逐图回收与 `GCGraphManager` 整块回收都经同一个释放函数，由它调 `facts::forgetGraph`。
3. **编辑只有 `view`/`edit` 块一种写法**（CC 04-implementation:33、fig-cse-full；ECOOP rewriting.tex:35-39）：`open`/`commit`/`graph_of` 旧接口删除，`opt.cml` 与用例迁到块；句柄不得离开块，由类型检查报错（`outline` 不再交回草稿句柄）。
4. **`std::opt` 默认走 Lang 的 `opt::optimize`**（CC 05-libraries §5.1）：按优化器设计 §6、§7 的三条（同一张图、闸门全绿、编译时间同一量级）验收后切默认；C++ 遍留作对照。排在第 3 件之后（`opt.cml` 先迁到块）。
5. **推导式只降成 `EACH`**：先由协调者把 `each` 单线程开销压到与 `map` 持平（`prl-each` 事项），再切默认、删 `--comprehension` 与 `filter`+`map` 那条降级。
6. **规则语言补齐**（ECOOP rewriting.tex:67-76）：多根、区域、访问锚点、调用模式。
7. **没有单独的程序层**——分两半（负责人 12-02）。**语义层冻结前做**：今天提交会把结果"发布"进上下文的当前程序（`draft_session.cpp:1774-1800`、`2361-2400`，`Context::installRuntimeProgramIfCurrent`），并在提交之间比较并交换、rebase、合并冲突，这是语义层的程序对象，删掉：提交只交回新函数值，流水线按值传。**实现层定版后做**：函数值不再绑 `Program`、不靠 `GraphId` 找图，直接持有图加环境表。原文：（核心抽象 §2；CC 03-design:21 正文陈述）：函数值 = 图 + 捕获 + 环境表，`Program`、`GraphId` 退出核心。graph-model 与 graph-store 两份设计在这一点上的冲突，以核心抽象 §2（负责人 11-22 定）为准，graph-store 订正。
8. **派生信息移出图**（核心抽象 §1）：写掩码、切向位置、提升来历、门消解标志改由事实层推出。
9. **`each` 轮间冲突按资源修饰词判**（设计原则第 3 节 `each` 一条、`docs/design/concurrency/`）：`roundConflictsWithItself`（`resources.cpp:2547-2551`）今天"不是纯读就冲突"，`ResourceKeys` 不带修饰词；改成 `unordered` 资源上的写、只收值的原子操作不算轮间冲突，提交检查 `eachBodyWrite` 同步认。执行侧的轮间并发归协调者（`prl-each`）。

不属于核心层、交协调者的：`prl` 只留一条执行路径（排在 5× 判定之后）；`each` 带效应时"不定先后"的声明不起作用（审计 B7，牵涉 `prl` 验收）。

## 冻结后、0.3 之前：`prl` 深入优化（负责人 12-02）

冻结前只修 `prl` 的正确性与 5 倍判定所需的那几处；下面这些放到冻结之后、0.3 发版之前集中做：

- **开任务的粒度**：今天是静态的深度上限（⌈log2(线程数)⌉+2，设计原则第 229、231 条）。负责人最初的实现是动态的：能并行就开，并行容量满了才就地执行。递归树不均匀时动态的更好。改它要先改这两条原则，由负责人定。
- **只留一条执行路径**：逐节点解释器（`taskflow.cpp`）与字节码交接两条并存，收成一条。
- **安全点握手的锁竞争**：收集器持 `registryMutex_` 自旋等静止，叶子用 Camel 写的归并排序因此内核态时间极高。
- **线程与核**：大小核混合的机器上的线程放置、超线程的取舍，按物理核的曲线定默认线程数。

## 下一个空出的开发名额先接：`grad(grad f)`（反向套反向）

`jvp(vjp f)` 已通（`dm/core-transforms@cf60b990c0`）。`grad(grad(x⁴))` 在 2 处应为 48，今天卡在 `split`：`exitHalvesOf` 把函数成员一律放进前向一半，而内层交出的回传闭包同时捕获前向的残差与只有线性一半能算的量。按 `docs/design/program-transforms/nested-transforms.cn.md` 2.5（负责人 12-02 定，论文重点）：闭包是 `BIND`（静态代码 + 捕获），三个算子各一句话、不为函数开特例。在 `BIND`（`dm/core-node-kinds`）合入之后基于它做，不在旧的闭包表示上打补丁。诊断与图转储见容器 `/work/dm/core-transforms-plan.md` §10。冻结前要做。

## 定版后的重构项

- **编译期求值器收成一套架构**（负责人 12-02）：编译器是黑盒、不要求产出图，但求值器不能散在各处。今天至少两份：语法树上的 `GctConstantEvaluator`（`src/compile/src/gir/builder_when.cpp:203`，类型函数与 `when` 条件）与建图期的 `literal.cpp`。定版后收成编译器内部的一个求值组件：一处定义"编译期能算什么、怎么算"，类型函数、`when`、静态循环界都经它；与执行器在同一表达式上的语义一致由差分测试钉住。已查到的现状：`builder_when.cpp` 里其实有三套自算——语法树解释器 `GctConstantEvaluator`（按名字做算术）、`when` 条件树自求值的 `whenOf*` 一族、常量位置折叠 `foldConstantCall`/`foldRunBody`；`literal.cpp` 是字面量的精确值（原则 5.1：字面量之间精确计算、中间不溢出，执行器的定宽整数做不到，收敛时保留它作字面量的值表示）。`rule_templates.cpp` 已有把 `when` 条件编成图、由 `NodeVMSchedPass::callGraph` 执行的通路，可作参照。
