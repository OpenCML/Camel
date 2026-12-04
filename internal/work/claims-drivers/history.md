# claims-drivers

## 2026-12-02 20:00 立项（协调者）

- 来源：`internal/reports/2026-12-02-cc-claims-audit/README.cn.md` 的"没有程序或工具"一节，三条都是**工具/基准**，不碰核心层。
- 为什么单独立项：三条目标互不相同（一个基准移植、一个故障注入驱动、一个 pass 两种写法的同构比较驱动），但同属"把审计缺口变成可跑的东西"，故一个事项、三条分支，各自由一条车道负责，交回里的读数分别标 `prelim`。
- 判据只要求"先给可跑的驱动与一条 prelim"，**不要求终值**：冻结前的目标是让这三条从"没有程序"变成"有程序且跑出第一组数"，终值归各自后续。
- 三条都先查同题旧枝（铁律 25）：`benchmarks/rq2/` 与 `test/tools/` 下已有的基准与驱动先复用，能换底复用就复用。

## 23:18 H2 「无注入点」分类交回（`D-1202-274`）

- 枝 `lane/h2-no-point-classify`，头 `d8049faea6`，4 笔；**叠在 `lane/claims-h2-fault-shapes@5c321973ad` 上**（h2 未落 integration，故 `rebase --onto` 会 `modify/delete` 死，标"叠枝、等 h2 落地"）。
- 结论：两档 `absent` 的 3/4 格全是第 13 形状，且全属 **`absent_unseen`（位置在、装置够不到）**，不是"程序里没有注入点"。
  - 位置：`choose` 的 then 臂里调用 `announce(1)`（`N0B` 在 `N09` BRCH 下、`N08` JOIN 的臂带 `SYNC`），由 `std::gir std::nop` 读出；
  - 装置：驱动只有"规则"一种装置，规则左边不能是普通调用（引擎原话 `the left side has a term that is not an operator, a constant or a parameter`），规则没编译进去、`[clean]` 与 `[after]` 相同；
  - 因此 `absent_no_point=0`、`absent_unseen=3/4`，`no_point` 仍 0，五个数一个不变；要真注入需另建"能把写搬过 region 的 `test::` 遍"（另一张卡）。
- 读数（两档复读，数与原页逐字相同）：`40: cells=40 injected=37 refused=31 found=6 missed=0 no_point=0 absent=3`、`60: cells=60 injected=56 refused=48 found=8 missed=0 no_point=0 absent=4`；`[SUMMARY] total 3 / pass 3`、`[TREE] clean`；最终头上再跑、40 档全文与前一 tip 字节相同（sha256 前 20 位 `8BCDBFBAD4133C55805D`）。
- 改在哪：`test/tools/faultshapes/inject.py` 的 `judge_absent` 加分类 + 探针 `effectful_call_in_arm`，表与 `--csv` 加 `absent_no_point`/`absent_unseen` 两列；计划断言、期望值、判据未动。
- 待办：h2 落 integration 后换底、重跑、跑 `-AsMerge`，才排车；页 173 行增量由协调者落文档（车道枝不交读数页）。
- 过程：`-FetchFile ... -FromThisRun` 在宿主满载时 `exit 2`（"the host has no run directory …"），加 `-QueueOnTreeLock` 后成功——记给 `tools` 事项。

## 2026-12-04 07:16 协调者：定版前只做只读核对，重开后继续

- 状态：开发一天无新提交（已 1d3h），工作树 `D:\Temp\h4drv` 归该车道。
- 处置：**定版前不推进实现**；若定版页/清单需要“claims 在哪消费”的一句，按只读核对的结论写，不改代码。
- 依据：插件 `item-overrun` 提醒。

  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：账目更正与搁置（协调者）

- 2026-12-04 21:30（协调者） 分支清单按实际存在的枝重写：保留 **0** 条，移除 **4** 条已删/已被取代的枝（lane/claims-h1-hotspot、lane/claims-h2-fault-shapes、lane/claims-h4-n3-driver、lane/h2-no-point-classify）。移除不是「这件活做完了」，只是那份清单不再指向不存在的枝。
- 2026-12-04 21:30（协调者） 阶段改为**搁置**：本周期（截稿与合并队列）没有车道留给本事项；恢复时从上面保留的枝里挑一条换底，或按 internal/backlog.md 的编号重开，先在本 history 写清「从哪条接着做」。搁置不等于取消。
