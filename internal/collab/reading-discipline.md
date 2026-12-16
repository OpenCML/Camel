> 本页并入旧页 `reading-discipline-ten.cn.md`、`six-rules-from-a-night-of-readings.md`、`number-scope.md`（旧名保留，供检索）。

**原文页与行数**：`collab/reading-discipline.md`（236 行，其中正文 235 行） + `collab/reading-discipline-ten.cn.md`（130 行，其中正文 129 行） + `collab/six-rules-from-a-night-of-readings.md`（58 行，其中正文 57 行） + `collab/number-scope.md`（55 行，其中正文 54 行） = 479 行；本页 493 行 = 各旧页正文照搬 475 行 + 结构 18 行（页头、标题、行数对照、每节的节标题与导语、空行）。

# 读数纪律：七次“读数出错”的原文与判据


> **读数必须带 base、时点与命令原文；做不到就写“没读”，不要写“看起来”。**

这页是今晚（2026-11-29）七次“读数出错”的合订本，供以后每个班直接引用。七条里**四条出在协调位**
（`lead`，本班协调者），三条出在车道（施工方）；每条的「谁」一行都写清，**不写成“有人”**。
每条四样：**现象**（原文/数字）→ **规矩**（一句话）→ **判别命令**（可复制）→ **出处**（sha 或 run id）。

## 数字的三档：写每个数之前先问“它是哪一档”

这条是当晚第八次出错之后补的，也出在车道（本页作者）：**前两档看起来都合规，第三档最隐蔽，因为它看起来是铁的。**

1. **第一档：我自己重核过**，页里写“本页命令读数 + 时点 + 树”。
2. **第二档：只有别人的出处**（派工单、别人的报告），页里写“出自谁”，不当成自己的读数。
3. **第三档：在旧尖上取的**——数是真的，命令也真跑过，但**它带的不是今天的尖**。
   `1502 document(s)`、`389 page(s)` 这类**总量**最容易掉进这档：它们看起来是“铁的数”，而不同尖上的两个
   总量**不是“升/降”，是两个数**。⇒ 规矩：**总量读数必须与取它的那个尖一起写**；想比较，先在同一尖上各取一次。

---

## ① 把“未合状态”的读数当现状

**谁**：协调位（派工单自述“我三次”）。

**现象**：三次都是同一个形状——**一个 sha 在不在“尖”上，是查出来的，不是记住的**。
①`4203bf0f41` 在不在尖；②`0309f09f28` 在不在尖；③`no-state-port` “8 条红在枝上已绿 6 条”。
第③次的实际原文（`lane/rq1-repro` 的报告）：改掉 `no-state-port` 那一行之后，
「`no-state-port` **在全部读数里 0 次**，但 6 条仍然红——它们现在停在更深处」（`walk.cpp:3658`
的 `armsOk` / `bodyCotangent`）⇒ **“8 条里绿 6 条”是把“停在另一堵墙”读成了“绿”**。

本页写时的实测（树 `lane/order-bearing-terms @ 4495607230`）：
`git branch -a --contains 4203bf0f41` ⇒ `scratch/no-discard`、`scratch/no-oper`、**`seat/batch99`**；
`git branch -a --contains 0309f09f28` ⇒ 同样三条。**两者都在当前批次尖上**，不在别处。

**规矩**：一个 sha 只有在某个 **ref 的祖先链**上才算“现状”；`git branch --contains` 是唯一判据，缺它就写“未核”。

**判别命令**：
```powershell
git -C D:\Projects\Camel branch -a --contains <sha>
git -C D:\Projects\Camel merge-base --is-ancestor <sha> <tip>  # exit 0=祖先, 1=不是
```

**出处**：`lane/rq1-repro` 报告 `internal/reports/2026-11-29-the-loop-state-port.cn.md`（第 11 行段）；
两次“在不在尖”由本页命令在 2026-11-29 13:0x 重核。

---

## ② 把“悬挂提交”当成“枝上提交”

**谁**：车道（施工方）。

**现象**：`76dc4b9c4d` 与 `91fea818b9` 一度被同样当作“队列里的修复”，但**前者没有任何 ref 指着它**，
后者有四个。本页写时的实测：

```
76dc4b9c4d -> 0 refs
91fea818b9 -> 4 refs: refs/heads/lane/rq1-repro, refs/heads/scratch/no-discard,
                       refs/heads/scratch/no-oper,  refs/heads/seat/batch99
```

⇒ **`76dc4b9c4d` 是悬挂对象**：`git switch`/`reset --hard` 一过就会进 `gc`，枝一格没动，
“交了”在形式上不成立（交回的判据见 `internal/collab/coordinator.md` 第 3 节：`git branch --contains <sha>` 有输出）。

**规矩**：说“某笔在枝上”，先数它的 ref；`0 refs` 的只能叫“悬空对象”，不能当“枝上已有”。

**判别命令**：
```powershell
git -C D:\Projects\Camel for-each-ref --contains <sha> --format='%(refname)'
(git -C D:\Projects\Camel for-each-ref --contains <sha> | Measure-Object).Count
```

**出处**：本页命令读数（2026-11-29 13:0x）。

---

## ③ 把“没跑”读成“绿”

**谁**：协调位（`internal/collab/flaky-fast-layer.md` 的作者自述“我先前报的……是错的”）。

**现象**：`internal/collab/flaky-fast-layer.md:3` 逐字：

> **结论先说：我先前报的“同一份代码两轮 60 → 49、13 个名字是抖的”是错的——那是两轮跑的计划范围不同，不是抖。**

同一形状的第二例：`stated_mean_axis_answered_by_the_engine.nvm`（`test/plans/feat/compile/stated_extents.plan.toml:269`）
一度被当成绿；它在 run `20261129_120712_85756_smds` 的原文是 `expected exit 0, got exit 1`（`stderr` 里是
`ExitTypeMismatch`）——**它没绿过，只是没人跑到**。

**规矩**：没跑的计划不是绿的；两轮相比先比“跑的是哪一批计划 / `[provenance]` / `[SUMMARY] total`，范围不同不许相减”。

**判别命令**：
```powershell
Select-String -Path <run>.log -Pattern '^\[provenance\]|^\[SUMMARY\]|^\[SPLIT\]'
# 或直接查某条用例在某个 run 里的状态（summary.json 的 test_timings）
$j = Get-Content <summary.json> -Raw | ConvertFrom-Json
$j.test_timings | Where-Object { $_.test -eq '<test>' } | Select-Object status, tier
```

**出处**：`internal/collab/flaky-fast-layer.md:3`（该页在本枝 `4495607230` 上**没有**，只存在于
`518141d4f6` 等快照；`git log --all --oneline -- internal/collab/flaky-fast-layer.md` 命中
`091ec0f8ad`、`0f154444ba`、`518141d4f6`）；run `20261129_120712_85756_smds`（32 红之一）。

---

## ④ “打不开文件”给 exit 1，撞上 `expect_exit = 1`

**谁**：车道（施工方）。

**现象**：`probe.editview_b.design_view_min` 曾“绿”，而那次它根本没被编译——**打开文件失败也给 exit 1**，
而条目只钉了 exit。原文（`test/plans/probe/editview_b.plan.toml:42-47`，逐字）：

```toml
name = "probe.editview_b.design_view_min"
kind = "negative"
case = "../../probe/editview_b/design_view_min.cml"
args = ["${case}"]
expect_exit = 1
```

**没有** `expect_diagnostic_name`、**没有** `expect_stderr_contains` ⇒ **任何** exit 1 都算过。
派工单给的连带面：**全仓负向用例 335/1440 只钉了 exit**（该分数出自派工单，本树未找到留存页；本页只做举例，不再报新比例）。

**规矩**：负向用例的答案是**那条诊断**，不是退出码；读数里必须带 stderr 原文或诊断名。

**判别命令**：
```powershell
git -C D:\Projects\Camel grep -n -A8 'name = "<test>"' -- test/plans
# 看有没有 expect_diagnostic_name / expect_stderr_contains / expect_output_contains
```

**出处**：`test/plans/probe/editview_b.plan.toml:42-47`（本页实读）；`design_view_min` 的重录记录
`internal/reports/2026-11-27-ast-record-stale.md:64`；`335/1440` 出自派工单。

---

## ⑤ 两棵树不是同一份文件

**谁**：协调位（派工单原文“`coord` 副本”）。

**现象**：同一个路径在两棵树上被当成同一份文件来引用，实测却不是：
`2,774,895 B / NUL 6`（coord 副本）对 `2,358,438 B / NUL 0`（本树），**差 `416,457` 字节**。
派工单给的这组数字即本条现象；本树 `git grep '2,774,895\|416,457'` 0 命中，**没有留存页**。

**规矩**：跨树引用一个文件前，先比**大小 + NUL 数 + 哈希**；任一项不同，就不是同一条读数。

**判别命令**：
```powershell
$a='<path-A>'; $b='<path-B>'
Get-Item $a,$b | Select-Object FullName, Length
Get-FileHash $a,$b -Algorithm SHA256 | Select-Object Path, Hash
fc /b $a $b        # 二进制比对：不同即 exit 1，并逐偏移列出首个差异
```

**出处**：派工单（2026-11-29，协调位）给的读数；本树无留存页（已用 `git grep` 核过 0 命中）。

---

## ⑥ 方向读反：`--left-right --count`

**谁**：协调位（`internal/backlog.md:604` 自述“方向我说反了”）。

**现象**：派工单记的实例是 `115/4`；本页可核的同类实例是 `internal/backlog.md:604`：
「**更正：`develop` 不含 `integration` —— 方向我说反了（`0 6`，不是我说的「develop 已含 integration」）**」，
裁决读数 `git rev-list --left-right --count develop...origin/integration` ⇒ **左 0 / 右 6**。
左 = **第一个参数独有**，右 = **第二个参数独有**；`0 6` 的意思是 `integration` 比 `develop` 多 6 笔。

**规矩**：写这类数必须把 `A...B` 与两个数一起抄；只说“多 6 笔”而不说是谁的 6 笔，等于没写。

**判别命令**：
```powershell
git -C D:\Projects\Camel rev-list --left-right --count A...B
# 左=仅在 A、右=仅在 B；想在结论里写方向，就把 A...B 原样带上
```

**出处**：`internal/backlog.md:604`（本页实读，含 `develop = d6503a197c`、`origin/integration = 22aa42ad27`）；
`115/4` 出自派工单。

---

## ⑦ 自己量错 / 自己算错

**谁**：车道（施工方；派工单原文“自己量错/算错”）。

**现象**：两处纯算术错被当结论写出去——
(a) 把总数 `229` 写成 `226+3`，而正确拆分是 **`225+3+1`**（少加 1、多加 1 各一次）；
(b) 把 `88→87` 说成“修好 3 条”（差 1 条，不是 3 条）。
两处的数字出自派工单；本页不复述它们各自的分母（那属于别的页的账），只用它们说明**算术也是读数**。

**规矩**：任何“从 X 到 Y 少了 N”必须**当场重加一遍**；加不上就写“没核”，写“约”也算没核。

**判别命令**：
```powershell
225+3+1        # 229 ✓
226+3          # 229 ✗（这条就是当时写出去的那条）
88-87          # 1，不是 3
```

**出处**：派工单（2026-11-29，协调位给的原文）；算术复核对得上，本页不再引入新数。

### ⑦c 第三档：总量是在旧尖上取的（本页作者，当晚第八次）

**现象**：本页交回时我报的两条门读数是 `1502 document(s)`（`check-doc-links --all`）与
`389 page(s)`（`reports-index --check`）——**两条都是真的，命令也真跑过，但它们取在
`lane/order-bearing-terms @ d04305f22b` 这棵树上**，而这棵树的基准 `4f77c54192` 落后
`origin/integration @ 2d82c98bf0` **235 笔**（下方命令实测）。协调位在同一时刻的新尖上读到的总量是
**`1556 / 430`**。⇒ **`1502→1556`、`389→430` 不是“升”，是两组不同尖上的两个数**；
要把差说成“多 54 篇 / 41 页”，得先在新尖上重取一次，并说得出差来自哪些页。

**规矩**：**总量读数（页数、文档数、用例数、红数）必须与取它的尖一起写**；不同尖的两个数不许相减。

**判别命令**：
```powershell
git -C D:\Projects\Camel rev-parse --short HEAD          # 数是在哪个尖上取的
git -C D:\Projects\Camel rev-list --count <我的基准>..<新尖>   # 差几笔
# 本页实测：4f77c54192..origin/integration = 235；4f77c54192..seat/batch99 = 316
```

**出处**：本页命令读数，2026-11-29 13:2x，树 `lane/order-bearing-terms @ d04305f22b`；
新尖的 `1556/430` 出自协调位同刻读数（`origin/integration @ 2d82c98bf0`）。

---

## 速查

| # | 错的形状 | 一句话判据 | 命令 |
|---|---|---|---|
| ① | 未合状态当现状 | 一个 sha 只有在某个 ref 的祖先链上才是“现状” | `git branch -a --contains <sha>` |
| ② | 悬挂提交当枝上提交 | 先数 ref，`0` 就是悬空 | `git for-each-ref --contains <sha>` |
| ③ | 没跑读成绿 | 先比“跑的是哪一批”，再比数 | 读 `[provenance]` / `[SUMMARY]` / `test_timings` |
| ④ | exit 1 撞 `expect_exit=1` | 负向用例的答案是那条诊断 | 看条目有没有 `expect_diagnostic_name` |
| ⑤ | 两棵树当成一份文件 | 大小+NUL+哈希，一项不同就不同 | `Get-FileHash` + `fc /b` |
| ⑥ | 方向读反 | `A...B` 与两个数一起抄 | `git rev-list --left-right --count A...B` |
| ⑦ | 自己算错 | 差数当场重加 | 把算式原样写进页面 |
| ⑦c | 总量没带尖 | 页数/文档数/红数必须与尖同写，不同尖不许相减 | `git rev-parse --short HEAD` + `rev-list --count A..B` |

**引用方式**：派活/回执里写「按 `internal/collab/reading-discipline.md` ① / ④ 核一遍」即可，
不必重述规矩；发现第八次，直接在本页加一节（四样齐全：现象 / 规矩 / 命令 / 出处）。

## 读数纪律：十条 —— 旧页 `collab/reading-discipline-ten.cn.md`（130 行，下文原文照搬）
十条纪律：一条一句，条目化，供派活与回执直接引用。


测试、构建、度量的每一次误读都长一个样：数是真的，结论是假的。这一页把 2026-11-28/29 这一夜真正踩过的十次收成十条，供下一轮直接照做，也被论文引用。

每条的实例都写到能复核的最小锚点：代码引用写 `path#symbol`，页面引用写小节名，工具原文与读数原样放进代码块，跨树的事实给 sha；落在**未合枝**上的读数写"枝名 + sha（未合，故本树没有这个路径）"——在未合枝上是可核的位置，不是没有锚。这个写法本身就是第 4 条的要求（也是 `agents/commit.md` 的老规矩：指向代码要引符号，不引行号）。

未合枝上的位置按「枝 + sha + 路径」给，并整段放进代码块——检查器把 fenced 块当引文/示例，`no such file` 因此不会误报；这条规矩本身也属于第 2 条（读数要能被别人复核）。

`agents/test.md` 已有的条目以那一页为准；这里只补实例，以及它没写的几条（祖先、位置、数量、探针）。

## 1. 空不等于绿，截断不等于没有内容

"没有输出"只能读成"没读到"。运行器只印十二行失败输出；`test/tools/run-tests.mjs#fullOutputLine` 的注释记着 2026-11-02 两次结论就是从被截断的尾巴上得出的——那句"发生了什么"在第一行，已在切口之上，而完整输出一直写在跑目录里，`fullOutputLine` 就是指向它的那一行。

同形的第二种：一次没能量成的跑只能记"未查"，不能记"空集"；没选中任何用例也不是绿。两条都写在 `agents/test.md` 的「Evidence and provenance」一节里。当夜的实例是 `trans.effect_trace` 那一组：输出被截断时唯一正确的判类是**拒绝判类**，先去读 `full output:` 指的那份，再从完整输出里说结论。

## 2. 一个读数要带三件：尖端 sha、tier、命令

`test/tools/run-tests.mjs#readProvenance` 把主人印在同一行：

```
[provenance] tip <sha> | binary built <ISO> | tree <abs> | tier fast | jobs 8
```

它的注释记着一晚四次改写全部来自"数是对的、主人不对"：陈旧的 `refs/remotes`、`build.ninja` 被读成 `build-Release.ninja`、车道的读数记成 `develop` 的、`-NoBuild` 的空壳退出码被读成失败。dirty 树干脆不印 sha，因为跑的是"那笔提交加上没人记录的改动"。

当夜那条 `2763/2747/10` 作废就是这个形状：缺 tier 与命令，三个数说不清是谁的。同一层的另一个口径是 `2763/2744/13`（`internal/collab/feat-opt-four-reds-delivered.md`），两个总数一样，名却不同。

## 3. "已修"先跑 `git merge-base --is-ancestor`

`agents/branching.md` 的「Merge and verification」一节已经写死这条。当夜的实例：`oper-shape-guard` 的修复 `d83584ed8c` 从读数上看已经修好，可

```
git merge-base --is-ancestor d83584ed8c origin/integration   # exit 1
git branch -a --contains d83584ed8c                            # 只有 lane/each-region-live
```

读数是真的，它在一支没合进来的树上。反过来也有一半：补丁被换过 sha（cherry-pick、rebase）时这条会答"没有"，那时等价性用 `git cherry` 的 `-` 判（`agents/dispatch.md` 的「合并时额外要核的」一节）。

## 4. 编号不是内容

位置号会过期，而且过期时不报错，只把用例染红。当夜的形状是这几行（前两行当时把行号接在文件名后面，今天要写成 `file#符号`）：

```
test/plans/feat/linear/loops.plan.toml#loops.native_callback.fault
test/plans/feat/linear/loops.plan.toml#loops.native_callback.fault.scheduler
  expect_output_contains = [..., "native_callback_fault.cml:3:61"]
builder_literal.cpp:807 后面那个 :823
```

第一条里，案子 `test/cases/linear/loops/native_callback_fault.cml` 的那次除零在**第 6 行第 41 列**（数到 `/` 是第 41 字；第 3 行只有一个 `}`），于是两条用例报 `output does not contain 'native_callback_fault.cml:3:61'`，形状与真缺陷一样，红行原文在读数记录里。第二条更糟：裸简写连"指向哪个符号"都没说，`scripts/check-doc-links.mjs` 直接判 `is a line shorthand; cite a symbol instead`。

反方向同样成立，而且更危险：把一个事实压成编号会造假绿。`test/tools/writing-freedom.mjs#nodeContentKey` 的注释说 `id` 是位置、`type` 是类型表的下标，两者都跟着写入顺序走，所以读数里必须去掉它们；去掉之后，**两处类型不同、编号恰好相同的图会读成同一张图**。

## 5. 量具自己会造假绿，也会造假红

假绿：`test/tools/writing-freedom.mjs#sameGraphReading` 拿 `#renumberedShape` 比两张图，而 `#nodeContentKey` 丢掉 `type`（上一条），于是一次类型上的真差异在这一关是隐身的。这一关绿不等于图相同；它说的是"去掉编号和类型之后，两张图的形状一样"。

假红：`test/tools/run-tests.mjs#timeoutMarginVerdict` 的裁决会进 `failures`，所以一个行为完全正确的用例，只要读数没有超时上限四倍的余量，就记成 fail：

```
[INFO] used 5800 ms of CPU against a 16000 ms timeout, below the 4x margin
```

同一跑里 `start==value` 是对的。余量判据自己的自检也承认这个形状：`test/tools/selftest/margin/tight.plan.toml` 里那条 desc 就写着 "less than the 4x margin"，红的正是余量本身。

## 6. 判据本身也可能是最像的那个解释

一个 FAIL 有两个都自洽的解释："行为坏了"和"判据坏了"。当夜我先给了前者，被运行器自己那句 `[INFO] … below the 4x margin` 否掉：`[INFO]` 是判据在报自己，不是被测对象在报错。分不清时先读**产生 FAIL 的那条判据**，再读被测对象。

`agents/test.md` 的「Evidence and provenance」一节记的是同一个陷阱：从不触发的条件，与触发了却没有效果的条件，从外面看一模一样。

## 7. 逐名比，不许只比总数

总数相等不说明红的是同一批：`feat/compile` 的 `2763/2744/13` 与 `2763/2747/10` 是同一层的两次读数，总数一样、名不一样。所以判据要写成"逐名相同"，`internal/collab/feat-opt-four-reds-delivered.md` 就是这么写的（13 条逐名相同）。

两种口径也不能相加：`skip` 与 pass 在总数里同形，`total` 不是覆盖；并排的两个数必须带单位，否则会被相加——一次 `checked 19, declined 3` 被读成 22 个站点，而它们数的是站点与读数两回事。两条都在 `agents/test.md` 的「Evidence and provenance」一节里，那里还留着 185 条红用例与 3 条被拒读数被塞进同一个数里的旧账。

同一夜还有一种更细的口径差，落盘在一条未合枝上（本树没有这个路径，所以位置按"枝 + sha"给）：

```
doc/red-triage-26959749 @ fe9e3fc547（未合）
 （一份读数记录）
  § 与 Lead 真缺陷账的差（口径不同，别拿两个数对不上）
```

本表的"真缺陷 4"是"55 条红里判为真缺陷的份额"（#2、#11、#41、#49），而"8"是"今晚已知真缺陷的总数"（覆盖更宽，含已修未合与不在本轮红表里的条目）——两个数不矛盾，对不上的是口径。对不上时先说清问的是哪一个。

## 8. 摆动不是单调

一条判据在时间上会摆回来，所以"上一次是绿的"不是条件。当夜最清楚的一例是 `main` 的出口锚点：`docs/design-principles.cn.md` 裁 `main` 是普通函数、程序只产出效应，于是"`main` 最后一个 `println` 的值就是出口"这条期望成了降级缺陷（`D-1128-141`），同一条期望在一夜之间从"绿着的位置"移到"该撤的位置"。

更早一晚的另一形状也落盘在未合枝上（同样按"枝 + sha"给位置）：

```
lane/editview-block @ 24db819fe3（未合）
 （一份读数记录）
  § ⑤ 这不是哪一笔引入的
```

那节记着同一份 `linear.cml` 的 `main` 返回类型在四个尖端上读成 `int/string/int/string`：

```
35c811ebe1   func main() => int sync {      return println = False
6961888903   func main() => string sync {   return println = True
5a2aebd574   func main() => int sync {      return println = False
e4a6eeec9f   func main() => string sync {   return println = True
```

⇒ 摆动的不是打印器，也不是某一笔 gir 改动，而是"入口保不保留末句的值"。谁把第一个尖端记成"这台的恒定答案"，后三个就会各红一次。判据要写成一次不依赖顺序的读数，而不是"与上一次相同"。

## 9. 前提先核

一条命令编译不过，先问"我要改的那件事真的存在吗"。当夜我批了"把 `graphs(d)` 改成 `graphs_of(d)`"，编译不过；被改坏的其实是一行 import，`graphs` 根本没有改名。更糟的是前提本身反了：`docs/design/graph-editing/README.cn.md` 第 10 节把 `graphs(d)` 写成草稿上的根查询，第 11 节的迁移清单里 `graphs_of` 属于**要删**的那一侧。

核对前提是一次读文件（读那一节的原文、读那一行的调用者），不是一次推断。

## 10. 探针不进树，跑完删净，读数带 `[TREE]` 与 `builtAt`

探针计划是量具，不是覆盖。`agents/test.md` 的「The standing gate is a named set」一节记着 `test/plans/feat/compile/_s16_probe.plan.toml` 249 行、80 条目，量的缺陷早已关闭，文件第四行自己写着"合并前删掉我"。于是规矩有两条：删的条件写进文件本身，交付以文件消失为准；探针的绿从不单独构成判据，要说它量之前是多少、现在是多少、这两个数为什么不是"用例通过"。

跑完的树状态也要带在读数里：`[TREE]` 行由 `git status --porcelain` 在首尾各读一次（`agents/test.md` 的「Evidence and provenance」一节，样板见 `docs/test-plans.md`），探针与日志放树外（同一节）。`builtAt` 读的是**可执行文件的 mtime**，不是构建日志的时间；`test/tools/run-tests.mjs#readProvenance` 的注释说得直白："the build ran" 不等于 "the binary is new"——失败的链接、陈旧的 `out/latest`、别的树的产物，都让日志看着正确。

## 怎么用

- 交读数：按第 2 条写全三件；贴的是命令与它的退出码，不是一句结论。
- 判"已修"：按第 3 条先问祖先；补丁换过 sha 就用 `git cherry` 判等价。
- 拿到红：按第 6 条先分清是行为红还是判据红，再按第 7 条逐名比，最后才谈修哪一边。

这一页与 `internal/collab/six-rules-from-a-night-of-readings.md` 是同一夜的两份收束：那页收的是**读文档与读结论**的规矩，这页收的是**读运行输出**的规矩。

## 今晚立下的读数规矩（2026-11-27/28/29） —— 旧页 `collab/six-rules-from-a-night-of-readings.md`（58 行，下文原文照搬）
更早那一晚立下的六条，与七条、十条同族，措辞保持当时的样子。


每条都来自一次真实的错判或一次真实的省时；写成"判据 + 反面例子"，供车道直接引用。

## 1. 分诊按文件头注释与实际期望，不按名字

**判据**：一条用例的名字可能不指向文件，一个文件可能测的是"被拒"。分类前读头注释与 `expect_*`。

**反面例子**：把 `export_loop_for` 当成"计划里写了个不存在的 `.cml`"——它其实是 python 驱动条目（`tool = "python"`，case `ort_loop_node.py`），永远没有 `.cml`；把 `export_loop_carried_array_field.cml` 当成独立导出用例，它的头注释自陈"Refused: … no model file is written"。

**代价**：按名字分类会让整个子批次（G1a）变成空集，白排一轮。

## 2. 甲名单只认读数，不认记忆

**判据**：说"这条已绿/这条在甲里"之前，先贴最近一次全量跑里它的 `[PASS]`/`[FAIL]` 行。

**反面例子**：某轮报告"`pass_export_ctrl_effect_in_callee_json` 不在甲名单（已绿）"，对账后它是 `FAIL`，且**根因与相邻那条不同**（它在程序里还留着 `export_model` 调用，改 range 无用）。

## 3. re-record 的唯一依据是同一跑的 verification 原文

**判据**：位置/文本的期望只能从这次运行的输出里抄，不能按"它应该在几行"推算。

**操作**：贴 `unexpected range {"start":{"line":N,"character":C},…}` 与 `unexpected message: …` 原文，再改那一侧；改完若仍不符，说明拒绝位置真的变了，不是记录问题。

## 4. 测试与二进制必须同树

**判据**：跑计划前先确认"这棵树的尖端就是你要测的尖端"。

**反面例子**："给你一个二进制路径就能跑"——不行：`-NoBuild` 的指纹跟着树的提交走，而且**计划与被测用例都来自树**，在 `bb26b78dda` 的树上跑 onnx 计划，测的不是 `ba5a45e9bf`。

## 5. "待 re-record"与"待修"要分开记账

**判据**：一条红从"旧形态红"变成"新形态但记录没跟上"，按**待 re-record** 记，不按"红"记；提交说明必须写清"case 已经是新语义、只有记录落后一行"，并解释临时出现的计数变化（例如 `pass 115 → 114`）。

**理由**：按红记账会把"已经是新语义"这件事埋掉，下一个人会重查一遍。

## 6. 顺序不是条件

**判据**：需要"B 在 A 之后"时，先问"是先后，还是只在 A 成功时才做 B"。

**实例**：`edit` 块的降级里，`commit` 若排在 `attempt(closure)(draft)` 之后，**故障的体也会提交**；把它放进闭包体末尾，则"先后"与"只在正常路径才提交"变成同一句话（`attempt` 的边界在闭包外，故障 ⇒ 闭包中断、不提交）。

## 7. 外推不是读数

**判据**：凡结论里出现"所以会……/将来会……/这会让它……"，先查那条路径本身——读它、读它的调用者、读它答不上来的地方。
**外推是推理，不是读数；推理可以写进"我推测"，不能写进"实测"。**

**反面例子**：B2 报告里写"库侧 `dead_value` 不查 sync 用户 ⇒ 将来那次事故的形态是库侧丢顺序"。**没查的是核的擦除路径**：
`src/kernel/runtime/draft.cpp:2023` 的 `closeChainOver` 与 `:2026` 的 `spliceOrderEdgesOver` 在 `GraphDraft::eraseNode` 里就把链与顺序边交接掉了
⇒ 顺序从来不会因为擦掉一个语句而丢，真正的差只是"那条语句的运行被删掉 vs 被保住"。
**代价**：一句错的外推被当作结论转给了决策者，下一轮要花一整轮去撤。

## 附：三条换手纪律

- **早说 > 硬撑**：今天三条车道主动交回"接不上"，换来的是"可接续的树 + 核过的现场"，而不是半成品。
- **交接要贴现场原文**：`git worktree list`、`status --porcelain`、`log -1`、`diffstat`；接手人省一轮。
- **不空占格**：接不了就明说，格位释放给别人。

## Number scope: every number in a criterion carries a predicate —— 旧页 `collab/number-scope.md`（55 行，下文原文照搬）
一条判据单列：每个数字带谓词——它数了什么、谁的规则、哪棵树。


A number is a reading only once you can say **what it counted, by whose rule, and
on which tree**. Ask those three before you ask whether the number is small enough.

## 1. The predicate comes before the count

"Hit count is zero" is a count over a predicate. Measure the predicate first: if it
names the wrong thing, the count can be exact and the criterion still wrong.
Tonight "13 files, 102 size calls" was **12 files**; 102 was the occurrences of the
word `ObjectHeader`, and the points that consume a size were **28 plus 1
definition** -- of the 102, **21** were `sizeof(ObjectHeader)`, which say how big
the header is and are not the thing to change.

## 2. The same name is not the same thing

`size()` is a header's size or a container's size. Decide by the **receiver's
type**, not by the function's name. Tonight `git grep 'size()'` returned **1989**
hits -- every container call in the tree; the set that matters is "the receiver is
an `ObjectHeader*`", so "hits to zero" can never be met: the 79 calls in
`src/kernel/runtime/draft.cpp` are not in it.

## 3. Keep the instrument and its scope apart

A plugin's reading, a `git` reading and a compiler reading are three scopes. When
they disagree, suspect the scope before you suspect the other party. Tonight "33
merged branches never deleted" against `git branch --merged origin/develop` =
**44**: the plugin counts only `lane/` and `b/` and drops a protected list, while
`git` also lists `docs*` and branches a worktree holds -- and git refuses to delete
those. Both exact, of different sets.

## 4. Two readings are one reading

What you observed and what the criterion says will turn red are two readings;
without both, nothing has been checked. Tonight a deleted plan was still named in
`docs/test-plans.md`, so the string was there -- and `check-doc-links` exited 0,
because that line is inside a fence and the checker blanks fences before it looks
at links.

## 5. A zero needs its reverse term

Write "X changed" together with "Y must still be there"; a criterion that only
counts down can be satisfied by deleting the thing it measures. Tonight **28**
sites move to `payloadSize`, **30** container calls stay, and **21**
`sizeof(ObjectHeader)` stay one for one -- without the last two the change cannot
be told from a sweep that removed the question.

## 6. A negative result is worth writing down

A static screen produced **41** candidates, all false positives: `map`, `e` and
`rewrite` are both exported and shadowed, so the screen cannot tell an export from
a use. A clue is not a verdict; "I screened, they were false positives, because
..." saves the next reader the same screen.

**Before quoting a number: what did it count, by whose rule, on which tree?**


## 7. An API that disappears and a call site that appears are a compile conflict, not a text conflict

Two changes that meet in the same area produce no conflict markers when one
deletes a function and the other adds a call to it: the three-way merge is
clean, the batch compiles, and the build fails. A branch that deletes an API is
therefore not handed back until it has been compiled against the tip it will
land on, and a merge seat that sees `merge-tree` exit 0 on such a branch still
treats the batch compile as that branch's acceptance.

## 8. One formula in one place needs an absolute pin, not a comparison

When two call sites that used to compute the same number by different routes are
folded into one function, the guards that compared the two routes are what
notices a wrong formula -- and they go away with the routes. The fold is not
finished until something states the value absolutely (`size == 40 + 8 * slots`),
and an injection that shifts the formula by one has to turn it red. "Both callers
agree" is not a reading of correctness once they call the same function.

## 9. A zero needs a populated target

"Zero hits" is a reading only when the set searched could have held a hit. Name
the exact string and the exact subtree; when the name is a common word the hit
count measures the language, not the mechanism, and when the pattern is empty
the count is zero for a reason that has nothing to do with the code. A zero
reported without its target is a blank.

## 10. Read the layer the entry declares before you read the entry

A plan that declares every entry `slow` selects nothing under `fast`, and a run
that selects nothing is not a green run -- the runner says so in one line
(`this run selected no test at all`). The same shape appears in a tier mismatch
on a single entry. Read the layer off the plan, not off the habit.

## 11. An expired expectation needs design text and a reason it cannot be injected

An expectation that no longer matches the product is either wrong or early. The
branch that changes it has to quote the design sentence that makes the new
behaviour intended, and say why an injection cannot show the difference -- if an
injection can show it, the expectation is not the thing to change.

## 12. Do not re-run a measurement that has timed out twice

A check that times out twice in the same window (exit 124, nothing printed)
records `not measured`, with the window and the timeout, and stops. A third run
buys the same nothing at the same cost, and a reading invented from a fourth
shape to fill the gap is worse than the gap.

## 13. The card's description of the current state is an assertion, not a fact

A card says "the case reports the wrong name"; the base may crash instead
(seven `SIGSEGV`, empty stdout). The lane that starts from the card without
reproducing it on the base writes its report around a symptom that is not there.
Reproduce first, quote the two sides, then say which one the card described.

## 14. Count a surface as covered only when it prints something when it fails

A criterion whose green output is empty has not told anyone what it covers; the
half that runs silently reads as "not covered" when it is asked, and as
"covered" when it is quoted. Write what a check says when it fails, not what it
touches when it passes.

**Before quoting a number: what did it count, by whose rule, on which tree?**
## 15. A `discarding N change(s)` line is not "someone's work was lost" until three things are checked

The provenance line from a shared slot reads `restored restoring …/<slot> to <sha>: discarding N change(s): <paths>`. Before reporting "a lane's in-flight work was discarded", check:

1. **Is the restore target my branch tip?** In the instance that prompted this entry the target (`2429f86b5f`) was neither the lane's tip nor its "before" snapshot, so nothing of the lane's could be lost.
2. **Are the files mine and uncommitted?** A lane that measured "before" by checking the old versions back into its worktree has a deliberately dirty tree; those files are the dirty state, not anyone's work.
3. **Did my own comparison pass create the dirty state?** `tip (dirty: N files)` in a provenance line can be the lane's own scaffolding.

The one real loss that night was a single `resources.cpp` belonging to a different lane, and it was reported as such — to that lane, as "your uncommitted change never entered the build", not as a repository problem.

## 16. "stderr is empty" is a premise, not a reading; compare the diagnostics sequence

The criterion "no extra `reportRuntimeFault` record reached the sink" is often written as "stderr is empty". For a passing entry that premise does not hold *and cannot be checked*: the runner keeps only `meta.json` for passes, so there is no `stderr.txt` to open.

What can be compared is the **diagnostics sequence** under one command — same count, same items, same order, both sides. In the `macro` boundary work that was three diagnostics before and the same three after, with `exit 0` on both sides; "no fourth one appeared" is the fact the criterion needs, and it is stronger than an empty file.

## 17. "The fix is right" and "this fix can move this reading" are two claims

A change can close a real gap and still leave the failing case red. In that instance the instance's declaration was made to carry the effect set the call adopts — a genuine gap — but the case stayed red because (a) that particular call has no adopted set (its callback's signature is still generic when the instance is created) and (b) the coverage test only covers within a class, so a named effect can never cover the `write unknown` the read side produces.

Reporting both claims separately saved three builds. A lane that reports only "still red" invites another version of the same fix; a lane that reports only "fix landed" invites the wrong acceptance.

## 18. "Generated before the thing it should adopt" is a reading, not a fix

When a generated instance is supposed to carry what its call sites contribute, the order matters: the instance can be created before the callback's body is fixed, so the set it should adopt does not exist yet.

Write that down as a one-line reading — **which function, which `file:line`, and whether the body is fixed before or after the instance is created** — before changing anything. If the observable does not move after the obvious fix, this ordering is the remaining explanation, and having the line already on record is what makes the next attempt short.
## 19. The binary on the workstation is not the tree you are reading

`out/latest/bin/camel.exe` on the workstation is whatever the last local build produced; it carries no relation to the commit you are looking at. In the instance that wrote this entry it was **370 commits behind**, and the reading it produced looked like a defect in the current code: the generated C++ had an older call shape and rejected an input the current tree accepts.

Two habits, in order:

1. **Ask where the binary came from before trusting an output** — `build-info` prints the commit it was built from. A binary whose commit is not the one under discussion cannot serve as a reading for that commit, no matter how ordinary the output looks.
2. **Take generated artifacts through the build host** (`camel-remote -RunCamel`), which builds the tree it reads, rather than through a local `camel.exe`. When the point *is* the generated source, the source has to come from a build of the tree whose behaviour you are claiming.

The failure has the shape the earlier sections warn about: an output that looks completely normal and answers a question about a different commit. It is a third kind of false green — after "the reading object is in a failed state" (§4) and "the command itself cannot report" (§6): **the tool is fine, the tree it measured is not the tree you named**.

## 20. Two entrances that look alike are not one mechanism

A card said an operation had "two roads to the same thing" and asked for them to be merged into one. Reading the code showed three entrances, and the two under discussion differed in *when* they act, not in how they are implemented:

- one runs at translation time: it scans the entry graph for a request, insists the request's arguments are constants, refuses with a diagnostic, and hands its function to a pass;
- the other runs at run time: its kernel reads the operator's slots, accepts any value (`get_env('ONNX_OUT')` is a real use), and folds through the optimizer on its own;
- and the pass found its requests *by the operator URI of the second entrance*. The pass name and that URI differ by one character (`onnx::export_model` vs `onnx:export_model`, written on consecutive lines), which is exactly why the two looked like one road.

Three readings that settle "one mechanism or two" before any merge is planned:

1. **When do the two read their arguments?** Translation-time constants and run-time slots are different inputs, so they cannot be the same function. Changing a constant-reading site into a slot-reading site changes which programs are accepted.
2. **Who decides what gets exported?** If one side scans a graph for a request and the other decides at the call, "merging" means taking one of those decisions away, and the cases that hold the removed decision are the price. Measure that price by counting the cases (`git grep -l` the call form) rather than by reading the diff size.
3. **Is the "duplication" in the entrance or in the interpretation?** Here the duplicated part was argument interpretation (`out`, `dynamic_axes`, `target` read twice), not the export itself. A card that says "two roads" may be asking for the smaller of the two jobs.

The general shape: **a near-identical name is not evidence of a duplicate implementation** — check what is read, when, and by whom. And when the merge would delete the input protocol of the surviving entrance, the first step is to give that entrance an input of its own, not to delete the other road.
## 21. Two rulers over one diff: per-commit and net

A pushed branch was refused three times by the trace check, and the first two diagnoses were about its content: a comment naming a dated report path under the reports directory. Both were wrong. The lines at the tip are clean — an earlier commit on the same branch rewrote them — but **the check reads each commit's own added lines, so a commit that was already published is read forever**. The fix is in the check's reading (a checkout reads history per commit; the merge reads what the branch as a whole adds, with published commits taken from the ledger), not in the branch.

The discipline this leaves:

- **Ask which ruler is being used before believing a "still traced" reading.** "Reads every commit's own added lines" and "reads the net addition of the range" are different measurements of the same branch, and they can disagree on the same tree. A refusal may be a fact about history, not about the tree under review.
- **A refusal that survives a fix is evidence about the ruling, not about the fix.** When the same check refuses the same branch again after the offending lines were removed, the next question is "what is it reading", not "who wrote it again".
- **Do not answer a ruler mismatch by rewriting published history or by exempting the branch.** Either one hides the mismatch. Naming the ruler mismatch is a diagnosis, not an authorization: widening what a check accepts is a change to a gate and needs the owner's agreement, so it stays an option put to them until they answer.
- **Write down which reading produced a number.** Trace counts, line counts and diff sizes all have both variants; a count without the ruler is not comparable with yesterday's.
## 22. A tree switch is silent; the loss shows up as "nothing to commit"

Three ways a lane's work has been lost this night: the host slot printing `restored … discarding N change(s)` (section 15), an interrupted run holding a lock (section 25 of the standing rulings), and now this one — **another lane switched the worktree to its own branch while a lane was still holding uncommitted edits there**. The visible symptom is not an error: it is `git commit` reporting *No staged files* and a clean tree, because the edits are simply gone and `HEAD` has moved.

What to do:

1. **One lane, one tree** means the tree is not shared even when it is free for a minute. A tree named after another lane's work item belongs to that lane; using it transfers the risk to whoever was mid-edit.
2. **Before working in a tree you did not create, read `git status --porcelain` and `git rev-parse --abbrev-ref HEAD`** — and again before every build. A switch by someone else is not announced anywhere.
3. **If a build reading came from a tree that was switched afterwards, the reading stands only if the build ran before the switch**; otherwise it is a reading of someone else's commit. Say which in the hand-back.
4. **Redo, do not reconstruct from memory in the same tree.** Move to the lane's own tree, re-apply the edits, commit, and report the event: the commit is the only evidence that survives.
5. **When dispatching, "get your own tree in order first" is not enough** — say which tree, and say that other lanes' trees are off limits. The instruction that produced this loss was exactly that vague sentence.
## 23. A tree fingerprint is not a commit, and a wrapper process is not the work

Two identifiers that look like they name something and do not.

**A fingerprint names the sources, not the history.** `camel-remote` prints `this slot's build belongs to another tree (this tree <fingerprint>)`, and that value comes from `host-slots.sh tree-fingerprint`: the checksum of one archive of the sources, with the times taken out of the headers and the entries in name order. So `git cat-file -t <fingerprint>` answers *Not a valid object name*, and no worktree's `HEAD` will ever equal it. Looking for the tree by comparing `HEAD`s is a measurement that cannot succeed, however carefully it is run.

- To name the tree that a slot was holding, re-run the same function on the candidate trees, or read the `build-<slot>.tree` record kept beside the slot.
- To name **who cleared the slot**, quote the commit in `restoring <slot> to <sha>`: that is the tree the slot was restored *to*, not the one whose changes were dropped.
- The list of dropped paths is the only reliable pointer to the owner of the lost work; attribute by files touched, not by a hash that never was a commit.

**A wrapper process is not the work.** Counting runs by matching the command line for the tool's name finds the harness's wrapper as well as the tool: the wrapper's command line begins with the runner and carries the whole script text, while the tool's own process begins with the tool and its arguments, is a few seconds younger, and has a shell for a parent.

- Count real runs by excluding the runner (`-notmatch 'runner\.js'`) and by parent: a wrapper's parent is the runner, the work's parent is `pwsh`/`cmd`.
- Quote marks differ between the two (the wrapper carries the script's literal quoting, the tool carries the arguments after the shell has removed it), which is a second way to tell one event from two.
- The consequence of getting this wrong is expensive in the wrong direction: two "parallel runs" that never existed lead to hunting for a retry that is not there, while the real reading — one run, one result — sits in the log.

## 24. A half-changed tree that compiles is worse than an unchanged one

A pilot edit was applied in two passes with two different write tools: the first (`Set-Content`) wrote three lines, the second (`[System.IO.File]::WriteAllText`) threw *the network path was not found*, so the four old call sites stayed. The result — an adapter constructed, the old calls still there — **compiled**. A compiling half-state proves nothing: it does not exercise the new call sites, and it makes the next window believe the change is half done.

- **One write tool per change**: the edit tool per hunk, or one whole-file write. Never both in the same pass.
- **Check the line count after every hunk**: `1 file changed, 3 insertions(+)` where four lines were meant to be replaced is a stop sign, not progress.
- **A half-state is not a hand-over**: finish the hunk, or revert the file (`git checkout -- <path>`) and hand over the verified patch text. What makes the revert safe to hand over is `porcelain 0` plus the old name still counting four.

**A call can hide the type the next line needs.** `auto &draft = transaction.edit();` does not say what `draft` is; the next step is the return type (`graph_txn.h:42`, `GraphDraft &edit()`). Reading only the assignment guesses the constructor, and the guess survives until the compiler refuses it.

## 25. Fewer reds than the card claims is not better news

A pilot read `[SUMMARY] … fail: 18` — three in `runtime`, fifteen in `opt`. The card's baseline said 3 + 17. The lane refused to call the two missing reds a fix, because the file under edit decides `reduceOrderingEdges`, whose order and sync edge reduction **directly decides the node counts** those `opt` reds report: a different count can also mean the output changed shape rather than improved.

- **A red set is compared by name and by failure text**, not by count; "two fewer" owes the two names.
- When the change touches the mechanism a red measures, **take the baseline on the unchanged tree** first, then compare names and texts.
- A count that moved in the good direction is still a count that moved.

## 26. A known entry has to stand up on its own

Three properties, all needed, or "known" becomes a drawer where news is filed and never read: **one table** keyed by the thing it names; **each entry carries its reason and a card number**, with the checker refusing to run an entry that has none (adding an entry *is* opening a card); and **an entry the tree no longer shows is reported as stale**, so the next reader drops it.

And the pass line: **known-only readings exit 0**. A checker that stays red over a known entry is red forever, and the next real finding lands inside a red nobody reads. Compare the two caps that have sat against their limits all night (`289/300` files, `84344/85000` lines): nobody can say which crossing is the one that matters.

## 27. Read statements, not lists

The trait-coverage reading counted 306 operators across "three lists" and reported six declaring nothing. The missing kind of declaration is **a statement**: `registry.set` per operator (`builtin.cpp:773,793,800,803,804,805` and others). Reading only the lists produced a finding that was an artefact of the reader.

The same shape one layer down: a row in the pure list (`kAccessFree`, `builtin.cpp:682`) is **not** a dead declaration. It states the record's `uses` clause first, with an empty spec (`operator_table.cpp:264-267` → `:303-305`), and `stateUsesInRecord` (`:208-211`) keeps the first statement it is given, so the `ReadModifyWrite` declared in the resources table never reaches the record. One operator, five writes, three layers of statement: the declaration layer reads "touches nothing", the facts layer `ReadModifyWrite`, the fault layer `{uri, true}`. Deleting the "dead" line would change the record.

## 28. Two batches, one build input: the earlier one builds for nothing

Seat 2 merged a lane whose six files included `src/stdlib/std/cml/cml.cpp`; seat 1 was mid-build on the same tip for a lane that also touches build inputs. When seat 2 pushed, seat 1's batch found `the new commits touch build inputs (…cml.cpp…)` **after** its build and stopped before pushing — twice, `989.2 s` and `78.4 s`.

- **Before starting a batch, ask whether another batch is running and whether it touches build inputs.** The reading is a process list plus each batch's `--base`, and it is the cheap half of the cost.
- **The sha you queue is the branch tip only if you checked**: `git rev-parse lane/<name>` must equal that sha. One batch merged `71e5fd44bf` after the branch had moved to `a9561f6b28`; the lane believed seven commits had landed when two had not.
- A batch that dies this way is **not** a failure to repair: it is atomic, it resets its seat, and the next step is to re-base on the new tip.

## 29. "Similar" is not "same": a zero-build judgement names the differing line

Two functions answer the same question — the draft's own `normUsersOf` family and the view adapter's `users`/`successors`. Reading the adapter found the difference in one line: `holdsPlace` (`draft_view.cpp:502-508`) also requires `graph_->alive(source)`, and `pushMapped` drops `kNoNode`, so a released node's users come back empty through the view and non-empty through the old name. The consequence is not cosmetic: `reduceOrderingEdges` decides which order edges are implied, so a shorter list deletes different edges and the graph's node counts move.

- A zero-build judgement is worth having **only** if it ends in "the difference is at `<file>:<line>`, and the consequence is `<this path>`".
- "I worry they may differ" is not a judgement; it is a reason to build.
- When the difference is real, the next question is **which behaviour is wanted** — that belongs to the language author, not to the lane and not to the coordinator.

## 30. A card's number counts one thing; the work is counted in another

Three cards tonight carried counts of **name occurrences** while the work is done **per line**:

| the card said | counting | the same set by line |
|---|---|---|
| 296 in `src` + 18 in `test` | name occurrences (a line with two names counts twice) | 267 (src 250 + test 17) |
| 32 output sites | name occurrences | 19 external call sites (26 lines − 5 non-calls − 2 draft-internal) |
| 26 call sites | borrowed from a sibling card's frozen half | 296 occurrences, about 284 calls |

- **Fix the unit before dispatching**: say whether it is lines or occurrences, and give the command that counts that unit.
- Keep the reconciliation visible: `98 + 19 + 129 + 4 + 17 = 267` is a reading; `296` alone is a claim.
- A number copied from another card describes the other card's tree.

## 31. Two hosts read while a batch is moving the mirror differ by one commit, and that is not a drift

A lane read `origin/integration = 67c2e009a3` and the host staging's `integration = 3c0c99f5ca`: one commit behind, and reported it as "the mirror is behind". The same batch's own record says `the host staging's integration was 3c0c99f5ca8e; it is 67c2e009a376 now` — the two shas are the two ends of one mirror step, and the read was taken between them.

- **A position read across two hosts is comparable only when no batch is moving the mirror.** During the mirror step, "GitHub has one more commit" is *in progress*, not *failed*.
- **The reading that says the step failed is the batch's own sentence** `could not be brought to …` / `could not be fast-forwarded` / `the scratch ref … was left on the host staging`. Four forward readings tonight, none of those lines.
- So report both shas only alongside the batch state; two unequal shas alone are not evidence of anything.

## 32. A judgement that already holds on the base is a reading, not a task

Two dispatches tonight were written from a card whose premise had already landed. Both lanes read the base first and came back with "nothing to do":

- `EachFallbackToOrderedLoop`, `eachBodyWrite` and `GCEachBody.unordered` are at **0 in `src/`, `test/`, `scripts/`**; the commit that removed them (`33bc5fdc5a`, 25 files) is an ancestor of the tip; the positive rule behind it is written in `resources.cpp:3276-3279` ("a write in an EACH body is not refused here…"), and `GCEachRef`'s bit is already `reserved1` with a comment saying the record carries no such byte.
- `each` over strings and maps already has four positive plan entries (`comprehension.plan.toml:635/649/663/677`), because a string's `__iter__` answers an *array*; only spaces answering `T..` produce a stream.

- **Before dispatching, run the criterion on the base.** A criterion that already holds is not work: it is either "find out why it is already 0" or a different criterion.
- **The lane's honest answer costs one message and saves a branch, a build and a wrong card.**
- The one thing such a reading must not do is **hard-code the negative**: `registry.tsv`'s two `unordered` hits are resource-modifier diagnostics (`UnorderedOverwritingResource`, `ExclusiveUnorderedResource`), not the EACH bit — a sweep by name would have deleted them.
## 33. Compiling is not the same as being equivalent (`lane-slimming`, the sixth build on the draft-view card)

一条迁移改动的**编译全绿**只说明**类型对上了**，不说明语义对上。实例：把 42 个文件里的用户集读取换成视图（`draft --stat` 24 文件 `+151/−127`，看着干净），`BUILD_EXIT=0`、两次 `TREE_STATE=clean`，而同一对点名计划的读数是 **`fail 18 → 62`**——**净增 44 条红，全在 `opt`**（`opt.screens` 16、`opt.generic` 8、其余按计划分摊）。

- **原因不在拼写，在两处闸**：`DraftView::users()` 的 `holdsPlace`（`draft_view.cpp:502-508` 的 `graph_->alive(source)`）——死节点/已放掉的槽位旧代码照样给用户集、视图给空；`successors()` 的 `pushMapped`（`:168` 同族）——`kNoNode` 项被丢掉。在这批读者里这两条不是防护，**它们算出来的图不同**。
- **判"一次迁移等价"的方法是同一批点名读数改前/改后逐名比**，不是"编过了"；**编译绿与读数绿是两件事**，中间隔着语义。
- **推论（这一条比数字重要）**：**"在 stdlib 里"不等于"在图外面"。** 真正的分界是**"读用户集是为了改草稿的边，还是为了把已定的图写成外部形态"**——前者是草稿记帐的一部分（该保留直接调用），后者才是视图的目标读者。
- 记账：第 6 次构建不是白跑——它证明"编译已全绿、红来自语义"，这是整笔改动最有用的产出。
## 卅四、取一处引用，核它两样：退出码与 refspec 回显那一行（12-11 我自己踩的）

`fetch` 失败是**静默的**：抓取不刷新任何引用、退出码非 0，而**只要把输出丢掉**，看上去就和"取了、没变化"一模一样。

```powershell
git fetch origin '+refs/heads/fsh-dev:refs/remotes/origin/fsh-dev' 2>&1 | Out-Null   # 这一行是错的做法
```

当晚的读数：我这样取了一次 `fsh-dev`，之后读到 `origin/fsh-dev = 08f769f090`，据此向决策者报"`11a5da5b14` 不是有效对象"。它回：GitHub 上 `ls-remote` 答的就是 `11a5da5b14`。再取一次（**这次留住输出、核退出码**）：

```text
exit=0
From https://github.com/OpenCML/Camel
   08f769f090..11a5da5b14  fsh-dev    -> origin/fsh-dev
```

**口径**：① **取引用的命令不许把输出丢掉**——`exit=0` 与 `… -> origin/<枝>` 那一行就是读数；② 报"取不到/不存在某对象"之前，**先看退出码**，再看 `git remote -v`（`origin` 是什么协议）、再 `ls-remote` 一次；③ **"我 fetch 过了"不是读数**，"`exit=0` 且 refspec 回显从 A 前进到 B"才是；④ 与"0 行读数要先问它在不干净时会不会也 0 行"（第六条）同族：**一次读取的失败会伪装成一次干净的空读数**，而这条的命令形状（丢掉输出）让失败连退出码都不给人看。
## 卅五、"字节相同"要先证明"走到了"：装置里先断言覆盖，再比等价（12-11，`988` 的 `#4` 实测）

把一段"直接读"改成"经视图读"时，判据是**输出字节不变**。但**字节不变**有两种来源：① 改对了；② **那段代码根本没被走到**。两种在读数上长得一样。

那条车道的装置把顺序固定成：

1. **先断言覆盖**：从 `std::gir` 的 `type="<KIND>"` **逐节点读出** `ARMS reached: CALL,DATA,EACH,FUNC,GATE,LOOP,OPER,PORT — missing: none`——**"我走到了哪几臂"是从图里数出来的，不是假设的**；
2. **再比等价**：五个程序 stdout 的 sha256 与基线逐条相同，不同就抛。

于是 `[PASS]` 同时意味着**八臂全到**与**哈希全同**；而在装置还没接上时，这条是红的（占位符），**所以它红过一次**——"红过又变绿"比"一直绿"可信。当晚的具体形状值得记住：

| | binary | `[SUMMARY]` |
|---|---|---|
| 改前 | `sha256 2d8581d41e2c` | `total 89, pass 46, fail 1`（`fail 1` = 装置占位符，预期红） |
| 改后 | `sha256 0553e84a0b77` | `total 89, pass 47, fail 0` |

**二进制变了、输出字节没变**——这才是"语义等价"的形状。

**口径**：① **比等价之前先证覆盖**，并说明覆盖是怎么量出来的（"从图上数"而不是"我认为它走得到"）；② **一条从未红过的等价断言不算证据**——至少让它在"没有那个生产者/没走到"时红过一次；③ 报告里把 `[PASS]` 展开成它同时意味着的两件事，别只写一个词；④ 与第六条并列：**第六条是"命令为什么永远输出空"，这条是"断言为什么永远为真"**。
## 卅六、换底之后的笔数是读数，不是预设：少了先查 `merge-base --is-ancestor`，别先以为丢了提交

12-11 一条枝换底，我在派工里写"5 笔应仍是 5 笔"。实际换完**只剩 1 笔**——因为其中四笔**已经进尖**（前一批把那条枝的前四笔合了），`rebase` 自动丢掉已合的笔。**枝上笔数变少不等于丢提交**；当时的正确读法是车道做的那三行：

```powershell
git merge-base --is-ancestor <每一笔> refs/remotes/origin/integration   # 逐笔查是否已在尖上
git log --oneline 'refs/remotes/origin/integration..HEAD' | Measure-Object -Line   # 换底后剩几笔
git merge-base refs/remotes/origin/integration HEAD                    # 换底前等于被吃掉的最后一笔
```

**口径**：① **派工里不要写"应仍是 N 笔"**——那是把笔数当预设，遇到已合过的枝必然对不上，而且看起来像"丢了提交"；② 换底后笔数对不上，**先逐笔 `--is-ancestor`**，把"哪几笔已在尖上"作为读数写出来；③ 这条与"判据在基上已经成立就不是活"同一族：**已经进尖的东西不会再以未合笔的形式存在**。
## 五十、"不编译/跑不动"的四种形状，别都当"代码错"（12-11 一夜四条实测）

同一个夜里四次"看起来像产品坏了"，其实是四种不同的东西：

| 形状 | 当晚的读数 | 真因 | 处置 |
|---|---|---|---|
| **同线程二次锁** | 探针 `0% CPU` 原地不动 2 分多钟；`ps` 才看得出 | 内核持 `compilerProviderMutex` 调安装入口，**入口里又拿同一把锁** | 入口不再登记自己（已发布的服务本身就是"装好了"）；**改结构，不是加超时** |
| **名字漏平台后缀** | 清单报三块 missing，三块其实都在 | 找 `libcamel_kernel`，实际文件是 `libcamel_kernel.so` | 块名读表、后缀取既有的 `libName`，**不新造一份后缀表** |
| **构建产物被别人换走** | `--version` 报的是**别的树的 build** | 共享槽位被下一棵树 `collect` 覆盖 | 在"槽还停在你的 tip"的瞬间取符号/相位读数，否则作废重取 |
| **`cmake --install` 空跑 exit 0** | 落地文件数 **0** | 同上：树的 tip 已经不是你的 | 记"未验"，**不记"验过"** |

**口径**：① 进程"跑着但不前进"先看 **CPU 占用**（0% ⇒ 锁/等待，不是死循环，也不是慢）；② 报"某文件缺失"之前**先 `ls` 一下真实文件名**（后缀、平台名、版本号都是常漏的）；③ **产物上的读数必须带 provenance**（`--version` 里那句 `Build …_g<sha>` 就是把读数钉在树上），钉不住就当没量；④ **"命令 exit 0 但什么都没做"是最容易记成绿的一种**——`cmake --install` 空跑就是它；⑤ 与第六条（"0 行读数"）、第四十九条（"读写的不是那棵树"）同族：**假绿有三种来源：命令形状、读数对象的状态、读的地方根本不是你要的那棵树**。

## 从规矩页迁入的读数经验

### 读数纪律：先找"能区分两个解释的那条读数"，再选一个解释

同一晚三次把**"一个能解释现象的故事"**当成了读数：

1. 三次整文件冲突，先归因"CRLF 写坏"——其实**枝尖干净，CRLF 只在中间某一笔**（逐笔 `git grep -P '\r$'` 才看见）；
2. `check-process-traces-commits` 判 `exit 1`，先归因"宿主镜像里的脚本是旧副本"——其实**是那笔里一句 `used to be …`**（车道去读了原文，我没读）；
3. 据代码推断"卡在 `runLinearBody` 的节点循环"——**第 5 趟在三处该留痕的地方都没留痕**，推断被否。

⇒ **对策（写成操作顺序）**：**先问"哪一条读数在两个解释下会不同"，把那条测出来，再选解释。** 三个故事都能解释的现象，**按"未定"报**，不按"最像的"报。
数据形状上：**"没有痕迹"是一种读数**（它排除了一整类解释），**"读不到"不是读数**（它是零读数）。

### 三、注入打不红，可能是判据被结构托着，不是判据无效

`race_counts_the_rounds_it_starts` 改完后，两次**程序级注入**（轮内 `stop` 改 `false`、`won` 不发布）都仍是绿；原因是"一轮一块"的结构（`taskflow.cpp:2573` `blocks = min(rounds, slots)` + `:2756-2767` 的 one-round `break`）使 **`starts ≤ width` 是结构性不变式**，要靠注入打破得先改产品结构。改用例自己的断言对三种 payload（3 轮 / 12 轮 / 32 轮）做**输入级**验证时才红。

**口径**：① 注入打不红时，先判"**是结构托着**还是**判据无效**"，两种结论的处置相反；② 老实写"程序级没打红、输入级红了、原因是结构"，**比编一个打红的注入好**；③ 这类用例改动的价值要**量化**：旧断言在**同一批 10 趟输出**上会红 7 次，就是"错在用例"的量化。

### 十一、一条用例变红，先问"它读的是不是那张图上的位置"

debugger.dap_session 在 648 之后从 106/106 变成 4 of 106 checks failed，而**产品没有坏**：648 让故障调用不再占 sync 块的效应顺序（aults.cn.md §7：故障会不会发生与任何计算一样，看有没有人用到），于是 base 里那 13 条 CALL -> std::io/println [ORDER] 边与 BIND 节点在 tip 的图里消失，	ry 的调用被排到使用点、pick(true, 9) 甚至折成 println(9)。调试器按 pcOrigin(pc) 映射回**优化前**的节点才置 done（debug_core.cpp:588-635、astvm.cpp:681-727），tip 的 plan 里没有任何指令带那两个节点的 origin ⇒ 永远不 done ⇒ 四个名字读成 <not evaluated>。

**口径**：① 一条用例"某个改动后变红"时，**先问它读的是不是那张图上的位置**（调试器、快照、GOLDEN 的行号与节点名、按节点计数的地方）——语义改进会让**旧读数依赖的旧图**不再存在，这是**旧读数的债**，不是回归；② 与 D-1207-301（先问"这个红在尖上有没有"）并列：那条问**来源**，这条问**读数依赖的形状**；③ 处置是**把读数改到经得起改写**（如调试器按改写记录找"现在承载这个值的节点"），**不是回退语义**。

### 廿二、"这条判据本来就有一半在跑、只是绿的时候不吭声"是一种读数债

`docs.snippets_compile` 在 `--default-roots` 之后 `args` 为空，**源侧那半边其实已经在跑**；它绿的时候不打印任何东西，于是没人知道它覆盖了什么。新加的 `--source-examples` 条目因此**不是"重复覆盖"，是"把一直无声的那半边变成会响的一道闸"**。

**口径**：① 新加一道闸之前，先核"同一件事是不是已经有一半在跑"——**跑着但不吭声的，按"零读数"算**，不是"已覆盖"；② 因此新闸的价值要写成"**它红了会说什么**"，不是"它覆盖了什么"；③ 与"一条判据写下来时要能回答什么情况下会红"同一条根：**不会响的判据等于占位**。

### 四十七、反向"打不红"有三种，处置各不相同；其中一种要开"补钉"的卡

同一个夜里两次"注入改了、读数全绿"，结论完全不同：

- `C-1210-850`：计划位被强制成 0 后仍全绿。查清是**这个位今天只有 `nvm` 读**（`fvm`/`gotovm` 在字节码编译期问图，运行期不进计划位）⇒ 换后端才测得出来。**这是"测不到"，处置是换覆盖再测**，不是判据无效。
- `C-1210-853`：帧字节数返回成 `real + 1` 后 `para/handoff` 仍 10/10 绿 ⇒ **这个数没有任何用例守**。**这是"没人守"，处置是开卡补一条直接比较的钉**（不是"改到有人红"）。

**口径**：① 反向不红时先分三类：**测不到**（覆盖/后端不对）、**结构托着**（不变式使注入无效）、**没人守**（数没被任何判据读）；② 三类的处置分别是"换覆盖"、"写清结构"、"开补钉卡"；③ **不许把"没人守"顺手改成"让它守住别的"**——那是把判据改松；④ 补的钉要**直接比较**（`A() == B()`），不要靠某条行为用例间接红。

### 四十八、"按构造为假"是比"走不到"更硬的读数

同一个条件式里 `nodeGraphOf(value) != graph || !nodeIsCurrent(value)`，而 `nodeGraphOf` 内部就是 `fromRef` + `GUARD` ⇒ **前一项为假时后一项必然为真**，于是 `!nodeIsCurrent(value)` 永远为假；句柄真过期时先中止的是那条 GUARD，所以**把它挪到前面也没有收益**。

**口径**：① 判"死条件"时，先看**同一条件式里更前的项**是否已经蕴含了它（`fromRef` 被算过、非空已判）；② "**按构造为假**"要写出蕴含链（谁保证谁），比"没有用例走到"更硬；③ 处置是**删条件并改写注释**（注释只写现在做什么），**不是挪位置**——挪了还是死的；④ 别把"删一个死条件"当改语义：它不改变行为，但要有一趟点名读数证明"用例仍绿"。

### 五十五、派工里写的数一律当"推算"，落批以工具真值为准

同一夜里，**派工/派活消息里的数字**错了五处，都是"看起来像读数、其实是推算"：

1. **sha 给成父笔**：`1042` 派 `@60a6afeac3`，真枝尖是 `ed8cabc17e`（合并位自己 `rev-parse` 后按枝尖落——**派工里的 sha 先 `rev-parse` 核一遍再落**，否则只合第一笔，漏掉 stdlib 与用例那半）；
2. **`compile: 9 of 11` 是我算的，真值 `8 of 11`**（`builder_control.cpp` + 7 个 `.cml`；2 份用例 + 1 份计划不进构建）；
3. **"M 应该偏小"是猜的，真值 `29 of 29`**；
4. **条目数把"删之后"当成了"删之前"**：我先写"`yield` 枝删 37 条、新枝加 4 条 ⇒ 落尖 47 条"，真值是**基上 `117`、删后 `80`**（`80` 本身就是删完的数）；
5. **改口径后又错一次**：改成"`80 + 4 = 84`"，可**`80` 是那枝自己的枝尖数、不是现尖数**——现尖是 **122**（今晚 `streams-s2` 落进来净 +5）。真值：`1040` 先落则 `122 + 3 − 37 = 88`；而 `1040` 是 **+3 条**（`nvm/fvm/jit`），我从"`+36` 行 ÷ 9 行一条"推成 4 条，**又是拿行数推条数**。

**口径**：① 派工里凡是**具体数字**（sha、`compile: N of M`、预期条数、`moved-entries` 差值）都写成"**推算**"，并加一句"以工具真值为准"；② 车道/合并位**落批时报真值，不报推算**，两者不同时**两条都写**（"我算 9、工具 8"）；③ 反过来，**协调者读到真值与推算不同时不许让车道"按推算改"**——推算错了就是错了；④ **验收判据只写增量，不写绝对计数**：批工具给的 `added/removed`（同一次合并内部的差）与 `ast_hashes` 的差可以当判据；**"条目数应当是 N 条"这种绝对值不作判据**——绝对计数是**多棵树、多个时刻混在一起的量**（枝尖 / 基 / 现尖 / 撞尖到达点各不相同），落点的绝对数只作"顺手报"，由落批的人在落点直接数。⑤ **做加减之前先把"基数"和"结果"各读一次**，并且**说清每个数属于哪棵树、哪个时刻**——说不清就不要算。

**并入（原六十一、六十六、一百一十九(一)、一百一十六④）**：⑥ 报条目增删先写分组拆解（按 `plan id` 各几条）再加总，一条枝动两份以上计划文件时总数必然是几组之和；`ast_hashes` 按 case 文件计数、条目的 `removed` 按条目计数，两者不该相等（一个 case 可被多条目引用），别拿一个去质疑另一个。⑦ 派批时写“`ast_hashes`/`moved-entries` 预期怎么动”，必须写清这个预期是怎么数出来的（哪几条枝、各动了几处 `.cml`、有没有新增或删除用例文件），并附“这批改的是用例还是 `src/stdlib/*.cml`”：只改用例动用例摘要行，改了 `src/stdlib/*.cml` 动 `src/stdlib/<文件>` 那一行，两样都没改才不该动；数不出来就写“按各支合计，行数以工具真值为准”，给一个能自证的三分法比给一个结论安全；座位见实读与预判不同时，停下、贴 diff 原文、说明每行的归属，不按派批的话去凑。⑧ 派工里不写“总量是 N”，写“以 `static_assert`/工具真值为准，先报它”。

### 六十五、`libraryReds 0` 只证明声明编得过，不证明每个实例化都对

`preflightLibraries`（`test/tools/run-tests.mjs:944-993`）对每个 stdlib 文件只写一个 `import` + `main` 跑 `std::nop` ⇒ **泛型只在被实例化处才检查**。同一夜两处实证：`argmin`（`array_whole` 恰好实例化它 ⇒ 被抓住、补 `->last` 转绿）与六处"解构/多状态绑定"（**没有用例实例化 ⇒ 无声**）。

**口径**：① 报"`libraryReds` 0 ⇒ 库侧没问题"之前，先问"**这些泛型有没有任何用例实例化它们**"；② 没有覆盖的位置**不许盲改**——判据先写"加一条能实例化它的计划"，再改；③ 这与"一条判据写下来时要能回答什么情况下它会红"同根：**不会被实例化的泛型，其实只有"能编过"这一条读数**。

### 六十八、"没有痕迹"只证明"进入那个分支的条件为假"，不证明你猜的那个机理

一条探针在某个图上**一条都没打**，我据此判"这张图的计划是模块装载时烘进去的、运行时不算"，还把 `exec_plan_store.h` 的一句原话当旁证。**车道把这条否掉了**：探针打在 `exec_plan.cpp` 的 `if (loop.iterates)` **块里面**，而那趟读数的 `iterates=0` ⇒ 整块不进 ⇒ 探针当然不打。**"没有痕迹"证明的是"包住探针那个条件为假"，不是"数据在别处"。**

**口径**：① 探针"一条没打"先看**它被什么条件包着**，把那个条件的值读出来（这一趟同一份读数里就有 `iterates=0`，所以这一问是当场可答的）；② **"没有痕迹"是一种读数，但它读的是那个条件**，不是整条通路——它是**否证工具**，不是**归因工具**；③ 找到一句解释不等于证明了它：**旁证（源码里的一句话）只能支持一个猜测，不能代替"哪条读数在两个解释下会不同"**；④ 车道量出与派工/协调者的断言相反的事实时，**推翻它并写进交回**是对的，**协调者要按它改自己的记录**——本条就是我先写错了、被车道纠正后重写的。

**同族的一条副产品**（同一趟读数，别混）：`stream.interval_loop` 的 6 条计划记录全是 `front=… type=tuple decided=0`——**区间循环的 `norm.front()` 是状态、不是空间（`iterable()` 为空）**，所以 `decided=0` 对它是**正确的**。⇒ **`decided=0` 不必然是缺陷**，判据要落在"这个 loop 是不是真的以流为空间"，不是落在计数上。

### 六十九、"红线"带着前提：车道把前提推翻时，授权，不拿红线压它

我在 `1052` 那条活上划了两条红线："不许在 `Call` 节点里加 `Stream*` 特例"、"不许改 GIR 形状"。半小时后车道回来报：① 闭包形态的 pull 必须"调用一个函数值"，而 `loop_frame.h` 是三个后端共用的头、**故意看不见**任何后端的调用设施（`invokeFunction` 只许在已声明的 `callsGraphs` 原生算子内用）⇒ **缺一个后端钩子**；② 要把 pull 收进循环框架，`for x in <流>` 必须从 **while 机**换成 `For` 形 ⇒ **必然改 GIR 形状**。

**两条红线都是对的"防滥用"，但它们各自带着一个前提**：① 的前提是"不需要在共享头里调后端"；② 的前提是"不需要动图的形状"。**前提被代码级事实推翻时，正确的处置是授权，并把授权收窄到那条事实需要的范围**——不是"我划过红线所以你必须绕"。

**口径**：① **每条红线写下来时就该能说出它的前提**（"因为 X 不会发生，所以禁止 Y"）；② 车道报"红线与新事实正碰"时，**先核那个事实**（本条的两次都由车道的代码引用支撑，且它主动没花构建），**核完按新事实授权**，并把**收窄条件**写清楚（本次：GIR 形状只许改"空间是流的 `for` 循环"那一类；钩子只许在"空间是闭包"时用；共享头只放抽象接口）；③ **不许让车道自己把红线解释宽**——也**不许拿红线当"我不想再想一遍"的挡箭牌**；④ 授权时**把原来的禁令里仍然有效的部分重申一遍**（本次：仍禁 `Call` 特例、仍禁 payload 标记、仍禁"为省事保留 while 机"），否则一次授权会被读成全面解禁。

**同族的一条**：车道"停下报形状、不烧构建去猜实现"的处置**要认作进度**——今晚这条链上两次停下来问，替全队省下的不是构建，是**改错方向后另一条车道替它背的回归**。

### 七十三、"报错里的节点号在不在我打印的这张图里"——一条几乎免费的判别读数

一条红说"LOOP node 11 的空间不是流"，卡面写着"类型在解构那一步丢了"。打一次 `std::gir` 得到的事实是：`left`/`right` 的访问节点 `value_type="int.."`、两条 `LOOP for` 的空间输入就是它们 ⇒ **builder 交出去的图是对的**。同一份输出里还有一条更便宜的判别：**这张图的两条 LOOP 是 `N1C(=28)`/`N20(=32)`，而报错说的是 node 11** ⇒ **失败的 LOOP 根本不在交进去的那张图里**，它是 `std::opt` 运行中（内联/特化后）造出来的副本。

**口径**：① 一条"某个 pass 报的错"先问**那个节点号属于哪张图**——打印交进去的那张（`std::gir`/`std::jgir`），看编号在不在；**不在 ⇒ 失败发生在下游造出的图上**，别在上游找根因；② 与之配对的一条：**图里类型对 ≠ 下游也对**——"我改的这一层看起来没问题"要用"报错节点属于哪一层"来钉，不是用"我改的那一层读起来合理"；③ 由此得到的排期结论：**建图侧无可修时，正事是把位置改判到下游那一层**，不是"再往上游改一版试试"——那正是"为让校验闭嘴而改形状"；④ 改判时**卡号不换**（同一个"绿变红"的位置，只是位置从 A 层挪到 B 层），在卡面写清"改判依据 + 哪句仍成立"（本例："基上算子闸门删掉才暴露"仍成立，**但它只决定什么时候暴露、不决定根因**）。

### 七十五、"把那段代码删掉、看现象是否按预期变成具名诊断"——把机理钉在路上的判别读数

一条判断：fvm/jit 崩，是因为那个 puller 是**全进程一个静态槽**、而槽里装的是**参考执行器**的 puller ⇒ fvm/jit 在自家帧里跑参考执行器的图。**读起来完全自洽，而且旁证齐全**（`install.cpp:71` 是唯一安装点、`nvm` 是唯一 PASS 的后端）。

**读数把它否了**：把静态槽整个删掉、fvm/jit 各自传 `nullptr`（于是走到既有的"this back end installed no puller"具名诊断）之后——

```
[SUMMARY] pass 66 → 58, fail 16 → 24, killed by a signal: 3（不变）
三条信号仍是 SIGSEGV rc=139、[output] both empty
新增 8 条红的诊断是：a stream loop over a value that is a function value has no caller in this run
```

**若崩溃在那条路上，它应当变成那句具名诊断**；它没有 ⇒ **崩溃不在 puller 路径，在交付/region 那一支**。而"删槽"这个动作**顺手揭示了另一件事**：那 8 条 `T..` 消费用例在基上**正是靠借用参考 puller 才绿**（净亏 8 条，不是 0）。

**口径**：① 判"某机理是不是某现象的根因"，最便宜的一条判别读数是 **"把这个机理换成它的失败形态（删掉/传空/短路），看现象是否变成那个失败形态该有的样子"**——变成 ⇒ 机理在这条路上；**不变成 ⇒ 立刻停止在这一层找根因**（不要因为"故事自洽、旁证齐全"再改一版）；② 这条与"哪条读数在两个解释下会不同"是同一件工具，区别是它**只需要一次改动**就能问出来；③ **副作用也是读数**：删掉一个"看起来没人用"的机制，若有一批用例从绿变红，那批用例就是**在靠它工作**——把它记成"该机制的临时使用者"，比记成"回归"准确（本例：8 条用例靠借用参考 puller，属"形状整理"的债，不是发布闸阻塞）；④ **同一件活两次把机理写错层**（先"缺活动臂"、再"单槽导致崩溃"）时，正确的收场是 **revert + 把两次排除写成读数**，不是"再猜第三版"——`revert` 之后枝上两笔（改动 + 撤销）**净内容为零 ⇒ 判"无交付"**，分支留作证据、不进合并队列。

### 七十六、没有崩溃栈的二进制：先用"打点"定位，并且先问"这个遍名解析到哪条流水"

**之一：同一个遍名可能解析到两套实现。** `src/stdlib/std.cml:369-371` 的原话："The default pipeline keeps the name it has always had, `std::opt` … every page that writes `std::opt` run the **C++ pipeline**." 而 `opt::fold`/`opt::cse`/`opt::inline` 是**以 Camel 写的那条对应物**（`src/stdlib/opt.cml`），`test/plans/feat/opt` 专门比两边的结果。

⇒ 当晚的实例：为了绕开中止，我让车道跑 `opt::optimize`（Camel 那条）拿到一张干净图，于是判"流水干净、错误来自包装"——**方向对了，但"流水"指错了对象**：报错的是 `std::opt`，而 `opt::optimize` 不是它。**"流水干净"于是不构成"`std::opt` 干净"。**
**口径**：① 报"某个遍干净/某个遍坏了"之前，先问**这个名字解析到哪条实现**（`git grep -n '<遍名>' src/stdlib/std.cml src/stdlib/opt.cml`，看它是不是"两套实现之一"）；② 与七十三（"先问节点号属于哪张图"）同类：**先问名字属于哪条实现**，再谈行为；③ 这类"两套实现"的位置还有几处（`std::cxx::*` 与 Camel 的 `opt::*`），**凡是 `test/plans` 里有"两边对比"的计划，就有两套实现**。

**之二：没有崩溃栈时，"打点"是唯一能给出"崩在哪一行"的手段。** 这台二进制**没有任何崩溃栈设施**（`git grep -c backtrace -- src` 只命中 `src/tools/debugger/` 的 REPL），崩溃读数只有 `run.exit=139`、stdout 0 字节、stderr 一句 `timeout: the monitored command dumped core`。于是"崩在哪个函数"只能靠反推——而反推连续三次都错层（先"缺活动臂"、再"全局 pull 槽"、再"region opener"），每次都是"故事自洽 + 旁证齐全"，每次都被一次读数否掉。

**做法**（一次构建就够）：在嫌疑路径上插 3–4 处 `fprintf(stderr, "PROBE n …\n"); fflush(stderr);`，**按"最后打出来的是第几号"判读**；跑完 `git checkout --` 撤掉，**不提交**。
**口径**：① **一次构建插 1 个与插 4 个成本相同**——量具是"构建"，不是"探针个数"，所以**一次插够**，不要为"省一次构建"只插一个；② 探针**必须带分支含义**（"进函数了/取到 puller 了吗/puller 是谁/调用返回了吗"），否则打出来也读不出位置；③ 插之前先写**可证伪的预测表**（"若 ① 打不出来 ⇒ 崩在函数之前、这个文件无关"）——**敢让自己被否的读数才是读数**；④ 探针改动**不进提交**（规矩 31：不提交只改生成物/读数的东西；这里是"不提交探针"），交回里写明"已撤、`porcelain 0`"。
**之三：除了"流水名"，还有"流水自己的隐式第一步"。** `std::opt` 的文档自己就写着它：`src/stdlib/std.cml:206` 起"it lowers the program to the form its rounds are written against -- **`std::defunctionalize`, run silently**, so no call through a function value and no closure is left when the rounds begin … **The lowering is this pass's own first step, not a step the driver adds**"。

⇒ 当晚的实例：我们跑了 `opt::optimize`（Camel 那条）、`opt::inline`、`std::cxx::inline` 三种构型都干净，据此以为"流水没问题"；而报错的那条流水**第一步就是我们没跑过的那一步**。**口径**：① 读一个"流水名"之前先读它文档里的**第一步**与"它替调用者做了什么"，再读它的阶段清单；② 报"某个遍干净"时**列出你实际跑过的阶段**，别用"流水干净"概括你没跑过的那一步；③ 与"两套实现"合起来是一条：**名字 → 解析到哪条实现 → 该实现的第一步是什么 → 那一步跑没跑过**。

**之四：推翻一个解释，最便宜的办法是数"它需要的那处代码有几处"。** 当晚一个自洽的解释是"消费侧从槽里取出 `Stream*` 再查 form ⇒ 崩"，而全仓 `grep 'dynamic_cast<::Stream *>'` **只有一处**、且不在消费侧（`loop_frame.h:355`，而那条循环 `cursorSlot == UINT32_MAX` 连那一整块都不进）⇒ **解释要求的那处代码根本不存在**，一步否掉，零构建。

**口径**：① 一条机理解释，先在**它必须存在的那处代码**上数一数（`grep` 一处/几处/零处）；零处 ⇒ 解释立刻作废，不必再找"为什么它没生效"；② 与规则七十五（把机理换成失败形态看现象变不变）配对：**七十五问"它在不在那条路上"，这条问"那条路上有没有它说的东西"**；③ 数的时候用**具体类型写法**（`dynamic_cast<::Stream *>` 带空格与不带空格是两种文本），报"我数的是哪个字符串"——与"报 0 命中要说清量的是哪个字符串"同一条。

### 八十二、读晋级的比较结论要读 `record.comparison`，不拿两张红表相减

一份晋级的结论**已经在 record 里分好类**，`comparison` 段有 `new_reds` / `new_crashes` / `attribute_reds` / `vanished_reds` / `unread_reds` / `unread_red_names` / `unjudgeable_reds` 与一句 `unread_note`。**自己把两张红表相减得到的数，不是"消失"。**

当晚实例（`internal/reports/2026-12-13-promotion-234.record.json`）：
```json
"against": "2026-12-13-promotion-233-reds.tsv", "new_reds": 0, "new_crashes": 0,
"vanished_reds": 0, "unread_reds": 79,
"unread_note": "baseline read all, this reading read fvm; 79 red copies of the baseline were not read here and are not in the comparison"
```
我把 `233` 的 241 红与 `234` 的 162 红相减报成"**消失 79 条**"——那 79 条**一条都没消失**，它们是**只读了 `fvm` 之后没读到的带后端后缀副本**，record 已单列在 `unread_reds` 里。**"消失"与"没读到"方向相反。**

**口径**：① 报"消失/新增"一律**引 `comparison` 的字面值**，并**连 `unread_note` 原话一起引**；② 红表条数变化**只能当"两张表的规模差"**，不能当"修好了几条"；③ 只读某后端（本趟 `backends: read = fvm`）时，带 `.nvm/.jit/.prl` 的副本必然进 `unread`，**这不是读数异常**；④ 与铁律 13「读不到 ≠ 没变化」、规则五（"消失红不算 vanish"）同族，这条补的是**判别式：读 record，不做减法**。

### 九十、`tip == 合并提交` 且 `ast_hashes` 前后同值，是"该不动的东西确实没动"的正面读数

合并批的收场有两种正常形状，读的时候不要混：

- **生成步有产物** ⇒ `merged 1` 的合并提交 `≠ tip`（批在合并提交之上再造一笔生成物提交，`tip` 指后者）；
- **生成步跑了没产物** ⇒ **合并提交 `== tip`**，且 `ast_hashes` 的 blob 前后**同值**。

今晚三批里两批是后一种（只改注释 / 只改一个 `.cpp`），一批是前一种（改了已进语料的 `.cml`，`ast_hashes` 只换那一行）。

**口径**：① **`tip == 合并提交` 且 `ast_hashes` 同值 ⇒ 正面读数**，它证明"该不动的东西确实没动"；② **反过来才要停下问**：一批**该不动** `ast_hashes`（不碰 `test/cases/**`、不碰 `src/stdlib/*.cml`）却出现 `tip ≠ 合并提交`，那是生成步凭空改了东西；③ 报读数时把 `merged 提交 == tip？` 单列一列填 ✓/✗（✗ 时给出合并 sha 与生成提交 sha）——比在说明里写"无生成提交"可核对。

### 九十二、诊断类改动的验收层，按"这条诊断的负例在哪一层"选

`1351` 改的是"缺端点区间"那条编译期诊断的**判定位置**，而我给合并位的验收层是 `feat/compile`（因为改的文件在 `src/compile/`）——**而那条诊断的负例在 `feat/parse/rulings`**（`rulings.open_interval_read_len`，`kind = "negative"`、`expect_diagnostic_name = ...`，`src/kernel/diagnostics/examples.tsv` 也点名它）。于是代码改错、**我选的层读不到**，红从落地到被发现隔了几十分钟。

**口径**：① 改用**诊断、拒绝、告警**类行为时，先在 `src/kernel/diagnostics/examples.tsv`（或 `git grep -rn '<诊断名>' test/plans`）找出**哪一层有它的负例**，验收层就选那一层；② **"改的文件在哪"只决定"要不要编"，不决定"读哪一层"**——这是两件事，别合并成一条；③ 判据类改动的自检要**同时**问正反两面："该放行的还放行"**与**"该拒绝的还拒绝"——12-14 那条车道三组合法调用的探针全绿，而检查已经**恒假**，**"探针全绿"不等于"判据还在响"**。

### 九十三、一整层跑红时，"层的 fail 数"不等于"我引起的红数"——先按最新红表分表内/表外

一条改动后受影响层 `total 920 / pass 506 / fail 33`，第一反应是"我改坏了 33 条"。**按最新一次晋级的红表逐名查（`internal/reports/<日期>-promotion-NNN-reds.tsv`，名字片段匹配、别按列切），33 = 24 表内 + 9 表外**：24 条是**尖上本来就红**的（其中 `modules.autodiff*` 一族 20 条），只有 9 条与这次改动有关（3 条值变 + 6 条本次本该改的期望）。

**口径**：① **层的 fail 数不是读数，分组才是**——报"表内 N / 表外 M"，再逐条谈修不修；② 基线用**最近一次晋级红表**（用它判"既有"最准；更早的表只会判得更宽），**但要反过来查一次**：某条红若在更早的表里有、最新表里没有（晋级期间修好了）、现在又红了 ⇒ **按表外处理**（重新踩坏的既有红）；③ 修完再跑一次，判据是"**表内那批名单一模一样、表外那批全部转绿**"——**多出一条表内的都不是"既有"**；④ 这条是 12-08"一条红先问它在尖上有没有"的**层面对偶**：那条问**一条**，这条问**一整层**；两者的错法相同——**把别人的账记在自己头上，然后去修不该修的东西**。

### 一百、`tip 形状` 有四个取值；第四值是"守卫基线提交空合并"

合并批的 `tip 形状` 原先三值（`= 合并提交`／`= 生成步空合并`／`≠ 两者`）。删死体那一批让 `check-operator-uri-literals` 从 **372 降到 366**（删掉的 5 行里 6 个 `std:…` 字面量、新增 0），**批自己把降下的计数写进了 pushed 树里的 `scripts/guards-baseline.json`**，于是在生成步之上又多了一层"普通提交 + 两父空合并"。⇒ 加第四值 **`= 守卫基线提交空合并`**。

**判据三件，缺一不可**：① `guards-baseline.json` 的改动**只有计数行且每一项都是降**（有一项升 ⇒ 停手贴原文）；② 降的**近因能数出来**——在 `基..枝` 的删除行里数出同样的个数（新增为 0）；③ 形状与生成步同形：**普通提交 + 两父空合并、两棵树相同**。

**叠层要写两层**：既降了守卫又重录了生成物时写 `= 守卫基线提交空合并`（其下叠 `= 生成步空合并`），别压成一个名字——压了会让下一次读的人以为只有一层。**`≠ 两者` 的含义不变**：既不是合并提交、也不是这两类派生提交 ⇒ 停手问。

**为什么值得单列**：这是**唯一一类"读数自己变了"的落点形状**——守卫计数降了，若不写进基线，下一次批会把它读成"守卫变坏了"；写进去，就必须有人核"降的是不是真的"。两条都不做，ratchet 就成了摆设。

### 一百零四、一条红"少了一颗节点"：先问消失的是不是**同一笔改动的两半**，再核那个名字还在不在登记表

晋级 240 的唯一新增红 `consistency.comprehension comprehension.graph_comprehension.nvm`（`node count mismatch: actual=19, expected=20`）。判清它花 **1 次构建**，靠的是三件事：

1. **先取回实图产物再谈数量**（`-FetchFile`）——只读"少了一个"永远判不了性质；
2. **逐节点指名消失的那一颗**：`std:struct/copy_arr`、`OPER`、`origin 9408`、`span 2:28-2:30`，是空字面量 `[]` 与 `LOOP for` 之间**循环状态的私有拷贝**；实图把 `N01 -> N0A -> N09` 收成 `N01 -> N09`；
3. **同一笔改动还有第二半**：`N07` 的 `std:struct/append_arr_owned` → `std:struct/append_arr`。**这一半最容易被读成回归**（"原地形算子不见了"），而核一遍登记表就否掉：`builtin.cpp:898` 仍写着 `setInPlaceForm("std:struct/append_arr", "std:struct/append_arr_owned")`，另有 `declareReusesOperand`、VJP 规则、`globals.cpp:2165` 的名单 ⇒ **名字没被删，是"图不再自己改写成原地形、由计划决定"**。

**口径**：① 一条红里同时出现"节点少了"与"某个名字变了"时，**先判它们是不是同一笔改动的两半**——是，就只有一个问题；不是，就是两个；② 判"名字被删了"之前**数一遍登记表**（`setInPlaceForm`/`declareReusesOperand`/规则注册/名字名单四处）；③ **golden 用 `--update-golden` 重录，不手改**：它会把 `origin=` 换成这次构建的分配号（本次 `30+/32-` 而内容只动两处），`gir_dot_isomorphic` 比较不看 `origin`，**为了 diff 小去手改反而与工具下一次写入不一致**；④ 判成 golden 过期的落点是一条**只有 golden 一个文件**的枝，`builds 0`，下一趟晋级的 `comparison` 里这条红应进 `vanished_reds`——**按那个字面值核，不按"我觉得修好了"核**。

### 一百一十五、批还在飞时，座位树的 `HEAD` 只是中间态——落点只认批的结果块，并用 `ls-remote` 核公开位置

`merge-batch` 落一条枝的顺序是：合并提交 → **生成步提交** → **生成步空合并**（`= 生成步空合并`，两个父、树相同）。我在批走到一半时读了座位树的 `HEAD = 78012c21a3`，就向车道宣布"**落点 `78012c21a3`、`tip 形状 = 合并提交`**"；随后批又叠了 `9732d38e37` 与 `426532c05e` 两笔，**真正的落点 tip 是 `426532c05e`**。合并位按工具真值订正了我。

**口径**：
1. **不要从座位的 `HEAD` 读落点**——它是"到目前为止"，不是"结果"。落点只认批的**结果块**（`tip 形状` + tip sha + `pushed yes`/`exit=0`），或批结束后再读一次 `HEAD`；
2. **公开位置用 `git ls-remote https://github.com/OpenCML/Camel.git refs/heads/integration` 核**：推送是镜像两步（scratch ref + `update-ref`），本地 `origin/*` 与插件快照都可能落后于它，而 `ls-remote` 是唯一的"外面看到什么"；
3. **宣布落点前两个条件都要满足**：结果块给了 `pushed yes`，且 `ls-remote` 的尖 == 那个 tip sha。**只有其一，按"未定"报**；
4. 一旦报错落点，**当轮订正记录**（`history.md` 里那句"已随合并提交 X 进尖"要改成"批内合并提交 X、落点 tip Y"），别让错的 sha 留在档里。

### 一百一十六、规格页里的数字是**目标**，代码里的 `static_assert` 才是**现状**；规格写的"依赖 X"是硬前置，不做超前项

派 `S1b-2` 时我读了规格页，见 §1.2 的对象头注释里"共 16 字节"，就判成"今天 16、错在第二格的内容"；一条车道按同一段文字也这么判过一次。**两次都错**。真读数是代码里钉着的：

```text
base.h:247  static_assert(sizeof(Object) == 24, "the value header is 16 bytes plus the check mode's 8");  (Debug)
base.h:249  static_assert(sizeof(Object) == 16, "the value header is 16 bytes");                           (Release)
header.h:113/115  static_assert(sizeof(ObjectHeader) == 16/8)     ← 这是**另加在前面**的分配器前置头
⇒ 今天真实占用 Release = 8（虚表）+ 8（rc/kind/flags/aux）= 16（对象自己的头，**已是规格的 16**）
   + 8（ObjectHeader 前置头）= 24；Debug 再加 8 = 32
```

**口径**：
1. **判"今天是多少"，先去代码里找 `static_assert` / `sizeof` 钉子**，再看规格页；规格页写的是目标形状，注释里的数字常常是**目标值**，不是现状。
2. 规格页里一句"**依赖：V1**"就是硬前置：`S1b-2` 写在 `value-repr.cn.md:368` 的"依赖 V1"，而 V1（删年轻代/转发/年龄/写屏障/记忆集，`:350-355`）没落 ⇒ **提前删前置头 = 绕过规格写的依赖**，不做；改做"把现状钉住"的那一笔，让真正做它的人判据现成。
3. **"钉住现状"也是交付**，但要**钉在还没被钉的那一格**：这次 `sizeof(Object)==16/24` 已被 `base.h` 钉住，重复钉它是白费；该钉的是"**前置头是额外的那 8 字节**"（`sizeof(Object)+sizeof(ObjectHeader)==24`），并写一句"删它后回到 16、依赖 V1"。
