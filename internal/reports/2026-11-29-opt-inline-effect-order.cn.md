# `std::cxx::inline` 提交被拒（`RuntimeDiag::PassEffectOrder`）：定位到拼接，未修

2026-11-29。车道 `lane/opt-effect-order`，树 `D:\Projects\Camel-wt\stdlib-reds`，起点
`0b218584fd`（`git status --porcelain` 空）。本页记**测到哪、哪些解释被读数否掉**，以及下一个人
从哪个函数接手。**本页不是结论：缺陷没有修，源码零改动。**

## 0 一句话

`std::opt` 在 var 数组程序上提交被拒，**拒在对的一对节点之间没有任何顺序**；顺着"哪一步丢了它"
查到底的结论是：**没有哪一步丢它——前端建图交出的图本来就没有**，发布时不问这道题，内联器把它
忠实克隆出来，克隆让这道题第一次被问到。五条"内联把边弄丢了"的解释都被读数否掉（见 §4、§6）。
**缺陷在 Build 阶段的顺序生成，不在拼接；本页没有修它。**

## 1 复现（两条，都不依赖任何未落地的枝）

- 落地程序：`benchmarks/rq1/fannkuch-redux/model.cml` —— `std::opt std::nvm` 拒，
  `node 82 … node 136 … (read variable / write variable)`。
- 手写最小程序 **R1**（15 行，`refused=True`，对 `29 (:var/get) / 36 (:op/assn)`，图 `main`）：

```camel
func work() => int {
    var perm1: int[] = [0, 1, 2]
    let st = loop k = 0, acc = 0 while k < 3 do {
        var s = 0
        loop i = 0 while i < 3 do {
            s = s + perm1[i]        // 29: :var/get
            i + 1
        }
        perm1[k] = 0                // 36: :op/assn
        (k + 1, acc + s)
    }
    return st.1
}
func main() => int sync { let v = work(); println(v); return v }
```

同一段代码**放进 `main`、不内联** ⇒ `rc=0`（R2）。⇒ 触发点是"`work` 被内联进 `main`"，
不是这段结构本身违法。

## 2 归因：只有 `std::cxx::inline` 拒

同一文件、同一命令逐 pass 跑：`opt::fold` / `opt::cse` / `opt::dce` / `opt::inline`、
`std::cxx::{fold,cse,dce}` **全不拒**；**只有 `std::cxx::inline` 拒**。
（`opt::inline` 是 Camel 写的那份，`std::cxx::inline` 是它的 C++ 对应项；两者在这里表现不同，
本身就是一条线索。）

## 3 删减链（每条都单独跑过，一次宿主跑一批）

| 变体 | 改了什么 | refused | 说明 |
|---|---|---|---|
| P6（40 行骨架） | 手写 fannkuch 骨架，无 `count_flips`、无 `count` | **True** | 对 28/67 |
| P6a | 去拷贝循环（`perm[i] = perm1[i]`） | False | 读 `perm1` 必需 |
| P6c | 去移位内循环 | True | 内层循环的写不必需 |
| P6d | `perm1[0]` 读换常量 | True | 循环里的读也不必需 |
| P9 | 去 `step` 循环，只留 `perm1[k] = 0` | **True** | 对 28/33 |
| R1 | 去 `perm` 数组、去内层循环里的写 | **True** | 15 行，对 29/36 |

**七个合成形状全绿**（`P1` 两循环共享数组、`P2` 同样在 `main`、`P3` 写循环后调读函数、
`P4` 数组作 `var` 参数、`N1` 嵌套双循环、`N2` 嵌套双数组互相写读、`N3` 嵌套 + `var` 参数）
⇒ **不是"两个循环共享一个数组"就能触发**；必须有"内层循环读 + 其后的写"这一对，
且**在外层循环体内**（Q1 同结构但无外层循环 ⇒ 不拒）。

## 4 两处嫌疑：定位原文与"都无效"

**嫌疑一：`src/kernel/runtime/draft_inline.cpp:2471`**（入口根接前驱）
```cpp
} else if (splicedBodyNeedsOrder(transaction, targetId)) {
    if (controlRegionOf(draft, targetId) == controlRegionOf(draft, pred)) {
        (void)draft.appendOrderDependency(targetId, pred);
```
`splicedBodyNeedsOrder`（`:1843`）对区域拥有者（`nodeOwnsRegions`）返回 false ⇒ 作为入口根的
LOOP 既不接链边也不接 order 边。按 `:1825-1826` 的注释"区域拥有者可以接 incoming wait"，
改成区域拥有者也算需要 order。**实测：R1 与 fannkuch 仍拒，对的编号一字不变（29/36、79/133）⇒ 无效。**

**嫌疑二：`:2080` 的 `waitsOn` 预算耗尽分支**（chain-end 清理 `:2090-2110` 会
`setSyncInputs(..., {})` 删链边）。把 `return true` 改成 `return false`（预算耗尽不再放行）：
**实测读数一字不变 ⇒ 也无效。**

两处改动均已 `git checkout` 复原，`git diff` 为空。

## 5 关键证据：这对在前端图里**本来就没有 order 边**

R1 的 `work` 图（`std::jgir std::nop`，未优化）里，读是 `g2n34 :var/get`，写是 `g2n37 :op/assn`：
```
EDGE normal g2n16(:var/new)[1] -> g2n34(:var/get)[0]
EDGE normal g2n16(:var/new)[2] -> g2n37(:op/assn)[0]
EDGE normal g2n36(:op/set_index)[0] -> g2n37(:op/assn)[1]
```
`:var/get` 只有一条 normal 入边、`:op/assn` 只有两条 normal 入边 —— **两者身上没有任何
sync / order / control 边**。前端图之所以合法，靠的是**数据路径**：
```
g2n34(:var/get) -normal-> g2n36(:op/set_index) -normal-> g2n37(:op/assn)
```
（BFS 实测 `PATH g2n34 -> g2n37 found=True`，路径就是这两条 normal 边。）
⇒ 内联丢的不像"一条 `appendOrderDependency`"，更像"跨区域的那条 normal 边"或"区域重建后的
成员顺序"。上一轮"该由拼接铺一条 order 边"的判词因此**作废**。

结构对照（同一程序、`std::gir` 的 cluster 与节点种类）：
- 拼接前 `work`：2 个 `LOOP`，2 个 `cluster_F0*`，`{DATA 15, PORT 10, OPER 15, FILL 2}`；
- 拼接后 `main`：2 个 `LOOP`，2 个 `cluster_F0*`，`{DATA 15, PORT 10, OPER 16, FILL 2, GATE 1}`。
⇒ **区域数量与种类都保住了**，所以差异在边/成员顺序上，不在"区域没建"。

## 6 决定性读数：两张表一模一样，而且前端根本不问这道题

给提交的 order 读数加了一段**临时**跟踪（`CAMEL_ORDER_TRACE` 环境变量，只在报拒绝处打印；已删，
`git diff` 0 行）：

```
INLINE    rc=1 traces=6
  ORDER_TRACE_COMMIT graph=main scope=43 already=0
  ORDER_TRACE graph=main
     x=29[node 29 of graph 'main' (a node) kind=15 order=0 sync=0 ctrl=0 norm=2]
     y=36[node 36 of graph 'main' (:op/assn) kind=11 order=0 sync=0 ctrl=0 norm=2]
  ORDER_TRACE_AT graph=work node=26[...] kind=15 order=0 sync=0 ctrl=0 norm=2
  ORDER_TRACE_AT graph=work node=33[:op/assn] kind=11 order=0 sync=0 ctrl=0 norm=2
  ORDER_TRACE_AT graph=main node=29[...] 同上
  ORDER_TRACE_AT graph=main node=36[:op/assn] 同上
FRONTEND  rc=0 traces=0
```

三条结论，都是读数：

1. **被拒的那一对里，x 是 LOOP 节点**（`kind=15`，`GCNodeKind::Loop`），不是"读数组的算子"；
   它和 `:op/assn` 的**局部边完全一样**：`order=0 sync=0 ctrl=0 norm=2`。
2. **内联前（图 `work` 的 26/33）与内联后（图 `main` 的 29/36）这两张表逐项相同**——拼接把
   这对原样搬了过来，没有丢任何一条边。按"看不出差别就报看不出"的口径：**看不出差别。**
3. **前端发布时根本不问 order 这道题**：`std::gir std::nop` 全程 `traces=0`，
   `ORDER_TRACE_COMMIT` 一次没打 ⇒ 发布那条路不走 `orderIncomplete`。

⇒ 判词更正：**不是"遍丢了先后"**。前端建图交出的图本来就没有这一对之间的顺序（与
`internal/reports/2026-11-29-effect-fact-two-layers-and-the-order-edge-gap.cn.md` 第 5 节
"前端发布的图本来就不合检查"完全一致），只是发布时不问，于是过；内联器**忠实克隆**了这张图，
克隆出的节点让这道题第一次被问到，于是拒。**缺陷在 Build 阶段的顺序生成，不在拼接。**

## 7 下一步（接手的人从这里开始）

1. 真正的落点是该报告 §5.3 的 W1：`Builder::orderEffectsOnOneResourceIn`
   （`src/compile/src/gir/builder_resources.cpp:1235-1440`）的第 1 步入口过滤
   （`isEffectNode` 问"是不是效应"，排序要问"有没有和谁冲突的访问"）。
2. 判据：R1 与 `benchmarks/rq1/fannkuch-redux/model.cml` 的 `std::opt std::nvm` rc=0 且值与
   不优化同；`feat/opt` 逐名 0 新红；`opt.each_node` / `comprehension` 不变；R1 进
   `test/cases/opt/inline/` 并加一行计划条目（期望值写明）。
3. 修法要动区域的顺序生成（多于一处小改）时，先出三行设计稿给协调者过目。

## 7 口径与材料

- 宿主读数一律走 `internal/tools/camel-remote.ps1`，`tier fast`；树锁被自己的 run 占住时用
  `-Cancel`（只结束锁记录里的 pid，不按名字杀进程）。
- **探针脚本对每个子程序加 120 s 硬超时**：批 2 有一轮因一个变体运行期不返回，把宿主 checkout
  的锁占住 30 分钟；这条是那次事故的直接产物。
- 探针（未跟踪，交回前删）：`test/cases/probe/lane_queens.cml`、`test/cases/probe/lane_queens.py`、
  `test/plans/probe/lane_queens.plan.toml`。
## 10 修法落地：建图器给"本体内造出的单元"记一条 value key（本轮）

**再下一层的读数**（枝 `lane/opt-order-build`，读完即撤，源码 0 改动）：把排序入口放行区域拥有者、
并让 `footprintOf` 对拥有者按整片区域算，前端图里**仍然一条 order 边都没有**——因为这张图
**56 个节点、`withkeys=0`、`unnamed=0`**：`:var/get`/`:op/assn` 明明读写 `perm1`，在建图器里却
一个资源键都没有。所以"入口多问一句"不是全部原因。

**落点与改法**（本枝，`src/compile/src/gir/builder_resources.cpp`，`reachOfOper` 的访问循环里，
`:847` 的 Handle 分支之后）：`access.resource.cls == Variable` 且该操作数**是本图内造出的单元**
（`isVariable`、非端口、非捕获）时，用既有的 `handleKeyOf` 求键，把键**只推进 `walk.valueKeys`**。
- **唯一的消费者**：`valueKeys` 在 `src/` 里共 9 处，全是声明、写入、拷贝与
  `orderEffectsOnOneResourceIn` 那一个读者——**只有排序读它**；`walk.reach`、containment、
  `isEffectNode`、`mayBeRecomputed` 一个字没动。
- **唯一约束**：同一个单元同键、不同单元不同键；键走 `handleKeyOf`（与句柄同族 `h<node>`），
  **不声称**与运行期句柄键字面一致——判据只比键相等。

读数：

| 读数 | 修前 | 修后 |
|---|---|---|
| `R1`：`std::nvm` / `std::opt std::nvm` | 8 / **拒** | **8 / 8** |
| `fannkuch model.cml --arg n=7`：`std::nvm` / `std::opt std::nvm` | 16 / **拒** | **16 / 16** |
| 前端图 `work`（`std::jgir std::nop`） | 45 边、**0 条 order** | 46 边、**1 条 order**：`LOOP(g2n25) → :var/get(g2n34)` |
| `test/plans/feat/opt` | 1501/1502（本条红） | **1502/1502** |
| `test/plans/feat/compile/ref.plan.toml`（尺子 `ref.one_box_two_names_order`） | 98/98 | **98/98** |

**要看清的一处**：新长出的 order 边是 `LOOP 拥有者 → 循环体内的 :var/get`，**不是**
`LOOP → :op/assn`。提交检查要的是"两个访问之间有路径"，
`LOOP → get → set_index → assn` 已经满足它，边落在读那一端就够了；**边落在哪一端由 `record()`
的先后决定，不为了对上某个节点去调记录顺序。**

**判据的可复用形式**（今晚第二次遇到"形状先对、读数才有意义"）：在这一类"前端图该不该有顺序边"
的问题上，稳的读数是 **`std::jgir std::nop` 下该图的 order 边数（0 → 1）**，而不是"有没有某一条
特定边"。端别会随 `record()` 的先后变（这一轮就落在 `:var/get` 而不是 `:op/assn`），拿它当判据
会把一次正确的修复判成红的。要加严就加"该图的读/写节点之间出现了一条 order 边"，别钉节点对。

**没取的判据**：wall 对照**未测**——它需要重编旧版二进制才可比，成本不值；本篇只把它当"数量级
参考"，不当作通过条件。