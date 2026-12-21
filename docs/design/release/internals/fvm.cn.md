# `std::fvm`：字节码与窥孔优化

## 1. 为什么

`std::fvm` 是 `std::run` 默认指向的执行器（`backends/` backends 第 5、7 节）：把图（经执行关系的共用计算，[exec-plan.cn.md](exec-plan.cn.md)）降成一份紧凑的字节码，用一个计算跳转的解释循环执行。它存在是为了速度——字节码把"每个节点问一遍它是什么种类、它的输入在哪里"这件事挪到编译时，运行时只剩取指令、算、写槽。`std::jit` 与 `std::prl` 都建在同一份字节码上，所以字节码的格式与语义是三个后端共同的约定，改它就是改三个后端。

字节码是后端从计划降出的派生物，不承载语义：它与图不一致时错的是字节码。计划里的事实（序、臂、尾调用、引用计数的行、每个位置的值在哪）编译时读一次，运行时只在引用计数的行（第 6 节）与故障门（第 4 节）处读计划。

代码在 `src/stdlib/std/fvm/`。

## 2. 管线

```
执行计划 --compile--> 一张图的字节码 --BytecodeOptimizer--> 窥孔优化后的字节码
         --link--> 一份镜像（各图的字节码首尾相接，调用与跳转填成绝对地址）
         --FastVMSchedPass--> 解释执行
```

- **`compile`**（`src/stdlib/std/fvm/compile.cpp#compile`）：对一张图，读它的计划，按序为每个位置发指令。`CompileStrategy` 有：是否识别尾调用（`enableTailCallDetection`）、是否把算子内联成算术与比较指令（`enableInlineOperators`）、是否内联数组算子（`enableInlineArrayOperators`）、窥孔优化的开关集，以及两项只有并行宿主的镜像才要的（`emitForkPoints`、`emitWaits`，第 7 节）。所有调用者问同一组问题（`kCompileStrategy`，调用者只能改说明谁在问的 `passName`），所以同一张图不论由谁到达，编出的字节码相同。
- **哪些位置发指令**：位置的值怎样产生由 `camel::runtime::positionValueAt` 回答（[exec-plan.cn.md](exec-plan.cn.md) 第 4 节）：`NoSlot`（端口）与 `Forwarded`（`GATE`）不发指令，前者的槽属于绑定它的区域，后者的值就是它第一个普通输入的槽；分支头与分支尾是同一个 `PICK` 的两个位置，各发 `PICK`、`JOIN`。故障要用的"这条指令属于哪个节点"（第 4 节）对不发指令的位置仍按位置记下。
- **`compileAndLink`、`compileAndLinkFrom`、`compileAndLinkGraphs`**：把可达的图编好，把调用的目标与跳转链接成绝对地址。`...From` 用于运行中才出现的图（例如运行时构造的梯度），把它们编进已有的镜像：已经有入口的图用已知入口，新图放在给定的基址之后。`...Graphs` 只编给定的那些图，给只把部分图当字节码执行的宿主用（第 7 节）。
- **一张图一个版本一份字节码**：第一次执行一个版本时编译（`compileLate`），之后复用；版本被回收时，它在镜像里的那一段（`CodeLease`）还给代码空间，源源不断造新图的程序不会把镜像撑满。字节码、入口、JIT 入口、各标志是后端自己的状态（第 6 节），按"程序、环境表"分项保存：同一个图版本被新旧两个程序持有、绑定不同时，各有各的一份，经一个程序的调用不会拿走为另一个编好的机器码；环境表的代数变了，由旧代编出的项重建。
- **含节点 `JOIN` 的图走参考执行器**：`FastVMSchedPass` 在开始前看可达图的执行计划；只要有一张图的 `joins` 非空，就把整个程序交给 `std::nvm`（`applyFrom` 也是）。`std::jit` 经同一入口，`std::prl` 在自己的入口做同样的判断。字节码没有节点 `JOIN` 的段指令；这条退路让四个后端共用一份参考语义。
- **两个 `JOIN` 不是一回事**：字节码里的 `JOIN` 指令（第 3 节）是分支的尾，从各臂的结果里取一个；图模型的 `JOIN` 节点是按段依次交出的结构。上面这条退路针对的是节点。

## 3. 指令集

每条指令占 `opsize` 个 16 字节单元，`pc` 以单元计。头 16 字节：操作码、`opsize`、结果槽 `result`、两个定长操作数 `fastop[0]`、`fastop[1]`；变长指令在头之后是操作数数组，再之后是 8 字节的额外字（`BytecodeExtra`）。槽编号为正是帧里的动态槽，为负是静态区里的槽（取其相反数），0 是空。

- **定长**：`RETN`、`CAST`、`COPY`、`ACCS`（取成员）、`JUMP`。
- **变长**：`PICK`、`JOIN`、`CONSTRUCT`（构造）、`CALL`（经函数值调用）、`FUNC`（直接调用）、`TAIL`（直接尾调用）、`OPER`（调一个算子）、`SCHD`（执行一个"标记算子"，即按算子表登记的形状调用函数值参数的算子）。
- **重复的三个事件**：`LBEG`、`LTST`、`LEND`，额外字是 `ExecLoop`。`LTST` 在条件之后，停止时跳到 `LEND`；`if` 过滤用一条带 `kLoopFilter` 标志的 `LTST`，只执行过滤、被过滤的一轮跳到同一个 `LEND`；`LEND` 在体之后，还有下一轮时跳回一轮开头。把自己的序列交出为流的重复，`LBEG` 写出配方就离开整个构造，轮次由消费它的一方执行。规则只在 `src/stdlib/std/exec/include/camel/execute/loop_frame.h` 一处（[loops.cn.md](loops.cn.md)），指令只是调用它。
- **算术快捷指令**：`I`/`L`/`F`/`D`（32 位整数、64 位整数、单精度、双精度）各自的 `ADD`、`SUB`、`MUL`、`DIV`，比较 `LT`、`GT`、`EQ`、`NE`、`LE`、`GE`，整数 `IMOD`、`LMOD`，以及数组长度 `LEN`；两个操作数都是槽，结果槽收结果或 0/1。算子名到指令的对应在 `src/stdlib/std/fvm/inline_operators_registry.cpp` 一处，那里是后端里唯一写算子名的地方，编译时按算子编号查，不拿名字比较。整数除法与取余的语义（回绕、`x % -1`、零除数是故障）与算子定义一份，见 `operators/` integers。
- **`PICK`/`JOIN`** 是计划里同一个分支的头与尾。`PICK` 之后紧跟一张 `JUMP` 分派表（无 case 值时两项，有 case 值时 case 数加一项）：`PICK` 把**臂的序号**（不是条件的 0/1）写进它的结果槽，再 `pc += opsize + 序号` 落到对应的 `JUMP`；各臂末尾跳到 `JOIN`。`JOIN` 的第一个操作数是同一个选择槽，用它从各臂的结果槽里取一个写进自己的结果槽。条件为真走第 0 臂，为假走第 1 臂；`match` 按顺序比较各 case，都不中走最后一项。解释器、JIT 与 `std::prl` 必须守这一条约定，否则 `if` 会选错臂。
- **`CALL`/`FUNC`/`TAIL` 的额外字**：被调的运行时图、`[目标 pc | 调用计数]`、JIT 入口地址、被调者已编译代码的形状位、被写入的捕获变量的掩码；它们在任何构建里都占四个字，布局固定，常量偏移读取，因为递归调用是最热的路径。尾调用由计划判定：`FUNC` 在尾位置发成 `TAIL`，`CALL` 仍是 `CALL`，在头里加 `kTailCall` 标志，解释器遇到时同样替换活动而不嵌套（[tail-calls.cn.md](tail-calls.cn.md)）。
- **只有并行宿主的镜像才有的**：`FORK`、`JOINCHAIN`、`ENDCHAIN`（分叉点与链的汇合，不是上面的 `JOIN`）、`ATOMICLOCK`、`ATOMICUNLOCK`（`do atomic` 的锁）。它们追加在最后一条指令之后，编号不动；`std::fvm` 与 `std::jit` 编译时不要它们，镜像是顺序后端跑的那一份，宿主 `P = 1` 时它们只是顺序落过去（[prl.cn.md](prl.cn.md)）。

## 4. 解释循环

- 循环是 `src/stdlib/std/fvm/gotovm.cpp#callBorrowed`：每个操作码一个标号，指令的末尾直接跳向下一个操作码的标号（computed goto），避免一个大 `switch` 的单点分派。**带观察者的循环**是同一个文件以另一个名字再编译一次（`src/stdlib/std/fvm/inspectvm.cpp`，定义了"每条指令之前"与"接住故障处"两个钩子）：钩子放在正常循环里，即使不触发也让调用密集的程序慢百分之十几，所以挂着调试器时才用后一个，`call` 对每次活动选一个。
- **直接调用不嵌套在原生栈上**：`FUNC` 把返回的 `pc` 与帧压进解释器自己的 `pcStack_`/`frameStack_`，被调者在同一个循环里继续；`TAIL` 换成被调图的帧与入口，不压栈。**经函数值的调用（`CALL`）与高阶算子对每个元素的调用在嵌套的 `call` 里执行**，用原生栈。两类打开的调用一起受递归上限约束（[faults.cn.md](faults.cn.md)）。出口把故障变成错误值的被调图，调用在被调者自己的活动里作答（计划的 `crossesFaultBoundaryAt`），不做尾调用。
- **经函数值调用的缓存**：一个 `CALL` 位置记住它上一次到达的被调者的图、入口与各实参去处，之后同一个被调者就按记录走，换了被调者重新记；记录只是每次调用要做的检查的备忘，不是另一条规则。
- **安全点**：只在调用边界（`CALL`、`FUNC`、`TAIL`）、高阶算子的每个元素、循环每一轮结束处（`LEND` 经 `loopRoundSafepoint`）。调用边界上每个活着的值都在帧池的帧里，那些帧是根，所以此时可以回收。
- **故障门**：值被故障拿走的节点不执行（[exec-plan.cn.md](exec-plan.cn.md) 第 5 节）。每次进入分派——包括从被接住的故障处恢复的那一次——先问当前 `pc` 属于哪个节点（编译时记下的 `faultNodeAtPc`，局部 `pc` 到节点），再问同一个入口 `faultGateSkipsNode`；被挡住时把 `pc` 移到不属于这个节点的第一条指令，并在新的 `pc` 上继续问，因为跳过一个节点常常落在同一个故障也挡住的下一个节点上。被挡住的分支头仍执行（`PICK` 的选择器被写成可比较的值），让臂的跳转照常走；**`JOIN` 指令在读臂的结果槽之前先问它的节点是否已被标记**，被标记就跳过，不读那个从未被写过的槽也不写自己的槽。不依赖故障的节点照常执行，包括外部访问。活动的出口取规范顺序里第一个故障，按图出口的行为处理，与 `std::nvm` 同一份。
- **每个线程一个解释器**：解释器带自己的帧池与调用栈；`FastVMHostImage` 与"宿主"接口（第 7 节）让并行调度器在每个线程上有一个解释器，共用同一份只读的镜像。
- **统计**：`stats="文件"` 让解释器为每个 `pc` 计数，退出时写出每张图的字节码数、解释器执行数与 JIT 的结论；不要它时计数指针为空，循环不付代价。

## 5. 窥孔优化

`BytecodeOptimizer`（`src/stdlib/std/fvm/optimize.h`）在一张图的字节码上、链接之前扫一遍，对四种局部模式各有一条策略；策略对"触发的操作码"登记，扫到那个操作码时才问它。命中后返回要重新开始扫描的位置，因为删除与移动会让之前已经看过的指令有了新的邻居。

- **JumpToJump**：一个 `JUMP` 的目标又是 `JUMP` 时，让第一个直接指向最终目标，把中间的删掉。
- **JumpToNext**：目标就是下一条指令的 `JUMP` 删掉。
- **JumpToRetn**：目标是 `RETN` 的 `JUMP` 原地换成 `RETN`。
- **JoinCleanup**：指向某个 `JOIN` 的 `JUMP`，若它前一条是 `TAIL` 或 `RETN`，它不可达，删掉；一个 `JOIN` 既没有 `JUMP` 指向它、前一条也不会落入它，它整个不可达，删掉。

不变量：

- **`PICK` 后面的分派 `JUMP` 不是普通的 `JUMP`**：分派靠它们的位置（`PICK` 的位置加臂序号），任何删除、折叠、替换都不能动它们，每个策略先问 `isPickDispatchJump`。
- **删除与移动同步更新**所有跳转目标（`FORK`、`JOINCHAIN` 的目标也是）与 `pc` 到来源位置的表（`redirect`、`moveup`、`removeop`），运行时的故障位置、`faultNodeAtPc` 与 `--gc-check` 的 `nodeAtPc` 用的是优化之后的 `pc`。
- **指令变长**，找"前一条"必须从头扫（`findPrev`）；判断"前一条会不会落入这一条"时看穿链的标记指令。
- 优化在一张图的局部块上做，在链接之前；`RETN` 是块的边界，保证不会落入下一张图。
- 策略的作用只有"更少的指令"，不改变程序执行什么；`std::fvm` 开全部策略。

## 6. 与计划、与别的后端的接口

- 字节码是从计划降出的产物，不承载语义；改动它不改变程序执行什么、按什么关系执行。指令按计划的序排列，`std::fvm` 因此与 `std::nvm` 对语言没有规定先后的效应给出同样的先后。
- 引用计数的行不在字节码里再写一份：执行 `OPER`、`CALL`、构造等指令时，用目标槽经计划的 `refPositionOfSlot`（`camel::execute::siteOfSlot`）换成位置，调同一个入口（[exec-plan.cn.md](exec-plan.cn.md) 第 7 节）。
- 编译与运行的版本状态（入口 `pc`、长度、JIT 入口、各标志、间接调用次数、代码租约、`--gc-check` 用的 `pc` 到节点的表、故障要用的 `pc` 到节点的表）是引擎自己的，放在以计划为键的 `FastVmVersionState`（`src/stdlib/std/fvm/version_state.h`），每项持计划的弱引用，不写回计划。
- 调用函数值的算子经 `FunctionInvoker` 在正在执行的解释器上顺序调用（`src/stdlib/std/fvm/native_call.cpp`）。
- 流：解释器在 `LBEG` 需要打开一次消费时把 `openRegionOnFastVm` 登记为内核的区域打开者，消费在 `std::nvm` 的走法里执行配方的区域（[streams.cn.md](streams.cn.md)）。

## 7. 宿主：给别的调度器执行字节码

`FastVMHostImage` 把宿主选定的图（`std::prl` 选入口可达的全部图）一次编好、链接成一份镜像（要求分叉点的镜像带第 3 节的链与锁指令），由宿主的每个线程各建一个解释器去执行（`FastVMSchedPass(ctx, {}, &image.codes())`），之后镜像只读。`acquireHostedFrame`、`callHosted` 是执行一次调用的入口，`FastVmSafepointScope` 在这次调用期间把解释器的安全点交给宿主。给定的图集合必须对直接调用封闭，或者被调者在已知入口里。宿主里一个线程的故障留给宿主按自己的位置报告。`std::prl` 就是这样的宿主（[prl.cn.md](prl.cn.md)）。

## 8. `std::jit` 是同一台机器

`std::jit` 是 `std::fvm` 打开了机器码（`FastVMConfig::JitMode` 的 `OnDemand`），其余相同；机器码由字节码带入，计数、故障、尾调用与递归上限与字节码相同。构建里没有这台机器的代码生成器（只有 x86-64 有）时，`std::jit` 照 `std::fvm` 执行，并在开始时报一条警告说明原因。详见 [jit.cn.md](jit.cn.md)。

`std::fvm` 的参数（`src/stdlib/std.cml` 里声明）：`stats`（每图字节码与执行计数写到哪个文件）、`config`（开始前把本次运行取得的设置打印到标准错误）、`counts`（退出时打印运行触及执行计划的次数，只有 profile 构建有）、`clock`（`"real"` 或 `"virtual"`，同 [nvm.cn.md](nvm.cn.md)）。这些只管读数，不改变结果。字节码、链接后的字节码与 JIT 各阶段的打印，是 `std::fvm::bytecode`、`linked_bytecode`、`jit_asm`、`jit_bin`、`jit_rmir`、`jit_mir` 这组转译遍，打印后原样交回图。
