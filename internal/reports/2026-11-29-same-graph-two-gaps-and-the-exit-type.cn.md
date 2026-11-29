# `same_graph` 的两处缺口，与一条出口类型的实测

**类型**：只读定性（**不改 `test/tools/`、不改 plan、不改用例、不改 `src/`**）。树
`lane/order-bearing-terms @ 72818a5c18`，构建与运行都在宿主（`internal/tools/camel-remote.ps1`）。

**一句话**：`test/tools/writing-freedom.mjs#sameGraphReading` 不是"一个缺口"，是**两处**——节点内容键
跳过 `type`（`:367-374`），而**节点内容里保留着 `inputs[].source` 的原始编号**。**`region_roots`
那条 entry 今天红，根因在第二处，不在类型**；类型那处缺口是真的，但它是被另一处挡在后面才没显形。

## ① 量具的两处缺口

`test/tools/writing-freedom.mjs:367-374`（原文）：

```js
function nodeContentKey(node) {
    const content = {}
    for (const key of Object.keys(node).sort()) {
        if (key === 'id' || key === 'type') continue
        content[key] = sortedDeep(node[key])
    }
    return JSON.stringify(content)
}
```

- **缺口一（类型）**：`type` 与 `id` 一起被跳过；`renumberedShape`（`:379-388`）只读 `graph.nodes`
  与边，文档顶层 `types` 表**根本不在读的范围**。而规范形式里节点类型字段的名字**就叫 `type`**
  （整数下标，指向顶层 `types` 表；读数见 ②）。
- **缺口二（编号）**：被跳过的只有节点自己的 `id`；节点内容里的 `inputs[].source` **是原始节点编号**，
  照原样参与比较。⇒ 两句互不相干的语句一互换书写顺序，编号就换了，内容键必然不同。

**读数（缺口二的直接证据）**：把两份规范文档按 `nodeContentKey` 的口径重建（去 `id`、去 `type`，其余全比）：

```
content keys (id,type dropped) same: False                      ← 原样比：不同
content keys (+input sources dropped) same: True                 ← 再把 inputs[].source 去掉：相同
as-is first differing node set at graph 1
 A-only: {"inputs": [{"kind":"normal","slot":0,"source":"n0"}], "kind":"OPER", "payload":{"op":"rand:seed@1.0"}}
         {"inputs": [{"kind":"normal","slot":0,"source":"n2"}], "kind":"OPER", "payload":{"op":":io/println@1.0"}}
 B-only: {"inputs": [{"kind":"normal","slot":0,"source":"n0"}], "kind":"OPER", "payload":{"op":":io/println@1.0"}}
         {"inputs": [{"kind":"normal","slot":0,"source":"n2"}], "kind":"OPER", "payload":{"op":"rand:seed@1.0"}}
```

同一个算子（`rand:seed`）在一侧读 `n0`、另一侧读 `n2`——**结构相同，编号不同**，判据却读成"不同"。

**结论写死**：`region_roots.writing_freedom_of_two_writes` 今天红，**根因是缺口二（`inputs[].source`
不守恒），不是类型**。修缺口一不会让这条 entry 变绿。

## ② 类型差异的实测

两条写法 `test/cases/compile/region_roots/write_order_print_first.cml`（先 `println('alpha')` 后
`seed(7)`）与 `write_order_seed_first.cml`（反序），各跑 `std::jgir canonical=true std::nop`
（两次都 `exit=0`，两份文档各 **2802 字节**，探针在宿主 `/tmp/write_order_{print,seed}_first.json`）。

**顶层 `types` 表原文**：

```
print_first: [{"k":"none"}, {"exit":2,"k":"func","norm":[],"rest":false,"with":[]}, {"k":"void"}, {"k":"string"}, {"k":"int"}]
seed_first : [{"k":"none"}, {"exit":2,"k":"func","norm":[],"rest":false,"with":[]}, {"k":"string"}, {"k":"int"}, {"k":"void"}]
```

**`types` 表：不同——但只是顺序不同，内容集逐项相同**（`none / func / void / string / int` 五个都在）。
规范文档的 `types` 按**首次出现顺序**编号 ⇒ 换了书写顺序就换了编号。

**节点 `type` 下标（按 kind 对齐，不按编号）**：

```
print_first  DATA [1,3,4]  CALL [2]  OPER [2,3]  GATE [2]
seed_first   DATA [1,2,3]  CALL [2]  OPER [2,4]  GATE [2]
```

**按表解析成类型内容后**：`DATA` 相同、`OPER` 相同；**`CALL` 不同（`void` vs `string`）、
`GATE` 不同（`void` vs `string`）**。

⇒ **修法不能是"把 `type` 下标加进比较"**：两份表只是顺序不同，直接比下标会**立刻假红**。修法必须是
**"下标 → 按 `types` 表解析成类型内容再比"**（与 `inputs[].source` 一样，都得先按内容对齐）。

## ③ 语义后果（这一页要钉住的一句）

**两段互不相干的语句互换书写顺序，区域出口的类型就变了**（`seed` 在前面时出口 `void`、`println`
在后面时出口 `string`，`CALL` 与出口 `GATE` 一起变）⇒ **writing freedom 在类型层不成立**，而
`region_roots.writing_freedom_of_two_writes` 测的正是"两种写法是不是同一张图"。

这条 entry 今天的读数（单跑 `test/plans/feat/compile/region_roots.plan.toml`，run id
`pwsh-d40e5cab39874c2c`）：

```
[FAIL] region_roots.writing_freedom_of_two_writes           436.20 ms
[SUMMARY] total: 26, pass: 25, fail: 1
```

它的 stdout 原文（关键三行）：

```
[graph] seed_first differs first_difference_byte=1052 first_difference_offset=1053 line=55 column=19 print_first_bytes=2802 seed_first_bytes=2802
[graph] seed_first reads differs, and this group expects same-graph
  "type": 4,      ← print_first 第 55 行
  "type": 2,      ← seed_first  第 55 行
```

文字文件在宿主 `test/results/log/20261129_110011_63140_j95l/fail/compile.region_roots/region_roots.writing_freedom_of_two_writes/`；
`meta.failures` 原文：`["expected exit 0, got exit 1", "stdout does not contain '[graph] seed_first same_graph'"]`。

**三者合起来的口径**：①这条 entry 今天红，红在缺口二；②缺口一（类型）里**确实有真差异**，但被缺口二
挡在后面 ⇒ **今天没有"绿被类型盲区盖住"的实例**——类型盲区是**下一个**会咬人的缺口，不是当下这条红的
原因；③所以修的顺序上，先修缺口二让它"同一张图"的判据成立，再修缺口一定义"同一张图"含不含类型
（后者是**判据的口径问题**，得先有人定：出口类型不同还算不算 one canonical form）。

## 边界与 provenance

- 只读：`test/tools/`、plan、用例、`src/` **一行未改**；本页只新增报告页 + 索引重生成。
- 探针：宿主 `/tmp/write_order_print_first.json`、`/tmp/write_order_seed_first.json`（不在树里）。
- 本树 `git status --porcelain=v1 -uall` = **0 行**（提交本页前），HEAD `72818a5c18`。
- 读数命令：见 ②（jgir）与 ③（plan）；`same_graph` 的影响面见上一轮清点（受类型盲区影响的断言只有
  这一条 entry；其余 12 条走 `same_graph.py` 的逐字节判据或不是相等判据）。