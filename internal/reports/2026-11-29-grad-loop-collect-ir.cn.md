# `loops.grad_loop_collect` 的"每轮一次分配"：中间表示里的落点

**类型**：只读定位（前期），**不改用例、不改 plan**；**④ 记 A 的判词**（A 本身是单独一笔 `8000c58038`，
只改 `builder_control.cpp` 的计数口径）。与 `internal/reports/2026-11-29-grad-loop-collect-alloc.cn.md`
（`bcc94c11a6`）交叉引用，**不改那张卡**：
那张卡证明"分配数随轮数线性、落点不在 `blocks()` 度量侧"，这一页说**落点在中间表示的哪条 state 上**。

## 程序（`test/cases/loops/grad_loop_collect.cml:11-15`）

```camel
with <w: float>
func sum_losses(n: int) => float {
    let losses: float[] = loop acc = [] for i in 0 .. n do acc->append<float(i) * w>
    return losses[0] + losses[n - 1]
}
```

## ① 中间表示里它是哪一种节点、哪一条 append 型 state

- 状态声明 `let losses: float[] = loop acc = [] …` 由 `Builder::inferLoopStateFromAppend`
  识别（`src/compile/src/gir/builder_control.cpp:4784-4837`）：它认的是
  **一个操作数是 state 口、唯一 With 输入是元素、元素类型可学** 的 `:op` 节点，
  条件是它恰好是 `appendArrayOper()`（`:4780-4782`，即 `camel::core::oper::Append`
  = `:struct/append_arr`，`src/kernel/include/camel/core/operator_table.h:147`），
  再把占位 `void[]` 重定型成 `float[]` 并 retarget 到 `append` 组（`:4812-4834`）。
- 同一条 state 还被 `Builder::collectLoopAppends`（`:4839-4957`）当成**收集槽**：body 的输出
  被改成 `(next state…, 被 append 的元素…)` 的 tuple FILL（`:4938-4955`，origin
  `gir.loop.collect`），loop 的值类型变成 tuple（`:4114-4120`），
  `setLoopCollectionCount`（`:4124`）把它标成"收集"。运行侧把它建成"一条收集数组、每轮
  O(1) 摊销追加"（`src/stdlib/std/exec/include/camel/execute/loop_driver.h:14-16`）。
- **所以同一条 state 在中间表示里有两个身份**：循环携带的 **state 数组**（程序读到的那个），
  与 **收集槽数组**（driver 每轮追加、程序看不到）。

`std::jgir canonical=true`（`std::macro` 之后，2 轮探针）的读数：`sum_losses` 的图 `g2` 里

| 节点 | 读数 |
|---|---|
| `n34 LOOP` | 体区 `regions[4].ports = [n7, n45, n12]`，result `n27` |
| `n12 PORT` | 类型 `float[]` —— 这就是 `acc` 的 state 口 |
| `n24 OPER :struct/append_arr` | norm 输入 `n12`，context 输入 `n23`（`:op/mul_d`，即 `float(i) * w`），control 输入 `n8` |
| `n13 FILL` / `n25 FILL` | 两个 arm 各自的 tuple FILL（`slots: [0,1,2]`）；`n13` 直接读 `n12`（那条 arm 把 state 原样交回），`n25` 读 append 结果 |
| `n27 JOIN` | 两个 arm 的交汇，body 的结果 |

⇒ 集合输出在这层**不是**一个新算子，而是"`:struct/append_arr` 型 state + 收集槽"这一对；
`acc` 的类型从 `[]`（`isEmptyArrayLiteral`，`:578-600`）学到 `float[]`。

## ② 那条 state 在循环体里被写几次、有没有预分配/成块增长

**每轮一次写**：body 里对 state 口 `n12` 的**唯一写**是 `n24 :struct/append_arr`
（`n12` 的两个用户：`n13` FILL 与 `n24`；前者只是把 state 原样交回）。
**没有任何预分配/成块增长的指令**：整个 dump 的算子里只有 `:struct/append_arr`（2 处）、
`:struct/len_arr`（1 处），算子表里能和数组增长有关的也只有
`:struct/append_arr` / `:struct/append_arr_owned` / `:struct/append_arr_in_place`
（`operator_table.h:147-148`）与 `:struct/copy_arr`，**没有 `reserve`/`grow` 算子**
（`Array::reserve` 是运行期内部接口，`src/kernel/core/rtdata/array.cpp:891-903`，图里没有对应节点）。

`:struct/append_arr` 是**复制**形式（"the plain form `append` writes"，`operator_table.h:145-146`），
每轮新数组 ⇒ 每轮一次分配。**编译期本来有一条把它改成 `:struct/append_arr_owned`
（"appends inside that storage"，`src/stdlib/std/builtin/executors/builtin.cpp:577-580`）的判据**：
`Builder::markLoopStateInPlace` / `markLoopStateInPlaceOne`（`builder_control.cpp:4959-5194`）。

**它在这里为什么没生效（探针读数，已实测；先前那版"推断"是错的）**：

- **区间 `for` 循环根本不进这条判据**：`visitLoopNode`（`builder_control.cpp:3006`）把区间迭代
  （`for i in 0 .. n`）交给 `buildStreamLoop`（`:4226`），`markLoopStateInPlace` 的唯一调用点
  （`:4106`）在这条路上不经过。探针读数（临时打点，跑完已删）：
  `[probe-entry] visitLoopNode` 后紧接 `[probe-entry] buildStreamLoop`，而
  `[probe-parent] enter …` / `[probe-inplace] …` **一次都没有** ⇒ 本用例的 append 从不被这条判据看过。
- **能进判据的形状是数组迭代**：`loop acc = [] for x in xs do acc->append<x * 2.0>`
  （对照程序）读数 `[probe-parent] enter stateCount=1`，
  `[probe-inplace] state=0 nexts=1 portUsers=1 initPriv=0 nexts: [kind=1 op=:struct/append_arr same=0]`
  ⇒ `:5105` 的那个等式**成立**（1 = 1），判据走完、append 变 `:struct/append_arr_owned`，
  1000 轮分配 **2**。
- ⇒ 先前的"`nexts.size()` 大于用户数所以被拒"**不是**本用例的原因；`nexts` 在同一状态单臂的情形下
  就是 1（`stateValues` 只在多臂/JOIN 的情形才比臂多，那时 `:5105` 用的是每状态每臂的 `nexts`，
  大小等于臂数）。

## ③ 候选修法（2–3 条，**一条都不选**，归决策者）

| # | 修法 | 改哪一层 | 数值语义 | `blocks()` 语义 | 代价/风险 |
|---|---|---|---|---|---|
| A | 让 `:5105` 的计数按"每个 arm 至多一个 holder"比（**已实现**，`8000c58038`） | 编译期一处（`builder_control.cpp:5105`） | 不变 | 不变 | 已量：**对本用例无效**（区间 `for` 走 `buildStreamLoop`，根本不到这条判据；1000/10/2 三点读数与改前逐字相同，见下节）。对能进判据的形状（数组迭代）也不变（本来就已经通过） |
| B | 让程序读到的就是收集槽那一趟建出来的数组：collecting 时把 state 的 append 结果移出 loop 值，收集槽成为 state 的值（每轮的复制 append 变死代码，由 DCE 删） | 编译期（`collectLoopAppends`、`loopValueType` `:4106-4120`）+ driver 的收集构建（`loop_driver.h:180-230`）+ autodiff tape（`pullback.cpp:2674` 也设 collectionCount） | 不变 | 不变，且**能到 1**（一趟、精确大小） | 三层联动，风险最大；`test/cases/loops` 与 autodiff 的既有取值索引都要看一遍 |
| C | 折中：保留两个身份，只把"每轮那一份"消掉 —— collecting 的 state 不再携带数组（`k` 少一个），由收集槽承担 state 的值；driver 的收集方式不动 | 编译期（`collectLoopAppends`）+ loop 值类型 | 不变 | 不变；分配 = 收集槽的每轮 O(1) 摊销追加（扩张次数，**不到 1**） | 比 B 小；但循环体里若读 state（本用例不读）就得退回旧路 |

**三者的共同前提**：`expected = 1` 要求"程序读到的数组只分配一次"。现存两条机制都不产生它——
state 的复制 append 每轮一次（读数），收集槽的摊销追加也只到"扩张次数"（源码）——
所以 A/C 大概只能把 1000 降到 ~log，**B 才是唯一对上用例注释
"the driver builds the array in one pass"（`grad_loop_collect.cml:5-7`）的形状**。这是判断，不是读数。

## ④ A 的判词（`8000c58038`，只改 `:5105` 一处计数口径）

- **A 对 `grad_loop_collect` 无效**：1000 / 10 / 2 轮三点仍是 `1000` / `10` / `2`，
  四行输出 `6.0 / 3.0 / 1998.0 / …` 与改前**逐字相同**；`std::jgir` 里仍是 `:struct/append_arr`（2 处）。
  原因见上：区间 `for` 由 `buildStreamLoop` 建，不经过 `markLoopStateInPlace`。
- **A 对能进判据的形状也不变读数**：数组迭代对照程序 1000 轮仍是 **2**（改前也是 2：
  该形状本来就已经满足 `:5105` 的等式，A 只是把等式换成"用者数 ≤ 臂数"）。
- 四层逐名 **新增 0 / 消失 0**：`feat/compile 2763/2744/13 known 6`、`feat/opt 1501/1497/4`、
  `feat/trans 105/101/4`、`feat/consistency 1201/1135/66`。
- ⇒ **A 不是本缺陷的修法**，它只是把一个计数口径写成了注释本来描述的意思（"one use in each arm"）。
  真正的落点是**区间/stream 循环这条路径上没有 in-place 判据**：要么让 `buildStreamLoop` 的
  state 也走同一判据，要么把收集/原地两条机制移到它前面 —— 两条都未选、未改。

## 未测（缺的仪器，点名）

1. ~~`nexts` 究竟算出几个~~ **已测**（临时编译期打点，跑完已删，见 ②）：单臂单状态时是 1，
   用户数也是 1；区间 `for` 的情形这条函数根本没进。
2. `:struct/append_arr_owned` 在数组迭代 1000 轮下的分配数 = **2**（实测）；
   区间 `for` 形状下若让它进 in-place，会是多少：**未测**（判据不到那条路）。
3. `blocks()` 数的是哪一级分配（`Block` 还是 `FixedArray`）：本页只引用了两张卡都成立的"线性"读数，
   没有拆到分配源；原卡已证明度量侧如实。

## 边界
- 只读：`test/cases/loops/grad_loop_collect.cml` 与 plan **未改**；探针不进树；
  `internal/reports/2026-11-29-grad-loop-collect-alloc.cn.md` **未改**。
- **A 之后的再读数**：树 `lane/order-bearing-terms @ 8000c58038`（含 A），宿主 `out/latest` 重建后：
  1000 轮 → `6.0 / 3.0 / 1998.0 / 1000`；10 轮 → `… / 18.0 / 10`；2 轮 → `… / 2.0 / 2`；
  数组迭代对照 → `1998.0 / 2`；`std::jgir` 里 `:struct/append_arr` 仍 2 处。
- ② 里那组 `[probe-*]` 行是**临时编译期打点**（`markLoopStateInPlace` / `markLoopStateInPlaceOne` /
  `visitLoopNode` / `buildStreamLoop` 的入口与每处 `return`），**跑完已从树里删掉**，A 那笔不含它。
- `[provenance]` 分配数读数（改前）：`camel test/cases/loops/grad_loop_collect.cml std::macro`
  → `6.0 / 3.0 / 1998.0 / 1000`；2 轮探针 → `6.0 / 3.0 / 2.0 / 2`；
  非泛型副本（去掉 `with <w>`，用 `2.0`）→ `1998.0 / 1000` ⇒ 与泛型无关。
