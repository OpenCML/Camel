# 块身份哈希车道：现在到哪（交接）

车道 `lane/editview-a`，工作树 `D:\Projects\Camel-wt\editview-a`。审查项：决策者 D-1126-113 第 3、8、9、14 条。

**2026-11-29 复核**：本页所列的 ③⑨⑭ 三条已在 `origin/integration` 尖 `4b52a2fbf8` 上落地并有用例钉住，
不再是下一轮的工作。落地提交、修前/修后读数与 ⑨ 的位布局对照见文末「读数（复核）」一节。
本页前面的 `e3d9219c7` 等「已落」条目是交接时的状态：那一笔不在 integration，内容由 `abbcc71a6f` /
`2039567027` 重新落地。

## 已落

- `e3d9219c7` — `src/kernel/runtime/block_form.cpp`：`hashGraph` 进体前把 `ports_` 挪进 `outerPorts`，体走完挪回。修的是「调用返回后外层节点按被调函数的形参位置算」。**没有用例，因此这笔改动没有读数**，提交说明里已写明。
- 区域枚举的三个只读入口（不新增结构）：`src/kernel/include/camel/runtime/graph.h:753` `regionCount()`、`:756` `region(id)`（0 是体本身）、`src/kernel/runtime/canonical.cpp:176` `nodeRegion(ref)`。

## 仪器形状（下一轮从这里下笔）

```
src/stdlib/test/block_body.cpp:305-322  blocks{ {.what=..., .function=..., .text=kBodyText}, ... }
· 块体是**编译进 C++ 的文本常量**（kBodyText / kScaledText / kBranchHotText / kBranchChillText …），不在用例文件里
· 每个体编成独立程序后打 `BLOCK_BODY built <what> graphs=… nodes=…`；uri = `block:{:016x}`（blockFormHash）
· test/cases/runtime/block_body.py 读这些行做断言
```
**⇒ 已存在的缺陷盲点：`hot` / `chill` 这对区域块体早就在仪器里，但没有任何断言在比它们的 uri。** 区域缺陷一直没有读数，原因就在这里。

## 下一步三处落点（本轮范围，只到第三步）

1. `block_body.cpp`：加 `kAfterCallLeftText` / `kAfterCallRightText` —— 两个体都先调用同一个函数，回来后一个用参数 0、一个用参数 1（差异只在调用之后用哪个形参）；再各加一条登记 `{what="after_call_left"/"after_call_right", .function=...}`。
2. `test/cases/runtime/block_body.py`：断言这两条 uri **改前相同、改后不同**。
3. 读数两读，同一命令、同一批节点：`git checkout da4fdc318` 到 detached 跑一次贴哈希原文（改前同名），回本分支再跑一次（改后不同名）。

**说明：以上是对既有仪器加文本与断言，不是新造会进哈希的结构。**

## 之后（下一轮，不在本轮范围）

- 区域走遍：用 `regionCount`/`region`/`nodeRegion` 把每个区域的节点也纳入哈希（现在只有 `armCount`/`loopKind` 进哈希）；给 `hot`/`chill` 补 uri 断言，同样两读。
- 第 8 条：删 `operator_record.h` 上没人读的 `mayNotTerminate`，改 `facts.cpp` 注释；改前基线 `git grep -n mayNotTerminate` = 45 行（代码里只有 `operator_table.cpp:96` 一处填 + 该声明 + 该注释；文档/报告 40 余处引用不动）。
- 第 9 条：性质位打包与 FNV 哈希两份走样（`block_form.cpp` 少 `callsGraphs`/`readsGraphs` 两位）收成一个函数两处调用；「逐位相同」若现有入口不能同时喂两边，就报「打包收在一处」的 diff + 一处调用点原文并说明原因。
- 第 14 条：`std::cpp` 不设调用算子编号 —— 设上，或明确拒绝块算子并写理由（二选一）。

## 读数（复核）

基：`origin/integration` 尖 `4b52a2fbf8`。读数都在构建主机上取，同一入口：

```
internal/tools/camel-remote.ps1 -Path <worktree> -Plan test/plans/feat/runtime/block_body.plan.toml -Tier fast -Jobs 4
```

### ③ 区域身份：修前撞、修后不撞

**修前**：detached 到 `b04e4224be`（"test: two bodies that differ only in which state a loop's condition
reads"，2026-11-26 18:01；修复 `abbcc71a6f` 18:35 的祖先），同一计划：

```
[stdout] BLOCK_TRAITS loop_state_left uri=block:6d047bdeb540ebf6 pure=true mayFault=true
         mayNotTerminate=true foldable=true portable=4172bcca81b0e35e
[stdout] BLOCK_TRAITS loop_state_right uri=block:6d047bdeb540ebf6 pure=true mayFault=true
         mayNotTerminate=true foldable=true portable=18547d7eada1fc7b
[stdout] block_body uris: hot=block:947b3206386be1b9 chill=block:f0745acf619af92f
         hot_again=block:947b3206386be1b9 after_call_left=block:54b55eb84dbdf02e
         after_call_right=block:b3be8066c756d670 loop_state_left=block:6d047bdeb540ebf6 loop_state_right…（同左）
[stderr] AssertionError: ('block:6d047bdeb540ebf6', 'block:6d047bdeb540ebf6')
[INFO] stdout does not contain 'block_body: body_graphs=2 body_nodes=6 blocks=17 store=14
       block_calls=3 entry_nodes=76->77 entry_opers='
[SUMMARY] total: 1, pass: 0, fail: 1
```

⇒ **读法**：两个只在「循环条件读哪个 state」上不同的块体拿到同一个块名，`BlockPrograms::add` 只留第一个
（`store=14` 的断言不成立，实际 13）——静默丢一个，正是第 3 条说的缺陷。两行的 `portable` 哈希
（`4172bcca…` 与 `18547d7e…`）本来就不相同：**持久化那一侧早就分得开，缺的只是块形这一侧**。

**修后**：同一计划在 `4b52a2fbf8`：

```
[PASS] runtime.block_body.the_body_is_a_program_of_its_own  285.94 ms
[PASS] runtime.block_body.the_cpp_export_refuses_a_block_operator  101.07 ms
[SUMMARY] total: 2, pass: 2, fail: 0
```

落地：`abbcc71a6f`（区域进哈希：kind、在 owner 里的编号、形参端口按位置、区域出口交出的值）、
`2039567027`（递归回来恢复 `ports_`）。用例：`test/cases/runtime/block_body.py:204/207/211/219`。

### ⑨ 性质位的打包：两处收成一处的对照

```
改前  block_form.cpp    pure | elementwise<<1 | stateOnly<<2 | mayFault<<3 | mayNotTerminate<<6      （缺 bit 4/5）
      fact_persist.cpp  pure | elementwise<<1 | stateOnly<<2 | mayFault<<3 | callsGraphs<<4 | readsGraphs<<5 | mayNotTerminate<<6
改后  两处都 = camel::core::operatorTraitBits（src/kernel/include/camel/core/operator_table.h:318），bits 0..6 全覆盖，
      0xFF 仍表示「表里没有这个算子」
调用点 block_form.cpp:186、fact_persist.cpp:93；FNV 的两份同码合并为 src/kernel/runtime/fnv.h
```

**哪些块换了哈希**：只有 body 里出现 `callsGraphs` 或 `readsGraphs` 为真的算子的那些块体——它们的块名变了；
其余块名不变。**哪些没换**：所有不含这类算子的块，以及**全部便携/持久化哈希（一字节未动）**。

**旧哈希还能不能读**：能。两条旁证：① 持久化那侧的打包本来就含 4/5 两位，FNV 逐字节相同（同一份
little-endian 混合）；② 这笔提交没有改任何 golden（`git show --stat 57e84b334f`：只动
`facts.cpp`、`operator_table.h`、`operator_record.h`、`block_form.cpp`、`fact_persist.cpp`、`fnv.h`、
`block_body.{cpp,py,plan}`）——盘上的记录不需要重写、不需要迁移。块名（`block:{:016x}`）只由
`blockFormHash` 产生，全仓唯一调用点是测试仪器 `src/stdlib/test/block_body.cpp:409`，**不是任何落盘格式的键**。

落地：`57e84b334f`。用例：`block_body.cpp:439-450` 读位布局，计划的断言 `BLOCK_BITS stated=7f unknown=ff`。

### ⑭ `std::cpp` 与块算子：选「明确拒绝」

不设编号的原因写在代码里（`src/stdlib/std/cpp/function_emitter.cpp:1121-1140`）：块的实现是**编译那一跑的
context 里 pin 住的程序**，编号是进程内的（`src/kernel/include/camel/core/operator_table.h:42`
"Ids are process-local: anything that leaves the process needs the URI text"），而 `std::cpp` 生成的是
**另一个程序**——它按安装包自建 context，里面没有那个块。给它编号只会把「没有 kernel」变成
「编号非空但查不到」，错得更晚。所以这里按「明确拒绝」收口：`blockPrograms().byUri(uri) != nullptr`
⇒ 在调用的节点上拒译，理由说清生成程序缺什么。

落地：`a7200249f5`（`std::cpp: a block's operator is refused where the call is`），用例
`runtime.block_body.the_cpp_export_refuses_a_block_operator`（`expect_exit=1`、
`TranslationRefused`、"calls the block operator 'block:"、"has no block in it"），`4b52a2fbf8` 上 PASS。
`feat/compile -Tier fast` 同尖基线：`total 2763, pass 2744, fail 13, known 6`。