# 这 16 格的 `PassEffectOrder` 是真诊断，账在优化器

**类型**：只读判断（**不改 `src/`、不改用例、不改模板、不加 `known_fail`、不推**）。读数取自枝
`lane/gauge-entry-value` 的树 `9ebc0e6314`（只多三个临时探针文件，已删）：run `20261129_170107_28052_vbum`
（13 条流水线，`test/plans/probe/pass_effect_order.plan.toml`）与 run `20261129_170303_38060_jeai`
（18 条单 stage，`pass_effect_order2.plan.toml`）。对象是 `var_pipelines.py --seed 20261008` 的 `p2`，
16 格里最小的一条（120 行），跑在 `std::opt` 下面的那 8 格全红。

## 0 一句话

**不是生成器造了非法程序，也不是诊断发得太宽：`p2` 不优化时照参考输出 15 行，前优化图里每一对变量读写都有边；
把它们变成"同一区域里一条读、一条写、中间没有任何边"的是重写——Camel 写的 `opt::inline` 单过一遍就够，
C++ 的 `std::opt` 是整条流水线才够，它属下的每一根 stage 单过都放过。账是优化器的。**

## 1 谁发的、判的是什么

发出点是**提交检查**，不是解析器，也不是某个 pass 自己的判据：

- `src/kernel/runtime/resources.cpp#orderIncomplete`（`:2263`）：在"这次提交碰过的区域"里找**第一对**
  没有通路的资源冲突访问，报文里"哪两个节点、哪个资源"由 `:2291-2301` 的 `std::format` 拼出；
- `src/kernel/runtime/resources.cpp#eachBodyWrite`（`:2321`）：EACH 体里的写单独判，理由是该 kind 的；
- `src/kernel/runtime/resources.cpp#reportCommitViolation`（`:2594`）：`CommitCheck::Order` 映射成
  `RuntimeDiag::PassEffectOrder`（`:2604-2605`），码 `0x040001B1`
  （`src/kernel/include/camel/core/error/diagnostics/messages/runtime.h:39`），文本在
  `src/kernel/core/error/diagnostics/messages/runtime.cpp:137-142`，规矩在
  `src/kernel/diagnostics/registry.tsv:501`；
- 两条提交路径都调它，`{0}` 因此有两种写法：pass 边界 `src/kernel/execute/pass.cpp:2831`（`{0}` 是 pass 名
  ⇒ `'std::opt'`）；图模块的 `commit` `src/stdlib/graph/txn.cpp:1196`（`{0}` 是 `'graph::commit'`
  ⇒ 走 Camel 的 pass 时是它）。

规矩本身（`registry.tsv:501`）：同一区域里两个访问到同一资源、至少一个写，必须有通路——data 边、sync 边、
order 边，或者区域的 GATE 输入。两支不同的臂是各自的区域，从不相问；循环体内一个、体外一个，通过
"代表其体的循环节点"排序。所以 `runtime.cpp:141` 那句 "an access inside a loop and one outside are
ordered through the loop node" 是**解释的尾句**，不是对这一对的描述。

一处容易读错的细节：`orderIncomplete` 会**跳过**"这次提交之前就已经无序"的那一对（`resources.cpp:2276-2282`），
它只判这次改动造成或碰到的那一对；图的发布提交由此不会替程序自己已有的无序背账。

## 2 优化前：有序

`(default)`、`std::fvm`、`std::cxx::inline`（连过五遍）三条都 exit 0、**15 行与参考逐字相同**；
`std::gir std::nop`（1023 行）也 exit 0、不报。`line2` 的源（`p2.cml:62-72`）依次是 `c += 2`、`let k1 = c + 0`、
`ign2(k1 * 3, c)`、`let k2 = c + 0`、`c += 1`、`rec0(0, 5, c)`、一支两臂都写 `c` 的 `if`、`let k3 = c + 0`；
前优化图里这些访问是一条链（节点与边都来自这次导出，编号与诊断里的编号不是一回事）：

```
N9F -> NA2 [label="0|0", type="NORM"];        # c += 2 的写 → k1 的读
NA5 -> NA8 [label="0|0", type="CTRL"];        # ign2 调用 → k2 的读
N9F -> NA8 [label="ORDER", type="ORDER"];
NA8 -> NAB [label="ORDER", type="ORDER"];     # k2 的读 → c += 1 的写
NA5 -> NAC [label="2|0", type="CTRL"];        # ign2 调用 → c += 1 的写
NAC -> NAF [label="0|0", type="CTRL"];        # c += 1 的写 → rec0 调用
NAC -> NAF [label="SYNC", type="SYNC"];
NAF -> NB6 [label="1|0", type="CTRL"];        # rec0 调用 → 臂里的读
NAF -> NB7 [label="2|0", type="CTRL"];        # rec0 调用 → 臂里的写
```

节点在导出的 `:471-505`（`N9F` = 写、`NA2` = 读、`NAC` = 写、`NAF` = `rec0` 调用、`NB6`/`NB7` = 臂里的读写），
边在 `:524-560`。前优化图没有"一对读写无通路"；同一张图被 `std::fvm` 提交过、跑出参考 15 行。

## 3 优化后：一对读写没有通路（原文）

`camel p2.cml opt::inline`：

```
(p2)/…/test/cases/probe/p2.cml:58:7: [Error]: 'graph::commit' committed a graph whose conflicting effects
are not ordered: node 7 of graph 'line2' (:var/get), in one region of graph 'line2', has no order against
node 56 of graph 'line2' (:op/assn_l), and at least one of the two writes (read variable / write variable):
no data edge, no sync edge, no order edge and no region's GATE input makes one wait for the other, so the
commit would publish two effects on one resource that the program leaves free to happen in either order
```

`camel p2.cml std::opt`：

```
(p2)/…/test/cases/probe/p2.cml:69:14: [Error]: 'std::opt' committed a graph whose conflicting effects are
not ordered: node 24 of graph 'line2' (a node), in one region of graph 'line2', has no order against node 65
of graph 'line2' (:var/get), and at least one of the two writes (write variable / read variable): …
```

两次判的都是**同一对**读数：一条 `:var/get`（读变量）与一条 `:op/assn_l`（写变量），同在图 `line2` 的一个区域里，
中间没有 data / sync / order 边，也没有 GATE。第一次的位置 `p2.cml:58:7` 正是被内联的 `ign2` 里那句 `c += 1`
——被拼进来的那条写。

## 4 18 条单 stage（每条只过一遍）

```
REFUSED: std::opt ; opt::inline
std::opt        exit 1  order-diag=true       opt::fold      exit 0  15 行
opt::cse        exit 0  15 行                 opt::dce       exit 0  15 行
opt::inline     exit 1  order-diag=true       opt::saturate  exit 1  （PassNeedsExtraction，另一回事）
std::cxx::inline exit 0 15 行   std::cxx::small exit 0 15 行   std::cxx::arm   exit 0 15 行
std::cxx::hybrid exit 0 15 行   std::cxx::devirtualize exit 0 15 行
std::cxx::specialize exit 0 15 行   std::cxx::fold exit 0 15 行
std::cxx::algebra exit 0 15 行   std::cxx::cse exit 0 15 行   std::cxx::dce exit 0 15 行
std::cxx::order  exit 0 15 行   std::cxx::saturate exit 1（PassNeedsExtraction，另一回事）
```

两条结论直接从这张表读出来：**Camel 的 `opt::inline` 一遍就够**；**C++ 的 `std::opt` 不行，但它属下的
inline / small / arm / hybrid / devirtualize / specialize / fold / algebra / cse / dce / order 单过都放过**，
所以这不是"某根 stage 坏了"能说清的，账记在"这条流水线的组合"上——本页不做组合的二分。

`std::cxx::inline` 单独一遍、以及 `var_pipelines.py` 的整条流水线里它连过五遍，两种都出参考的 15 行；
Camel 的 `opt::inline` 只一遍就出了第 3 节那对读写。两套实现分开保留正是为了这样比
（`src/stdlib/std.cml:336-345`）。

## 5 判词

**这 16 格是优化器的账。** 依据是三条读数，缺一不可：①程序不优化时合法（三条非 opt 流水线照参考输出 15 行，
其中含 `std::cxx::inline` 连过五遍）；②前优化图里这对读写有通路（§2，`std::fvm` 提交过）；③把它变成无序的是重写，
而且**同一对**在 Camel 的一根 stage 与 C++ 的一整条流水线下面都出现。诊断不是发得太宽：同一条规矩放过了
前优化图与上面十七根 stage 里的十六根。

## 6 复现

```
internal/tools/camel-remote.ps1 -Path <tree> -Plan test/plans/probe/pass_effect_order.plan.toml  -Tier fast -Jobs 1 -FetchFile out/gir-probe/report.txt
internal/tools/camel-remote.ps1 -Path <tree> -Plan test/plans/probe/pass_effect_order2.plan.toml -Tier fast -Jobs 1 -FetchFile out/gir-probe/report2.txt
```

程序由 `test/cases/linear/byref/var_pipelines.py` 的 `make_program(random.Random(20261008), 2)` 原样取出，
`opt::inline` 一条：`camel p2.cml opt::inline`；前优化图：`camel p2.cml std::gir std::nop`。
探针的三个文件（`test/cases/probe/p2.cml`、两个 `.mjs`、两个 plan 文件）在写本页后逐个删掉，`git status` 为空。