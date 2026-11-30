# `#jit` 与 `jit::compile`：标签选中的函数编成机器码，作为局部改写

CC 稿的运行示例与 RQ2 都要用：程序里把标量重计算的函数标上 `#jit`，流水线里的 `jit::compile` 把对它的调用换成执行机器码的算子，程序照常由默认后端（`std::fvm`）执行。负责人 2026-11-22 的说法："用 Camel 写的标量重计算可以用 `#jit` 标记使其自动编译，需要使用 GPU 的算子可以用 `#gpu` 自动编译……这些全都在一个 Camel 程序加一个默认后端中执行，体现了 Camel 局部图重写的能力。"

## 形状：照 `#gpu` 与 `tiles::compile` 的样子，一处不另起

`tiles::compile` 已经是这个形状（`src/stdlib/tiles/src/region_pass.cpp`，`RuntimeGraphRewritePass`）：读 `#gpu` 标签，把区域换成一个 `OPER tiles:exec`（`with` 0 是区域图的函数常量），交回改写后的图，不执行。`jit::compile` 一样：

1. **标签**：`#jit` 是一个函数位置的标签，写法、登记、作用域与 `#gpu` 同一套（`kernel/core/tags.cpp` 的登记，`readBy = {"jit::compile"}`）；流水线里没有 `jit::compile` 时照 `#gpu` 的做法给 `TagHasNoReader` 警告。
2. **遍**：`jit::compile::<F>(f: F) => F!` 是重写遍：对每个带 `#jit` 的函数，把调用它的节点换成一个 `OPER jit:exec`（`with` 0 是被调函数的函数常量，数据参数照原样接上，同步与顺序输入原样转接，见 `docs/design/effects/edges.cn.md` §4）。交回改写后的图，不执行。
3. **算子**：`jit:exec` 的内核在第一次被调用时用现有的 x64 JIT 把函数编成机器码并按图版本缓存，之后直接调用机器码。与 `std::jit` 用的是同一个编译入口，不另写一套编译器；与"调度遍在程序里调用即局部执行"（`2026-11-26-pass-as-function.cn.md` 第 5 条）也是同一个入口：`jit:exec<f>(args)` 就是在这一处用 JIT 执行 `f`。
4. **效应**：`jit:exec` 的效应就是被调函数的效应（与 `onnx::run` 同一条规则：换一种跑法不改语义），提交检查照常。JIT 编不了的函数（含它不支持的算子）：遍报诊断点出函数与算子，不静默退回解释执行。
5. **模块**：`jit` 是 `std` 之下的一个模块还是独立模块，照 `tiles` 的放法；名字 `jit::compile`。

## 验收

- 一个标 `#jit` 的标量函数：`std::macro jit::compile std::fvm` 与 `std::fvm` 输出逐值相同；`std::gir` 显示调用处换成了 `jit:exec`。
- 计数：带 `jit::compile` 的那一次运行里，`#jit` 函数的执行走机器码（用 `std::fvm counts=true` 或 JIT 的入口计数证明），不带时走字节码。
- 负例：JIT 不支持的算子在 `#jit` 函数里，遍报诊断；只有 `#jit` 没有 `jit::compile`，给 `TagHasNoReader` 警告。
- RQ2 替身程序（`benchmarks/rq2/ablation.py` 的 C1）改成标 `#jit` 再 `jit::compile std::fvm`，与 C0 逐值相同。

## 顺带

`src/stdlib/tiles.cml` 里 `compile` 的文档注释写"compiles them and executes the program"，与实现不符（它是重写遍，不执行），改成"把作用域换成执行设备内核的算子，交回改写后的图"，同步 `docs/stdlib-reference.md`。

## 交接：两半都在这一枝了

这一枝交的是完整的 `#jit`：遍改图、算子跑图，`jit:exec` 的机器码有了读数。内核半接在调度遍的 `invoke` 上（`lane/scheduler-pass-diagnostic` 的 `1272be0e0d` 加 `invoke`、`470b633386` 记拒绝、`33b4d1ca2b`/`4772626727` 加"有没有机器码/现在就编"的公开读），本枝把写作半重放到那族尖上：**这枝的底 = 那族（尖 `4772626727`）+ 本枝的 22 笔，不是 `f23b4cbd`，也还不含 `origin/integration`**——那族进 integration 后这枝只做一次 `--onto` 换过去，在那之前别把"底有 integration"当既成事实。

### 已交（两半，每一条都有读数）

- **标签事实**：`#jit` 在 `src/stdlib/jit.cml` 里按 `#gpu` 的写法登记（`on func`，`read_by = {"jit::compile"}`），`kernel/core/tags.cpp` 的 `tag::markJit` 在函数体建好时把事实写到图的出口节点（`builder.cpp`、`builder_generics.cpp`，与 `#macro` 同一条路），`tag::declaresJit` 不需要声明它的模块就能读回来——改写遍正是这样认出来的。键在 `node_attrs.cpp` 的 fate 表里按"声明事实、无节点携带"分类（漏了它 `inspect_attribute_fates` 会红）。
- **模块与算子**：`jit` 是独立模块（`src/stdlib/jit/CMakeLists.txt` + `src/stdlib/jit.cml`，声明是签名的唯一来源）；`jit:exec` 登记执行器、纯度（`.callsGraphs`、`.readsGraphs`）与资源：`ResourceSpec::functionOperand` 指 `with` 0，所以效应就是被调函数的（与 `onnx:run` 同一条规则），提交检查照常。
- **遍**：`jit::compile`（`src/stdlib/jit/src/compile_pass.cpp`）从根图 BFS，找被调图带 `#jit` 的调用节点，在调用处写 `OPER jit:exec`：函数常量作 `with` 0（调用按名字写，节点里只有被调 id，遍自己补写函数值并登记引用表，否则提交的闭包到不了那张图）、原实参作普通输入、区域与插入位置照抄；边只走 `camel/runtime/graph_edit.h` 的 `moveStatementPlaceOnto` / `replaceValueUsesOnto`——与 `tiles::compile` 一份实现（`docs/design/effects/edges.cn.md` §4）。
- **内核半**：`jitExecKernel` 不再只抛拒绝，它请**跑着这段程序的后端**跑被调图：`FastVMSchedPass::invoke`（`with` 0 是遍写进去的函数值，取它的图和程序；被替换调用的普通输入补成图的参数）。`invoke` 把 `apply` 套整个程序的那个运行域套在这一张图上，所以参数与答案是根、可能到安全点；它准备的属于**图版本**——第二次调用读版本上的入口 pc、不再编译（`invokeReuseCount`，`test::invoke_twice` 钉的就是这条）。**没有第二条执行路径**：只改了内核函数体，执行器表与遍写算子节点时烤进去的指针仍是同一个名字。
- **拒绝（保留）**：没有代码生成器的构建、不是快 VM 的后端（`std::nvm`、`std::prl`：那条线程上没有机器码）、以及**代码生成器拒过的图版本**，三件事都是 `JitExecHasNoKernel`（0x0001B6，`src/kernel/diagnostics/registry.tsv` 生成）：**`#jit` 函数绝不在解释器上重放**，这是把承诺拒掉，不是退回慢跑。第三条靠 `jitRefusalOf` 在调用前读——版本编译不了的拒绝就是这个调用的拒绝。
- **读数**：`opt.jit_compile` **6/6 PASS**（run `20261130_001610_32300_dqyp`）——`run.exec` 在 `std::fvm` 上打印 `49`；`run.exec.reuses`（用例 `twice_jit.cml`，同一函数调两次）断言 `invoke` 的"reused its prepared version"，即一次编译两次调用；`run.exec.jit` 在 `std::jit hot_threshold=0` 上打印 `49` 且输出里带代码生成器自己的 `<JIT>` 转储（它发出的指令，不是关于它的一句话）；`run.no.fastvm` 在 `std::nvm` 上被拒、什么都没打印。写作半的图断言（`FUNC` 0、函数常量走 `kind: context`、实参与 sync/control 边齐）没有改松。`gpu-plans` 本轮 check 读数 `0 red, 0 recorded, 0 new`。其余读数在旧底（`f23b4cbd` 系）上取得，换底未重跑：`feat.opt 1503/1503`、`feat.modules 2094/2/4`（两红是既有的 `rename.*_graph_identity`）、`runtime.block_body 2/2`、`feat.docs_links 27/27`、`feat.docs_ai_reference 9/9`；这一枝换底后的 `feat.opt` 全量读数见交回。

### 还差什么（不是这一枝的活，写清楚免得下一个人重推）

1. **`jit:exec` 在解释器上跑的那一档（已裁 `D-1130-013②` 并已改：拒，不许静默在解释器上跑）**：`std::fvm` 是字节码解释器（`std.cml:264`），`std::jit` 才带 on-demand 机器码。改法是**在编译尝试之后、执行之前**问后端：`FastVMSchedPass::ensureJitCodeFor(graph, why)`（调度遍那枝 `4772626727`，`+39/−0`，公开面只加只读；本枝只读、不动别人的文件）——它现在就把这一版的码编出来；**假答案就是这个调用的拒绝**，走同一条带名诊断。
    - 为什么不是"调前问 `hasJitCodeFor`"：`std::jit` 默认 `hot_threshold=1`，调前问会把"正要编译"的程序拒了；"调后问"则是解释器已经跑过一次（带副作用）。只有"先编再答"两头都躲开。
    - 测试随之改：`run.exec`、`run.exec.reuses` 换到 `std::jit hot_threshold=0`；新增 **`run.interpreter.refused`**（`jit::compile std::fvm`，exit 1、不带 `49`、带 `JitExecHasNoKernel` 与 `no machine code for the function 'square'`）。
    - **这个漏洞是核判据时发现的**（`49` 看起来绿，`std::fvm` 上其实没机器码），按"好读数"记：数字只说明跑完了。
    - **已收（那枝的 `fix: f629d7cdbc` 已 pick 进本枝，本枝 `8a785cab90`）**：`ensureJitCodeFor` 开头补 `if (!jitEnabled()) return false;`（"策略 Disabled 的后端不得编译"，8 行含注释）。读数（`opt.jit_compile` run `20261130_015649_32844_7s1t`）：**`total: 7, pass: 7, fail: 0`**，`run.interpreter.refused` 从"`SIGSEGV`、两流皆空"变成 **exit 1 + 带名诊断 + 无 `49`**，原文（`pass/…/output.txt`，714 字节）：
      ```
      (scalar_jit)…/test/cases/opt/jit_compile/scalar_jit.cml:11:20: [Error]: `jit:exec` has no machine code for the function 'square': the operator it would run is '(the back end named no operator)', and the pass and its graph are here. The run asked a `#jit` function to run as machine code and this machine or this build cannot do it. Build with a JIT that emits code for the operator, or run the program on a back end that executes it without `jit::compile`. A `#jit` function is never replayed on the interpreter, so this is a refusal of the promise and not a fallback: the value the call would have produced is not produced. (name=RuntimeDiag::JitExecHasNoKernel, code=0x040001B6)
      ```
      这段是"数字不算数"那条规则的对照读数：`49` 现在只出现在有机器码的后端上，解释器后端拿到的是这句带名字的话。**判据逐项对着这一行读**：① 退出码 `1`（不是 `SIGSEGV`/`rc=139`，也不是 `0`）；② 输出含 `JitExecHasNoKernel`，并且名字与码都在同一行（`name=RuntimeDiag::JitExecHasNoKernel, code=0x040001B6`）——没有位置的拒绝不会污染下游记账，因为拒绝里带着位置；③ **不含 `49`**，即被调函数的从没被算出来。
      - **取读数的坑**：`-FetchFile` 必须与 `-Plan` 同一次调用并带 **`-FromThisRun`**，否则它会拿一个新的 run 名去找、然后报 `FETCH_MISSING`——**参数缺席会伪装成"没东西可取"**，上次 `SIGSEGV` 那轮的 `FETCH_MISSING` 就是这样读出来的，别把它当成"该用例没写输出"。
2. **被替换调用带 `with` 实参的情形**：遍现在原样留着不换（`compile_pass.cpp` 的 `findCalls` 跳过带 `with` 输入的调用），所以内核只喂普通输入、被调图的 `with` 端口拿到空。要收这条，得把 `with` 实参搬成算子的 `with` 1..n 再在内核里按序取——两处一起改。
3. **闭包**：内核传空闭包；`invoke` 的契约是"拿不到函数值的调用者把闭包留成图里的样子"。要支持捕获，得从函数值的 tuple 里取槽传进去。
4. **拒绝诊断带名的来源**：已按裁定做成一条带名诊断（`JitExecHasNoKernel` 的 `{0}` 函数、`{1}` 算子，三档同一条，第三档名字取自 `JitRefusal`），不再有第二条。

### 判据现在的状态

**判据 2 的读法（写死在这里，免得下一个人拿数字当证据）**：**一个数字只说明跑完了；要证明机器码跑过，得拿到它发出的指令。**

1. 图断言不许改松 —— **成立**：`rewrite.jgir` 与 `run.exec` 都绿，断言一个字没动。
2. 计数要证明走的是机器码 —— **成立**：`run.exec.jit`（`std::jit hot_threshold=0`）拿到代码生成器自己的 `<JIT>` 转储、值仍是 `49`；`run.exec.reuses` 断言快 VM 自己的计数（一次编译、两次调用）；`run.exec` 也搬到了有代码生成器的后端，所以"那个 `49` 是从哪儿算出来的"不再靠猜。
3. 编不了就报诊断、不静默重放 —— **成立**：无代码生成器构建、非快 VM 后端（`std::nvm`/`std::prl`）、**有快 VM 但没有机器码的后端（`std::fvm`）**、代码生成器拒过的版本，四档都抛 `JitExecHasNoKernel` 且带函数名；`run.no.fastvm` 与 `run.interpreter.refused` 分别断言 `/`（`std::nvm` 与 `std::fvm`）。拒绝点在编译尝试之后、执行之前，所以没有一次调用被解释器跑过。
4. `std::fvm` 与 `jit::compile std::fvm` 逐值相同 —— **改成有意义的读法**：这条原来拿 `std::fvm` 当"编译后仍逐值相同"的证据，而那条路现在会被拒（`D-1130-013②`），所以逐值相同的读法落在**有机器码的后端**上：`tag_without_reader`（不编译，"直接跑"）与 `run.exec`/`run.exec.jit`（编译后）都打印 `49`。RQ2 的 C0/C1 逐值相同没有单独跑：本枝没碰 RQ2 的用例。
