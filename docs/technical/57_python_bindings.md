# 57. Python 绑定：数组经 DLPack 进出（连续零拷贝）、诊断变成带位置的异常、`pip install` 能装

这里要的是"从 Python 里调用 Camel 模块的函数"这条采用路径：**在 Python 项目里用一部分 Camel**，
不是整体迁移。这一页记的是盘点、选定的最小端到端路径、实现、以及每一处结论的证据。

## 57.1 盘点：这一片之前，Python 侧能做什么

逐条都给了命令与逐字输出。基线提交是 `578d43f3b`（`origin/develop`）。

| 事项 | 基线状态 | 证据 |
|------|----------|------|
| `pip install` 的包 | 有包壳，没有可调用的东西 | `pypi/camel-lang/src/camel/__init__.py` 全文只有 `__version__` 与作者元数据 |
| CPython 扩展模块 | 没有 | `git ls-tree 578d43f3b -- bindings` 输出为空，`bindings/` 目录当时不存在 |
| 数组的 DLPack 通道 | **已有** | `kernel/include/camel/core/array/dlpack.h`、`kernel/core/array/dlpack.cpp` 的 `toDLPack` / `fromDLPack` |
| "按名字调用一个模块的导出函数"的 C++ 门 | **已有** | `DefinitionStore::libraryFunction`（`kernel/include/camel/runtime/definitions.h`），既有调用方是 `kernel/execute/camel_pass.cpp` |
| 从 Python 调用模块函数 | 没有 | 没有扩展模块，也没有任何 Python 侧代码引用 `libraryFunction` |
| 诊断/故障变成 Python 异常 | 没有 | 同上 |
| ONNX 方向的 py_bridge | 有，但方向相反 | `lib/python/` 是 Camel 调 Python / 导出 ONNX 用的桥，不是 Python 调 Camel |

缺口的位置很清楚，也不在 C API 上：**运行时的门已经有了**（`libraryFunction` + `NodeVMSchedPass`），
**DLPack 的两个方向已经有了**，pybind11 也不必用（它解决的是 C++ 类的绑定，这里要绑的是"一个
模块名 + 一个函数名 + 一组 slot"，CPython 的 C API 更直接）。缺的是**把它们接起来的那一层**：
一个宿主扩展模块、包侧的发现逻辑、诊断到异常的映射、以及打包时把扩展模块收进 `out/<tag>/python/`
与 wheel。

## 57.2 选定的最小端到端路径，以及每一跳在今天的现状

目标形态：一个 Python 脚本 `import camel`，`camel.load("rules.cml")`，把数组传进去，拿到结果数组。

| 跳 | 走什么 | 基线现状 | 现在 |
|----|--------|----------|------|
| 1. `import camel` | 包 `camel` | 只有元数据 | 包 + `_native.py` 找扩展模块 |
| 2. `camel.load("rules.cml")` | 新 `Context`（`EntryConfig` + `buildModuleSearchPaths`） | 无 | 有了；`.cml` 路径的父目录成为第一个模块根（`buildModuleSearchPaths` 不把入口目录算作根） |
| 3. 找函数 | `DefinitionStore::hostFunction`（泛型 `export func` 按宿主实参类型选实例）/ `libraryFunction`（其余） | 只有 C++ 调用方 | 有了；普通与泛型的 `export func` 都能调，见 57.7 |
| 4. 数组进 | `fromDLPack` + `mm::autoSpace()` | 已有 | 有了；这条路是零拷贝的（分配器是 `autoSpace` 时不 memcpy） |
| 5. 执行 | `NodeVMSchedPass::callGraph` | 已有 | 有了 |
| 6. 数组出 | `toDLPack` | 已有 | 有了（要求数组紧凑、元素类型是数值） |
| 7. 诊断/故障 | — | 无 | 变成带 `file:line:column` 的 Python 异常，见 57.5 |
| 8. 打包 | rollup 脚本 | 有脚本，无扩展模块 | 脚本额外收录 `out/<tag>/python/`；wheel 里是 `camel/.cmlenv/python/_camel*.so` |

不选的两条路，以及理由：

- **pybind11**：仓库里已经有它（`lib/python/`），但那一层要绑的是 C++ 类型；这里要绑的是
  模块名、函数名、一组 `slot_t`，用 `Python.h` 直接写反而少一层语义转换，也少一个"Python 版本与
  pybind11 版本"的组合。
- **先把 C API 抽成一个稳定的 C 头**：那是更大的工程（要定义 ABI、版本、生命周期），而这里要的是
  一条能走的路；现在的门是 `include/` 里已有的 C++ 接口，扩展模块直接编译在仓库里，不需要新的 ABI。

## 57.3 实现

- `bindings/python/module.cpp`：整个扩展模块。它用运行时的门（`Context`、`DefinitionStore::hostFunction`
  / `libraryFunction`、`NodeVMSchedPass`），把 Python 对象转成 `slot_t`，把结果转回 Python；`camel.load` 一次建一个
  进程级 `Context`，模块只编译一次。
- `bindings/python/CMakeLists.txt`：`find_package(Python3 ... Development.Module QUIET)`，没有
  Python 开发文件时**直接跳过**（不进 `out/<tag>/python/`，Python 侧的测试随之跳过），产物落在
  `build/python/_camel*.so`。
- `scripts/collect-out.js`：把 `_camel*` 收进 `out/<tag>/python/`，和 `libcamel` 并排。
- `pypi/camel-lang/src/camel/_native.py`：找扩展模块、预载 `libcamel`、并在包里带了完整安装时把
  `CAMEL_HOME` 指到 `camel/.cmlenv/`（`pip install` 之后不需要任何环境变量）。
- `pypi/camel-lang/src/camel/__init__.py`：`load`、`Module`、`Function`，以及把 DLPack capsule 变成
  `numpy.from_dlpack` 的鸭子类型包装（没有 NumPy 时把 capsule 原样给出）。

## 57.4 证据：零拷贝

同一个进程、同一个缓冲区，`in` 是调用前 Python 侧看到的地址，`out` 是调用返回的 capsule 里
`dl_tensor.data`：

```
zero-copy in:  in 0x737ac7188190 == out 0x737ac7188190, 4 f32, no copy
copy out:      in 0x737ac7188190 != out 0x737a6cfd9040, 4 f32, caller's buffer untouched
scalars:       energy = 30.0
numpy:         the array rules.identity returns points at 0x737a76e19d10 as well
```

`identity(xs)` 原样返回参数，所以它必须给出**同一个地址**；`scale(xs, k)` 自己建块，所以地址必须
不同，而调用方那块缓冲区必须没被写过。

"不拷贝"在时间上的形状是：**调用成本不随数组增长，拷贝成本随数组增长**。下面是同一个进程里
**单次调用的最小值**（抢占只会让单次调用变慢、不会变快，所以最小值是这件工作本身的成本，不随宿主
的调度漂移；`memmove` 是这次调用省掉的那一次拷贝，同样在本进程、同样这些字节上测；1/4/16/64 MiB
各取 200/60/20/10 次，使每一档的取样时长相近）：

```
size          pass-through (the binding)   memmove (a copy of the same bytes)
    1 MiB            9.4 us                   190.2 us
    4 MiB           11.0 us                   159.2 us
   16 MiB           11.6 us                   639.9 us
   64 MiB           11.9 us                  6305.0 us
therefore:    64 MiB by call 11.9 us, by copy 6305.0 us (10.6 GB/s), a factor of 530
```

（1 MiB 那格比 4 MiB 还慢，是本机反复出现的、尺寸自身的效应，不是负载：旧的 23 份均值读表里也有
7 份是同样的次序。推断与固定开销和大页/L3 驻留有关，未单独做实验。两次断言只看首尾两格。）

内存上的形状：连续 8 次返回，`identity` 的结果指向**同一块**，`scale` 的结果是 8 块。

```
memory:        8 results of a 4 MiB pass-through hold 4.0 MiB, 8 results of a 4 MiB copy hold 34.0 MiB
```

（4.0 MiB 是输入那块自己；34.0 MiB = 4.0 + 8×4.0 取整后的读数。）

数组进来的这条路只在分配器是 `mm::autoSpace()` 且张量紧凑连续时零拷贝（`kernel/core/array/dlpack.cpp` 的
`fromDLPack`）；非连续视图（带步长的切片、转置、反向轴）没有紧凑数组表示，复制一次进紧凑数组并把生产者
的内存立即交还，其余分配器同样 memcpy。扩展模块用的就是 `autoSpace()`。

## 57.5 诊断与故障 → Python 异常（逐字映射）

三种异常类型都是 `camel` 模块上的类：`CamelError` 是基类，`DiagnosticError` 是**编译期**
（加载/查找/转换参数）的问题，`FaultError` 是**运行期**的错误值。

| Camel 侧发生的事 | `type(e).__name__` | `e.name` | `e.code` | `e.file:line:column` | `e.message`（逐字） |
|---|---|---|---|---|---|
| 库里有未声明的名字 `missing_name` | `DiagnosticError` | `SemanticDiag::UnresolvedReference` | `0x0300000B` | `<...>/python_broken.cml:9:12` | `Unresolved reference: 'missing_name'.` |
| 函数参数个数不对 | `DiagnosticError` | `ArgumentCountMismatch` | 空 | 空（`:0:0`） | `scale takes 2 argument(s), 1 given` |
| 参数不是数组也不是 capsule | `DiagnosticError` | `ArgumentNotConvertible` | 空 | 空（`:0:0`） | `argument 1 of energy: a numeric array must offer __dlpack__ (NumPy, PyTorch, CuPy and JAX do), or be a DLPack capsule` |
| 数组的秩或 extent 与参数类型不符 | `DiagnosticError` | `ArgumentNotConvertible` | 空 | 空（`:0:0`） | `argument 1 of energy: its shape is [3, 4], but the parameter expects f32[]` |
| 泛型 `export func` 没有候选接得住（推不出类型参数、`when` 不满足、实参没有 Camel 类型） | `DiagnosticError` | `SemanticDiag::GenericArgumentsMismatch` / `SemanticDiag::WhenConditionUnmet` | `0x03000053` / `0x030001AC` | `<...>/python_generic.cml:<声明行>:<列>` | 编译期同一条诊断的 message（位置在声明处，因为没有调用表达式） |
| 模块没有这个导出 | `DiagnosticError` | `NoSuchExport` | 空 | 空（`:0:0`） | `'python_rules' exports no 'not_declared'` |
| 模块声明了但没 `export` | `DiagnosticError` | `FunctionNotExported` | 空 | 空（`:0:0`） | 运行时给的那句（`libraryFunction` 的 `problem`） |
| 模块找不到 | `DiagnosticError` | `LibraryUnavailable` | 空 | 空（`:0:0`） | 运行时给的那句 |
| `.cml` 路径不存在 | `FileNotFoundError` | — | — | — | `no Camel module at <path>` |
| `return error('RangeError', '...')` | `FaultError` | `RangeError`（错误值的 `kind`） | 空 | `python_rules.cml:36:15` | `the factor must not be negative` |
| 运行期故障（`RuntimeFault`） | `FaultError` | 故障的诊断名 | `0x04......` | 有位置时给出 | 故障的诊断消息 |

逐字的运行输出（测试脚本的原文）：

```
error value:   camel.FaultError name=RangeError at python_rules.cml:36:15
               message=the factor must not be negative
diagnostic:    camel.DiagnosticError name=SemanticDiag::UnresolvedReference code=0x0300000B at <work>/test/cases/bindings/python_broken.cml:9:12
               message=Unresolved reference: 'missing_name'.
absent name:   camel.DiagnosticError name=NoSuchExport: 'python_rules' exports no 'not_declared'
```

几点必须说清楚的：

- **位置是编译器给的，不是绑定拼的**。`SemanticDiag::UnresolvedReference` 的 `9:12` 来自
  `Diagnostic::range` 经 `resolveSourceRange` 解出来的行列，`str(e)` 里就是
  `<file>:<line>:<column>: error[<name>] (<code>): <message>`。
- **`e.code` 为空的那些不是 `Diagnostic`**。它们由绑定自己产生（查找失败、参数转换失败），没有
  诊断目录里的码；空的 `code` 是诚实的，不是丢字段。
- **`FaultError` 的位置来自错误值本身**：`T!` 的 `location` 字段是 `"file:line:column"`（`error(...)`
  构造处的调用位置）；如果错误值的 `location` 是一个算子的名字而不是位置，`e.line`/`e.column` 就是 `0`，
  这时 `str(e)` 里写的是那个名字，不编造位置。
- **诊断文本原样保留**在 `e.camel_text` 里，就是命令行 `camel` 会打印的那段（含源码上下文），
  便于 Python 侧直接转述。

## 57.6 `pip install`

打包这条路今天的现状是：已有的 `scripts/pypi-rollup.js` 会把 `out/<tag>/` 折进包、建 wheel、
改 tag、放到 `dist/pypi/`。这一片给它补了三件事，都是"在一台拿不到包索引的机器上也要成立"：

1. `CAMEL_PYPI_SKIP_BUILD=1`：只折 `out/<tag>/`、不重新构建（wheel 的内容本来就来自 `out/<tag>/`）。
2. 建 wheel 用 `build` 模块，没有它就用 `pip wheel --no-build-isolation`（离线机器装不上 `build`）。
3. 改 tag 不再用 `wheel tags`——wheel 0.45 已经删掉了那个命令行——改用仓库自己的
   `scripts/wheel_retag.py`（`zipfile` 重写 `*.dist-info/WHEEL` 的 `Tag:` 并改名）。
   顺带：每次 rollup 先清掉 `pypi/camel-lang/{build,dist}`，否则上一次失败留下的 `dist/*.whl`
   会被一起发布。

逐字命令与输出（参照主机，无网络）：

```sh
npm run build
CAMEL_PYPI_SKIP_BUILD=1 npm run pypi:rollup
```

```
[STEP] Retagging wheel(s): cp310-cp310-linux_x86_64
[DONE] Final wheel(s) in dist/pypi/: camel_lang-0.2.30-cp310-cp310-linux_x86_64.whl
-rw-rw-r-- 1 zjwei zjwei 12846898 camel_lang-0.2.30-cp310-cp310-linux_x86_64.whl
```

装它、用它（`--no-index` 是为了证明不需要网络；`--target` 只是为了不动那台机器的环境）：

```
$ python -m pip install --no-index --no-deps --target /tmp/camel-pkg dist/pypi/*.whl
Processing ./dist/pypi/camel_lang-0.2.30-cp310-cp310-linux_x86_64.whl
Installing collected packages: camel-lang
Successfully installed camel-lang-0.2.30
```

装完之后**不设任何环境变量**（连 `CAMEL_HOME` 都不设）跑 `examples/python/rules/basket.py`，
输出见 [examples/python/rules/README.md](../../examples/python/rules/README.md)：包把
`CAMEL_HOME` 指到自带的 `camel/.cmlenv/`，扩展模块与 `libcamel` 都在那里。

## 57.7 今天做不到的（边界，不是没实现完的语义）

- **泛型 `export func` 的调用**：宿主调用没有调用表达式可写类型实参，绑定按传入值的类型定下类型实参
  （`bool`、`int`、`float`、`str`，以及数值数组的元素类型与形状），运行时按模块的模板现场建实例，
  实例键同编译期同型实参的实例，已有就用（`docs/design/release/modules/units.cn.md` 7）；推不出类型参数
  或 `when` 不满足时在声明处报 `GenericArgumentsMismatch` / `WhenConditionUnmet` 同一条诊断。
  `DefinitionStore::libraryFunction` 那条门仍只认非泛型（它给算子定义找图，一个定义一张图）。

- **只有 CPU、单 lane 的数值数组**：`fromDLPack` 对非 `kDLCPU`、非 1 lane、未知 dtype 直接抛
  `std::invalid_argument`，绑定把这些原样报给 Python。元素类型是运行时命名的数值标量：`i8`、`i16`、
  `i32`、`i64`、`u8`、`u16`、`u32`、`u64`、`f16`、`bf16`、`f32`、`f64`、`bool`、`c64`、`c128`。
  连续张量零拷贝导入；非连续视图（`strides` 带空洞、转置、反向轴，或 `byte_offset` 指向首个元素）复制
  一次进紧凑数组，并且生产者的 deleter 在调用返回前恰好运行一次。导出方向仍要求运行时数组紧凑。
- **模块跑在 node VM 上**：扩展模块用的是运行时自己的门 `NodeVMSchedPass`，所以逐元素的工作是
  解释器速度（一个元素一次闭包调用）。Python 侧要挑遍、或者要 fvm/jit，今天没有门；这是取舍，
  不是语言语义。`examples/python/rules/README.md` 把这件事和实测数字一起写清楚了。
- **返回的 NumPy 数组是只读的**：DLPack 没有表达"别人这块内存可写"的字段，NumPy 因此把从
  capsule 导入的数组标成只读。要写就先 `.copy()`。
- **元素类型转换**：Python 的 `int`/`float`/`bool`/`str` 会按被调函数的形参转换，数组则要求 dtype
  与形参一致（`f32[]` 只收 float32）；不一致时报 `ArgumentNotConvertible`，不做隐式逐元素转换。
- **数组形状不转换**：导入后按参数 `ArrayType` 的秩与 extent 检查；`f32[...]` 接受任意秩，
  `f32[2, ...]` 至少一维且首维为 2，`f32[3]` 与 `f32[2, 3]` 的秩和 extent 必须相等。不符时报
  `ArgumentNotConvertible`，不做隐式 reshape 或截断；要改形状由 Camel 侧显式 `as` 或操作完成。
  非连续视图先复制成紧凑数组，再按这里的秩与 extent 检查；转置和反向轴按复制后的实际 shape
  接受或拒绝。

## 57.8 宿主回调：Python 可调用对象作函数实参

导出的函数形参写成函数类型时（`f: (x: int) => int`），Python 侧实参可以给一个可调用对象：

```python
rules.session.call("python_rules", "callback_sum", (lambda x: x + 1, 3))                   # 8
rules.session.call("python_rules", "callback_tail", (lambda x: x * 10, 4))                  # 40
rules.session.call("python_rules", "callback_text", (lambda s: s.upper() + "!", "camel"))   # "CAMEL!"
```

- **按形参的函数类型签名**：形参的声明类型就是回调的签名。资源泛型的函数类型（`(x: int) => int`
  没有写 `uses`）在边界按“全局”实例填实（`docs/design/release/reference/evaluation.cn.md`：
  宿主传入、没有声明资源的回调，填“全局”），所以它跨得过边界；普通与泛型的 `export func` 都能调
  （泛型按宿主实参的类型选实例，见 57.7），非泛型导出的行为不变。
- **值是 native 目标的函数值**：callable 变成 `Function::createNative` 造的函数值，目标是每次调用
  调一次 Python 可调用对象的入口；闭包只有一格，是绑定自己注册的 GC-traced 类型 `python::Callable`
  上的一个 `ForeignResourceObject`，资源里放着 callable 与声明签名。收集器顺着闭包的字段类型追踪它，
  值不在以后由资源的 deleter 取 GIL 放掉 Python 引用（`type.cpp` 的 `PyObjectType` 是同一形状）。
  类型只注册一次（`OtherTypeRegistry`、`TypeTable::internOther`）。
- **两个方向都用已有的转换**：实参按形参类型走 `toPython`（bool/int/float/string/array，以及它们
  组成的 tuple；array 是只读的 DLPack capsule），返回值按结果类型走 `convertArgument`（bool/int/
  float/string/array）。所以 `f32[]` 形参在 callable 里拿到 capsule，返回 capsule 也收得下。
- **调用点**：Camel 侧 `f(x)` 是 CALL 节点，callee 是 native 目标的值。node VM 对 native 目标不进
  激活：按 plan 在这个调用点的行把实参引用交给 callee（handoff），入口把实参看作借入、结果看作自有；
  入口返回后调用方给回那些引用（与 callee 帧对形参最后使用后做的一样），结果按普通调用落槽。尾调用
  位也按普通调用走（结果就是这个节点的值，不换激活）。今天只有 node VM 有这条路；fvm/jit/prl 没有
  （绑定跑的是 node VM）。
- **签名上的边界**：形参类型必须 `toPython` 造得出、结果类型必须 `convertArgument` 读得进（或为
  void）；带 `with` 形参、`var` 形参、rest 形参或 `constas` 的签名，以及泛型函数类型，都在参数转换处
  以 `ArgumentNotConvertible` 拒绝（`argument 1 of callback_sum: ...`）。
- **callable 抛异常**：这次调用在 Camel 调用点（`f(x)` 那一行）以运行期故障失败，和任何算子里的运行期
  故障走同一条路（`reportRuntimeFault`）：Python 侧收到 `camel.DiagnosticError`，名字
  `RuntimeDiag::RuntimeError`，码 `0x04000000`，位置是 `f(x)` 那一行，消息是
  `An error has occurred: the Python callback raised (<类名>: <文字>).`；Python 异常不原样重抛，也不被
  当成一个值接着跑。

## 57.9 跑测试

```sh
node scripts/test.js test/plans/feat/bindings/python_binding.plan.toml --jobs 8
```

三个条目：`python_binding.boundary`（fast）用 `ctypes` 拼 DLPack capsule，验生产者的 deleter、名称、
拒绝与复制；`python_binding.session`（slow）经绑定的 `Session` 调一个导出模块，验数组进出与
`__dlpack__`。session 条目也验回调：`callback_sum` 调 callable 两次、`callback_tail` 的尾调用位、
`callback_text` 的字符串进出、非 callable 的 `ArgumentNotConvertible`、callable 抛异常时的
`DiagnosticError`（`RuntimeDiag::RuntimeError`）。`python_generic.session`（slow）验泛型 `export func`
的宿主调用（见 57.7）。
没有 NumPy 的解释器也能跑：`ctypes` 那条路不依赖 NumPy，NumPy 只在可导入时额外验一遍
`__dlpack__`。没有 Python 开发文件、扩展模块没被构建出来时，`skip_unless` 直接跳过这些测试（不是失败）。

形状与复制视图的用例在 `test/plans/feat/bindings/python_shapes.plan.toml`（fast，一个条目），
可与上面的计划一起按目录跑或单独点名。
