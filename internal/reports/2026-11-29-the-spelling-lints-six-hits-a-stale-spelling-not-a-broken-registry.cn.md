# 那条 lint 红：不是目录过期，是四行 help 和两条示例里还留着一个已经删掉的写法

**结论先行**：`every_generator_writes_source_the_parser_reads` 的红**不是**「语料动了、registry 没重生成」，
也**不是** lint 判据错。它是**真缺陷**：4 条诊断的 help 文本和 2 条 `@example` 行里写着
`(x) => e` / `(x: int): int => e`，而这两个写法在 `9622bd21c9`（2026-11-23）已经**从文法里删掉**
（不是弃用）。registry 的**条目**是好的——`--check` 通过、333 个码全有名字/消息/修复说明；
坏的是**条目里的一段手写散文**。所以修法是手改 6 行文本 + 重生成派生文件，**没有任何东西需要由语料重生成**。

## 1 读数

命令（宿主跑，不是我本地猜的）：

```
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <tree> \
  -Plan 'test/plans/feat/trans/source_spelling.plan.toml' -Jobs 1 -NoGpuWatch -QueueOnTreeLock
```

`[provenance] tip 51ad87b376af8863de6e3c2c0fd29f882e319ea6 | binary built 2026-11-29T11:20:00+08:00 | tier fast | jobs 1`
`[SUMMARY] total: 1, pass: 0, fail: 1`，`RUN_EXIT=1`，`[FAIL] every_generator_writes_source_the_parser_reads`

它自己的输出（这就是被报成"lint 对不上"的那段）：

```
FAIL lint src/kernel/diagnostics/registry.tsv:124: paren lambda (untyped): semantic	ComprehensionSourceRefused	0x0000B4	error	The source of this list compr
FAIL lint src/kernel/diagnostics/registry.tsv:418: paren lambda (untyped): semantic	CompOperandMismatch	0x0001E1	error	'..' takes two integers and '<>' tak
FAIL lint src/kernel/diagnostics/registry.tsv:420: paren lambda (untyped): semantic	CompOperandNotUnary	0x0001E2	error	'<>' composes a unary function on th
FAIL lint src/kernel/diagnostics/registry.tsv:422: paren lambda (untyped): semantic	CompOperandGenericWithoutType	0x0001E4	error	'{0}' composes two functio
FAIL lint test/cases/trans/spelling/greedy.cml:148: paren lambda: (x: int): int => x * 2 + x * 2 ->greedy::fuse
FAIL lint test/cases/trans/spelling/greedy.cml:157: paren lambda: (x: int): int => x * 2 + x * 2 ->greedy::fuse_by_creation
SOURCE-SPELLING FAIL: 6 hits in 2 files (14 readings, 3 exempt)
```

**六条，不是五条**：55 行表里记的是 `:124/:423/:425/:427` + `:148`，我这里多一条 `greedy.cml:157`；
行号也差 5（我在 `51ad87b376` 上是 418/420/422，表里是 423/425/427）。同一个内容、不同的树基，判定不变。

## 2 ① 那四行原文（逐字）

四行都是 **help 列**（第六列），不是消息列：

- `registry.tsv:124`（`ComprehensionSourceRefused`）help 里：
  `A list comprehension '[e for x in xs if c]' is 'xs->filter<(x) => c>->map<(x) => e>' …`
- `registry.tsv:418`（`CompOperandMismatch`）help 里：
  `` `<>` is the composition `f <> g`: the lambda `(x) => g(f(x))`, so 'f' is unary … ``
- `registry.tsv:420`（`CompOperandNotUnary`）help 里：
  `` The composition `f <> g` is the lambda `(x) => g(f(x))` (design principles 4.2) … ``
- `registry.tsv:422`（`CompOperandGenericWithoutType`）help 里**两处**：
  `` …is the lambda `(x) => g(f(x))` (design principles 4.2) … `` 和
  `` as `(x) => ident(ident(x))` does under the same type ``

这四行都没被任何提交改过 help 里的 lambda 写法：整张 registry 里 `(x) =>` 只剩这 5 处（4 行，422 占 2 处）。

## 3 ② `greedy.cml:148`（以及 157）：判据在哪

原文（`test/cases/trans/spelling/greedy.cml`）：

```
148: /// @example (x: int): int => x * 2 + x * 2 ->greedy::fuse
157: /// @example (x: int): int => x * 2 + x * 2 ->greedy::fuse_by_creation
```

判据在 `test/tools/spelling/check.py`：

- **谁是"代码"**：`code_lines`（`:232-264`）。`.cml` 的 `//`、`///`、块注释是散文、**跳过**；但
  **`@example` 开头的 `///` 行例外被当成代码**（`:250-258`），理由是"`@example` 就是 doc-snippet 检查编译的那段 Camel"。
- **判据本身**：`LINT` 表（`:90-103`）。这两行命中的是 **`paren lambda`** 那条（`:97`）：
  `(?<!func )\([^()]*\)\s*:\s*[\w(\[]+\s*=>` —— 即"括号组 + `:` + 结果类型 + `=>`"，旧的**带结果类型**的 lambda 写法。
  四行 registry 命中的是 **`paren lambda (untyped)`**（`:98-102`）：`(x) => e`，且限定只在 `.cml/.tsv/.cpp/.h`。
- 所以**表里把 148 记成 `(untyped)` 是笔误**：148/157 是 `paren lambda`（typed），registry 的四条才是 `(untyped)`。

## 4 ③ 谁和谁对不上

**不是条目对账，也不是语料里多了新写法**——方向相反：

| 可能 | 判定 | 依据 |
|---|---|---|
| registry 少了/多了条目 | **否** | `node scripts/diagnostics-catalog.mjs --check` → `333 codes, every one with a name, a message and what it says about an edit …, no value used twice, and the emitted headers agree`，`EXIT=0` |
| 语料里出现 parser 读得出的新写法 | **否** | 语料里的代码在 `9622bd21c9`/`eb20efab7b` 两次重写里已经换成新写法；六条命中全在**散文/注释**里 |
| **散文里留着一个 parser 已经读不出的旧写法** | **是** | 4 行 help + 2 行 `@example`，共 5 + 2 处 |

即：`registry.tsv` 与 `greedy.cml` **不是"目录与语料对不上"，是"文档与文法对不上"**。lint 是唯一会看注释和 help 列的眼睛，
所以它报红是**它该做的事**。

## 5 ④ 时间线

```
$ git log --oneline -3 -- src/kernel/diagnostics/registry.tsv
95e2fdb8ba gir: a shape the new lowering does not handle is a diagnostic, not an internal error
b5e28ad7dc compile: a subscript axis one dimension too far is refused where the call is built
ad1351baf4 constas: a body-less declaration carries a compile-time value parameter

$ git log --oneline -3 -- test/cases/trans/spelling/greedy.cml
717ebc3f2e graph: a draft's nodes are the nodes the queries read, so `region_of` reads the draft's own regions
eb20efab7b notation: the corpus writes a return type after `=>` and a composition as `<>`
9622bd21c9 feat: a lambda is a function declaration without a name
```

关键几步（`git log --follow -S` 定位到文本的出生，`git show --stat` 定位到谁没碰它）：

| 日期 | 提交 | 做了什么 | 对这六条的作用 |
|---|---|---|---|
| 2026-10-24 | `029df424e9`、`89666dcc81` | 写 `..`/`<>` 两条读法的 help，那时 `(x) => g(f(x))` 是**正确写法** | 四行 help 的原文出生于此，此后 help 里的 lambda 写法**再没被改过** |
| 2026-11-18 | `184b08b704` | `greedy.cml` 加了第二个 `@example`（`:157`，`fuse_by_creation`） | 加的时候写法还是对的，五天后变成旧写法 |
| **2026-11-23** | **`9622bd21c9`** | **lambda 规则**：`func (x) { }` / `func (x: int) => int { }` 取代 `(x) => e`，提交信息原文 *"The old spelling is gone from the grammar rather than deprecated"*；按**解析器节点 span** 重写了 684 个 `.cml` 文件、1653 处 lambda | **注释和 help 列不是节点 span，一概没被重写**；这次只改了 registry **1 行**（`LambdaParametersNeedParentheses` 那条消息，因为它的**消息**在点名一个写法） |
| 2026-11-23 | `eb20efab7b` | `=>` 结果类型 + `<>` 的一次 formatter 全量重写（`camel-format -i`，4163 文件） | `git show --stat eb20efab7b -- src/kernel/diagnostics/registry.tsv` **为空**：一次都没碰 registry；formatter 也重写不了注释，所以 `@example` 留在旧写法 |
| 2026-11-23 | `6cced63230` | 新增这条拼写 lint（`test/tools/spelling/check.py` 的出生） | 从这天起这六条就一直是红的 |
| 2026-11-26 | `436bc38272` | lint 扩到整个生成器集合，并加入 `@example` 读法 | 仍是同一批命中 |

**所以不是"改了语料却没重生成 registry"**（今晚 `order-bearing-terms` 那件的形状）：语料重写走的是
解析器 span / formatter，**作用域是代码**；而 `registry.tsv` 是**手写源**，`scripts/diagnostics-catalog.mjs`
只从它**生成** `messages/*`、`docs/diagnostics.md`、`examples.tsv`，**从来不反向由语料生成它**。
没有任何生成步骤覆盖"help 列里的一句话"和"注释里的示例"，所以这六条从来没被任何一次重写碰到，
是 lint 上线那天就存在的**存量**，不是某次改动的回归。

## 6 ⑤ 判定与修法（只报，未跑）

**判定：真缺陷（文档/示例过期），不是坏门，不是记录红。**

- **不是坏门**：`9622bd21c9` 把旧写法**从文法里删掉**了，所以按 help 写 `(x) => g(f(x))` 会编译失败——
  文本教的是一个编译不过的写法，红是对的。
- **不是记录红**：记录红指"语料对、registry 过期需要重生成"。这里**没有生成路径**（见 §5 末），
  六处都是手写文本。
- **真缺陷，且有用户**：这 4 条 help 是用户看到的诊断说明（`semantic.cpp` 的消息表里就有它们）。

修法（**没跑**，按边界只报）：改 6 处文本（4 行 help 用 `func (x) => T { … }` 的写法，2 行 `@example` 同理），
然后 `node scripts/diagnostics-catalog.mjs --write` 重生成派生文件。**会改几行**（数过，不是估的）：

| 文件 | 行 | 说明 |
|---|---|---|
| `src/kernel/diagnostics/registry.tsv` | 4 行（124/418/420/422） | 手写，help 列 |
| `src/kernel/core/error/diagnostics/messages/semantic.cpp` | 4 行（1349/1533/1541/1549） | `--write` 生成，help 进消息表 |
| `docs/diagnostics.md` | 5 行（3005/7459/7492/7498/7562，7562 有两处） | `--write` 生成 |
| `test/cases/trans/spelling/greedy.cml` | 2 行（148/157） | 手写 `@example` |

`examples.tsv` 与各 `messages/*.h` 不用动（名字与编号都没变，`--check` 已证明）。

## 7 材料

- 读数日志：`D:\Temp\efffact-spelling-red.txt`。
- 本地的同一条输出（Windows 上 `python test/tools/spelling/check.py --lint-only`）与宿主逐字一致，6 hits / 2 files / 3 exempt。
- 判定用的两个只读命令：`python test/tools/spelling/check.py --lint-only`（`EXIT=1`）、
  `node scripts/diagnostics-catalog.mjs --check`（`EXIT=0`）。
- 边界：本页只读结论，**没有改** `registry.tsv`、没有改语料、没有改 lint、没有跑 `--write`。