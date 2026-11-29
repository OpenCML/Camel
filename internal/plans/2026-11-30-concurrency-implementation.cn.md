# 并发与共享状态：实现指南

设计见 `docs/design/concurrency/README.cn.md`（负责人 11-29）；本页只讲怎么落。顺序：第 3 层原子操作与 `exclusive`，再 `atomic` 块。`internal/plans/2026-11-30-each-family-implementation.cn.md` 目前不存在；"各轮无先后"的标记以 `docs/design/repetition/README.cn.md` 为准，下文称 `E.unordered`（EACH 节点的"轮间无序"属性），它由 each 族那份计划引入，本页只读它。

## 1. 现状

**Ref 与 state 模块**
- 类型与四个算子声明在 `src/stdlib/state.cml`：`ref`（第 37 行）、`get`（`#op('state:get')`，第 43–44 行，`uses r`）、`set`（第 50–51 行，`uses var r`）、`update(r, f)`（第 58–59 行）。
- 内核在 `src/stdlib/state/module.cpp`：`refKernel` 111、`getKernel` 117、`setKernel` 120、`updateKernel` 128、`kernels()` 表 156–162；存储 `RefBox`（`src/stdlib/state/ref.h:44`，`get()`/`set()`，一个 `inline_` 槽加 GC 根，**无任何锁或原子**）。
- 效应记录在 `module.cpp` 198–251：`table.declare("state", …)`，`state:update` 另设 `callsGraphs`；`ResourceSpec` 里 `get`=`AccessMode::Read`，`set`/`update`=`ReadModifyWrite`，资源是 `ResourceClass::Handle`、键 `"state::Ref"`、操作数 0；`ref` 用 `allocates` 加 `ResultAlias::Fresh`。
- `update(f)` 违反设计（"原子操作只收值，不收函数"）。不计兼容，随本批删除：`state.cml` 58–59、`updateKernel`、表项、`updates` 规格、`state:update` 的 trait，并 grep `update(` 的现有测试与示例。

**资源修饰词**
- 解析侧词表 `src/parse/include/camel/parse/ast/resource_modifiers.h:22–28`（`kResourceModifierWords`，位序即内核记录序），文法注释 `src/parse/src/syntax/parser.cpp:1256`。
- 内核记录 `ResourceModifiers`，`src/kernel/include/camel/core/resource_semantics.h:146–163`（五个 bool、`hasModifier(index)`/`setModifier`、`toString`）；组合冲突 `conflictOf`（`resource_semantics.cpp:278–287`），构建时报错在 `src/compile/src/gct/builder.cpp:1047–1069`；等式 `equalitiesOf`/`commute`（resource_semantics.h:223、229）。
- 资源声明与 C++ 注册两处对照 `resourceIdentities`（`src/compile/src/gir/builder_modules.cpp`），文本不一致即报。`NodeAccess::modifiers`（`src/kernel/include/camel/runtime/resources.h:84`）把词带进每个访问，所以运行期与提交检查都读得到。
- 现在 `Ref` 的 `state::Ref` 键没有 `resource` 声明，修饰词为空。

**`sync` 块**
- 文法 `stmtBlock : SYNC? '{' stmtList? '}'`：`src/parse/src/syntax/parser.cpp:480–486, 538–557`；AST `StmtBlockLoad::sync()/synced()`（`src/parse/include/camel/parse/ast/stmt.h:211–227`，`src/parse/src/ast/builder.cpp:368–385`）。
- GCT 里是 `makeExec(synced)`（`src/compile/src/gct/builder_expr.cpp:433`），节点名 `SYNC`/`EXEC`（`gct/tree.cpp:961`）。
- 图构建 `src/compile/src/gir/builder.cpp:1997–2008`：`synced_` 开关，同步块里每个语句接进"链"（`lastSyncedNode_`，builder.h 4131–4132）。**`sync` 不产生区域**：只有带标签或装饰器的块才建 `GCRegionKind::Block`（builder.cpp:1988–1994，注解区域，`graph.h:544–554`）。因此"atomic 与 sync 同为区域"在实现上要新做：加区域种类，而不是照抄 sync。

**足迹**
- 运行侧 `runtime::footprintOf(program, graph)`（`resources.h:126`，实现 `src/kernel/runtime/resources.cpp:1132–1160`），内容是 `GraphFootprint{accesses, anyOf, external, declared}`（resources.h:111–124）；单节点是 `resourcesOf`（resources.h:106），每个 `NodeAccess` 带 `value`（名出资源的节点）与 `anyValue`。
- 编译侧 `Builder::footprintOf(DraftGraphBuilder*, only, valueKeys)`（`builder_resources.cpp:976`，声明 `builder.h:3111`），`measureInferredResources`（1111）做不动点。
- Handle 的身份：编译期是"哪个值"（`value` 节点与 `originOf`，Fresh/Port/Unknown），运行期是 `ForeignResourceObject::resource()` 指针（`module.cpp:94–106`，`boxOf`）。

**冲突判定**
- `resourceConflict(a,b)`（`resources.cpp:1229`）、`requiredOrderings`（1274–1307：两两查冲突，再看图里是否有序，不同 BRCH 臂互斥跳过）；编译期顺序边与冲突记录在 `builder_resources.cpp`（`recordResourceConflict` 1079、1615 起）。目前冲突一律要求有序；`E.unordered` 到来后，该标记所在 EACH 体内的冲突对要改判为"程序放弃了先后"，其余仍要求有序，**除非**对子在同一 `atomic` 区域内或双方都是第 3 层原子操作（见第 2 节 C）。

**后端**
- nvm：EACH 的轮已按计划事件执行，节点本身不执行（`src/stdlib/std/nvm/nodevm.cpp:817–823`）；fvm 在 `fvm/compile.cpp:635` 处理。两者单线程，原子天然成立。
- prl：`src/stdlib/std/prl/taskflow.cpp` 里没有 EACH 的处理（grep 无）；算子经 `camel::execute::callOperator`（taskflow.cpp:1995, 2205）调用，已有 `std::atomic`/`std::mutex` 只用于调度。EACH 轮并行属于 each 族计划，本页的 prl 项依赖它。
- Python：`src/stdlib/python/embed.h:317` 起每次操作 `PyGILState_Ensure/Release`；"每次调用持 GIL"成立，见 C5。

## 2. 工作项（依赖序，每项不超过一天）

### A. 三个值原子操作（无依赖）
**文件**：`src/stdlib/state.cml`、`src/stdlib/state/module.cpp`、`src/stdlib/state/ref.h/.cpp`。
1. `ref.h` 的 `RefBox` 加 `std::mutex`（或对 `inline_` 用 `std::atomic<slot_t>`；有 GC 根的内容用互斥更安全，因为根的重写不是单字原子）。`get`/`set` 在锁内读写。加 `fetchAdd(n)`、`setIfNull(v)`、`compareAndSet(e, v)`，各在一次加锁内完成；`compare_and_set` 的相等按槽值比较，只对标量类型开放，其余类型编译错（装箱值的相等语义要另问，见风险）。
2. `state.cml` 加 `fetch_add::<T>(r: Ref<T>, n: T) => T`（T 受限数值，沿用 `get` 的写法用 `#op('state:fetch_add')`，`uses var r`）、`set_if_null::<T>(r: Ref<T?>, v: T) => bool`（需要 `Ref` 内容可空，核对可空裁定 `camel-rulings-2026-10-11`）、`compare_and_set::<T>(r, expected: T, new: T) => bool`。
3. `module.cpp`：三个内核入 `kernels()`；效应记录用现成的 `writes` 规格（`ReadModifyWrite`，Handle，操作数 0），结果别名 `Fresh`（`fetch_add` 回旧值、其余回 bool 不是 Ref 里的对象）；`table.declare` 加三项，`pure=false`。
4. 删除 `update`（第 1 节）。
**验收**：`let r = Ref<int>(0); r.fetch_add(3); r.get()` 输出 `3`，`fetch_add` 返回 `0`；`std::gir` 里三个节点各带 `state::Ref` 的 RMW；nvm、fvm、prl 三后端同值；`update` 出现在源码里为未知名错误。

### B. `exclusive` 修饰词（无依赖，可与 A 并行）
**文件**：`resource_modifiers.h`（词表末尾加 `"exclusive"`）、`resource_semantics.h/.cpp`（加字段 `exclusive`，`hasModifier`/`setModifier`/`toString`/`uniteModifiers`/`any` 全按表位序更新）、`parser.cpp:1256` 注释、AST 与两个打印器（`src/tools/format/fmt.cpp`、`parse/ast` 的 `geneCode`）、`src/compile/src/gct/builder.cpp:1047` 的冲突组合。
- 组合规则：`exclusive` 与 `unordered` 同写互斥（新 `ResourceModifierConflict::ExclusiveUnordered`，新诊断入 `src/kernel/diagnostics/registry.tsv`、`examples.tsv` 与 `messages/semantic.*`）；`exclusive` 与 `readonly` 同写也拒（只读无需排他）。
- 规则本身放进 C 的检查里（需要 `atomic` 区域才能判断"在块内"）。本项只落记录、解析、打印和组合冲突。
**验收**：`resource conn exclusive` 解析通过，`camel inspect --resources` 列出 `exclusive`；`resource conn exclusive unordered` 报组合冲突并带源码位置；C++ 注册与 `.cml` 声明一边写一边不写时 `resourceIdentities` 报不一致。

### C. `atomic` 块（依赖 B；规则 C4 依赖 each 计划的 `E.unordered`）
**C1 语法与区域**（`parser.cpp`、`token_kinds.def`、`builder.cpp:366`、`stmt.h`、`fmt.cpp`）
- 新关键字 `atomic`，`stmtBlock : (SYNC | ATOMIC ('(' expr (',' expr)* ')')?)? '{' stmtList? '}'`；`startsStmt` 与 `isModifier`（parser_impl.h:438）、`parser.cpp:480` 的分支要认它。`StmtBlockLoad` 加 `atomic()` 与列表子节点。嵌套 `atomic`（语法上块内再出现）在 GCT 建树时报错（诊断带位置）。
- 区域：`GCRegionKind` 加 `Atomic`（`graph.h:544`），并同步 `isControlRegionKind`（563；Atomic **不是**控制区域，不跳过）、`gc_graph_view.cpp:414`、`draft_view.cpp:496`、`draft_regions.cpp:160`、`graph_edges.cpp:1115`、`txn.cpp:602`、`regionkind.cpp:25`、`autodiff/pullback.cpp:465`、`opt/generic/generic.cpp:628`、`tiles` 两处、`fact_persist.cpp`、`gir_canonical.cpp`、`gir.cpp`、`program_emitter`。规则：凡出现 `GCRegionKind::Block` 的穿透处都要判断 Atomic 的同类处理（照 Inline/Block 看透），不要漏。区域头存"锁集合"（`GCRegion` 加一个属性槽，或经 `setRegionAttrs` 挂节点属性，按 `builder.cpp:1989–1993` 的 Block 先例）。
- 在构建时按 `InsertRegionScope`（builder.cpp:1977–1994）开区域、写入块内节点，**不**设 `synced_`（原子不等于有序；块内按书写序是普通函数体规则）。

**C2 足迹推导与清单检查**（`builder_resources.cpp`、`builder.h`）
- 块结束时对块内节点求 `footprintOf(graph, only=块节点集合)`（`builder_resources.cpp:976` 已有 `only` 参数）。无列表：锁集合 = 足迹里所有 `Handle`/`Foreign`/`Ambient` 资源；碰到无效应记录、算不出足迹的算子（`NodeResources::declared==false` 或 `anyOf` 非空）→ 编译错误。
- 有列表：每项按资源身份解析（Handle 用值，Ambient 用名）。检查：列了没碰 → 警告（新 `SemanticDiag::AtomicListedUntouched`）；碰到的 `exclusive` 资源不在列表 → 错误；其余没列资源不加锁。
- 锁集合在编译期只能得到"哪些资源槽"；Handle 的具体身份运行期才有（见 C3），所以区域上存"绑定表"：每个锁项 = (资源类, 键, 值节点 `value` 或空)。
- `std::gir` 标注：`src/stdlib/std/gir/gir_metadata.cpp` 加区域的 `locks=[…]`；`gir_canonical.cpp` 与 `gir.cpp` 同步，提交 `test/plans` 金标。

**C4 `exclusive` 规则与冲突判定**
- 在 `E.unordered` 的 EACH 体内（含从体内可达的被调用函数，用 `footprintOf` 的传递性），任何对 `exclusive` 资源的访问若不在 Atomic 区域内 → 错误"`exclusive` 资源 X 在 each 体内必须放进 atomic"，位置取访问节点。
- 冲突判定：`requiredOrderings`（`resources.cpp:1274`）里，两节点同属一个 Atomic 区域、或区域锁集合覆盖它们共同冲突的资源时，对子视为"不可分整体与外部"的关系：不同轮的两个 Atomic 区域若锁集合相交则互斥（运行期串行化），不判违规；若一个在区域内另一个在外且资源未被锁住（列表缩小的情形），仍按 `E.unordered` 报"轮间冲突"。只由第 3 层原子操作构成的对子，同样视为已守住（它们对 `Ref` 声明为原子 RMW，按 A）。
- "在 each 族体外写 `atomic`"给警告（设计第 56 行）。

**C3 运行期锁管理器**（新文件 `src/kernel/include/camel/execute/atomic_locks.h`、`src/kernel/execute/atomic_locks.cpp`；接线在 `exec_plan.cpp` 与各后端）
- 数据结构：`LockManager`，全局按资源身份 → `std::mutex`（身份：`RefBox*`/`ForeignResourceObject::resource()`；Ambient 用名字符串的稳定地址；外部资源用各自的身份）。规范顺序 = 先按资源类序、再按身份（地址）排序，一次全部取到；用 RAII 守卫，出口与异常（`throwRuntimeFault` 路径）都释放；无回滚。Handle 的引用计数与 GC 不能让身份在持锁期间失效：守卫在持锁期内持有 `ForeignResourceObject` 的引用。
- nvm：区域的进入/退出事件（`nodevm.cpp` 里区域事件，类 LOOP 的计划事件）调用 `LockManager`，单线程时可直接略过取锁但仍算身份（保证同一程序行为一致，便于后续切并行）。fvm：`compile.cpp` 把区域降成一对 `LOCK_ENTER`/`LOCK_EXIT` 字节码（跳出走异常表）；jit 同处理或回退到字节码解释，按现有 jit 对未知节点的约定。prl：区域是一个任务，任务入口取锁、任务体出口放锁；锁序规范，且不得在持锁时阻塞等待其他调度任务（`taskflow.cpp` 的 `blockingWaitNesting` 机制，341 行起，需确认持锁块内无同步等待点；块内调用图则作为同线程内联执行）。
**验收**：见第 3 节 3.4。

### D. 各资源每次访问原子的责任（依赖 A 的 `RefBox` 锁）
| 资源 | 现状 | 动作 |
|---|---|---|
| `Ref` 的 `get/set` | `RefBox::get/set` 无同步（`ref.h:54–57`） | A 之后在锁内，已成立 |
| 控制台 `print/println` | `io/println` 在 `builtin.cpp:366–369` 经 `__op_println__`；另有 `src/stdlib/io/operators.cpp:219–226` 的 `std::cout << … << std::flush`（一次 `<<` 写完整行，但两次 `<<` 之间可被切开） | 需读 `__op_println__` 实现：整行拼成一个字符串一次 `fwrite`，或持有进程级输出互斥；并行 each 前必须做 |
| 文件写（io 模块） | 未核实 | 一次写调用持文件对象互斥 |
| Python | 见 E | 无 |
| 其余（`rendezvous_point unordered` 等测试资源 `src/stdlib/test_support.cml:17`） | 声明 `unordered`，实现是测试内核 | 不动 |

### E. Python 桥接
- 每个 Python 操作在 `embed.h` 约定的 `PyGILState_Ensure/Release` 内跑完整调用（`embed.h:46–47` 注释与 317 起），所以"一次调用原子"成立：GIL 保证解释器级互斥，但**不**保证两次调用之间；符合设计表第 71 行。
- 缺口两点：①多线程并行 each 时，对象创建的 `Ensure` 要由调用线程自己的 `ThreadState` 做（现已是 `Ensure`，可重入）；②调用中释放 GIL（如 `time.sleep`、IO）时，别的轮可进入——所以"每次调用原子"只指解释器状态，不指被调用函数的语义。写进 Python 资源的文档，不加代码；需要连成整体用 `atomic`。

## 3. 验收用例

3.1 **不用原子操作丢更新（非确定）**（prl 后端）
```camel
let n = 1000
let count = Ref<int>(0)
each for i in 0..n do count.set(count.get() + 1)
println(count.get())
```
期望：编译时提交检查对 `get`/`set` 在 each 体内的冲突报"各轮对 `Ref` 冲突，且不在 atomic 内、也不是原子操作"（具体归类取决于 each 计划的诊断名）。用 `unsafe`/测试开关绕过后，prl 多次运行的输出 `≤ 1000`；断言写成 `count <= n`，不写等号；nvm 单线程恰为 `1000`（单线程的一种合法交错），这条不进"各后端逐字节相同"。

3.2 **`fetch_add` 精确**
```camel
each for i in 0..1000 do count.fetch_add(1)
println(count.get())
```
期望 `1000`，nvm/fvm/prl 一致；提交检查通过（原子 RMW 与原子 RMW 视为已守住）。

3.3 **`set_if_null` 先到先赢**
```camel
let first = Ref<int?>(null)
each for i in 1..9 do first.set_if_null(i)
println(first.get() != null)       // true
```
再加一轮断言：`first.get()` 的值属于 `1..8`；并行运行 100 次，每次恰有一个返回 `true`（把每轮的返回值收集成数组，计 `true` 的个数 `== 1`）。

3.4 **`atomic` 块读判写**
```camel
let account = Ref<int>(100)
each for i in 0..20 do {
    atomic {
        let b = account.get()
        if b >= 10 then account.set(b - 10)
    }
}
println(account.get())             // 0，永不为负；恰好 10 轮成功
```
同时用显式列表：`atomic (account) { … }` 结果相同。`std::gir` 的块上标 `locks=[account]`。

3.5 **`exclusive` 不在 `atomic` 内使用（拒）**
```camel
resource conn exclusive
...
each for i in 0..4 do conn_send(conn, i)       // error
```
诊断：错误，位置落在 `conn_send` 调用，文字含"`exclusive` 资源 `conn`"与"放进 `atomic`"。把调用包进 `atomic { conn_send(conn, i) }` 后通过。

3.6 **嵌套 `atomic`（拒）**
```camel
each for i in 0..4 do atomic { atomic { account.set(0) } }   // error: atomic 不能嵌套
```
位置在内层 `atomic`。

3.7 **列表项未碰（警告）**
```camel
each for i in 0..4 do atomic (a, b) { a.set(i) }             // warning: 列出的 b 在块内未被访问
```
并另测：`atomic (a) { a.set(i); conn_send(conn, i) }`（`conn` 为 `exclusive`）为错误；`atomic (a) { a.set(i); b.set(i) }`（`b` 非 exclusive、未列）通过，且运行期只锁 `a`。

3.8 **出错也放锁**：块内 `panic`/故障后，同一资源在下一轮仍可取到锁（单测里用两个并行块，第一个故障）；不回滚：故障前的 `set` 结果可见。

3.9 **无足迹算子（拒）**：块内调用无效应记录的外部算子 → 编译错误，不猜。

## 4. 风险与待问

- 本页引用的 each 计划与 `E.unordered` 标记未落地：C4 与 3.1 的诊断名要等它定。
- `Ref<T?>` 与 `set_if_null` 依赖可空类型的现状（裁定 2026-10-11）：先核对 `Ref` 能否装可空，不能则 `set_if_null` 的类型要另问负责人。
- `compare_and_set` 的相等：标量按位，引用类型（字符串、记录）的相等语义要定，建议先只开标量。
- `update(f)` 的删除会破坏现有测试与示例，要全仓 grep；这是设计要求，不留别名。
- 锁身份在 GC 移动对象时必须稳定：用 `RefBox*`（堆外）而非槽值；`atomic` 内禁止产生新的 `Ref` 并立即锁它，除非列表为空时从足迹得到。
- prl 内 `atomic` 区域持锁时遇到阻塞等待（`taskflow.cpp` 的 `blockingWaitNesting`）可能死锁：需要在 C3 中实证块内无等待，否则把块体整个同线程内联。
- 控制台一次 `println` 的原子性：`operators.cpp:219` 的写法分两步，需统一为一次写。
- 区域种类新增要改的位置多（C1 清单）；漏一处会让 Atomic 被当作未知区域导致优化遍越界重排。建议先加一个"枚举全部 `GCRegionKind` 使用点"的测试。
- `exclusive` 资源在 each 族体外、`atomic` 块外是否提示：按设计倾向不提示。

## 5. 决策者补充（2026-11-29）

- **`update(r, f)` 不删，改用 Camel 写**：它现在是一个收函数、替程序执行函数的算子，这正是要去掉的形状。改成库里用 Camel 写的普通函数——先 `get`、再算、再 `set`，交回新值——不再是 `#op`。它在 `each` 一族里不是原子的，文档里写明：要原子就用 `compare_and_set` 写成"读、算、比较并交换，失败重来"，或放进 `atomic` 块。
- **`set_if_null` 用在 `Ref<T?>` 上**：值是可空类型的 `Ref` 才有这个操作，`race` 的"先写的赢"就是 `Ref<T?>`。
- **`compare_and_set` 的相等用语言自己的 `==`**（按结构比）：语义上对所有能用 `==` 比较的类型都成立。第一步只实现标量、`bool` 与 `string`，其余类型给出"暂不支持"的编译错误并点名类型，以后再扩；不另定一套"引用相等"，Camel 的值没有引用身份，句柄另说。
- **轮间无序的标记**：名字以 `internal/plans/2026-11-30-each-family-implementation.cn.md` 为准（那份计划随后推上来）；本页的 `E.unordered` 是占位，落地时统一成那份的名字。
