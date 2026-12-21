# 随发行的工具：调试器、语言服务器、格式化、代码生成、剖析入口

## 为什么

随 Camel 发行的是七个可执行文件（`src/tools/CMakeLists.txt`）：`camel`（命令行，见 `host-and-install.cn.md` 第 1 节）、`camel-cpp`（程序到可执行文件，同篇第 6 节）、`camel-ls`（语言服务器）、`camel-db`（调试器）、`camel-format`（格式化）、`camel-codegen`（从语法树打印回源码）、`camel-profiler`（调试构建的追踪器入口，见 `profile.cn.md` 第 6 节）。它们共同的原则是**工具不自带编译器或求值器的第二份实现**：都链接 `libcamel`，源码如何被读懂、程序如何被执行，答案永远是库的答案；工具只负责协议、会话、呈现。这使"编辑器里看到的"与"命令行得到的"是同一件事（原则 12：调试器与语言服务器是工具，不是另一种语言实现），也使编译器的改动不需要工具跟着改一遍逻辑。

## 1. 共同的构建与链接

`src/tools/libcamel_tool.cmake`：一个工具分两步编——源文件先成为一个目标库（`camel_add_tool_objects`），再由目标文件链接可执行文件（`add_executable(<name> $<TARGET_OBJECTS:...>)`）。原因是：编译只需要头文件，所以目标库不依赖 `libcamel`，导出清单的生成可以先扫它的导入；`libcamel` 在这之后才链接。运行时找 `libcamel`：Windows 用 `DELAYLOAD`，可执行文件启动时还没有把 `libcamel` 所在目录加入搜索路径，所以 `main` 的第一件事是调 `camel::initialize()`，在这之前任何触及 `libcamel` 的静态初始化都会以"找不到模块"结束进程（`pass-framework.cn.md` 第 2 节里的 `kRunPassName` 因此是常量）；Linux 与 macOS 用 RPATH，依次查 `base`、`base/libs`、`base/../libs`。`target_link_libcamel(<工具> COMPILER)` 选链接的块（`cmake/layout-blocks.cmake`）。

## 2. 调试器 `camel-db`

`src/tools/debugger/`。设计的来龙去脉在 `docs/technical/35_debugger.md` 与 `src/tools/debugger/PRODUCT_PRINCIPLES.md`，规则在原则 12.1：**源码行与图节点两种视图、两种单步；分支的臂默认并入所在函数的帧；行步进按执行顺序，没有被用到的行给出说明**。

### 2.1 进程结构

```
 编辑器 --DAP/标准输入输出--> camel-db --dap（适配器进程）
                                 |  启动并持有 worker 的输出管道
 终端/自动化 --HTTP--> camel-db（网关，含 REPL）--HTTP--+
                                                         v
                                              camel-db --run-worker（每个被调试程序一个）
                                                HTTP 线程：/api/...、/api/debug/...
                                                主线程：编译、遍、调度器
                                                          | ExecutionObserver
                                                          v
                                                      DebugCore
```

- **被调试的程序总在单独的进程里**。一个崩溃或死循环的程序只带走或阻塞 worker，适配器报告退出，`disconnect` 杀掉 worker。这也是为了不与 `libcamel` 里的回收器与剖析的单例冲突。父进程用 Job Object（Windows）与退出处理保证 worker 不会成为孤儿（`src/tools/debugger/src/spawn.cpp`、`process.cpp`、`child_process.h`）。
- **`DebugCore`**（`src/tools/debugger/src/core/debug_core.h`）是控制一个程序的唯一地方：断点、栈、单步、停止、变量、事件。它不认识 HTTP，也不认识 DAP；它是 worker 里调度器的 `ExecutionObserver`（`pass-framework.cn.md` 第 6 节）。程序只在**一个节点运行之前**（或故障发生处）停下，停下的方式是在钩子里阻塞程序线程；读程序的命令（栈、变量、图）由程序线程在停下期间自己执行，所以没有任何东西与它们并发，也没有回收能在它们之下开始。
- **worker 的 HTTP**（`server.cpp`、`worker.cpp`）：`/api/debug/<命令>`（JSON 进出）与 `/api/debug/events`（长轮询）把核心暴露出来；`/api/run`、`/api/state` 等保留给 REPL 与自动化。控制通道是本机 `127.0.0.1` 的 HTTP，进程之间不另开第二种协议；事件靠拉取。
- **DAP 适配器**（`src/tools/debugger/src/dap/adapter.cpp`）只是翻译：它启动一个 worker，把 worker 的标准输出与错误转成 `output` 事件，把 DAP 请求转成核心命令，把核心事件转成 DAP 事件，标准输出上只有协议；适配器里没有调试逻辑。会话的顺序是 `initialize`、`launch`（适配器启动 worker 并让它编译程序）、`setBreakpoints`（对编译好的程序回答）、`configurationDone`（程序开始）。会话的结束只有一条路：worker 进程退出（适配器在核心报告运行结束、`disconnect`、`terminate` 之后杀它，或它自己死去），转发剩下的输出，再发 `exited` 与 `terminated`，所以 `output` 总在 `exited` 之前；退出码是 `main` 的返回值，失败的运行为 1，被 `terminate` 结束的为 143，崩溃的 worker 为 `128 + 信号`。
- **网关与 REPL**（`src/tools/debugger/src/repl.cpp`、`repl_debug.cpp`、`state.cpp`、`command/`）：`file <路径>` 把文件变成 worker 里的一个任务；源码级的命令作为网关的 `debug` 命令转给前台任务的调试核心，回显并转发。任务按编号与目标寻址，同一个文件可以有多个任务；全局的 `/api/state` 与单任务的 `/api/task-state` 区分开；网关维护进程存活，核心维护暂停状态，失联时的查询按契约答，不把 502 漏出去。写请求经 `CommandDispatcher`（`command/dispatcher.cpp`，一张名字到 `Command` 的表加一个执行后钩子）更新状态并回显，再同步给 worker。

### 2.2 程序在哪里停

- **停点**：一个停点是栈（每一帧是一个图的一次激活、它的帧槽与即将运行的节点）、顶帧的当前节点、它的源码位置（节点 origin 的主 span，没有 origin 的节点——端口、门、`main` 的入口调用——没有位置，只显示图）与原因（断点、单步、暂停、入口、故障）。
- **行与节点是多对多**，调试器不掩盖这一点：一行多个节点时，行只在帧进入它时算一次进入，节点单步走各个节点；泛型实例或内联进多处的函数，行断点绑到所有节点上；遍之后节点的 origin 保持，所以断点按 origin 匹配实际执行的图；一行有代码而没有节点是因为没有东西用到它或被遍删掉了，那里的断点标为未验证并说明是哪一种。名字用完整名字（`模块::路径::名字`，不引起歧义时省略模块；原则 10.2），来自建图器经语义查询层的记录器（`camel/compile/semantic_recorder.h`）报告的名字，所以编译前要把记录器挂到上下文上（`src/tools/debugger/src/core/program_index.h#ProgramIndex::recorder`）。
- **两层帧**：核心为调度器里每次图的激活维护一个影子帧；呈现时默认每个**函数**的一次激活一帧，函数由子图（分支的臂）组成，臂的帧折进函数的帧，行步进与行断点视它们为一体；设置 `frames` 为 `subgraphs` 则呈现影子帧本身，节点单步与图视图始终看真实的图。一个节点算出的值是**激活**的事实，不是影子帧的事实：同一个函数的激活里，遍把子图折进调用者、或运行重新进入时，影子帧会被再推一次，但已经算出的值仍要在用户看的那一帧里可读，所以按激活自己的帧编号保存已完成的节点与"已在最后一次使用处交还"的槽位。
- **与后端的关系**：调试的程序默认不带遍，在 `std::nvm` 上跑，最接近源码。带优化遍照样支持，且是一个特性（断点按 origin 绑定，图视图显示改写后的图与每遍之后的图）；`std::macro` 在调度器开始之前求值的东西不会停在里面。`std::jit` 的机器码没有钩子，`std::prl` 同时跑多个节点而没有单一的当前节点，所以 worker 把它们**替换成 `std::fvm`** 并告诉用户（`debuggablePasses`，`src/tools/debugger/src/run.cpp`，通知经核心的 `started` 事件到适配器，在调试控制台打印）；`std::fvm` 的顺序是并行调度器可以选的一种合法顺序，所以程序还是那个程序，看不到的只是依赖交错的缺陷。
- **编译边界停点**（`core/pipeline.cpp`）：除源码单步外，还可以停在两遍之间。边界 0 是所有遍之前的初始图，后面的编号是某遍返回之后的图，重复的遍名各有各的编号；消费了图（调度遍、导出遍）或失败的遍不产生遍后图，不伪造快照。边界停点用发行构建也有的遍后快照钩子（`pass-framework.cn.md` 第 6 节），不依赖仅调试构建的钩子；图在程序线程等待之前就被序列化成版本化的 JSON，历史快照不可变，不持有没有回收根的图指针，也不重新编译源码冒充暂停时的图。
- **分配断点**依赖 `DebugBreakpoint`（`kernel-support.cn.md` 第 4 节），只在调试构建有。适配器的分配断点在最外层分配器返回、锁与共享操作的守卫都放掉之后才暂停，报告 after、空间与大小，不持有分配器的锁去等堆检查。
- **内存检查**：针对被选中会话的暂停线程；概览不构造全堆对象数组，字节页上限 4096、对象页上限 200，地址以无损的十六进制字符串；错误的区域、偏移与生命周期明确报错。继续、切换会话、到达另一个暂停位置与结束会话都使旧结果失效，迟到的响应不能恢复旧堆，不连续轮询全堆。

### 2.3 对观察者的要求

调度器对调试器的全部要求就是 `ExecutionObserver` 的几个钩子；没有调试器时节点或激活上多一次指针读，不再有别的代价（`pass-framework.cn.md` 第 6 节解释了 `std::fvm` 为什么有第二个解释循环的实例）。`std::fvm` 执行字节码而不是节点，一条指令按编译器记在它的 pc 上的 origin 与它写的槽位映射到节点，没有节点的指令（跳转）不是停点。

## 3. 语言服务器 `camel-ls`

`src/tools/lang-server/`（`main.cpp`、`protocol.{h,cpp}`、`server.{h,cpp}`、`workspace.cpp`、`reading.cpp`、`calls.cpp`）。

- **只做协议，不懂语言**：它知道的一切关于程序的东西来自 `libcamel` 里的语义层（`camel/service/semantic/model.h`，见 `diagnostics.cn.md` 第 7 节：语法索引加编译器的事实记录，`analyze()` 返回一个只含文本、范围与字符串的 `SemanticModel`，编译在返回时已经消失）。语义层不认识 LSP，作为库被调用。
- **传输**（`protocol.h`）：`Content-Length` 分帧的 JSON-RPC，在标准流上；一个独立的读线程把消息读进队列，使服务器在工作时能看见队列里等着什么——一阵连续编辑只编译一次，被取消的、等待中的请求不会被计算（`takeCancelled`）。
- **文档与模型**：服务器保存每个打开文档的文本与最近文本的语义模型。**没有增量编译**：模型是整个文本编译出来的。为了不拖慢打字，编辑只把文档标为过期；模型在某个请求需要它时、或一小段时间没有新消息时重建（然后发布诊断）。文本不能编译时，声明的类型取自最近一次能编译的模型（`lastCompiled`）。列的单位：协议按 UTF-16，编译器按码点，由 `LineIndex` 互换。
- **请求**：诊断（拉取与推送、`workspace/diagnostic/refresh`，诊断携带 `data.fixes` 修复，供代码动作引用）、悬停、定义、类型定义、引用、文档高亮、文档符号、工作区符号（未打开的工作区文件被解析并按"戳"缓存）、补全、签名帮助、重命名（先验后改，原子地、校验后提交）、语义记号、折叠与选择范围、内联提示、代码动作、调用层次（来自编译器解析的调用引用）、格式化（用 `camel-format` 的同一个格式化器），以及两个自定义方法 `camel/graph` 与 `camel/model`（取图与取模型）。**每个处理函数包在一个兜底里**：异常变成错误响应，不会是服务器的终结。
- **重命名不许猜**：编译器没说话的地方由作用域规则回答，并标为非编译器所定（`RefFacts::resolved` 为假）；重命名据此拒绝，所以模型只会说得少、不会说错。
- 调试用的入口：`camel-ls --dump-model <文件>` 打印文件的语义模型，`--time <文件>` 报建模型的耗时。

## 4. 格式化 `camel-format`

`src/tools/format/`（`fmt.h`、`fmt.cpp`、`main.cpp`）。格式化器**走具象语法树**（`camel/parse/syntax/cst.h`），每个产生式一个函数，注释从记号缓冲里放回去；因此格式化后的文本与原文有相同的 AST（词法加解析之后树的叶子恰好是全部记号，见 `parse.cn.md`）。选项：缩进（默认四个空格，`-u` 用制表符，`-t` 给宽度）、换行、引号偏好（单或双）、最大宽度（`-m`，默认 80，即声明头折行的宽度）。**声明头的折行规则**分两半：头超过宽度时，头的各子句各占一行；参数是否逐个一行由这个声明在写之前根据它将要写的头的宽度设置，别处（lambda 的参数、调用的实参）永远为假。命令行：`camel-format [-i] [-t N] [-u] [-q single|double] [-m N] <文件>`，`-i` 原地写回；读不进（语法错误）的文件报诊断、退出码非零、不写回。语言服务器的格式化请求用同一个格式化器（`src/tools/format/fmt.h`）。

## 5. 代码生成 `camel-codegen`

`src/tools/codegen/`（`main.cpp`、`source/generator.{h,cpp}`）。把 `.cml` 解析并编译一遍（`compileForLoad`，使不能解析或类型错误的程序在这里就是诊断而不是被静默打印），然后由 `ASTCodeGen::Generator` 走 AST 把程序**打印回 Camel 源码**到标准输出：每种 AST 载荷（模块、导入导出、各种声明、语句、表达式、字面量、类型）一个 `generate*Load`。工具程序用与命令行相同的入口：先检查 `CAMEL_HOME`，再 `camel::boot()`、`camel_install_compiler_provider()`，模块搜索路径从入口文件所在目录与安装布局建出，入口模块以文件命名（原则 10.2）。生成器的定义同时编进这个工具与命令行，因为库块布局（`cmake/layout-blocks.cmake` 的 `tools` 块）不再带它。

## 6. 不变式

- 工具没有第二份编译器或求值器：源码如何被读懂只由 `libcamel` 的语义层回答，程序如何执行只由调度器回答；
- 调试器的被调试程序永远在 worker 进程里，适配器与网关里没有调试逻辑，核心里没有传输；
- 程序只在一个节点运行之前停下；读停下的程序的命令都在程序线程上、程序停着时执行；
- 调试器不重排求值顺序，也不为了能停而改变程序的含义；不能被观察的后端被换成能被观察的并告诉用户；
- 迟到的响应不能恢复已失效的状态（堆检查、快照、变量引用在继续后即失效）；
- 语言服务器的每个请求要么得到编译器给的答案，要么得到标明"不是编译器所定"的答案，重命名不接受后者；
- 格式化不改变语法树。
