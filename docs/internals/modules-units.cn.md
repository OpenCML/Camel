# 模块、编译单位与模块缓存

这一篇回答：模块在内核里是什么、导入怎样解析、内核与编译器怎样装载源码模块、编译单位产出什么、缓存怎样判定命中与失效。读者是改模块装载、导入解析、建图器单位边界或缓存格式的人。语言规则见 [`../modules/units.cn.md`](../design/modules/units.cn.md) 与 [`../modules/cache.cn.md`](../design/modules/cache.cn.md)。

## 1. 职责

一个文件是一个模块，导入不执行代码，依赖只有"模块 + 名字"（原则 14.1、14.2），所以编译单位可以是模块：编一个模块只依赖它自己与它导入的模块，一个库的编译结果被几个导入方共用没有可观察的差别（原则 14.3）。缓存要做到没变的东西不重编，且用不用缓存输出完全相同。

## 2. 边界与接口

- 模块对象：`src/kernel/include/camel/core/module/module.h#Module`、`src/kernel/include/camel/core/module/builtin.h#BuiltinModule`、`src/kernel/include/camel/core/module/userdef.h#UserDefinedModule`。
- 导入：`src/kernel/include/camel/core/context/context.h#Context`（`importModule`、`moduleAtPath`、`resolveModulePath`）；模块根次序 `src/kernel/include/camel/utils/install_layout.h#buildModuleSearchPaths`；`.cmo` 装载 `src/kernel/include/camel/core/module/dynamic.h#loadCmoModule`。
- 内核与编译器：`src/kernel/include/camel/core/module/source_loader.h#SourceModuleLoader`、`src/kernel/include/camel/core/module/compiler_service.h#CompilerService`；编译器一侧实现 `src/compile/src/module_source.cpp`。
- 缓存：`src/compile/include/camel/compile/cache/` 下的 `unit_cache.h`（容器、键、记录、开关）、`unit_body.h`、`unit_body_load.h`、`unit_link.h`、`unit_interface.h`、`unit_origins.h`；挂接点 `src/compile/src/gir/builder_cache.cpp`（`Builder::readUnitFromTheCache`、`Builder::loadUnitBodies`）；类型的稳定描述 `src/kernel/include/camel/core/type/stable.h`。命令行开关 `src/tools/camel-cli/cache_options.h`。

## 3. 不变式

1. 同一文件只装一次：`Context` 按规范化路径索引，正在编译的模块也在其中；互相导入的模块的声明在任何函数体被建之前就完整。
2. 一次导入只试一个名字；名字对导入者不指任何东西时报"未找到"，不变成路径去搜。先在导入者自己的目录找，再按模块根次序找，所以一个库的导入无论被谁导入都解析到同一处。
3. 找到文件却用不了（ABI 不符、缺符号）以那个原因结束，不退回同名的内建模块；只有没有文件时才查内建模块工厂表。静态部署只认已登记的模块。
4. `import` 不执行代码，装载只登记声明。
5. 内核不含解析器与编译器；有没有编译器只看 `CompilerService` 里有没有加载器，没有时 `UserDefinedModule` 报 `KernelHasNoCompiler`，不崩溃。
6. 单位之间的引用一律写"模块 + 限定名 + 重载签名 + 实参"；编号（图、类型、名字、算子）只在单位内有效。
7. 编译一个单位只读它导入的单位的接口，以及它用数字数组的运算符时读其运算符组的那个模块（`tensor`）的接口；产出不取决于另外哪些单位编过，也与线程调度无关。
8. 同键的泛型实例内容相同；装载时按键合并，内容不同则拒绝装载并点名键与两个单位。
9. 用不用缓存，输出与诊断逐字节相同；读缓存不抛出，读不懂就是未命中；试装过不了是一次未命中，单位从源码编。
10. 缓存只覆盖"源码到图"，键里除源码、导入单位的接口指纹、编译器构建指纹、图格式版本与影响前端的选项外没有别的。
11. 写缓存只在未命中时、后台线程、先写临时文件再原子改名；写不进去（只读目录、磁盘满）静默放弃；有错误的单位不写。能进产出的东西是封闭的（[`../modules/units.cn.md`](../design/modules/units.cn.md) 3.1），写不下的是缺陷，在单位交出产出时报。
12. 单位字节是规范形：读出再编一遍字节相同；读时先对照剩下的字节再用个数，截断或损坏的体被拒绝；类型一律按稳定描述写，不猜类型。

用例表"改了什么必须失效、什么不得失效"与"冷、热、关缓存输出相同"守 9、10；`test/tools/unitcache` 核对容器读写。

## 4. 模块与导入

`Module` 有名字、路径、导出的实体、`load()`，以及对每个导入层（`ImportLayer`：`All`、`Named`、`Ambient`）的可见实体。`BuiltinModule` 是 C++ 模块基类，`load()` 登记执行器工厂与实现事实（见 [operators.cn.md](operators.cn.md)）。`UserDefinedModule` 是 Camel 写的模块，`CompileStage` 依次为 `None`、`AST`、`GCT`、`Declared`、`Done`；同一模块可作为库编译（给算子定义图与库函数用）或作为以某函数为入口的程序编译（给 Camel 写的遍用）。一个 C++ 模块是 `.cml` 声明加 `.cmo` 实现，同属一个模块名（原则 8.8）。

`Context::importModule`：空名字是内建模块；相对写法按导入者自己的点分名字展开；路径依次在导入者目录、`-I` 根（命令行次序）、`CAMEL_PACKAGES`、标准库、可执行文件与安装根旁的 `stdlib` 中找；`.cmo` 经 `loadCmoModule` 核对 ABI 版本后创建（见 [values-memory.cn.md](values-memory.cn.md) 第 10 节），源文件交内核创建 `UserDefinedModule`。找不到的诊断列出搜过的每一处。

**导出视图**：模块留的是给导入方看的名字，实体不存这里——一个导出函数的图属于一个程序，在 `ProgramExports` 里。视图（`ProgramExports::ModuleExports` 里的 `ExportView`，随上下文的导出表存放）是"该上下文为该模块导出的名字，其后是模块自己、未被前者遮住的名字"，并带算子组索引（`group` 与 `group#k` 各自归哪几个名字）。一个上下文一张导出表、一个模块一个视图：`Builder::freezeDeclaredInterface` 在单位接口定稿时建一次，此后该上下文每导出一个名字追加一次；没有接口可定稿的 C++ 模块由该上下文的第一个读者建。`ProgramExports::forEachExportedEntity` 与 `exportedOperatorOverloads` 从这张视图读：每个名字先问这张表，落空再问模块自己的；上下文里的程序共用这张表，第二个程序看到的次序就是第一个程序留下的次序，也就是第二个程序单独编时它自己那张表建出的次序（`unitcache` 的两程序断言守）。`exportedEntity` 的单名合并查法不变。

**装载接口**：内核拥有 `UserDefinedModule`，读源码、建构造树、编进图是编译器的事，经 `SourceModuleLoader`：`attach` 给模块不透明的前端状态；声明与构造树阶段（读源码、建构造树、`declare`）；建图（入口程序、库、以某函数为入口的程序）；只读查询（导出函数、是否声明某函数、记号位置）；`encodeProgram` 把图写进运行时的程序，`definitionGraph` 取库函数的定义图。编译器连同遍声明的读取器作为 `CompilerService` 由 `camel_install_compiler` 发布，宿主经 `camel_install_compiler_provider` 交给内核，第一次需要编译 Camel 模块时才安装（见 [overview.cn.md](overview.cn.md)、[host-tools.cn.md](host-tools.cn.md)）。

## 5. 编译单位

编译单位是模块；互相导入的一组模块（导入图的一个强连通分量）一起编，算一个单位。产出：自己的顶层段、函数图与泛型实例；一份**接口**，含导出函数的签名（含推断的返回类型）、效应摘要、各声明函数的排布事实、结果事实（结果来自哪个形参、是不是新造的、分配什么）与原子事实（是否经直接调用传递地含 `atomic` 区）、传递用到的模块级值、泛型函数的函数体、资源声明与子句。**接口指纹**是接口内容的散列：库里函数体改了、接口没变，导入方的缓存与结果不受影响。

一个单位一个建图器（`src/compile/src/gir/builder.h#Builder`），交出产出就丢掉；资源推断与捕获这类不动点按单位求，被导入的部分读接口里的摘要。有错误的单位没有产出，导入它的单位在 `import` 处报 `ImportedModuleHasErrors`，自己的其余部分照常检查。单位按导入的拓扑次序编，互不相干的单位可并行，编号在单位内分配。**泛型实例归请求它的单位**，键是"模板身份 + 类型实参 + 常量实参"；运行时才定类型的实例（宿主按实参调泛型 `export func`、泛型遍施于 `main`）也进全程序的实例表，现场建实例需要编译器在进程里。

**装载与链接**，新编的与缓存来的走同一条路：按单位次序装载，被导入的先装；装一个单位是符号与类型驻留、按 URI 查算子并核对签名与语义键（对不上按失效处理）、常量解码、图放进图空间，与单位大小成线性，不解析不做类型检查；按键合并实例；建环境表（每个模块一张，不内联导入模块的表；直接调用写环境表键 `Builder::environmentKeysByGraph`，所以被调函数体换了图、调用方的图不动）；键里的签名是**声明签名**（函数声明写下的那个，函数体建造前取，`TopLevelDeclaration::declaredSignature`）：同一个函数在冷编（体已建、签名带推断的效应）和热编（体留给缓存命中、声明未建）里有同一个名字；图清单行（`ManifestFunction`）记的仍是建成签名。缓存体里按名引用的函数在编码前先建（`Builder::buildNamedFunctionTargets`；写入这份体的那次编译里它也是从源码建过的），名字指向的图进编码的根，所以名字落在有体的图上；顶层图由各单位顶层段拼成，出口是对入口模块 `main` 的一次调用。一个进程里一个单位只编一次、只装一次，被所有用到它的函数值共享。

**环境表**（`src/kernel/include/camel/runtime/env_table.h#EnvTable`）回答"图里写的这个名字，绑到哪张图"。函数值就是图、捕获的值与一张环境表，调用在链接时经表解析一次，此后走直接地址。

- 键是模块、限定名、重载签名，泛型实例再加类型实参与常量实参；值是一张图。表里只有顶层函数与泛型实例。lambda、变换的产物、运行时造的图由持有者直接持有；顶层 `let` 走捕获端口；类型、标签、模板、算子属于模块接口。
- 一个模块一张，造好就不变，由这个模块的函数值共用。它不抄导入模块的条目，只留一条到那张表的链接，查不到自己的条目时去问。
- 表的导入链接除了源码 `import` 写下的模块，还覆盖图按名引用到的每个模块：按名调用与静态区按名持有的函数值都算，一个名字就是引用表里的一项，不论节点是调用它还是把它当值（`GCGraph::forEachNamedReference`、`GraphDraft::forEachNamedReference` 是这两样的唯一遍历）。提交前重建表（`remapEnvTableGraphs`）逐张交付的图按它补链接，补到图自己读表的那张表：表里命名它的那一张，否则外层链上最近的那张，否则根表，这条规则只有一处（`enclosingTableBy`），`Program::enclosingTable` 与提交重建共用它；不是按值走到它的图所在的那张。所以改写把别的模块的名字带进图里时——包括外层链落在另一模块表里、按值无人可达的新图——图读表的那张表也解得开。同一次遍历（按名调用与按名持有的函数值一起）也是其余按名读图的读者：提交闭包在携带阶段、可达闭包（`walkFunctionGraphs`）与函数值比较（`sameUsedBindings`）都按图读表的那张表解名字，编译侧建表（`builder_env.cpp` 的导入链接与校验）按程序给图定的那张表解；编译草稿自己只存节点的按名调用，它的静态函数值按值持有，键在编码时由环境行生成，所在模块已由源码导入链接。
- 换掉一个函数的实现得到一张新表，持旧表的函数值照旧执行旧图，调用它的图也不用改。这正是按单位编译与缓存能成立的原因：换一个函数体，不牵动调用方的图。
- 运行时比较两个函数值（`Function::equals`）看三样：同一张图、捕获相等、这张图用到的名字（按名调用与按名持有的函数值，`GCGraph::forEachNamedReference` 一处遍历）在两张表里绑得相同（`sameUsedBindings`）。只比图不够，同一张图配两张表是两个程序版本；要求整张表相同又太严，换掉一个它没用到的函数不该让它变成另一个值。这是实现内部的比较，语言里函数值不能比较。
- 表与图一起在图空间里，由函数值、表、图之间的可达性决定去留（见 [values-memory.cn.md](values-memory.cn.md) 第 8 节）。

## 6. 模块缓存

**容器与键**：一个单位一份文件，在源文件旁 `__cmc__/<模块名>.cmc`；`--cache-dir` 时写到 `<目录>/<文件名>-<路径散列八位十六进制>.cmc`，也是先查的地方——根里没有这个单位的容器时再读源文件旁那份，只读不写，键照核，不符就从源码重编并写进根里（`--cache-root-only` 关掉这次回读，只认根）。互相导入的几个模块编成一个单位时，文件放在第一个成员旁，其余成员各放一个只写"属于哪个单位"的小条目。容器 `CAMELCMC`（`kFormatVersion`）含魔数与版本、文本头、二进制记录（`CAMELCMR`，`kRecordVersion`；字段按固定次序，字符串是 u32 长度前缀，布尔与标志是一字节的 0/1，末尾不留多余字节）、单位字节。头里的键 `UnitCacheKeys`：源文件路径、大小与修改时间（内容散列只在这些变了时才算）；`importsFingerprint`，即编译时读过的各单位的接口指纹，含排布事实，读过的比直接导入的多（对命名类型做运算读类型声明模块，实例化导入的模板读模板所在模块，用数字数组的运算符读写其运算符模块），C++ 模块按"模块名 + 路径"进键；`compilerFingerprint`（`build-info.json`：修订号、未提交改动、源码指纹、构建选项）；`graphFormatVersion` 与 `optionsHash`。记录 `UnitRecord` 含单位名、`interfaceFingerprint` 与 `declaredInterfaceFingerprint`（命中时与现从源码得出的声明接口比，一致才说明缓存对着这份声明编）、图个数、每个声明函数图的效应 `UnitGraphEffect`（命中时先于任何调用方函数体的建造套回声明，使调用方所见与冷编译相同）、规则的 `Match` 形状（`shapes`：规则名、限定名、所属模块、是否泛型与各字段的名字、种类与类型的稳定描述，命中时先装进上下文的规则形状表）、泛型实例键、编译期警告。读 `readUnitCache` 的答案是 `UnitCacheOutcome`（`Hit`、`RecordOnly`、`Disabled`、`NoFile`、`Unreadable`、`BadMagic`、`BadVersion`、`KeyMismatch`、`KeyUnavailable`）；写 `writeUnitCache` 之前先问 `containerWouldBeReadBack`。一次运行把读过的容器留成映像（`UnitCacheImages`，上下文状态 `Context::unitCacheImages`，该上下文编的每个程序里的单位建图器与编码器共用）：一次读里键照样全核，容器的字节与头字段读一次，记录与体各解一次；`--time-phases` 计 `cache.record.reads`（物理读一次一个容器）、`cache.record.decoded`（记录解一次）、`cache.body.decoded`（体解一次）；写成功后写方丢掉该源的映像（`forget`），下次读重新打开文件；盘上那份若已逐字节是这次要写的（头、记录、体相同），不重写、映像不动、文件时间也不动。声明最终从源码建（记录与声明行都没接住）时，按最近一次拒绝的阶段计 `cache.source.<why>`（`keymismatch`、`unreadable`、`facts`、`rows`），正常命中与没有容器的首编不计；`cache.miss.<stage>.<reason>` 仍计每一次拒绝。两个上下文各有各的映像，一个上下文的写只动它自己的映像。

**不缓存**：入口模块与入口所在的单位（`unitIsCacheable`）；`--no-cache` 同时关读与写，不设环境变量，在第一个模块装载之前取出；读源码的工具（`--verify-ops`、`inspect`）。

**单位字节** `UnitBody`（`CAMELCMB`，`kBodyVersion`）：接口字节（`CAMELCMI`，导出函数图按"模块 + 限定名 + 签名"排成规范次序，其后是导出的泛型模板：名字、重载序号、声明签名、按名解析后的声明散列，以及它的名字够到的接口事实）、两段图（段 0 是单位声明的函数图，按声明次序；段 1 是单位建的泛型实例图，按实例键的次序，每张带实例键与它清单行打印的身份：模板基名与名字空间的各段、实例名与限定名、签名与封闭签名）、类型稳定表、算子 URI 表、源码位置表。图的编号只在本单位与它所在的段里有意义：图在本单位的下标是"段 + 段内序号"，段内从 0 连续编号，一个单位至多这两段。被调表与算子 URI 表把图系到程序上，都不写程序里的编号：被调表按名字调用写环境表键，引用本单位的图写它的段加段内序号，引用别的单位的图写那个单位的模块键加它声明图的序号（别的单位的实例经全程序实例表按名字引用，不进被调表，所以外部被调总在段 0），装载时 `resolveUnitBody` 对着已装载的单位表解析：声明图落到基号加序号，实例图落到实例表给它的程序图号；算子 URI 表按块里算子节点的引用次序写 URI，节点写该表的局部编号，读者对每项 `lookup` 成本程序的算子编号，未登记就拒绝，所以命中时按声明装好的记录读图，不依赖写下这一体时的进程编号。类型稳定表按内容描述类型（命名类型写"声明它的模块 + 限定名 + 类型实参"），读者对每项 `internStableType`，命名类型对着本程序里那个模块的声明解析，不在、对不上就拒绝；模块自己的类型由模块登记 `encode`/`decode`，没给出这两样的类型不能登记。位置表的文件写成模块身份而非主机路径，命中后诊断位置与冷编译相同。记录不带体（`hasBody` 假、`functionGraphs` 0）时没有这两段：行按签名层事实声明，体在第一次用到时按源位置取（见下「记录 5 的签名层行」）；函数行全按事实声明、声明图全建好的单位才写带体记录，函数行留在文本里（规则的两侧函数、带条件的函数、带默认值的函数）或只声明不带体的单位写只声明不带体的记录。图写在图里的嵌套图（lambda、闭包体、分支臂、嵌套声明、函数体里建的泛型实例）随属主写进体：每张图记录带它写入的图的表（按源图写入的次序），嵌套图各有自己的块与被调表，可再带更深的嵌套图；编号按前序接在两段之后（属主是单位内图号，被调写段 2 加属主加序号）。一张图保留自己的捕获端口，不因被当函数值还是直接调用而改形（体版本 16 起；直接调用按上下文实参把捕获值交给这些端口，函数值的 BIND 只交捕获值）：持有它的 BIND 按捕获端口次序交值、记录别的不写，体在图的封闭类型（块 3.3）里带捕获的类型与次序；捕顶层值按声明身份（模块身份加值的名字，`declarationIdentityText`）写捕获名，不写程序里显示的模块名（`lib::bias`）：两个同名模块各有一个 `bias` 时缓存体里是两个名字，读者按模块身份在程序单位里一次查表，报错仍显示模块名。嵌套图上捕的值不按名解析、仍写原名字。静态区里函数型常量（块 3.4 的 tag 7）按名字写它的环境表键与封闭类型：函数值由名字（`Function::nameSym()`）写，图块的引用表有一条同键的按名静态项，tag 7 记该项的下标，装载时按目标程序的环境表键解析；一个单位的函数值因此可以指另一个单位的图。键的签名是声明签名，与清单行的建成签名不同；读者在编码前把缓存体按名指向的单位函数建好并放进编码根（`buildNamedFunctionTargets`），名字因此不会落到空声明图或写键时未建、建后改名的函数上。只有没有名字的函数值（lambda、嵌套图、变换产物、运行时建的图）按值写它引用的图，不带捕获：封闭类型下标写 0，封闭非空由编码拒绝（带捕获的函数值是建出它的节点，不是常量）。宏的函数体是带标记的普通图，与别的图一样写进单位、命中后照读。被调表按名调用所指的泛型实例若由别的单位请求，体也把它当本单位的实例图带上（实例表按键共享同一张图），只装本单位的程序里这个名字也能落地。图块还写图的声明事实（`GCGraph::declarationFacts()` 的集合）：每条按标签键的身份与显示名、值的内容（单元、标志、整数、浮点、符号、图引用、元组）写，值里引用的图写成本单位的图或单位根，别的单位的图写成目标程序环境表的键，读者在自己的进程里重建集合（尚未绑定的目标取环境表给它的图号），所以命中后读到的声明事实与冷编译相同（试装没有环境表，按表键命名的图留空名，由命中后的装载命名；`declaration_tags`、`declaration_tag_names`、`rule_of` 读的就是它）；图块版本 3.6（3.5 的静态区可带枚举值、空槽先写再问类型；3.4 及以前写的是写体进程的集合号，读者进程里没有那个集合）。

**命中**：建图器在每个单位被编出的那一处问缓存，一个程序自己编的程序（`compileAsProgram`）用上下文的同一个建图器，不读不写；它声明的单位若在上下文里是命中或已由上下文建过，就沿用上下文里的声明与单位，命中单位的声明与体随上下文带过来：单位按自己的树声明（记录声明过的单位，树里只有声明），函数声明图是占位图，体在编码时由 `encodeOwnProgramRoots` 装到声明的号上，本程序不读记录，也不写；先排除入口、有错误的、没有源码路径的、导入单位接口未算出的。键都对且体可装载（`unitBodyLoadable`）答 `Hit`，之后核对：体属于这个单位；记录里的两个指纹对得上；效应能套到声明上；**试装**（`trialLoadCachedBody`）在空程序里用真正的装载器把图块装一遍；源码位置能还原。都过了才采纳，函数体不再从源码建。真正装载在程序的图编码进运行时程序之后，`linkUnitBodyIntoProgram` 把图块装进程序、被调落到号、导出填成程序里的号，成功后记进 `LoadedUnits`；这一步仍被拒时诊断 `CacheBodyLoadFailed` 点名单位与原因，程序不交给运行。载入的体里按名指向某个实例图的函数值，落到这次装载为那个实例排的程序图号上：清单行记的是构建时已持有的实例，缓存命中带来的实例随体一起到、行在装载之后才登记，所以装载自己把实例键对到它们排的号（`Builder::loadUnitBodies` 按两种编号装载时都读这张表），值等到装载后的填充再解析。装载把体装进声明图原有的号；编码时按名写的引用（直接调用、BIND 目标、函数常量、构建记录的依赖）不持有图，运行时按环境表键取那个号上的图，所以装载后没有要改指的按值引用；按值引用只指向本程序自己编码的图（lambda、嵌套图、规则标签）。命中单位顶层函数的声明图是根图的声明归属（`subGraphs`，角色 0 的按值项）：它按图号指声明，体装上后 `bindLoadedDeclarations` 只对刚装的那几个号、只看根图的清单，把指向这些号的声明归属项指到程序现持有在该号上的体（不动任何引用）；别的模块的顶层声明归各自的表持有，根图只该列本模块的声明，这一步随那份清单的收窄一起去掉。入口程序的编码因此自检：按值引用指向命中留下的占位声明图的条数为 0（`GIREncode` 的 `GUARD`，报告持有图、角色与目标声明）；声明归属指到占位声明的条数单独计数。记录里的规则形状在按记录从事实声明单位时（`declareUnitFromCatalogueFacts`）先装进上下文的规则形状表（`RuleMatchTable`，上下文状态 `compile.rule_match_shapes`）：字段类型按记录的类型上下文读，读不回的项不装进表、留给规则自己的文本；`Match<rule>` 的建造因此不读规则文本。形状表属于上下文，解析把每条规则的形状交给解析它的那个上下文的表（`parse::ast::Builder::ruleMatchSink`、`CamelParser::setRuleMatchSink`），进程里没有全局的形状表，两个上下文互不可见。命中时警告原样重放（`warningsToReplay`）；`--time-phases` 为每个单位记一条 `cache.<word>`。标准库与前奏是普通单位，由安装步骤预生成缓存（见 [host-tools.cn.md](host-tools.cn.md)）。

**未命中查名的一次问**：导出表给查名留了一个未命中钩子（`src/kernel/include/camel/core/module/module.h#ProgramExports::setMissingHook`）：`exportedEntity`、`exportedOperatorOverloads` 找不到名字或算子组时，先把模块与名字（算子组名）交给它，再查一次；导入名的合并只缓存非空结果，算子组向各导入模块现查，所以一次查名不会在表里留下未命中的缓存。类型不走这张表（类型是模块自己的 `exportedTypeNS`），所以导出表还有一个类型钩子（`ProgramExports::setMissingTypeHook`）：`Module::getImportedType` 从导入绑定的模块读类型落空时，把那个模块与引用交给它再读一次；按记录事实声明单位时，类型表里的名字由 `Builder::stableTypeContext` 的命名查找读，落空时也先问这一次、再读那个单位自己的类型一次。名字表也留了同一个钩子（`NameTable::setMissingHook`，`src/compile/src/name_table.cpp#exportAnswer`）：一个模块的导出集答不出一个名字时先问一次再答；`importedRow`、`headAnswer` 与前奏行都经这次读，查名处不改。建图器在按记录声明单位之前把 `Builder::ensurePending`（`src/compile/src/gir/builder_cache.cpp`）装在这三处；它是记录里没有事实的行被查到时建出声明的唯一入口，三处查名都经它，查名处不各写一遍。钩子只持建图器的弱引用：编译会话结束之后没有建图器，钩子找不到它。

**记录 5 的签名层行**：记录 5 的声明行把声明本身写全，命中凭行声明、不解析源码；本体（函数体、规则体、遍体、类型函数体、常量值）不在记录里，在第一次实例化（泛型函数、算子规则、遍、规则）或第一次编译期求值（类型函数、常量）时按行的源位置取回。行按声明种类写的字段：

- 泛型函数（`kind=generic`）：`sig`（开口签名在单位类型表里的下标，类型变量按头里写的名字）、有程序内命名类型时的 `sigctx=1`、`typeparams`（头里写的类型变量名，逗号分隔；头里一个也没写时是 `-`，如资源泛型的 `count`）、有默认值时 `def`、有条件时 `when`（条件文字的十六进制）与 `whenroot`（0/1）。
- 类型函数（`kind=type`）：`typeparams`（非值参数的名字，或 `-`）、`vparams`（值参数，`index:name:typeIndex` 后面接常量默认值 `i64:n` 或 `b:0|1`；`index` 是它在全部参数里的位置）、`tfmode`（`provided`：模块回答，`source`：声明写出体）、有条件时 `when`/`whenroot`。
- 算子与遍：原有 `uri`/`sig`/`arity`/`with` 等之外，`typeparams`（头里的类型变量名）与 `when`/`whenroot`。
- 函数（`kind=function`）：原有 `sig` 等事实照旧；记录不带体的单位（prelude、types）的函数行也按签名层事实声明，体在第一次调用时按源位置取回；记录带体的单位命中时把记录里的函数图装到声明上，不取源。

条件是「这一行在什么条件下适用」的事实：泛型函数与类型的条件 `whenroot=0`，算子适用性的条件 `whenroot=1`（`WhenClause::appliesToRootFunction`），标签行的条件 `whenroot=0`。

读侧只有一条路：行有签名层事实 → 按行声明（泛型函数建 `DECL` 与无本体的 `FUNC` 节点、模板的签名层，由 `registerGenericTemplates` 建模板；类型表项；算子、遍、规则的表项与形状）；第一次要体时按行记的 `slice` 取回那一个声明、解析、降到单位的树里，只检查那一个体（不重查整棵单位的树），再把体挂到已声明的节点上。命中时任一行缺了签名层事实，整条记录不命中、整个单位回源码编，不逐行回源、不部分声明。签名里带**延迟类型函数应用**（`TypeCallType` 在 `TypeFunctionType` 上，如 `WithElement<A, T>`、`ElementOf<A>`、`FoldItem<T>`、`RowsOf<T>`）的行今天写不出签名层：稳定类型语法（`src/kernel/core/type/stable.cpp`）没有这样的 tag，这些行仍是「待解析的行」（prelude 的 15 个算子行、`fold` 两行、`lift` 一行）；加 tag 与按第一次求值取类型函数体是同一段工作。`load=1` 的五个规则单元（`jvp`、`transpose`、`vmap`、`int8`、`probe_missing`）按行的 `load` 整单元回源，是过渡例外；它们的行在记录 5 也把签名层事实写全，最后一步改成同一条路并删掉 `load` 分流。

**待解析的行**：记录里没有事实的声明行不由记录声明，留在待解析存储里（`Builder::pendingUnits_`）按行自己的文本按需建：泛型函数、没有类型事实的类型（带参数的类型别名）、类型由推出事实记下的值、没有完整规则事实的算子、`pass`、没有完整签名事实的函数与带条件的函数。行按源文件里的跨度次序存，带记录里的跨度、命名空间与 `using`，还带它声明的行间关系：正文点到的声明名（`deps`）、正文调用的算子名（`calls`）、`#impl` 写的核名（`kernels`），以及它所属的规则声明（`rule`）与生成的侧别（`side`，`lhs`/`rhs`/`when`）。每行还带声明所在切片的起止（`slice`）：写记录时从语法树记下（函数行的跨度只到函数头，切片到整个声明的末尾），读回按记下的起止切，不在读回时按空白、注释或 `sync` 猜。第一次有查名问到该行持有的名字时，`Builder::ensurePending` 把这个名字那一组的待解析行一起读（一个单位的源码只读一次）；一组由 `cataloguePendingGroup` 按行字段（关系、跨度、种类）闭合，不扫行的正文：按行解析出声明片（`parseCatalogueSlices`），把片降到单位自己的树里（`gct::Builder::buildSlicesInto`，树与其中的节点属于单位），就地重读名字表（`rebuildNamesInPlace`，表对象不换，查名手里那张表还是它），用读记录时留下的声明检查查一遍这棵树，再由 `declareUnitNodes` 读这棵树的声明并导出——与源码路径的声明是同一段代码。一个名字的查问把待解析的行全读、全声明（重载组整体，行与行互相点名）。单位的声明照记录里的事实路声明（没有解析、`gct`、`declare` 行），声明接口先按记录里那个冻结（`pendingDeclaredInterfaces_`）；要跟着声明读的行（带体记录的函数行、与事实行同名的待解析行）不等到第一次查名：按记录从事实声明单位时先按查名要读的同一组把它们解析一遍，AST 留在手里，`declareModule` 读出这些名字时 `ensurePending` 把留着的 AST 直接降到树里，同一个声明片只解析一次；解析不通就在单位声明之前按记录拒绝、单位走源码，被丢掉的解析把已经登记的规则头退回解析之前（`dropRuleHeadsFrom`）。其余待解析的行在第一次查名时读。按需读不在命中单位的 `parse`/`gct`/`declare`/`check` 行里：它记一条 `cache.pending <单位>` 相位（行解析是它的 `cache.pending.parse <单位>`），并记 `cache.pending.units 1`、`cache.pending.rows <行数>`、`cache.pending.templates <泛型行数>`；取记录时先对单位的源码核一次（`recordProblem` 的源码核对）：读一次源码（命中时就是这一读，待解析的行与求值要的体都用它），核对容器头里的源码内容散列，以及每一行要从源码读的行的跨度、切片、文本散列、作用域（`planCatalogueSlices`）；任一行对不上整条记录不采纳，按 `cache.miss.read.badrecord` 与 `cache.source.badrecord` 记，建图日志点名哪一行、哪一项，单位按源码声明并编译，结果与没有记录时相同。采纳之后待解析的行或求值的体再读不回来只剩读侧的缺陷：调试构建断言，记录被丢掉（容器删掉，写侧随后重写），按停下的那一步记一条 `cache.miss.<stage>.badrecord`，原因在建图日志里。带其他类待解析行的单位照旧从它的行回读或源码声明，`--time-phases` 的未命中按该单位的行类记一条 `cache.miss.facts.pending-<kind>`，`kind` 取 `function-body`、`value`、`operator`、`pass`、`generic`、`type` 中按此序最先的一类。

## 7. 与相邻组件

[overview.cn.md](overview.cn.md)、[frontend.cn.md](frontend.cn.md)（建图器、泛型实例、按单位诊断）、[graph-store.cn.md](graph-store.cn.md)（冻结图块格式）、[operators.cn.md](operators.cn.md)、[values-memory.cn.md](values-memory.cn.md)、[host-tools.cn.md](host-tools.cn.md)；设计出处 [`../design-principles.cn.md`](../design-principles.cn.md) 第 8.8、14.1–14.3 节、[`../modules/units.cn.md`](../design/modules/units.cn.md)、[`../modules/cache.cn.md`](../design/modules/cache.cn.md)。
