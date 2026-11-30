# 合并工具的一处缺口：`internal/reports/README.md` 不在生成物登记表里（2026-11-30）

本页只把判断所需的事实放齐；配置与工具都没有动。

## 一、现象

夜里同一张座位上的三枝，在不同的时刻被 `merge-batch` skip，skip 的是同一个文件：

| 枝 | 枝尖 | skip 原因 |
|---|---|---|
| `dm/autodiff-a7` | `a0e57767eb` | `textual conflict in internal/reports/README.md` |
| `lane/facts-portable-face` | `f7aecc546a` | 同上 |
| `lane/enter-shape` | `9d279841e7` | 同上 |

原文格式：`scripts/merge-batch.mjs:228` 产出 `textual conflict in <文件列表>`；`:747` 在 summary 里打印
`  skipped   N`，随后每行 `    <枝>: <原因>`。所以那三行是
`    dm/autodiff-a7: textual conflict in internal/reports/README.md` 一行、另两枝同式。

## 二、根因

`scripts/generated-files.json` 的 `generated` 只登记两项：`test/selection/coverage-table.json` 与
`docs/stdlib-reference.md`。那份文件自述的做法是：只在一处合并的冲突**全部**落在表里这几个文件时，
取 integration 侧，然后在合完的树上跑一次 `regenerate`、一次 `check`。

`internal/reports/README.md` 不在表里 ⇒ 它不在那条"取 upstream 侧 + 重生成"的通道里 ⇒ 冲突按普通文本
冲突处理 ⇒ 枝被 skip 并交回作者 rebase（`scripts/merge-batch.mjs:13-14`：座位从不自行解冲突）。

## 三、建议的登记行

与上面两项同形（放在 `generated` 数组里）：

```json
{
    "file": "internal/reports/README.md",
    "regenerate": "node scripts/reports-index.mjs --write",
    "check": "node scripts/reports-index.mjs --check"
}
```

## 四、反证：不登记也行，代价是每枝到达前自己重生成

`internal/reports/README.md` 是 `node scripts/reports-index.mjs --write` 的产物，所以在这个缺口上它
与另外两项同类，不是要发明一种新处理。不登记时，每条枝必须在到达座位之前自己重生成索引，而索引的内容
随别人加页而变——那一页的一行就是目录里现有的页，任何别的枝新增一页，索引就变。于是：

- 作者在自己枝上重生成一次，到达时可能又落后于尖（尖上别人加了页）；
- 座位侧要"到达时重生成"才不会互相踩，而这条通道正是登记表给的；
- 谁先谁后都要重来一遍，次序由座位决定，不由枝决定。

今晚那三次 skip 就是这条机制：三枝各自带着自己那次重生成，谁也不等于尖上的索引。

## 五、边界

这是元层：工具的配置与行为。本页不改 `scripts/generated-files.json`，不改 `scripts/merge-batch.mjs`，
也不推；要不要把这一行登记进去由决策者点头。本页只把上面四段事实放齐。

## 六、后记

本页写完之后，决策者已在 `fsh-dev` 上把这一项登记进 `scripts/generated-files.json`（`D-1130-152` 第 ② 条，
`regenerate` / `check` 与 §三 相同），并在自测 `merge-batch`，随后随一辆车带上（`origin/fsh-dev` 已从
`a3a41263b4` 前进到 `87ef18a96e`）。**本页保留原样**：它记录的是缺口与它的机制，与"谁在什么时候补上"是两件事；
后来读这页的人应当能看出，这条登记是**因为三次 skip 才被补的**，不是一开始就在表里。

另：`scripts/generated-files.json` 里还有一项**故意不登记**的 `test/plans/feat/parse/golden/ast_hashes.txt`
（理由不同：它的记录要跑已编译的编译器）。它与本缺口不是一类，本页不把它当成"漏登记"。