# 算子的 URI 是谁的身份：0.3.0 的做法

这一页写的是"一个算子的 URI 归谁"这件事定下来之后，代码与测试怎么摆。裁定本身由决策者给，本页只写**执行口径**与**已经拿到的读数**，免得下一个人拿半句裁定去改第二份契约。

## 一、裁定（在效）

- **URI 是实现的身份。** 一个算子叫什么，由**登记它实现的模块**决定；不是调用方起的名字。
- **`std:` 属于核心**：`std:op/…`、`std:struct/…`、`std:mark/…` 这类前缀，只由核心登记。
- **冒号前的前缀必须是登记它的那个模块。** 一个模块不能替另一个模块声明算子，也不能给自己的平名起一个不属于自己的前缀。
- **空协议的 `:op/…` 不保留。** 没有模块前缀的算子 URI 不再是一个合法的身份。
- **平名只在核心有一份，糖是别名。** `std::kernels` 里的平名是核心对算子的唯一命名；标准库里用起来更顺手的写法（糖）指向它，不另立声明。
- **`#impl(f)` 标出实现它的原生内核 `f`**（本模块一条私有的无体声明）；**一个模块 = `.cml` + `.cmo`（原生内核）**。所以"Camel 模块给自己的函数配原生内核并真的跑起来"是**现行规则**，不是遗留。

第二条的直接后果：**一个算子可以有多种调用形**（同一个算子、不同的元数/参数摆法）。今天 `std:op/idx_arr` 有 2 元与 3 元两种形、`std:op/slice_sub` 有 4/5/6 元、`std:struct/concat_arr` 2 元——**这是事实，不是 bug**；迁移时按"同元数重载"在 `std::kernels` 里并列声明，不要把它们拆成不同名字。

## 二、代码怎么摆

- `src/stdlib/std.cml` 里新增 `namespace kernels`：核心算子的平名在这里各出现**一次**（含 `#op('std:struct/copy_arr')` 这类 11 个平名；`panic` 是保守答案——它没有 C++ 对应体）。
- `src/stdlib/rulesets/` 里原先 19 处 `#op('std:…')` 全部搬到核心侧；判据是
  ```
  git grep -n "#op('std:" -- src/stdlib/rulesets   ⇒ 0 命中
  ```
- 规则键表按 **(URI, 元数, 平名)** 登记（`src/kernel/core/forward.cpp`），所以"同元数同名重载不许"这条语言规则在这里是硬约束：**一个算子要多种形，就在平名里并列出几种元数**，不要指望同名同元数重载。

## 三、诊断（现役四条，引用时用原文）

| id | 名字 | 说的是什么 |
|---|---|---|
| `0x181` | `NativeDeclarationForeignOperator` | 一个声明命名了**另一个模块**的算子（本裁定禁掉的那件事） |
| `0x17C` | `NativeDeclarationNotLoaded` | 声明命名了一个**没有任何已加载模块实现**的算子（无体声明只代表"某个已加载 C++ 模块的算子"） |
| `0x1DA` | `ImplKernelForeign` | `#impl` 指到的东西不属于本模块 |
| `0x1DB` | `ImplSignatureMismatch` | `#impl` 指的声明与实现签名不一致 |

## 四、测试集的 62 处怎么分（`test/cases/**`）

| 类 | 处数 | 原状 | 改法 |
|---|---|---|---|
| 甲 | 15 | 调用核心算子，但按旧办法"借一个本地名" | **导入 `std::kernels` 的平名**，调用处保留本地名（`export func at(...) { return index_into(xs, i) }`），图里还是同一个算子节点。13 处可这样改；2 处（`overloads/op_body_overloads`、`native/private_module`）要另判 |
| 乙 | 3 | 重复/重叠声明（`array_sort_redeclaration`、`overlap`、`when_shape_overlap`） | **期望改成 `0x181`**：这正是新规矩的正面用例 |
| 丙 | 29 | `#op('std:…') func add_kernel(...)` + `#impl(add_kernel)`：**借核心算子当自己的内核** | **不整族转乙**。用 `src/stdlib/test_support` 里**本模块私有**的内核算子（`test_support:op/add_l`、`:op/sub_l` 等，C++ 侧一行登记一个），Camel 侧同模块写无体声明 + `#impl` 函数，18 条 `runs=true` 的用例改调它们；另挑 3–4 条代表性改成乙（`0x181`），覆盖普通算子/泛型算子/`when` 臂三种形状 |

丙类为什么不能"改标签保留意图"：**给它换成本模块的 URI 之后，没有任何已加载模块实现这个算子** ⇒ 直接 `0x17C`，或运行期无执行体。`#impl` 不产生执行体，它只把本模块的一个函数指给**本模块登记的**内核。所以"保留意图"的唯一办法就是**给它一个真正属于它自己的原生内核**（第一段那条规则的用法）。

**现尖核对（12-09 夜，`git grep` 在 `origin/integration` 上量的）**：上表与本节按"迁移前"写的口径已部分过期——尖上 `test/cases` 里 `0x181` 字面 **0 处**（乙类改成了 `expect_diagnostic_name = "SemanticDiag::NativeDeclarationForeignOperator"`，`native_declarations.plan.toml:356/372/431/462` 四条），`std::kernels` 导入只有 **3 个文件**，`src/stdlib/test_support` 已删 ⇒ **"62 处按甲/乙/丙分"这一节只能当历史口径读**；要收尾测试面，得先按现尖重写判据。另：测试面里 `:op/…` 旧拼写仍成片存在（核心算符 URI 已改成 `std:op/…`），那是**另一件事**，由拼写迁移收口，不改这里的甲/乙/丙判据。

## 五、判据（迁移完成的样子）

```
· `library: … not compiling` 这一行整行消失（该字段只在 >0 时印）；
· `git grep -n "#op('std:" -- src/stdlib` = 0（核心侧的登记在 std.cml，糖与规则集里不再有 `std:` 声明）；
· 每个有平名的算子在 `std::kernels` 里出现一次，多种调用形按元数并列；
· `test/cases/**` 的 62 处：甲改导入、乙预期 `0x181`、丙用 `test_support` 的私有内核且 `runs=true` 的用例真跑起来；
· `check-operator-uri-literals` 的计数只升不降（新增字面量要登记，不放宽这道闸）。
```

## 六、一处别踩的坑

`std::kernels` 曾经"在 integration 上还不存在"——**别人报"已改完"不等于"已在尖上"**。迁移期间，任何"这块已经好了"的判断都要落到 `git grep` 在**现尖**上的读数，不要看枝上的读数。