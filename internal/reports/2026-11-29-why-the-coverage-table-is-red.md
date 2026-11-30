# 覆盖表为什么红：`files` 输入差在两个报告页

> **一句话：`test/selection/coverage-table.json` 里的 `files` 输入是"仓库里被 git 列出的路径清单"的哈希，
> 与内容无关；从它生成的那笔（`a349e65165`）到现在，清单只多了两个 `internal/reports/` 下的页，于是 `--check` 红。**

## 一、读数

读数取自 `origin/integration` 的尖 `d807855d11`，用**该树自己的** `scripts/coverage-table.mjs`（`--check`）：

```
recorded: "inputs": {... "files":"sha256:5f17a79e0ff7fccc…", "plans":"sha256:a4b9be682bf5…"}
now:      "inputs": {... "files":"sha256:3391fb653133ee36…", "plans":"sha256:a4b9be682bf5…"}
```

复算验证：把 `repositoryFiles()` 那段（`git ls-files -z --cached --others --exclude-standard` → 去重 →
反斜杠归一 → 去掉表文件自身 → JS `.sort()`）在干净检出的同一棵树上原样跑一遍，得到 **9818 个路径 /
`3391fb65…`**，与 `--check` 的 `now` 逐字节相同 ⇒ 这条复算可以当尺子用。
`plans` 输入两边都是 `a4b9be68…`：**没有任何计划文件的改动参与**。

## 二、差集：`+2 / −0`，全在 `internal/reports/`

| | 计数 | 类 |
|---|---|---|
| 交集 | 9816 | — |
| 仅现树 | **2** | `internal/**` = 2（都是报告页） |
| 仅表内（已删） | **0** | — |

多进来的两个文件，及其提交：

- `internal/reports/2026-11-29-refactor-handover.cn.md` — `b54bb56fdc`
  "reports: refactor handover (…): what the lanes hold, what has no lane, and the ids"
- `internal/reports/2026-11-29-why-there-is-no-whole-tree-table.cn.md` — `3994ac8e8f`
  "reports: today has no whole-tree table, and the page says why"

## 三、为什么这会让它过期，以及怎么复现

1. **`files` 是路径集合，不是内容集合**：`scripts/coverage-table.mjs` 里 `inputs.files` 是
   `sha256(files.join('\n'))`，`files` 就是上面那串路径。**任何**被 git 列出的文件增加/删除都改这个值，
   哪怕新文件选不出任何计划——一个报告页照样成为一行 `none`（"选不出东西"本身就是表要记的读数）。
2. **表的生成时点可以定位**：`a349e65165` 这一笔的树上，那套算法给出 `files=5f17a79e…`、`plans=a4b9be68…`，
   与表里记的两个值**同时相同** ⇒ 表就是在那一笔上生成的；从那以后只多了上面两个页。
3. **复现**（只读；注意工作树得是待查的那棵，脚本的 `ROOT` 取自脚本自己的路径，不是 cwd）：

```powershell
git worktree add --detach D:\Temp\cov-tree origin/integration
node D:\Temp\cov-tree\scripts\coverage-table.mjs --check        # recorded 与 now 的 files 各是什么
node D:\Temp\cov-tree\scripts\coverage-table.mjs --tier fast    # 重生成（归合并位做，不是诊断的人做）
```

**一个坑（这页就是因为踩了它才被重写过）**：`--check` 比的是**脚本所在的树**，不是当前目录所在的树。
拿 A 树的 `scripts/coverage-table.mjs` 在 B 树里跑，读的是 A 的表与 A 的文件清单——两个哈希都真、都
不是 B 的。要查哪棵树，就用哪棵树里的那份脚本。