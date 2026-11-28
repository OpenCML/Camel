# 块里回调的一次编辑为什么排在 commit 之后：两个句柄，两个资源键

`D-1128-129`（格 3「edit/view 块写法」）。这一页记的是我这次量的三件事：**"补一条体→commit 的链边"
这个修法（下面叫 B）量下来一条边都没建出来**；**缺的不是链边**；以及**真正缺的是什么**。将来那笔
修复从这一页起。三条读数都在 `D:\Projects\Camel-wt\hdr-channel` 的 `lane/c4-round-source@1611cd0310`
（= `origin/integration@35c115adbd` + 5 笔）上量的，探针已删，命令与原文在本页内可复算。

## 一句现象

把 `examples/case-study/edits.cml` 的 `drop_print` 写成块写法、`erase` 写在回调里：

```cml
export func drop_print::<F>(p: F) => F! sync {
    return edit d = p {
        let prints = draft_nodes(d)->filter<is_print>
        prints->foreach<func (n: Node) => void {
            erase(n)
        }>
    }
}
```

跑 `std::nvm`，`erase` 报的是**草稿已经没了**：

```
edits.cml:121:13: [Error]: An error value reached the exit of 'main' without being handled:
InvalidArgument: Invalid argument of 'graph.erase': the draft was committed or aborted already
```

同一份树、换成块里的一条**直接**语句（`replace`，`edits::break_rate`）就是好的：提交被执行、由校验
按语义拒（`GraphInvalid … passes a Linear as ordinary argument 3 of 'train', which takes a float`）。
⇒ **问题只落在"回调里的编辑"这一类**。

## 一、B 是什么，以及它量下来的结果：一条边都没建出来

B = 让 `commit_of` 依赖**块体执行完成**（exec 节点），而不是依赖"最后一条写着的语句"：

- `src/compile/include/camel/compile/gct/tree.h`：侧表 `chainTailAfterBlocks_` + `setChainTailAfterBlock` / `chainTailAfterBlockOf`
  （块节点是 32 字节，事实放树边，和 `blockHeadModules_`、`whenClauses_` 同一个理由）；
- `src/compile/src/gct/builder_expr.cpp`：块体的 `execNode` 打标；
- `src/compile/src/gir/builder.cpp`：EXEC 处理末尾，打标块的 `res` 成为链尾（下一条语句从块**完成**接上）；
- `src/compile/src/gct/tree.cpp`：`Tree::clone` 把标记带到泛型实例化的副本 —— 第一轮**没带**，`edits::drop_print`
  是 `::<F>` 泛型的，块在实例化时被克隆，按节点指针查的侧表当场丢失，所以第一轮连"有没有效果"
  都测不出来；补上 clone 才是这一节的读数。

读数（`std::gir`，两次都 `BUILD_EXIT=0`，探针 `block_reads_draft.cml` 的块闭包图 `__g_63__`）：

| | 改动前 | 改动后 |
|---|---|---|
| 文件大小 | 11861 B | **11861 B** |
| run | `20261128_151100_81240_l8s0` | `20261128_152009_4056_7ndt` |
| 落盘时间 | 15:11 | 15:20:34 |

**两轮 DOT 没有变化**：文件大小相同（11861 B），`commit_of` 的入边逐条相同。严格的说法是
"**入边没有变化**"，而不是"逐字节 diff 过"——两次 fetch 落在同一个路径
（`test/results/fetched/fail/g3_gir/probe.g3_gir_block/stdout.txt`），前一份被后一份覆盖，
没有留下两份可 diff 的文件；要逐字节判定，下次把两次 fetch 落到不同文件名再比。
`commit_of`（`N10`）的入边改前改后都是：

```
N07 -> N10 [label="2|0", type="NORM"];      // 草稿那一个实参
N06 -> N10 [label="1|1", type="NORM"];      // 头那一个实参
N07 -> N10 [label="0|0", type="CTRL"];
N0D -> N10 [label="ORDER", type="ORDER"];   // 资源走查给体内一条语句的
N07 -> N10 [label="SYNC", type="SYNC"];     // 链边
```

⇒ **不是"边建了被调度忽略"，是 B 一条边都没建出来。**

## 二、为什么 B 必然无效：链边本来就在

同一份 DOT 里 `N07 -> N10 [SYNC]` 就是那条链边：**commit 已经排在它前面那条语句之后**。所以
"commit 抢在块体前面跑"这个假设本身是错的 —— 它没抢。

B 想补的那条边**已经在**，`erase` 却仍旧落在 commit 之后，这说明缺的东西不在"链"这一层。

## 三、缺的是什么：回调里的编辑不在那条链上，而且它是一个**不同的资源键**

回调 `func (n: Node) => void { erase(n) }` 是**另一个图的执行**，不是块体那条语句列表里的一条语句。
它到达草稿是**经节点句柄** `n` 到的；而"这次的草稿"这条资源的键是**句柄值本身**：

`src/kernel/include/camel/core/resource_semantics.h:71-73`（原文）：

```
    /// A value with identity a handle type declares (`#resource type Stream<T>`); the resource's
    /// name is the declaring type's qualified name, and the value node tells one handle from
    /// another (design effects plan 3.2). Two handles of one declaration are two resources.
    Handle,
```

于是：

- `commit_of(draft, over)` 的访问键 = **草稿句柄值**（`d` 这个名字读到的那个 `Graph`）；
- 回调里 `erase(n)` 的访问键 = **节点句柄值**（`n` 这个名字读到的那个 `Node`）。

**两个键，两个资源**，资源走查（`src/compile/src/gir/builder_resources.cpp` 的 `orderEffectsOnOneResource`
那条路）不会给它们之间建边 —— 它不知道这两个键说的是同一次编辑。这就是**整个结论的支点**：
`erase` 落在 commit 之后不是链没接上，而是**没有任何一处知道"它们是一件事"**。

## 四、A 是什么（以及为什么车道不实现）

**A** = 给"这一次编辑"一个**资源身份**：经这次编辑的任何句柄（草稿句柄、节点句柄、关系/算子句柄）
到达草稿的访问，都落到**同一个键**上。做到这一点，回调里的 `erase` 与 `commit_of` 自动落在同一条
资源上，走查就会把它们排成"erase 在前、commit 在后"，**不需要**任何一条新链边。

**但这是语义定义**（"什么算同一个资源"），按 `AGENTS.md`「它列为未决的问题归语言作者；不要临时定」
归**语言作者/决策者**，**车道不实现**。B 已回退（补丁留档 `D:\Temp\g3-optionB.patch`，7106 B），
树上不留这半笔。

## 五、我自己读错的两条归因（写在这里，因为下一个读的人会重犯）

1. **`the value of the node is still read` 是语义拒绝，不是"顺序正确"的证据。**
   `probe.g3_erase` 那次报这句话，我据此说过"erase 跑在活草稿上" —— 但这条拒绝只说明 **erase
   执行了**（它到达了草稿的存活检查并过了），**不说明它排在 commit 之前**。要区分"活草稿"和
   "commit 之后"，唯一的判据是草稿没了的那句话（`the draft was committed or aborted already`）。
   另外那次探针 `before=3 / after=3` 也不是"删不动"：我要删的 `42.0` 常量在优化里被折叠掉了，
   **根本没有节点可删**，过滤器一个都没命中。
2. **`drop_print` 的拒绝原文从 "committed already" 变成 "anchors its graph"，** **不是 B 的效果。**
   那一次是我把 `examples/case-study/edits.cml` `git checkout` 回了**旧写法**（旧写法是直接
   `erase`，不经回调），删掉的是 exit anchor，于是报的是 anchor 规则。**归因读错，改过来记**：
   验证 B 必须**保持块写法**，否则量的是另一个东西。

## 六、这次量出的口径（21:00 那一格）

- `graphs(d)`：**绿**（`probe.g3_reads_draft` PASS：`nodes={} 3` / `graphs={} 1` / `answer= 1`）。
- `replace`：**绿**（块里 `replace` 把 `x + 1` 的常量换成 `add_constant(d, 7)`，提交后的函数
  `answer= 7`；`edits::break_rate` 也仍以"提交执行、校验按语义拒"通过）。
- `erase`：**红，原因 = A**（回调里的编辑与 `commit_of` 是两个资源键，见第三节）。

## 探针与复算

探针五个文件（`test/cases/probe/editview/g3_erase.cml`、`g3_replace.cml`、
`test/plans/probe/g3_blocks.plan.toml`、`g3_examples.plan.toml`、`g3_gir.plan.toml`）**已删**，
不进仓库。复算用的命令与上文同形：

```powershell
pwsh -NoProfile -File .\internal\tools\camel-remote.ps1 -Path . -Plan '<plan>' -Tier fast -Jobs 2 `
  -NoGpuWatch -SlotWaitSeconds 900 -QueueOnTreeLock `
  -FetchFile 'fail/g3_gir/probe.g3_gir_block/stdout.txt' -FromThisRun
```

`-FetchFile` 必须与产生该失败的**同一次** `-Plan` 调用一起用 `-FromThisRun`：另起一次调用会得到
`the run did not write …`，白跑一轮（这条已进 `camel-lane` skill）。