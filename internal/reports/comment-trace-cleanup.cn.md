# 一次机械清理注释里过程痕迹的记录

这一页记的是一件**只改注释措辞**的活，以及它踩到的四个坑。数值在这里没有正文有用：这活第一次批量改写时，
三分之一的句子被改成读不通的样子，而检查器照样显示"清掉了"。所以这一页的重点是**发现与修回的办法**。

## 一、这件事的范围

`scripts/check-process-traces.mjs` 拒收注释里的一类东西：裁决日期、决定它的提交哈希、铁律编号、重构阶段。
一次全树扫出 **469** 条命中，归一成三类（可一行级修 / 规则该放行 / 需人判）。只做了第一类：

- 范围：注释与计划散文里**能在一行内删掉/换掉、且那句话仍然成立**的 218 行（146 个文件）。
- 不动：判定逻辑（`scripts/check-process-traces.mjs` 一行未改）、`known_fail`、goldens、runner、任何 `expect_*`。
- 结果：**469 → 261**；之后另有一笔把计划散文与交接引用一起清掉，**261 → 26**（剩的 26 行是"工具自身的读写路径"
  与"规则该放行"两类，另记）。保留的行见第五节。

## 二、坑一：日期在行首时，正则吃掉了注释缩进

第一版用的是"整行替换"的规则，其中一条是

```
/\s*\b(20\d\d-[01]\d-[0-3]\d)\b\s*/g  →  ' '
```

它前面的 `\s*` 会把**行首缩进**一起吃掉，然后吐出一个空格。于是

```
 *        This is the configuration stage 0's acceptance reads.
```
变成
```
 * This is the configuration the first move's acceptance reads.
```

句子是对的，缩进没了。**共 32 行**：列表项 `//   * …`、粘输出块里对齐的列
（`//   total  graph=141  kind=15 …`）、示例命令行 `*   node scripts/bisect-merge.mjs …`。

**怎么发现的**：拿 `git diff -U0` 的每一对 old/new 比**行首空白长度**，凡是 `old 缩进 > new 缩进` 的逐条列出来。
**怎么修的**：不走正则，按 old 的缩进原样补回（32/32 命中，0 漏）。

## 三、坑二：`\s+([,;:.])` 会吃掉反引号里代码样本的空格

同一条整理规则里有 `/\s+([,;:.])/g → '$1'`（去掉标点前的空格）。它对正文无害，对**粘贴的样本**致命：

```
`(...values, ...their tangents)`   →   `(...values,...their tangents)`
`wrote ... re-hashed 228 line(s)`  →   `wrote... re-hashed 228 line(s)`
`editor extension ... and pypi a`  →   `editor extension... and pypi a`
```

**怎么发现的**：从每对 old/new 里抽出**所有反引号跨度的内容**做差集；凡是 old 里有、new 里没有的跨度，
一律人工看。

**怎么修的**：整行回滚到 HEAD（这类行本来就不该改——它们只是被前面的规则顺手改坏了）。

## 四、坑三：跨行括号里删日期，留下 `* ).` 这种残句

日期常常是跨行括号的一部分：

```
 * cannot show what it holds; the capture travels one level down as a value
 * 2026-11-16), so what leaves is a value nobody has to own.
```

直接删日期得到 ` * ), so what leaves is …` —— 整个括号的开口在上一行。**22 行**这样。

**怎么发现的**：扫新增行里只由标点构成的行（`^[)\](.,;:]+$`）、以及 `of/on/at/from/in` 后面紧跟标点的行。

**怎么修的**：分三种，逐行写死，不用通用规则：
1. **并进上一行**：上一行末尾的介词（`of`/`on`）去掉，把剩下的括号补回去
   （`…withdrew the state rule of` + `)` → `…withdrew the state rule)`）。
2. **删重复行**：有的块里上一行已经是完整句子，日期行只是它的残片（`): two statements of a body …`），整行删掉。
3. **重写一句**：`(rule,` + `2026-10-22):` → `(rule):`；`author 2026-11-03` → `the author`；`stage 0` → `the first move`。

## 五、坑四（最贵的一个）：`.cml` 的注释行数是断言面

上面三种修法里有"并进上一行"和"删重复行"，两种都**让文件少一行**。注释行不是免费的：

- 计划里按行列断言诊断：`expect_diag = "SemanticDiag::TagShadowsPermission"`，`line = 7`，`column = 1`；
- 合并掉第 2 行注释，第 7 行的诊断就变成第 6 行 —— **诊断没变，位置挪了**。

一次 `--changed` 跑批因此红了四条：`shadows_permission`、`argument_tag`、`err.closure_capture_pure`、
`fail.statement_after`，全是"expected line 7 / got 6"这一类。**20 个 `.cml` 文件各少一行。**

**怎么发现的**：跑批的 `[INFO] expected diagnostic … line N, column 1` 与 `[stderr] …cml:6:1` 对不上。
**怎么修的**：把并起来的两行在**词边界重新拆成两行**（一个字没改），20 个文件各补回 1 行；核对办法是
`git diff <父提交> -- test/cases` 逐文件看"删除行数 = 新增行数"，**0 个文件仍有位移**。

教训（可进 backlog）：`test/cases/**/*.cml` 的注释行数与计划里的 `line/column` 断言是隐性契约；
删/并注释行必须同步核该用例的 `line=` 断言，或者把并掉的行按词边界拆回两行。

## 六、终态与保留

- 检查器：`node scripts/check-process-traces.mjs --root .` → 注释批之后 `process traces in comments: 261`，
  散文与交接引用那笔之后 `26`。
- 新增行全是注释行/计划散文字段：逐行判首字符 → 非注释且非散文字段 0 行。
- 保留的行（**故意不改**，属于"规则该放行"那一类，已上报决策者）：
  1. `scripts/bisect-merge.mjs` 的用法示例 —— `--start <sha> --merge <sha>` 是实参，换了就是假命令；
  2. `scripts/count-graph-readers.mjs`、`test/tools/diff-gate/gate.mjs` —— 粘的真实输出（`rev=…`、`baseline=…`）；
  3. `src/kernel/runtime/draft_inline.cpp` —— 哈希是路径（`test/cases/opt/<一段哈希>/`）；
  4. `test/cases/modules/graph_function/outline.cml`、`test/cases/modules/autodiff/grad_first_with_parameter.cml` ——
     日期在**文件名**里，删掉就不再指向存在的页；
  5. `test/plans/perf/showcase_c3.plan.toml` —— `baseline/grow.py --stage 4` 是命令行 flag，不是重构阶段。

## 七、生成物

`.cml` 的注释变了 ⇒ `ast_hashes` 那类表会 stale。这一枝**没有**提交任何生成物：
**AST 表未动，交合并位在合并后的树上整表重录**（`-UpdateAstHashes`，三步"只读 → 重录 → 只读"）。
在枝上自己录会把别的枝的哈希带进来。

## 八、可复算

```powershell
cd D:\Projects\Camel-wt\misc
node scripts/check-process-traces.mjs --root .            # 改前 469 / 注释批后 261 / 再清散文后 26
node scripts/check-process-traces.test.mjs                # 8 pass, 0 fail
git diff <注释批的父提交> --numstat -- test/cases          # 逐文件"删行数 = 新增行数"
node --check <每个改过的 .mjs/.js>                          # rc=0
$base = git merge-base origin/integration HEAD
$env:CAMEL_TEST_BASE = $base; node scripts/test.js --changed --list-cases
```
