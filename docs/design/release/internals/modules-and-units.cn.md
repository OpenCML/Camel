# 模块、编译单位与模块缓存

## 为什么

一个文件是一个模块，导入不执行代码，模块之间的依赖只有"模块 + 名字"（原则 10.1、10.2）。这让编译的单位可以是模块：编一个模块只依赖它自己与它导入的模块，不依赖谁导入了它，所以一个库的编译结果被几个导入方共用没有可观察的差别，缓存与并行编译也都以单位为粒度（原则 10.3）。导入一个库的代价常常远大于程序本身，用户改的通常只是自己的文件，被导入的库没动，却每次从源码重编；缓存要做到的是没变的东西不重编，并且用不用缓存输出完全相同。

这页写模块对象与导入的实现、内核与编译器之间装载模块的接口、编译单位的产出与装载，以及缓存文件：单位字节的格式、类型稳定表、读回与写出的判据。语言规则见 [`../modules/`](../modules/README.cn.md) 一组，尤其是 [`../modules/units.cn.md`](../modules/units.cn.md) 与 [`../modules/cache.cn.md`](../modules/cache.cn.md)。

## 1. 模块对象

内核里一个模块是 `Module` 的子类（`src/kernel/include/camel/core/module/module.h`）：它有名字、路径、导出的实体（`exportEntity`、`exportType`、`exportValue`）、`load()`，以及对每个导入层（`ImportLayer`：`All`、`Named`、`Ambient`）的可见实体。有两个子类，加一种组合：

- **`BuiltinModule`**（`src/kernel/include/camel/core/module/builtin.h`）：用 C++ 写的模块的基类。`load()` 登记执行器工厂与实现事实（算子与登记见 [operators-and-resources.cn.md](operators-and-resources.cn.md)）。全局内建模块（空名字）与调试构建的 `profiler` 由内核按名字的工厂表创建；其余模块是 `.cmo`。
- **`UserDefinedModule`**（`src/kernel/include/camel/core/module/userdef.h`）：用 Camel 写的模块。它的编译分阶段：`CompileStage` 是 `None`、`AST`、`GCT`、`Declared`、`Done`；`compile(stage)` 推进到某一阶段，`loaded()` 即到了 `Done`。同一个模块可以作为库编译（`compileAsLibrary`，给算子的定义图与库函数用）或作为入口为某个函数的程序编译（`compileAsProgram`，给用 Camel 写的遍用）。
- **有 `.cml` 声明的 C++ 模块**：一个模块是 `.cml` 加 `.cmo`（原则 10.4）。`.cml` 是声明模块，签名都在那里；`.cmo` 提供实现。两半同属一个模块名。

`Context`（`src/kernel/include/camel/core/context/context.h`，实现 `src/kernel/runtime/context.cpp`）持有已装载的模块，按规范化的路径索引（`moduleAtPath`），所以同一个文件只装一次；正在编译的模块也在其中，模块可以互相导入，各自的声明在任何函数体被建之前就完整。

## 2. 导入的解析

`Context::importModule(名字, 导入者)` 的步骤：

1. 空名字是内建模块，已装载。
2. 名字对着导入者展开（`getModuleNameCandidates`）：以点开头的相对写法按导入者自己的点分名字解析，其余原样；名字对这个导入者不指任何东西（相对写法退出了名字的开头）时报"未找到"，不会变成路径去搜。一次导入只试一个名字。
3. `resolveModulePath(名字, 导入者目录)` 先在**导入者自己的目录**里找，再按模块根的次序找（`-I` 的根按命令行次序、`CAMEL_PACKAGES`、标准库、可执行文件与安装根旁的 `stdlib`；`buildModuleSearchPaths`，`src/kernel/include/camel/utils/install_layout.h`）。入口程序的目录是它自己的目录，不是别的模块的根，所以一个库的导入无论被谁导入都解析到同一处。找到的是 `.cmo`（旁边有同名 `.cml` 声明）或 `.cml` 源文件。
4. 路径已有装载过的模块就直接用；否则 `loadModuleFrom` 装载：`.cmo` 经 `loadCmoModule`（`src/kernel/core/module/dynamic.cpp`）核对 ABI 版本、调 `camel_module_create`，源文件交给内核创建 `UserDefinedModule`。
5. 找到文件却不是可用的模块（ABI 不符、缺符号、不是库），导入以那个原因结束，也不退回同名的内建模块：一个存在却用不了的模块是错误。
6. 没有文件时才查内核内部的内建模块工厂表。

只含静态链入的模块的部署（静态形态）里，`importModule` 只认已登记的模块与内建模块，别的名字一律拒绝，不去找文件。

找不到时的诊断列出搜过的每一处。`import` 不执行代码，所以装载只登记声明；进程级资源在第一次用到的算子里取。

## 3. 内核与编译器之间的装载接口

内核拥有 `UserDefinedModule`，不包含解析器与编译器。读源码、建构造树、编进图是编译器的事，经内核定义的一个抽象类 `SourceModuleLoader`（`src/kernel/include/camel/core/module/source_loader.h`）：

- `attach`：给模块它的前端状态（源码读取器、诊断容器；状态对内核不透明）；
- `readSource`：读源码、解析；
- `buildConstructionTree`：建它声明了什么的构造树；
- `declare`：把函数、顶层值与类型声明进它的程序，导出可读；
- `buildProgram` 与 `buildLibrary`：建入口程序的、或作为库的图；`buildProgramOfItsOwn`：作为以某函数为入口的程序编；
- `exportedFunctions`、`declaresFunction`、`tokenPositions`：只读构造树的查询；
- `encodeProgram`：把编出的图写进运行时的程序；`definitionGraph`：取库函数的定义图。

编译器在 `src/compile/src/module_source.cpp` 实现它，连同遍声明的读取器一起作为 `CompilerService`（`src/kernel/include/camel/core/module/compiler_service.h`）由 `camel_install_compiler` 发布；宿主启动时经 `camel_install_compiler_provider` 把提供者交给内核，第一次需要编译 Camel 模块时才安装（总览第 4、5 节）。内核按"服务里有没有加载器"决定有没有编译器；没有时 `UserDefinedModule` 报 `KernelHasNoCompiler`，说明这个进程里没有编译器，不崩溃。

## 4. 编译单位

编译单位是模块；互相导入的一组模块（导入图里的一个强连通分量）一起编，算一个单位。单位的产出（设计见 [`../modules/units.cn.md`](../modules/units.cn.md)）是：

- 它自己的顶层段、函数图与泛型实例；
- 一份**接口**：导出函数的签名（含推断出的返回类型）、效应摘要、各声明函数的排布事实（函数体是否可自由排布）、函数传递地用到的模块级值、泛型函数的函数体、资源声明与资源子句；
- 对别的单位的引用一律写"模块 + 限定名 + 重载签名 + 实参"，**编号（图、类型、名字、算子）只在单位内有效**。

**接口指纹**是接口内容的散列：库里一个函数体改了、接口没变，导入它的单位的缓存与编译结果都不受影响。

**一个单位一个建图器**（`src/compile/src/gir/builder.h` 的 `Builder`），编完交出产出就丢掉；没有服务于全程序的建图器，也没有按程序分的导出表。资源推断与捕获这类不动点按单位求：单位内按调用图的强连通分量，被导入的单位的部分直接读接口里的效应摘要与捕获。诊断按单位：有错误的单位没有产出，导入它的单位在 `import` 处报 `ImportedModuleHasErrors`，自己的其余部分照常检查。单位按导入关系的拓扑次序编，没有导入路径的两个单位可以同时编，编号在单位内分配，结果与线程调度无关。

**泛型实例归请求它的单位**：键是"模板的身份（模块 + 限定名 + 重载签名）+ 类型实参 + 常量实参"，同键在任何单位里建出的内容相同。编译时一个单位只读它导入的单位的接口，不取别的单位碰巧建好的实例，否则一个单位的产出会取决于另外哪些单位编过。装载时全程序一张实例表按键合并：同键的两份先到先留，内容指纹相同就丢掉后到的；**内容不同则拒绝装载**，诊断点名这个键与两个单位。运行时才定类型的实例（宿主按实参类型调泛型的 `export func`、流水线把泛型的遍施加在 `main` 上）也进这张表，现场建实例需要编译器在进程里。

### 装载与链接

新编的单位与从缓存来的单位走同一条路：

1. 按单位的次序逐个装载，被导入的单位先装好，所以单位里对别的单位的引用总能按名字解析到已经在进程里的东西。
2. 装一个单位：符号与类型驻留；算子按 URI 查出并核对签名与语义键，对不上就按失效处理；常量按类型解码；图放进图空间。与单位的大小成线性，不解析、不做类型检查；程序用不到的库函数可以不解码成图。
3. 合并实例（上面）。
4. 建环境表：每个模块一张，把顶层函数的名字绑到装好的图，实例的名字经实例表解析；一个模块的表不内联它导入的模块的表。直接调用另一个函数的图在引用表里写这个调用的环境表键（`Builder::environmentKeysByGraph`），由程序的环境表解析（`Program::calleeOf`），所以被调函数体改了、换了一张图，调用方的图不动。
5. 拼程序：顶层图由各单位的顶层段按次序拼成，段与段之间按"模块 + 名字"把用到的顶层值接到那个值的节点上；出口是对入口模块 `main` 的一次调用，`main` 捕获的顶层值作为上下文实参接过去。

一个进程里一个单位只编一次、只装一次，被所有用到它的函数值共享。命令行上写的模块的遍、用 Camel 写的遍、算子的定义图、宿主调用的 `export func`，都是已装载单位里的函数值。

## 5. 模块缓存

模块缓存实现在 `src/compile/include/camel/compile/cache/` 与 `src/compile/src/cache/`，读写的挂接点在建图器（`src/compile/src/gir/builder_cache.cpp`）。五个头各管一层：

- `src/compile/include/camel/compile/cache/unit_cache.h`：容器、键、记录与读写的开关；
- `src/compile/include/camel/compile/cache/unit_body.h`：单位自己的字节，即 `UnitBody`；
- `src/compile/include/camel/compile/cache/unit_body_load.h`：把单位字节里的图块装成程序里的图；
- `src/compile/include/camel/compile/cache/unit_link.h`：把装好的单位接到程序已有的根与别的单位上，登记在 `LoadedUnits` 里；
- `src/compile/include/camel/compile/cache/unit_interface.h`、`src/compile/include/camel/compile/cache/unit_origins.h`：接口字节、源码位置表。

### 5.1 容器与键

**一个单位一份缓存文件**，放在源文件旁的 `__cmc__/<模块名>.cmc`（`unitCachePath`）；`--cache-dir <目录>`（`setCacheDirectory`）把所有单位的文件放到 `<目录>/<文件名>-<源文件路径散列的八位十六进制>.cmc`，同名的两个模块不共用一份。互相导入的几个模块编成一个单位时，文件放在第一个成员旁，其余成员的 `__cmc__/` 里各放一个只写"属于哪个单位"的小条目。只有缓存、没有源文件不是一个模块。

**容器**（`CAMELCMC`，`kFormatVersion`）：魔数与格式版本，一个文本头，单位的记录，单位自己的字节（`payload <字节数>` 一行说明其后字节的个数，0 是没有字节）。头里是单位有效所依据的键，`UnitCacheKeys`：

- 源文件的路径、大小与修改时间（只比较，不解释）；内容散列只在大小或时间变了时才算（`camel::utils::sha256Hex`，`src/kernel/include/camel/utils/sha256.h`），命中不读整个源文件；
- `importsFingerprint`：编译时读过的各单位的接口指纹（排布事实是接口的一部分，`UnitGraphEffect::freelyArranged`，进同一个指纹）。读过的单位比直接导入的多：对命名类型做运算读类型声明模块的重载，实例化导入的模板读模板所在模块够到的东西；不是本程序的单位的模块（C++ 模块）按"模块名 + 路径"进键，它的内容由编译器的构建指纹覆盖；
- `compilerFingerprint`：编译器的构建指纹（`build-info.json`：修订号、有没有未提交的改动、源码指纹、构建选项）；
- `graphFormatVersion` 与 `optionsHash`：图块格式的版本（`src/kernel/include/camel/runtime/graph_block.h` 的主次版本合成）与影响前端的选项，属于同一个键。

**记录** `UnitRecord`：单位名；`interfaceFingerprint`（单位字节里接口的指纹，导入方的键读它）与 `declaredInterfaceFingerprint`（函数体建好之前、只由声明得出的接口的指纹，命中时与现在从源码得出的声明接口比，一致才说明缓存是对着这份声明编的）；顶层段与函数图的个数；每个声明函数图的效应 `UnitGraphEffect`（体后的闭合签名、出口类型是否因函数体而变及新的出口类型、资源集的编码字节、是否可自由排布，每个声明函数图一条，导出与否都有）；泛型实例的键（排序、去重）；编译期警告（按给出的顺序，`%`、换行转义，使记录占整行）。效应是命中时先于任何调用方函数体的建造套回声明上的：调用方因此看到的签名、资源与排布事实与冷编译之后的相同。

**读**：`readUnitCache` 按源码、各导入的指纹、编译器指纹、图格式与选项的次序比，答案是 `UnitCacheOutcome`：`Hit`、`RecordOnly`（键都对，没有可装载的字节）、`Disabled`、`NoFile`、`Unreadable`、`BadMagic`、`BadVersion`、`KeyMismatch`（点名第一个不一致的键）、`KeyUnavailable`（某个键没算出）。读都不抛出：读不懂的缓存就是未命中，随后的编译给出同样的结果。

**写**（`writeUnitCache`）只在未命中时、放在后台线程：先写临时文件再原子改名，两个进程同写无妨；写不进去就静默放弃；写的期间这批图不被回收。写之前先问 `containerWouldBeReadBack`：键里有这个构建算不出的，写出来的文件永远读不回，就不写。有错误的单位不写；带警告的照写，警告在记录里。

**不缓存的情形**：

- **入口模块**（`unitIsCacheable`）：它改得最勤，缓存几乎次次失效，它通常很小。入口所在的单位（入口与别的模块互相导入时）同样不缓存。
- **一个开关** `--no-cache`（`setEnabled(false)`）同时关掉读与写；不设环境变量。它在第一个模块装载之前就要关，所以和 `--cache-dir`、`--time-phases` 一样在参数解析之前从命令行取出（`src/tools/camel-cli/cache_options.h`）。
- 读源码的工具（`--verify-ops`、`inspect`）不读缓存。
- 单位里有编不了码的东西（没有稳定描述的类型、编不了码的常量）、单位带不进缓存的图（宏与 `#impl` 的函数体）：这个单位不写，原因记在 `cache.miss` 一行里。同一程序里两个同名的模块各是一个单位（身份是文件），类型的稳定描述按模块的身份指向声明，所以各有各的缓存与描述。

### 5.2 单位自己的字节

`UnitBody`（`src/compile/include/camel/compile/cache/unit_body.h`，魔数 `CAMELCMB`，`kBodyVersion`）是容器里单位自己的字节：

- **接口字节**（`src/compile/include/camel/compile/cache/unit_interface.h` 的 `UnitInterface`，魔数 `CAMELCMI`）：单位导出的函数图，每项是"模块 + 限定名 + 签名"加图在单位内的编号，按这三项排成规范次序；装载时把每项解析成程序里那张图的编号，放进 `LoadedUnit::exports`。
- **顶层段**与**函数图**：每张图是一块冻结图的原样字节（图块格式归图的存储，这里不读不改），加这张图的被调表。段数写在体里。
- **泛型实例**：单位请求的每个实例一张图，各带它的键。
- **类型稳定表**与**源码位置表**，见下。

**被调表**是体里唯一把一张图系到程序上的地方，所以不写程序里的编号：按名字的调用写它的环境表键，不写图号也不写单位；按值引用本单位的图写那张图在单位内的编号；按值引用别的单位的图写那个单位的模块键加图在那个单位内的编号。装载时 `resolveUnitBody` 对着已装载的单位表（`UnitNumbering`）把后两种解析成程序里的号，单位的身份在任何次序下相同，只有落到的号随装载次序动。体里引用一个程序没有的单位时拒绝，点名图与键。

**规范形**：每个整数小端（个数、编号、下标、标志四字节，源码偏移八字节），每个字符串是长度加字节，图按编号升序；不由别的字段推出、不填充，所以把读出来的体再编一遍得到同样的字节，容器的净荷按此核对。读时每个个数先对照剩下的字节再用，被截断或损坏的体被拒绝，不是被当成长度去分配。

**类型稳定表**：`TypeId` 是这个进程给类型的把柄，换一个进程就不指同一个类型。所以体带一张表，每项是一个类型的稳定描述（`src/kernel/include/camel/core/type/stable.h`：按内容说明类型是什么，不按 `TypeId`），图块里每个类型都写成这张表里的下标（0 是没有类型）；表项按写出者第一次遇到的次序，每个图块名到的类型各一项。写出者是 `StableTypeTableWriter`：问它一个 `TypeId` 的下标，它编出描述、查重、给下标，描述不了的类型拒绝并说明是哪个类型、为什么。读者对每项 `internStableType`，在自己的类型表里驻留，得到下标到 `TypeId` 的映射，再交给每块的装载；算子签名这样的、藏在图块负载里的类型号也经这张映射换。

- 描述用同一套文法写完整的身份：结构体与枚举写"声明它的模块（身份是文件）+ 限定名 + 类型实参"，函数类型带它的类型函数应用与资源分量（资源签名的字节与记录里的是同一套文法，`encodeStableResources`）。
- 命名类型靠读者的 `StableTypeContext::named` 解析：对着本程序里那个模块的声明取出实例（`Builder::stableTypeContext`）。模块不在这个程序里、没有这个声明、种类对不上、实参个数不符、是泛型原型却没给实参，都拒绝。猜一个类型会让缓存的图悄悄变成别的意思。
- 模块自己的类型（`OtherType`）由拥有它的模块登记一对 `encode` 与 `decode`（`registerStableOtherType`）；没登记的是缺口。
- 缺口：描述不了的类型（带调用的计算出来的维度、开放的函数类型、没有登记的模块类型）使这个单位不写缓存，不是错误。读者不会遇到只能猜的字节。

**源码位置表**：图块里没有源码位置（位置是进程里的把柄，不是图的内容）。体带一张位置表，记录每个节点、区域与图自己的出处，按依赖次序排列，父与输入都排在前面；记录里文件写成模块的身份（相对模块根的标识），不写主机路径，所以表对不同的检出相同。写出者对每张图收集节点、区域与图实体的出处，连同它们沿父与输入够到的全部（`attachUnitBodyOrigins`），一个出处的文件不属于本程序任何模块就拒绝，这个单位不写。读者先把每个身份解析成本进程的路径与源码文本（`resolveUnitBodyOriginSources`），核对每个跨度落在文件之内、没有跨度的记录没有偏移（`preflightUnitBodyOrigins`），再在自己的源码上下文里逐条重新登记（`materializeUnitBodyOrigins`），得到新的编号，绑到装回来的节点、区域与图上。所以命中后诊断与调试看到的位置与冷编译的相同。

### 5.3 命中：读回、试装与装载

建图器在每个单位被编出的那一处问缓存（`Builder::readUnitFromTheCache`），在这一处决定要不要读与写；一个程序自己编的程序（`compileAsProgram`）既不读也不写。读之前先排除不走缓存的单位：入口、有错误的、没有源码路径的、导入的单位的接口还没算出的。

容器的键都对、带着一份本构建装得了的体时，答案是 `Hit`；`unitBodyLoadable()` 回答"这个构建能不能把体变成图"，不能时同样的容器只是 `RecordOnly`，单位从源码编。但键对并不等于采纳，建图器在采纳之前还要核对：

1. 体是这个单位的（单位名一致、段数与图数与声明一致、图按 0 起的编号排在各自的段里）；
2. 记录里的接口指纹确是体里接口字节的指纹，记录里的 `declaredInterfaceFingerprint` 确是现在源码声明出的接口的指纹；
3. 每个声明函数图的效应记录能套到声明上（`prepareCachedGraphEffects`），接口里每个导出项的签名与效应里的体后签名一致；
4. **试装**（`trialLoadCachedBody`）：对着上下文预留的一个空程序，用真正要用的那个装载器把图块试装一遍，用类型稳定表与 `StableTypeContext`，位置用占位的编号；试装之后不论成败都把它占的槽清掉。试装过不了——某块有类型解不出、被调表指到不存在的图、验证不通过——不是错误，是一次未命中：单位从源码编，写出者用新结果替换旧条目，运行输出与冷运行一字不差；`--time-phases` 的 `cache.keymismatch` 一行写加载器给的原因，`-v` 记一条警告，默认运行什么也不多说；
5. 源码位置能在这个程序里还原（上面的 `resolveUnitBodyOriginSources` 与 `preflightUnitBodyOrigins`）。

核对都过了，单位记成命中：接口与效应套到声明上，声明记成"已建"，调用方要的是体前就已知的事实。函数体不再从源码建。

真正的装载在程序的图已经编码进运行时程序之后（`Builder::loadCachedUnitBodies`）：每个命中单位按它的声明图在程序里已经占好的编号，先登记位置表得到新的出处编号，再 `linkUnitBodyIntoProgram`——图块装进程序、根作为它们的所有者、被调落到单位自己的号或已装载的别的单位的号、单位的导出按接口字节填成程序里的号，最后验证。链接成功后单位记进 `LoadedUnits` 里它的行，后来的单位对它的引用经这一行解析；图自己的出处在链接之后绑上。试装已过，这一步仍可能被程序自己才知道的东西拒绝；这时诊断 `CacheBodyLoadFailed` 点名单位与原因，程序不交给运行。

**命中时原样重放警告**：缓存的存在不能被观察到，所以警告随记录存下，命中时按序输出（`warningsToReplay`），诊断的格式与过滤照常生效；指向别的单位的位置在重放时从那个库当前的拼写里解析。

- `--time-phases` 为每个单位记一条 `cache.<word>`（`outcomeName`），说明命中还是重编及原因，没有另设开关。
- 缓存只覆盖源码到图这一步：宏展开、优化与执行都是装载之后照常运行的遍，结果不进模块缓存。编译不读外部资源，所以除了源码与接口，缓存的键里没有别的。
- 标准库与前奏是普通单位；它们常装在只读的位置，运行时写不进，所以由安装步骤用同一个编译器预先生成它们的缓存，编译器的构建指纹一致，装好即命中（`host-and-install.cn.md` 第 6 节）。
- 检验：一张"改了什么必须失效、什么不得失效"的表，每行一个用例（改函数体不失效、改推出的资源失效、新放一个遮住原模块的同名文件失效、换编译器构建失效……）；同一批程序冷、热、关缓存各跑一次，输出与诊断逐字节相同；体的规范形用"读出来再编一遍字节相同"核对；试装被拒的单位照常从源码编、输出与冷运行相同。容器自身由 `test/tools/unitcache` 的检查程序读写核对。
