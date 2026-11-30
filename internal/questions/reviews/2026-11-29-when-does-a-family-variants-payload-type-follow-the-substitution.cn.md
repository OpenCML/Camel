# 家族变体的载荷类型，为什么还写着替换前的签名

> 问作者：一个家族变体的**载荷类型**（`EnumVariant::fieldTypes`）在反函数化之后仍然写着被替换掉的函数签名，而载荷里的值已经是另一个家族的变体 —— 这是替换表漏了一处（该由反函数化补），还是载荷类型的“签名保持一次”是有意的？
>
> 状态：已答（答复原文见末节；本页已归档到 `internal/questions/reviews/`）。这条崩溃当时在 `integration` 上是活的（`0e9f1dd120`），但它**只在打印时**死，运行期正常。

## 1. 现象

```
test/cases/opt/defun/stream_pull.cml std::opt std::jgir std::nop
```

```
Camel Invariant Violation:
  Location : ../src/kernel/core/rtdata/variant.cpp(33)
  Function : const EnumType *camel::core::rtdata::(anonymous namespace)::enumTypeOf(const Type *)
  Guarantee: enumType != nullptr
  Reading  : reading a Variant as a tagged value, but the type it carries has type code
             1610612746, which is not an enum type
```

- `0x6000000A` = `Composite|GC_Traced` + id `0x00A` = `TypeCode::Function`：读它的人以为手里是一个**函数类型**。
- `SIGABRT (rc=134)`，`stdout` **0 字节**：DOT 与 JSON 两个打印机都是在**拼文本**、还没写出任何字节时死的；不是 OOM（`maxrss` 59,780 KB），不是超时（1.3 s），与负载无关（同一读数在负载 20 与 50 上相同）。
- `std::opt std::stats std::nvm` 正常，输出仍是 `pull 6`、`stderr` 空 —— **运行期不经过这条路**。

## 2. 最小复现与分割

同一份 case，逐段加遍（每行一次运行，`-Tier fast -Jobs 1`）：

| 流水线 | 结果 |
| --- | --- |
| `std::opt std::nop` | PASS |
| `std::jgir std::nop` | PASS |
| `std::opt std::gir std::nop` | **SIGABRT** |
| `std::opt std::jgir std::nop` | **SIGABRT** |
| `std::opt std::stats std::nop` | PASS（不需要读值的打印机） |
| `std::defunctionalize std::jgir` | PASS |
| `std::defunctionalize std::cxx::fold std::jgir` | PASS |
| `std::defunctionalize std::cxx::cse std::jgir` | PASS |
| `std::defunctionalize std::cxx::dce std::jgir` | PASS |
| `std::cxx::inline std::defunctionalize std::jgir` | PASS |
| `std::defunctionalize std::cxx::inline std::jgir` | PASS |

结论：**单个遍都不复现**，要 `std::opt` 的轮次组合（内联引擎 → fold → cse → algebra → dce，最多 16 轮）。

## 3. 已经排除的说法（每条都有读数）

### 3.1 不是「`Variant` 存错了」

崩的那一刻，值本身是对的：`tag=0`、`fieldCount=1`，就是家族 `FnValue___g_64___1` 的一个成员；运行期跑同一张图输出 `pull 6`。

### 3.2 不是「静态槽的声明类型没人改」（这是第一轮判层，也是补错的地方）

在反函数化的 value rewrite（`src/stdlib/std/cxx/opt/defun/defunctionalize.cpp:1799` 一带）后面补上“把槽的声明类型设成值的类型”（`setStaticSlotTypes`）之后：`std::opt std::jgir` **仍然 SIGABRT**。

原因：那个 rewrite 在处理这条程序时**只走了两条**，且都不在 `main`：

```
[defunprobe] graph=stream::from_array<int> node=3 dataIndex=2 oldType=FnValue___g_62___0 newType=FnValue___g_62___0
[defunprobe] graph=stream::unfold<int, int> node=3 dataIndex=3 oldType=FnValue___g_64___1 newType=FnValue___g_64___1
```

更直接的负读数：把打印点收紧成“声明类型是函数类型才打”，**一条都没打，却照样崩** —— 值的**顶层**声明类型不是函数类型。

### 3.3 不是「复合值的元素类型错了」（第二轮）

同一个收紧法，连“声明类型的文本里含 `=>`”也不命中，说明崩的那个静态值的声明类型里没有函数类型：坏的类型不在顶层，也不在声明树上，而是**在值自己身上**。

## 4. 真正的位置：家族变体的**载荷类型**

打印一条家族变体时，`src/kernel/core/rtdata/print.cpp` 的枚举分支按 `EnumVariant::fieldTypes` 逐字段下推：

```
[enumprobe] enum=FnValue___g_64___1 tag=0 field=0 fields=2 fieldType=(state: int) => (int, int)?
```

- 声明：字段 0 的类型是**流的 step 签名** `(state: int) => (int, int)?`。
- 值：那个字段里装的是一个 `Variant`（另一个家族的成员），所以 `printSlot` 走 `printScalar` → `Variant::print`，拿到的却是函数类型 → `enumTypeOf` 的断言。
- 只有这一处：每次崩溃只打一行 `[enumprobe]`，`tags=0`、`field=0`、`fields=2` 两次运行逐字相同。

调用链（每一跳都可指认）：

1. `print.cpp` 的 `TypeCode::Tuple` 分支 → `pushSlot(stack, variantValue->get(i), variant.fieldTypes[i])`：字段按**声明**的载荷类型下推。
2. `print.cpp` 的 `printScalar` → `reinterpret_cast<const Object *>(data)->print(os, type)`：值是 `Variant`，类型是函数。
3. `variant.cpp:33` `enumTypeOf`：断言。

## 5. 为什么这是替换表的事

家族、家族的 enum 类型、每个成员的 `fieldTypes`，都是反函数化自己建出来的。提交 `c902460326`（“a pulled stream is a call through the step family, and the stream takes its enum's place”）已经把口径写清楚：

> a closure's construction keeps what it captures in the slots its function names, and the family that
> owns the closure carries those slots as the variant's payload, **so a captured value goes in as
> whatever it becomes**

“as whatever it becomes” 就是**替换后的类型**。而替换表（`GraphTypeSubstitution`）里登记的是 `StreamType → 家族 enum`（`defunctionalize.cpp` 里 `equivalents` 那一段，`step` 只用于判断 `memberOf`，从不进表），`step` 签名本身**没有任何条目**。于是：

- 节点、槽、复合类型的**元素**位置都跟着替换走（读数里 `(int, FnValue___g_64___1)?` 就是替换成功的样子）；
- 家族变体的**载荷类型**这一处没有跟着走，留下了替换前的签名。

`GraphRetypeOptions::leaveSignatures`（“一张图是函数：函数值的一个类型对象同时是值和签名”）解释的是**图自己的签名**不该被替换，而不是**变体载荷**可以是旧签名。两者混在一起，正是这一处漏掉的原因。

## 6. 影响面

- 打印：`std::opt` 之后的 `std::gir` / `std::jgir` 直接 abort。任何“跑完优化再画图/导出”的流程都会撞上。
- 运行期：`std::nvm`/`std::fvm` 正常（`pull 6`、`stderr` 空），`std::stats` 也正常。

### 6.1 第二处同形：引用追踪（`relocateStaticValues`）

同一个“载荷不跟替换表”的读法，在 GC 的引用追踪上**也在**，两条 `file:line`：

| 层 | 位置 | 它拿类型的方式 |
| --- | --- | --- |
| 顶 | `src/kernel/runtime/draft.cpp:2777` | `i < staticSlotTypes_.size() ? staticSlotTypes_[i] : nullptr`：静态槽的 trace 只认 `staticSlotTypes_`，**从不看值**；声明不是 GC 类型就整槽跳过（`:2779`） |
| 载荷 | `src/kernel/core/rtdata/variant.cpp:185` | `const Type *fieldType = variant.fieldTypes[i];` 然后 `:193 relocate(ref, fieldType, …)`：**按声明的载荷类型搬**，与 `print.cpp` 枚举分支的 `pushSlot(…, variant.fieldTypes[i])` 是同一句读法 |

- 谁调它：`src/kernel/runtime/writings_driver.cpp:60-66`，`EngineRootScope` 给每个走 `GraphTransaction` 的改写登记一个外部根追踪器，于是**每次改写期间的回收安全点**都会走到 `relocateStaticValues`。
- 分派是按对象的类（`src/kernel/include/camel/core/rtdata/base.h:90` 是虚函数，`src/kernel/core/mm/gen.cpp:1464` 用 `entry.object->updateRefs(relocate, entry.type)`），所以我们的值会进到正确的 `Variant::updateRefs`；坏就坏在进去之后它信的是 `fieldTypes`。
- **它比打印层好一点，也只一点**：`variant.cpp:165-176` 在 `asEnumType(type)` 为空时走 `[[noreturn]] reportUntraceableVariant`（`variant.cpp:44`），打出来的是
  `[variant] the reference trace cannot use the type of a Variant: the type it was traced with has code 1610612746, which is not an enum's`
  —— **1610612746 就是打印层那个 `0x6000000A`**。同一处两答，一个留了话，一个只剩断言。
- 这是代码读数，不是运行读数：追踪只在真发生回收时跑，而这条程序在第一次打印时就死了，走不到回收。所以“第二处同形”是**结构上的同形**，不是又一条崩溃读数。

修法的样板不是它按值搬（它不是）；真正的样板在替换本身：`src/kernel/runtime/retype.cpp:280-309` 把每个静态槽的声明类型过一遍替换再 `setStaticSlotTypes` 写回去（`leaveStaticObjects` 时跳过 GC 槽，`:285-292`，注释说“the rewrite that replaces that node is what reconciles the two”）——**声明跟着替换走、值不动**，这正是反函数化在造家族 enum 时漏掉的那一步。这一处修好，打印与追踪两个读者一起对上。

## 7. 请裁：三选一

**一句话（作者要看的全部）**：反函数化造家族 enum 时漏了 `src/kernel/runtime/retype.cpp:280-309` 那一步 —— **声明要跟着替换走**；补这一处，打印与追踪两个读者一起对上，不需要第二条修法。

1. **按上面那句修**：载荷类型也走一次同一个替换（`types.apply(fieldType)`），并顺手把“变体载荷不得是函数类型”记成一句可判的检查，让同类漏项在提交时（而不是打印时）变成诊断。这一条同时修好两个读者（打印与追踪，见 6.1），也不给第二个读者留一条“它自己会按值读”的退路。
2. **载荷类型是有意保持签名的**：那么打印/导出必须在“载荷是变体”时按值自己的类型读，而不是按载荷声明读 —— 这要改打印层，本车道不做；追踪那一处同样要改，且两处口径会从此分叉。
3. **只把这条崩溃记成已知限制**（运行期正确，打印才死）：不接受，因为“一个类型说法全树唯一”本身就是缺陷；如作者认为可接受，也请一句话。

## 8. 怎么复核这件事（四层说法）

这条活最有用的不是结论，是**把四种说法分别读出来**的方法；下次遇到同类崩溃按这个顺序问，可以少走两轮：

| 层 | 问什么 | 怎么读 | 本次答案 |
| --- | --- | --- | --- |
| 值 | 崩的那一刻手里的值是什么 | 在 `Variant::print`/`equals`/`clone` 三个入口各打一行（`variant.cpp`） | 只有 `print` 命中；值是 `tag=0 fields=1` 的家族成员 |
| 槽 | 静态区的声明类型和值对不对得上 | 在 `nodeStaticSlotType` 处打 `graph`/`staticIdx`/两种类型（`src/stdlib/std/gir/gir_metadata.cpp`） | 顶层的槽都对得上 |
| 复合 | 声明类型树里有没有函数类型 | 同上，条件改成“类型文本含 `=>`” | 一条都没有 |
| 载荷 | 变体的字段声明类型 | `print.cpp` 枚举分支逐字段打 `EnumVariant::fieldTypes` | **`field=0` 是 `(state: int) => (int, int)?`，值却是变体** |

一句话：这次不是“谁读错了”，是**谁没跟上** —— 而“没跟上”的那一处，要一层一层退到底才看得见。

## 答复（决策者，2026-11-29）

漏了替换，按本页第 1 条修。反函数化设计第 4 节第 2 步要求整程序换类型：值、端口、元组与结构体字段、数组元素、签名一起换，"只换一处会不一致"；残差就是变体的环境字段。

改在产出处：建家族 enum 时，变体的载荷类型走同一次替换。不加反函数化专用的"载荷不得是函数类型"检查——反函数化之前普通 enum 本来就可以装函数值；真要查，并进现有的类型一致性检查。验收：`stream_pull.cml` 在 `std::opt std::jgir std::nop` 与 `std::opt std::gir std::nop` 下都退出 0，运行期仍是 `pull 6`。
