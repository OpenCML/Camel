# 遍的框架：种类、登记、解析、参数与钩子

## 为什么

整个运行过程是由用户写出的遍序列组成的多阶段图重写（原则 9.1、9.2）；遍的名字、文档、参数是标准库里的一条 `native func … from 'uri'` 声明，不是 C++ 里再写一份（原则 9.3）。这就要求有一块代码专管"一个名字怎样变成一个能对程序施加的遍"：名字怎样找到声明与实现，写在命令行上的 `key=value` 怎样按声明的类型读成参数，三类遍各自需要什么接口，C++ 写的遍与 Camel 写的遍怎样被同一个驱动施加，以及驱动与外部工具（调试器、命令行）之间的几个钩子。这一块不改图（改图归提交，见 `commit.cn.md`），也不执行程序（执行归各后端），它只回答"施加哪个遍、带什么参数、结果是什么"。

## 1. 遍的种类与接口

`src/kernel/include/camel/execute/pass/` 下：

- **`GraphIRPass`**（`base.h`）：所有遍的基类。唯一的纯虚函数是 `apply(program, os)`：拿到上一遍留下的程序，返回给下一遍的程序——没改就返回拿到的，消费了程序（执行了、导出了）返回 `nullptr`。**编译在遍之前完成**，所以流水线里流动的只有运行时程序（`camel/runtime/program.h`），遍里没有源码层的东西。
- 三类遍对应原则 9.1 的三类：`RuntimeGraphRewritePass`（`opt.h`，重写遍）、`GraphTranslatePass`（`trans.h`，转译遍，做完打印或导出并把原图交下去）、`GraphSchedulePass`（`sched.h`，调度遍，执行程序的效应，返回剩下的子图或空图）。`RuntimeGraphTranslatePass`、`RuntimeGraphSchedulePass` 是它们在运行时程序上的特化；后者带遍参数 `clock` 读出的钟模式（见 `clock-and-waits.cn.md`）。三类是概念上的分类，驱动不替任何遍补插步骤。
- **调度遍的两个额外问题**：`applyFrom(program, entry, os)` 从指定入口而不是程序自己的入口执行（Camel 程序把函数值交给一个遍时，从那个函数值执行；在入口处再跑一遍 `main` 就错了），默认转给 `apply`；`executesTheProgram()` 说这个遍是否真的执行程序，答"否"的唯一一个是 `NopPass`（`std::nop`，丢掉图、什么也不做，让流水线在此结束而不运行）。这个判据有两个读者，都是关于入口程序的：不执行的遍不给入口实参（驱动），以它结尾的遍表不要求入口模块定义 `main`（`passListEndsWithoutExecuting`）。`NopPass::kName`、`kUri` 把名字与 URI 写在一处，两个读者读同一处。
- **失败的两种形式**：遍可以抛异常（转成"遍的内部错误"并带遍名），也可以用 `failWithErrorValue(error, cause)` 以**错误值**结束——遍是 `(f: F) => F!`（原则 9.1），它的失败是错误值，不是诊断。设了错误值的遍返回 `nullptr`，驱动在同一安全点窗口读出（`hasErrorValue`），流水线在这一遍停，错误值按"没人处理的错误值"报告（标准错误加非零退出码），`cause` 作为 `caused by:` 一并打印。调用方设了错误值后必须检查并交给驱动或转成诊断；`applyRegisteredPass` 与 `applyPassesDetailed` 是两个保证它不丢的读者。编译期就能判定的失败仍是诊断，只有遍在运行中才发现的才走错误值。
- **几个能力声明**：`acceptsWritings()`（遍能否接受带多种写法的程序，不接受则驱动在遍前抽出一种写法，见 `rewrite.cn.md`）；`rewritesThroughTheGraphModuleOnly()`（遍只经 `graph` 模块写图，所以"不新增访问、不丢顺序"对它是定理，两项提交检查是否仍问由构建决定：发行构建读定理，调试与测试构建照问，`camelPassCommitChecksEnabled`、`setCamelPassCommitChecksEnabled`）；`parameterGraphIds()`（遍经自己的参数得到的图——`with` 参数里函数值的程序、声明这个遍的模块——边界检查把它们算作"给定"，所以遍把参数里的函数值放进它改写的程序时不会因库图被拒）。

## 2. 遍的登记：算子的一条记录

遍是标准库里的函数，所以它在算子表里有一条记录；C++ 贡献的只有实现，登记在实现它的源文件里写一行：

```
CAMEL_PASS_KERNEL(statsKernel, "std:stats", camel::execute::makePass<GraphStatsPass>());
```

- **登记的键是算子 URI**（`std:opt`），不是流水线写的名字（`std::opt`）。声明里的 `#op('module:name')` 是名字与 URI 相遇的唯一地方；没有 `#op` 的声明用自己的 `模块:函数名`（`operatorUriOf`，`src/kernel/execute/pass.cpp`）；URI 里只有第一个冒号是模块分隔符，所以 `std::cxx::cse` 对应 URI `std:cxx::cse`。反向的写法是 `passDisplayName`。
- **一个算子一个内核**：同一 URI 的第二次登记被忽略，不是替换（`registerModulePass`、`registerPassKernel`）。登记只在库加载时作为静态对象发生，不在 `import` 时执行代码。构建步骤把各个 `CAMEL_PASS_KERNEL` 收成一张表，每个装载器一张：`camel::boot()` 走内核的表（`src/kernel/execute/pass_kernels.kernel.generated.cpp`），标准核心的 `load()` 走 `src/stdlib/std/` 下的（`pass_kernels.std_module.generated.cpp`），各模块各有自己的（`pass_kernels.rewrite.generated.cpp` 之类）。表恰是它所在的库的内核。
- **存放在执行器层**：C++ 写的遍是原生算子，它唯一的实现在协议的执行器那张表里。内核只声明"向谁问内核"（`PassKernelLookup`、`PassKernelRegistry`），由执行器层在初始化时装进去（`setPassKernelRegistry`、`setPassKernelLookup`，`src/kernel/execute/executor.cpp#installExecutorLayer`），依赖方向是执行器到内核，不是反过来；在装上之前到达的登记先留着，装上时一并交过去。问内核时登记还没装上是接线错误，报出来而不是给默认。
- **`PassDescriptor`**（`params.h`）：`make`（造遍）、`params`（只有没有 `.cml` 声明的遍才用：测试用遍、Camel 写的遍，规定数量由检查脚本守）、`readsTags`（遍读标签事实，标签的 `read_by` 可以点名它，没有读者的标签会得到 `TagHasNoReader` 警告）、`checkParams`（声明的类型放行但遍自己拒绝的值，如 `settle_runs=0`）。`checkParams` 的类型是命名的 `PassParamCheck`，不是内联的 `std::function`——它旁边是一个 `bool`，一个函数在那个位置会被当成 `bool`，读成 `readsTags` 的值。
- 内置的 `std::run`（`kRunPassName`）是"运行这个程序"这一步，指向的调度遍由 `.opencmlrc` 的 `passes.run` 决定，默认 `std::fvm`（`kRunPassDefaultTarget`）；前端读到配置后在检查遍表之前调 `setRunPassTarget`。`std::run` 的目标必须是调度遍，否则整次运行在任何东西执行之前被拒，诊断点名 `passes.run`（`requireKnownPasses`）。这两个名字是常量不是查找：工具可能在静态初始化阶段读到它们，而那时 `camel::initialize()` 还没把 `libcamel` 的目录加进搜索路径（Windows 上可执行文件延迟加载 `libcamel`）。

## 3. 名字的解析

`resolvePass(spec, ctx)`（`src/kernel/execute/pass.cpp`）把流水线的一个词变成"遍的描述符加已读好的参数"，顺序是：

1. **读词**：`parsePassSpec` 把 `name key=value ...` 读成名字与一串写出的参数。读文本需要语法分析器，那是解析层的事，而流水线不依赖解析层：`PassSourceReader`（`pass_declarations.h`）是接口，`src/parse/src/pass_declarations.cpp` 实现并在程序加载时装入。语法问题（括号形式、裸词、不是常量的值）、重复、未知名字、类型不符、缺值、越界都是 `ParamProblem`，带列与长度，报告时高亮那个词。
2. **找声明**：从 `ctx` 的模块搜索路径读 `<模块>.cml`（`std` 是核心）里的 `native func … from 'uri'` 声明，得到参数表、默认值与适用条件（`PassDeclaration`、`passDeclarationApplies`，条件按"程序的根函数"求值，证明不了成立的拒绝并说为什么）。声明文件是普通模块，读不了是对它的诊断（`DeclarationProblem`，不抛异常：一个经 `-I` 找到、当作遍模块的 `.cml` 若在这里抛异常，编译器会在任何命令能报告之前终止）。找不到声明时流水线**不**退回到没有声明的内核：内核不能在别处编造的默认值上运行，报告点名模块与找过的所有文件（`moduleDeclarationCandidates`）。
3. **找实现**：`operatorUriOf` 得到 URI，遍与原生算子同一种声明、不查算子表区分：按声明的类型认出它是遍（形如 `(f: F) => F!`），再问内核表（不认识的 URI 不被登记进表：问"这个名字是不是遍"不能把它变成遍）。核心遍 `std::x` 有内核没声明与有声明没内核是两个不同的失败，各有各的句子。
4. **绑参数**：按声明的类型读值——`bool`、`int`、`float` 取同类型的常量，`string` 取词里写的文字（shell 已经去掉了用户输入的引号），`int[]` 取数组常量，`T?` 另可取 `null`，`Rule[]` 在命令行上只能是空数组；函数类型的参数（`cost: (n: Node) => float`）取 `<模块>::<函数>` 命名的函数值，由流水线在读调用时解析，不是函数的名字在那个词的位置报错，遍用 `getFunction` 读回的是函数值本身；函数参数没有默认值，每次调用都得写。没写的参数用声明里一次算出的默认值。得到的 `PassArgs`（`params.h`）里每个参数都有值，向没声明的名字或用错类型取值是遍自己的缺陷，抛 `std::logic_error`。最后问 `checkParams`，拒绝落在写那个值的词上。
5. **模块的遍**：`<模块>::<遍>` 的名字会先导入那个模块（像 `import` 一样），所以命令行上点名一个模块的遍，程序不必导入它；找不到模块则名字未知，报告里列出可用的遍。
6. **造遍**：`constructPass` 调 `make`；构造时抛异常的转成遍的内部错误，带遍名。

整张遍表在任何东西运行之前整体检查（`requireKnownPasses`），第一个未知名字的报告列出可用的遍并以阶段 `pass:<名字>` 标明；模块的遍在编译之后才存在，所以这个检查在编译之后调。`firstConsumingPass` 找出第一个调度遍的位置，排在它之后的遍永远不会运行，`passesNeverRunWarning` 为它们给 `PassesNeverRun` 警告。

## 4. 施加一串遍

- `applyPassesDetailed(program, passes, ctx, os)`：依次解析并施加，结果是 `PassApplyResult{program, status, errorValue, errorCause}`，`status` 是 `Transformed`（程序留给下一遍）、`Consumed`（调度完成，图被消费）、`Failed`（`ctx->rtmDiags()` 里有原因）、`Errored`（遍以错误值结束，流水线停在这里）。`failed()` 对后两者都为真，所以只问"表是否走完"的调用者照样会停。错误值由调用者用 `reportPassErrorValue`（`src/kernel/include/camel/execute/entry_args.h`）报告一次，不能再报，后面的遍包括退路表也不再运行。遍前遍后的检查与提交见 `commit.cn.md` 第 5 节。
- `applyRegisteredPass(program, spec, ctx, os, caller, entry)`：一个遍在内部施加另一个遍（`std::opt` 把规则库的 `rules::simplify` 当作代数阶段）。与流水线共用同一套解析与阶段处理，只是不做流水线自己的记账。内层遍以错误值结束时交给 `caller`，由它以同一个值结束：错误只由驱动报告一次，不随内层遍丢掉。`PassRunResult` 带 `changed`（内容是否真的变了）与 `executedTheProgram`（调度遍成功执行后不留程序，此时 `program == nullptr` 不是失败）。
- `checkPassBoundary(ctx, spec, before, after)`：持有前后两个程序的调用者问一次边界检查；`std::opt` 的各轮不经 `applyRegisteredPass`，走它。

## 5. Camel 写的遍

遍是 `(f: F) => F!` 的函数，所以用 Camel 写的遍就是模块里这个形状的函数；流水线写成 `<模块>::<函数>`，和 C++ 的遍一样（`src/kernel/execute/camel_pass.cpp`、`camel_pass.h`、`camel_pass_applier.cpp`）。

- 模块被当作一个**以该函数为入口的程序**（工具程序）编译，上下文持有它：根图里是模块顶层的值（在函数运行前算好，与程序在 `main` 之前算顶层值一样），并调用该函数，函数的捕获是函数值带来的闭包；被处理的程序是这次运行的实参。工具程序跑在 `std::nvm` 上。
- 参数是函数自己的 `with` 列表（`camel_pass_tools.h` 的 `CamelParam`，`passParamsOf`）：流水线能放进 `with` 实参的只有 `bool`、`int`、`float`、`string` 与函数；`int[]` 与可空类型属于 `.cml` 声明（那里类型与默认值写在一起），`with` 参数在源码里没有默认值，所以流水线必须为每个都写一个值。
- **应用只有一处**（`makeCamelPassApplier`，`camel_pass_applier.cpp`）：解析到 Camel 函数的词在这里施加，把根函数值作为实参、参数绑成 `with` 实参，得到返回值作为新程序；返回错误值则走第 1 节的错误值路径。
- Camel 遍的内核登记是运行时才决定的（`registerPassKernel` 的公开函数形式，而不是装载时的静态对象），因为用哪个模块的哪个函数要等到解析流水线才知道。Camel 遍只经 `graph` 模块改图，所以 `rewritesThroughTheGraphModuleOnly()` 恒答"是"。

## 6. 驱动的钩子

- **遍后快照**（`pass/snapshot.h`，`setPassSnapshotHandler`）：每个成功返回了图的遍之后同步调一次处理函数，在所有构建里都编译，所以调试器在发行构建里也能取到每遍之后的图。没装处理函数时的代价是每遍一次原子读；消费了图或失败的遍不触发；图指针只在调用期间有效（回收器可能搬走），处理函数必须立即序列化，不得保留。
- **遍的警告**（`pass/warnings.h`，`raisePassWarning`、`setPassWarningHandler`）：遍遇到值得告诉用户却没理由停的事（一个只会出故障的常量表达式被 fold 留给运行），在这里报告；警告与运行时的错误通道分开，驱动在引发它的遍之后一次性交给处理函数；同一个警告在同一位置在一条流水线里只发一次（遍会重访节点，副本继承 origin）。没装处理函数的工具不打印。
- **询问内核计时**（`pipelineAsksKernelTiming`、`registerKernelTimingProbe`）：见 `profile.cn.md` 第 3 节。
- **执行观察者**（`src/kernel/include/camel/execute/observer.h`，`ExecutionObserver`）：一个进程一个，由调试器装上，其余时候为空。`std::nvm` 与 `std::fvm` 调用它，编译成机器码的程序与并行调度器不调（调试器把 `std::jit`、`std::prl` 换成 `std::fvm` 运行并告诉用户）。钩子可以阻塞（程序就是这样被停下的）也可以抛异常结束运行，不得执行 Camel 代码。钩子：激活的进入与离开、节点或指令之前（`beforeNode`、`beforeInstruction`，带融合组与分支头的信息，分支头只表示"这一步还没写出分支的值"）、尾调用、槽位被交还（`slotReturned`，记下值在哪个节点最后被用到）、故障（`faultRaised`，带是否被 `try` 隔离）、遍开始（`passStarting`）。**没有观察者时的代价**：`std::nvm` 每个节点一次指针读，`std::fvm` 每个嵌套激活一次指针读，循环内每条指令不付代价；有观察者时 `std::fvm` 的激活跑在同一份循环源码编出的第二个实例上（`src/stdlib/std/fvm/inspectvm.cpp`，带钩子的点），正常的循环里没有钩子。这样做是量出来的：把钩子放进每次分发都要测的分支里，即使从不进入，也让编译器把程序计数器留在栈上而不在寄存器里，调用密集的程序慢 13% 至 19%。`GlobalConfig::IsInspectionMode`（`src/kernel/include/camel/core/global_config.h`）是同一个意图在别处的开关：调试器编译程序前把它置位，解释循环（`src/stdlib/std/fvm/gotovm.cpp`、`inspectvm.cpp`）、机器码的蹦床（`src/stdlib/std/fvm/jit/runtime/trampoline.cpp`）与并行调度器的交接（`src/stdlib/std/prl/handoff.cpp`）据此保留可观察的位置。
- **限额与入口实参**：递归上限在 `src/kernel/include/camel/execute/limits.h`（规则见 `faults.cn.md`）；入口实参的绑定与程序结果的报告在 `src/kernel/include/camel/execute/entry_args.h`（见 `host-and-install.cn.md` 第 3 节）；`do atomic` 的锁在 `src/kernel/include/camel/execute/atomic_locks.h`（见 `prl.cn.md` 第 9 节）。这三处不属于遍的框架，只列在这里，让找"执行层放了什么"的人知道去哪里。

## 7. 不变式

- 遍的名字、文档、参数只有标准库声明一个来源；C++ 只贡献实现，并按算子 URI 登记；
- 一个 URI 一个内核，第二次登记被忽略；
- 解析在任何遍运行之前完成，未知的名字、不合法的参数不会让半条流水线跑起来；
- 遍的失败只有两种形式：抛异常（转成带遍名的内部错误）与错误值；错误值报告一次、之后的遍不运行；
- 编译在遍之前结束，遍之间流动的只有运行时程序；
- 内核不依赖解析层与执行器层的实现，它们的接口在内核里声明，实现在装载时装入；
- 驱动不为任何遍补插步骤，遍的前提只能是图的性质，不是"某个遍先跑过"。
