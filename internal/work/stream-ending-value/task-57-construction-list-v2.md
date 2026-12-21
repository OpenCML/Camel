# task-57 / stream-ending-value：D-1217-11 后的施工清单（重写，取代 task-91 那份）

基线：`origin/integration = 53e2c767a7e5`（2026-12-17 06:32，L75+文档批 #4；**JOIN ①（task-96）已落、1412 批 3 `b7985535b9` 已落、S3a `0cac7da4b7` 已落**；S3b、S4 未落）。本清单为规划底本，开工车道在同文件面的前置事项落地后按读数调整并交回。

## 0. 决策者裁定（D-1217-11 三）

- **A 类型写法**：第一步**不加表面语法**；终值类型在 `StreamType` 内部、同函数内推断。显式写 `T..` 的边界**不擦成 `()`**；第一步里经显式 `T..` 标注（含跨函数返回）后再读终值是**编译错误**，诊断说明“终值类型过不了这个标注、跨函数在后一步”。
- **B 循环后读状态名**：纳入第一步——**循环之后读状态名就是读终值、把流读到尽头**（`docs/design/release/reference/repetition.cn.md:56`）。它算**一次消费**；另有显式消费者时就是两次消费，按现有单次消费模型**各跑一遍**；流类型带写资源时两次消费给**编译期警告并点出两个消费者**（与“没人读的带写流”警告同一处）。
- **C/D/E/F/H 照默认**：C `followed_by` 的 `f` 可返回数组/字面量/流（流→其终值；数组/字面量→`()`；链传播；`f` 只在 `s` 结束时调用）。D 多分量/无状态 loop：只给真正耗尽的交终值、其余 `()`；无状态 loop 终值 `()`；loop 的来源流终值不并入；`each arrived` 同 `each`；First/Fastest 无终值。E 字面量 JOIN 只 `()`；只有 `followed_by` 的 JOIN 开终值口。F 故障结束：不交终值、`f` 不调、报原位置；`try` 无终值。H 库流先 `()`。
- **G**：`segments<key>` 相邻同键分组为 `(key, array)`，**只补“最后一组也交出”**。
- **I**：`docs/design/release/streams/streams.cn.md:13` 与 `docs/language/07_statements.md:131` 的“另一个消费者”两句与 Q11 相反，**随第一批改掉**；`repetition.cn.md:36,56,83`、`streams.cn.md`、`join.cn.md` 与 task-57 旧句同批校。
- 另裁：`followed_by<f>` 是核心算子、GIR 下沉 JOIN（D-1216-54）；空终值=`()`、不另设诊断、类型不符是普通类型错（D-1216-54）；A2–A4 是执行语义统一后续（另项）。

## 1. 本批范围（首批，1 个 task-57 批、≤1 Release、不整树不整层）

| 项 | 改动面 | 判据 | 点名计划 |
|---|---|---|---|
| T1 类型面 | `StreamType`（`src/kernel/include/camel/core/type/composite/stream.h:47-66`）加**内部终值类型分量**；同函数推断；loop 终值=`stateType`（`builder_control.cpp:5033-5181`），`each` 终值=空间终值（`3532-3549`；计数/数组/字面量分量 `()`、元组保分量数）；显式 `T..` 边界不擦成 `()`，经它标注后读终值→编译错误诊断（含跨函数返回） | 同函数 loop/each 流带正确终值类型；显式 `T..` 后读报诊断原文（“终值类型过不了这个标注”）；跨函数返回后读同报；空终值走普通类型检查、不另设诊断 | `feat/compile/diag_streams`、`feat/compile/prelude_signatures`、`feat/modules/stream_library` |
| T2 运行时 | `StreamActivity::endedWith`（`stream_activity.h:24-40`）；nvm `nodevm.cpp:1493-1522`、fvm `gotovm.cpp:1365-1404`、prl `taskflow.cpp:1352-1390` 读终值；`loop_frame.h:376-420/849-901/1027-1035` 时序（**先取终值再 close**）；`each` 交迭代空间终值（`graph.h:419-430`、`exec_plan.h:177-180`）；JIT 拒编 JOIN/followed_by（`fastvm.cpp:162-168/1815-1827`） | 四后端一致；终值在流读尽时可得且只属一次消费；故障结束不交；`each` 空间终值含元组规则；含 JOIN/followed_by 图 JIT 拒编/交解释器 | `feat/compile/stream`、`feat/modules/stream_library`、`feat/compile/loop_value_states`、`feat/consistency/comprehension` |
| T3 `followed_by<f>` | `prelude.cml`/`stream.cml` 声明；核心算子识别；GIR 下沉 JOIN：**为前段终值开输出端口、下段经普通数据边读**；带边段不提前（`join.cn.md:69` 现行句）；`f` 为普通函数值实参（返回数组/字面量/流按 C；链传播；`f` 只在 `s` 结束时调用）；结果终值按 C | 同函数 `loop`/`each` 接 `followed_by` 正确；空终值 `f` 收 `()`；两段 JOIN 图上可见；段 2 在段 1 结束前不跑；不是第二次消费 | `feat/compile/stream`、`feat/compile/diag_streams`、`feat/modules/stream_library`（join 计划按实际条目） |
| T4 `chunks`/`segments` | `stream.cml:126-141` 改 C2 三步（带状态 loop 逐轮交状态→each 取满块→`followed_by` 补尾段）；新增 `segments<key>`（相邻同键分组 `(key,array)`+末组）；改期望 `stream.chunks_shapes`（3 元素 k=2 → `[[1,2],[3]]`，7 元素 k=3 → `[[1,2,3],[4,5,6],[7]]`）与 `stream_library.values`；新 `segments` 末段/空流/单段用例 | 尾段不丢；空流空；故障结束处按故障；无限流不受影响；旧全满用例不回归 | `feat/compile/stream`、`feat/modules/stream_library`、`feat/consistency/comprehension`（若扩 each 终值） |
| T5 循环后读状态名（B） | `loop` 之后读状态名=读终值并读尽头；消费计数与两次消费各跑一遍；带写资源两消费者→编译期警告点名两消费者（与无人读带写流同一处）；`repetition.cn.md:56` 落实现 | 读状态名一次消费；另有消费者各跑一遍；带写流两消费者有警告原文点名；无写流无警告 | `feat/compile/stream`、`feat/compile/diag_streams`、`feat/compile/loop_value_states`、`feat/consistency/comprehension` |
| T6 文档 | `streams/README.cn.md:13`、`docs/language/07_statements.md:131` 改掉“另一个消费者”两句；`repetition.cn.md:36,56,83`、`streams.cn.md:61,98,108`、`join.cn.md:69`、task-57 旧句 | 文档句与 Q11/本裁定一致；`check-doc-links` 过 | docs 自核 + `feat/compile/diag_streams` |
| T7 生成物 | prelude 增导出时 `stdlib-reference` / `modules/stdlib_registry` / `ast_hashes` 重生成；AST 在**同一构建**重录折进代码提交 | 生成物无未提交 diff；`reports-index`/`doc-links` 过 | 按落点 |

**边界**：跨函数/库流终值声明、`T..` 显式边界真正携带终值、A2–A4、S3b（`First/Fastest` 退场）、C-1216-112（`each arrived` 摊开体）都**不在本批**；S3b 退场时 First/Fastest 无终值。`each arrived` 在 S3b 前沿用现有 `Arrived` 语义（同 each 的终值规则）。
**验收**：上列点名计划四后端（nvm/fvm/jit/prl）对 263 表逐名比 **0 新红/0 新崩**（新红停报）；AST 0 stale；guards 不升；`internal/` 不超 cap；Release ≤1（记协调者账）。
**开工前核**：`StreamType`/`prelude.cml`/`stream.cml` 当前尖是否还有在飞事项（C-1216-47/task-78 流类型带资源等）占同一文件面；若占，停报由协调者排让行。