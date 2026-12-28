# 宿主与工具：命令行、Python、安装、工具进程、剖析与原生模块

这一篇回答：谁启动内核与标准库、边界在哪；随发行的工具怎样只靠内核的公开接口工作；剖析读数从哪里来；标准库里的 C++ 模块怎样接线。读者是改命令行、绑定、安装脚本、工具、剖析埋点或原生模块的人。

## 1. 职责

内核与标准核心不知道自己被谁启动。启动者是宿主：`camel`、`camel-cpp`、Python 扩展、`std::cpp` 生成的程序。宿主装好内核与 `std`、找到安装、把外部输入交给程序、把诊断写到该写的地方、给出退出码；内核里没有"谁在调我"的分支。环境只说一次运行是什么，行为来自命令行与遍的参数，改变程序含义或输出的设置不进环境变量（原则 10.3）。工具不带编译器或求值器的第二份实现（原则 15.1、15.2）。原生模块里，签名在 `.cml`，C++ 只提供内核、只有 C++ 知道的事实、模块自带的类型，每项信息一个来源。

## 2. 边界与接口

- 命令行：`src/tools/camel-cli/main.cpp#runCommand`、`src/tools/camel-cli/config.cpp#parseArgs`、`src/tools/camel-cli/opencmlrc.cpp#resolvePassListWithRc`。
- 内核的宿主接口：`src/stdlib/std/install.cpp`（`camel::boot`）、`src/kernel/include/camel/utils/install_layout.h`（`resolveInstallRoot`、`buildModuleSearchPaths`、`camelHomeProblem`）、`src/kernel/include/camel/execute/entry_args.h`（`bindEntryArguments`、`unboundEntryParameters`、`registerEntryArgumentLoader`、`registerEntryResultSaver`）、`src/kernel/include/camel/execute/pass/base.h`（`applyPassesDetailed`、`requireKnownPasses`）。
- Python：`src/bindings/python/module.cpp`；嵌入解释器 `src/stdlib/python/embed.h#ensureInitialized`。
- 工具读内核只经两份只读接口：`src/kernel/include/camel/execute/observer.h#ExecutionObserver` 与 `src/compile/include/camel/service/semantic/model.h#SemanticModel`。
- 剖析：`src/kernel/include/camel/profile/profile.h` 等；遍 `std::profile` 在 `src/stdlib/std/profile/profile.cpp`。
- 原生模块：`src/stdlib/<模块>/module.cpp` 与 `CAMEL_EXECUTOR_FACTORY`；通用形状见 [operators.cn.md](operators.cn.md)。

宿主依赖内核，反之不成立。构建主机上安装的留存、腾地方、读写互斥属于构建机工具，不属于语言实现；安装本身必须与它们无关。

## 3. 命令行与环境

启动次序必须成立：先查 `CAMEL_HOME`（不指向安装的值报成它自己的错）；`camel::initialize()`（Windows 延迟装载 `libcamel`，先于任何对内核的调用）；`camel::boot()`；在文法解析器之前取出必须早定的词（`--time-phases`、`--no-cache`、`--cache-dir`、`--cache-root-only`、`-I`；缓存开关须在第一个模块装载前定下，见 [modules-units.cn.md](modules-units.cn.md)，`--cache-dir` 不可用是启动错误而不是悄悄关缓存，`--cache-root-only` 没有 `--cache-dir` 也是启动错误）。子命令只能是第一个词；其后第一个是程序文件，再其后是流水线，遍名之后的 `key=value` 是遍的参数，按声明类型读。

流水线：命令行写了遍就是写的那些；否则取最近 `.opencmlrc` 的 `passes.default`；跑完图不空交给 `std::run`（目标是 `passes.run`）。`.opencmlrc` 只有这两个键，有错在任何东西执行前被拒绝。所有遍名与参数在任何遍运行之前查完，`<模块>::<遍>` 不认识时先像 `import` 那样导入该模块，仍无才报 `UnrecognizedGraphPass`。驱动不插入步骤，每个遍交出的图都过提交检查。诊断一律写标准错误，标准输出只放程序自己写的。

仍读环境的只有说明运行是什么的几处：`CAMEL_HOME`（安装根）、`CAMEL_PACKAGES`（追加的模块根，排在 `-I` 之后）、`CAMEL_STD_LIB`（与 `--stdlib` 同义）、`CAMEL_TILES_NVRTC`（CUDA 工具链所在），以及平台自己的名字。模块根次序：`-I`、`CAMEL_PACKAGES`、标准库、安装下的 `stdlib`；一个模块自己的目录在这些之前。读环境有一份账：`test/tools/check-env-switches.mjs` 扫 `src` 下每处 `getenv`，账外的 `CAMEL_*` 读取算违例。`std::cpp` 生成的程序不读改变输出的环境变量。

程序停下之后的收尾也在这里，次序固定（`runCommand` 里的 `ReleaseExternalResources`，不论运行是返回、出故障还是中途退出）：先核对计数并终结还活着的值，再做完已释放而未终结的生命周期，然后读外部资源的读数（`--gc-check foreign` 打印它），最后 `disposeAllForeignResources`。核对在前，因为终结一个值会改变别的值的计数；全部都在上下文与模块卸下之前，因为释放代码在模块里。这是宿主的责任，内核不替它做：嵌入接口与 `camel-db` 不会自动得到这一步。

## 4. 入口参数与程序的结果

入口图 `__root__` 与 `main` 有同样的形参。谁提供值不在编译期定：入口图是程序输入的函数，各消费者自己说开放参数的意义（重写遍当未知值，转储遍画成 `PORT`，调度遍报 `EntryArgumentMissing`，`onnx::export_model` 声明成模型输入）。入口函数的来源单独登记（`DebugMap::registerEntryOrigin`），因为遍会换掉入口图。

`bindEntryArguments` 是对入口图的部分应用：按声明类型读值，物化为常量、改接端口的用处、删端口、重建函数类型并重新推断类型；驱动在第一个遍之前调它（`--arg`）。标量按语言的整词文法在声明宽度读，装不下就拒绝，措辞属于诊断本身，`std::cpp` 生成的程序说的一字不差；结构体与元组是一个目录，每叶一个文件；模块自定类型由模块登记的读取器读（`tensor` 读 `.npy`）。未绑定检查在驱动、在调度遍之前，对每个调度遍成立。

`main` 的返回值经 `-o` 输出，是普通函数的值而不是程序的结果（原则 10.6）：声明了返回类型即要求写出；没声明或 `void` 时写文件报 `EntryResultNotWritten`；写出的值可再作参数读回；退出码只由 `process::exit` 给出。

## 5. Python 与嵌入的解释器

绑定 `_camel` 用稳定 ABI，与命令行同级。`Session` 持有进程里唯一的 `Context`，由模块 `_camel` 持有而非 C++ 静态对象，模块释放时在解释器与运行时静态对象都还活着时放掉。`Session.call` 经 `Definitions::libraryFunction` 取非泛型 `export func` 的图，经 `std::nvm` 的 `callGraph` 执行，是运行时已有的"原生调用方运行 Camel 函数"的那扇门，不另开路。数组以 DLPack 零拷贝交换，要求连续、单通道、宿主内存。诊断与故障映射成 `CamelError`/`DiagnosticError`/`FaultError`，位置由编译器给，绑定不拼，文本一字不改。`pip install` 之后不设环境变量：包内 `_native.py` 预载 `libcamel` 并把 `CAMEL_HOME` 指到包内。

**Python 回调**：把 Python callable 传给函数类型的形参，它就成为一个目标是原生入口的函数值，程序里与别的函数值没有区别。闭包里装一个外部资源，持有 callable 与形参声明的签名；值没有了，由释放回调取 GIL 放掉引用。调用点不开激活，入口把实参转成 Python 对象、把返回值转回来；处在尾位置也按普通调用走，因为没有可以替换的帧。只有 `std::nvm` 有这条路，绑定正是经它执行。两边转不过去的签名在传参处以 `ArgumentNotConvertible` 拒绝，不等到调用中途：带 `with`、`var`、rest、`constas` 形参的，泛型的，以及参数或结果类型过不了边界的。callable 抛出异常，成为调用处的运行期故障，写明 Python 的错误，异常本身不穿过 Camel。

嵌入的 CPython（模块 `python`、`pyplot`）：`import` 不执行代码（原则 14.1），解释器在第一个用到它的算子里初始化。入口先看 `Py_IsInitialized()`，已初始化就什么都不做；进程级的一次由内核里的 `src/kernel/include/camel/utils/once.h#runOnce` 守（各 `.cmo` 是 `RTLD_LOCAL`，守在模块里守不住进程级），抛异常时可重试。初始化失败在首次使用处成为运行期诊断；仍在导入期的只有选择哪个二进制：缺对应的 `libpy_bridge<标签>` 时报 `ModuleNotFound`。

## 6. 安装布局与 C++ 运行时

安装由 `scripts/collect-out.js` 收到 `out/<标签>/`，就是整个运行环境。`resolveInstallRoot` 依次从 `CAMEL_HOME`、已装载的 `libcamel` 位置、可执行文件的 `bin` 找根，都不成立就报错，不退到当前目录。

- `bin/`：可执行文件，`bin/camel` 是二进制本身，前面没有启动器。
- `libs/`：核心库（全量宿主形态一个 `libcamel`，或组件形态 `camel-kernel`、`camel-std`、`camel-compiler` 加静态的 `camel-boot`，由 `CAMEL_COMPONENT_SHARED` 选）、三块的静态库（供 `std::cpp` 程序链接，链接什么见 [overview.cn.md](overview.cn.md)）、Python 桥（`src/kernel/core/module/dynamic.cpp#bridgeFileNameForTag`）。
- `stdlib/`：在模块搜索路径上；装进来的 `.cmo` 恰是这次构建产出的那批，多出的旧 `.cmo` 删去并警告。
- `include/`：公开头，`std::cpp` 生成的程序只靠它编译。
- `build-info.json`：由构建写下的戳，模块缓存的编译器指纹读它。
- 标准库各单位的模块缓存：安装的最后一步用刚装好的编译器编好放进安装，第一次运行即命中。

安装自足：不含构建机路径（`scripts/strip_build_rpath.py --check` 失败则删掉半成品、不盖戳）；核心库、工具、`.cmo` 带 `$ORIGIN` 相对 rpath，不依赖调用方导出变量；需要时随装工具链的 `libstdc++.so.6`，"运行时太旧"只能在写安装时检查（`scripts/cxx-runtime-guard.mjs#cxxRuntimeVerdict`，由 `test/plans/repo/tools/install_runtime.plan.toml` 守）。`camel-cpp`（`src/tools/camel-cpp/main.cpp`）跑 `std::cpp` 取 C++ 再用 `$CXX` 与安装的头编译。

**随装的 `libstdc++`**：`scripts/collect-out.js` 问链接时用的编译器它的 `libstdc++.so.6` 在哪，拷进 `libs/`。若那是发行版自己的系统目录（`SYSTEM_LIBRARY_DIRS`），就不拷，并在构建输出里说明：运行它的机器就是给出这个库的机器。

"运行时太旧"没法由程序自己说。版本要求写在 ELF 里，加载器在 `main` 之前就查，查不过进程直接结束。所以在写安装时问一次：用二进制自己的加载器跑 `ld.so --list bin/camel`，它映射的正是启动时会映射的东西。报告里有缺失的 `GLIBCXX` 版本，就打印两句话并以非零码退出，一句说需要哪个版本、找到的库最高到哪，一句说把够新的库放到哪里。加载器的其他抱怨不归它管。`bin/camel` 前面不设启动器去查，那会让每次启动都多出几个进程。代价是：把装好的目录拷到运行时更旧的机器、或丢了 `libs/`，看到的只有加载器自己的报错。

## 7. 随发行的工具

七个可执行文件：`camel`、`camel-cpp`、`camel-ls`、`camel-db`、`camel-format`、`camel-codegen`、`camel-profiler`（`src/tools/CMakeLists.txt`）。每个工具的 `main` 第一件事调 `camel::initialize()`，之前不得触及 `libcamel` 的静态初始化。

**调试器 `camel-db`**（`src/tools/debugger/`，原则 15.1）：被调试的程序总在单独的 worker 进程里；`DebugCore`（`src/tools/debugger/src/core/debug_core.h`）是控制一个程序的唯一地方，是 worker 里调度器的 `ExecutionObserver`，不认识 HTTP 与 DAP；DAP 适配器与网关只翻译与转发，里面没有调试逻辑，核心里没有传输。要点：程序只在一个节点运行之前（或故障处）停下；行与节点是多对多，断点按节点 origin 绑定，没有节点的行标为未验证并说明原因；呈现时默认一个函数的一次激活一帧，分支的臂折进函数帧，已算出的值按激活保存。不能被观察的后端（`std::jit` 机器码没有钩子，`std::prl` 无单一当前节点）由 `src/tools/debugger/src/run.cpp#debuggablePasses` 换成 `std::fvm` 并告诉用户；`std::fvm` 的顺序是并行调度器可选的一种合法顺序。编译边界停点停在两遍之间，用发行构建也有的遍后快照钩子，历史快照不可变。

**对观察者的要求**：调度器对观察者的全部要求就是 `ExecutionObserver` 的几个钩子（节点开始、结束、故障、效应），没有观察者时多一次指针读，别无代价；`std::fvm` 的指令按编译器记在 pc 上的 origin 与它写的槽位映射到节点，没有节点的指令不是停点（见 [fvm-jit.cn.md](fvm-jit.cn.md)）。观察者不重排求值顺序，不为了能停而改变程序含义。

**给工具读的图 `std::jgir`**（`src/stdlib/std/gir/json/gir.cpp`）：别的程序要读图，读这份 JSON，不解析 DOT 的文字。文档的 `format` 是 `camel.gir`，`version` 是格式版本；读者遇到不认识的版本必须拒绝，不猜。

- **版本 3，缺省**，给编辑器一类要展示图的工具：`root` 与 `graphs`，每张图有端口、出口、引用的图、节点、边与区域。节点带种类、显示文字、输出类型、源码位置、标签，以及它对资源的访问 `accesses`。显示文字只供人看，要知道调用指向哪张图读 `callee`，不从文字里拆。同步边与顺序边只排先后、不占输入位。`LOOP` 节点自己不写 `accesses`，循环碰了什么看它区域里的节点。
- **版本 2，`canonical=true`**，给比较用：没有名字、源码位置与显示文字（见 [检验](../design/testing/checking.cn.md) 第 9 节）。它与版本 3 的必有字段不同，所以是另一个版本而不是一个选项。
- `egraph=true` 写的是 `egraph-serialize` 的格式，不加自己的字段。

文档里的编号只在这一份里有效，重编一次就可能变；要跨次对应，用源码位置。

**语言服务器 `camel-ls`**（`src/tools/lang-server/`）：只做协议，关于程序的一切来自语义层 `analyze()` 返回的 `SemanticModel`（只含文本、范围与字符串，编译在返回时已结束；见 [frontend.cn.md](frontend.cn.md)）。编辑只把文档标为过期，模型在请求需要或空闲时整个重建；文本不能编译时声明类型取自最近一次能编译的模型。编译器没说话的地方由作用域规则回答并标为非编译器所定（`RefFacts::resolved` 为假），重命名据此拒绝，模型只会说得少、不会说错。格式化请求用 `camel-format` 的同一个格式化器。

**格式化与代码生成**：`camel-format`（`src/tools/format/fmt.h`）走具象语法树，格式化后的 AST 不变，语法错误的文件不写回；`camel-codegen`（`src/tools/codegen/source/generator.h`）经 `compileForLoad` 编一遍后把 AST 打印回 Camel 源码，启动与命令行一致。

## 8. 运行剖析

剖析是一个进程级会话：各处埋点只调会话的函数，会话自己判断是否记录、汇总与打印；遍 `std::profile` 是开关与参数，不是读数的来源。构建开关（`kProfile`，`CAMEL_PROFILE_BUILD`）与运行开关是两件事：只在剖析构建里要的计数写成 `if constexpr (kProfile)`，使每种配置都编译两侧；打印什么只由遍的参数决定。逐线程计数每线程一份、不用原子操作，最后相加。

会话记：算子（每个一行，调用数与耗时；调度器经 `profiledOperator` 换成计时垫片，会话关时原样返回）、分配（记在同一线程上最内层算子调用，一次分配只进一行）、步（三个后端与宏求值器的循环收尾共用 `src/stdlib/std/exec/include/camel/execute/loop_frame.h#loopEnd` 调 `loopRound`，每轮算子最多的循环是步循环，由数据选出）、融合组（组行与成员互不重叠，见 `fusion_group.h`）、设备（启动、搬运、同步、设备编译）、阶段（`phase_timer.h`）、存储复用与数组拷贝。`opstats` 等独立读数各有自己的开关；`opstats` 须在第一个模块解析之前确定，经 `registerKernelTimingProbe` 的读者按遍的声明读参数。`reportText` 停止记录，`reportJson` 不停；"留在主机的逐元素循环"提示（`HostLoopHint`）只读算子表事实与图。

不变式：会话关时埋点代价是一次调用加一次标志读取；一次算子执行只数一次；一次分配只记在一个算子行；运行结束的文字报告由命令行驱动只写一次；读数开关都是遍的参数或命令行选项。

调试构建另有逐事件的追踪器（`src/kernel/profile/advanced/`、`core/`、`tracers/`，导出 Chrome trace 与 Perfetto），`TRACE_*` 宏在 `NDEBUG` 下展开为空；入口是 `--profile`、内建模块 `profiler`（`src/kernel/builtin/operators/profiler.cpp`）与 `camel-profiler`（`src/tools/profiler/main.cpp`），Release 里入口在、追踪器不在，`camel-profiler` 说明并以非零码退出。追踪器与会话互不依赖。

## 9. 标准库里的 C++ 模块

**接线**：`module.cpp` 给出 `BuiltinModule` 子类与 `CAMEL_EXECUTOR_FACTORY`，`load()` 声明纯度与资源，类型由 `registerNativeType` 登记；`registrations.gen.*` 由构建生成，不手写；`signatures/*.cml` 只放签名由实参算出的算子，不参与编译。一个协议一个执行器，重复登记在所有构建里被拒（`dup_probe` 为触发它而存在）。事实只在 C++ 登记，由前端与声明逐词对照。

**`state`**（`src/stdlib/state/module.cpp`）：引用是盒子加句柄，存储是内核的 `RefBox`，按句柄计数回收；引用的状态里不放引用，编译器在声明与写入处逐层拒绝。资源契约写在算子契约里：`ref` 造新资源（`ResultAlias::Fresh`），`get` 读、不声明 `pure`，`set` 与原子操作写；一个值一个资源，同一引用上的操作按书写次序。

**`ckpt`**（`src/stdlib/ckpt/`，原则 14.6）：编码解码（`src/stdlib/ckpt/src/checkpoint.cpp`）与文件系统发布（`src/stdlib/ckpt/src/checkpoint_io.cpp`）分两层，发布层只接收原生持有的字节快照，不碰 Camel 堆；树与叶子由 `core::type::tree` 统一回答；载入先验后建，失败带路径、不发布半棵树；发布时读者始终只看到完整的旧版或新版，跨卷拒绝、不退化为复制，同一目标同时两次保存其中一次明确失败。

**`nn`**（`src/stdlib/nn/`）：优化器作用在参数树上，更新是函数式的，`OptimizerState` 是不透明值；优化器答的就是它拿到的树，内存计划据此把调用当作更新（`optimizerReusingUris`，原则 3.5）；Adam 偏置修正由 C++ 优化器与 tiles 代码生成共用同一份逐步不融合的步骤（`src/stdlib/nn/adam_correction_steps.h#CAMEL_ADAM_CORRECTION`，见 [transforms-tiles.cn.md](transforms-tiles.cn.md)），主机与设备逐位一致。

**其余**：`random` 的带键随机是键的纯函数，由 Philox 同一份头文件产出，各调度器与 `std::cpp` 逐位一致；全局流是对资源 `rng` 的写，保持书写次序。`sim` 是实参的纯内核，可并发。`fs`、`io`、`process`、`env` 的算子碰外部环境资源，有效应，只有从 `sync` 可达才运行。`json`、`re`、`hash`、`str`、`math`、`bytes` 是纯内核；`json::decode` 的坏文本得到错误值而非故障（原则 14.5）。
## 10. 不变式

1. 工具没有第二份编译器或求值器；调试器与语言服务器只经 `ExecutionObserver` 与 `SemanticModel`。
2. 启动次序固定，在 `camel::initialize()` 之前不触及内核。
3. 环境变量只说运行是什么；改变含义或输出的设置是遍的参数或命令行选项（守卫：`test/tools/check-env-switches.mjs`）。
4. 入口图是程序输入的函数，未绑定检查在驱动；`main` 的返回值不是退出码。
5. 一个 Python 进程一个上下文；嵌入解释器的初始化是进程级的一次。
6. 安装自足，不含构建机路径，不依赖调用方的环境。
7. 被调试程序总在 worker 进程；程序只在一个节点运行之前停下；迟到的响应不能恢复已失效的状态；不能被观察的后端被换掉并告知用户。
8. 语言服务器的答案要么出自编译器，要么标明非编译器所定；格式化不改变语法树。
9. 剖析关闭时代价最小，一次执行只数一次，一次分配只记一行。
10. 一个协议一个执行器；每个算子的签名一个来源；带键随机、检查点、优化器的数值结果与调度器、平台、并行度无关；检查点发布对读者原子。

## 11. 与相邻组件

- 总览与链接：[overview.cn.md](overview.cn.md)；遍驱动与提交检查：[graph-store.cn.md](graph-store.cn.md)、[passes-rewrite.cn.md](passes-rewrite.cn.md)。
- 算子与资源契约：[operators.cn.md](operators.cn.md)；后端钩子：[nvm.cn.md](nvm.cn.md)、[fvm-jit.cn.md](fvm-jit.cn.md)、[prl.cn.md](prl.cn.md)。
- 值与内存：[values-memory.cn.md](values-memory.cn.md)；模块缓存：[modules-units.cn.md](modules-units.cn.md)；前端与语义层：[frontend.cn.md](frontend.cn.md)；tiles 与求导：[transforms-tiles.cn.md](transforms-tiles.cn.md)。
- 规则出处：[原则](../design-principles.cn.md)（10.3、10.6、14.1、14.6、15.1、15.2）。
