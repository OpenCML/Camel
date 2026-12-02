# `merge_sort` 的加速比掉了，但不是调度器退化：那个基准程序被重写过

**这一页挡一次误读。**10-14 的 `merge_sort` 是 **2.07×**（cpu/wall 2.31），今天是 **1.26×**（cpu/wall 1.33）。**这两个数不是同一个程序的两次读数**，所以不能写成"调度器退化 39%"。

## 一、程序被重写（`git diff 42d4603427 4ec44f6d7a -- benchmarks/parallel/cases/merge_sort.cml`）

```
-import { sorted, merge_sorted_arrays } from algo
+import { sort, merge_sorted } from array
-  ... then sorted(arr)                      +  ... then sort(arr)
-  ... return merge_sorted_arrays(lhs, rhs)  +  ... return merge_sorted(lhs, rhs)
-  let arr = range(0, 8000000)->shuffle       +  let arr = (0 .. 8000000)->shuffle<next_key()>
```

- 叶子排序从**模块算子** `algo::sorted`（重叶子、可并行）换成 **C++ `array::sort`**（串行，无 fork 点）；
- 合并从 `merge_sorted_arrays` 换成 `merge_sorted`；
- **`algo` 模块今天已不存在**。

**串行成本本身从 0.699 s 变成 1.3838 s（翻倍）**；并行段没变 ⇒ 加速比掉到 1.26× 是算术必然。

## 二、交叉实验构造不出来（两个方向都有原文报错）

| 组合 | 结果 |
|---|---|
| 今天产物 + 今天 case | `fvm -t 1` 1.3838 / `prl -t 8` 1.0994 ⇒ **1.26×**、cpu/wall 1.35 |
| 今天产物 + 旧 case | **不可跑**：`error[SyntaxDiag::UnexpectedToken]: Unexpected 'module'`（4:1）、`Unexpected ':'`（9:27、18:12） |
| 旧产物 + 旧 case | `fvm -t 1` 0.699 / `prl -t 8` 0.338 ⇒ **2.07×**、cpu/wall 2.31 |
| 旧产物 + 今天 case | **不可跑**：`error[SyntaxDiag::UnexpectedToken]: Unexpected '=>'; expected '{' or 'sync'`（8:28） |

## 三、唯一"同一程序"的对照：`mc_pi`（两版只差语法，无实义改动）

| 树 | `fvm -t 1` | `prl -t 8` | 加速比 | cpu/wall |
|---|---|---|---|---|
| `42d4603427`（10-14 父） | 0.173 | 0.076 | **2.47×** | 2.44 |
| `4ec44f6d7a`（当尖） | 0.1748 | 0.0757 | **2.31×** | 2.01–2.85 |

**⇒ 调度器在"map 元素"这个形状上没有退化。**`monte_carlo` 真尺寸当尖 2.28×/2.93× 同向。

## 四、`offered/taken` 不是用例的固定属性

`shapes.cml` `-t 8` 串行 300 次：`offered` **1685–4289**（均值 1861，**254/300 恰为 1685**）、`taken` **183–463**（254/300 恰为 185）、`inlined` 1500–3915；load 32–38 时读到过 `4289/463`。

⇒ 论文引用写成"**低载典型值 1685/185，满载可升到 3–4 千**"，带机器与负载；不要写成定点。

## 五、10-06 端点不可用

`9d94152c05`（10-06）**不可建**：`camel/parse/antlr/OpenCMLLexer.h: No such file or directory`；且**该版本没有 `benchmarks/parallel/cases/` 目录**。`e63772cd84^`（`42d4603427`）也没有 `monte_carlo.cml`，且没有 `stats`/`diag` 参数与 `build-info.json`（产物里没有 `lib/`，跑之前要把 `out/latest/libs` 加进 `PATH`）。

## 六、因此可以说与不可以说

- **可以说**：默认 `std::prl` 今天仍在加速——`mc_pi` 2.3×、`monte_carlo` 真尺寸 2.28–2.93×；`merge_sort` 只剩 1.26×，原因是**该基准程序的串行段被改大**。
- **不可以说**："10-14 到今天是调度器退化"；也不能拿 2.07× 当今天 `merge_sort` 的参照。

**待定（归决策者）**：`merge_sort` 是否改回"叶子用模块算子"的形态；若保留现状，就把它的上限如实写成 ~1.3×，并用 `merge_sort_pure` 与 `mc_pi` 证明调度器仍能并行。
