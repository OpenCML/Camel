# CC 论文设计主张对照实现（摘要、引言、第 3–5 节）

范围与方法：只读审计；work-tree（`C:\Users\f1370\Desktop\code\OpenCML\decision-tools\work-tree`，下文路径均相对它）里没有已构建的 camel 二进制，所以全部结论来自读代码、读设计文档和读测试用例，没有运行任何程序。凡标 OK 的，只表示代码路径与测试存在且行为与句子一致，没有亲眼见到运行结果。
状态：OK / PARTIAL / MISSING / WRONG。已知项（负责人已裁定或在分支上）标"已知"，不展开。

## A. 摘要与引言

| # | 论文句子（缩写） | 状态 | 证据 | 缺口 / 说明 |
|---|---|---|---|---|
| A1 | 编译器只建图，之后每一步（含执行）都是遍 | OK | `docs/design-principles.cn.md` 第 1 节、9.1；`AGENTS.md` "Pass Execution Model"；`src/kernel/execute/pass.cpp:3040-3140` | 编译期求值按调用图 SCC 自下而上的那句，已知（要删） |
| A2 | 遍是"函数值到函数值"的普通函数；运行中的程序能读写自己的函数图 | OK | `src/stdlib/opt.cml:304`（`cse`）、`:506`、`:706`；`test/cases/opt/camel_optimize/stages.cml` | |
| A3 | 执行也是遍：执行图的一部分或全部，返回残余图，空图时结束 | PARTIAL | 调度遍一律返回 `nullptr`：`src/stdlib/std/nvm/nodevm.cpp:984-996`、`:960-981`；`src/stdlib/std/prl/handoff.cpp`；原则 9.1 第 656 行写"返回部分求值后剩下的子图或空图" | 接口（`PassApplyStatus::Consumed`、"跑完还没变空就交给 `std::run`"）在，但树里没有任何执行遍真的只跑一部分、把剩下的返回。唯一产生残余图的是 `std::macro`。论文 §4.3 "returns the part that it did not run" 目前只有 macro 一个实例 |
| A4 | `std::macro` 求值输入已知的部分，调用、分支、循环输入未知就留在图里 | PARTIAL | `src/stdlib/std/macro/eval.cpp:551-566`（`tryExecuteDirectFunc` 要求 `isMacro` 且全部输入静态）、`:590-611`、`scan.cpp:27-44`；原则 8 | 粒度是"一次 `#macro` 调用，输入全静态才整体求值，否则整次调用原样留下"。非 macro 的调用、分支、循环 macro 不碰（那是 `std::opt` 的事）；macro 体内不会"部分求值后留下未知分支"。§4.1 "Calls, branches and loops whose inputs remain unknown stay" 说宽了；引言的"evaluates `#macro` calls whose inputs are statically known"是准确的。副作用在 macro 时发生，OK（原则 8） |
| A5 | 运行时校验每个遍返回的图（"before the program can call it"） | OK | `src/kernel/runtime/draft_session.cpp:2096-2111`（封印校验）、`:2250-2300`（`commitViolation`）；`src/kernel/execute/pass.cpp:3074-3081` | 结构类检查每次提交都做；效应包含与冲突有序按档做（见 B8） |
| A6 | 遍用 Lang 写 | PARTIAL | Lang 写的：`src/stdlib/opt.cml`（`opt::inline/fold/cse/algebra/dce/saturate/optimize`）、规则集 `src/stdlib/rulesets/*.cml`。C++ 写的：`std::opt`（`src/stdlib/std.cml:344-360`、`:216`）、`std::cxx::*`、`std::macro`、全部调度遍、`jit::compile`、`tiles::compile`、`transforms`（jvp/split/transpose/vmap，`src/stdlib/transforms/*.cpp`）、autodiff 引擎 | 方向与原则一致（C++ 版留作对照，`std.cml:347-355`），但"Passes are written in Lang"对默认路径不成立：默认优化器、macro、求导骨架都是 C++。应写成"遍可以用 Lang 写，库里已有 X、Y、Z" |
| A7 | 后端：顺序、并行、翻译给其他编译器/运行时 | OK | `src/stdlib/std/nvm`、`fvm`、`prl`（Taskflow，`prl/taskflow.cpp`）、`cpp`（`cpp/cpp_export.cpp:55` 原样返回程序）、`onnx` | cpp 经 g++ 已知（要改 clang）；`docs/cpp_export_build.md:17` 已写 clang++ |

## B. 第 3 节 从源码到图

| # | 句子 | 状态 | 证据 | 缺口 / 说明 |
|---|---|---|---|---|
| B1 | 编译器只建图、不优化，只求值决定"建什么图"的东西 | OK（有小注） | `src/compile/src/gir/builder_call.cpp:2035-2060`（常量实参折叠只服务 `with` 常量位置）、`builder_when.cpp` | 前端另有 `foldConstantCall`、类型折叠器（`builder_call.cpp:2795`）。都服务于"决定图的形状/类型"，与句子相容。SCC 一句已知 |
| B2 | 每个构造有稳定的图像（FUNC/CALL/BIND/BRCH/LOOP/EACH） | OK | `src/kernel/include/camel/runtime/node_kind.h:36-60`；`graph.h:418-451`（EACH 的 join）；`test/cases/consistency/comprehension/each_forms.cml` | `BIND` 现为"reserved"、`BRCH` 的形态：已知（分支在途） |
| B3 | 库函数带原生核只显示为一个节点，Lang 体需要时可展开 | OK | `src/stdlib/transforms/jvp.cpp:560-591`（`implByKernel`：`#impl` 体按核 URI 登记，变换需要时展开） | |
| B4 | 控制流保持结构化，不经 CFG | OK | `src/kernel/runtime/draft_regions.cpp`、`docs/design/graph-store/README.cn.md` 3.3；`graph.cpp:719-800` 区域校验 | |
| B5 | 闭包共享图、泛型实例各自一张图；入口函数值代表整个程序，没有程序层表示 | PARTIAL | 代码里有 `Program` 对象（`src/kernel/runtime/program.cpp`、`Context::reserveProgram`）：函数值 = 图 + "它解析所在的 Program"（`draft_session.cpp:1894-1925`） | "没有程序对象"已知在途（"no-semantic-program-object"）。当前实现里 Program 是版本簿记，不影响语义，但与"没有单独的程序级表示"字面不符 |
| B6 | 错误值 `T!`、`!!`、`->`、后缀 `!`、`attempt`；故障沿数据与同步边传播，独立计算继续；`attempt` 把故障变回错误值 | OK | 原则 3.9：`docs/design-principles.cn.md:245-262`、`:255`（后缀 `!`）、`:262-272`（`attempt`）；`test/cases/consistency/attempt/*.cml` | 无异常展开机制，OK |
| B7 | tag 自身没有含义，只标记声明/区域供遍读取 | OK | 原则 5.x、`src/kernel/core/tags.cpp`；`jit.cml`、`tiles.cml` 的 tag 读取 | |
| B8 | 值语义：`var` 是对名字的重绑定，SSA；可变形参 copy-in/out；唯一持有者时原地复用 | OK | `src/kernel/runtime/storage_reuse.cpp`；`test/cases/compile/var_writeback/two_var_ports.cml`；原则 3.5 | |
| B9 | 资源：`uses var r` 记写；编译器从函数体推断资源并进入类型；`pure` 承诺不写、可读；`panic` 声明无体原生算子可能故障；有体函数是否可能故障不在类型里 | OK | 原则 3.3 `:164-166`、`:269-272`；`test/cases/effects/err_pure_*.cml`、`err_uses_live.cml`、`err_promise_note.cml` | |
| B10 | "设备是执行选择，不是语言的资源" | PARTIAL | `src/stdlib/tiles.cml:33-36`：`export resource driver`，`compile` 的类型带 `uses var driver`（`:61`）；"设备与驱动是一个资源" | 放置本身（`#gpu`、`Device<T>`）不是资源，但 tiles 库把 CUDA 驱动声明成了资源并进入类型。论文句子应改为"放置不是资源；设备驱动由库声明为资源" |
| B11 | 三种边：数据/顺序/同步；"节点运行当且仅当从区域结果沿数据与同步边可达" | OK | 原则 3.1 `:120-128`；`docs/design/effects/edges.cn.md` | "三种边"改造已知在途 |
| B12 | 冲突访问按书写顺序加顺序边；调用算一次访问；`Ref` 原子读改写算一次访问 | OK | 原则 3.3；`src/kernel/runtime/resources.cpp:2380-2420` | |

## C. 第 4 节 图原生编译模型

| # | 句子 | 状态 | 证据 | 缺口 / 说明 |
|---|---|---|---|---|
| C1 | 命令行和运行中程序是同一遍的两个调用者；`passes::optimize` 由 inline/cse/algebra 组成，可在程序里用也可在命令行写在 `std::run` 前 | OK | `test/plans/feat/opt/figure1_pipeline.plan.toml`（命令行 `opt::inline opt::cse opt::algebra`，要求出现常数 7；`test/cases/opt/cxx_isolation/paper_figure1.cml` 打印 21）；`test/cases/opt/camel_optimize/stages.cml:31`（程序内 `subject->opt::inline->…`）；`docs/cli.md:328`（`<module>::<function>` 作为命令行遍）；`test/plans/feat/opt/camel_passes.plan.toml` | 论文里 `passes::optimize` 是用户模块，库里同构的是 `opt::optimize`（`opt.cml:723-727`）。没有一个测试把用户写的 `passes` 模块同时用于程序内与命令行；两条路各有测试 |
| C2 | 结果类型表达保证：`(f: F) => F!`；`with_grad` 返回 `ValueAndGradient<F>` | OK | `src/stdlib/vjp.cml:206-220`；`src/stdlib/opt.cml:304` | |
| C3 | `view` 读、`edit` 改局部草稿、提交返回新函数，原函数不变；块编译成普通调用 | OK（已知在途） | `docs/design/graph-editing/README.cn.md` 第 1、5、6 节；`test/cases/probe/editview/*.cml`、`test/plans/probe/editview.plan.toml` | 旧 `open/commit` API 仍在（`graph.cml`），"替换旧 API"已知 |
| C4 | 编辑操作 `replace/inline/outline/order` | OK | `src/stdlib/graph.cml:578-585`（`inline(at, fn, ...args)` 已支持带实参）；`test/cases/modules/graph_function/inline_args.cml`、`outline.cml`、`graph_pass/edits_order.cml` | |
| C5 | 规则 `rule mul_one(x: f32) { x * 1.0 => x }`，可带 `when`；规则是值；`rewrite` 贪心 | OK | `src/stdlib/rules.cml:69`；`src/stdlib/rewrite.cml:113`；`src/stdlib/rulesets/int8.cml:70` | 论文写 `f32` 非泛型，库里是泛型 `mul_one::<T>`，无碍 |
| C6 | 入库前 `check` 在随机输入上计算两侧 | OK | `src/stdlib/rewrite.cml:165-199`；`src/stdlib/rewrite/module.cpp:3982-3995`（两侧在常量参数 + 随机值上比较，且引擎必须真的触发该规则；一致只记 `sampled`，不记 `proved`） | |
| C7 | `saturate`：有界轮数扩张等价写法，按代价抽取，只合并同一区域内的纯节点 | PARTIAL | 区域：`src/kernel/runtime/writings_driver.cpp:122,565-587`、`writings_match.cpp:154-172`；不合并效应：`writings.cpp:318-321`、`writings_deletion.cpp:38-98`；预算按轮数/节点数 | `saturate` 本身不抽取：`src/stdlib/opt.cml:515-523` 与 `rewrite.cml:127-142` 明确"nothing is extracted"，抽取是另一个遍 `f->extract<cost>`。论文把两步写成一个动作；应写成"saturate 之后用 extract 按代价选" |
| C8 | 所有图变换（含整函数变换）都经草稿；提交校验草稿 | OK | `draft_session.cpp:1749-2260`（commit 是唯一路径，Camel 遍经 `graph::commit` → 同一个 `session.commit`，`src/stdlib/graph/txn.cpp:1320`） | |
| C9 | 提交检查：出口在顶层区域、无环、值在读它的区域可见、端口/出口类型与声明一致、效应包含、冲突有先后 | OK | 设计 `docs/design/graph-editing/README.cn.md:161-178`；`graph.cpp:719-800`（出口）、`graph_edges.cpp:1-30,1355-1378`（无环/作用域/类型）、`draft_session.cpp:2096-2111`（类型）、`resources.cpp:1856,2396,2486,2508`（效应/顺序）；用例 `test/plans/feat/opt/commit_refusal.plan.toml` 的 `order/effect/exit_region/cycle/narrowed_signature/ancestor_region/sibling_arm/loop_body_read/port_type` 九条 | |
| C10 | "closure references be acyclic" | PARTIAL | 查到的无环是单图内沿全部输入边（数据、with、控制、同步、顺序）的环：`graph_edges.cpp:9-11,43-80`、`commit_refusal.cycle`；设计"图与图之间可以成环（递归），单图内部永远无环"（`docs/design/graph-model/README.cn.md:825`） | 没有找到专门的"闭包引用（静态区函数值互指）无环"检查。若这句话指的是图内捕获端口的无环，则已被覆盖；若指函数值互相捕获，则实现里没有。请按演算里的定义核对措辞 |
| C11 | 两个冲突访问被颠倒是允许的（改语义），不能无序 | OK（有注） | `draft_session.cpp:2380-2400`（`already`/`derivedFrom`） | 实现对"提交前就已经无序的配对"不追究（`already`、`sourceLeftPairUnordered`）；论文"cannot leave them unordered"对新造的无序成立，对原图已无序的不追究 |
| C12 | 选择性提交：按编辑种类选检查，只查触及区域及其祖先 | PARTIAL | `draft_session.cpp:2285-2330`（`EditTier` 只含 `effects`、`order` 两项）；`docs/design/graph-editing/README.cn.md:159`（结构、作用域、类型、无环"任何时候都查"）；调试构建一律查全部（`#ifndef NDEBUG`）；`--commit-check all`（`:2186`） | 按编辑种类分档的只有效应包含与冲突有序两项（六项中的两项）；其余四项对每张被重编码的图都查，不限于触及区域。"只在触及区域及祖先里查"对这两项成立。论文"avoids unconditional validation of untouched graphs"成立（只校验 `fresh` 图和因调用关系被重编码的图），但"recorded edit kinds select which conditions"应限定为"效应与顺序两类" |
| C13 | 版本：未改的图在新旧函数值之间共享 | OK | `draft_session.cpp:1925-1990`（只有编辑过的图与"可达到被替换图"的图重编码，其余沿用） | 注意：调用了被改图的图也会得到新版本（`:1948-1986`，"函数值名字所在的 Program 必须给出该版本"）。论文"Unchanged graphs are shared"对"自己与所有被调者都没变的图"成立 |
| C14 | 一个帧在启动时的版本上跑完 | OK | `src/kernel/runtime/program.cpp:387-398`（`ProgramRunScope` 固定并 root 程序）；函数值持有所属 Program | 没有专门的"提交期间旧帧继续跑"测试用例，凭结构得出 |
| C15 | 不可达的版本像其他值一样被回收 | OK | `program.cpp:497-540`（`collect`/`sweepMarked`：图空间标记清除，函数值是根）；`GCGraphManager::noteGrowth` 触发主收集 | |
| C16 | 图 fig-cse：提交拒绝，诊断点名变换、两个 print 节点、源码位置，原 `halve` 仍可用 | PARTIAL | 报告：`src/kernel/runtime/resources.cpp:2396-2415`（文本点名两个节点、图名、资源）、`:2913-2944`（`origin` 为节点源码位置，`editOrigin` 为造出该节点的编辑位置）；程序内路径：`src/stdlib/graph/txn.cpp:1347-1358`（返回错误值 `GraphInvalid`，原函数不变）；用例 `commit_refusal.order` | 点名的"变换"：命令行遍路径写遍名（`pass.cpp:3075` → `reportCommitViolation(ctx, p, …)`，"in pass 'p'"）；程序内 `edit` 块路径写的是固定站点名 `graph::commit`（`txn.cpp:1349`），不是 `log_result`。要点名变换，需要报告里带上调用点或函数名。图注已声明"commit message is illustrative" |
| C17 | fig-cse 的示例程序本身会被拒绝（第二次 console 写与已有写无序） | PARTIAL（未验证） | 能确认的：`test/cases/probe/editview/sec2_log.cml` 与图中程序同形，只做 `check`（类型检查，`editview.plan.toml:138-145`）；`sec2_log_effect_exceeds_declared.cml` 被拒的是**效应包含**（块头没写 console），不是顺序。顺序拒绝的用例用的是 C++ 遍 `test::commit_order`（`commit_refusal.plan.toml:96-104`） | 没有任何用例运行这段 `log_result` 并看到"两个 console 写无序"的拒绝。`exit(d)` 读出的是出口节点，若它是等同步链的 GATE，则新 println 经数据边排在原 println 之后，提交合法。需要在有二进制的机器上跑一次 fig-cse 程序确认；若合法，图 4 的故事要换例子或换写法 |
| C18 | 两级正确性：提交只保证合法，保持含义/梯度正确由遍自己对照参照检查 | OK | 原则第 1 节（"遍可以改语义"）、红线 1–6 | |
| C19 | 执行遍分类与表 `tab:backends`：nvm 逐节点，fvm 寄存器字节码（默认），jit 候选机器码，prl Taskflow，cpp 源码 | OK | `AGENTS.md:60`（`std::run` → `std::fvm`）；`src/stdlib/std/{nvm,fvm,prl,cpp}`；`src/stdlib/std.cml`（`prl`、`jit` 声明） | g++ 已知 |
| C20 | `jit::compile`/`tiles::compile` 把标记部分换成"调用原图"的算子；去掉遍或 `--devices cpu` 回到普通执行 | PARTIAL | `src/stdlib/jit.cml:1-30`、`:70-80`；`src/stdlib/tiles.cml:1-12,52-62`；`docs/cli.md:64` | 去掉遍：回到普通执行，成立。`--devices cpu`：`#gpu` 区域在主机上跑同一张图，成立（`cli.md:64`，没有设备时警告一次）。不成立的是 jit：`jit:exec` 在没有代码生成器的构建里**拒绝**并返回错误值 `JitExecHasNoKernel`，"不在解释器上重放"（`jit.cml:11-19`），即 `jit:exec` 的运行语义是"跑机器码"而不是"调原图"，二者只是类型层同义。tiles：区域里设备跑不了的算子是编译错误，不回退主机（`tiles.cml:6-10`）。GPU 成熟度另有审计 |
| C21 | `onnx::model`/`onnx::run`；不选区域、不替换图，原函数值仍在 | OK | `src/stdlib/onnx.cml:83-115`（`model`、`run<model: m>`）；`test/cases/modules/onnx/*` | |
| C22 | ONNX 导出把结构化控制流译为 `If`/`Loop` | OK | `src/stdlib/onnx/exporter.cpp:2132`（If）、`:2486,2784`（Loop）；用例 `export_branch.cml`、`export_loop.cml`、`export_linear_recursion.cml` | |
| C23 | ONNX 把"调用"译为"模型调用"（`translates calls and structured control flow into model calls`） | WRONG | `exporter.cpp:5920-5927`："Everything that is not recursive is inlined; ONNX has no calls"；剩余调用是错误（`onnx.cml:44`，"a call that remains"）；递归被译成成对 Loop（`test/cases/modules/onnx/export_linear_recursion.cml:1-6`） | 实际是：调用全部内联，递归变 Loop，仍剩调用则报 `ExportUnsupported`。论文该短语应改为"calls are inlined and recursion becomes Loop" |
| C24 | 翻译遍读取一个已提交版本、原样返回图；派生物不替代图 | OK | `src/stdlib/std/cpp/cpp_export.cpp:55`；原则 9.1 `:656` | |

## D. 第 5 节 作为库的领域编译器

| # | 句子 | 状态 | 证据 | 缺口 / 说明 |
|---|---|---|---|---|
| D1 | `std::opt` 是 Lang 库：特化、内联、常量折叠、代数化简、去冗余/死代码，函数组合重复到图不再变化 | WRONG | `src/stdlib/std.cml:344-360`、`:194-216`："The default pipeline keeps the name `std::opt` ... run the C++ pipeline"；Lang 版是另一个模块 `opt`，`opt::optimize` 只依次各跑一遍（`src/stdlib/opt.cml:713-727`），没有特化一步（`opt.cml` 中无 specialize），也不迭代到不变 | 论文应指 `opt::*`，且改写"特化"与"重复到不变"两处。§5.3 量化流程里"`std::opt` 把权重特化成常量"用的是 C++ 的 `std::opt`；`--arg` 绑定本身在第一遍之前就把值变成入口图的常量（`docs/cli.md:158`） |
| D2 | 代数律用 `rewrite`/`saturate`，结构变换（内联、DCE）用 edit 块，特化用捕获/绑定值 | PARTIAL | `opt.cml`：`algebra` 用规则（`:509`），`inline`/`cse`/`dce`/`fold` 用 `edit`（旧的 `Draft<F>`、`committed(d)` 写法，`:361-376`）；无特化 | 过渡写法已知；"特化"无 |
| D3 | 三个通用图操作 `reinterp`、`split`、`transpose` | PARTIAL | `src/stdlib/transforms.cml:1-30`：`reinterp` 作为遍"只建变换的图并打印一行报告"；`jvp(f)`、`split`、`transpose`、`vmap` 是 `transforms` 模块的算子（`src/stdlib/transforms/signatures/transforms.cml`），实现是 C++（`split.cpp` 3939 行、`split_loop_cut.cpp`、`jvp.cpp`、`vmap.cpp`、`transpose/`），规则集是 Lang（`rulesets/jvp.cml` 2667 行、`transpose.cml` 1938 行、`vmap.cml` 664 行） | 三个操作存在，但骨架在 C++ 里、规则在 Lang 里；"a domain library supplies local operator rules"成立。与第一节"C++ 只留小内核"有距离（`split.cpp` 近四千行），论文如强调"库"，措辞要对 |
| D4 | `jvp(f) = reinterp<jvp>(f)`，`vjp(f) = transpose(split(jvp(f)))` | PARTIAL | `src/stdlib/vjp.cml:1-20`（`vjp = transpose(split(jvp(f)))`，成立）；`transforms.cml:11-13`（`jvp(f)` 是算子，"`reinterp<jvp>(f)` as a call, not a pass"） | 第二个等式成立；第一个按字面不成立：`reinterp<jvp>` 不是可调用的写法，`reinterp` 遍不返回新函数。论文可写成 `jvp(f)` 是 `reinterp` 在 jvp 规则族上的实例。另：论文示例用的 `with_grad` 来自 `autodiff`（C++ 引擎），`vjp.cml` 里有库版 `with_grad`——"库版替换 C++ 引擎"已知在途 |
| D5 | 数据相关循环：前向半每轮存一个残差，转置半逆序读 | OK | `src/stdlib/transforms/split_loop_cut.cpp:20-40`（"one tuple per round ... tape"，后向半迭代磁带）；`test/plans/feat/transforms/loop_gradient.plan.toml` | 轮数无需在变换时已知，成立（磁带迭代） |
| D6 | 分支：和类型携带走过那条臂的残差，转置半跟着那条臂 | OK | `src/stdlib/transforms/split.cpp:587-596`（每个分支一个 enum，每臂一个变体 `armK`） | |
| D7 | 尾递归先提升成循环；树递归报不支持 | OK | `src/stdlib/transforms/tail_loop.cpp`、`split_recursion.cpp:1-16`；`jvp.cpp:948-1001`（"a tree recursion is not differentiated"） | |
| D8 | 效应留在前向半、只执行一次；转置半是纯的 | PARTIAL | 前向半：`split.cpp:3593-3620`（出口 GATE 携带同步/顺序前驱）；设计 `docs/design/program-transforms/README.cn.md:120`；后向半：`split.cpp:1811-1815`，后向半的类型被声明为 `withResources(function->resources())`，即带源函数的资源 | 前向半执行效应成立。后向半在类型上带着源函数的资源声明，并不是"纯"类型；是否在运行时真的不再执行效应没有用例验证（需要打印两次的判据，设计页第 120 行只给出"原函数打印一次、提升后打印一次"） |
| D9 | 带原生核的库函数在变换需要时可展开 | OK | `jvp.cpp:560-591`（见 B3） | |
| D10 | 缺局部规则时在该算子处报错，不静默给错梯度 | OK | `jvp.cpp:191-240`（"has no forward rule bound at all / no ruleset module is loaded / holds no rule for this operator"）；原则 `:739`；`test/cases/compile/transforms/vjp_carries_its_ruleset.cml` | 运行期建导数图在第一处停下，宏阶段一次收集全部（原则 `:739`），论文"at that operator"成立 |
| D11 | 批处理是 `reinterp` 加逐算子批规则（对应 JAX 每个原语的规则） | PARTIAL | `src/stdlib/transforms/vmap.h:1-40`、`vmap.cpp:728-740`；`src/stdlib/transforms/signatures/transforms.cml:102-116`；规则 `src/stdlib/rulesets/vmap.cml` | 机制成立。范围：只覆盖逐元素、`matmul`、沿轴归约与调用；遇到分支与循环按名拒绝（`vmap.cpp:728-740`）；全轴归约 `tensor:sum` 没有批规则。§5.2 开头说三个操作"retain calls, control flow and effects"，对 vmap 不成立 |
| D12 | 量化是规则集，用 `rewrite` 应用；第二次运行用 `--arg` 绑定保存的权重，`std::opt` 把它们特化成常量，再 `network->rewrite<[matmul_int8]>` | PARTIAL | 规则：`src/stdlib/rulesets/int8.cml:55-71`；`--arg` 绑定成入口图常量：`docs/cli.md:146-160`；用例 `test/cases/modules/rules/quant_int8.cml`（权重写在函数体里的字面量，用 `rewrite::run`）、`quant_int8_without_change_precision.cml` | 部件齐全，但没有"保存权重 → `--arg` 绑定 → 量化"的端到端用例。规则有两个论文没写的前提：函数要带 `#[change_precision]`（否则不触发，`int8.cml:55-68`），权重须 `is_constant(w)` 成立（第二次运行靠 `--arg` 绑定才满足）。`std::opt` 是 C++（见 D1） |
| D13 | 量化用误差界检查；导出模型与 ONNX Runtime 原生执行对照；微分与有限差分、JAX 对照；批处理与逐个求值对照 | OK（部分未查） | `test/plans/feat/modules/rules_quant.plan.toml`（`tol` 误差界，含故意过紧的红例）；`test/cases/modules/onnx/*_model.cml`；`test/cases/transforms/compositions/*` | 与 JAX 对照的用例没有逐个核对，属评估节，不在本审计范围 |
| D14 | §5.3 训练程序的链：`loss->opt::cse->with_grad !! with_grad(loss)`，`jit::compile` 与 `tiles::compile` 各特化标记部分，之后 `onnx::model`/`onnx::run` | PARTIAL（未验证） | 各环节单独都有用例（`test/cases/modules/tiles/gradients.cml`、`test/cases/gpu/nofallback/grad_*.cml`、`modules/onnx/export_train_step*.cml`） | 没有找到把全链放进一个程序的用例；`tiles::compile` 在命令行上先于程序运行，运行时才建的 `step` 是对已含 `tiles:exec` 的 `loss` 求导（需要 `tiles:exec` 的导数规则），GPU 部分另审 |

## E. 汇总

- OK：A1 A2 A5 A7 B1–B4 B6–B9 B11 B12 C1–C6 C8 C9 C11 C13–C15 C18 C19 C21 C22 C24 D5–D7 D9 D10 D13
- PARTIAL：A3 A4 A6 B5 B10 C7 C10 C12 C16 C17 C20 D2 D3 D4 D8 D11 D12 D14
- WRONG：C23（ONNX 调用）、D1（`std::opt` 是 Lang 库）
- MISSING：无整句缺失；最接近的是 D12 的端到端量化用例与 C17 的 fig-cse 实跑。

优先要改的论文句子：D1（std::opt）、C23（ONNX 调用）、A3/A4（残余图与 macro 的粒度）、C17（fig-cse 例子能否真被拒）、A6（"passes are written in Lang"）、D12（量化的前提与用例）。
