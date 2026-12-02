# 机器码里的数组操作走运行时调用（JIT 的能力缺口）

**问题页，待决策者定排期。** 只读核查；行号在当尖 `bf69897e53` 上用 `git grep` 核过。

## 一、一句话结论

JIT 的"内联算子白名单"里**一个数组操作都没有**：白名单只有 4 类 × 6 个算术与 4 类 × 5 个比较（`compile.cpp:99`、`:100-129` 的 `byUri`）。任何数组操作（索引、长度、切片、追加、拼接、求和、排序……）都落到 `compile.cpp:572-587` 的未命中分支、编成 `OPER`，机器码里唯一的出口是 `call trampolineOper`：

```
x64_encoder.h:2127（Windows x64）/ :2149（SysV x64）  call trampolineOper(slots, ctx, pc)
`src/stdlib/std/fvm/jit/runtime/trampoline.cpp`:454  slot_t trampolineOper(slot_t*, void*, size_t)
`:464`    ret = vm->invokeNativeOperator(bc, *frame, pc);
`:657`    result = vm->invokeNativeOperator(bc, *frame, pc);
native_call.cpp:13  FastVMSchedPass::invokeNativeOperator(...)
```

⇒ **机器码里没有一个字节在直接动数组。** JIT 侧对"数组"唯一的认识是 `src/stdlib/std/fvm/jit/runtime/trampoline.cpp:539-543`：传参时取一个数组元素进 C 调用，不是数组操作的内联。

## 二、数组操作在哪里、各走哪条路

| 操作 | 实现位置 |
|---|---|
| `sort` / `argsort`（拷贝版与 in_place 版） | `array.cpp:196-199`（宏）、`:279-295`（登记表） |
| `shape` / `numel` / `dim` / `elements` / `to_bytes` | `array.cpp:317-321` |
| `sum` / `min` / `max`（按类型） | `array.cpp:353-364` |
| `sum_axis` / `mean_axis` / `min_axis` / `max_axis` / `argmax_axis` / `argmin_axis` | `array_axis.cpp`（`array.cpp:384-389` 登记） |
| 归约族 | `array_reduce.cpp` |
| `len` | `globals.cpp:2103`；集合上的同名组 `collection.cpp:212` |
| `slice` / `concat` / `append` | `globals.cpp:2191` / `:2248` / `:2250`；另有 `builtin.cpp:931` |
| 元素写与拷贝 | `set_value.cpp` / `copy.cpp` / `mem.cpp` |

**每次调用都要付的公共成本**（`native_call.cpp:14-27`、`:28-40`）：构造两份 `FrameArgsView`、`setResultType`、`setAttrs`、`setCallOperator`、过 `FunctionInvoker`；`callsGraphs` 时还要 `requireNestedCallRoom`、`framePool_.acquire`、`higherOrderCallSite`、`populateMarkedCallFrame`。

## 三、`SYS` 不是一个字节码

当尖 `git grep -n 'SYS' -- src/stdlib/std/fvm` **0 命中**。⇒ 性能读数里的 `SYS 3.86 s` 是**这条 C++ 算子路径的合计**，机器码里没有可替换的"系统调用槽位"。这一点决定了"内联"不是替换某条指令，而是**为这些算子在机器码里另写一条快路**。

## 四、改成内联要动什么

| 操作 | 需要的机器码 | 需要的运行时类型信息 | 是否碰锁/线程实例 |
|---|---|---|---|
| `len` | 读槽位 → 判标签 → 加载数组头长度字段 → 写结果槽；未命中跳回 trampoline | 槽位静态类型（`frame.typeAt<type::Type>`）、`Array` 头布局与长度字段偏移 | 否（纯读、无分配） |
| 索引读 `a[i]` | 同 `len` + 越界检查（失败走既有"越界"路径）+ 按元素类型加载（i/l/f/d 分支） | 同上 + 元素类型（加载宽度、是否装箱）、负索引约定（`trampoline.h:60`） | 否 |
| 索引写 / 元素写 | 同上 + **写屏障** | 数组是否在 GC 堆、代际/写屏障判据 | **是**（写屏障可能同步） |
| `slice` / `append` / `concat` | 要**分配**：调用分配器 + 拷元素；机器码里只宜内联"小固定长度"快路 | 目标元素类型与长度、分配器快路径契约 | **是**（分配器/GC、FastVM 实例状态） |
| `sum` / `min` / `max` 族 | 循环展开的向量化归约（每类型一份） | 元素类型 + 长度；浮点重排口径（`safe_fp`） | 否，但代码体量大 |
| `sort` / `argsort` | **不值得内联**（O(n log n) 的体，单次开销在 µs 以上、次数少一个量级） | — | — |

凡是内联后仍需进运行时的路径（分配、写屏障、越界），照样落到 `FastVMSchedPass::ensureJitCodeFor`（`fastvm.cpp:1776`、声明 `fastvm.h:597`）与模块侧 `module.cpp:142` 上 —— **那 30 行（按线程取 JIT 的 FastVM 实例、`ensureJitCodeFor` 的进程级锁）是另一件事，内联只减少走这条路的次数。**

## 五、最值得先内联的一条

**索引读 `a[i]` 与 `len`。** 理由按"调用次数 × 单次代价"，不靠猜：次数由叶子体量决定（负责人的形状里 1 万个叶子、8e6 个值 ⇒ 索引读千万级），单次代价是完整的 trampoline → `invokeNativeOperator` → `FrameArgsView` 构造（数百 ns 级），内联后只剩"判标签 + 越界检查 + 加载"十几条指令。`slice`/`append`/`concat` 要分配、碰分配器与写屏障；`sum` 族体量大；`sort` 次数少一个量级 ⇒ 都不先做。
## 答复（决策者 `D-1201-102 ⑤`，原文）

> JIT 数组操作问题页，答案请原文附在页末：先内联索引读 `a[i]` 与 `len`，再索引写 `a[i]=v`，`sort` 不内联；它不是回退也不是 CC 要的项，排在冻结前队列之后——有车道空出来就开工，否则冻结后，我会报负责人。

**落地口径**：① 顺序 = 索引读（`a[i]`）与 `len` → 索引写（`a[i]=v`）→ `sort` **不做**；② 定位 = 不是性能回退、也不是 CC 的必需项，**排在冻结前队列之后**；③ 排期 = 有车道空出来就开工，否则**冻结后**，由决策者报负责人。
