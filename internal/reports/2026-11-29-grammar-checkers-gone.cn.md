# 缺陷：两条 grammar 检查器随编辑器扩展一起离开仓库，调用方没跟（`tools.grammar.{files,tables}`）

**类型**：测试侧旧账（调用方未跟）——**不是路径写错，也不是从来没进仓**。**状态**：只读，未改 `src/`、未改 plan。

## ① 两个脚本在哪：仓库里**已经没有了**，是被删的

- `git ls-files 'editors/vscode/scripts*'` → **空**（当前树里没有该目录）。
- `git log --oneline -5 -- 'editors/vscode/scripts/'` 最新一条是：
  **`2de5b196f8`** —— `root: the editor extension, the logo and the export matrix leave; the log becomes a changelog and pypi a package directory`
- `git log --all --diff-filter=D -- '…/check-grammar.mjs' '…/check-manifest.mjs'` → 同样只命中 **`2de5b196f8`**。
  ⇒ **两个文件是被删的（随编辑器扩展整块移出仓库），不是改名、不是从来没提交。**

## ② 引用它们的点（`file:line`）

`test/plans/feat/tools/grammar.plan.toml`：

```
:12  case = "../../../../editors/vscode/scripts/check-grammar.mjs"
:24  case = "../../../../editors/vscode/scripts/check-manifest.mjs"
```

⇒ plan 仍在把这两个路径当"用例"跑（`node` 执行），删文件之后每次都是
`Error: Cannot find module '…/editors/vscode/scripts/check-grammar.mjs'`（`MODULE_NOT_FOUND`）。

## ③ 判类

**脚本真的被删了（`2de5b196f8`），调用方没跟** —— 修法二选一：**恢复脚本**，或**把这两条 plan 条目随扩展一起删掉**。
不是"路径写错（改名后没跟）"：`--diff-filter=D` 明确是删除，不是重命名；
也不是"从来没进仓"：它在 `2de5b196f8^` 里完整存在过。

## ④ 它们原本在查什么（删前的文件头，原文）

- **`check-grammar.mjs`**：`Checks the tables of syntaxes/camel.tmLanguage.json against the language's own sources:`
  `keywords — every keyword of include/camel/parse/syntax/token_kinds.def … is matched by exactly one pattern of the`
  `grammar's "keywords" rule, and that rule lists no other word; operators — every operator and separator of that table is matched in full …`
- **`check-manifest.mjs`**：`Checks that the files of the extension agree with each other, without loading any package:`
  `package.json, language-configuration.json and syntaxes/camel.tmLanguage.json are valid JSON; the paths the manifest contributes exist;`
  `the grammar's scope name and the language id are the ones the manifest registers; … the two Camel-specific semantic token modifiers`
  `('mutable' for var, 'sync' for sync func) are declared, mapped to a TextMate scope and styled by default; …`

**「它们不跑，等于哪一项没人查」一句话**：
**编辑器的语法定义与语言自身词法表的一致性（关键词/运算符是否全覆盖、语法文件与清单是否互相一致）没有任何检查**；
而且**它已经不只是"没人查"——这两条用例现在只会报 `MODULE_NOT_FOUND`，是一条看不见红的坏门**。

## 边界

不改 `src/`、不改 plan；删两条还是恢复脚本归决策者。