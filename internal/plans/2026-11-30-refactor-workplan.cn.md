# 重构施工表（决策者接手，2026-11-29 起）

负责人 2026-11-29："重构瘦身的重点在于重构而不在于瘦身，底层基础设施不能长期处于不健康的状态，不然会影响上层特性的开发。"重构由决策者的子代理在本机容器里做，枝名 `dm/refactor-*`，经合并位与 CC 枝同队、CC 关键在前；标准是抽象是否合适，行数只当信号（`node scripts/code-size.mjs`）。现状读数见 `internal/reports/2026-11-30-refactor-audit.cn.md`。

## 排序的依据

按"这处不健康现在拖了多少上层开发"排，证据是这几天撞到的：`each`/`find`/`race` 要在每个后端各写停止规则；`prl` 漏过顺序边；冲突判定要分别读建图侧与提交侧两种表示；`std::opt` 在 `var` 数组程序上丢了冲突访问的先后（`PassEffectOrder`）。

## 截稿前（到 12-03 20:00），只做不碰 CC 车道文件的

| 步 | 内容 | 验收 |
|---|---|---|
| R1 | 守护脚本修好并接进门：`check-effect-facts` 按现行接口改写（现在直接退出 2）；`check-operator-uri-literals` 去掉 `#include` 噪声后的真实计数进门；加层间引用检查，先只报告 | 三个脚本在合并工具或发版门里跑，读数写进门的输出 |
| R2 | 切掉内核向上的环：`kernel/execute` 对 parse 的三处（`entry_args`、`pass_spec`）、对 `camel/execute/*` 的三处（`context.cpp`、`rules.cpp`、`camel_pass.cpp`）移到上层或改走内核接口 | 层间引用检查报内核向上为 0 |
| R3 | 测试遍移出 `src`（13.6k 行，已是独立的 `.cmo`）：搬到测试目录，构建照样产出 | `code-size` 里"src 里的测试遍"为 0；搬前搬后整层逐名相同 |

## 截稿后，按序

| 步 | 路线 | 内容 |
|---|---|---|
| R4 | 一、执行语义 | 区域与循环的执行关系收成一份：停止规则进 `ExecLoop`（汇合方式补上 `first`/`fastest`），`cpp` 代码生成与 ONNX 导出也走 `loop_driver`/`loop_frame`；删掉 `mark_map_arr` 一族内核（93 处、15 个文件）；尾调用判定三份合一；两个分派循环的去留读数后定 |
| R4b | 五、两套实现 | 求导以库为准：`vjp.cml` 补上 `with_grad`，补齐循环（轮数由数据决定的循环）、二阶导数、`has_aux` 的缺口，用 `autodiff` 引擎的求导用例全部迁到库（现在 329 个走引擎、146 个走库），`with_grad` 默认走库；C++ 引擎留作对照（负责人 11-26），差分测试比对两条路。程序变换设计第 6 节第 5 步的收尾；覆盖读数见 `internal/reports/2026-11-30-library-autodiff-coverage.cn.md` |
| R5 | 二、事实 | 建图器（`builder_resources.cpp`）与运行时（`runtime/resources.cpp`）合成一个资源与顺序分析，两侧只是表示不同；这是 `PassEffectOrder` 一类缺陷的结构性出路 |
| R6 | 二、事实 | 事实存储合一（`runtime::fact::FactStore` 并入 `camel::facts`，含交接来的 task-229/238 四样 kind 迁移）；`GCUseIndex`、`ExecPlan`、资源足迹缓存并成事实 |
| R7 | 三、算子 | 算子签名只写一份（`prelude.cml` 与 `globals.cpp` 二选一，由声明生成另一侧）；`.cml` 的 `panic` 与 C++ 故障表对齐并进门；剩下 8 处按 URI 的特例改按算子 id（含交接来的 task-33） |
| R8 | 前端 | `gir::Builder` 按职责拆分（名字解析、类型、重载与泛型、展开、效应、诊断），诊断各归一层 |
| R9 | 模块 | 每个模块编成自己的图（模块缓存与"库的编译只付一次"的前提，见 `2026-11-30-module-cache.cn.md`） |
| R9b | 工具 | 源码根只有一份：`check-pass-declarations`、`check-std-includes`、`check-env-switches`、`diagnostics-catalog`、`code-size`、层检查等至少 8 个脚本各写死一份 `src/...` 扫描根，搬目录时会悄悄少扫（`check-std-includes` 少扫 111 个文件仍报绿）；合成一份根列表，各脚本读它 |
| R10 | 收尾 | 3a 残留六格、task-196/197、task-225（调试器帧栈只存视图）、task-23（内联体挪出类定义，按热路径表） |

每步一枝或几笔小枝，做完就合；每步交回带验收读数与 `code-size` 的净变化。
