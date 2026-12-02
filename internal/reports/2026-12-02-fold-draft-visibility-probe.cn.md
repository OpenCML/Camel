# 探针：同一草稿里 `replace` 之后，查询看到的是新值（前提成立）

**结论一句**：在当尖 `88949010c6` 上，**看到的是新值** ⇒ ① 的前提成立；`2026-12-01-opt-quadratic-and-draft-visibility.cn.md:48-69` 那条"读到旧值"的判读**是误读**——它剩下的那个 `opers: 1` 是**图的锚点（anchor）**，`foldable` 按设计就一直拒绝它，不是缓存旧值。骨架可以动。

- 工作树 `D:\Temp\arprobe`，detached 在 **`88949010c6`**（`out/latest/build-info.json` = `88949010c6 (clean)`，试探补丁已 revert、`git status` 空）。
- 探针是**临时**改 `src/stdlib/opt.cml` 的 `fold_rounds`（只打印、不改语义），跑完已 `git checkout -- src/stdlib/opt.cml` 并重建成 clean。

## 用例与探针（原样）

用例 P1（`D:\Temp\probe\chain2.cml`）：

```cml
func main() sync { let a = 1 + 2; let b = a + 3; println(b) }
```

探针把 `fold_rounds` 临时改成（`opt.cml`，原 `:483-487`）：

```cml
func fold_rounds::<F>(f: F, budget: int) => F! when is_function::<F>() sync {
    let d = open(f)
    let before = all_nodes(graphs(d))
    probe_counts("before", before)
    probe_detail("before", before)
    let hot = before->filter<evaluated>
    println("PROBE hot_before=", len(hot), " (what one round over this list would evaluate)")
    let changed = fold_round(hot, budget)
    println("PROBE changed=", changed)
    // The nodes the round replaced are gone with them, so the graph is asked again: the question is
    // what a query reads now, of the nodes that are in the draft after those replacements.
    let after = all_nodes(graphs(d))
    probe_counts("after_that_round", after)
    probe_detail("after_that_round", after)
    let hot2 = after->filter<evaluated>
    println("PROBE hot_after=", len(hot2), " (same questions, asked of the draft after the replace)")
    let changed2 = fold_round(hot2, budget)
    println("PROBE changed_after=", changed2)
    probe_counts("after_second_round", all_nodes(graphs(d)))
    return if changed then committed(d)->fold_rounds(budget) else abandoned(d, f)
}
```

`probe_detail` 对每个 `Oper` 节点打印 `ninputs / constant_inputs / foldable / anchor / evaluated / write(is_written_slot) / written_inputs`。

## 输出（原样）

```
PROBE detail  before  oper: ninputs= 2  constant_inputs= 2  foldable= true   anchor= false  evaluated= true   write= false  written_inputs= 0
PROBE detail  before  oper: ninputs= 1  constant_inputs= 0  foldable= false  anchor= true   evaluated= false  write= false  written_inputs= 0
PROBE hot_before= 1  (what one round over this list would evaluate)
PROBE changed= true
PROBE detail  after_that_round  oper: ninputs= 1  constant_inputs= 1  foldable= false  anchor= true  evaluated= false  write= false  written_inputs= 0
PROBE hot_after= 0  (same questions, asked of the draft after the replace)
PROBE changed_after= false
PROBE  after_second_round  evaluated= 0  foldable= 4  written_slot= 0  nodes= 7
PROBE  before  evaluated= 0  foldable= 4  written_slot= 0  nodes= 7      <-- 第 2 轮：commit 后重开的新草稿
PROBE detail  before  oper: ninputs= 1  constant_inputs= 1  foldable= false  anchor= true  evaluated= false  write= false  written_inputs= 0
```

## 逐条判读

| 查询 | 旧值还是新值 | 依据 |
|---|---|---|
| `inputs()` / `is_constant()`（`evaluated` 与 `constant_operands` 的组成） | **新值** | 同一个图里 `let a = 1+2` 的 `+` 被 `replace` 掉之后，用户节点那行的 `constant_inputs` 由 **0 → 1**；`replace` 把它接到的常量已经在这份草稿里读得到 |
| `evaluated(n)` | **新值**（并如实回答 `false`） | 上面那行 `evaluated= false` 的原因是 `anchor= true` ⇒ `is_operation` 里 `may_be_recomputed` 要求 `foldable`，而 `foldable = !is_anchor && !is_written_slot`（`opt.cml:387-389`）；**不是**让 `evaluated` 读到旧值。`hot_after= 0` 由此而来 |
| `foldable(n)` | **新值** | `anchor= true` 才是它 `false` 的原因；`write= false`，`is_anchor` 为真 |
| `is_written_slot(n)` | **新值** | 草稿上它本来就是**每次现算**（`read.cpp:1019-1022` 对草稿 `make_shared<WrittenSlots>(*node.transaction)`），不可能旧；探针里 `write= false`、`written_inputs= 0` 在 replace 前后一致，另证不误报 |
| `replaced(n, value)`（`replace`） | 生效 | `changed= true`，且 `nodes= 7` 不变、`opers` 由 2 降到 1（`std::stats opt::fold std::stats`，见下） |

**交叉验证（关键）**：第 2 轮是 `committed(d)->fold_rounds` 之后**重开的新草稿**，它读到 `constant_inputs= 1 / anchor= true`，与第 1 轮草稿里 `replace` 之后的读数**逐字段相同** ⇒ "同一草稿 replace 之后"与"提交后再开"没有分歧 ⇒ 不存在"读到旧值"的视图缺陷。

`(std::stats opt::fold std::stats std::nop)`：`"nodes":7 "opers":2` → `"nodes":7 "opers":1`，剩下那 1 个就是锚点。

## 与 12-01 报告那条的关系

`2026-12-01-opt-quadratic-and-draft-visibility.cn.md:48-69` 用"同一 draft 连跑 4 轮、`opers` 应为 0 却是 1"判"读到旧值"。在当尖上同一用例复现出来的是：**一**轮就折到不动点，`opers: 1` 是**锚点**（`println(b)` 的实参 = 图的出口值，`foldable` 按设计拒绝它，`opt.cml:384-386` 写着"`replace` refuses a node that anchors its graph"）⇒ 那条判读把"锚点不折"当成了"读到旧值"。当时（`2571f508f1`）逐轮提交的骨架也确实每轮只折一层，但"读旧值"这个归因不成立。

## 边界

- 只回答 ①（可见性），**没有改骨架**（按 ④ 等发话）；② worklist 未开。
- 计时类一条没量（本轮不需要；构建机 load 24–28）。
- 探针改动已 revert，工作树 = `88949010c6` clean；探针程序在 `D:\Temp\probe\`（`chain2.cml`、`letb.cml`、`nested.cml`、`varwrite.cml`，后者因 `'a' is immutable and cannot be passed to a var parameter` 编译不过，未用）。