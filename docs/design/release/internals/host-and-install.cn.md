# 宿主与安装：命令行、入口参数、Python 与安装布局

## 为什么

内核与标准核心不知道自己被谁启动。启动它们的是宿主：命令行程序 `camel`、`camel-cpp` 这样的工具、Python 扩展、`std::cpp` 生成的程序。宿主要做的事很少而且应当一致：装好内核与 `std`、找到安装、把外部给的输入交给程序、把诊断写到该写的地方、在结束时给出退出码。把这些收在宿主一侧，内核里就没有"谁在调我"的分支。

另一条界线是环境与行为的界线：环境只说一次运行**是什么**（安装在哪、工具链在哪），行为（用哪个遍、什么参数、怎样读数）来自命令行与遍的参数。设置只有一个归宿，改变程序含义或输出的设置不进环境变量（原则 9.3）。

这页写这些在代码里的形状。命令行的语言面见 `pipeline/` 一组。

## 1. 命令行程序

`src/tools/camel-cli` 是独立程序，只把一行命令读成"程序 + 输入 + 流水线 + 进程级设置"，交给内核；它自己不定义任何遍。文件的分工：`src/tools/camel-cli/config.cpp` 命令行文法与各选项的取值（`parseArgs` 填 `ParsedOptions`）；`src/tools/camel-cli/main.cpp` 的 `runCommand` 建上下文、跑流水线；`src/tools/camel-cli/opencmlrc.cpp` 解析 `.opencmlrc`；`src/tools/camel-cli/check.cpp` 的 `check`；`src/tools/camel-cli/timeit.cpp` 的 `--timeit`；`src/tools/camel-cli/module_failures.cpp` 报告模块失败的诊断；`src/tools/camel-cli/cache_options.h` 取缓存开关，调试器（`src/tools/debugger`）共用同一份读法、同一段帮助与交给子进程的同一组词，两个入口不会各说各的。

**启动的次序**（`main`）有讲究：

1. 先查 `CAMEL_HOME`（`camelHomeProblem`）：它是唯一选定安装的环境变量，一个不指向安装的值要报成这个变量的错，而不是后面某处的"找不到模块"。
2. `camel::initialize()`：在 Windows 上可执行文件延迟装载 `libcamel`，这一步把它所在的目录加进搜索路径，必须先于任何一次对内核的调用。
3. `camel::boot()`（`src/stdlib/std/install.cpp`）：装内核与 `std`，并把编译器的提供者交给内核（`camel_install_compiler_provider`，不装编译器本身，第一次要编 Camel 模块时才装）。命令行是全量宿主，内核与 `std` 都装。
4. 把命令行转成 UTF-8（Windows 的 `wmain` 收到的是 UTF-16），然后在文法解析器看见参数之前取出几类词：`--time-phases`（含 `=<文件>` 形式，使报告覆盖启动阶段）、`--no-cache` 与 `--cache-dir <目录>`（缓存的开关必须在第一个模块装载前定下，见 [modules-and-units.cn.md](modules-and-units.cn.md)；`--cache-dir` 指的目录在这里建好并证明可写，不可用就是启动错误，不是悄悄关掉缓存）、`-I`/`--include`（解析器对可重复的取值参数会吞掉后面的程序文件名，所以一次出现一个根、按命令行次序在这里取出）。

调试构建在一个按本次递归上限定尺寸的线程上跑整条命令（`debugCommandStackBytes`：默认上限给 32 MiB 的底，调高的上限按每个未返回的调用的实测上界加编译期的预留，封顶 64 MiB），使调试构建与发布构建在语言的各项上限处同样到得了；递归上限的选项只为定栈的尺寸在解析之前读一次，解析器仍校验它并拥有这次运行用的值。Windows 的各工具链接 32 MiB 的栈（`src/tools/libcamel_tool.cmake` 的 `target_camel_stack_size`），线程默认沿用这个值，并行调度的工作线程因此同样拿到。

**子命令只能是第一个词**：`check`、`inspect`、`about`、`zen`、`explain` 等不带运行的设置；写在选项之后的子命令词给一句说明，不退成一次运行。其余的词按位置读：第一个是程序文件，之后是流水线，遍名之后的 `key=value` 是遍的参数。

**流水线怎样确定**（`opencmlrc::resolvePassListWithRc`）：从入口文件所在目录向上找最近的 `.opencmlrc`，只有两个键：`passes.default`（命令行没写遍时的默认流水线）与 `passes.run`（`std::run` 的目标）。文件有错（读不了、不是 JSON、未知键、类型不对）带路径与行列报到标准错误，运行在任何东西执行前被拒绝。命令行写了遍，流水线就是写的那些，没有前缀、后缀与兜底；跑完图还不空，交给 `std::run`。所有遍名与参数在任何遍运行之前查完（`requireKnownPasses`）：`<模块>::<遍>` 不认识时先像 `import` 那样导入该模块（模块装载时登记它的遍），仍找不到才报 `UnrecognizedGraphPass`。驱动不插入步骤，遍的运行由内核的遍驱动 `applyPassesDetailed`（`src/kernel/execute/pass.cpp`）完成，每个遍交出的图都过提交检查。

**诊断一律写到标准错误**，标准输出只放程序自己写的。`--diag-format json` 时诊断收进缓冲、最后作为一个数组输出；错误数受 `--max-errors` 限制（编译期的容器收满 N 个错误后放弃，运行期的故障是第一个就结束）。程序文件以模块名（文件名）作为诊断里模块的名字，`module X` 声明仍可覆盖。

**进程级选项**只留进程级的事：日志与读数、诊断格式与上限、内存、执行的资源上限（`--max-recursion-depth`、`--max-macro-depth` 等）、设备与线程（`--devices`、`--threads`）、模块搜索与缓存（`-I`、`--stdlib`、`--no-cache`）。`--devices` 在运行之前就读，错的值直接拒绝。

## 2. 环境变量

仍读环境的只有说明"运行是什么"的几处：

- `CAMEL_HOME`：安装根。含 `bin`、`libs`、`stdlib` 等；值不是存在的目录时报它自己的错。
- `CAMEL_PACKAGES`：追加的模块根，与 `-I` 同类，排在它们之后；Windows 用 `;` 分隔。
- `CAMEL_STD_LIB`：标准库的位置，`--stdlib` 同义地覆盖它。
- `CAMEL_TILES_NVRTC`：CUDA 工具链所在，是宿主的配置，不是程序的行为。
- 平台自己的名字：`PATH` 与库搜索路径、`NO_COLOR`、`VIRTUAL_ENV`/`CONDA_PREFIX`（找 Python）、编译器 `CXX`。

模块根的次序（`buildModuleSearchPaths`，`src/kernel/include/camel/utils/install_layout.h`）：`-I` 的根按命令行次序，`CAMEL_PACKAGES`，标准库，可执行文件旁与安装根下的 `stdlib`；一个模块自己的目录在这些之前，由 `Context` 在解析导入时放到最前。入口文件的目录不是任何别的模块的根。

**"读环境"有一份账**：`test/tools/check-env-switches.mjs` 扫 `src` 下的每一处环境读取，按"文件:函数"登记（不按变量名，改名的辅助函数也不能悄悄放进新的读取点），账外的 `CAMEL_*` 读取算违例，账上的一行随它的读取点一起删。账只许往"只剩 `CAMEL_TILES_NVRTC`"收缩。生成的程序（`std::cpp` 的产物）没有命令行这一层，也不读改变输出的环境变量：诊断只有一种格式，计时由命令行或生成选项给出。同一条规则的反面：一个改变行为的设置若从环境搬到命令行，依赖它的测试要跟着换，不会变红的是那些根本不运行程序的用例，要单独核对它们是否还被覆盖。

遍的设置是遍的参数：遍名之后的 `key=value`，按声明的类型读（`string` 取字面、不要引号；`bool`、`int`、`float` 取常量表达式），声明在 `src/stdlib/std.cml`（核心的遍）或模块里，读取与绑定在内核的 `src/kernel/include/camel/execute/pass/detail/pass_spec.h` 与 `src/kernel/include/camel/execute/pass/detail/pass_declarations.h`。两个词写成一个参数（`"--coll leaf=0"`）与分成两个参数是两回事，测试驱动按后者写。

## 3. 入口参数与程序的结果

`main` 可以带普通参数与 `with` 参数。建图器给入口图 `__root__` 与 `main` 同样的形参：每个 `with` 参数一个 `PORT`，再每个普通参数一个，名字、类型与 `var` 标记照声明，并接到对 `main` 的调用上。**谁提供值不在编译期决定**，入口图是程序输入的函数，各消费者自己说开放的参数意味着什么：重写遍把它当未知值；转储遍（`std::gir` 等）画成名字相同的 `PORT`；调度遍报 `EntryArgumentMissing`；`onnx::export_model` 把它声明成模型的输入。入口函数的来源单独登记（`DebugMap::registerEntryOrigin`），因为遍会换掉入口图；关于入口函数的诊断经 `entryFunctionOrigin` 定位。

**绑定**（`src/kernel/include/camel/execute/entry_args.h`）：`bindEntryArguments(ctx, root, arguments)` 是对入口图的部分应用。对每个 `name=text` 找到形参，按声明的类型读值，在一个草稿会话里把值物化为静态常量、把端口的用处改接到它、删去端口、重建函数类型，并重新推断节点类型（从文件读来的张量有确切的形状，而声明可以留空一维）。驱动在第一个遍之前调它（选项 `--arg`）。读值的规则：

- 标量按字面，用语言的整词文法（`src/kernel/include/camel/utils/number_text.h`）在声明的宽度读：`i32` 是 int32 一路到底，声明装不下的值被拒绝而不是读宽了再截；不是数字报 `InvalidNumberText`，装不下报 `ConversionOutOfRange`，原因里写声明类型与范围；复数是两个这样的数，按各部分的宽度读，不带虚部的数当实部。拒绝的句子属于诊断本身，`std::cpp` 生成的程序说的一字不差。
- 结构体与元组是一个目录，每个叶子一个文件，按叶子的点路径命名（与 `nn.save_params` 写的布局相同）。
- 模块自定义的类型由模块登记的读取器读（`registerEntryArgumentLoader(类型码, 读取器)`）：内核不认识张量，`tensor` 模块登记读 `.npy` 并按声明类型核对的读取器。

读取期间值在内核的计数里被持有（见 [values-and-memory.cn.md](values-and-memory.cn.md)），绑定的对象在进程的生命期内持有；`boundEntryArguments()` 列出它们与对应的形参，转译遍用来给产出命名（例如 ONNX 的命名初始值）。

**检查在驱动，不在每个调度器**：遍驱动在调度遍运行之前查 `unboundEntryParameters(图)`，有未绑定的形参就在 `main` 处报 `EntryArgumentMissing` 并点名它们；所以对每个调度遍都成立。

**`main` 的返回值**从命令行的输出出去（`-o`/`--output <文件>`，默认标准输出），它是一个普通函数的值，不是程序的结果（原则 9.8）：声明了返回类型就是要求写出它。没声明或 `void`：标准输出什么也不写，写文件时报 `EntryResultNotWritten`；其余类型在标准输出是它的 `println` 形式，写文件是读取器读的那种布局（模块自定义的类型由 `registerEntryResultSaver` 登记写法，`tensor` 写 `.npy`），写出去的值可以再作参数读回。数就是数：`int` 的 `main` 返回 `0` 打印 `0`，退出码只由 `process::exit` 给出。

## 4. Python 绑定

`src/bindings/python/module.cpp` 是 `import camel` 背后的扩展模块 `_camel`，用 Python 的稳定 ABI（`Py_LIMITED_API`，一个 `abi3` 构建服务 3.10 与以后的各版本）。它是 `libcamel` 的一个宿主，与命令行同级。

**一次调用的路径**：`Session` 对象持有进程里唯一的 `Context`（`ensureHost`：设库搜索路径、`camel::boot()`、按 `CAMEL_HOME`、`CAMEL_PACKAGES` 与调用者给的目录建模块根）。`Session.call(库, 函数, 参数)` 经 `Definitions::libraryFunction(模块, 函数)` 取到函数的图（建一次，只认非泛型的 `export func`），把 Python 对象转成槽，经 `std::nvm` 的 `callGraph` 执行，把结果转回 Python。这是运行时已有的"原生调用方运行一个用 Camel 写的函数"的那扇门，绑定不另开第二条运行图的路。一个 Python 进程里一个上下文，编译过的库留在里面，所以同一个模块只编一次。这个上下文由模块 `_camel` 持有，不是 C++ 的静态对象：编译图的登记表也是进程的静态对象，静态对象的析构次序不由我们定，所以模块释放时（`moduleFree` 调 `releaseHost`）在解释器与运行时的静态对象都还活着的时候放掉上下文。

**数组**：有 `__dlpack__` 的参数（NumPy、PyTorch、CuPy、JAX）以 DLPack 胶囊交过来，`fromDLPack` 把生产者的内存收成外部数据块，不复制，最后一个读它的 Camel 数组消失时生产者的释放函数才运行；返回的数组经 `toDLPack`，保留数据块并交出地址，胶囊销毁时减一。要求是连续、单通道、宿主内存的数值数组，不满足的原样报给 Python；返回的 NumPy 数组因 DLPack 没有可写的表达而是只读的。标量按被调函数的形参转换，数组要求元素类型与形参一致，不做隐式逐元素转换。

**诊断与故障映射成异常**，三个类型都是 `camel` 上的类：`CamelError` 是基类，`DiagnosticError` 是编译期（加载、查找、参数转换）的问题，`FaultError` 是运行期的错误值或故障。每个异常带 `name`、`code`（诊断目录里的码，绑定自己产生的问题没有码，留空）、`message`、`suggestion`、`file`、`line`、`column`、`stage`，以及按命令行同样渲染的原文。位置由编译器给出，不由绑定拼；`FaultError` 的位置来自错误值本身的位置字段，位置字段是算子名而非位置时行列为 0，不编造。文本一字不改。

**打包**：`scripts/collect-out.js` 按构建在生成期写下的清单（`build/camel-python-outputs-<配置>.txt`）把 `_camel*` 收进 `out/<tag>/python/`，不去扫目录，因为目标的构建目录跟着源码目录走，扫目录会取到另一个同名目录；`scripts/pypi-rollup.js` 把 `out/<tag>/` 折进 `packaging/pypi/camel-lang` 的包并建 wheel，`scripts/wheel_retag.py` 改 wheel 的平台标签。包里 `packaging/pypi/camel-lang/src/camel/_native.py` 找扩展模块、预载 `libcamel`，带着完整安装时把 `CAMEL_HOME` 指到包内的 `camel/.cmlenv/`，所以 `pip install` 之后不设任何环境变量。构建时没有 Python 开发文件就整体跳过扩展。

## 5. 嵌入的 CPython 解释器

模块 `python` 与 `pyplot` 在 C++ 里嵌入 CPython。`import` 不执行代码（原则 10.1），所以解释器在第一次真正用到它的算子里初始化，不在导入时：每个用到解释器的算子的第一行调 `ensurePythonInterpreter(ctx)` 或 `ensurePyplotInterpreter()`，它们转到共享入口 `camel::pyembed::ensureInitialized()`（`src/stdlib/python/embed.h`）。入口先看 `Py_IsInitialized()`，已初始化什么都不做，所以"谁先创建"不决定解释器的设置；否则依次：环境守卫、把 libpython 提升为全局符号（扩展模块要它）、虚拟环境的 `PYTHONHOME`、`py::initialize_interpreter()`、输出行缓冲与退出时冲刷、site-packages 与额外路径、`PyEval_SaveThread()` 交还 GIL。

守卫放在内核里（`camel::utils::runOnce`，`src/kernel/include/camel/utils/once.h`，`std::call_once`），键是 `camel.embedded-python`：各个 `.cmo` 是 `RTLD_LOCAL`，各有自己的静态变量，放在模块里守不住进程级的一次。动作抛异常时标志不置位，下一次使用可以重试。第一个使用者可能在并行调度的工作线程上，它在 GIL 下完成创建。初始化的失败在首次使用时变成 `RuntimeError` 的运行期诊断，位置指向调用，消息说明是在首次使用时初始化失败。仍在导入期发生的只有选择加载哪个二进制：激活的虚拟环境版本没有对应的 `libpy_bridge<tag>` 时 `.cmo` 本身加载不了，报 `ModuleNotFound` 说明缺哪个桥。模块的 `load()` 只剩登记执行器工厂与实现事实。

## 6. 安装布局与 C++ 运行时

### 6.1 一份安装里有什么

安装由 `scripts/collect-out.js` 从构建树收到 `out/<标签>/`（发布构建是 `out/latest`，工作树有版本标签时再镜像一份到 `out/<版本标签>`）。装好的目录是整个运行环境，`CAMEL_HOME` 指的就是它；`src/kernel/include/camel/utils/install_layout.h` 的 `resolveInstallRoot` 从 `CAMEL_HOME`、其次从已装载的 `libcamel` 所在位置、再其次从可执行文件所在的 `bin` 找到根，三处都不成立就报错，不退到当前目录：从哪个目录启动不该改变用的是哪一份安装。

- `bin/`：可执行文件。`camel`、`camel-cpp` 等工具，以及由模块自己构建、由测试计划直接启动的检查程序（构建在生成期写下清单，这里按清单复制，不按目录名猜）。`bin/camel` 就是二进制本身，前面没有启动器。
- `libs/`：核心库、Python 桥与运行时库。核心库有两种形态，由构建选项 `CAMEL_COMPONENT_SHARED` 选：全量宿主形态是一个 `libcamel`，装着内核、`std`、编译器三块；组件形态是 `camel-kernel`、`camel-std`、`camel-compiler` 三个共享库，另有宿主侧静态链接的 `camel-boot`（`cmake/components.cmake`，块表 `cmake/components.json`）。三块的静态库两种形态都建，装在同一处，给封闭的与开放的 `std::cpp` 程序链接（链接什么见总览第 6 节）；每个模块的静态库、模块的链接闭包表 `camel-module-links.txt` 与静态程序要的 fmt 档案同在。Python 桥按平台命名（`libpy_bridge<标签>.so` 或 `py_bridge<标签>.dll`），装载器按这个名字在 `libs/` 里找（`src/kernel/core/module/dynamic.cpp` 的 `bridgeFileNameForTag`）。
- `stdlib/`：标准库，在模块搜索路径上。声明 `.cml` 平铺在根（`stdlib/tensor.cml`），C++ 模块算出的那一半声明并进 `stdlib/signatures/`，带点号前缀的规则集目录 `stdlib/rulesets/` 保持原名；每个模块的 `.cmo` 与声明同放一处。装进来的 `.cmo` 恰是这次构建产出的那一批，按构建登记的清单复制，目录里多出来的旧 `.cmo` 一律删掉并警告：搜索路径上留一个已退役的模块，那个名字就一直能解析。
- `include/`：公开头，来自 `src/stdlib/std/cpp/include`、`src/stdlib/std/include`、`src/kernel/include`、`src/kernel/builtin/include`（目录划分见 `docs/design/architecture/layout-map.cn.md`）。`std::cpp` 生成的程序只靠它编译。
- `python/`：Python 扩展 `_camel*`，放在 `libs/` 的邻居位置，使 `$ORIGIN/../libs` 在安装与 wheel 两种布局里都找得到 `libcamel`。没有 Python 开发文件的构建不产它，不是警告。
- `lib/`：ONNX 运行时（`libonnxruntime.so.1`、`onnxruntime.dll`）。`onnx::run` 按这个名字在 `$CAMEL_HOME/lib` 里装载（`src/stdlib/onnx/ort_library.h`）；取自 `npm run fetch-ort` 下载的固定版本，其次取解释器自带的 `onnxruntime` 的库。找不到是警告，安装的其余部分完整。
- `build-info.json`：构建的戳（修订号、是否有未提交的改动、源码指纹、构建选项；`scripts/build-info.js`），由构建自己写，不由运行器写，所以任何一份装好的安装都带着它，没写完的安装没有它。模块缓存的编译器指纹读它（[modules-and-units.cn.md](modules-and-units.cn.md) 第 5 节）。
- 标准库各单位的模块缓存（`stdlib/` 下各源文件旁的 `__cmc__/`）：安装的最后一步用刚装好的编译器把标准库与前奏的每个单位编一遍，放进安装；安装常放在只读的位置，运行时写不进，不备好就每次从源码编。缓存的键里编译器的构建指纹读安装里的 `build-info.json`，与这份安装一致，所以第一次运行就命中。

**写安装不与读它的运行相撞**：构建主机上有只读安装、不重编的运行在读 `out/<标签>`，写一份正被读的安装会让一次读数同时见到两份二进制。读的一方对安装目录持共享锁（`internal/tools/host-slots.sh` 的 `install-lock`），`collect` 开始写之前先对同一个锁文件取排他锁，等读者结束；锁的描述符由发起构建的那一方打开、经 `CAMEL_INSTALL_LOCK_FD` 交给构建，锁此后留在发起方，它在安装写完后把它改成自己这次读的共享锁，安装在构建写完与这次运行读它之间没有一刻是未加锁的。没有发起方的构建（人手跑 `npm run build`）直接写。

**安装里不留构建机的路径**：CMake 给每个链接 `libcamel` 的目标写进 RUNPATH 的构建树目录与包缓存目录是构建机的东西，随复制进了安装，会让一份安装载入另一次构建的库，或在那个构建槽被清掉之后载不起来。写完后 `scripts/strip_build_rpath.py` 就地把所有绝对条目删去，只留 `$ORIGIN` 相对的，再 `--check` 一遍：还有绝对条目就删掉这份半成品并以失败结束，不盖戳、不镜像、不留存。构建树本身不动，仍可运行。Windows 没有 RUNPATH，macOS 的 wheel 由 `delocate` 清理。

### 6.2 找得到库：相对 rpath 与随装的 libstdc++

Linux 上可执行文件链接的 `libcamel.so` 又链接 `libstdc++.so.6`，工具链的版本可能比旧发行版带的新，装载器会拒绝启动。安装对此做两件事，并不依赖调用方导出任何变量：

- **相对 rpath**：核心库带 `$ORIGIN:$ORIGIN/../libs`（`cmake/components.cmake`），每个工具带 `$ORIGIN:$ORIGIN/libs:$ORIGIN/../libs`（`src/tools/libcamel_tool.cmake` 的 `target_link_libcamel_runtime`），每个 `.cmo` 带 `$ORIGIN:$ORIGIN/../libs`（`cmake/camel_module.cmake`），所以不是我们的工具的使用方（Python 绑定、直接装载该库的程序）也从安装内部解析依赖。Windows 上工具对 `libcamel.dll` 延迟装载，由 `camel::initialize()` 先把它所在的目录加进搜索路径。
- **随安装带一份工具链的 `libstdc++.so.6`**：`scripts/collect-out.js` 的 `collectCxxRuntimeLibrary` 把编译器驱动报告的那份（`--print-file-name=libstdc++.so.6`，解析到真实路径）拷进 `libs/`。链接时解析到发行版目录的（`/lib`、`/usr/lib` 及其子目录，`SYSTEM_LIBRARY_DIRS`）不拷，因为运行安装的机器就是回答链接的那台机器。构建输出说明是哪一种。Windows 与 macOS 不受影响。

"运行时太旧"的那句提示不可能来自程序里：版本要求是 ELF 的 `.gnu.version_r`，由动态装载器在映射对象时检查，早于 `main`，进程在 `main` 之前就结束了。唯一在进程出现之前运行的是写安装的那一步，所以检查放在 `scripts/collect-out.js` 写完二进制与库之后：用安装的装载器（二进制的 `PT_INTERP`）跑 `ld.so --list bin/camel`，报告里有 `GLIBCXX_* not found` 就打印两行（缺什么、有什么、放进哪里）并以 1 退出（`scripts/cxx-runtime-guard.mjs` 的 `cxxRuntimeVerdict`）；别的装载器抱怨不归它管。前面不放启动器：启动器每次启动要多开几个进程，代价是几毫秒到十几毫秒，而一次运行只有几十毫秒。安装之后被拷到运行时太旧的机器上，得到装载器自己的 `GLIBCXX_x.y.z not found`。

代价是 `libs/` 多一份工具链的库（约 24 MB），wheel 压缩前同样多。检查本身由 `test/plans/feat/tools/install_runtime.plan.toml` 覆盖。

### 6.3 camel-cpp

`camel-cpp`（`src/tools/camel-cpp/main.cpp`）把程序转成可执行文件：它跑 `camel <文件> [遍] std::cpp` 拿到 C++，写在可执行文件旁，用 `$CXX`（否则 `c++`、`clang++`）与安装的头编译；链接什么见总览第 6 节。

## 7. 构建主机上的安装留存与构建前腾地方

多条车道共用一台构建主机，每次构建都写几个 GiB，装好的安装又被留存下来供之后的读数复用，所以磁盘是共享资源，要在构建开始之前就有地方，不是编译了几分钟才发现不够。这件事不在语言里，在主机的工具里：`internal/tools/host-slots.sh` 管槽位与留存的安装，`internal/tools/camel-remote.ps1` 在每次构建前调用它。

- **留存的安装**：一次构建的安装按（树的键，标签）留一份（`retain`），同一个键的新安装替换旧的；发布前晋级构建的安装另按它的修订号留，留最新的两份（`retain-promotion`），因为晋级的读数是后面各车道对照的基线，之后同一棵树的构建不该把它的安装拿走。
- **按时间清理**：构建开始时先 `retained-clean 7`，删去七天没有重建的留存安装；有读数持共享锁的不删，不等锁，宁可留着。晋级的安装不按时间清，它们的规则是"留两份"。
- **腾地方**：随后 `make-room <路径> <KiB>`：路径所在文件系统的空闲空间够了就返回；不够就从留存最早的安装起逐个删，直到够；有读数持锁的跳过，晋级的安装跳过，写到一半的（`.new.<进程号>`）跳过；每删一个重新量一次。全部可删的都删了仍不够就返回失败。要求的空闲量由 `CAMEL_BUILD_FREE_GIB` 给，默认 10 GiB；失败时 `internal/tools/camel-remote.ps1` 打印磁盘的 `df` 一行并说明这次构建可能因空间不足失败，仍继续构建，由构建自己的结果说话。
- **量空闲空间**只有一个入口（`avail_kib`，`df -Pk`），自检用 `CAMEL_AVAIL_KIB_COMMAND` 顶替它来模拟一块能填满、能腾空的盘。自检（`host-slots.sh self-test`）覆盖两件事：先删最旧的、跳过被持有的与晋级的；腾尽后仍不够时如实报告。自检只数它自己装的四份安装，不数同一槽目录里别的检查留下的。
