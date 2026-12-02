# core-editblocks

改图只有 `view`/`edit` 块；句柄出块由类型检查报命名错误、标签不进图；`open`/`commit`/`graph_of`/`abort`/`graphs_of` 公开接口删除；`opt::optimize` 重复到不动点并带参数。主人：决策者（子代理 `dev-editblocks`，枝 `dm/core-editblocks`）。判据原文在 `internal/plans/2026-12-04-freeze-acceptance.cn.md` 第二节。

## 记录

- 2026-12-02 16:40（协调者）立项（`D-1202-164`）。同日 `D-1202-163` 的"第一测"原误挂在 `core-transforms` 下，现归本事项：`dm/core-editblocks@22caf6bc0a`（底 `6c973be4d8`，换底到当尖），`-AsMerge` 合读层全后端 + `feat/opt` 整层、`modules/graph*`、`trans/spelling`；`ast_hashes` 重录 83 行仅本枝文件、4 处期望改动依据设计（块体自身是一张图、`abort` 与二次提交写不出、`edit` 里一步失败是块的错误值而非故障退出）。

## 00:15 批 B 换新尖（决策者 `D-1202-321`）

- 新尖：`dm/core-editblocks@9281210649`——`8bd37efbfd` 合了含 node-kinds 的镜像 `ac2c7bdaf5`，只解 AST 哈希冲突、**重录两行**、`0 stale`。
- 读的口径（新规则）：**默认后端 + 按改动选计划**（`graph*` 十个计划、`feat/opt`、`feat/compile`、`parse`）。
- 另在**干净当尖**上先单跑两条 `feat/opt` 红做对照（作者在兄弟枝的构建上看到）：`inline_rule_tag` 的 `by_cpp`/`by_camel`（**main 14 个节点而非 22，被修饰的被调函数被内联进来**）、`progen_check`（**165 s 后失败**）。**尖上也红 ⇒ 尖端自带；尖上绿 ⇒ 本枝的**。
- 顺序：批 A（`ref-fields`/`release`/`hot-opt`/`attempt-loop` 一次读一次落）在前，批 B 随后（194 文件）。


- 2026-12-03 05:50（协调者） **`dm/core-macro-transforms-2` 归本事项**（决策者 `D-1202-414`：同一作者、叠在 `editblocks-2` 上、改 `std::macro` 与内核提交的引用表）——已从 `core-transforms` 的 `branches` 挪来，并把已送出的 `dm/core-editblocks-2` 一并补进本事项 `branches`。开工次序仍按 `D-1202-405`：等 `dm/core-editblocks-2@aa17e84f86` 那车的内核笔（按存活节点推引用表）加完再送。
