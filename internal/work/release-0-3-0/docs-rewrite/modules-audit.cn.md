# modules/ 审计（给决策者，不进仓库）

核对基线：`Camel-fsh-dev` 工作树当前检出（HEAD `375a283ba1`）。行号是该检出的行号，路径相对 `src/`，另注明的除外。只读代码，没有跑构建与用例；"没有"指在代码里找不到。

## 一、与实现的差距（实现欠账）

### 编译单位与装载

1. **全程序一个建图器、一张 `__root__`，不是按单位编译。** `compile/src/gir/builder.h:19-25` 写明"one builder serves every module ... ONE root graph"；根图在 `compile/src/gir/builder.cpp:46-53` 建。`compile/src/gir/program.cpp:4-27`：函数或顶层值"由第一个需要它的模块"按需建，捕获（`linkCaptureSites`，`program.cpp:1492-1495`）与资源（`measureInferredResources`，`:1521`）的不动点对全程序求。新文档 units 第 2、6、8 节要求每单位一段顶层段、按单位求不动点、单位之间只读接口。
2. **单位是单个模块，不是导入的强连通分量。** `ModuleUnit`（`builder.h:165-185`）一个模块一个；互相导入的模块没有合成一个单位。
3. **没有"接口"这个对象。** 导出的名字按程序记在 `ProgramExports` 里（`kernel/include/camel/core/module/module.h:500-562`，注释写明"一个程序一张导出表"）；泛型模板以建图器内部对象的不透明指针导出（`module.h:76-87` 的 `graph_payload_t = shared_ptr<DraftGraphBuilder>`、`generic_payload_t`），不能落盘，也不是名字解析之后的声明（units 4.3）。接口指纹不存在。
4. **一个模块在一个进程里被编不止一次。** Camel 写的遍与工具函数经 `compileAsProgram` 用自己的建图器把模块"编成一个自己的程序"（`kernel/include/camel/core/module/userdef.h:141-161`，调用处 `kernel/runtime/definitions.cpp:300-308`，`kernel/execute/camel_pass.cpp:111` 的注释）；算子的定义库经 `compileAsLibrary` 另编（`userdef.h:128-139`，`definitions.cpp:242`）。新文档 units 第 6 节：一个单位一个进程只编一次，遍是已装载单位里的函数值。
5. **图号是全程序一个计数器。** `context_->graphIds().allocate()` 在 `builder.cpp:50,354,379`、`builder_generics.cpp:2794,2926`；`program.cpp:1021-1026` 的注释自己写明"后编的单位从更高的基数开始"。每单位的分配器在未合入的枝上（`internal/work/module-cache/history.md` 的 `lane/module-cache-unit-alloc`、`lane/679-module-cache-units`），事项已标"等第三阶段"。
6. **装载 = 重新编码并换号。** `compile/src/module_source.cpp:453-470` 按 `freshIds` 调 `encodeToRuntimeProgram`，`compile/src/gir/graph_encode.cpp:398` 给每张图重新分配 `GraphId`。目标是按类型已知的位置改写编号、图没有进程级编号（units 第 5 节，`graph-model/` storage 第 8 节）。
7. **环境表不存在**：函数值仍是 `{Program*, GraphId, 闭包}`（`kernel/include/camel/core/rtdata/func.h:35-36`），名字到图经程序的表解析。属 `graph-model/` 的同一条欠账，本组的"装载时每模块建一张环境表"（units 第 6 节第 4 步）依赖它。

### 泛型实例

8. **实例表是每个模板一个列表、线性查找，全程序一份；没有装载时的合并与一致性检查。** `builder_generics.cpp:2569-2600` 逐个比 `sameBindings`/`extents`/`sameConstas`；实例已按请求单位记账（`:2803-2813` 的 `rootSubGraphOwners_`），但"同键只留一份"靠的是同一进程里同一张模板实例表，不是装载时按键合并，同键内容不同的检查没有（裁定日志第 865 行写明"随模块缓存一并做"）。
9. **命名维度的取值进了实例的键。** 比较条件里有 `instance.extents == extents`（`builder_generics.cpp:2577`），`ExtentValues` 是"维度名 → 长度"（`kernel/include/camel/core/type/extent.h:38-39`）。原则 5.4、5.11：命名维度与未定的 extent 不产生新实例。键的内容归 `types/`，这里只记它影响合并。

### 缓存

10. **模块缓存没有实现。** 树上没有 `.cmc` 的读写；缓存帧、四张表、装载适配器在未合入的 `lane/module-cache-stage23`（history.md 13:55 一条）。
11. **`--no-cache` 是个死开关。** 声明在 `tools/camel-cli/config.cpp:388`、`:883`（帮助文字"do not use cache"），`config.h:81` 导出，没有任何地方读它；`docs/cli.md:84` 写的是"Disable cache modules"。
12. **前奏按特例编译**：`Context::checkPreludeDeclarations`（`kernel/core/context/context.cpp:848` 起）每个上下文读一次 `prelude.cml` 并特殊登记；`stdlib/prelude.cml:10` 写明"These declarations are compiled with every program"。目标是普通的、可缓存的单位（libraries 6.2）。

### 模块、导入与顶层

13. **顶层的外部写没有被拒绝。** `SemanticDiag` 里没有对应的诊断（`kernel/include/camel/core/error/diagnostics/messages/semantic.h`，模块相关的只有 `ModuleNotFound`、`ImportNameConflict`、`ModuleValueCycle`、`ModuleTypeCycle`、`TopLevelVarMutable` 等）；语言参考 `docs/language/05_modules.md:158` 仍写"初始化表达式里有效应也不执行"。原则 10.1 要编译错误。（顶层的 `var` 已拒绝：`compile/src/gct/builder.cpp:246-252`。）
14. **"导出的非泛型函数必须写返回类型"没有诊断**（裁定日志第 876 行"加一条诊断"）；`types/` 审计第 6 条同。它是接口稳定的前提（units 4.2）。
15. **导入的候选名多一条规则。** 非相对导入除了写的名字，还按导入方自己的点分名字逐层造候选（`context.cpp:996-1006`：`a.b` 里的 `import x` 依次试 `x`、`a.b.x`、`a.x`、`x`）。原则 10.2 只有按目录找一条；新文档 modules 第 2 节写成"一次导入只试一个名字"。这条回退让一个库的导入结果随它自己被导入时用的名字而变，请定删还是写进原则。
16. **模块的名字取导入时的写法。** `loadModuleFrom(moduleName, …)`（`context.cpp:1077-1083`）用的是解析出的候选名（`nn.layers`），`Module::qualifiedName` 用它显示（`kernel/core/module/module.cpp:534-540`）；同一个文件先以 `layers`（自己目录）、后以 `nn.layers`（模块根）被导入，按路径缓存（`context.cpp:928-933`）取到同一个对象，名字是先到的那个。新文档 modules 1.1 定为：名字是文件名，身份是文件。
17. **名字的优先级在实现里还写了两份**：`compile/src/name_layers.h:11-13` 自己写明 `builder_type.cpp` 的 `lookupType` 是"还没并进来的那一份"。
18. **语言参考与原则不符**（文档欠账）：`docs/language/05_modules.md:134`、`:158`、`:246` 仍写"全程序一张 `__root__`"；`:160` 写"模块顶层的 `var` 是本模块的一个资源"，与原则 10.1 和 `TopLevelVarMutable` 相反；`:226` 说参考页由 `stdlib/signatures/*.cml` 生成。

### 库的边界

19. **`.cmo` 的二进制接口是 C++ 对象，不是 C 接口。** `camel_module_create` 返回 `Module*`（`kernel/core/module/dynamic.cpp:437-448`），模块直接继承内核的 C++ 类；版本核对已有（`dynamic.cpp:410-434`，`kernel/include/camel/core/module/dynamic.h:15` 的 `CAMEL_MODULE_ABI_VERSION 3`）。`abstractions.cn.md` 第 15 节要 C 接口加 C++ 包装。
20. **C++ 模块引用编译器的头文件**：`stdlib/` 下 13 个文件 `#include "camel/compile/..."`，如 `stdlib/math/operators.cpp:5`、`stdlib/rewrite/module.cpp:28`、`stdlib/transforms/module.cpp:22-23`、`stdlib/transforms/vmap.cpp:17-18`、`stdlib/std/fvm/compile.cpp:5`。违反"模块只看得见内核接口"与"遍只看图"（libraries 第 5 节，原则 9.1、10.5）。
21. **没有内核接口目录**：`kernel/include/camel/` 下是 `common`、`core`、`execute`、`profile`、`runtime`、`utils`，没有 `kernel/` 这一组公开头文件（架构路线四）。
22. **"只作参考"的签名文件还在**：`stdlib/{autodiff,ckpt,nn,tensor,tiles,transforms}/signatures/*.cml`；`stdlib/prelude.cml:18-22` 写明调用匹配仍由 C++ 规则决定、声明与 C++ 两边要保持相等。原则 9.3：签名只来自声明。
23. **测试设施在标准库里**：`stdlib/dup_probe/`（`module.cpp:4-11`：只为一次读数存在，故意重复登记一个协议）、`stdlib/test_support.cml`（`:4-7`："Facilities for tests of the runtime, not for programs"）、`stdlib/sim.cml`。
24. （不属本组，转 `pipeline/`）`stdlib/std.cml` 里去函数化那条声明的文档写"The pipeline runs it ahead of `std::opt` whether or not the program names it"，与原则 9.1"执行器不在调度时替任何遍补插步骤、去函数化是 `std::opt` 的一步"不合。

## 二、旧文档里丢掉的

取代的旧组：`docs/design/module-cache/`（README、environment-table）、`docs/design/stdlib/README`；另有 `graph-model/` 审计转来的旧 `docs/design/graph-model/README.cn.md` 3.9、4.5–4.8、Q4、Q5、第 8 节。

**module-cache/README**
- 初心里的读数（只打印一个数约 19 ms、加 `import opt` 约 146 ms；空程序约一半时间在前奏）：读数不是设计，只留"为什么"。
- "语义上往上流的只有两处"（按名字扫全程序的写集合与被当成值用的函数名；泛型实例的归属）：前者是 SSA 落地前的历史，后者已由 12-05 裁定定下；新文档只留"信息只沿导入方向流、违反即缺陷"（units 第 1 节）。
- 失效条件里的"影响前端的命令行选项""算子的特征位"：改写为"命令行选项只经导入解析起作用"与"C++ 模块是一个单位，接口是它的算子记录"（cache 第 4 节）；没有找到别的会改变建图结果的选项，若有请补进第 4 条。
- "与其他部分的关系"里的依赖与先后（SSA、三项格式重构、先按单位编译再缓存再并行）：施工次序，不写。
- 待定两条：第一条（先量）是施工步骤，丢；第二条（换了路径算不算同一份）已定：身份是文件，挪了就重编（modules 1.1）。
- 论文读数"冷启动分有无缓存两列"：只留"性能读数写明缓存状态"。

**module-cache/environment-table**
- §1 现状、§2 `Program` 四件事的去向表、§4 与语义层删除的先后、§6 迁移步骤 S0–S3 与判据、规模读数：现状与施工次序，不写；函数值不绑 `Program` 归 `graph-model/`。
- §3.1"表要能回答 模块 + 名字 → 那一张 root 图"（顶层 `let` 进环境表）：不再成立。环境表只有顶层函数与实例（`graph-model/` model 2.2），顶层值经捕获绑定、链接时接到顶层段的节点（units 第 6 节）。
- D1–D12：D3 由 12-05 裁定定为"用到它的单位产出、装载时合并"（units 第 7 节）；D4 由同一裁定定为每单位一段顶层段（units 第 6 节）；D5 落成"单位内先登记全部声明，环境表在装载时建"（units 第 2、6 节）；D6 落成"接口"（units 第 4 节）；D1、D2、D7–D12 属 `graph-model/`（storage 第 3–7 节）或实现选择，本组不写。

**stdlib/README**
- §1 现状问题清单（98% 是 C++、重复、约定不一、资源名、三处写事实、残留、缺口）：盘点，不是设计；仍成立的几条进了第一部分（签名文件、测试设施）。
- §2 第 3 条约定里的资源名 `stdout`、`stderr`、`stdin`、`net`、`rng`、`process`：已被原则 3.3 的 `console`（三条通道）等取代，不写；约定细则留在 `docs/stdlib-conventions.cn.md`（它的第 1 节表格仍列旧资源名，属那页的欠账）。
- §2 第 6 条类型对齐（`Stream<T>`）：流是 `T..`（原则 5.4），类型对齐归各类型主题，不写。
- "目标：按函数数 Camel 写的占多数"：是指标不是规则，不写。
- §3 布局表（各模块内容、前奏清单、工具类模块）：模块目录与内容归 0.4.0；新文档只留分层与放置规则（libraries 6.2），前奏清单以 `stdlib-conventions` 第 6 节为准（旧表里的 `exit`、`assert` 等已挪动或不再成立）。
- §4 待作者决定的问题：已裁（裁定日志第 696 行），不写。
- §5 官方扩展库与表格的列结构：0.4.0 的领域库，不写。注意其中 `schema_of<'sales.csv'>` 在编译时读文件，与 cache 第 2 节"编译不读外部资源"冲突，0.4.0 做它时要么改成 `std::macro` 阶段的事，要么把读到的文件算进缓存的有效性记录。

**旧 graph-model 3.9、4.5–4.8、Q4、Q5、第 8 节**
- 3.9.1 实体三元组里的"模块名"：改为模块的身份（文件）加限定名（modules 1.1）。"C++ 模块的值是 root 上一个无输入的 `OPER`"：已被"用到处就是常量"取代（`module.h:374-380`）。
- 3.9.2"全程序一张 `__root__` + 所有者列"：被 12-05 裁定的每单位一段取代。
- 3.9.3 接口指纹"含推断出来的返回类型"：导出的非泛型函数必须写返回类型之后不再需要；"128 位、混入模型版本"：位数是实现细节，格式版本进了文件头。
- 3.9.4"泛型实例全程序每组类型一张"：被"用到它的单位产出、装载时合并"取代。
- 4.5 字节级格式（96 字节头、各节区偏移、魔数 `\x89CMO…`、按魔数区分 `.cmo` 与缓存）：缓存改名 `.cmc`、放在 `__cmc__/` 之后不必靠魔数区分；字节布局交实现，新文档只列各部分（cache 第 3 节）。
- 4.6 `TMPL` 存"声明的源码切片与位置基数"：改为名字解析之后的声明、位置相对声明记（units 4.3），理由见那一节。"实例归声明模板的模块、谁先要到就存在谁的缓存里"、"编译期警告不重放"：均被取代。
- 4.7"每次都算散列，不依赖修改时间"：改用 module-cache 较新的"先比修改时间与大小"。
- 4.8 九步装载里"给每张图分配 `GraphId`"：图没有编号了；其余压缩进 units 第 6 节，"按需装载图块"保留为"图可以按需解码"。
- Q5（2）"先默认关"、（3）"不重放"：被 12-02 的负责人裁定取代；（4）"只有缓存没有源文件不支持"保留（cache 第 3 节）。
- 第 8 节命名空间 N1–N8：已进原则 10.2，写在 modules 第 3 节；8.1 的现状表不写。

**旧原则 10.1–10.3 的文字**
- "不能导出 `var`"：顶层已没有 `var`，不写。
- "导入方的缓存在下列任一项变化时失效：导出函数的签名（含推断出的返回类型）、它间接用到的模块级值、它的效应、泛型函数的函数体"：改写为接口指纹（units 4.2），内容相同，去掉了"推断出的返回类型"。

**另：派工消息里写的"`.cmo` 缓存"与裁定不符**：缓存文件是 `.cmc`（裁定日志第 393、418 行），`.cmo` 是 C++ 原生模块（原则 10.4）。新文档按裁定写；发布版原则 10.3 没有写文件名与目录，新文档写成 `__cmc__/<模块名>.cmc`。

## 三、原则里的问题（只报，不改）

1. **"模块 + 限定名"里的"模块"没有定义，而同名模块可以同时存在。** 原则 10.2 自己的例子（入口目录的 `graph` 与标准库的 `graph`）就是两个同名模块在一个程序里；2.1、2.2、5.2（命名类型的身份）、10.1（捕获绑定）、10.3（实例键）都以"模块 + …"作键，10.2"完整的名字 `模块::路径::名字`"在这时也有歧义。新文档定为"身份是解析到的文件，名字是文件名，同名时诊断附路径"（modules 1.1），请审定并考虑写进 10.2。
2. **子目录里的模块叫什么，原则没写。** 语法与语言参考有点分路径与以点开头的相对写法（`parse/src/syntax/parser.cpp:584-606`，`docs/language/05_modules.md` 5.2），10.2 只说"模块名就是文件名"。新文档写成"名字仍是文件名，点分路径只用于导入"；相对写法按导入方的点分路径解析，那这个"点分路径"对同一个文件可能有两种（第一部分第 16 条）。
3. **10.3 的有效条件少了一条、窄了一条。**
   - 少了"导入解析到的文件不变"：改 `-I`、或在更靠前的位置新放一个同名文件，源码、各接口、编译器都没变，导入却解析到了别处（cache 第 4 节第 2 条）。
   - "它导入的各单位的接口"要按"编译时读过的各单位"理解：对命名类型做运算要读类型声明模块导出的重载（原则 5.7），实例化导入的模板要读模板所在模块够到的东西，这些模块不一定被直接导入（经再导出拿到的类型）。新文档写成记"读过的接口"（cache 第 4 节第 3 条）。
4. **10.4"库函数按实例编译、优化一次，结果进模块缓存"与 9.1、9.2、10.3 不合。** 编译期只有源码到图（9.1），`std::opt` 是用户写进流水线的遍；10.3 的缓存内容是单位的产出，不含任何遍的结果；遍可以有效应、可以带参数与规则集，跨次运行缓存遍的结果没有定义（键要含遍的身份与版本、参数、规则集、读过的绑定，且只对没有效应的遍成立）。新文档写成"跨次运行只缓存到源码到图，一个进程内变换的结果按事实缓存"（cache 第 2 节、libraries 第 4 节末），请定 10.4 那句是删去、改成进程内，还是要另立一项跨运行的遍结果缓存。
5. **3.3"导出函数推出的资源发生变化时给出警告"需要跨次运行的基线，与 10.3"用不用缓存，程序的输出与诊断完全一样"相抵。** `evaluation/` 把基线定为缓存里上一次的接口（resources 第 5 节）；缓存关掉、第一次编译、入口模块（不缓存）都没有基线，同一个程序开不开缓存诊断就不同。要么把这条警告定义成不进编译诊断的工具报告（语言服务器、`camel check`），要么给基线另找一个不依赖缓存的来源。
6. **10.3"入口模块默认不缓存"的"默认"暗示还有第二个开关**，而同一条说"一个命令行开关同时关掉读与写"。新文档写成"入口模块不缓存"，没有打开它的开关；请定去掉"默认"二字，还是要那个开关。
7. **10.1 只说"顶层不能有外部写"，它的理由同样覆盖对句柄的写**：3.1 把对外部资源与句柄的写都由所在区域用到，顶层的句柄写同样会在导入时执行。新文档写成两者都不能写在顶层（modules 4.1），请确认，或在 10.1 写明。
8. **10.1"各单位的顶层段按导入顺序组合"的"导入顺序"在导入关系是有向无环图时不唯一。** 新文档定为"从入口按 `import` 的书写顺序深度优先、被导入的在前、强连通分量整体一位"（units 第 2 节）。
9. **10.2 的查找顺序没写 `CAMEL_PACKAGES`**：实现与语言参考都在 `-I` 之后、标准库之前查它（`docs/cli.md:85`）；9.3 允许环境变量给出位置。补一句即可。
10. **10.3"编号在单位内有效，装载时换成全程序编号"与 2.3"图没有另设的编号身份"相抵**：对图，装载后没有全程序编号。同 `graph-model/` 审计第三部分第 3 条。
11. **运行时实例化需要编译器在场**：12-05 裁定"运行时才定类型的实例也进这张表"、10.7 宿主按实参类型实例化，都要求进程里带着编译器与模板；10.6 说 `std::cpp` 生成"可以脱离运行时独立部署的程序"。部署出去的程序被宿主以新类型调用泛型 `export func` 时怎么办，原则没写（只能链接运行时与编译器，或在转译时把要的实例列全）。10.7"实例化并缓存实例"的"缓存"指进程内的实例表还是模块缓存，也没写清；新文档按进程内的实例表写。
