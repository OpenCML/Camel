# 一个 `Variant` 该不该携带函数类型

- 时间：2026-11-29
- 缘起：`opt.effects_kept/pass_written.inventory.nvm` 与 `camel test/cases/opt/defun/stream_pull.cml std::opt std::jgir std::nop` 都 SIGABRT，守卫在 `src/kernel/core/rtdata/variant.cpp:33`
- 已修：`src/stdlib/rewrite/fact.cpp`（事实键文本）、`src/kernel/runtime/fact_persist.cpp`（静态常量的内容哈希），提交 `4ce6c734e1`
- **未修**：`src/kernel/core/rtdata/print.cpp:116-121`（通用打印器）、`variant.cpp` 本身

一句话：`Variant` 的三个方法——`equals` / `clone` / `print`——都**无条件**把 `type` 当 enum 读（`enumTypeOf(type)`），所以**一个携带函数类型的 `Variant` 在这三处都会炸**。这是**一类地雷，不是一处**。

## ① 事实

**三处兄弟，同一句**（`src/kernel/core/rtdata/variant.cpp`）：

| 行 | 方法 | 第一句 |
|---|---|---|
| `:80` | `Variant::equals` | `const EnumVariant &variant = enumTypeOf(type)->variant(tag_);` |
| `:90` | `Variant::clone` | 同上 |
| `:109` | `Variant::print` | `const EnumType *enumType = enumTypeOf(type);` |

`enumTypeOf`（`:24-35`）的守卫就是现场：

```
Guarantee : enumType != nullptr
Reading   : reading a Variant as a tagged value, but the type it carries has type code
            1610612746, which is not an enum type
```

`1610612746` = `0x6000000A` = `Composite|GC_Traced` + id `0x00A` = `TypeCode::Function`。

**`Variant` 是"只装数据值的容器"**：它的形状全是 enum 的形状（`VariantShape::Unit/Tuple/Struct`，`print` 的 `:112-136`），字段类型来自 `EnumVariant::fieldTypes`。一个函数值没有 `EnumVariant` 可查，所以三处都读不下去。

**谁把函数值塞进来的：未定。** 崩溃发生在 `std::opt` 之后的管线里，`std::jgir` 打常量文本时触到通用打印器；`std::opt` 之前是否已是函数值**没有独立复现**（这一条是本页唯一没量的部分，见 ④）。

## ② 选项 (i)：`Variant` 在构造时拒绝函数类型

在 `Variant::create` / 构造路径上加一条断言：类型必须是 enum，否则报一条**可读诊断**——"一个只装数据值的容器拿到了函数类型；造它的是 <pass>"。

- 好处：**最便宜的防线是不让它进来**；而且它把"函数值逃进只装数据值的容器"变成一条**能被看见的断言**，下次谁看到它就知道是哪一步造的。
- 代价：要么改**构造点**（谁在造这个 Variant），要么改**那个 pass**（某个把函数值当数据打包的地方）。改哪一边今天没定，得先知道是谁造的。

## ③ 选项 (ii)：三处对"非数据 GC 形状"走同一退化

`equals` / `clone` / `print` 遇到非 enum 类型时统一退化：文本 `<func>`、哈希/克隆按 slot（原样拷）、相等按 identity。

- 好处：不动构造点，三处各自安全。
- 代价：**三处口径必须完全一致**，否则 `map`/`set` 的键行为会变（同一个值在 `hash` 与 `equals` 里判得不一样，就是最难查的那类 bug）。而 `clone` 的退化另有一个问题：一个函数值的"深拷贝"该不该产生新函数，是语义。

## ④ 没量的部分（明确标出）

- **三处里哪几处真的会炸**：`equals`/`clone` 的触发需要把这个值放进 `map`/`set` 的键或做一次深拷贝；**没有构造出这样的程序**，所以只有 `print` 一处是实测的（本次 crash），`equals`/`clone` 是**读代码推断**。
- **`std::opt` 之前 vs 之后的 `std::jgir` 对照**：没有导。所以"哪一步把它变成函数值"（`fold`/`inline`/`dce`/`defun`/`saturate`）**未定**。

## ⑤ 默认做法（按负责人不在时的口径）

**倾向 (i)**：容器不该装的东西，最便宜的防线是不让它进来；而且它把逃逸变成一条可读断言，比在三处分别退化更容易在下次被发现。
**但这需要先回答"谁造的"**——那是本页 ①②③ 里唯一缺的一块，也就是下一步该做的读数。
## 答复（决策者，2026-11-30）

选 (i)，并且先找到造它的人。函数值有自己的表示（函数闭包），从来不该以 `Variant` 的样子出现；一个类型是 `Function` 的 `Variant` 是表示上的错，不是 `Variant` 少了一种退化。所以：`Variant` 的构造路径上加断言，类型不是枚举就报可读诊断（"一个只装数据值的容器拿到了函数类型"），并点出调用它的那一步；然后用 `stream_pull.cml` 在 `std::opt` 各子遍之间逐个看，定位是哪一步把函数值当数据打包，在那一步修（在产出处修）。不做 (ii)：在三处各自退化，等于承认函数值可以住进数据容器，而 `equals`/哈希按身份比较又与原则"函数值没有身份"（`docs/design-principles.cn.md` 第 400 行附近）相冲。
