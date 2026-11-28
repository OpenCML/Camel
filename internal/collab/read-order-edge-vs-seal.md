# 读的顺序边：建边侧与 seal 侧对"什么算链上语句"给了两个答案

`D-1128-129`。这一页记的是**那笔被撤回的建边**和它撞上的那面墙，将来那笔修复从这一页起。

## 一句设计意图

**一次读是对它读到的那份资源的依赖，所以它必须留在那个资源上最近一次写的书写位置之后**
（`docs/design-principles.cn.md` 149「读是依赖，不是效应……效应就是写」；750「读图是对只读资源的
一次访问……不影响 pure」）。块体的读与块尾的 `commit` 是同一条资源上的读与写，它们之间的先后
不是"块体整块串行"，而是一条**资源访问给出的顺序边**——只有这样，变换与规则才看得见它。

## 实测：边建出来之后，撞在 seal 上

`af1a9d018a`（"a read of a resource takes an order edge at build time"，已从车道分支拿掉）把
`nodeTakesAnOrder` 改成"算子声明了访问就吃一条顺序边"。`feat/modules` 整层随即出现
**182 条甲**（扣掉自建探针 180 条真新红），几乎每条同一句：

```
[Error]: Pass 'std::opt' failed with an internal error: Runtime graph '__root__' breaks its edge invariants (N violation(s)):
  graph '__root__': sync edge 0 -> 5 ends on a node that is not a statement, a chain GATE, or the block's value (kind 0, data type 'string')
```

**读法**：那条边的终点是 `kind 0`、类型 `string` 的**数据值**——建边侧把"被读的值"当成了链上的
语句。这不是五个 bug，是**一处第二真相**：建边侧（`src/compile/src/gir/builder_helpers.h` 的
`nodeTakesAnOrder`，由 `builder_resources.cpp:1343` / `:1376` 当闸）与 seal 侧
（`src/kernel/runtime/graph.cpp:1862 isChainStatement` / `graph_placement.h:60-76`）**各自维护了一份
"什么算链上语句"的清单**，两处答案不同，于是建出来的边在 seal 那里不合法。

## 该落在哪里

**顺序边挂在"执行这次读的那个算子节点"上，绝不挂在被读的值上。** 一条边的一端是那条读的调用
节点，另一端是那份资源上最近的写；中间的数据链（返回值、操作数）不承载顺序。

## 两件事该一起做（`D-1128-129`）

1. **判定只留一处定义**：`D-1128-117` 已定"吃顺序 = 两端是效应节点、可能故障的节点、或访问了
   会被写的资源的节点"。这条判定现在住 `src/compile`（seal 调不到），而 seal 另写了一份
   （`isChainStatement` 按 traits 判）。**把它提到两边都能调的地方（kernel），让建边与 seal 调
   同一个函数**；seal 侧不再有自己那份"什么算语句"的清单。
2. **边落在算子节点上**，而不是它的返回值上（上一条的读法）。

**禁止**：为了绿在 seal 里单独加一类节点，或把 `breaks its edge invariants` 调宽一格——那是把
不变量削到能过，不是让两处对一个间题有一个答案。

## 谁该跟着动

- 建边侧：`src/compile/src/gir/builder_helpers.h#nodeTakesAnOrder`、
  `src/compile/src/gir/builder_resources.cpp:1343`/`:1376`
- seal 侧：`src/kernel/runtime/graph.cpp:1862#isChainStatement`、
  `src/kernel/include/camel/runtime/graph_placement.h:60-76`
- 判定搬家的落点与 `D-1128-117` 的"会被写的资源"那一位（模型格已交付
  `Record::accessesWritableResource`）由决策者/负责该格的 lane 定，不在这一页里定。

## 这一格现在的状态（未修好）

车道分支 `lane/c4-round-source` 只保留两笔：`63845ee572`（读声明：查询算子是草稿的读）与
`45f096735c`（块的体-序：正文语句按书写顺序、`commit` 最后）。**判据①不达**：块体的读仍会飘到
`commit` 之后（`Invalid argument of 'graph.nodes': the draft was committed or aborted already`，
`answer= -1`），因为那两笔都不产生跨节点的顺序边——`63845ee572` 只给出声明，`45f096735c` 只把
块体自己的语句串成一串、纯查询不进那条链（`cap-probe` 在干净父尖端上单独 cherry-pick 体-序那笔：
`[SUMMARY] total 2, pass 0, fail 2`）。

## 现尖（2026-11-29，`faaedbec4d`；本枝换底后 `2165d1934d`）

上文的读数与"判据①不达"是**那两笔在 `45f096735c` 一带**的结论，不跨尖沿用。现尖上"读是一份资源的
依赖、它要留在那次写之后"这条已经由 `graph.cpp` 的 `takesNoOrder`（`:1037`、写入 `:1158`、seal 检查
`:1843`）与 `spliceOrderEdgesOver` 表达；本枝换底后整层 `feat` 快层 `total: 9894, pass: 9706,
fail: 126`，与裸尖逐名相比新增 0、消失 1（`frontend.ast_record`）。