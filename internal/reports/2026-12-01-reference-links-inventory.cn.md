# 引用式链接：定义、去向、引用（清点，不含改动）

2026-12-01 · 尖 `7437bc1610`（`origin/integration`）· 1809 个被跟踪 `.md`（`check-doc-links --all` 自己扫的文件集是 1784 份，两者口径不同：前者是 `git ls-files "*.md"`）

**一句话结论**：全树**真正的引用式链接定义只有 10 条**——都在两页 `CODE_OF_CONDUCT` 里，全部是外链、每条都被引用一次；**目标不存在的 0 条、死定义 0 条**。所以把引用式链接纳入 `scripts/check-doc-links.mjs`，**在当前的树上一条红都不会新增**：它的价值是机制性的（以后新写的定义有人管、写坏的引用有人报），不是抓现存缺陷。那"29 条定义"里的另外 19 行是代码样例与一行散文形近行，不是链接（§1）。

## 1 枚举：命令原文与计数

在尖上跑，`-- '*.md'` 限定被跟踪的 Markdown：

| # | 命令 | 读数 |
|---|---|---|
| A | `git grep -nE '^[[:space:]]*\[[^]]+\]:' -- '*.md'` | **30 行** |
| B | `git grep -nE '\]\[[^]]*\]' -- '*.md'` | **134 行**（多数是 `a[i][j]` 这种索引写法与代码样例；真引用 10 行，见 §4） |

A 的 30 行按"它到底是不是定义"分类（判据在 §6）：

| 类 | 条数 | 样例（`path:line` 与原文） |
|---|---|---|
| 真定义：块首、缩进 ≤3 格 | **10** | `CODE_OF_CONDUCT.md:83` → `[homepage]: https://www.contributor-covenant.org` |
| 段落中间的形近行，不是定义 | 1 | `internal/reports/2026-11-24-the-37-cases-classified.cn.md:21` → `[nvm/tree]: exit code 1: ` （上一行是正文，这是同一段的续行） |
| 代码围栏里的样例 | 18 | `docs/cpp_export_build.md:51`（另 17 处见 §4 附表，每处 1 行） |
| 缩进代码块里的一行日志 | 1 | `internal/reports/2026-11-03-which-operators-the-rule-key-scheme-cannot-spell.cn.md:373` → 6 格缩进的 `[Error]: transforms: …` |
| **合计** | **30** | |

**"29" 这个数差在哪**：把行首缩进按 CommonMark 收到 ≤3 格（定义最多缩进 3 格），6 格缩进那行日志就不是候选 ⇒ **29**；我自己第一版用 `[[:space:]]*` 宽匹配得的是 **30**。29 = 10 条真定义 + 1 条段落中间散文 + 18 条围栏样例，**真定义仍是 10**——"29 个定义"这个说法本身就是把代码样例算进去了。

## 2 表一：定义清单（10 条，全贴）

| # | 位置 | 标签 | 目标原文 |
|---|---|---|---|
| 1 | `CODE_OF_CONDUCT.md:83` | `homepage` | `https://www.contributor-covenant.org` |
| 2 | `CODE_OF_CONDUCT.md:84` | `v2.1` | `https://www.contributor-covenant.org/version/2/1/code_of_conduct.html` |
| 3 | `CODE_OF_CONDUCT.md:85` | `Mozilla CoC` | `https://github.com/mozilla/diversity` |
| 4 | `CODE_OF_CONDUCT.md:86` | `FAQ` | `https://www.contributor-covenant.org/faq` |
| 5 | `CODE_OF_CONDUCT.md:87` | `translations` | `https://www.contributor-covenant.org/translations` |
| 6 | `docs/CODE_OF_CONDUCT.cn.md:83` | `homepage` | `https://www.contributor-covenant.org` |
| 7 | `docs/CODE_OF_CONDUCT.cn.md:84` | `v2.1` | `https://www.contributor-covenant.org/version/2/1/code_of_conduct.html` |
| 8 | `docs/CODE_OF_CONDUCT.cn.md:85` | `Mozilla CoC` | `https://github.com/mozilla/diversity` |
| 9 | `docs/CODE_OF_CONDUCT.cn.md:86` | `FAQ` | `https://www.contributor-covenant.org/faq` |
| 10 | `docs/CODE_OF_CONDUCT.cn.md:87` | `translations` | `https://www.contributor-covenant.org/translations` |

两页是同一段上游模板（Contributor Covenant 2.1）的中英版；标签是**文档内作用域**，两页各有一份、互不继承。10 条定义**没有一条是仓库内路径**。

## 3 表二：目标是否存在

| # | 位置 | 目标 | 类型 | 存在？ |
|---|---|---|---|---|
| 1–10 | 上表 10 行 | 见上表「目标原文」 | **外链（https）** | 不核（外链，按口径只记不判） |

- **仓库内路径目标：0 条** ⇒ 没有可判的"目标不存在"；
- 因此 `git cat-file -e <尖>:<path>` 这一路判据在本树上没有一条要跑——**缺失 0 条**；
- 10 条外链是 Contributor Covenant 的官方地址，本次不动、不核、不改。

## 4 表三：死定义（没被 `[text][ref]` 引用的定义）

| 结论 | 条数 | 说明 |
|---|---|---|
| 死定义 | **0** | 10 条定义各被引用 1 次，10/10 |

引用证据（每条定义各一行，原文）：

| 定义 | 引用它的行 |
|---|---|
| `homepage` | `CODE_OF_CONDUCT.md:77` → `…adapted from the [Contributor Covenant][homepage], version 2.1…` |
| `v2.1` | `CODE_OF_CONDUCT.md:77` → `…available at [https://www.contributor-covenant.org/version/2/1/code_of_conduct.html][v2.1].` |
| `Mozilla CoC` | `CODE_OF_CONDUCT.md:79` → `…inspired by [Mozilla's code of conduct enforcement ladder][Mozilla CoC].` |
| `FAQ` / `translations` | `CODE_OF_CONDUCT.md:81` → `…see the FAQ at [https://www.contributor-covenant.org/faq][FAQ]. Translations are available at […/translations][translations].` |

`docs/CODE_OF_CONDUCT.cn.md` 的 5 条在 `:77` / `:79` / `:81` 有对应的中文引用（形状相同，标签相同），未逐字贴。

**附表：18 处围栏里的样例定义**（都是代码，不是链接；`path:line` 各 1 条）：
`docs/cpp_export_build.md:51`、`internal/collab/read-order-edge-vs-seal.md:19`、`internal/collab/task-blockroot-handover.md:37`、`internal/questions/reviews/2026-11-27-how-does-a-handle-type-name-become-visible-in-a-block.cn.md:29`、`internal/reports/2026-11-03-which-operators-the-rule-key-scheme-cannot-spell.cn.md:241`、`internal/reports/2026-11-15-var-to-ssa-step2a-landing-zone.cn.md:48`、`internal/reports/2026-11-26-the-four-slow-capacity-cases-were-reading-a-parse-error.cn.md:106`、`internal/reports/2026-11-29-cml-printer-coverage-shapes-vs-operators.cn.md:24`、`internal/reports/2026-11-30-block-effect-not-in-the-block-type.cn.md:28`、`internal/reports/H232-generic-rule-bridge.md:34`、`internal/reports/when-before-the-count.md:51`、`internal/reviews/2026-11-03-a-returned-literal-is-not-built-into-the-declared-shape.cn.md:21`、`internal/reviews/2026-11-03-a-second-rule-under-one-key-is-judged-by-its-when-text.cn.md:17`、`internal/reviews/2026-11-20-a-stated-reduced-rank-is-the-backward-halves-declared-exit.cn.md:25`、`internal/reviews/2026-11-20-the-refusal-of-an-unnamed-access-waits-for-the-declarations.cn.md:26`、`internal/reviews/2026-11-23-float-and-f32-name-one-type-or-two.cn.md:13`、`showcase/d4-mcts/README.cn.md:135`、`showcase/d4-mcts/README.md:150`。

**另有两处"像引用、其实不是"**，写在这里免得下一个人把它们当链接去追：`docs/stdlib-reference.md:2788-2789` 的 `a[i][k]`、`b[k][j]` 是矩阵乘法的**索引写法**（正文，不在代码里），不是 `[text][ref]`；任何按 `\]\[label\]` 数的检查器都会数到它们，所以"引用式链接检查"必须先把"标签有没有定义"作为前提（没有定义的双方括号就是正文）。

## 5 一句话结论

若把引用式链接纳入 `check-doc-links`：**会新增的红是 0 条（目标不存在 0 条），死定义也是 0 条**——这一格在当前的树上只能防未来，抓不到现存缺陷；它真正的成本不在"红多少"，而在要给检查器加一段"定义收集 + 引用展开 + 快捷键式（`[label]`）歧义"的解析（那是冻结后那一格的事，本页不动检查器）。

## 6 口径与边界

- **什么算定义**：`[label]: dest` 只有在**所在段落迄今全由定义构成**时才算定义（CommonMark：定义可以连续成块、那一块不渲染；但段落中途的 `[x]: y` 是正文）。`internal/reports/2026-11-24-the-37-cases-classified.cn.md:21` 就是后者，所以不计入。
- **缩进**：定义最多缩进 3 格；≥4 格是缩进式代码块（§1 那 1 行日志），不是定义。
- **代码里的不算**：围栏（```/~~~）与行内代码（等长反引号）里的定义与引用都不算——本树 134 行 `][` 绝大多数是 `a[i][j]` 索引与样例，正是靠这一条才降到 10 行真引用。
- **外链不核**：10 条目标全是 https，按口径只记不判（核外链要联网，与本仓库的闸无关）。
- **快捷键式未计入**：`[label]`（不带第二对方括号）与正文里的普通方括号无法区分，本页不统计；本树 10 条定义全部以 `[text][label]` 形式被引用，所以不影响上面的 0/0 结论。
- **只读**：没有改 `scripts/check-doc-links.mjs`，没有改任何被引文档；清点脚本放在 `tmp/` 未入库。

## 7 复现

1. 计数：上面 A、B 两条 `git grep` 直接可跑（在尖上）。
2. 分类：需要一段按"围栏 + 行内代码 + 块首"过滤的解析，判据就是 §6 那四条；本轮的脚本在 `tmp/refs/inventory.mjs`（未入库，只读）。
3. 判存在（若将来有路径目标）：`git cat-file -e origin/integration:<相对页面的路径>`。