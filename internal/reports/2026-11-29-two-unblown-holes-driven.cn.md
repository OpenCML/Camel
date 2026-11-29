# 两个"未爆但有洞"的空跑证明：假红生成器，与放它过去的门

> 证据页。上一页（`internal/reports/2026-11-29-a-number-where-the-content-is.cn.md`）把两处留成
> "未爆但有洞"——那是**判断**。这一页把它们跑成**读数**：两条探针各一段原文（命令 + 输出）。
> **门与工具一行没改**；探针文件跑完删净（清单见 §4）。这条路的方向是 `r17`：新量具先在尖端上空跑。

## 0. 两条洞的一句话

| 洞 | 一句话 | 空跑给出的原文 |
| --- | --- | --- |
| 一 | `diff-compare.mjs` 的**文本**路径只套条目自己的 `normalizers`，不重编号；两份只差一个编号的 dump 读成"不同" | `[DIFF] output … stdout line 2: a="__g_7__ [label=\"g\"];" b="__g_9__ [label=\"g\"];"`，`EXIT=1` |
| 二 | `check-plan-normalizers.mjs` 只问"有没有 `normalize_newlines`"，不问"钉的文本里有没有编号" | 一张钉了 `graph=49` 的计划：`PASS …（1 plan(s), 1 Python entr(ies), 1 of them compare text）`，`EXIT=0` |

## 1. 洞一：`diff-compare` 的文本路径不自带重编号

### 1.1 为什么这处只能空跑，以及空跑怎么搭

**工具在这个 checkout 里起不来**（`ROOT_MARKERS` 只认 `stdlib/std.cml` 与 `lib/std/std.cml`，本树是 `src/stdlib/`）：

```
Error: no stdlib/std.cml or src/stdlib/std.cml above D:\Temp\each-ports-tree\test\tools
```

所以把工具**原样**复制到一个临时根（该文件自己的文档就允许这样用：「a tool copied into a worktree or a
scratch directory still reads the tree it belongs to」），临时根下放一个 `stdlib/std.cml` 标记让它算出 `REPO_ROOT`。
副本一字未改，sha256 与仓库原件相同：

```
diff-compare.mjs  0F5BBFF53DA369BB  same=True
run-tests.mjs     E09FB712D8D9E34D  same=True
normalizers.mjs   00F12DC2A9FFDAB3  same=True
gir-dot.mjs       30A358843087220B  same=True
```

两侧是**桩，不是两次构建**（下面 §1.4 说明这条证据的边界）：两个假 install 的 `bin/camel.exe` 是 `node.exe` 的副本，
各带一个 `number.txt`（`7` / `9`），用例 `dump.cml` 读 `$CAMEL_HOME/number.txt` 印同一份 dump：

```js
const fs = require('node:fs')
const path = require('node:path')
const home = process.env.CAMEL_HOME || '.'
const n = fs.readFileSync(path.join(home, 'number.txt'), 'utf8').trim()
process.stdout.write('digraph "main" {\n  __g_' + n + '__ [label="g"];\n}\n')
```

假计划只做一件事：让这段文本**被比较**（`expect_stdout_exact` 是 `pinnedStreams` 认的唯一凭据）：

```toml
id = "zz.numbering"
order = 1
tier = "fast"
tags = ["zz"]

[[tests]]
name = "dump_text_of_two_numberings"
kind = "behavior"
case = "cases/dump.cml"
args = ["${case}"]
expect_exit = 0
expect_stdout_exact = "digraph \"main\" {\n  __g_7__ [label=\"g\"];\n}\n"
timeout_ms = 20000
```

### 1.2 读数 (a)：两份编号不同（`7` vs `9`）

```
node D:/Temp/probe_numbering/tool/test/tools/diff-compare.mjs --config D:/Temp/probe_numbering/config.json
```

```
[CONFIG] label=zz-numbering a=instA@? (D:\Temp\probe_numbering\instA) b=instB@? (D:\Temp\probe_numbering\instB) compare=output
[COVERAGE] declared=1 compared=1 excluded=0 measured=1 time_only=0 backends=0 plans=1 jobs=8
[OUTPUT] same=0 within_bound=0 differ=1 not_pinned=0 unmeasurable=0 bound=2ulp@53bits (run-tests.mjs:2549-2578)
[GRAPH] pass=std::gir same=0 isomorphic=0 differ=0 not_a_graph=0 unmeasurable=0
[DIFF] output zz.numbering/dump_text_of_two_numberings
  stdout line 2: a="__g_7__ [label=\"g\"];" b="__g_9__ [label=\"g\"];"
[TOTAL] label=zz-numbering declared=1 compared=1 measured=1 output_differ=1 graph_differ=0 within_bound=0 text_pinned=1 not_pinned=0 not_pinned_drifted=0/0 isomorphic=0 unmeasurable=0 seconds=0.5
EXIT=1
```

**这就是假红生成器**：两份 dump 只差一个分配编号（图名字里的 `__g_7__` / `__g_9__`），工具判 `differ`、退出 1。

### 1.3 读数 (b)(c)：连接性对照，以及内置 normalizer 覆盖不到这一形

对照（两侧都是 `7`，即文本逐字节相同）——证明上面的 `differ` 来自那个编号，不是探针自己坏了：

```
[OUTPUT] same=1 within_bound=0 differ=0 not_pinned=0 unmeasurable=0 bound=2ulp@53bits (run-tests.mjs:2549-2578)
[TOTAL] … output_differ=0 graph_differ=0 … text_pinned=1 …
EXIT=0
```

同一份差别、条目**声明了两个内置 id normalizer**（`normalize_graph_ids` + `normalize_node_ids`）：

```
[DIFF] output zz.numbering.renumbered/dump_text_of_two_numberings_normalised
  stdout line 2: a="__g_7__ [label=\"g\"];" b="__g_9__ [label=\"g\"];"
EXIT=1
```

**这一读数更正我上一页的一句话。** 上一页写"手法现成（`normalizers.mjs:101`/`:129`）"——半对：
`normalize_node_ids` 只改 `<graph>::node#<id>` 这种 tooltip 形式（`normalizers.mjs:116`），
`normalize_graph_ids` 只改 `REINTERP ` 行上的 `graph=<n>`（`:141`）；**`__g_<n>__` 这个形式两个都不认**。
所以洞一的最小修法不是"给计划添一个 normalizer 名字"就能开；`__g_` 这一形今天只有手写重编号可用
（`test/plans/feat/modules/graph.plan.toml:30-49` 的 `verify_script` 正是按首次出现改名）。

### 1.4 判词（洞一）

- **今天会不会造错判决**：会，但要等一份"两份写法/两次构建的 dump 被钉成整段文本"的计划出现。
  今天树里没有这种计划（§3 的扫描：钉 `__g_<n>__` 的精确文本 0 条），所以是**未爆**。
- **代价**：一次 refactor 的验收读数是「difference list 为空」；一处编号移动就把它判红，而这条红说的是
  分配次序、不是程序变了。工具自己的 `--self-test` 只种"改一个字面量"和"删一条语句"，**不种重编号**，所以它看不见这一类。
- **最小修法一句**：文本路径已在套 `block.normalizers`，所以缺口只在"谁负责重编号"——要么计划侧声明对得上的
  normalizer（`graph=` / `::node#` 两种已有），要么工具侧在两份都是 DOT 时把 `__g_<n>__` 按首次出现重编号一次
  （`modules.graph` 的 `verify_script` 已经这么做）。`__g_` 这一形今天没有 normalizer，所以第二种是唯一覆盖它的。
- **边界**：两侧是桩，所以这条证据只说明**"只差一个编号的两份文本会被判不同"**，不说明真实构建里这种差别多频繁
  （那要两侧构建，今晚不做）。

## 2. 洞二：`check-plan-normalizers` 只问换行符，不问编号

### 2.1 探针：一张假 checkout 里的一张计划

`--root <checkout>` 是这个门自己的入口；做一份假 checkout，计划里只有一个 Python 子进程条目，
整行被钉死、且那行里有一个**运行期分配的编号**（`graph=49` 是本次运行里图的下标），`normalizers` 只声明换行符：

```toml
id = "zz.leak"
order = 1
tier = "fast"
tags = ["zz"]

[[tests]]
name = "pins_a_bare_graph_number"
kind = "behavior"
tool = "python"
case = "cases/dump.py"
args = ["${case}"]
expect_exit = 0
expect_stdout_exact = "REINTERP remat graph=49\n"
timeout_ms = 20000
normalizers = ["normalize_newlines"]
```

### 2.2 读数 (a)：门放它过去

```
node test/tools/check-plan-normalizers.mjs --root D:/Temp/probe_plan_gate/leak-normalised
```

```
PASS every Python child's text is compared after the newlines are normalised (1 plan(s), 1 Python entr(ies), 1 of them compare text)
EXIT=0
```

它**看见了**这条（1 条 Python 条目、1 条比较文本），仍然 `PASS`。`graph=49` 这个编号没有任何人问。

### 2.3 读数 (b)：对照——门是接上的，只是只认识换行符

同一条目、什么 normalizer 都不声明：

```
node test/tools/check-plan-normalizers.mjs --root D:/Temp/probe_plan_gate/leak-raw
```

```
FAIL test\plans\zz-leak.plan.toml: pins_a_bare_graph_number: a Python child's text is compared by expect_stdout_exact without `normalize_newlines`, so the Windows leg sees the child's `\r\n`
FAIL 1 entry(ies) compare a Python child's text without normalising newlines; add `normalize_newlines` to the entry or to `[defaults] normalizers`
EXIT=1
```

同一条目：缺换行符就红（门确实接上了），缺编号就绿（它不问）。今天的真树与门自检也是绿的：

```
PASS every Python child's text is compared after the newlines are normalised (530 plan(s), 171 Python entr(ies), 3 of them compare text)
EXIT=0
PASS plan-normalizer self-test ok (1 problem(s) on the broken fixture, none on the repaired one, whose 1 comparing entr(ies) are covered)
EXIT=0
```

### 2.4 判词（洞二）

- **今天会不会造错判决**：今天不会——树上 530 个计划、171 条 Python 条目、其中 3 条比较文本，
  没有一条把编号钉进精确文本（§3）。**这个门放过去的是一张"将来会红"的计划**：写它的人按模板钉了一整行，
  编号跟着计数器走，某天别的模块多建一张图就红。红的时候没人会怀疑那行里的数。
- **代价**：一条与程序无关的红，且落在"读一个值"的用例上——最容易被当成编译器回归；而且 `ends_when`/`known_fail`
  都治不了（它不是缺陷，是量具与计划共同制造的假红）。
- **最小修法一句**：在换行符那条问题旁边加一条：钉的文本里有运行期分配的编号（`graph=\d` ⇒ `normalize_graph_ids`、
  `::node#-?\d` ⇒ `normalize_node_ids`）而对应的 normalizer 不在列表里 ⇒ 报出来；`__g_<n>__` 没有对得上的 normalizer，
  门只能点名"这里有一形没有尺子，改成片段断言或手写重编号"。
- **口径**：门归决策者改，这一页只给"它今天放过去了"的原文。

## 3. 今天树里的计数（这两个形状有没有被踩到）

用 `toml-lite` 逐个解析 `test/plans` 下每一个 `[[tests]]`（不是正则粗筛）：

```
plans=481 entries=7390
pins graph=<n> without normalize_graph_ids: 0
pins __g_<n>__ in exact text without a renumbering verify_script: 0
```

**今天零条。** 两个洞都还是"预备状态"：不是今天的红，是下一份按模板写下的计划。

## 4. 探针清单（建了什么、删了什么）

| 临时路径 | 内容 | 已删除 |
| --- | --- | --- |
| `D:\Temp\probe_numbering\tool\` | `test/tools` 的**原样副本** + `stdlib/std.cml` 标记（让副本算出临时 `REPO_ROOT`） | 是 |
| `D:\Temp\probe_numbering\instA`、`instB` | 假 install：`bin/camel.exe` = `node.exe` 副本，`number.txt` = `7` / `9` | 是 |
| `D:\Temp\probe_numbering\plans`、`plans2` | 假计划（§1.1 那张）+ 声明两个 id normalizer 的那张 | 是 |
| `D:\Temp\probe_numbering\config.json`、`config2.json` | 两侧配置（`select.plans` 指向上面的临时目录） | 是 |
| `D:\Temp\probe_plan_gate\leak-normalised`、`leak-raw` | 假 checkout（`test/plans/zz-leak.plan.toml`，§2.1 那张与它的无 normalizer 对照） | 是 |
| `D:\Temp\probe_plan_gate\scan.mjs`、`scan2.mjs` | 只读扫描脚本（`test/plans` 计数） | 是 |

删后核对：两个临时目录都不存在；仓库 `D:\Temp\each-ports-tree\tmp\` 不存在（工具在副本的临时根下建 scratch）；
`git status --porcelain -uall` 为空。

**这两个洞的证明是空跑，不是改动；门一行没动。**