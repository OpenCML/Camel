# opt-variant-slot-type

## 2026-12-03 立项

来源：决策者 `D-1202-668` ②。缺陷是从当晚论文读数里冒出来的：训练链的 `opt::cse` 前后梯度读数时，`std::macro std::opt std::fvm` 直接 abort。

现场（读数车道原样转述，未改程序）：

- 最小复现：`camel.exe internal/reports/cc-prelim/train-chain/grad_cse.cml std::macro std::opt std::fvm`
- exit `-1073740791`（`0xC0000409`），stderr 首行：
  `[variant] the reference trace cannot use the type of a Variant: the type it was traced with has code 1610612746, which is not an enum's`
  末行：`the type reads as: <w: f32[2]> (x: f32[2]) => (f32, f32[2]) pure`
- 关键对照：`opt::cse`（Camel 版）与 `std::cxx::cse`（C++ 版）**单独都正常**、梯度逐位相同；只有 `std::opt` 流水线崩。

只读定位（读数车道读码所得，未改）：

- `1610612746 = 0x6000000A = TypeCode::Function`；崩溃点 `src/kernel/core/rtdata/variant.cpp:165-176` 的 `Variant::updateRefs(relocate, type)`——**收到的槽类型是函数类型，手里是带 tag 的 Variant**。检查本身是对的。
- 该检查在引用追踪路径上（GC 走 `gen.cpp` 的 `updateRefs(relocate, entry.type)`）。
- 同类缺陷已有裁定：`internal/questions/reviews/2026-11-29-when-does-a-family-variants-payload-type-follow-the-substitution.cn.md`（同一条 `1610612746`），处置是“建家族 enum 时，变体的载荷类型走同一次替换”；该替换至今未落在 `src/stdlib/std/cxx/opt/defun/defunctionalize.cpp:1457-1469`。
- **但本条与那一例不同形**：本条 `tag=0 fields=0`（Unit 变体、无载荷，坏在**槽自己的类型**）；那例 `fields=2`（坏在**载荷**）。两处可能同因不同位，二分正是去分清这个。

## 工作树与起点

- 工作树 `D:\Projects\Camel-wt\fix-opt-variant`，分支 `lane/opt-variant-slot-type`（原名 `lane/var-param-alias-opt-trace`，立项时改名——`var-param-alias` 是 2026-12-02 收的另一件事，不并）。
- 构建解禁于 2026-12-03 17:40 前后（integration `573a019efc` 补了 `build_started_ns`）。

## 二分表（构建成功后一步一行）

| 步 | 命令 | 期望 |
|---|---|---|
| A | `std::macro std::fvm` | 不崩（基线） |
| B | 各单段 + `std::fvm`：`opt::cse`/`std::cxx::cse`/`std::cxx::fold`/`std::cxx::dce`/`std::cxx::algebra`/`std::cxx::inline`/`std::cxx::devirtualize`/`std::cxx::specialize` | 已知都不崩 |
| C | `std::macro std::opt std::fvm` | 崩 |
| D | 按轮次五段顺序加（内联引擎 → fold → cse → algebra → dce），一轮一轮加到崩 | 定位到段 |
| E | `std::cxx::order` 单独/配合一段 | 收口 |

判据：崩 = exit `-1073740791` 且 stderr 首行含 `[variant]`；不崩 = exit 0 且 `CAMEL_CSE value=0.1875 …` 那行在。
  - 2026-12-04 13:45（协调者） **定版日：本项今晚不排车**。今天 17:00 定版（D-1204-139：16:40 填定版页、16:45 冻结读数、16:50 发布 develop、17:00 定版），车道全部让给定版读数与定版前必须落的车（Tiles 枝、编辑块 A 组、批处理 B1/B3、两处 jvp/macro 缺陷修复、表 3/4 对端移植）。**本项最后一次记录即下次接手的起点**；定版后按该条继续，超期原因不改判（不缩短、不合并）。

## 2026-12-04 夜：账目更正与搁置（协调者）

- 2026-12-04 21:30（协调者） 分支清单按实际存在的枝重写：保留 **0** 条，移除 **1** 条已删/已被取代的枝（lane/opt-variant-slot-type）。移除不是「这件活做完了」，只是那份清单不再指向不存在的枝。
- 2026-12-04 21:30（协调者） 阶段改为**搁置**：本周期（截稿与合并队列）没有车道留给本事项；恢复时从上面保留的枝里挑一条换底，或按 internal/backlog.md 的编号重开，先在本 history 写清「从哪条接着做」。搁置不等于取消。
