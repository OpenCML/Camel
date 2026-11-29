# `trans.spelling.canonical_pairing`：一条按旧前提写的真红（`graphs` 没被改名）

工作树 `D:\Temp\each-fannkuch`，分支 `lane/each-fannkuch-payload`，父提交 `35b56708d9`
（`origin/develop` = `d01c5769b8`；本枝 12 笔未合）。这一页是判词的订正，不是代码：先前把这条红判成
「改名 `034436d3de` 没带上 `greedy.cml` 的这两处调用点」的记录红，并按那句话批了一个一行的改法。**那句话的前提是错的**，
改法编译不过，读数全部写在下面。

这条红属于「校验脚本自检」那五条：`test/plans/feat/trans/spelling.plan.toml` 里 `canonical_pairing`
这一项每次都报 `expected exit 0, got exit 1`。

## ① 前提订正：`graphs` 没被改名，被改的是导入行

- `graphs` **还在**，而且就是草稿用的那个查询：`src/stdlib/graph.cml:107`
  `export func graphs(d: Graph) => Graph[]`；它的 doc 在 `:103-105`：
  “The graphs of the draft, `d` included: every graph the function of `d` calls, directly or not, each
  once, in the order of their ids. Each is the draft of that graph, so a node read through one of them
  is a node an edit changes.”
- 与它并列的是 `graphs_of`：`src/stdlib/graph.cml:83`
  `export func graphs_of::<F>(f: F) => Graph[] when is_function::<F>()`——要的是**函数**。
- 用例这一侧：`test/cases/trans/spelling/greedy.cml:29` 的导入表里写的是 `graphs_of`，正文
  `:129` 与 `:140` 调的是 `graphs(d)`，而 `d` 是 `:128` 的 `open(f)`（`graph.cml:419`
  `export func open::<F>(f: F) => Draft<F>`）——`Draft<F>`，不是函数。
- 所以编译器的第一个错是**名字没导入**：`Unresolved reference: 'graphs'`，不是“函数改了名”。导入行是被
  `717ebc3f2e`（“graph: a draft's nodes are the nodes the queries read, so `region_of` reads the draft's
  own regions”）改成 `graphs_of` 的，正文没有跟。
- 派工批的改法是把正文两处 `graphs(d)` 改成 `graphs_of(d)`。读数（探针，run `20261129_100243_88028_sguc`）：

```
  greedy.cml alone: rc=0
  greedy::fuse: rc=1
    err: (writing_a)…/writing_a.cml:9:1: [Error]: An error value reached the exit of 'main' without
         being handled: PassNotApplicable: its library 'greedy' does not compile:
         SemanticDiag::WhenConditionUnmet: No candidate of 'graphs_of' applies to (<> (Draft<() => int>)):
         every candidate's 'when' condition is false. Candidates: (f: F) => Graph[] — when
         is_function::<F>().
  greedy::fuse_by_creation: rc=1
    err: (同一句)
```

`greedy.cml` 自己 rc=0（导入与正文现在都叫 `graphs_of`，模块能编译），红的是**用**它的地方：`Draft<F>`
不满足 `is_function::<F>()`。同一次 plan run `20261129_100220_74384_qd6q`：
`[FAIL] canonical_pairing`，`[SUMMARY] total: 3, pass: 2, fail: 1`。

## ② 真红：能编译，但用例自己那两条断言红

把导入表里的 `graphs_of` 换回 `graphs`（正文不动）能编译并通过第一段读数——探针 run
`20261129_100310_62340_aifw`：`greedy.cml alone: rc=0`、`greedy::fuse: rc=0`、`greedy::fuse_by_creation: rc=0`。

但用例仍红。run `20261129_100328_70512_nm4i` 的 `canonical_pairing` 全量 stdout（`-FetchFile` 取回）：

```
unfused  writing_a sha256 f49582b3ae6300fae31b9c9c2654a678f77125942ba182ab460ebc4709b4746d
unfused  writing_b sha256 f49582b3ae6300fae31b9c9c2654a678f77125942ba182ab460ebc4709b4746d
multiplications before the pass: 4
multiplications after the pass: 4
canonical by nodes     a=f49582b3… b=f2f5e7d7… same_graph=False
canonical by creation  a=f49582b3… b=f2f5e7d7… same_graph=False
FAIL: the two writings are two canonical forms after greedy::fuse: the transform read an order that depends on how the program was written
FAIL: the pass fused nothing (4 -> 4 multiplications), so the reading is vacuous: the greedy pairing found no pair of equal products in the canonical order
```

两条 FAIL 的出处是 `test/cases/trans/spelling/canonical_pairing.py:202`（拼成一句的两段）。
第 1 段（`unfused` 两份 sha256 相同）**过了**：两份写法在**已提交图**上确实是同一个规范形。红的是第 2、3 段。

根因不在导入，在**顺序**：`nodes` 对**草稿**答的是草稿自己的顺序，不是规范顺序。
`src/stdlib/graph.cml:97-99`：“A draft has no canonical order -- its places are the order its nodes were
made in, and the commit replaces them -- so a draft answers its own order”。而这条用例的前提是
“`nodes` 给的就是规范顺序”，它读的是 `open(f)` 之后的草稿 `d`（`greedy.cml:128`、`:139`）：
草稿的顺序是两份写法各自的顺序，于是 greedy 配对在两边看到不同的邻居，`4 -> 4` 一个也没合，
两份写法各得一个规范形。`717ebc3f2e` 动的正是这条语义（草稿答自己的顺序），用例按旧前提写。

## ③ 两条修法的代价

**(a) 重写用例。** 先 `graphs_of(f)`（`graph.cml:83`）拿**已提交图**的规范顺序，再把它映射到草稿上编辑
（`replace` 要草稿的节点）。代价中等：要证明“规范顺序 ↔ 草稿顺序”的对应怎么稳定——草稿的位置是创建顺序、
`commit` 会换掉它们，所以映射要么逐节点对齐（先比 `same_graph` 再按结构对齐），要么让 greedy 在对齐后的
序列上配对；改动落在 `greedy.cml` 的 `fuse_round`/`fuse_round_by_creation` 与 `canonical_pairing.py`
的读法。风险：这条用例本来就把“顺序”当判据，重写后仍脆——同一份程序的两次定型也要给同一顺序，那一点由
`same_graph` 那一段守，不是这次能顺手加固的。

**(b) 记进 `known_fail`，并写 `ends_when`。** 代价一行，`ends_when` 写“等草稿有规范顺序（`nodes` 对
草稿答规范顺序），或者 greedy 改成能吃草稿顺序”。**它必须写明不是“已修”**：今晚有两次“删 `known_fail`
当已修”的事故，所以这一条在 `ends_when` 满足之前不能从表里删；这条红的现状是“用例的前提没了”，
不是“缺陷被修掉了”。

两条都要裁，这一页只把代价写清。

## ④ 在 develop 上也成立

三个文件在 `HEAD` 与 `origin/develop` 上逐文件相同（`git diff --numstat HEAD origin/develop -- <三文件>` 为空）：

| 文件 | `HEAD` blob | `origin/develop` blob |
| --- | --- | --- |
| `test/cases/trans/spelling/greedy.cml` | `5946632d614a` | `5946632d614a` |
| `test/cases/trans/spelling/canonical_pairing.py` | `cda41fa97886` | `cda41fa97886` |
| `test/plans/feat/trans/spelling.plan.toml` | `4afa71a210d2` | `4afa71a210d2` |

所以这条红**在 develop 上也成立**，是既有红，不是本枝引入。

## 附：读数一览

| 用途 | run | 结果 |
| --- | --- | --- |
| 派工批的改法（`graphs_of(d)`） | `20261129_100220_74384_qd6q` | `[FAIL] canonical_pairing`，`total 3 / pass 2 / fail 1` |
| 同一改法的探针读数 | `20261129_100243_88028_sguc` | `fuse: rc=1`、`WhenConditionUnmet: No candidate of 'graphs_of' applies to (<> (Draft<() => int>))` |
| 换回 `import graphs` | `20261129_100310_62340_aifw` | 三个 rc=0 |
| 换回后用例自己的读数 | `20261129_100328_70512_nm4i` | `4 -> 4`、两条 FAIL |
| 五条自检红的基线（同批） | `20261129_094542_74940_v2kc` | 五条全 `expected exit 0, got exit 1` |

一次判据的用处写在这页的最后：**批一个改法之前，先核“被改的那个东西真的存在、真的叫那个名字”。**
这一笔里 `graphs` 一直在 `graph.cml:107`，而判词说它被改名了——两条读数（`graph.cml:107` 的声明、
`graph.cml:83` 的 `when is_function::<F>()`）就够把它拦下来，不用先改代码。