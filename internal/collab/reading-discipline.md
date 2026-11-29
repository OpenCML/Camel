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
“交了”在形式上不成立（同一形状的旧账见 `internal/collab/coordinator.md:553` 的游离头记录）。

**规矩**：说“某笔在枝上”，先数它的 ref；`0 refs` 的只能叫“悬空对象”，不能当“枝上已有”。

**判别命令**：
```powershell
git -C D:\Projects\Camel for-each-ref --contains <sha> --format='%(refname)'
(git -C D:\Projects\Camel for-each-ref --contains <sha> | Measure-Object).Count
```

**出处**：本页命令读数（2026-11-29 13:0x）；悬空链的旧账 `internal/collab/coordinator.md:553`。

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