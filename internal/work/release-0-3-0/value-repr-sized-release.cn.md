# 值表示 V2：每种值怎样算出自己的尺寸（（丁）按尺寸释放）

## 约定（表头，先写死）

- **释放者传"载荷尺寸"**：`free(void *payload, size_t payloadSize)`，`payload` 指向值对象本身。
- **`total` 只许有一个公式、一份代码**：头文件里一个 `inline size_t totalFor(size_t payloadSize)`，
  `total = alignUp(sizeof(ObjectHeader) + payloadSize, alignof(slot_t))`。
  **alloc 用它、free 用它、走块（`iterateAllocated` / 校验扫描）也用它**——不许 alloc 里写一遍、free 里写一遍。
- 对象头 8 字节只放 `rc/kind/flags/aux`，**块大小不再记在任何前置字节里**；Debug 下头仍是 16 字节（哨兵 8），
  所以 `sizeof(ObjectHeader)` 由配置决定，`totalFor` 是唯一读它的地方。
- `kind` 在头里 ⇒ `free` 之前仍属于这个块，**释放者读 `kind` 是安全的**；只有把 `kind` 放进载荷才有生命周期问题。

## 完整性：枚举逐条对行（`core/type/base.h#TypeCode` 全 22 条 + 4 个今天仍继承 `Object` 的类 + 数据块）

| 枚举条目 | 对应表行 / 去处 |
|---|---|
| `Int32` `Int64` `Float32` `Float64` `Bool` `Void` `BFloat16` `Float16` | **不进分配器**（值在一个 `slot_t` 里） |
| `String` | 行 1 |
| `Array` | 行 3（纯数据元素）、行 4（其余元素） |
| `Tuple` | 行 5 |
| `Struct` | 行 5（非纯数据元素各成一个结构体对象） |
| `Function` | 行 10 |
| `Ref` | 行 11（盒子） |
| `Complex64` `Complex128` | 行 13 |
| `Stream` | 行 16（**新增行**，原表没有） |
| `TypeVar` `TypeFunc` `EnumHole` `Never` `Other` | **不进分配器**（编译期/辅助/无值） |
| `StaticFunction`（`compile/gir/static_function.h`，今天 `public Object`） | **不属本步**：规格说它不再继承 `Object` |
| `StaticProgramFunction`（同上） | **不属本步**：同上 |
| `GCGraph`（`runtime/graph.h`，今天 `public Object`） | **不属本步**：图不是值，进图空间（§1.7） |
| `Program`（`runtime/program.h`，今天 `public Object`） | **不属本步**：同上 |
| `mm::Block`（数据块，不是 `Object`） | **不属本步**：它自己的 8 字节头里带字节数 |
| `BytesObject`（`rtdata/bytes.h`） | 行 2 |
| `Variant`（`rtdata/variant.h`，`enum` 的载荷） | 行 6 |
| `Table`（`rtdata/collection.h`，映射/集合） | 行 12 |
| `ForeignResourceObject`（`rtdata/foreign.h`） | 行 14 |
| 模块自定义值（`JsonValue`、`OptimizerStateObject`、`ModelValue`、`RuleObject`、`ProofObject`、`graph` 的 `Handle`） | 行 15 |
| `T?` / `T!`（`tagged.h`，编码不是独立类型码） | 行 7 / 行 8 |

**对账**：`TypeCode` 22 条全部有去处；此外表里多了 5 行不是 `TypeCode` 的东西（`BytesObject`、`Variant`、`Table`、
`ForeignResourceObject`、模块自定义值）+ 1 行数据块 + 4 行"今天继承 `Object`、本步之后不再是值"的类。
**原表 16 行漏了 `Stream` 一行，这次补上。**

## 表

| # | `kind` | 尺寸从哪来 | 释放点能算出？ | 释放点是谁 / 拿得到字段？ |
|---|---|---|---|---|
| 1 | 字符串 `String` | 载荷 `u32` 字节数 + 是否指向数据块（内联 / 块指针+偏移） | 能 | `release(Object*, size)` 可读载荷；`freeBulk` 见例外 A |
| 2 | `Bytes` | 载荷字节数 + 数据块指针；`≤256` 内联 | 能（定长 + 内联字节数） | 同上 |
| 3 | 数组（纯数据元素） | 元素类型 + 元素个数 + 秩 + 形状与步长；数据 `≤256` 内联 | 能，**要经类型指针取元素大小** | 可读类型指针；例外 B |
| 4 | 数组（其余元素） | 形状部分定长 + 槽存储指针（槽存储自己带容量/个数） | 能（定长头 + 槽存储自算） | 同 3 |
| 5 | 元组、结构体 | 载荷类型指针 → 字段数；槽内联 | 能（字段数 × 槽 + 定长） | 可读；例外 B |
| 6 | `enum`（`Variant`） | 载荷类型指针、标签、字段数、槽 | 能（字段数） | 可读；例外 B |
| 7 | `T?` | 空槽，或有值是 `Tuple(1)` | 能（走元组规则） | 同 5 |
| 8 | `T!` | `Tuple(2){值,空}` 或 `{零,错误}` | 能（走元组规则） | 同 5 |
| 9 | 错误 | 定长结构体（种类名、消息、位置三个字符串） | 能（定长 + 各字符串自算） | 可读 |
| 10 | 函数值 | 目标指针 + 捕获的类型指针 + 捕获内联 | **不一定**：捕获个数/大小是否在类型里可算，要看捕获类型的编码 | **例外 C**：算不出就让这一种值的载荷自带尺寸字段 |
| 11 | `Ref` 盒子 | 内容类型 + 一个槽 ⇒ 定长 | 能（定长） | 可读 |
| 12 | 映射、集合（`Table`） | 根节点指针 + 个数；节点是 B 树节点对象 | 能（节点按 kind 定长；根对象自算） | 可读 |
| 13 | 复数 | 实部、虚部 ⇒ 定长 | 能（`kind` 直接算，不读载荷） | 定长类 |
| 14 | 外部对象（`ForeignResourceObject`） | 描述符 + 负载；描述符定长，负载由描述符定 | 能（描述符给） | **例外 E**：见下 |
| 15 | 模块自定义值 | 由子类的 `Object` 子类定 | **算不出**（基类不知道子类 `sizeof`） | **例外 D**：子类 `release` 传自己的尺寸（虚调用） |
| 16 | 流（`Stream`） | 生产者指针 + 元素类型 + 迭代状态（定长 + 类型） | 能（定长 + 类型） | 可读；例外 B（元素类型经类型指针） |

## 例外

- **A `freeBulk`：改签名带尺寸**（`freeBulk(载荷指针, 尺寸)` 成对传，或传载荷指针 + 尺寸数组）。
  理由：只给"定长类"用会留下一条隐形的类型限制；"改传载荷"要动的事件结构更多。
  **若决策者另有取法，只影响这一处。**
- **B 依赖类型指针可读**（3、5、6、16）：尺寸要经类型算；类型在 `permSpace()` 永不释放，所以值死后仍可读。
- **C 函数值捕获布局**（10）：算不出就让这一种值的载荷自带尺寸字段——正是决策者原话"那是这一种值的事"。
- **D 模块自定义值**（15）：基类算不出子类 `sizeof`，由子类 `release` 传自己的尺寸。
- **E 跨线程释放**（14）：Python 外部对象的尺寸**在分配线程算好、随队列项带过去**；释放线程不读载荷（那时对象可能已被别人看过）。

## 收益分布

- **`kind` 直接算、不读载荷**：`Ref` 盒子、复数、`Variant`、`T?`/`T!`、错误、`Table` 节点、流——**收益最大的一类**。
- **读载荷一两个字段**：字符串、`Bytes`、槽存储数组、元组/结构体。
- **经类型算**：纯数据数组、字段数依赖类型的元组/结构体/`enum`。
- **例外 10/14/15 + A**：不由这一套统一处理。