# 流结束时再交出一点：终值与 followed_by

## 2026-12-16T16:45+08:00 协调者：阶段

立项，当前阶段：讨论。

## 2026-12-16T17:00+08:00 协调者：安排

- **负责人 12-16 定 Q11（流结束时再交出一点）**（`D-1216-33`）：设计已写进 `docs/design/release/reference/streams.cn.md` 第 3 节第 7 条与第 7 节、`internal/work/release-0-3-0/streams-core-spec.cn.md` Q11（`fsh-dev e998bb287d`，随下一批进尖）：① 流读到尽头时交出一个终值（交出流的 `loop` = 最终状态；`each`/数组转来的流/字面量 = 空；来源流由库规定；故障结束处 = 故障；终值属于一次消费，读它不另起消费）；② 新核心算子 `followed_by<f>`（先交元素、结束时把终值交给 `f`、再交 `f` 返回的元素；图上落成 `JOIN`，后一段对前一段的结束有数据依赖，不是新节点种类）；③ `chunks`/`segments` 改满块逐轮交出 + `followed_by` 补最后不满的一段。
- **本事项**：先**零构建交施工清单**（终值在 LOOP 上怎么出、JOIN 怎么接、执行器四后端各改哪、用例：chunks 7 元素切 3 得 [1,2,3][4,5,6][7]、segments 末段、空流、故障结束、无限流不受影响），**决策者审过再开工**；第一步只做 **loop 局部可见**的终值（终值类型写进流类型待定）；与 `loop-stream-delivery`（1412）都改流的交付，**排它的批 1–3 之后或先对好重叠**。

## 2026-12-16T17:25+08:00 协调者：施工清单与待裁四问

- `lane-streams` 交回零构建施工清单（task-41；只读、0 提交；全文 `D:\Temp\stream-ending-value\construction-list.md`）。结论：按原范围现在起不了工——`followed_by` 图上是 JOIN，JOIN 未落（Q9，第 3 周）；Q11 chunks 写法与现行 loop 交付规则（带状态 loop 元素=状态、不能摊开）不成立；`join.cn.md:69` 与 Q11 的段间依赖冲突。
- **待决策者拍**：A JOIN 等或并（建议 A1 等 JOIN ① 落尖）；B 段依赖形状（建议 B1：JOIN 段记录加“前段结束值→后段输入”可选边，带边段不得提前）；C chunks 选项（C1 带状态 loop 摊开语境交每轮值≠状态 / C2 each 带空间终值 / C3 内核已否 / C4 向作者要纯 Camel 写法；裁前 chunks/segments 不动；建议先 C4/C1）；D 结束到达落点与边界（建议 D1 记 JOIN 段记录；第一步只放行 loop 局部终值、跨函数/空终值→诊断、f 只收序列、终值=整个状态）。
- 终值语义落点（供裁决）：终值 = 交出流的 loop 的最终状态（`ExecLoop::stateSlot`）；`StreamActivity::endedWith` 读在 pull 到空之后、活动关闭之前（`loop_frame.h:1027-1035` 前）；nvm/fvm/prl 三后端 activity 各读；jit 不编流图；无新节点、不写进 Stream/recipe；两个消费者各驱动一遍、各拿各的终值；故障结束=故障、无终值。
- 次序：1412 批 1–3 落尖、JOIN ① 落尖、决策者拍 B/C/D 后从当时尖重开；首批 = 共享 `endedWith` + 三后端 + `followed_by` 接线 + 独立用例（chunks 期望改动若 C 未决则推迟）；点名 `compile/stream`、`modules/stream_library`、`compile/loop_value_states`、`compile/diag_streams`；≤1 Release，不整树。
- 项留 `设计`；`lane/stream-ending-value-followed-by` 0 提交枝已删、树 `base-1438` 已释放。

## 2026-12-16T17:45+08:00 协调者：决策者裁定（`D-1216-39`）与设计更新

- **`D-1216-39` 四件裁**（设计已改：`fsh-dev` `673fab6310` 的 `docs/design/release/reference/streams.cn.md` 第 3 节第 7 条与第 7 节、`internal/work/release-0-3-0/streams-core-spec.cn.md` Q11；已并入 integration）：
  - **A**：取 A1——等 JOIN ① 落尖再开，不把 JOIN 并进本事项。JOIN ① 在排期第 3 周（`摊开与 JOIN` ①：`...` 解析与类型、区域出口摊开标记、JOIN 节点、拉取时的子活动与最后一段替换）。
  - **B/D**：结束是一次值的到达，**必须在图上**——JOIN 对前一段的那次消费**多一个输出端口**交出终值，后一段的输入由一条**普通数据边**接到这个端口；带这条边的段**不提前跑**；不是新节点种类；`join.cn.md:69` 那句补“有这条边的段除外”。（不走“段记录”。）
  - **C**：取 C2 的原则版——`each` 没有自己的状态，交出它迭代空间的终值（几条序列作空间时是终值的元组），所以逐元素映射、筛选保留终值；`chunks` 写成“带状态 loop 逐轮交出状态 → each 取满块（终值带过来）→ followed_by 补最后一段”；**不改 loop 的交付规则**（C1 不取）。
  - **第一步范围**：只放行同函数里看得见的终值，跨函数先诊断。
- 施工清单（task-41；`D:\Temp\stream-ending-value\construction-list.md`）据此更新：终值 = loop 最终状态（`ExecLoop::stateSlot`）；`StreamActivity::endedWith` 读在 pull 到空后、活动关闭前；nvm/fvm/prl 三后端 activity 读，jit 不编流图；`followed_by` 起点从 JOIN ① 的“多输出端口 + 数据边”接；`chunks`/`segments` 按 C2 形状（`chunks` 库现在 `stream.cml` 的 `(T[],T[])` 状态 loop 写法要改）。**待**：1412 批 1–3 落尖、JOIN ① 落尖；之后从当时尖重开（task-57 已备、待派）。
- 另：S9 的测试程序落点由决策者改定——**不建 `test/cases/perf/load/`**，按 cases-layout 放对应特性目录（如 `test/cases/modules/load/`）；S9 机器仍为安静工作站、Linux 无安静测量机写“缺”。
## 2026-12-16T21:35+08:00 协调者：D-1216-54 三口径；task-91 完成，等 JOIN ①

- `D-1216-54`（taken）三口径写进 task-91 清单：① 结束值不是被诊断的附带——它是 stream 类型的一部分，空结束值即 `()`，`followed_by<f>` 的 `f` 收到 `()`，类型不匹配是普通类型错；② 每个 tuple-space 计数分量的结束值同规（count/array/literal 源以 `()` 结束；tuple 保持原分量数、该槽为 `()`；不删分量、不特殊化）；③ `followed_by` 不是 native with 函数，按 `streams-core-spec.cn.md` Q11 是核心算子、在 GIR 里降为 JOIN：JOIN 为上一段结束值开一个输出口、下一段经普通数据边读它；`f` 是普通函数值参数，无需 with 先例。
- task-91 结论：产品批现在不开（JOIN 未落：`stored_kinds.h` 无 Join、GCT `types.h` 无 JOIN；`chunks`/`segments` 归 task-52；`followed_by` 在 prelude 归 task-52/fold；终值碰 `loop_frame.h`/`taskflow.cpp` 归 task-64 S3a）；第一步“同函数可见终值”并入 (iii)，II1 并入 (iii)；task-57 不拆、1 Release；`join.cn.md:69` 的“带边段除外”句子在 `ffda` 已有（S3a 清单记录陈旧）。清单 `D:\Temp\stream-ending-value\task-91-construction-list.md` 已按 D-1216-54 更新；等 fold 落尖后开 task-52。

- 2026-12-16 21:45（协调者）**task-91 施工清单裁定（0 构建）**：依赖 JOIN ①/1412 批 3/fold/task-52/task-64 S3a/C-1216-47 让开文件面；**现在不开产品批**（I1 预备件无点名用例、prl 撞 task-64；I2 无消费者）；等上述落尖后把 (ii) 运行时与 (iii) 首批合成一次 task-57 批（≤1 Release）。task-91 清单已抄 `internal/work/stream-ending-value/task-91-construction-list.md`。本事项因此无在跑车道，等条件。
- 2026-12-17 06:20（协调者）**只读盘点完成（lane-stream-type，零构建零提交，铁律 6）**：终值机制**一层未实现**（`Stream`/`StreamType`/`StreamActivity`/`ExecLoop`/`ExecJoin`/四后端无终值字段/API/口；`followed_by` 在 `src` 零命中）；JOIN ①（task-96）已落但不带终值口、不做 followed_by/带边段不提前；S3a（task-64）已落；1412 批 3 未见落尖记录；`chunks` 旧语义（尾段丢弃，`stream.chunks_shapes`/`stream_library.values` 钉着）、`segments` 无实现；loop 交出的流最终状态在 `roundValueSlot` 没交出/没接线读；`streams/README.cn.md:13`、`docs/language/07_statements.md:131` 的“另一个消费者”旧话与 Q11 相反。**A–I 已报决策者**（阻塞 A 类型写法/B 读最终状态是否第一步/C followed_by 结果终值/D 多分量与无状态 loop/G segments 身份；可默认 E/F/H/I）。拍定后按当前尖重写 task-57 清单再开产品批。
- 2026-12-17 09:18（协调者）**C-1216-132 首读与在修（lane-stream-type，树 `publish`）**：首趟 353/273/22/57（`stream` 库未编）；5 处修：`stream.cml` 段尾裸 `!!` 换回退助手、FVM/JIT 状态读等 `std:op/ending` 的 region opener、`ending` 不纯致写流效果失序（NVM 超时/PRL 内部错）、本地写流保 open 类型（`StreamWritesUnread`/两消费者）、**PRL `openRegionOnTaskflow` 建无 `RunPrograms` 新 pass → `openRegion` 先起 recipe 程序 run**；正在起 1 趟 Release；之后交回、让出 `publish`；**批 82**。
- 2026-12-17 09:40（协调者）**C-1216-132 在修**：5 处修（`stream.cml` `!!` 助手、FVM/JIT 状态读 region opener 顺序、`ending` 不纯/效果序、本地写流保 open 类型、PRL `openRegion` 先起 recipe 程序 run）；09:38–09:42 仍在 `publish` 树迭代（`builder_call.cpp`/`exec_plan.cpp`/`builder_diagnostics.cpp`，读数 `094059_35444_buuh`）；未交回；`rnn_residual.*`/`rnn_residual_one_round.*` 仍红（264 旧红、非计划）；**批 82**。`publish` 树仍被它占（49 脏文件，基 `78fd0adf36`），交回后让出；`publish-2` 供 266。
- 2026-12-17 09:58–10:07（协调者）**132 仍在 `publish` 树迭代**（5 处修，未交回）；批 82。
- 2026-12-18 03:20–03:45（协调者）清理：`lane/stream-ending-value-first` 已合入 integration（合并 `ca6bc366ac Merge lane/stream-ending-value-first into integration`，在 develop 历史内），本地枝此前已删、无存档标签可核；`branches` 清空，内容在 `develop`。
