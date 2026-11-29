# `internal/backlog.md` 还开着的行：一个能读的入口

**性质**：只读脚本 + 一张页；**不接任何流程**（`r17`）。脚本 `scripts/backlog-open-rows.mjs`（`--tsv` / `--all` / `--path <文件>`）。

## 为什么要它

`internal/backlog.md` 是一张两兆多的表，由增量写入的工具追加；决策者只能读 repo、看不到聊天正文——**一份没人能读完的 backlog 等于没有 backlog**。这份页给"还开着几件事、各自归谁、哪条没有读数"一个入口。

## 两个副本：**权威在 `coord`，本树是旧副本**

| | 权威副本 `D:\Projects\Camel-wt\coord\internal\backlog.md` | 本树 `internal/backlog.md` |
|---|---|---|
| 字节 | **2,774,895** | 2,358,438 |
| **NUL 字节** | **6 个**（`read`/`edit` 工具拒读它） | **0 个** |
| 行数 | **2,805** | 2,379 |

**两棵树差 416,457 B，本树副本落后**；**NUL 只在 `coord` 副本上出现**——你读到的"没有 NUL"不是传说被推翻，是**读的是另一份文件**。脚本对两种情况都成立（按字节读、去 NUL、手工切行）。

## 方法（两处形状不稳，绕过去而不是假设掉）

1. **按字节读**、把 NUL 替换掉，再手工按行切。
2. **状态列从右往左找**：单元格里可能自带 `|`，从左数 pipe 会落到错的列；用状态词表从右往左扫。
3. **拆段行合并**：文件自述 `C-1124-6` 被拆成第 34/39/40/41 四段，所以只有**以编号开头**的行才起新行，其后 `|` 开头的行折进同一行。
4. **open = 状态不是 `done`**；`doing` 单列；**状态读不出的行单列**，不冒充 open。
5. **"带读数"** = 行里有 `读数`、或反引号代码、或 `sha`/8–40 位十六进制串。**备注不是读数**（`internal/backlog.md` 第 5 行的规定）。

## 两组读数并列

**权威副本（`--path` 指向 coord）**
```
lines: 2805
rows: 1668 (unique ids: 1580)
open rows: 1035 (doing: 93)
rows whose status could not be read: 38
open rows with a reading: 735
open rows without a reading: 300

by status: 535 taken / 176 todo / 107 in_progress / 106 open / 93 doing / 18 blocked
```

**本树副本（默认路径）**
```
lines: 2379
rows: 1588 (unique ids: 1506)
open rows: 995 (doing: 92)
rows whose status could not be read: 38
open rows with a reading: 703
open rows without a reading: 292

by status: 530 taken / 176 todo / 98 open / 92 doing / 83 in_progress / 16 blocked
```

**差**：行 +80、open +40（203 taken→+5、in_progress +24、open +8、doing +1、blocked +2）、无读数 +8；**读不出的行两边都是 38**（同一批，没有新增）。

## 与决策者读数 `rows 1450 / doing 95 / open 937` 的关系

- **本树副本落后**（差 416,457 B）——这就是此前 `+56 行 / doing −3 / open −3` 差异的**大部分来源**，**不是解析错**。
- **权威副本现在是 1668 行 / open 1035 / doing 93**，仍高于 `1450/95/937`；**因为这份文件正在被追加**（本轮指令期间还在写）。**时点不同，两个数都成立，别拿其中一个当"错了"。**
- **时点差，不宣布一致**：这份表正被追加，`1035 / 93` 与 `937 / 95` 是两个时点上的两个真数；**残留差不再追**，未定项原样保留、不硬凑。候选（未验证）：对方读数是更早的时点、或按编号去重后计、或口径含/不含 `in_progress`（去掉 `in_progress` 107 则 open 928，**与 937 差 9**）。

## 最老 10 条（权威副本，按 `更新时间`）

```
2026-11-23 22:50  C-1123-56  `Range` 缺 `map`：`map<dbl>(1..5)` 报 `NoMatchingFunction …
2026-11-23 23:00  C-1123-58  `graph_view.h` 文档说适配器对 CAST/COPY/FILL/ACCS 四种「refuse」…
2026-11-23 23:00  C-1123-59  `GraphView` 缺四项，`rewrite/fact.cpp#Source`、`module.cpp#stepsOf`…
2026-11-23 23:20  C-1123-60  gate 1 引 `../editors/vscode`，而 `editors/` **不在树里**…
2026-11-23 23:30  C-1123-61  `sem::checkResources` 不许一个算子同时写自陈访问与 `functionOperand`…
2026-11-23 01:20  C-1123-1   autodiff 没有 `:op/access_key` 的导数规则…
2026-11-23 01:20  C-1123-2   `std::cpp` 不认识 `:op/access_key`…
2026-11-23 01:20  C-1123-3   按 kind 数成员读的校验判据要改…
2026-11-23 01:20  C-1123-4   宏求值器不填 `ArgsView::resultType()`…
```

## 无读数的行：**300 条（权威）**——按"未完成"处理

前 12 条（全量用 `--tsv --path <coord> | grep no`）：

```
C-1123-65  todo     2026-11-24 00:30  5 处改成「比是不是 NaN」后没拿到实测绿…
C-1123-30  open     2026-11-23 08:45  **为什么必须一次改完**…
D-1123-36  blocked  2026-11-24 03:15  注释里的过程痕迹 + 检查脚本…
C-1124-43  open     2026-11-24 07:56  「本模块遮住 prelude」的用例必须写成…
D-1124-27  todo     2026-11-24 16:45  铁律整理成 12 条…
D-1124-31  todo     2026-11-24 16:45  收槽 (b)、标不可比 (c)…
D-1124-32  todo     2026-11-24 16:45  构建机改成按进程发令牌…
C-1124-90  open     2026-11-24 18:27  未派
C-1124-93  open     2026-11-24 18:54  未派
C-1124-120 todo     NOW            「量不到」现在有两个来源共用 exit 5…
C-1124-139 doing    NOW            分支闸门的「最落后」还在长…
C-1124-238 doing    NOW            未合车道 22 条（上限 20）…
```

## `--tsv` 用法

```
node scripts/backlog-open-rows.mjs --tsv --path D:\Projects\Camel-wt\coord\internal\backlog.md
```
首行是表头 `id / status / subject / updated / reading`；`subject` 截 80 字；`reading` 为 `yes`/`no`。