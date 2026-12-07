# libcamel 的 pass 登记表：一个宏、两条表、四条登记

这一页把「pass 内核按谁装载登记」摊成可对照的形状：两条登记表各装什么、一个
`CAMEL_PASS_KERNEL` 宏怎样变成那两条表、四张生成表怎样被登记进生成物清单，以及
「比对影本少一块就会读成 stale」的证据链；最后一节是一次只读核查——两棵树里还有没有别的入口
能把 pass 送进登记表。

**页面性质**：对照页，不是读数页。里面每个数都注明来自哪条命令的输出、或者来自哪个文件的哪一行；
本页自己不产生新读数，也没有把任何一条测量重新做一遍。

**范围**：`src/kernel` 与 `src/stdlib/std` 两棵树里 C++ 侧的 pass 登记。模块自己的登记入口
（`.cmo` 的 `camel_module_create`、内建模块的 `load()`）在别处，第 6 节把它们列清楚，不与这里混算。

> 口径出处：`internal/work/release-0-3-0/libcamel-split-design.cn.md:39`（「55 处文件级
> `PassKernel` 常量」以及它并列的五类登记）、`:212`（施工口径：同一个宏、同一个生成器、同一条守护，
> 只是调用处不同；生成的表入库，构建时重新生成并与入库的那份比对）。

## 1. 两条登记表

| 表 | 收集根 | 表头 | 表源 | 谁调用 | 内核数 |
|---|---|---|---|---|---|
| `kernel` | `src/kernel` | `src/kernel/include/camel/execute/pass_kernels.kernel.generated.h` | `src/kernel/execute/pass_kernels.kernel.generated.cpp` | `camel::runtime::install()`（`src/kernel/runtime/install.cpp:21`） | 1 |
| `std_module` | `src/stdlib/std` | `src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.h` | `src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.cpp` | `GlobalsBuiltinModule::load()`（`src/stdlib/std/builtin/modules/globals.cpp:2238`） | 61 |

生成器自己报的读数（`node scripts/generate-pass-kernel-registry.mjs --check`，退出码 0）：

```
[pass-kernels] 1 kernel(s) from src/kernel (table 'kernel')
[pass-kernels] 61 kernel(s) from src/stdlib/std (table 'std_module')
[pass-kernels] 62 kernel(s) in 2 table(s)
[pass-kernels] every table in the tree matches the sources
```

两条表的边界按「谁装载」画，不按「内核属于谁」画：内核那条表由库的安装入口调，`std` 模块那条表
由模块自己的装载入口调。生成器里就是两张表的两条记录（`scripts/generate-pass-kernel-registry.mjs:45-63`），
`called` 字段各写一句调用处。

### 1.1 `kernel` 表：1 个内核

| 宏名 | URI | 位置 |
|---|---|---|
| `runPassKernel` | `"std:run"` | `src/kernel/execute/pass.cpp:2715` |

### 1.2 `std_module` 表：61 个内核，28 个文件

| 文件 | 数 | URI（宏所在行） |
|---|---|---|
| `src/stdlib/std/cml/cml.cpp` | 1 | 5502:`"std:cml"` |
| `src/stdlib/std/cpp/cpp_export.cpp` | 3 | 61:`"std:cpp"`、62:`"std:cpp::module_file"`、63:`"std:cpp::inspect"` |
| `src/stdlib/std/cxx/opt/defun/defunctionalize.cpp` | 1 | 1921:`"std:defunctionalize"` |
| `src/stdlib/std/cxx/opt/devirtualize/devirtualize.cpp` | 1 | 30:`"std:cxx::devirtualize"` |
| `src/stdlib/std/cxx/opt/generic/algebra.cpp` | 1 | 322:`"std:cxx::algebra"` |
| `src/stdlib/std/cxx/opt/generic/generic.cpp` | 4 | 2450:`"std:cxx::fold"`、2457:`"std:cxx::cse"`、2460:`"std:cxx::dce"`、2467:`"std:cxx::order"` |
| `src/stdlib/std/cxx/opt/inline/inline.cpp` | 4 | 51:`"std:cxx::inline"`、53:`"std:cxx::small"`、56:`"std:cxx::arm"`、59:`"std:cxx::hybrid"` |
| `src/stdlib/std/cxx/opt/opt/opt.cpp` | 2 | 76:`"std:opt"`、92:`"std:cxx::saturate"` |
| `src/stdlib/std/cxx/opt/specialize/specialize.cpp` | 1 | 30:`"std:cxx::specialize"` |
| `src/stdlib/std/fvm/bcdump.cpp` | 2 | 76:`"std:fvm::bytecode"`、77:`"std:fvm::linked_bytecode"` |
| `src/stdlib/std/fvm/fastvm.cpp` | 2 | 2010:`"std:fvm"`、2022:`"std:jit"` |
| `src/stdlib/std/fvm/jit/dump/asmdump.cpp` | 1 | 107:`"std:fvm::jit_asm"` |
| `src/stdlib/std/fvm/jit/dump/bindump.cpp` | 1 | 186:`"std:fvm::jit_bin"` |
| `src/stdlib/std/fvm/jit/dump/mirdump.cpp` | 2 | 136:`"std:fvm::jit_rmir"`、137:`"std:fvm::jit_mir"` |
| `src/stdlib/std/gc/gc_passes.cpp` | 14 | 260:`"std:gc::snapshot"`、261:`"std:gc::verify"`、262:`"std:gc::minor"`、263:`"std:gc::major"`、264:`"std:gc::config"`、265:`"std:gc::summary"`、266:`"std:gc::blocks"`、267:`"std:gc::views"`、268:`"std:gc::views_escape"`、269:`"std:gc::remembered_set"`、270:`"std:gc::foreign_resource"`、272:`"std:gc::poison"`、273:`"std:gc::tuple_members"`、275:`"std:gc::tuple_members_agree"` |
| `src/stdlib/std/gir/dot/graphviz.cpp` | 6 | 1019:`"std:gir"`、1020:`"std:rgir"`、1022:`"std:gir_regions"`、1025:`"std:rgir_regions"`、1028:`"std:agir"`、1031:`"std:argir"` |
| `src/stdlib/std/gir/json/gir.cpp` | 1 | 662:`"std:jgir"` |
| `src/stdlib/std/macro/macro.cpp` | 1 | 169:`"std:macro"` |
| `src/stdlib/std/nop/nop.cpp` | 1 | 26:`NopPass::kUri`（即 `"std:nop"`） |
| `src/stdlib/std/nvm/nodevm.cpp` | 1 | 1164:`"std:nvm"` |
| `src/stdlib/std/prl/taskflow.cpp` | 1 | 4235:`"std:prl"` |
| `src/stdlib/std/prl/tfdump.cpp` | 1 | 172:`"std:tfdump"` |
| `src/stdlib/std/profile/profile.cpp` | 1 | 282:`"std:profile"` |
| `src/stdlib/std/rulesets/rulesets.cpp` | 1 | 180:`"std:rulesets"` |
| `src/stdlib/std/selftest/params_test_passes.cpp` | 3 | 219:`"test:params"`、229:`"test:declared"`、237:`"test:invoke_twice"` |
| `src/stdlib/std/selftest/selftest_passes.cpp` | 2 | 49:`"std:arraytype"`、50:`"std:identitytype"` |
| `src/stdlib/std/stats/stats.cpp` | 1 | 167:`"std:stats"` |
| `src/stdlib/std/tns/topo_node_seq.cpp` | 1 | 221:`"std:topo_node_seq"` |

（28 行，合计 61；表里三个 `test:` URI 是自检遍，`std.cml` 不给它们写声明，所以第 4 节那份
59/59 的双射里没有它们。）

## 2. 一个宏怎样变成一条表：三段

**段一，宏。** `CAMEL_PASS_KERNEL(name, uri, ...)`（`src/kernel/include/camel/execute/pass/registration.h:194-200`）
展开成 `namespace camel::pass_kernels` 里的一个函数：

```cpp
void camelRegisterPass_<name>() { ::camel::execute::registerPassKernel(uri, ...); }
```

它只定义一个函数，**不构造任何对象**：宏写在哪个源文件的文件作用域都行，装载时不执行。
URI 后面跟着的参数就是 `registerPassKernel` 的重载参数（`make`、`readsTags`、参数检查），
所以一个拒绝参数的遍在宏里就写明，与对象写法能表达的一样多。

**段二，生成器。** `scripts/generate-pass-kernel-registry.mjs` 按表根扫 `.cpp`/`.h`，用
`^[ \t]*CAMEL_PASS_KERNEL\(` 收宏（:85-96），按名字排序，再写两个文件（`files()`，:117 起）：

- 头文件：每个宏一行声明 `void camelRegisterPass_<name>();`，外加 `kernelCount()`
  （:136，常量表达式，等于收集到的条数）与 `installAll()` 的声明；
- 源文件：`installAll()` 的定义，逐条调用那些注册函数，最后 `return kernelCount();`。

`--check`（:195-202）把将要写的内容与树里那份逐字节比，不一致退出 1，并说清是哪张表。
生成的文件带 `// clang-format off`：提交钩子只格式化改动行，而这里的内容由脚本产出，
格式化器一旦重排注释，`--check` 就会在一片没人编辑过的树上变红。

**段三，装载入口。** 两条表各有一个调用处，都在装载期：内核那条在
`src/kernel/runtime/install.cpp:14-31`（`std::call_once`，第二次调用不重复登记也不失败，
`-vv` 打一行 `runtime table: N kernel(s)`）；`std` 模块那条在
`src/stdlib/std/builtin/modules/globals.cpp:2224-2239`（同样 `std::call_once`，`-vv` 打一行
`std module table: N kernel(s)`）。两条表都不在库装载时执行，因此静态库只要编译进了这些内核，
就不会因为「没人按名字引用」而静默少登记。

**构建期再比一次。** `CMakeLists.txt:140-150` 把 `--check` 挂成 configure 期的目标
（`camel_pass_kernels_check`，排在 `camel_layout_blocks` 之前），所以「改了宏忘了重生成表」是构建失败，
不是一条悄悄不在表里的遍。

## 3. 四张表的登记，与比对影本的输入

四张生成表在生成物清单里各占一条（`scripts/generated-files.json:45-70`），`regenerate` 与 `check`
都指向同一个生成器：

| 文件 | `from` |
|---|---|
| `src/kernel/include/camel/execute/pass_kernels.kernel.generated.h` | `src/kernel` 下的 `CAMEL_PASS_KERNEL` 宏 |
| `src/kernel/execute/pass_kernels.kernel.generated.cpp` | 同上 |
| `src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.h` | `src/stdlib/std` 下的 `CAMEL_PASS_KERNEL` 宏 |
| `src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.cpp` | 同上 |

清单里带 `from` 的条目由 `scripts/check-generated.mjs` 在**输入影本**上重跑生成器、再逐字节比。
生成器要读两棵树，影本就得把这两棵树带上：`SHADOW_DIRS` 加 `path.join(SOURCE_ROOT, 'kernel')`
（`scripts/check-generated.mjs:89`），`SHADOW_FILES` 加 `scripts/generate-pass-kernel-registry.mjs`
（:99）。库那棵树不必另加——`LIBRARY_DIRS` 本来就整棵拷 `stdlib/`，`src/stdlib/std` 在里面。

### 3.1 不补影本输入会读成什么

`check-generated.mjs` 的读法是：生成器在影本里跑 → 它写出的文件与树里那份比 → 不等就报那个文件
**stale**。影本里没有 `src/kernel` 时，生成器收不到内核那 1 个宏：内核表的 `kernelCount()` 与
`installAll()` 都会少一条，于是内核表的两个文件被报成 stale。**这不止是少一份证据，是错报**——
树里的表与源码完全一致，红的意思是「有人在影本里删了一棵树」。

### 3.2 证据链

1. **影本复现**：按影本规则只放 `src/kernel` + `src/stdlib` + 生成器脚本，跑一遍生成器，
   四个文件与树里那份逐字节相同（SHA256 相等，见下）。
2. **四个文件的 SHA256**：

```
8b6116aa706b32157bae85e4b67dbafada10bf6de37f31b654efeec7c37ac319  src/kernel/include/camel/execute/pass_kernels.kernel.generated.h
62c528433c1fe75809e062df84dba807afc72d1c32fb659f26f59faaffa2cd8f  src/kernel/execute/pass_kernels.kernel.generated.cpp
afa8fa668954b3de8d53a593db05c0302fbbe9f5dcc791e96c980b3dd6abc678  src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.h
427f4ceed90dc38aa859b600cb9903669c06b15d170d872211694b36b64f4a5c  src/stdlib/std/builtin/modules/pass_kernels.std_module.generated.cpp
```

（这四行逐字节相等的比较是影本跑完当场比出来的；上表只是把那次比较的四个摘要照抄。）

3. **本机跑不了全量 `check-generated`**：它先跑 `docs/stdlib-reference.md` 那个生成器，而那个生成器
   要一棵建好的树（`--camel <path>` 指安装），没有就退出 2、整轮「没有比对可报」。所以第 1 步的
   影本复现是这一页能提供的最强证据，而不是全量绿。

## 4. 62 与设计里的 55

设计稿那句是「`src/stdlib/std` 下 55 处文件级的 `PassKernel` 常量」，读的是**逐行**扫
`const …PassKernel` 的结果。换成整文扫（名字与实参可以写在声明的下一行），`std` 那棵树是 **61**：
其中 6 个对象的声明把名字写在下一行，逐行扫只看见 `const …PassKernel`、看不见名字
（`scripts/check-pass-kernel-registrations.mjs` 的匹配式在整段文本上跑，正是为这 6 个）。
`std` 之外，内核那棵树还有 1 个（`std:run`），设计稿数的那棵树里没有它。

| 今天的宏位置 | 宏名 | URI | 旧写法里名字在 `const PassKernel` 的下一行 |
|---|---|---|---|
| `src/kernel/execute/pass.cpp:2715` | `runPassKernel` | `"std:run"` | 否（它不在设计稿数的那棵树里） |
| `src/stdlib/std/cxx/opt/generic/generic.cpp:2457` | `commonSubexpressionKernel` | `"std:cxx::cse"` | 是 |
| `src/stdlib/std/cxx/opt/inline/inline.cpp:51` | `inlineKernel` | `"std:cxx::inline"` | 是 |
| `src/stdlib/std/fvm/bcdump.cpp:77` | `linkedBytecodeDumpKernel` | `"std:fvm::linked_bytecode"` | 是 |
| `src/stdlib/std/gc/gc_passes.cpp:270` | `gcForeignResourceKernel` | `"std:gc::foreign_resource"` | 是 |
| `src/stdlib/std/gc/gc_passes.cpp:275` | `gcTupleMembersAgreeKernel` | `"std:gc::tuple_members_agree"` | 是 |
| `src/stdlib/std/gir/dot/graphviz.cpp:1020` | `rgirKernel` | `"std:rgir"` | 是 |

于是 55 + 6 + 1 = 62，与两张表的合计一致；差的这 7 个都有名有姓，不是别处漏掉的源码。
设计稿同一句的推论「它们全在 `std` 模块里，`libcamel` 本身一个也没有」不成立：内核里有 `std:run`。

两个守护读到这里：条目「装载时由对象登记」的计数是 0（`scripts/guards-baseline.json:10`、
`scripts/guards.mjs:96`），声明与内核的双射是 59/59（`test/tools/check-pass-declarations.mjs`，
59 条核心声明对 59 个内核，另有 7 条模块声明与 0 个别名）——后者口径上不含那三个 `test:` 自检遍。

## 5. 只读核查：还能把 pass 送进登记表的入口

两棵树里逐条查（`git grep -n 'registerPass'`、`'CAMEL_PASS_KERNEL'`、`'PassKernel'`、
`'registerModulePass'`，必要时读命中处上下文）：

| 位置 | 它做什么 | 会送 pass 进登记表吗 |
|---|---|---|
| `src/kernel/include/camel/execute/pass/registration.h:194-200` | 宏展开成一个注册函数 | **是**，62 个调用点，全被生成器收进两张表 |
| `src/kernel/execute/registration.cpp:13,20,27,36` | 四个 `registerPassKernel` 重载：填 `PassDescriptor`，转 `registerModulePass`（同文件 `:17,24,33,43`） | 是（落点）；本身不收内核 |
| `src/kernel/execute/pass.cpp:316,343` | `registerModulePass` 两个重载 → `filePassKernel`（`:262`） | 是（登记实现） |
| `src/kernel/execute/camel_pass.cpp:50`、`:100` | `registerCamelPass`：流水线点名一个 Camel 写的遍时，把它的泛型遍按 `module:function` 登记 | **是——第三处入口**；动态、按名字、不产生静态对象 |
| `src/kernel/execute/executor.cpp:70-83` | `kPassKernelRegistry` 与装载期静态对象 `installPassKernelRegistry`：装的是登记表的函数指针桥 | 否（桥，不是 pass） |
| `src/kernel/execute/executor.cpp:332-336` | 装载期静态对象 `installPassKernelLookup`：装查询槽 | 否（槽） |
| `src/kernel/execute/executor.cpp:90-98` | `installPassKernels`：把内核按上下文成批记进执行器 | 否（按上下文的拷贝，不新增登记） |
| `src/kernel/execute/pass.cpp:281,299` | `enumeratePassKernels`、`setPassKernelRegistry` | 否（枚举、装表） |
| `src/kernel/execute/pass.cpp:370,394` | `setPassKernelLookup`、`lookupPassKernel` | 否（查询） |
| `src/kernel/execute/pass_declarations.cpp` | 读 `.cml` 里的 pass 声明、经算符表认名字 | 否（该文件里 `registerModulePass`/`registerPassKernel`/`PassKernel` 都没有命中） |
| `src/stdlib/std/builtin/modules/globals.cpp:2224-2239` | `GlobalsBuiltinModule::load()`：调 `std_module::installAll()` | 是（`std` 表唯一的调用处） |
| `src/stdlib/std/builtin/modules/factories.cpp:17-28` | 装载期静态对象 `builtinModulesRegistered`：登记内建模块工厂 | 否（模块工厂；它是 `""` 模块能被找到的原因） |
| `src/stdlib/std/nvm/nodevm.cpp:1185-1189` | 装载期静态对象 `graphCallerInstalled`：装图调用槽 | 否（调用槽） |
| `src/kernel/execute/pass.cpp:2715` | 内核自己那一个宏 | 是（`kernel` 表唯一一条） |

**结论**：两棵树里能把 pass 送进登记表的，只有三类——宏（62 个，进两张表）、
`registerModulePass` 的实现与它的四个重载落点（收，不产），以及 `camel_pass.cpp:100` 那条
**按名字登记的动态入口**。第三类不产生静态对象、不来自任何 `.cpp` 的文件作用域，
所以它既不会被那 62 条宏收进去，也不会被「对象计数」那条守护看见：它登记的内核
来自模块源码，属模块自己的装载入口，表里不该有它。

另有四处**装载期静态对象**：`executor.cpp` 两处桥、`factories.cpp` 一处模块工厂、
`nodevm.cpp` 一处调用槽。它们都**不登记 pass**，但都在装载时构造并改一份进程级表。
如果口径要收紧到「库装载时零静态对象登记」，这四处要一起算进来；现在那条守护只数
`const PassKernel` 对象（`scripts/check-pass-kernel-registrations.mjs` 的匹配式），看不见它们。
守护属元层，本页不改它，只把这个口径差写在这里。

## 6. 两棵树之外的邻近登记，与本页没覆盖的读数

`src/kernel` 与 `src/stdlib/std` 之外，还有四类登记处，读这张表时要一起记住，但它们不在两条表里：

- **`.cmo` 模块的装载入口**：`src/kernel/core/module/dynamic.cpp:442` 取并调用模块导出的
  `camel_module_create`，模块在它的工厂里自己登记自己的 pass。
- **`camel_pass.cpp:100` 那条按名字登记的入口**（第 5 节查出来的第三处）：`registerCamelPass`
  （`src/kernel/execute/camel_pass.cpp:50`）在流水线点名一个 Camel 写的遍时，按
  `module:function` 登记。它不是漏登记——内核来自模块源码，属模块自己的装载入口——但它既不在
  两条表里、也不被「对象计数」看见；拆库后「一个编译器服务」的收口清单要逐项点名它，
  漏在清单外就没有第二个地方会提醒。
- **模块侧的 `registerModulePass` 调用**：`src/stdlib/graph/probe.cpp:81`、
  `src/stdlib/jit/src/module.cpp:56`、`src/stdlib/onnx/passes/export.cpp:882`、
  `src/stdlib/tensor/passes/fuse.cpp:271,284,287`、`src/stdlib/tiles/src/census.cpp:126`、
  `src/stdlib/tiles/src/region_pass.cpp:201`、
  `src/stdlib/tiles/src/region_test_pass.cpp:619,621,626,631,644,647,650`。
- **自检模块自己的遍**：`test/passes` 下 126 个文件级 `const PassKernel` 常量，随 `test.cmo`
  装载时构造。它们不在这 62 里，也不转宏：那是模块自己的装载入口那条活。

本页**没有**的读数：构建与计划的绿红。这一枝没有跑构建机，`BUILD_EXIT` 与
`modules` 目录里与登记/装载有关的那几例都还没有读数；上表里凡是「是/否」的判断都只来自读代码
（`git grep` 与命中处上下文），不是运行结果。

本页落在 `internal/` 下，因为审计那几列要写行号，而 `internal/` 之外的页不能按行引用源码
（`node scripts/check-doc-links.mjs --citations` 会拒）。这棵树的 `check-internal-lines`
在加本页之前读 **90644**、上限 **85000**，已经越过；加本页与索引之后读 **90890**。
那行红与本页无关，也不是本页能修的：它记的是整棵树的存量，本页只是把它照抄在这里，
免得读者以为这页是在一条干净的读数线上写的。
