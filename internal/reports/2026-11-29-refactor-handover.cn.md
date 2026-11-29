# 重构交接清单（`D-1129-032`）

**交接对象**：决策者（其子代理在本机容器里做）。
**时点**：2026-11-29 22:2x（Asia/Shanghai）。**尖**：`origin/integration = 0b218584fd`，`origin/develop = 0b218584fd1a`（同一 sha）。
**口径**：本表只列**车队正在做或已交回未合**的重构卡；CC 卡（C1/C2/C3/C4/C5/C6/C7）与缺陷卡不在表内，仍归车队。

## 一、在做的重构卡（车道上真有的东西）

| 卡号 | 内容 | 枝与尖 | 最后一次读数 | 做到哪一步 / 下一步 | 未提交改动 |
|---|---|---|---|---|---|
| `task-6` | SSA 残留归零（`lane/ssa-residue`） | 无新提交；会话已两次上下文耗尽 | 见 `internal/reports/2026-11-29-ssa-residue.cn.md`（"有 SSA 降法、无 SSA 遍"） | **已停**；SSA 的实际推进已转到 `--lowering ssa` 三笔（见下） | 无（车道教称树干净） |
| SSA 三笔（`D-1129-031` 口径） | ①经路径写 ②循环体里的分支臂 ③导出值登记 | `lane/ssa-path @ dda0ae4c04`（ahead 2）；探针枝 `lane/ssa-path-write @ d36a4a5954`（ahead 3，未合线） | ① **已通**（`arr_rmw_nested` 两侧 59–64 ms 出 `2 3`）；② **未做**，`ssa` 74 ms 拒：`--lowering ssa does not handle a branch arm yet: the var perm1`；另一形态是编译器缺陷 `OPER … between BRCH and JOIN … belongs to two arms` | **② 是本卡现在的边界**：靶子 = `fannkuch_v1_original --arg n=7` 跑完且与参考同；`ssa_lowering.plan.toml 22/22` | 无 |
| `task-33` | 两处"用字符串认算子"改按算子 id（ONNX `append_arr`、walkmachinery `enter`）+ header-weight 量具 | `lane/kinds-oper`（`aa2d3dbaa5` 基，无提交） | 已核：`git grep '":struct/append_arr"\|":op/enter"' -- src` = 15 行，目标 3 处（`exporter.cpp:2590/1355`、`walkmachinery.cpp:589`）；`transpose` 那半在尖端已用 `constructedOperators().enter` | 分析已完成、**代码未写**；量具 `test/tools/header-weight.mjs` 未跟踪 | 两个未跟踪文件（量具 + 它的探针计划） |
| `task-225` | `ShadowFrame` 不存 `impl`、帧栈只收视图，实现只在流水线钩子处当场配对 | `lane/tools-view @ 43af1727d7` 之上 | `src/tools` 非注释 `GCGraph\|GraphDraft` 计数 23 → 目标 ≤ 5（未达） | **返工中**（上一版只减不增被否）；下一步 = 帧栈只持视图 + `implOf`/`viewOf` 收一处 | 未报 |
| `task-229` | 四样 kind 完整迁移（`core.shape`/`permissions`/`instance`/`reorder`）：新登记 + 读者切新 store + 删旧 `KindSpec`（同一笔） | 原料 `lane/facts-kinds @ f92b09c353a8`（三笔曾被 `revert -m 1`）；现状 `core_kinds.cpp` 在 integration 上不存在 | `KindSpec<` 在 `runtime/core_facts.cpp` 仍 **10** 处 | **未开工**（原料在，缺执行车道）；一个 kind 一笔，建议顺序 `reorder → instance → permissions → shape` | 无 |
| `task-238` | `task-229` 笔 P 后三半（`inspect --facts` 逐图算、`facts_check` per-graph tally、`facts_export 28/28`） | `lane/task-229 @ 38c6939373`，树 `cli-rework`，clean | `smoke/core 10/10 · feat/tools/facts 11/11 · graph_facts 11/11` = 32/32；`FACTS seeded` 七行原样 | 卡在 `task-229` 之后（`blocked_by`）；**未开工** | 无 |
| `task-23` | 内联体挪出类定义前先判热路径（3b 的体） | 无枝（上一任 `lane-ssa-residue` 名下） | 参考读数：`frame.h → runtime/graph.h` 边 246 TU；删后 100/659 编不过；图算 359 → 317 | **未开工**：先出"热/不热 + 调用点"表，再挪 | 无 |

## 二、归你、但车队这边没有车道的（编号来自你的派工）

- **`task-194` / `task-195`**（3b 两格之一）与 **`task-196` / `task-197`**（另一格）：**车队从未派过，无枝、无读数、无未提交改动** —— 表里给不出"做到哪一步"，因为一步都没走。
- **收敛车道 N / O / P**：同上，车队无对应枝；`internal/backlog.md` 里只有历史记录（3a/3b 早期各轮），没有在跑的。
- **架构五条路线上的步骤**：车队在跑并且**属于重构**的只有上面 `task-6/23/33/225/229/238` 六张；其余在跑的是 CC（C1→C2、C3/C4、edit/view、C7）与缺陷，不随重构转交。

## 三、backlog 里归为重构/收敛/3a/3b 的条目

用手工列名字不可靠（`internal/backlog.md` 里 `重构|收敛|3a|3b|残留` 命中 **432 行**，绝大多数是历史已完成行）。取法是这一条命令，你在容器里跑同一句即可拿到全集：

```powershell
Get-Content internal/backlog.md -Encoding UTF8 | Select-String -Pattern '^\|' |
  Where-Object { $_.Line -match '重构|收敛|3a|3b|残留' -and $_.Line -notmatch '\| done \|' } |
  ForEach-Object { ($_.Line -split '\|')[1].Trim() }
```

**当前状态为 doing 的重构条目（车队手上真有的）**：`task-6`、`task-23`、`task-33`、`task-225`、`task-229`、`task-238` —— 与第一节同集合。
**历史条目**（编号仅供追溯，不再有车道）：`C-1123-55`、`C-1123-14`、`C-1123-17`、`C-1123-19-4/5`、`C-1124-3/4/5`、`C-1124-13`、`C-1124-31`、`C-1124-47`、`D-1123-71`、`D-1123-92`、`D-1123-127`、`D-1123-132b`、`D-1123-137`。

## 四、交接后车队的边界

1. 在做重构的车道**做完手上这一步就停**，不再接重构卡（`task-33` 已停在提交边界；`task-225` 的返工等你接）。
2. 车队保留：CC（C1/C2 `743cc6b4e3`+新验收、C3/C4、edit/view、C7）、缺陷（`D-1129-029` 四条已派）、EACH 族（W1/W2、W3/W5、W6、W7）、prl 汇合语义、fvm 回归二分、E3 收尾。
3. 合并位照常读、合 `dm/refactor-*`，与 CC 枝同一队列，**CC 关键在前**。