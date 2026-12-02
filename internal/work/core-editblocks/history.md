# core-editblocks

改图只有 `view`/`edit` 块；句柄出块由类型检查报命名错误、标签不进图；`open`/`commit`/`graph_of`/`abort`/`graphs_of` 公开接口删除；`opt::optimize` 重复到不动点并带参数。主人：决策者（子代理 `dev-editblocks`，枝 `dm/core-editblocks`）。判据原文在 `internal/plans/2026-12-04-freeze-acceptance.cn.md` 第二节。

## 记录

- 2026-12-02 16:40（协调者）立项（`D-1202-164`）。同日 `D-1202-163` 的"第一测"原误挂在 `core-transforms` 下，现归本事项：`dm/core-editblocks@22caf6bc0a`（底 `6c973be4d8`，换底到当尖），`-AsMerge` 合读层全后端 + `feat/opt` 整层、`modules/graph*`、`trans/spelling`；`ast_hashes` 重录 83 行仅本枝文件、4 处期望改动依据设计（块体自身是一张图、`abort` 与二次提交写不出、`edit` 里一步失败是块的错误值而非故障退出）。