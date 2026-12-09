# 流 S2 的交接口（落笔前停在干净的树上）

本页是**可交接的起点**：接手的人不用重新读树。读数取自尖 `ebf1f26ea8`，枝
`lane/release-0-3-0-streams-s2` 由它起，**0 笔、`porcelain 0`、未推**。

## 一、为什么派工前先核树（三个先例，同一个形状）

| 项 | 规格说的 | 树上的实况 |
|---|---|---|
| 流 S0（删线性检查与 `tee`） | 未落 | **已落**：`0cf0730995`（12-07，57 files `+914/−2520`，`is-ancestor` exit 0） |
| 流 S1（`NodeWalk` + 活动帧） | 要做 | **已落**：`f37ea400b9`、`c5c83faa09`（`NodeWalk`/`run`/`ActiveFrameStore`/`StreamRuntime` 全在；`frame.h:672-674` 自陈"Nothing creates one yet"） |
| 值表示第一刀的 `Ref` 盒子 | 最小件 | **`rtdata` 里没有这个类**；真身是标准库 `state::Ref`（外部资源对象，本来就在计数） |

⇒ **规格页是计划，树可能已经把它做完了。** 判工前第一条命令是"它现在还在不在"。

## 二、S2 八条的现状（能验 / 不能验）

**能验**（有确定判据，可逐条 PASS/FAIL）

- `yield` 表达式与文法（不在，仍是语句：`parser.cpp:1348`、`ast/builder.cpp:879` 的 `ExitType::Yield`）
- 生产者判定与三种反例（不在；只有 `YieldRequiresStreamHead`，`gct/builder_func.cpp:523`）
- `StreamInValuePosition` 等新诊断（`git grep` 逐条 = 0）
- `stream.cml` 重写（不在，仍是 15 条声明、184 行的老步进闭包库）——**要等编码落地才编得过**

**不能验（骨架，判据只能是"构建过 + 现值计划 `fail: 0`"）**

- `loop_frame.h` 的消费者一侧（238 行，`eachIterableArray` 遇非数组直接 `RuntimeFault`）
- 拉取协议 `PullResult next(Activation&)`（不在）
- `Frame` 上的迭代表（不在；`exec_plan.h:137 cursorSlot` 有字段、**0 个读者**）
- `std:op/yield` 算子登记（不在：`nodevm.cpp:344-352` 自陈 "not registered"）
- 后端 2.4/2.6/2.8

## 三、卡点与处置

`exec_plan.h:132-137` 的注释写「活动表在**帧上**、收集器跟帧走」，而 `Frame`（`frame.h`）里没有这张表。
在 `Frame` 上加表＝改值/帧布局，与值表示那条线同区 ⇒ **不做**。本枝先做可验的前端一片。

## 四、笔 1（文法）的 9 个落点

`git grep -n 'RetStmt' -- src test scripts` = 15 处 ⇒ 9 需要、2 不用、4 随改。

```
1  src/parse/include/camel/parse/syntax/node_kinds.def:53   加 CAMEL_NODE(YieldExpr, Expr)（类别列落现有 Expr）；RetStmt 注释改 'return' dataList
2  src/parse/src/syntax/parser.cpp:461-463                  语句分派：KwYield 改走表达式入口（只留 KwReturn → parseRetStmt）
3  src/parse/src/syntax/parser.cpp:1348                     parseRetStmt 只留 'return'；新增 'yield' dataExpr 规则
4  src/parse/src/syntax/parser_impl.h:283                   加 parseYieldExpr() 声明
5  src/parse/include/camel/parse/ast/builder.h:163          加 visitYieldExpr 声明
6  src/parse/src/ast/builder.cpp:243-244 + :879             分派加 case；yield 分支拆出为 visitYieldExpr（仍产 ExitStmtLoad(ExitType::Yield) ⇒ 下游一行不改）
7  src/tools/format/fmt.h:708 + fmt.cpp:1048                加 visitYieldExpr 实现
8  src/tools/format/fmt.cpp:2358                            加 CAMEL_FORMAT(YieldExpr)
9  test/plans/smoke/golden/cst.txt:33                       CST 金标，与文法改动同一笔重录
```

不用动：`src/compile/semantic/syntax_index.cpp:288`（`:367` 是 `default: return walkChildren(node)`，子节点本就会被遍历）、
图层 `node_kind_table.h`。

**这三处是静默的**：`ast/builder.cpp:234`（表达式分派 `default` 会把新种类吞成 `Value()`）、
`fmt.cpp:2358`（格式化落 `default:2509`）、`parser.cpp:461`（语句分派不改则 `yield` 永远进不了表达式位置）。
**它们都不会红。** 找法不是回忆，是**用旧种类当真值扫一遍**。

## 五、下一步的命令顺序

1. 改完 1–8 → `node scripts/check-grammar.mjs --write`，贴自检 rc=0
2. `camel-remote.ps1 -Plan test/plans/smoke -UpdateGolden -Entry <cst 那条>`：**重录那趟 FAIL 是正常的**（它就是"快照过期就红"）
3. 只读再跑同一份 → 期望 PASS
4. AST：`-Plan test/plans/feat/parse -UpdateAstHashes`
5. 点名 `parse` + `fmt` + `smoke` → 三份 `[SUMMARY]`，`fail: 0`
6. 新增 `test/cases/tools/grammar/yield_expression.cml` + 计划登记
7. `169` 红表逐名比：新红 0

## 六、四笔拆法与理由

1. **文法**（本页第四节）——单列因为 `NK` 是新节点种类，`ast_hashes` 会全量跳一次，与语义改动混一笔就读不出是谁变的
2. **生产者判定**（头写流类型且体里有交给它的 `yield`；`loop`/`each` 表达式体里有 `yield` 且值被用）+ 三种反例
3. **`StreamInValuePosition`**（`println(s)`、运算符操作数、`==`、`constas`、`#macro` 编译期值）
4. **余下新诊断**（`YieldOutsideStream`/`YieldInCondition`/`YieldCrossesGraphBoundary`/`ReturnValueInStream`/`ByOnlyWithEach`/`IterationSpaceNotSequence`）+ 计划登记

`stream.cml` 重写不在本枝：它一开工会改三个 `test/plans/feat/compile/stream*` 计划的用例面，**单独一张卡**。