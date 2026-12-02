# 一条落后枝什么时候还算有效：三个问题

落后多少笔不是判据，"名字像不像"也不是。一条旧枝要不要复活，只取决于三个可以用命令回答的问题；三个都能答"是／有"时才谈换底，否则它是存档，不是补丁。

## 三个问题

| 问题 | 它排除的误判 | 给原文的命令 |
| --- | --- | --- |
| ① **行为**有没有被另一种做法覆盖？ | "文字上没人动过那几行" ≠ "这件事还没被做"。同一件事可以用不同实现落下，甚至早于这条枝的基底 | `git cherry origin/integration <枝>`（`+N` = N 笔不在尖上）；`git diff --numstat <枝> origin/integration -- <文件>`（两边各缺多少行）；再读覆盖该行为的**已绿用例** |
| ② 尖上的**设计口径**说的是哪一面？ | 代码不冲突 ≠ 前提成立。旧枝的前提常与尖上某句注释正相反，那它是设计改动，不是补丁 | `git grep -n '<判据原话>' origin/integration -- <文件>`，或 `git log -S'<标识符>' --oneline origin/integration` 找到写那句话的那笔再读 |
| ③ 有没有一条**在尖上会失败**的用例？ | 没有失败用例就没有"修"，只有"换个写法"。用例先于补丁 | 在尖上跑那条用例（`node scripts/test.js <plan>`），或查红表 `internal/reports/<日期>-promotion-*-reds.tsv` 里有没有它 |

> ①和②回答"还需不需要改"，③回答"改了会不会被看见"。只答①就换底，等于拿一条老枝当新证据。

## 例一：一段代码没被改过，但行为已被另一条路覆盖

枝：`var-paths-field-root`（1 笔，落后 419；只改 `builder_call.cpp` 11 +/3 −，无任何用例）。

- **① 文字没动，行为却有别的做法**：`git log -S'materializeCell(bound)'` 只有它的基底 `fef3d2b8a6` 一笔；可 `3695ad8cc2`（**早于它的基底**）已用"路径按值进自己的格子 + `writeBackPath` 回写"落了同一件事，用例 `path_arg_field` 在尖上是绿的。
- **② 尖上的口径与它的前提相反**：`builder_calls.cpp`「A path is handed in as its value, in a cell of its own, and **the name's cell stays here**」——它要做的恰好是造那个根格子。
- **③ 没有会失败的用例**：它要处理的形态（`var p = {…}; bump(p.a)`）在尖上期望 `2` / `2 2` 且已绿；它自己也不带用例。

## 例二：一条记录枝，同题的另一条路已经落地

枝：`ssa-residue`（1 笔，落后 1036，32 文件 +1697/−124，存档为 `archive/ssa-residue-5364dbcb40`）。

- **① 同题文件在尖上，但不是它这份**：32 个文件里 17 个在尖上存在，**没有一份逐字相同**；3 份读数页是后来改过的版本（`…-ssa-loop-carried-reads` 差 1/1 行）。
- **② 探针换了一批**：它的 15 个探针用例/计划在尖上不存在，而同一目录在尖上是另一批（`branch_carry`、`corpus_arm`、`two_writes_in_arm`、`loop_carried_plain`）。
- **③ 红表里没有它要修的那条**：只剩 `transforms / transpose_loop_escape.two_values_of_two_kinds.nvm` 一条固定红 ⇒ 它没有被尖上否定的行为要救，价值只剩记录，而记录尖上已有更新的一版。

## 读一条旧枝的固定顺序

```bash
git rev-list --left-right --count origin/integration...<枝>          # 落后多少：背景，不是判据
git cherry origin/integration <枝>                                   # 哪些补丁不在尖上
git diff --numstat <枝> origin/integration -- <文件>                  # 两边各缺多少行
git log -S'<标识符>' --oneline origin/integration                     # 谁动过这句话（≠ 行为还在）
git cat-file -e origin/integration:<同题文件>                         # 同题文件在不在
git rev-parse origin/integration:<文件> <枝>:<文件>                    # 在的话，是否逐字相同
git grep -n '<判据原话>' origin/integration -- <文件>                  # 尖上的设计口径说的是哪一面
```

前三行给事实，后四行给①和②的原文；③要一条能跑的用例。三个问题都过，才写"换底后改 X"。