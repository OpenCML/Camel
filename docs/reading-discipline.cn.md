# 读数纪律：十条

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

第一条里，案子 `test/cases/loops/native_callback_fault.cml` 的那次除零在**第 6 行第 41 列**（数到 `/` 是第 41 字；第 3 行只有一个 `}`），于是两条用例报 `output does not contain 'native_callback_fault.cml:3:61'`，形状与真缺陷一样，红行原文在 `internal/reports/2026-11-24-develop-reds.cn.md` 里。第二条更糟：裸简写连"指向哪个符号"都没说，`scripts/check-doc-links.mjs` 直接判 `is a line shorthand; cite a symbol instead`。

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
  internal/reports/red-table-final-classification.cn.md
  § 与 Lead 真缺陷账的差（口径不同，别拿两个数对不上）
```

本表的"真缺陷 4"是"55 条红里判为真缺陷的份额"（#2、#11、#41、#49），而"8"是"今晚已知真缺陷的总数"（覆盖更宽，含已修未合与不在本轮红表里的条目）——两个数不矛盾，对不上的是口径。对不上时先说清问的是哪一个。

## 8. 摆动不是单调

一条判据在时间上会摆回来，所以"上一次是绿的"不是条件。当夜最清楚的一例是 `main` 的出口锚点：`docs/design-principles.cn.md` 裁 `main` 是普通函数、程序只产出效应，于是"`main` 最后一个 `println` 的值就是出口"这条期望成了降级缺陷（`D-1128-141`），同一条期望在一夜之间从"绿着的位置"移到"该撤的位置"。

更早一晚的另一形状也落盘在未合枝上（同样按"枝 + sha"给位置）：

```
lane/editview-block @ 24db819fe3（未合）
  internal/reports/2026-11-29-cml-prints-a-statement-as-the-functions-value.cn.md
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