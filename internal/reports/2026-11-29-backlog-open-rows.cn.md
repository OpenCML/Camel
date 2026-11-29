# `internal/backlog.md` 还开着的行：一个能读的入口

**性质**：只读脚本 + 一张页；**不接任何流程**（`r17`）。脚本 `scripts/backlog-open-rows.mjs`（`--tsv` / `--all`）。

## 为什么要它

`internal/backlog.md` 是 **2,358,438 B**、**2379 行**的一张表，由增量写入的工具追加，**含 NUL 字节**（`edit`/`read` 读不了）。决策者只能读 repo、看不到聊天正文——**一份没人能读完的 backlog 等于没有 backlog**。这份页给"还开着几件事、各自归谁、哪条没有读数"一个入口。

## 方法（两处形状不稳，都是绕过去而不是假设掉）

1. **按字节读**、把 NUL 替换掉，再手工按行切——不信任编辑器的解码。
2. **状态列从右往左找**：单元格里可能自带 `|`（代码、内嵌表格），从左数 pipe 会落到错的列；而 `状态` 在行的尾部，用一个状态词表（`done/todo/open/doing/taken/blocked/in_progress`）从右往左扫即可。
3. **拆段行合并**：文件里确实有一行被拆成四段（`C-1124-6` 的备注自述"本行在文件里被拆成第 34/39/40/41 四段"），所以只有**以编号开头的行**才起新行，其后以 `|` 开头的行折进同一行。
4. **open = 状态不是 `done`**（`todo/open/doing/taken/blocked/in_progress` 都算"没做完"）；**`doing` 单独数**（那是某人手上正在做的）；**状态读不出的行单独数**，不冒充 open。
5. **"带读数"** = 行里有 `读数`、或反引号代码、或 `sha`/8–40 位十六进制串。**备注不是读数**（`internal/backlog.md` 第 5 行自己这么规定）。

## 脚本读数（`node scripts/backlog-open-rows.mjs`，**exit 0**）

```
lines: 2379
rows: 1588 (unique ids: 1506)
open rows: 995 (doing: 92)
rows whose status could not be read: 38
open rows with a reading: 703
open rows without a reading: 292

by status:
    530  taken
    176  todo
     98  open
     92  doing
     83  in_progress
     16  blocked
```

**一句话**：**995 行还开着**（唯一编号 **940**），其中 **292 行没有任何读数**——**那批按"未完成"处理**。

## 与决策者读数 `rows 1450 / doing 95 / open 937` 的核对

| 指标 | 决策者读数 | 本脚本 | 差 | 说明 |
|---|---|---|---|---|
| 行数 | 1450 | **1588**（唯一编号 **1506**） | +138 / +56 | **82 条是同一编号被写了两行**（1588−1506）；按唯一编号仍多 **56**，**原因未定** |
| `doing` | 95 | **92** | **−3** | 未定 |
| `open` | 937 | **995**（唯一编号 **940**） | +58 / **+3** | 按唯一编号只差 **3** |

**两个"差 3"很可能是同一批 3 行的两种读法**——但我**没有读数证明**是哪 3 行，所以**不并、不解释成一致**。
**56 条行数差**同样**未定**。候选（**未验证，只列出来**）：① 对方只数主表某一段；② 我把某些续行起成了新行；③ 对方按编号去重时用了不同的编号正则。
**复算方式**：`node scripts/backlog-open-rows.mjs` 与 `--tsv`；**两边口径写在上面第 2–5 条**，下一轮谁都可以照着复核。

## 最老 10 条（按 `更新时间`）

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

## 无读数的 292 行（前 12 条，全量用 `--tsv` 过滤 `reading = no`）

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

## `--tsv` 前 10 行原文

```
id	status	subject	updated	reading
C-1123-56	todo	`Range` 缺 `map`：`map<dbl>(1..5)` 报 `NoMatchingFunction <(x:int)=>int pure> (Range)`，候选只有…	2026-11-23 22:50	yes
C-1123-58	todo	`graph_view.h` 文档说适配器对 CAST/COPY/FILL/ACCS 四种「refuse」，而两个适配器实现都答 `kNoOper`…	2026-11-23 23:00	yes
C-1123-59	todo	`GraphView` 缺四项，`rewrite/fact.cpp#Source`、`module.cpp#stepsOf` 等要用：①…	2026-11-23 23:00	yes
C-1123-60	todo	gate 1 引 `../editors/vscode`，而 `editors/` **不在树里**…	2026-11-23 23:20	yes
C-1123-61	todo	`sem::checkResources` 不许一个算子同时写自陈访问与 `functionOperand`…	2026-11-23 23:30	yes
C-1123-1	todo	autodiff 没有 `:op/access_key` 的导数规则…	2026-11-23 01:20	yes
C-1123-2	todo	`std::cpp` 不认识 `:op/access_key`…	2026-11-23 01:20	yes
C-1123-3	todo	按 kind 数成员读的校验判据要改…	2026-11-23 01:20	yes
C-1123-4	todo	宏求值器不填 `ArgsView::resultType()`…	2026-11-23 01:20	yes
```
（`--tsv` 首行是表头；`subject` 截 80 字；`reading` 为 `yes`/`no`。）