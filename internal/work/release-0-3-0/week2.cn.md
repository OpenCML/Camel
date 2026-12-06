# 第二周（12-14 起）

本页收集第二周才开工的实活；第一周页（`week1.cn.md`）里的读数与排法在这里只留索引，不复制数。

## 并行底座：一条执行路径的 P1/P2（`D-1207-46`）

规格在 `internal/work/release-0-3-0/prl-single-path-spec.cn.md`（第 5 节 P1、P2），第一周页有 P0–P8 全表与 6.3 节裁定。第二周开工的两步：

| 步 | 做什么 | 窗口 | 区 / 文件组 | 依赖 |
|---|---|---|---|---|
| P1 | 分叉点进执行计划（`exec_plan.cpp`） | 第 2 周后半 | ②（`std/exec`） | 接在 `C-1202-95` → V3 之后 |
| P2 | 工作窃取池，**只加新文件** | 第 2 周 | ②（`std/exec`） | 与 P1 可并行 |

- 边界不变：**P3 之前不动 `prl` 的执行路径**；P0 的量具（`benchmarks/parallel/prl_timing.py`）是这两步的验收工具。
- 验收：P1 的判据是“执行计划里能读到分叉点、且不改变今天的执行结果”；P2 的判据是“池能取走记号并跑完、与今天的 Taskflow 路径结果逐字相同”。

## 规则引擎地基：pass 默认值不再经过一次调用（`D-1207-47`）

- **现状（合并不挡）**：`with <… rules: Rule[] = []>` 的默认值在 `pass_spec_reader.cpp:590-598` 被读成“要调用的那个函数”（`param.defaultValue = qualified + "()"`），`pass.cpp:876` 的 `bindRuleSetValues` 用 `libraryFunction`/`graphCaller` 调它一次、扎根、`args.setRuleSet(...)`；`no_rules()`（`rules.cml:402-411`）就是这条路上被调的那一步。**这是 `Rule[]` 形参独有的特殊路**：其余 `with` 形参的默认值都是声明里的编译期常量、直接读值。
- **要做的一笔**：`pass_spec_reader` **直接读声明里的那个常量**，删掉 `qualified + "()"` 这条取值路与 `no_rules()`，`bindRuleSetValues` 只处理**调用处显式给的**规则集。
- **不是**“内核另造空数组”，是去掉一条特殊路；用户在 `opt.cml` 里照旧写 `rules: Rule[] = []`（`D-1207-19`）。
- 验收：`[]` 与省略默认值两条读数逐字相同；`[negate]`/`optimizer_rules()` 作默认值仍拒且消息不变；`[int_distribute]` 标准集与额外规则都生效；`camel_optimize` 那批全绿；并加一条“默认值不经过任何调用”的读数。
