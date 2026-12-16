# 规则引擎

## 2026-12-16T17:02+08:00 协调者：阶段

立项，当前阶段：讨论。

## 2026-12-16T17:10+08:00 协调者：安排

- **`D-1216-38`**：规则引擎（第 2 周排期「规则引擎的必需部分」）现在开，依据 `internal/work/graph-editing-design/designs/final.cn.md` 第 8.2、8.3 节（第 1 步索引与工作表已落）；两条车道，**都先零构建交施工清单给决策者审再动手**：
  - **甲（引擎主线，按顺序）**：第 2 步语句块模式（原则 9.11 连续段与锚点、写接出口 GATE，复用 `draft_inline` 接线）→ 第 3 步右边实例化、调用与函数形参、挑选参数/`matches`/`at:`/`apply<r>(n)`（8.2 第 3、4、6 项；第 6 项里“同一处几条规则的挑选”那半边不做，牵连 2.12 重设计）→ 第 4 步区域模式与体变量；验收照 8.3（`opt.cml` 的 `fold`、`inline` 改写成规则加挑选参数、`cse` 改 `saturate->extract`，与 `std::cxx` 版比规范形与耗时）。**已开**：`lane-fmt`，树 `rule-engine-a`，枝 `lane/rule-engine-a-engine` @ `3e98e15e64`，task-48。
  - **乙（另起一线）**：第 5 步程序级事实（函数值可能是谁、调用图、调用处常量，同一不动点、按调用结构失效、上线前差分检查）。**已开**：`lane-rule-engine-b`，树 `rule-engine-b`，枝 `lane/rule-engine-b-facts` @ `3e98e15e64`，task-49。
  - 第 6 步 represent 宿主在甲第 3 步之后开；第 7–9 步先不开，等决策者设计改完交负责人。

## 2026-12-16T17:50+08:00 协调者：乙清单裁 A、进事实存储；甲清单待审

- **`D-1216-40`（乙 第 5 步）**：① 取 A（同一不动点一般值事实跨调用传播；形参=各调用处实参并、出口=出口值事实；range/shape/constant/targets 都做）；② 事实进**内核事实存储**：给 `Dependence` 加“依赖调用结构/摘要版本”一档，程序级事实登记为事实种类、走同一套失效与读取，不在 `Context` 旁另挂；若牵动面大先报改动清单、不许另起一套；③ 去虚化消费遍另线；④ 小口照车道建议。**乙 task-59**（树 `rule-engine-b`，枝 `lane/rule-engine-b-facts`；先交改动清单，覆盖 facts 存储/`Dependence` 新种类/值事实传播与注册/金样/撞面；已 rebase 到 `e27c8db28d`）。
- **甲（task-48）清单**已交（`D:\Temp\rule-engine-a\step2-4-construction-list.md`）：第 2 步无待定；第 3/4 步待定 5+2 个（static (a)、`Match<rules>` 值依赖类型、fold 预算/锚点/with 实参、§9-4 标签库/§9-7/§9-8）。**待决策者裁**。乙改成进事实存储后，甲的接口（快照 begin/end、matcher h、`checkAddedCallSites`、条件注册）要按新放置重对，乙改动清单里一并给。
- **甲任务卡**：task-48 已 complete；甲车道等裁，不自行开工。
