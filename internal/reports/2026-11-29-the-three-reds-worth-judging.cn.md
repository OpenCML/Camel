# 三条红各自的读数：drop_print 的那次 `erase`、grad_loop_collect 的块数、C 里最像真缺陷的五条

**类型**：只读判断（**不改 `src/`、不改用例、不改 plan、不改 registry**）。前页
`2026-11-29-position-drift-across-promotion-91.cn.md`（55 行红表、位置漂移分类、run
`20261129_103905_52628_i85b` 的出处）。

## 0 一句话

L10–L13 是**同一根**：`graph.erase` 按"锚定"契约拒删 `main` 的出口节点 ⇒ **记录红**（用例前提过期），
不是产品缺陷、也不是已修未合；L17 的 plan **钉的不是旧值 `1000` 而是 `1`**（`1998.0` 是第 3 行、
本来就对），tip 实报 `1000` ⇒ **真缺陷：实现未走到 plan**；C 里最像真缺陷的五条按序见 §3。

## 1 ① L10–L13 `examples.case_study.drop_print.{fvm,jit,nvm,prl}`

### 1.1 四条是同一根（只差后端）

补跑四条所在的 `examples.plan.toml`（只为把 stderr 取回来）：

```
[camel-remote] run name: 20261129_105806_41768_8x2w
[provenance] tip ff9271069d19f88b1f073691cbde61c73b6b69f8 | binary built 2026-11-29T10:39:23+08:00 | tree /home/zjwei/camel-work/merge-seat-2 | tier fast | jobs 8
[SUMMARY] total: 124, pass: 119, fail: 4, skip: 1
```

```
[FAIL] examples.case_study.drop_print.nvm   464.73 ms
[FAIL] examples.case_study.drop_print.fvm   386.26 ms
[FAIL] examples.case_study.drop_print.jit   287.11 ms
[FAIL] examples.case_study.drop_print.prl   314.76 ms
```

四条 `[INFO]` 逐字相同：`expected exit 0, got exit 1`、`output contains '[Error]'`、
`[stdout] (empty)`；stderr 的句子与位置也逐字相同（`edits.cml:90:9`）。⇒ **只报一根**。

### 1.2 那句 `[Error]` 的完整原文（427 字节，逐字）

```text
(edits)/home/zjwei/camel-work/merge-seat-2/examples/case-study/edits.cml:90:9: [Error]: Invalid argument of 'graph.erase': the node anchors its graph (an exit, an output, a return or the end of a branch arm). The operator was given an argument it cannot take; the message names the argument and why. The value comes from the program, so what to change is where it was made. (name=RuntimeDiag::InvalidArgument, code=0x04000034)
```

来源：run `20261129_105806_41768_8x2w` 的
`-FetchFile fail/examples/examples.case_study.drop_print.nvm/stderr.txt -FromThisRun`
（427 字节；写入的是 `.gitignore` 覆盖的 `test/results/fetched/…`，跑完树仍干净）。
runner 的 `[stderr]` 显示端把这条截断在 200 字（`… The operator was given an argum...`），
**正文以 fetch 出来的这份为准**。

### 1.3 最小复现

命令（plan 的 `args` 原文）：`camel examples/case-study/train.cml edits::drop_print nvm`。

代码切片（tip 的 `examples/case-study/edits.cml`）：

```camel
func erased::<F>(d: Draft<F>, hits: Node[]) => F! sync {   // :88
    hits->foreach<func (n: Node) => void {
        erase(n)                                           // :90  ← 报错位置 :90:9
    }>
    return commit(d)                                       // :92
}

export func drop_print::<F>(p: F) => F! sync {             // :117
    let d = open(p)                                        // :118
    let prints = draft_nodes(d)->filter<is_print>          // :119   is_print: op_name == ':io/println' (:37-42)
    return if len(prints) == 0 then declined(d, p) else erased::<F>(d, prints)  // :120
}
```

被改的程序是 `examples/case-study/train.cml`，它的 `main` 有三条 `println`
（`:38` `loss before`、`:39` `loss after`、`:40` `println(w.weight)`）。
即：**"删掉全部 print"这件事，必然会去删到 `main` 的最后一条 print。**

### 1.4 那一处今天读的是哪个值

- `:90` 的 `n`：`draft_nodes(d)`（`edits.cml:54-56`，draft 里各图的全部节点）中
  `is_print`（`edits.cml:37-42`）为真的 `:io/println` 节点之一。
- 判它不能删的是 `eraseKernel`：`src/stdlib/graph/txn.cpp:334-342` ——
  `isReplaceable(transaction, ref)` 为假就抛 `InvalidDiag::InvalidArgument`。
- `isReplaceable` 读的**不是 op，是节点在 draft 里的角色**：
  `src/stdlib/std/cxx/opt/generic/rewrite.cpp:129-136` ——
  `id != draft.exitNode() && id != draft.outputNode() && id != draft.returnNode()`。
- 契约的文字面：`src/stdlib/graph.cml:430`（`erase` 的 `@fails … when the node anchors its graph`）、
  `src/stdlib/graph/read.cpp:901-902`（"A rewrite keeps such a node; a transaction does not
  replace or erase it."）。
- **推断（标成推断）**：被拒的是三条 print 里落在 draft 的 exit/output/return 上的那一条
  （最可能是最后一句 `println(w.weight)` 所在的输出节点）。我没有为这件事插桩逐条确认
  （只读边界），但"只报了一处、`isReplaceable` 只认那三种角色"与这条一致。

### 1.5 判定：**记录红（用例前提过期），不是产品缺陷，也不是已修未合**

三条理由，都要紧：

1. **用例自己说它是为了演示"设计缺口"**：`test/plans/feat/examples.plan.toml:268-273`、`:292-293`
   写着 "Erases every printing call. **ACCEPTED**: the commit takes the graph (exit 0) and the
   program then prints nothing at all -- the effect is gone and no clause of
   `src/kernel/runtime/graph.cpp`'s validator says so"，并指明这是 R3（效应包含，排队中）。
   今天拦住它的**不是**那条缺着的"效应包含"条款，而是**早就写明**的"锚定节点不许删"条款
   ⇒ 用例已经碰不到它要演示的东西了。
2. **拒绝是契约行为**：`erase` 的 `@fails` 明写锚定节点报 `InvalidArgument`；这是"更严"，不是错。
3. **时间线**：promo-8（11-26）这四条**是绿的**，promo-19（11-27，measured tip
   `3c95ed9ef8`）起**是红的**；11-26/11-27 那批 `graph:` 提交里
   `3ebcad7640`（"the anchor a replacement re-points is whichever place names the value"）一带
   动过"锚是谁"的判法 —— **候选，未逐条二分**。

**不是已修未合**：`git log --all` 上 `examples/case-study/edits.cml` 与 `train.cml` 的最新提交
（`e0e28a7570`、`4b70da080e`、`725faea43d`、`ee550f53dc`，11-28）**都已在 tip 里**，没有哪条未合枝
改过它们来绕开这次拒绝。

两个可选修法（决策者的活，不是我的）：

- (a) `drop_print` 跳过 `is_anchor` 的节点：另外两条 print 仍会被删，"丢效果仍被接受"的演示保住；
- (b) 把期望改成 REFUSED：但那样这个演示就没了，R3 的缺口要另找用例钉。

## 2 ② L17 `loops.grad_loop_collect`

### 2.1 plan 现在钉的是什么

tip `test/plans/feat/linear/loops.plan.toml`（`name = "loops.grad_loop_collect"` 那条）：

```toml
expect_stdout_exact = "6.0\n3.0\n1998.0\n1\n"
```

### 2.2 今天实报的是什么

run `20261129_103905_52628_i85b` 的 `[INFO]` 原文：

```
[INFO] expect_stdout_exact differs: first difference at offset 16 (expected 17 chars, got 20 chars): expected "6.0\n3.0\n1998.0\n1\n", got "6.0\n3.0\n1998.0\n1000\n"
```

用例（`test/cases/loops/grad_loop_collect.cml`）的四行是
`6.0` / `3.0` / `1998.0` / `after.allocs - before.allocs`；**差的是第 4 行（分配块数）：`1` vs `1000`**，
前三个值逐字相同。

### 2.3 判定：**真缺陷（实现未达 plan）** —— 同时更正一处算术

- "若 plan 仍是旧值 1000 ⇒ 记录红" **不成立**：plan 钉的是 `1`。
  `1998.0` 是**第 3 行**（值本身，本来就对），不是要改的那个数；要改的若真改，是第 4 行的块数。
- tip 的实现在**每轮一次分配**（1000 轮 = 1000 块），所以是**实现落后于 plan**，不是 plan 落后于实现。
- 旁证（同一晚别的枝的量，可直接引）：
  - `internal/reports/2026-11-29-grad-loop-collect-alloc.cn.md`（`bcc94c11a6`）：把轮数改成 10 / 2 量，
    分配数 **2 / 10 / 1000** 线性；并记录"期望 17 字符 / 实得 20 字符、差在第 4 行 `1` vs `1000`"，
    与今天逐字相同。
  - `internal/reports/2026-11-29-grad-loop-collect-stream-access.cn.md`（`ac373a8cba`）：把在点判据接到
    **数组迭代形状**上，1000 → **2**（记为 `1998.0 / 2`）；而**本用例是区间 `for` 形状，判据根本没接上**
    （探针 `portAt=1` 落在 `$done` 上，`markLoopStateInPlaceOne` 静默返回）。
- ⇒ **"1" 这个数今天没有任何一次读数量到过**；量到的是 tip 的 `1000` 与另一形状的 `2`。
  若最终实现落在 `2` 上，那是**实现落地之后**才轮到"plan 的 `1` 要不要带理由改"的账；
  现在不要为了凑 `1000` 去改 plan。

## 3 ③ C 那 42 条里最像真缺陷的五条（按我的读法排序）

| 序 | 红表行 | test | 一句理由 |
|---|---|---|---|
| 1 | L49–L55 | `transpose_loop_escape.*`×6 + `transpose_runs_a_loop_rounds_backwards.nvm` | **一因七条**：全部是 `READING_REFUSAL {"transform":"jvp","function":"…","cause":"loop"}` + `jvp has no forward transform for this function`，期望的读数（`(1.0)`…`(4.0)` 六条 needle）一条都没出；系统性的求导/loop-state 面，最像这轮改动带下来的真回退 |
| 2 | L5–L8 | `compositions.grad_vjp_g_zero.{fvm,nvm}`、`grad_vmap_f.{fvm,nvm}` | `autodiff: cannot differentiate through this call of a function` —— 组合（`vjp`/`vmap`）在嵌套调用上整体拒绝；不过 tsv7 带 `known_fail_owner: the batch pass's law for a constant (modules/transforms/vmap.cpp#liftConstant)` ⇒ 是**登记过的已知红**，仍算真缺口但不是新回退 |
| 3 | L9 | `new_values.dropped_foreach_lambda` | 唯一一条 B：诊断**整条消失**（`expected exit 1, got exit 0`，`UnusedPureResult` 不报了）——"少报一条诊断"是语义面的回退，最该被判定 |
| 4 | L31–L32 | `op_stats.table.{fvm,nvm}` | `stderr` **整块表没出现**（6 条 needle 全缺，`[stderr] (empty)`）；对照 `op_stats.off_by_default.*` 是绿的 ⇒ 开关打开时表没打，功能静默失效，便宜可确认 |
| 5 | L46 | `every_generator_writes_source_the_parser_reads` | 跑它自己的 lint：`FAIL lint src/kernel/diagnostics/registry.tsv:124/:423/:425/:427` + `test/cases/trans/spelling/greedy.cml:148`（`paren lambda (untyped)`）—— 诊断目录与实际语料的对账失败，属构建完整性，不只是用例问题 |

**险些入选**：L40 `stated_mean_axis_answered_by_the_engine.nvm` —— 报错位置是 `:?:?`（诊断**没有位置**），
内容是 `the graph 'split_of_jvp_of_through_library_backward' hands on 'float[...]'`、`declares 'float'`。
"类型不匹配"本身可能是用例写法要改，但**位置为 `?:?`** 这件事单独看像一条缺陷（自指的图名 +
无位置），值得一并判。

## 4 这一件没改什么

`src/`、`test/`（用例与 plan）、`src/kernel/diagnostics/registry.tsv` 一行未动；只新增本页
（以及 README 索引那一行）。上面两个判定都是读数，改哪条、怎么改，归决策者派。