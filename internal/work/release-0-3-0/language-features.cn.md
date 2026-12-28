# 0.3.0 语言特性清单

负责人 12-05 定：讨论过的所有语言特性都要在 0.3.0 发布时落地并整理干净；0.4.0 的主题是标准库与 AI 技术栈全栈领域库适配，语言内核的改动都在 0.3.0。这一页是"讨论过的语言特性"的清单，由两份只读盘点合成：一份从原则、语言参考、教程与诊断目录出发，一份从设计文档组、事项、待办卡、路线图与决策者的讨论笔记出发。代码以 integration 1ab7b85107 为准，读到代码行才下结论。

图例：全 = 已实现；部 = 部分实现（语法在，某条语义承诺未兑现或有缺口）；无 = 未实现；待 = 未定稿或待裁定；? = 未核实。

## 总数

68 项（同族已合并）：12-23 按尖重核为已实现 48、部分 15、未实现 4、待定或提案 1、未核实 0；较 12-21 重核（48/15/4/1/0）总数相同，状态移动是 #42 装饰器 无→全、#63 驻留执行 全→无。逐项见 12-23 节，12-05 与 12-21 两节保留为历史。语法面基本都在；缺口集中在执行与效应的语义承诺、类型与数值、泛型函数值与编译单位、规则与图编辑线、变换与遍线。标准库普通函数与领域库（张量、nn、onnx、tiles 的算子与调度、训练基础设施、`Device<T>` 常驻整步、`#shard`、`net`/`http`/`Frame`/`schema`、流的窗口函数）归 0.4.0，不在此表。

## 一、执行与效应

| # | 特性 | 出处 | 现状 | 缺什么 |
|---|---|---|---|---|
| 1 | `each`/`find`/`race` 表达式与 `EACH` 节点 | 原则 3.6；repetition | 部 | 轮次写资源被降成有序 `LOOP`（`builder_control.cpp:2740–2795`），提交检查一律拒 `EACH` 体里的写（`resources.cpp:2771–2800`）；`race` 按下标取首，不是按完成；`prl` 上无真并发 |
| 2 | 推导式只降 `EACH`，库的重复用 Camel 写，删 `unordered_*` | 原则 3.6；repetition | 部 | 推导式与 map/filter/fold 已收（ee1dee4fe1）；`para.cml:7–40` 仍有 `unordered_foreach`/`unordered_reduce` |
| 3 | `first_of`；`find`/`any`/`all` 用 `find for` 写 | 原则 3.6、3.3 | 无 | 全仓无 `first_of`；`array.cml:100–136` 用有序 `loop … while` |
| 4 | `cancellable` 与被放弃的轮的取消 | 原则 3.3；io-concurrency 2.4 | 无 | 修饰词、取消协议、与 `race` 联动 |
| 5 | 流的 `merge`、显式不确定性 `nondeterministic` | io-concurrency 3.3；原则 7.6 | 无 | `stream.cml` 无 `merge`；标签在、库里没人用 |
| 6 | `atomic` 块、`exclusive`、`Ref` 原子操作 | 原则 3.3；concurrency | 部 | 主体在（`builder_atomic.cpp`、`atomic_locks.cpp`、`state.cml:63–80`）；因第 1 项，写资源的 `each` 体里用不上；`prl` 取锁、内联后锁保留未验收 |
| 7 | 资源修饰词（`unordered idempotent overwriting readonly observed exclusive`）| 原则 3.3；effects | 全 | — |
| 8 | `uses`/`uses var`/`pure`/`panic` 与推断；纯度写在签名里 | 原则 3.3 | 部 | 156 处 `/// @pure` 注释，签名写 `pure` 的 2 处，纯度来自 C++ 注册表 |
| 9 | `sync` 块 | 原则 3.4 | 全 | — |
| 10 | 故障沿依赖传播，不依赖故障的计算照常执行 | 原则 3.9 | 无 | 运行时是 C++ 异常，立即展开（`nodevm.cpp:882–909`）；四个后端的执行层都要改 |
| 11 | 不终止与故障同一谓词 | 原则 3.4 | 部 | `effects.cpp:88–97` 对 `Loop` 与经函数值的 `Call` 一律记 `mayFault`，有界循环未精化 |
| 12 | `println` 交回 `void`，观察走 `debug::print`/`debug::channel` | 原则 3.1 | 无 | `prelude.cml:857` 仍交回实参；无 `debug` 模块；约 120 处语料依赖返回值；语言参考 04 已写成现行（超前） |
| 13 | 模块顶层不得有外部写 | 原则 3.5、10.1 | 无 | 顶层初始化器在 `main` 前执行并输出，`module_root::root.values*` 钉住 |
| 14 | 效应是子类型；`map`/`filter` 的 `f` 是否要求纯 | 原则 5.2、3.6 | 部 | 子类型在；纯度要求待裁（原则冲突第 2 条） |
| 15 | `var` 是 SSA、`var` 形参传入传回、路径赋值、闭包捕获值 | 原则 3.5；state | 全 | 尾巴：`core-ssa` 慢层红；`C-1203-1` 函数值边界的 `var` 形参表示 |
| 16 | 原地更新保证（循环里按路径写、嵌套、跨调用） | 原则 10.5；arrays-memory | 部 | 引用计数兜底在；循环按路径写与跨调用未达；"保证还是优化"待裁（冲突第 7 条） |
| 17 | `Ref<T>`、`get/set/update` | 原则 3.3、3.5 | 全 | — |
| 18 | `T?`/`T!`、`??`/`!!`/`x!`、`attempt`、`fail`、`never` | 原则 3.8–3.9 | 全 | — |
| 19 | `loop` 表达式 | 原则 3.10 | 全 | — |
| 20 | `match`、守卫、穷尽、默认分支 | 原则 3.7 | 全 | — |

## 二、类型与数值

| # | 特性 | 出处 | 现状 | 缺什么 |
|---|---|---|---|---|
| 21 | 泛型函数 `::<T>`、延迟实例化 | 原则 5.5 | 全 | 实例查找是线性比对 |
| 22 | 泛型函数值、泛型函数类型 `type Pass = <F>(f: F) => F! when …` | generic-values；原则 5.5 L459（只到类型层） | 无 | `GenericFunctionAsValue` 直接拒；解析、类型表示、按应用点收集实例都没有；设计页四项待定；原则值层未写 |
| 23 | 类型函数、`match type`、`static for/loop`、参数包 `...ts`、`ParamsOf/WithOf/ResultOf` | 原则 5.5–5.6；generic-structure | 部 | `static error "…"` 无实现；lambda 的 rest 参数被拒（原则说可以）；`@leaf` 未核实 |
| 24 | 命名类型、`enum`、递归结构体、函数值无身份 | 原则 5.2–5.3 | 全 | — |
| 25 | 多维数组、维度名与算术、`constas` | 原则 5.4 | 全 | — |
| 26 | 小整数类型 `i8/i16/u8/u16/u32/u64` | 原则 5.4 示例 `u8[h,w,3]`；arrays-memory | 无 | 类型表只有 `i32/i64`（`base.h:56–106`）；类型表、字面量、算子、存储、转换、ONNX 映射都要动 |
| 27 | `bf16`/`f16` 作标量 | 原则 7.3 | 部 | 只有类型名，无字面量与标量运算；宜与第 26 项一起做 |
| 28 | 复数 `c64/c128`、虚数字面量 | 原则 5.1 | 全 | — |
| 29 | 字面量精确、按上下文取类型 | 原则 5.1 | 全 | — |
| 30 | 整数加减乘回绕 | 原则 5.1 | 部 | C++ 有符号溢出是未定义行为，全仓无 `-fwrapv`（`ops.cpp:523`、`gotovm.cpp:1095`） |
| 31 | 浮点按 IEEE，数组与标量同一规则 | 原则 7.1、7.3 | 无 | 标量 `x/0.0` 报故障、张量得 inf/NaN；待裁（冲突第 9 条），`linear/faults` 钉住旧行为 |
| 32 | 数值许可标签、`#strict`、`refine_accuracy` | 原则 7.2–7.5 | 全 | 语言参考没写 `refine_accuracy` |
| 33 | 可复现与 `nondeterministic` 的实际约束 | 原则 7.6 | ? | 未核实 |
| 34 | `Range` 是值，`range(a,b,s)` 返回 `Range`；开放区间 `a..` | 原则 4.2、5.4 | 部 | `range` 仍返回 `int[]`（`prelude.cml:1066`）；开放区间待裁（冲突第 3 条） |
| 35 | 运算符重载；`===` 可重载并派生 `!==` | 原则 4.3、4.2 | 部 | `===` 被列为不可重载（`operator_names.cpp:125–131`） |
| 36 | `==`/`===`/逐元素比较 | 原则 4.2 | 全 | — |
| 37 | 字符串：原始串、转义、插值、UTF-8 | 原则 4.2、11.1 | 全 | — |

## 三、语法、标签、模块

| # | 特性 | 出处 | 现状 | 缺什么 |
|---|---|---|---|---|
| 38 | 空格与紧贴、换行续行、注释与 `///` | 原则 4.1 | 全 | — |
| 39 | `with` 参数、部分应用、默认值、具名实参与类型实参 | 原则 4.4、5.9 | 全 | — |
| 40 | 管道带额外实参、函数组合 `<>` | 原则 4.2、4.4 | 全 | — |
| 41 | 标签 `#`、`tag … on`；命名空间块上贴标签 | 原则 6.2、13.4 | 部 | `#gpu namespace N {…}` 无语法入口（`parser.cpp:758–770`）；模块位置是残留 |
| 42 | 装饰器 `@` | 原则 6.1 | 全 | 类型装饰器疑似无处理，未核实 |
| 43 | `#impl` | 原则 10.4 | 全 | — |
| 44 | 模块、导入、互导、命名空间、名字优先级 | 原则 10.1–10.2 | 全 | — |
| 45 | 编译单位是模块、`.cmc` 缓存默认开、并行编译 | 原则 10.3；module-cache | 无 | `--no-cache` 只解析不被读（`config.cpp:883`）；依赖第 46、47 项 |
| 46 | 泛型实例归属与顶层段 | 原则 2.1、10.1、10.3 | 待 | 实现已按请求单位记账（`builder_generics.cpp` 约 2800 行）；原则待改（冲突第 1 条） |
| 47 | 函数值不绑 `Program`/`GraphId`，模块环境表 | 原则 2.3 | 无 | 函数值是 `(Program*, GraphId, 闭包)`（`func.h:25–66`），`GraphId` 约 700 处；环境表设计页待审 |
| 48 | 宿主（Python）调用泛型 `export func` | 原则 10.7 | 无 | `bindings/python/module.cpp:41–44` 只收非泛型；依赖第 46 项 |

## 四、规则、图编辑、遍与变换

| # | 特性 | 出处 | 现状 | 缺什么 |
|---|---|---|---|---|
| 49 | `rule`/`fact`、`Rule` 值、规则语言第二版 | 原则 9.11；rewrite/v2 | 部 | 带类型参数的 `fact` 报 `GenericFunctionAsValue`（依赖第 22 项）；多根、高阶模式未核实 |
| 50 | 规则两侧可带访问，以共有语句作锚点 | 原则 9.11；graph-editing 14.3 | 无 | `rules.cpp:138–146` 拒绝带 `with`、同步前驱的节点；依赖三种边 |
| 51 | 动作规则 `rule … => edit { … }` | graph-editing 16 | 无 | 规则引擎里的草稿保存点、饱和里不兼容操作当场失败 |
| 52 | `view`/`edit` 块收尾 | 原则 9.12；core-editblocks | 部 | 旧接口 `open/commit/graph_of` 仍导出；句柄出块无类型检查 |
| 53 | 规则与事实的临时表达式写法 | graph-editing 14.1、15.4 | 待 | 写法已定、原则未写、未落地 |
| 54 | 图原生优化器的语言扩展（图 API 新建节点、程序级事实、批量查询、成组原子改写、由事实生成类型） | graph-native-optimizer 5 | 待（提案） | 部分已有（inline/outline/add_param/add_constant），其余逐条待定 |
| 55 | `#macro` 与 `std::macro` | 原则第 8 节 | 全 | — |
| 56 | 遍即函数：遍作值、`std::opt` 的 `rules: Rule[]`、不隐式插遍、按 `#op` 认遍、遍设置进 `with` | 原则 9.1–9.3 | 部 | 无 `rules` 参数（`std.cml:194–216`）；`std::opt` 前自动插 `std::defunctionalize`（`pass.cpp:2583–2636`）；按类型形状认遍（`pass_declarations.cpp:87–168`）；`--max-macro-*` 是全局选项 |
| 57 | 去函数化必定降级 | defunctionalization | 部 | 是 C++ 遍，不是必定降级；依赖第 56 项 |
| 58 | 源码里声明流水线 | 原则 9.2、第 15 节 | 待 | 未决 |
| 59 | `reinterp/split/transpose` 与 `jvp/vmap/vjp/grad` 作库，二阶 | 原则 9.9；program-transforms | 部 | `jvp.cpp` 独立走图；用户走的 `grad`/`with_grad` 仍是 C++ 引擎（422 个文件导入）；`grad(grad f)` 等组合是 known_fail |
| 60 | `remat`、`vmap` 过分支与循环 | autodiff.cml:42；roadmap | 无 | 原则未写 `remat` |
| 61 | `std::cml` 导出 | 原则 2.5 | 全 | — |
| 62 | 只读资源 `graph`/`spelling` | 原则 9.5、9.12 | 全 | — |

## 五、其他

| # | 特性 | 出处 | 现状 | 缺什么 |
|---|---|---|---|---|
| 63 | 驻留执行（图不动、数据流过） | io-concurrency 3.4 | 待（提案） | 设计页写"中期" |
| 64 | 增量计算 `std::incremental` | incremental | 待（提案） | 设计页写"暂不施工"，原则未写 |
| 65 | "解冻—局部资源—冻结"推广成通用构造 | state/local-resources 5 | 待 | `edit` 草稿是唯一实例；是否写进原则未定 |
| 66 | `std::cpp` 独立部署、发射函数值 | cpp-standalone | 部 | 12 行经运行时桥；发射函数值归属待定 |
| 67 | 编译期求值器合一 | abstractions 8 | 部 | `builder_when.cpp:203` 与 `literal.cpp` 等三套 |
| 68 | 原则第 15 节的未决问题 | 原则 15 | 待 | 类型运算、`typeof` 作用于常量、类型函数求值失败、给别处声明补贴标签、内建算子实参自动装入、`T ! E` |

## 依赖顺序（未实现与部分实现的内核项）

- **L0 无依赖的小改**：12 `println`/`debug::print`；35 `===`；30 整数回绕；31 浮点 IEEE（待裁）；13 顶层外部写；41 命名空间块标签；8 纯度进签名；26/27 小整数与 `bf16`/`f16`（较大，彼此一起做）；34 `range` 返回 `Range`；3 与 2 的一半（`first_of`、删 `unordered_*`）；23 `static error`、lambda rest。
- **L1 并发与效应闭环**：10 故障沿依赖传播（大，四后端）→ 1 带写的 `each` 真并发 → 6 `atomic` 验收 → 3 `find`/`race` 改写 → 4 `cancellable` → 5 `merge` 与不确定性；11 谓词精化。
- **L2 图编辑线**（等核心层三件：节点种类、三种边、`BRCH` 拥有区域）：52 `view`/`edit` 收尾 → 50 规则带访问 → 51 动作规则；49 带类型参数的 `fact`（随 22）。
- **L3 变换与遍线**：59 一份通用走图（变换骨架主线）→ 60 `remat`、`vmap` 过分支循环、二阶；56 遍作值与 `rules` → 57 去函数化必定降级。
- **L4 类型、泛型与单位**：67 求值器合一 → 22 泛型函数值；46 实例归属先裁 → 47 环境表 → 45 编译单位与缓存 → 48 宿主泛型调用。
- **L5 深层**：16 原地更新完整性；66 `std::cpp` 函数值（归属待定）。

## 要负责人确认是否纳入 0.3.0 的

1. **已定（12-05：纳入，原则已写，调用方特化）** 22 泛型函数值：原则值层先写定，再写设计文档组、再实施。
2. **已定（12-05：驻留执行进 0.3.0 末段随 `prl` 做；增量计算归 0.4.0）** 63 驻留执行、64 增量计算：执行器与遍的新能力，设计页写"中期"。
3. **已定（12-05：写进原则 3.5，作设计规则、不加语法）** 65 通用局部资源构造：是否写进原则。
4. **已定（12-05：1–7 项都进 0.3.0，每项待逐条展开讨论后定稿）** 54 图原生优化器的五项语言扩展：逐条定。
5. **已定（12-05：进 0.3.0，原则 9.11 写入）** 53 规则与事实的临时表达式：是否落地。
6. **已定（12-05：改为标签 `#recompute`，进 0.3.0 与二阶一起做）** 60 `remat`：是否随二阶一起做。
7. **已定（12-05：不加 pipeline 语法；第 15 节清空）** 58 源码里声明流水线；68 第 15 节各项。
8. **已定（12-05：0.3.0，三层接住运行时改图，原则 10.6）** 66 `std::cpp` 发射函数值：0.3.0 还是 0.4.0。
9. **已定（12-05：`merge` 用 `race` 写归 0.3.0，窗口函数归 0.4.0）** 5 的切法：`merge` 与不确定性声明归 0.3.0，窗口函数归 0.4.0。
10. **已定（12-05：0.3.0 切到库版本，C++ 引擎作对照）** 59 用户走的求导换成库版本，是否在 0.3.0 完成（原则 9.9 说求导是库，按"程序变换是语言核心"归 0.3.0）。

## 12-21 按尖重核（尖 `e43e5f09d4`，只读，`lane-graph-fuse`）

**总计（12-05 → tip）**：全 24→**48**、部 20→**15**、无 15→**4**、待 8→**1**、未核 1→**0**；31 项升、2 项降（42 装饰器、53 规则/事实临时表达式）、35 项不变。证据只说明“存在／落地”，不是“测试已通过”。

**按带（tip）**：一 18/2/0/0/0；二 12/4/1/0/0；三 7/2/2/0/0；四 7/6/1/0/0；五 4/1/0/1/0。

**要点**：42 装饰器机制已整体删（`@` 一律 `InvalidAnnotation`；`docs/design-principles.cn.md:528` 6.1 与 `docs/design/release/reference/tags.cn.md:7` 未跟）；`find`/`race` 语法已删、统一 `each`（`a47a8312ae`）；`cancellable` 与取消信号已裁删；`nondeterministic` 算子/代码同一许可；规则语句块/动作规则已落（50、51）；泛型 `fact` 已通、多根模式仍只有设计（49）；`.cmc` 按单位编译/缓存已落、并行编译未做（45）；函数值仍 `(Program*, GraphId, EnvTable*)`（47）；`std::opt` 仍无 `rules=`（56）；`static error` 未实现（23）；63/65/66/67 全（66 仅 `re:test` 桥例外）；22、48 仍无；64 移出 0.3.0（待）。

| # | 特性（简） | tip 现状 | 证据（tip） | 缺口／说明 |
|---:|---|---|---|---|
| 1 | each/find/race、EACH | 全 | `test/cases/consistency/comprehension/each_arrived_completion_order.cml`；`prelude.cml` map/filter 走 `each`；`a47a8312ae` | `find`/`race` 语法已删（设计如此）；`each arrived` 真并发 |
| 2 | 推导式只降 EACH；删 `unordered_*` | 全 | `src/stdlib/para.cml` 空；`prelude.cml` map/filter 用 `each`；`unordered_foreach`/`unordered_reduce` 已删 | — |
| 3 | `first_of`；find/any/all 用 `each`/stream 写 | 全 | `prelude.cml` `first_of`；`first_library.cml`、`find_early_stop_and_full_walk.cml` | — |
| 4 | `cancellable` 与被放弃的轮 | 全（机制改写） | `docs/design-principles.cn.md:175`；`c5997fa98e`；`first_stops_and_array_is_eager.cml` | 无 `cancellable`／取消信号；“不再被用到”取代 |
| 5 | 流 `merge`、`nondeterministic` | 全 | `prelude.cml:1839` merge（`each arrived`）；`merge_values.cml`；`tag_permissions.plan.toml` | — |
| 6 | `atomic`／`exclusive`／`Ref` 原子 | 全 | `atomic.plan.toml`（含 inline/prl 取锁、`atomic.lock_manager`） | — |
| 7 | 资源修饰词 | 全 | `effects_syntax.plan.toml`（idempotent）；基线全 | — |
| 8 | `uses`/`pure` 与推断；纯度写签名 | 部 | `effects_syntax.plan.toml`；`src/stdlib` 仍 219 处 `/// @pure`；`builtin.cpp` 仍有 C++ 纯度表 | 纯度仍主要靠注释／C++ 注册表；签名 `pure` 未全覆盖 |
| 9 | `sync` 块 | 全 | 基线全；`sync` 语法与 lowering 无回退 | — |
| 10 | 故障沿依赖传播 | 全 | `src/stdlib/std/exec/include/camel/execute/fault_propagation.h`；`faults.plan.toml`（四后端） | — |
| 11 | 不终止与故障同一谓词 | 部 | `src/kernel/runtime/effects.cpp:55–100` `Loop`／函数值 `Call` 仍一律 `mayFault`/`mayNotTerminate` | 有界循环未精化 |
| 12 | `println`→void；debug 观察 | 全 | `prelude.cml` println 返回 void；`src/stdlib/debug.cml`；`a1aa089bea` | — |
| 13 | 模块顶层不得外部写 | 全 | `module_root.plan.toml`（`top_level_effect_refused`）；`builder_diagnostics.cpp:744`；`91d50a7ce3` | — |
| 14 | 效应子类型；map/filter 是否纯 | 全 | `effects_syntax.plan.toml`；`docs/design-principles-log.cn.md:866` | 12-05 裁定已落 |
| 15 | var SSA／var 形参／路径赋值／闭包按值 | 全 | `var.plan.toml`、`new_values.plan.toml` | 尾巴：`C-1203-1` 函数值边界 `var` 形参表示（实现内态） |
| 16 | 原地更新保证 | 全 | `new_values.plan.toml`：`sort_rebinding.copies`、`rebinding_loop`、`peek_loop`；`docs/design-principles.cn.md:820` | 按运行时计数（`by-count`）；`inspect --copies` 有 pin |
| 17 | `Ref<T>`、get/set/update | 全 | `ref.plan.toml`、`refwrite.plan.toml` | — |
| 18 | `T?`/`T!`、`??`/`!!`/`x!`/`attempt`/`fail`/`never` | 全 | `attempt.plan.toml`；`prelude.cml` | — |
| 19 | `loop` | 全 | `loop_value_states.plan.toml` | — |
| 20 | `match`／守卫／穷尽／默认 | 全 | `match.plan.toml`、`match_guard.plan.toml` | — |
| 21 | 泛型函数 `::<T>`、延迟实例化 | 全 | `generics.plan.toml`；生成器按调用点实例化 | 实例查找仍是线性比对（旧缺口保留） |
| 22 | 泛型函数值／泛型函数类型 | 无 | `err_as_value.cml`；`builder_generics.cpp:556` `GenericFunctionAsValue`；`docs/design/generic-values/README.cn.md` | 设计 12-02 有；解析／类型表示／按应用点收集均未实现 |
| 23 | 类型函数、`match type`、`static for/loop`、参数包 | 部 | `rest_params.plan.toml`；`static_expansion/`（`#leaf`）；`ckpt.plan.toml:17` | **`static error` 仍无实现**；lambda rest、`#leaf` 已补 |
| 24 | 命名类型／`enum`／递归结构体／函数值无身份 | 全 | `enum.plan.toml` | — |
| 25 | 多维数组、维度名算术、`constas` | 全 | `array_shape.plan.toml`、`constas.plan.toml` | — |
| 26 | 小整数 `i8/i16/u8/u16/u32/u64` | 部 | `integer_widths.plan.toml`；`5c553d4fd2`、`5e3762d230`、`1ba0e11513`、`b0bae7e458` | tensor 的 `isSupportedTensorScalar` 与 ONNX dtype 映射仍只到 i32/i64／浮点（C-1216-200 T3） |
| 27 | `bf16`/`f16` 作标量 | 全 | `integer_widths.plan.toml`（four-backend）；`prelude.cml:146–710`；`floating.cn.md` | ONNX half 往返 residual 仍在 D-1220-106 |
| 28 | 复数 `c64/c128`、虚数字面量 | 全 | `prelude.cml:152` 起 c64/c128 算子；基线全 | — |
| 29 | 字面量精确、按上下文取类型 | 全 | `literal_context.plan.toml`、`literals.plan.toml` | — |
| 30 | 整数加减乘回绕 | 全 | `arithmetic_wrap.cml`；`integer_widths.plan.toml`（四后端+C++） | 显式回绕实现 |
| 31 | 浮点 IEEE、数组与标量同规则 | 全 | `linear/faults.plan.toml:489`；`afac7b380f`、`2dfdd06fac`、`612e36469d` | — |
| 32 | 数值许可／`#strict`／`refine_accuracy` | 全 | `numeric_permissions.plan.toml`；`docs/design-principles.cn.md:580` | — |
| 33 | 可复现与 `nondeterministic` 实际约束 | 全 | `tag_permissions.plan.toml`；`rules.plan.toml` `rules.requires_nondeterministic` | 无独立“可复现”专项，确定性由无该许可保证 |
| 34 | `Range` 是值、`range(a,b,s)` 返回 `Range`、开放区间 | 部 | `prelude.cml:1354` `type Range`、`:1372` `range`；`comprehension.plan.toml`；`open_interval_*` | `len`/`is_empty` 仍经 `to_array` 实体化；`static for` 只认常量 |
| 35 | 运算符重载；`===` 可重载 | 部 | `src/kernel/core/operator_names.cpp:181` 明确 `===` 不可重载（数组逐元素比较） | 与 12-05 同 |
| 36 | `==`/`===`/逐元素比较 | 全 | `int_compare.plan.toml`；基线全 | — |
| 37 | 字符串原始串／转义／插值／UTF-8 | 全 | `fstring.plan.toml`、`utf8_strings.plan.toml`、`escapes.plan.toml` | — |
| 38 | 空格紧贴、续行、注释与 `///` | 全 | `test/plans/feat/parse`（lexical/golden） | — |
| 39 | `with` 参数、部分应用、默认值、具名实参与类型实参 | 全 | `generics.plan.toml`、`when.plan.toml` | — |
| 40 | 管道带额外实参、`<>` 组合 | 全 | `stream.plan.toml`（composition） | — |
| 41 | 标签 `#`、`tag … on`；命名空间块标签 | 全 | `namespace_tags.cml`、`on_namespace.cml`；`parser.cpp`；`c81e726adb` | 模块本身不是标签位置（设计如此） |
| 42 | 装饰器 `@` | 无（已删） | `builder_func.cpp:188`、`:220`；`builder.cpp:374`；`031d255844`；`decorators.plan.toml` | **0.3.0 删除装饰器机制，`@` 一律 `InvalidAnnotation`**；原则 6.1／release tags 页仍写旧设计（文档待修） |
| 43 | `#impl` | 全 | `impl.plan.toml`；`#impl` 记号／算子表 | — |
| 44 | 模块、导入、互导、命名空间、名字优先级 | 全 | `namespace_rules.plan.toml`、`module_imports.plan.toml` | — |
| 45 | 编译单位是模块、`.cmc` 默认开、并行编译 | 部 | `module_cache_readback.plan.toml`；`unit_cache.h/.cpp`；`cache_options.h` | **并行编译未做**（仍按拓扑顺序） |
| 46 | 泛型实例归属与顶层段 | 全 | `module_cache_ownership.plan.toml`、`module_manifest.plan.toml`；`docs/design-principles.cn.md:793` | 原则 10.3 已改 |
| 47 | 函数值不绑 `Program`/`GraphId`，模块环境表 | 部 | `func.h:29–36` 已加 `EnvTable*` 与 `NativeFunctionTarget`；`kernel/runtime/env_table.cpp`；`envtable.plan.toml` | 图臂仍是 `(Program*, GraphId, EnvTable*)`，`GraphId` 未退场；环境表读路径已通 |
| 48 | Python 调用泛型 `export func` | 无 | `src/bindings/python/module.cpp:41` 只支持非泛型；`:965` 文案 | 依赖泛型函数值／实例入口；仍无 |
| 49 | `rule`/`fact`、`Rule` 值、规则语言第二版 | 部 | 泛型 fact 已通：`fact_at_type_argument.cml`；`rules.plan.toml:539`；`rules.rule_values_are_values` | **多根模式／高阶模式仍只有设计**（`docs/design/rewrite/v2.cn.md:34,84`） |
| 50 | 规则两侧带访问、共有语句作锚点 | 全 | `rules_statement_blocks.plan.toml`；`rules/blocks/` | — |
| 51 | 动作规则 `rule … => edit { … }` | 全 | `rules_actions.plan.toml`；`rules/actions/` | — |
| 52 | `view`/`edit` 块收尾 | 全 | `edit_view*.plan.toml`；`edit_view_semantics.plan.toml:345`、`:356` | 底层 `open/commit/graph_of` 仍作为实现 API 导出 |
| 53 | 规则与事实的临时表达式写法 | 无（已裁未实现） | `docs/design-principles.cn.md:765`；`parser_rule.cpp:27` `atRuleDecl` 要求名字；无对应测试 | 解析器／规则值尚未支持；旧“待”已裁，故记无 |
| 54 | 图原生优化器语言扩展 | 部 | `rules_actions.plan.toml`／`rules_statement_blocks.plan.toml`；`release/principles.cn.md:584`；`edit` 图原语 | 图 API 新建节点、批量查询、由事实生成类型未逐项验收／无完整入口 |
| 55 | `#macro` 与 `std::macro` | 全 | `trans/macro.plan.toml`；基线全 | — |
| 56 | 遍即函数；`rules: Rule[]`；不隐式插遍；`#op` 认遍；设置进 `with` | 部 | `src/stdlib/std.cml:260` `std::opt` 仍无 `rules` 参数；`opt.cpp:25` 内部首步 `std::defunctionalize`；`builder.cpp:1130` 起 `#op` 认遍；`config.cpp:792` | `std::opt` 仍无 `rules=`，`--max-macro-*` 仍全局 |
| 57 | 去函数化必定降级 | 部 | `release/internals/optimizer.cn.md:23–24`；`defunctionalize.cpp` 仍是 C++ 遍 | release 设计改为“共用实现按需调用”，未变成语言保证 |
| 58 | 源码里声明流水线 | 全（裁定：无专门语法） | `docs/design-principles-log.cn.md:884`；`release/pipeline/pipeline.cn.md:89–103` | 不是新增语法，是已有组合遍 |
| 59 | `reinterp`/`split`/`transpose` 与 `jvp`/`vmap`/`vjp`/`grad` 作库，二阶 | 部 | `transforms.cml:24,31`；`vjp.cml:116,184,204`；`autodiff.plan.toml:503` 二阶已过；`autodiff.cml` 仍写四变换是 C++ 引擎 | 默认 `autodiff` 仍走 C++ 引擎；库版 `grad(grad)` 尚有 `jvp` 处旧墙（`vjp.cml:170`） |
| 60 | `remat`、`vmap` 过分支与循环 | 部 | `remat.plan.toml`（`#recompute`）；`transforms.plan.toml:3948` `vmap_over_a_branch`；`vmap_n2_batch_vs_loop` | `vmap` 过分支已通、循环仅部分；行相关轮数在 `rulesets.plan.toml:707` 仍被拒；`remat` 以 `#recompute` 标签实现 |
| 61 | `std::cml` 导出 | 全 | `trans/cml.plan.toml`；基线全 | — |
| 62 | 只读资源 `graph`/`spelling` | 全 | `source_spelling.plan.toml`、`spelling.plan.toml`；`docs/design-principles.cn.md:766` | — |
| 63 | 驻留执行（图不动、数据流过） | 全 | `release/internals/streams.cn.md:49`；`src/stdlib/std/prl/taskflow.cpp`；`release/streams/README.cn.md:118` | 仅 `std::prl` 做；`nvm`/`fvm`/`jit` 按设计严格按需 |
| 64 | 增量计算 `std::incremental` | 待 | `docs/design/release/README.cn.md:63`：进 0.4.0，不进 0.3.0 | 移出 0.3.0；仍提案 |
| 65 | “解冻—局部资源—冻结”推广成通用构造 | 全（模式成立，无新语法） | `release/evaluation/state.cn.md:50`；`edit` 句柄出块不可逃 | 不是新增构造；已收成统一设计模式 |
| 66 | `std::cpp` 独立部署、发射函数值 | 全 | `trans/cpp.plan.toml:38` `slot_entry_for_scalar_function`；`:348` `--standalone` 清单；`bridged.txt` 仅 `re:test` 声明例外；`63a63dd52d` | 独立部署只剩 regex 桥例外（设计声明）；函数值槽入口只覆盖标量／纯聚合 |
| 67 | 编译期求值器合一 | 全 | `src/compile/src/const_eval.h:5–17`；`fold_calls.plan.toml`；`when.plan.toml` | 旧三套已收为 `ConstantEvaluator` |
| 68 | 原则第 15 节未决问题 | 部 | 12-05 日志已裁：类型运算（`log:885`）、`typeof`（`:886`）、他人声明补贴标签（`:883`）、`pipeline`（`:884`）；但 `docs/design-principles.cn.md:953–968` 仍列旧问；内建算子的实参自动装入（`:965`）仍开放 | 部分问题已裁但原则 §15 未清；自动装入／`T ! E` 等仍无定论；日志与文档正文矛盾 |

**补记（12-21 16:35，D-1221-58）**：本表把 #42 记成“已删”有误——12-06 只取消属性装饰器（`@kernel`→`#kernel`），装饰器作为变换（`@d<a> func f` ≡ `let f = d<a>(f₀)`，原则 6.1）仍是语言特性；清单第 42 项状态为「全」，缺的只是类型装饰器未核实。以清单为准；核实并入 C-1216-343。

## 12-23 按尖重核（尖 `a629989a06`，只读，`lane-moved-witness`）

**总计**：全 **48**、部 **15**、无 **4**、待 **1**、未核 **0**。较 12-21 重核（48/15/4/1/0）总数相同；两处状态移动：#42 装饰器 无→全（类型装饰器未核，C-1216-343），#63 驻留执行 全→无（C-366 删掉 Taskflow／旧调度器后没有接上驻留实现）。12-21 各节与 12-05 表保留为历史。证据只说明存在／落地，不是测试已通过。

**按带（尖）**：一 18/2/0/0/0；二 12/4/1/0/0；三 7/2/2/0/0；四 7/6/1/0/0；五 4/1/0/1/0。

| # | 特性（简） | tip 现状 | 证据（尖） | 缺口／说明 |
|---:|---|---|---|---|
| 1 | each/find/race、EACH | 全 | `test/cases/consistency/comprehension/each_arrived_completion_order.cml`；`prelude.cml` map/filter 走 `each`；`a47a8312ae` | `find`/`race` 语法已删（设计如此）；`each arrived` 真并发 |
| 2 | 推导式只降 EACH；删 `unordered_*` | 全 | `src/stdlib/para.cml` 空；`prelude.cml` map/filter 用 `each`；`unordered_foreach`/`unordered_reduce` 已删 | — |
| 3 | `first_of`；find/any/all 用 `each`/stream 写 | 全 | `prelude.cml` `first_of`；`first_library.cml`、`find_early_stop_and_full_walk.cml` | — |
| 4 | `cancellable` 与被放弃的轮 | 全（机制改写） | `docs/design-principles.cn.md`；`c5997fa98e`；`first_stops_and_array_is_eager.cml` | 无 `cancellable`／取消信号；“不再被用到”取代 |
| 5 | 流 `merge`、`nondeterministic` | 全 | `merge_values.cml`；`tag_permissions.plan.toml` | — |
| 6 | `atomic`／`exclusive`／`Ref` 原子 | 全 | `atomic.plan.toml`（含 inline/prl 取锁、`atomic.lock_manager`） | — |
| 7 | 资源修饰词 | 全 | `effects_syntax.plan.toml`（idempotent）；基线全 | — |
| 8 | `uses`/`pure` 与推断；纯度写签名 | 部 | `stdlib_registry.plan.toml`（`registry.purity_declared`、`registry.purity_declared_tensor_stack`）；`src/stdlib/state.cml:36`；`src/stdlib` 余 1 处 `/// @pure` | 普通无体声明已由 C-446 补到只剩 pass entry：58 条 pass 声明仍无 `pure`（**C-1216-468**）；`state.ref` 仍只有 `/// @pure` 注释，C-346 的“`/// @pure` 0 处”未达（**C-1216-346**） |
| 9 | `sync` 块 | 全 | 基线全；`sync` 语法与 lowering 无回退 | — |
| 10 | 故障沿依赖传播 | 全 | `src/stdlib/std/exec/include/camel/execute/fault_propagation.h`；`faults.plan.toml`（四后端） | — |
| 11 | 不终止与故障同一谓词 | 部 | `src/kernel/runtime/effects.cpp:91–98`（`Loop`、函数值 `Call` 仍一律 `mayFault`/`mayNotTerminate`） | 有界循环未精化；未开卡 |
| 12 | `println`→void；debug 观察 | 全 | `prelude.cml` println 返回 void；`src/stdlib/debug.cml`；`a1aa089bea` | — |
| 13 | 模块顶层不得外部写 | 全 | `module_root.plan.toml`（`top_level_effect_refused`）；`builder_diagnostics.cpp`；`91d50a7ce3` | — |
| 14 | 效应子类型；map/filter 是否纯 | 全 | `effects_syntax.plan.toml`；`docs/design-principles-log.cn.md:866` | 12-05 裁定已落 |
| 15 | var SSA／var 形参／路径赋值／闭包按值 | 全 | `var.plan.toml`、`new_values.plan.toml` | 尾巴：`C-1203-1` 函数值边界 `var` 形参表示（实现内态） |
| 16 | 原地更新保证 | 全 | `new_values.plan.toml`：`sort_rebinding.copies`、`rebinding_loop`、`peek_loop`；`docs/design-principles.cn.md` | 按运行时计数（`by-count`）；`inspect --copies` 有 pin |
| 17 | `Ref<T>`、get/set/update | 全 | `ref.plan.toml`、`refwrite.plan.toml` | — |
| 18 | `T?`/`T!`、`??`/`!!`/`x!`/`attempt`/`fail`/`never` | 全 | `attempt.plan.toml`；`prelude.cml` | — |
| 19 | `loop` | 全 | `loop_value_states.plan.toml` | — |
| 20 | `match`／守卫／穷尽／默认 | 全 | `match.plan.toml`、`match_guard.plan.toml` | — |
| 21 | 泛型函数 `::<T>`、延迟实例化 | 全 | `generics.plan.toml`；生成器按调用点实例化；`src/compile/src/typecheck/generics.h` `InstanceTable`（`unordered_map`） | —（12-21 的“实例查找仍是线性比对”已不成立，改正） |
| 22 | 泛型函数值／泛型函数类型 | 无 | `err_as_value.cml`；`builder_generics.cpp:603` `GenericFunctionAsValue`；`docs/design/generic-values/README.cn.md` | 设计 12-02 有；解析／类型表示／按应用点收集均未实现（**C-1216-201**） |
| 23 | 类型函数、`match type`、`static for/loop`、参数包 | 部 | `rest_params.plan.toml`；`static_expansion/`；`test/plans/feat/modules/ckpt.plan.toml:17` | **`static error` 仍无实现**；lambda rest、`#leaf` 已补；未开卡 |
| 24 | 命名类型／`enum`／递归结构体／函数值无身份 | 全 | `enum.plan.toml` | — |
| 25 | 多维数组、维度名算术、`constas` | 全 | `array_shape.plan.toml`、`constas.plan.toml` | — |
| 26 | 小整数 `i8/i16/u8/u16/u32/u64` | 部 | `integer_widths.plan.toml`；`5c553d4fd2`、`5e3762d230`、`1ba0e11513`、`b0bae7e458`；`src/stdlib/tensor/dtype.cpp:32–37`；`src/stdlib/onnx/emitter.cpp:37–40` | tensor 的 `isSupportedTensorScalar` 与 ONNX dtype 映射仍无 i8/i16/u8/u16/u32/u64（前者只有 i32/i64、f32/f64、bool、bf16/f16、complex，后者只列 i32/i64、f32/f64、bool）（**C-1216-200** T3） |
| 27 | `bf16`/`f16` 作标量 | 全 | `integer_widths.plan.toml`（four-backend）；`prelude.cml`；`floating.cn.md` | ONNX half 往返 residual 仍在 D-1220-106 |
| 28 | 复数 `c64/c128`、虚数字面量 | 全 | `prelude.cml` 的 c64/c128 算子；基线全 | — |
| 29 | 字面量精确、按上下文取类型 | 全 | `literal_context.plan.toml`、`literals.plan.toml` | — |
| 30 | 整数加减乘回绕 | 全 | `arithmetic_wrap.cml`；`integer_widths.plan.toml`（四后端+C++） | 显式回绕实现 |
| 31 | 浮点 IEEE、数组与标量同规则 | 全 | `linear/faults.plan.toml`；`afac7b380f`、`2dfdd06fac`、`612e36469d` | — |
| 32 | 数值许可／`#strict`／`refine_accuracy` | 全 | `numeric_permissions.plan.toml`；`docs/design-principles.cn.md` | — |
| 33 | 可复现与 `nondeterministic` 实际约束 | 全 | `tag_permissions.plan.toml`；`rules.plan.toml` `rules.requires_nondeterministic` | 无独立“可复现”专项，确定性由无该许可保证 |
| 34 | `Range` 是值、`range(a,b,s)` 返回 `Range`、开放区间 | 部 | `prelude.cml:1359` `type Range`、`:1377` `range`、`:1424` `range_count`、`:1444` `is_empty`、`:1608` `len`；`static_expansion/static_loop_sequence.cml`；`rulings.open_interval_*`；`comprehension.plan.toml` | `each.range_rounds_are_walked.{nvm,fvm,prl}`（`consistency.comprehension`）与 `range_rounds.values.{nvm,fvm}`（`runtime.range_rounds`）在 333 表仍有 5 条红（Range 值经 `each`/`loop` 走未全通）；12-21 所写 `len`/`is_empty` 经 `to_array` 在 e43 已不成立，改正；未开卡 |
| 35 | 运算符重载；`===` 可重载 | 部 | `src/kernel/core/operator_names.cpp:182` 明确 `===` 不可重载（数组逐元素比较） | `===` 不可重载，与原则 4.2“重载 `===` 即得到 `!==`”不符；原则优先，现状是缺陷、未修；未开新卡 |
| 36 | `==`/`===`/逐元素比较 | 全 | `int_compare.plan.toml`；基线全 | — |
| 37 | 字符串原始串／转义／插值／UTF-8 | 全 | `fstring.plan.toml`、`utf8_strings.plan.toml`、`escapes.plan.toml` | — |
| 38 | 空格紧贴、续行、注释与 `///` | 全 | `test/plans/feat/parse`（lexical/golden） | — |
| 39 | `with` 参数、部分应用、默认值、具名实参与类型实参 | 全 | `generics.plan.toml`、`when.plan.toml` | — |
| 40 | 管道带额外实参、`<>` 组合 | 全 | `stream.plan.toml`（composition） | — |
| 41 | 标签 `#`、`tag … on`；命名空间块标签 | 全 | `namespace_tags.cml`、`on_namespace.cml`；`parser.cpp`；`c81e726adb` | 模块本身不是标签位置（设计如此） |
| 42 | 装饰器 `@` | 全 | `decorators.plan.toml`（`blocks`、`type_decorator`、`block_type_decorator`、`type_decorator_args`、`type_decorator_generic` 等）；`src/compile/src/gir/builder.cpp:1427`；`docs/design-principles.cn.md:541–543` | D-1221-58 补记：装饰器仍是语言特性；**C-1216-343 已落**（T_u `fd32ef79bd`/`8a6f82b5b3`）；`decorators.plan.toml` 有 `type_decorator`、`block_type_decorator`、`type_decorator_args`、`type_decorator_generic` 等类型装饰器用例；本次只读核未跑这些用例。 |
| 43 | `#impl` | 全 | `impl.plan.toml`；`#impl` 记号／算子表 | — |
| 44 | 模块、导入、互导、命名空间、名字优先级 | 全 | `namespace_rules.plan.toml`、`module_imports.plan.toml` | — |
| 45 | 编译单位是模块、`.cmc` 默认开、并行编译 | 部 | `module_cache_readback.plan.toml`；`unit_cache.h/.cpp`；`cache_options.h` | **并行编译未做**（仍按拓扑顺序）；未开卡 |
| 46 | 泛型实例归属与顶层段 | 全 | `module_cache_ownership.plan.toml`、`module_manifest.plan.toml`；`docs/design-principles.cn.md:807` | 原则 10.3 已改 |
| 47 | 函数值不绑 `Program`/`GraphId`，模块环境表 | 部 | `src/kernel/include/camel/core/rtdata/func.h:39–42`：`GraphFunctionTarget` 为 `(Program*, GCGraph*, EnvTable*)`，已无 `GraphId`；`kernel/runtime/env_table.cpp`；`envtable.plan.toml` | 图臂仍带 `const Program*`（`GraphId` 已从 `GraphFunctionTarget` 退场，`Program*` 未退场）；环境表读路径已通（**C-1216-198**） |
| 48 | Python 调用泛型 `export func` | 无 | `src/bindings/python/module.cpp:44–45` 只支持非泛型；`:1012` 文案；`docs/design` 对应条目 | 依赖泛型函数值／实例入口；仍无（**C-1216-372** 含“泛型 `export func` 实例化”） |
| 49 | `rule`/`fact`、`Rule` 值、规则语言第二版 | 部 | 泛型 fact 已通：`fact_at_type_argument.cml`；`rules.plan.toml`；`rules.rule_values_are_values`；`docs/design/rewrite/v2.cn.md` | **多根模式／高阶模式仍只有设计**；未开卡 |
| 50 | 规则两侧带访问、共有语句作锚点 | 全 | `rules_statement_blocks.plan.toml`；`rules/blocks/` | — |
| 51 | 动作规则 `rule … => edit { … }` | 全 | `rules_actions.plan.toml`；`rules/actions/` | — |
| 52 | `view`/`edit` 块收尾 | 全 | `edit_view*.plan.toml`；`edit_view_semantics.plan.toml` | 底层 `open/commit/graph_of` 仍作为实现 API 导出 |
| 53 | 规则与事实的临时表达式写法 | 无（已裁未实现） | `docs/design-principles.cn.md:779`；`src/parse/src/syntax/parser_rule.cpp:25` `atRuleDecl` 要求名字；无对应测试 | 解析器／规则值尚未支持；旧“待”已裁，故记无；未开卡 |
| 54 | 图原生优化器语言扩展 | 部 | `rules_actions.plan.toml`／`rules_statement_blocks.plan.toml`；`edit` 图原语 | 图 API 新建节点、批量查询、由事实生成类型未逐项验收／无完整入口；未开卡 |
| 55 | `#macro` 与 `std::macro` | 全 | `trans/macro.plan.toml`；基线全 | — |
| 56 | 遍即函数；`rules: Rule[]`；不隐式插遍；`#op` 认遍；设置进 `with` | 部 | `src/stdlib/std.cml:248–268` `std::opt` 仍无 `rules` 参数；`src/stdlib/opt.cml:608` 库版 `optimize_round` 收 `rules: Rule[]`；`src/stdlib/opt.cml:637` | `std::opt` 仍无 `rules=`，`--max-macro-*` 仍全局（**C-1216-368** 优化器收尾，卡面含 `std::opt` 组合遍） |
| 57 | 去函数化必定降级 | 部 | `docs/design/release/optimizer/defunctionalization.cn.md`；`src/stdlib/std/cxx/opt/defun/defunctionalize.cpp` 仍是 C++ 遍 | release 设计改为“共用实现按需调用”，未变成语言保证（**C-1216-369** 含去函数化改 Camel 库） |
| 58 | 源码里声明流水线 | 全（裁定：无专门语法） | `docs/design-principles-log.cn.md:884`；`docs/design/release/passes/pipeline.cn.md` | 不是新增语法，是已有组合遍 |
| 59 | `reinterp`/`split`/`transpose` 与 `jvp`/`vmap`/`vjp`/`grad` 作库，二阶 | 部 | `src/stdlib/transforms.cml`；`src/stdlib/vjp.cml`；`autodiff.plan.toml` 二阶已过；`src/stdlib/autodiff.cml` 仍写四变换是 C++ 引擎 | 默认 `autodiff` 仍走 C++ 引擎；库版 `grad(grad)` 尚有 `jvp` 处旧墙（**C-1216-369**） |
| 60 | `remat`、`vmap` 过分支与循环 | 部 | `remat.plan.toml`（`#recompute`）；`transforms.plan.toml` `vmap_over_a_branch`；`vmap_n2_batch_vs_loop`；`rulesets.plan.toml` | `vmap` 过分支已通、循环仅部分；行相关轮数在 `rulesets.plan.toml` 仍被拒；`remat` 以 `#recompute` 标签实现；未开卡 |
| 61 | `std::cml` 导出 | 全 | `trans/cml.plan.toml`；基线全 | — |
| 62 | 只读资源 `graph`/`spelling` | 全 | `source_spelling.plan.toml`、`spelling.plan.toml` | — |
| 63 | 驻留执行（图不动、数据流过） | 无 | `docs/design/release/execution/resident.cn.md:11`（`std::prl` 对涉及流的图用驻留执行；`nvm`/`fvm`/`jit` 逐个元素拉取）；`docs/design/release/reference/streams.cn.md:120`（并行调度器把流边当段间有界队列、驻留执行）；`src/stdlib/std/prl/prl_sched.cpp:450–471` 只对 JOIN/keyed each 回落，prl 目录无流路径；`fd3e9e741d` 删掉旧 `openRegion`／`StreamActivity` | P6 删旧调度器后没有接上驻留实现，现 prl 对流的图走 FVM 单线程解释器拉取；C-366 仍在做，P7/P8（含“驻留执行一例”）判据未达（**C-1216-366**） |
| 64 | 增量计算 `std::incremental` | 待 | `docs/design/release/README.cn.md:71`：进 0.4.0，不进 0.3.0 | 移出 0.3.0；仍提案 |
| 65 | “解冻—局部资源—冻结”推广成通用构造 | 全（模式成立，无新语法） | `docs/design/release/evaluation/state.cn.md`；`edit` 句柄出块不可逃 | 不是新增构造；已收成统一设计模式 |
| 66 | `std::cpp` 独立部署、发射函数值 | 全 | `trans/cpp.plan.toml`；`test/tools/cppexec/bridged.txt` 仅 `re:test` 声明例外；`63a63dd52d` | 独立部署只剩 regex 桥例外（设计声明）；函数值槽入口只覆盖标量／纯聚合 |
| 67 | 编译期求值器合一 | 全 | `src/compile/src/const_eval.h:5–17`；`fold_calls.plan.toml`；`when.plan.toml` | 旧三套已收为 `ConstantEvaluator` |
| 68 | 原则第 15 节未决问题 | 部 | `docs/design-principles-log.cn.md:883–886` 已裁的四条已写入正文：类型运算 `docs/design-principles.cn.md:489`、`typeof` 常量 `:490`、声明外补贴标签 `:553`、源码流水线 `:683`、`:689`；§15 已删四条，余开放项 `:969` 类型函数失败、`:974` 内建算子实参；`:970` 可变对象、`:971–973` 并行 map 的既有 22:50 标记保留；旧指向已清 | 四条已按 12-05 裁定写入正文、§15 已删；旧指向已清；余开放项见左；未开卡 |

**未开卡缺口（10 项；本批不开新能力卡）**：#11、#23、#34、#35、#45、#49、#53、#54、#60、#68。

**建议开卡（本批不开新能力卡）**：#11 有界循环／已知纯且终止的函数值调用的效应精化；#23 `static error`；#34 `range_rounds` 的 5 条红；#35 `===` 重载与原则 4.2 对齐；#45 并行编译；#49 多根／高阶规则模式；#53 规则与事实的匿名表达式写法；#54 图原生优化器语言 API 验收；#60 `vmap` 过循环与 `remat`；#68 原则第 15 节清理。

**矛盾与改正（收尾核）**

- **#63 驻留执行（现状已补注）**：`docs/design/release/execution/resident.cn.md:11` 与 `docs/design/release/reference/streams.cn.md:120` 的目标仍是 `std::prl` 对涉及流的图用驻留执行（段间有界队列）；两页已补 **现状**：流上的驻留执行尚未接上，当前 `std::prl` 只对 JOIN/keyed each 回落 `NodeVM`，prl 目录没有流路径，流由 FVM 单线程拉取；`C-1216-366` 仍“在做”，P7/P8（含“驻留执行一例”）未达。
- **#35 运算符重载（原则优先，记缺陷）**：`docs/design-principles.cn.md:341` 说“重载 `===` 即得到 `!==`”；`src/kernel/core/operator_names.cpp:182` 仍明确 `===` 不可重载。按规范原则优先，现状是实现缺陷、未修；未开新卡。
- **#68 原则 §15（四条已落，旧指向已清）**：`docs/design-principles-log.cn.md:883–886` 已裁的四条已写入 `docs/design-principles.cn.md` 正文：类型运算 `:489`、`typeof` 常量 `:490`、声明外补贴标签 `:553`、源码流水线 `:683` 与 `§9.3:689`；英文页同改（`:477–478`、`:540`、`:670`、`:676`）；§15 已删四条，余 `:969` 类型函数失败、`:974` 内建算子实参开放，`:970` 可变对象、`:971–973` 并行 map 的既有 22:50 标记保留；规范页 12-05 标注与 log 指向已清；旧指向已清；未开卡。
- **#8 卡判据对尖**：`C-1216-346` 的“`/// @pure` 注释 0 处”未达——`src/stdlib` 仍余 1 处（`src/stdlib/state.cml:36`）；`C-1216-468` 的 58 条 pass 声明缺 `pure` 仍未清；`C-1216-446` 已补普通无体声明。未开新卡。
- **#21、#34 的 12-21 说明已过期**：#21 的“实例查找仍是线性比对”在尖上不成立（`InstanceTable` 已是 `unordered_map`）；#34 的“`len`/`is_empty` 仍经 `to_array`”在 e43 已不成立，现缺口是 333 表里的 `range_rounds` 红。
- **#42 装饰器（D-1221-58 补记滞后）**：`C-1216-343` 已落（T_u `fd32ef79bd`/`8a6f82b5b3`）；`decorators.plan.toml` 有 `type_decorator`、`block_type_decorator`、`type_decorator_args`、`type_decorator_generic` 等类型装饰器用例；本次只读核未跑这些用例，状态记 **全**。D-1221-58 的“类型装饰器未核实”是旧补记，待其记录更新；本页 12-21 的补记保留为历史。

## 文档切换时对出的设计待定

- **多根模式的写法**：旧稿 `(x / y, x % y) => divmod(x, y)` 按"两边都是普通代码"只匹配造了这个元组的地方，而本意是两个值分别出现在两处。要一个不与元组混淆的记号；定下前 `docs/design/graph-editing/rules.cn.md` 不写它。`showcase/naive-in-expert-out.cn.md` 的对应一行等它。
- **`#shard` 与多卡**（0.4.0）：由谁声明、参数是什么、与 `#on` 怎样并用、`all_reduce` 是不是核心算子。
- 旧稿的无体 `fact` 关系表、输出后给空图的转译遍、`semantics` 规则库与现行设计相反，不采用：事实须有 `match` 体且一次变换内不变，转译遍交回原图，差分参照是 `std::nvm`。
