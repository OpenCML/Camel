# 标准库参考（一）：前奏与基础模块

本篇是标准库公开接口与契约的查阅页，覆盖前奏（内建函数，无需导入）与 `str`、`bytes`、`array`、`math`、`statistics`、`random`、`types`、`tree`。每个函数给出签名、纯度或资源、失败时的行为（`T?`、`T!` 还是故障、哪一种故障）与最小例子。标准库的约定与理由在 `docs/design/modules/stdlib.cn.md` 与 `docs/design/modules/libraries.cn.md` 第 6 节；类型、错误、重复、流的语言规则在本组其余各篇；领域库（`tensor`、`nn`、`onnx`、`tiles`、`optim`、`python`、`pyplot`、`ckpt` 等）另篇。

## 1. 约定

### 1.1 调用风格

被处理的值是普通参数，配置是 `with` 参数（原则 6.4、14.5）。所以一次调用写成管道，参数在尖括号里：

```camel
let top = scores->filter<func (s: int) => bool { s >= 60 }>->sort->take<3>
let ids = 'a,b,c'->split<','>->map<func (s: string) => string { s->to_upper }>
```

两个参数地位对等时都是普通参数（`merge(m1, m2)`、`concat(xs, ys)`）。签名写作 `名字<with 参数>(普通参数) => 结果`；有类型参数时写成 `名字::<T>`，调用时通常由实参推出。`with` 参数可以有默认值（`keepdims: bool = false`）。

### 1.2 返回新值

标准库的运算一律返回新值，不改参数，也不另设就地的版本（`docs/design/modules/stdlib.cn.md` 第 3 节）。要"追加到名字上"，写 `acc = acc->append<5>`；`xs = xs->sort` 在旧值不再被用到时，实现可以就地排序（原则 3.5）。纯运算的结果没有被使用（如单独一条语句 `xs->append<5>`）是编译期错误 `UnusedPureResult`。

### 1.3 `T?`、`T!` 与故障

- **结果可能不存在**是 `T?`：`index_of`、`strip_prefix`、`first`、`find`、映射的 `get`。用 `??` 给默认值。
- **输入来自程序之外、可能不合法**是 `T!`：`parse_int`、`parse_float`、`from_codepoints`、`bytes::decode`、`json::decode`。用 `!!` 给默认值，或后缀 `!` 变成故障。
- **调用者违反前提**是故障：下标越界、除以零、空数组上的归约、非法参数。标准库的函数不为这些返回错误值（原则 3.6）。故障的种类是 `IndexOutOfRange`、`SliceOutOfRange`、`DivisionByZero`、`InvalidArgument`、`ConversionOutOfRange`、`InvalidNumberText`、`FormatFailed` 等，见各条。
- 浮点运算一律按 IEEE 754：定义域之外得 NaN 或无穷，不是故障（原则 8.1）。

### 1.4 纯度与资源

没有写 `uses` 的函数不访问资源。原生算子在签名里声明：`pure`、`uses 资源`、`uses var 资源`（写；既读又写的两样都写）、`panic`（可能故障）；Camel 写的函数的资源与是否可能故障由图推出（原则 3.3、3.6），本篇在"效应"一栏写出结果。本篇没有标注的函数都是纯的、不会故障。`console`、`fs`、`clock`、`env`、`heap` 是默认可见的资源，`print` 系列写 `console`。

### 1.5 输出跟着输入走

对序列的库函数有数组与流两个重载，数组进数组出、流进流出，定义是同一个（`docs/reference/repetition.cn.md` 第 10 节）。元素函数的参数写成 `with` 参数，`map`、`filter` 是 `each` 写的库函数，元素函数不要求纯，各轮之间先后不定；要按顺序执行效应，用 `foreach` 或推导式。

### 1.6 数值契约

- 数组的浮点归约（`sum`、`mean`、`variance` 等）在 f64 中累加、舍入一次；整数求和回绕（原则 8.7）。
- `max`、`min` 是 IEEE 754-2019 的 `maximum`、`minimum`：NaN 传播，-0 小于 +0，满足结合律与交换律。
- 超越函数在 f64 里算、舍入一次，误差不超过 2 ulp，不承诺各设备逐位相同；`sqrt`、取整函数、`min`、`max` 是精确的。

## 2. 前奏

前奏是默认导入的单位；下面的名字不写 `import` 就可用。

### 2.1 转换与文本

类型名就是转换函数：`int`、`i64`、`i32`、`i16`、`i8`、`u8`、`u16`、`u32`、`u64`、`float`、`f64`、`f32`、`bf16`、`f16`、`c64`、`c128`、`string` 各自是一个转换函数，合起来是一族转换函数。页上把类型名记作 `T`，`T(x)` 是调用这族里某一个函数的写法；`T` 是类型名的占位，不是可调用的函数名。对数值数组逐元素转换（`f32(xs)`）。转换的规则与故障见 `types.cn.md` 第 2.4 节：变窄与浮点到整数越界是故障 `ConversionOutOfRange`，不是数的文字转数是故障 `InvalidNumberText`，整数到浮点与浮点变窄不故障。

| 签名 | 效应 | 说明 |
|---|---|---|
| 转换函数家族：`int`、`i64`、`i32`、`i16`、`i8`、`u8`、`u16`、`u32`、`u64`、`float`、`f64`、`f32`、`bf16`、`f16`、`c64`、`c128`、`string`；每个名字都是 `(x: S) => 该类型` 的函数 | 纯；可能失败的转换对 `panic` | `int(3.99)` 是 3；`float(2)` 是 2.0 |
| `string::<T>(x: T) => string` | 纯 | 与 `print` 写出的文字相同；浮点是读回得到同一个数的最短文字：`string(2.0)` 是 `'2.0'` |
| `parse_int(text: string) => int!` | 纯 | 整个文字必须是一个整数，不跳过空白；否则错误 `ParseError`：`parse_int('42') !! 0` |
| `parse_float(text: string) => float!` | 纯 | 否则错误 `ParseError`：`parse_float('2.5') !! 0.0` |
| `error(kind: string, message: string = '') => Error` | 纯 | 造错误值，位置是调用处：`return error('RangeError', 'too large')` |
| `fail(kind: string, message: string = '') => never` | `panic` | 产生故障，类型是 `never`：`fail('InvalidArgument', 'q > 1')` |

### 2.2 输出

| 签名 | 效应 | 说明 |
|---|---|---|
| `print<fmt: string>(x: T, ...rest) => void` | `uses var console` | 参数用空格隔开，不换行；写了 `fmt` 就按格式写；格式是字面量时，格式与实参不符在编译期报错，格式是运行时才定的值时不符是故障 `FormatFailed`；无参数的 `print()` 什么也不写 |
| `println<fmt: string>(x: T, ...rest) => void` | `uses var console` | 同上，并写一个换行 |
| `eprintln<fmt: string>(x: T, ...rest) => void` | `uses var console` | 写到标准错误，同一个 `console` |

输出是效应，不是值：三者都交回 `void`。在管道里观察一个值用 `debug::print(x)`，它交回 `x`（`docs/reference/evaluation.cn.md` 第 10 节）。同样的值在各平台写成相同的字节，行尾只写 `\n`。

```camel
println('loss', 0.25)                 // loss 0.25
println<'{:.2f}'>(2.5)                // 2.50
```

**复合值的文字**，`println`、`string`、模板字符串与 `{}` 相同：

| 值 | 文字 |
|---|---|
| 结构体，字段按声明顺序 | `{ x: 3, y: 4 }` |
| `enum`，与源码的写法一致，泛型不写类型实参 | `Shape::Circle(1.0)`、`Shape::Rect { w: 2.0, h: 3.0 }`、`Shape::Empty`、`Option::Some(42)` |
| 映射，按键排序 | `{alice: 28, bob: 31}` |
| 集合，按元素排序 | `{1, 2, 3}` |
| 空映射、空集合 | `{}` |
| 错误值 | `error DivByZero: the divisor is zero` |

### 2.3 字符串与格式

`string` 是合法的 UTF-8，长度与下标按码点计（`docs/design/modules/stdlib.cn.md` 第 1 节）。

| 签名 | 效应 | 说明 |
|---|---|---|
| `len(x: string) => int` | 纯 | 码点个数：`len('h€')` 是 2 |
| `s[i]`、`s[a..b]` | `panic` | 一个码点与子串；越界是故障 `IndexOutOfRange`、`SliceOutOfRange` |
| `a + b` | 纯 | 连接 |
| `contains<sub: string>(s: string) => bool` | 纯 | `'hello'->contains<'ell'>` 是 `true` |
| `join<sep: string>(xs: string[]) => string` | 纯 | `['a', 'b']->join<', '>` 是 `'a, b'` |
| `format<...args>(fmt: string) => string` | `panic` | 每个 `{}` 换成下一个实参，`{:.2f}`、`{:>8}` 是格式说明；格式串是字面量时，占位符与实参不符在编译期报错；格式串是运行时的值时不符是故障 `FormatFailed`：`'{} is {:.2f}'->format<'x', 2.5>` 是 `'x is 2.50'` |

格式串里字面的花括号写 `{{`、`}}`：`'{{{}}}'->format<3>` 是 `'{3}'`，格式串是运行时的值时也一样。模板字符串里普通的 `{`、`}` 就是字面字符，不必写两个。

数值数组上的格式说明逐元素生效，括号与分隔照数组的形式：`'{:.4f}'->format<[0.7692267, 0.780836]>` 是 `'[0.7692, 0.7808]'`。把值写进文字用模板字符串（`` `loss ${l:.4f}` ``），`format` 只在格式串本身是运行时的值时用。其余的文字函数在 `str`（第 3 节）。

**复数的格式说明**：

- 符号、`#`、精度与类型字母分别作用于两个部分：3+4i 按 `{:.2f}` 写成 `3.00+4.00i`。
- 要求写出正号的 `+` 与空格只管实部，虚部前总有符号：`{:+}` 是 `+3+4i`。
- 填充、对齐与宽度对整段文字作用一次，默认右对齐：`{:>12.2f}` 是 `  3.00+4.00i`。
- 零填充（`{:08.2f}`）、`=` 对齐（`{:=12.2f}`）与字符串的 `{:s}` 对复数没有意义，是 `ArgumentsRejected`。
- NaN 带格式说明时也不写负号：复数的那一部分写 `nan`，实数按 `{:+}` 写成 `+nan`。

### 2.4 范围

`a .. b`、`range(a, b, s)` 的值是 `Range`，不是数组，也不建数组（原则 6.2、7.4；`types.cn.md` 第 5 节）。

| 签名 | 效应 | 说明 |
|---|---|---|
| `range(start: int, end: int, step: int) => Range` | `panic` | `step` 为 0 是故障 `InvalidArgument`；步长不把起点带向终点时为空 |
| `len(r: Range) => int` | 纯；开放终点时 `panic` | 范围包含的整数个数 |
| `is_empty(r: Range) => bool` | 同上 | `(3 .. 3)->is_empty` 是 `true` |

`Range` 与数组共用 `map`、`filter`、`foreach`、`count`、`find`、`fold`（第 2.5 节）：`(0 .. n)->map<f>` 是 `each for i in 0 .. n do f(i)`，不建数组。需要数组时按期望类型转：`let xs: int[] = 0 .. 4`。

### 2.5 序列：数组与流

下面的函数对数组与流都适用（范围按数组算）；`T[]` 与 `T..` 两个写法的定义相同，输出跟着输入走。元素函数写在 `with` 里。

| 签名 | 说明 |
|---|---|
| `map<f: (x: T) => U>(xs) => U[]`（流进流出 `U..`） | 逐位置映射，各轮先后不定，结果按位置：`[1, 2]->map<func (x: int) => int { x * 2 }>` 是 `[2, 4]` |
| `filter<p: (x: T) => bool>(xs) => T[]` | 保留 `p` 为真的元素，保持顺序 |
| `foreach<f: (x: T) => void>(xs) => void` | 按顺序对每个元素调用 `f`（`loop`），用于有序的效应 |
| `fold<f: (acc: U, x: T) => U, initial: U>(xs) => U` | 从左到右带初值，交出最终结果；零个元素得 `initial`：`[1, 2, 3]->fold<func (acc: int, x: int) => int { acc + x }, 0>` 是 6 |
| `scan<f: (acc: A, x: T) => A, init: A>(xs) => A[]` | 每一步之后的状态；`init` 本身不在结果里：`[1, 2, 3]->scan<func (acc: int, x: int) => int { acc + x }, 0>` 是 `[1, 3, 6]` |
| `pairwise_fold<op: (a: T, b: T) => T>(xs: T[]) => T` | 逐层两两合并，不带初值；合并树只由元素个数决定，`op` 不必满足结合律；个数为奇数时最后一个留到下一层；空数组是故障 `InvalidArgument` |
| `pairwise_scan<op: (a: T, b: T) => T>(xs: T[]) => T[]` | 第 k 位是前 k+1 个元素按同一棵合并树合并的结果；空数组得空数组 |
| `find<p: (x: T) => bool>(xs) => T?` | 下标最小的命中，找不到是 `null`；把输入当流遍历，命中即停 |
| `any<p>(xs) => bool`、`all<p>(xs) => bool` | 存在命中、没有反例；同样命中即停；空序列分别是 `false`、`true` |
| `first_of<f: (x: T) => U>(xs) => U?` | 对各元素调用 `f`，取最先完成的一个，`T?`；结果随完成先后而变，调用它就接受这种不确定 |
| `first(xs) => T?` | 第一个元素，空序列是 `null` |
| `last(xs) => T`、`last_or<dflt: T>(xs) => T` | 最后一项；`last` 对空序列是故障 `InvalidArgument`，`last_or` 对空序列交出 `dflt`。`last` 用于取 `loop` 的最终状态 |
| `take<n: int>(xs) => T[]`（流进流出 `T..`） | 前 n 个；元素不足时全取，n 不为正得空：`[1, 2, 3, 4]->take<2>` 是 `[1, 2]` |
| `drop<n: int>(xs) => T[]`（流进流出 `T..`） | 丢前 n 个；元素不足得空，n 不为正全留 |
| `chunks<k: int>(xs) => T[][]`（流进流出 `T[]..`） | 每 k 个一段，最后一段可以更短；k 不为正是故障 `InvalidArgument`：`[1, 2, 3, 4, 5]->chunks<2>` 是 `[[1, 2], [3, 4], [5]]`；流上最后不足 k 个的段也交出 |
| `count<p: (x: T) => bool>(r: Range) => int` | 范围内使 `p` 为真的整数个数 |

数组上还有：

| 签名 | 效应 | 说明 |
|---|---|---|
| `len(xs) => int` | 纯 | 第一维的长度，任意秩 |
| `xs[i]` | `panic` | 越界或负下标是故障 `IndexOutOfRange` |
| `slice<axis: int, start: int? = null, end: int? = null, step: int = 1>(x: T[]) => T[]` | `panic` | 沿一维切片，也适用 `string`、`Bytes`；越界是故障 `SliceOutOfRange` |
| `concat(xs: T[], ys: T[]) => T[]` | 纯 | 首尾相接 |
| `append<value: T>(xs: T[]) => T[]` | 纯 | 末尾加一个元素，交出新数组 |
| `contains<value: T>(xs: T[]) => bool` | 纯 | 按 `==` 比较，NaN 不等于任何值 |
| `zip(xs, ys, ...) => (T, U, ...)[]` | `panic` | 同位置的元素组成元组；多个数组时按最短的算 |
| `stream(xs: T[]) => T..` | 纯 | 数组作为流，已有的元素不再计算（原则第 5 节） |

### 2.6 流

流的语义见 `docs/reference/streams.cn.md`。下面是前奏里只用于流的函数（`map`、`filter`、`fold`、`scan`、`find`、`any`、`all`、`first_of`、`first`、`last`、`take`、`drop`、`chunks` 对数组与流是同一份定义，见第 2.5 节）。

| 签名 | 说明 |
|---|---|
| `collect(s: T..) => T[]` | 有限流收成数组；普通库函数，体是 `[x for x in s]`，对数组是恒等，对范围是展开 |
| `segments<key: (x: T) => K>(s: T..) => (K, T[])..` | 相邻且键相同的元素收成一段，交出 `(键, 数组)`，最后一段也交出 |
| `zip(a: T.., b: U..) => (T, U)..` | 两条流同位置配对，任一边结束就结束 |
| `merge(a: T.., b: T..) => T..` | 按到达顺序合并，输出顺序随到达而变，不需要数值许可 |
| `followed_by<f: (st: T) => U>(s: E..) => U..` | 先交出这条流的元素，流结束时把终值交给 `f`，再交出 `f` 的结果；图上是 `JOIN` |

### 2.7 映射与集合

映射与集合是内建类型，用数组字面量加 `as` 造：`[('a', 1), ('b', 2)] as Map<string, int>`。操作返回新值；遍历与打印按键排序。能作键的是整数、布尔、字符串及其元组，`enum`（字段都可作键时）也可以。

| 签名 | 说明 |
|---|---|
| `m[key] => V?`、`get<key: K>(m: Map<K, V>) => V?` | 取值，没有是 `null`：`m['a'] ?? 0` |
| `get_or<key: K, fallback: V>(m) => V` | 没有时交出 `fallback` |
| `put<key: K, value: V>(m) => Map<K, V>` | 设置一项，交出新映射 |
| `remove<key: K>(m: Map<K, V>) => Map<K, V>`、`remove<key: K>(s: Set<K>) => Set<K>` | 去掉一项，没有时不变 |
| `has<key: K>(m) => bool` | 是否有这个键 |
| `keys(m) => K[]`、`values(m) => V[]`、`items(m) => (K, V)[]` | 按键排序 |
| `merge(m1: Map<K, V>, m2: Map<K, V>) => Map<K, V>` | 同键取后者 |
| `len(c) => int` | 映射或集合的项数 |
| `contains<value: T>(s: Set<T>) => bool` | 是否含有 |
| `add<value: T>(s) => Set<T>` | 加一个元素 |
| `union(s, other)`、`intersect(s, other)`、`difference(s, other)` | 并、交、差，交出新集合 |
| `is_subset(s, other) => bool` | `s` 是否为 `other` 的子集 |
| `items(s: Set<T>) => T[]` | 按顺序列出元素 |

- **重复的键**：由运行期的数组造映射时，后面的一项胜出；写成两个相同的常量键是编译错误 `DuplicateCollectionKey`。
- **值本身可空时用 `has` 分辨**：`Map<string, int?>` 上 `m['a']` 是 `null`，可能是没有这个键，也可能是值就是 `null`；`m->has<'a'>` 只说有没有键。

以上都是纯的，不会故障。

### 2.8 图上的构造与转换

下面的名字是图保存构造、转换、成员读取的算子名，程序按语言的写法用（转换函数族的 `T(x)`、`x as T`、`(1, 'a')`、`t[0]`、`s.x`），一般不直接写调用；其中 `T` 是类型名的占位，不是可调用的函数名。

| 签名 | 说明 |
|---|---|
| `cast::<T, U>(x: T) => U` | 数值与类型的转换，`panic`（逐对由转换规则给出） |
| `enter::<T, U>(x: T) => U` | 编译器写的"进入"：把值装入 `T?`、`T!`，永远成功 |
| `fill::<T, ...F>(template: T, ...fields)` | 造元组、数组、结构体 |
| `access<at: int>(x)`、`access_key<key: string>(x)` | 读元组的位置、结构体的字段 |

## 3. `str`

文本函数。导入：`import { split, trim } from str`，或 `import str` 后写 `str::split`。

约定：被处理的字符串是普通参数，配置是 `with` 参数，函数返回新字符串；下标与长度按码点计。

| 签名 | 效应 | 说明 |
|---|---|---|
| `codepoints(s: string) => int[]` | 纯 | 码点：`codepoints('h€')` 是 `[104, 8364]` |
| `from_codepoints(xs: int[]) => string!` | 纯 | 元素不是码点（负、大于 0x10FFFF、代理项）时是错误 `EncodingError`：`from_codepoints([104, 8364]) !! ''` 是 `'h€'` |
| `to_upper(s)`、`to_lower(s) => string` | 纯 | 不依赖语言与上下文的 Unicode 大小写映射：一个字母可以变成几个（`to_upper('straße')` 是 `'STRASSE'`）；没有映射的字符不变 |
| `index_of<sub: string>(s) => int?` | 纯 | 第一次出现的码点下标，没有是 `null`；空 `sub` 在 0：`'hello'->index_of<'l'>` 是 2 |
| `starts_with<prefix: string>(s) => bool`、`ends_with<suffix: string>(s) => bool` | 纯 | 空串总是前缀与后缀 |
| `strip_prefix<prefix: string>(s) => string?`、`strip_suffix<suffix: string>(s) => string?` | 纯 | 去掉前缀或后缀；不以它开头或结尾是 `null`：`'v1.2'->strip_prefix<'v'>` 是 `'1.2'` |
| `split<sep: string>(s) => string[]` | 纯 | 按分隔符切；空串得一个空段，首尾的分隔符各得一个空段；空 `sep` 切成码点：`'a,b,,c'->split<','>` 是 `['a', 'b', '', 'c']` |
| `lines(s) => string[]` | 纯 | 按 `\n` 或 `\r\n` 切，末尾的换行不另起一行：`'a\r\nb\n'->lines` 是 `['a', 'b']` |
| `replace<old: string, new: string>(s) => string` | 纯 | 自左向右不重叠地替换；空 `old` 把 `new` 放进各码点之间 |
| `repeat<count: int>(s) => string` | 纯 | 重复 `count` 次；`count` 不为正得空串：`'ab'->repeat<3>` 是 `'ababab'` |
| `trim(s)`、`trim_start(s)`、`trim_end(s) => string` | 纯 | 去掉两端（或起始端、末端）的 ASCII 空白（空格、制表、换行、回车、垂直制表、换页）；U+00A0 等不去 |

`len`、`contains`、`join`、`format`、`slice`、`+` 与下标在前奏（第 2.3 节）。

## 4. `bytes`

二进制数据。`Bytes` 是内建的不可变值，`string` 只表示文本，两者之间只经 `encode` 与 `decode`。导入：`import bytes`，写 `bytes::encode`。

| 签名 | 效应 | 说明 |
|---|---|---|
| `encode(text: string) => Bytes` | 纯 | UTF-8 字节 |
| `decode(content: Bytes) => string!` | 纯 | 不是合法 UTF-8 或文字过大时是错误 `EncodingError`：`decode(encode('中文')) !! ''` |
| `from_array(values: int[]) => Bytes` | 纯；`panic` | 元素在 0 至 255 之外是故障 `InvalidArgument` |
| `to_array(content: Bytes) => int[]` | 纯 | 每个字节一个整数：`to_array(encode('AB'))` 是 `[65, 66]` |

`len(b)`、`a + b`、`a == b`、`b[a..b]` 对 `Bytes` 在前奏里与对字符串写法相同（`len(encode('h€'))` 是 4）。

## 5. `array`

数组函数。导入：`import { sort, sum } from array`。一维的函数取 `T[]`，归约取 `T[...]`（任意秩）并对每个元素按行主序归约。前奏里的序列函数（`map`、`filter`、`fold`、`find`、`any`、`all`、`take`、`drop`、`chunks`、`concat`、`append`、`contains`、`zip` 等）在 `array` 里同名可用，是同一个函数。

### 5.1 重排与切分

| 签名 | 说明 |
|---|---|
| `reverse(xs: T[]) => T[]` | 倒序：`[1, 2, 3]->reverse` 是 `[3, 2, 1]` |
| `enumerate(xs: T[]) => (int, T)[]` | 每个元素配上下标：`['a', 'b']->enumerate` 是 `[(0, 'a'), (1, 'b')]` |
| `flatten(xss: T[][]) => T[]` | 内层数组首尾相接：`[[1, 2], [3]]->flatten` 是 `[1, 2, 3]` |
| `flatten(xs: T[...]) => T[]` | 任意秩的数组按行主序铺成一维 |
| `stack(rows: T[][]) => T[?, ?]` | 行沿第一维装回一个整体，是 `flatten` 的反面：`[[1, 2], [3, 4]]->stack` 是 `[[1, 2], [3, 4]]`；行是标量时就是那个数组本身；各行形状必须相同（不同是故障并指出第几行）；零行交出首维 0、行自己的维数保留的数组（`(f32[2])[0]` 得 `f32[0, 2]`）；行可以是数值、结构体、元组或数组，元素按自身存法存放，计数的元素多一份引用。结果的类型是 `StackOf<A>` |
| `unique(xs: T[]) => T[]` | 每个值第一次出现，保持顺序；按 `==` 比较，NaN 不等于任何值，所以每个 NaN 都保留 |
| `flat_map<f: (x: T) => U[]>(xs: T[]) => U[]` | 对每个元素用 `f`，结果数组首尾相接：`[1, 2]->flat_map<func (x: int) => int[] { [x, x * 10] }>` 是 `[1, 10, 2, 20]` |
| `zip_with<f: (a: T, b: U) => V>(xs: T[], ys: U[]) => V[]` | 同位置的两个元素交给 `f`，按较短的数组算 |

### 5.2 查找

| 签名 | 说明 |
|---|---|
| `find_index<pred: (x: T) => bool>(xs: T[]) => int?` | 第一个使 `pred` 为真的下标，没有是 `null`；之后的元素不再调用 `pred` |
| `index_of<x: T>(xs: T[]) => int?` | 第一个等于 `x` 的下标；NaN 找不到：`[3, 9, 2]->index_of<9>` 是 1 |
| `count<pred: (x: T) => bool>(xs: T[]) => int` | 使 `pred` 为真的个数 |

`find`、`any`、`all` 见前奏第 2.5 节。

### 5.3 归约

整个数组的归约（`T[...]`，任意秩）：

| 签名 | 说明 |
|---|---|
| `sum(xs: T[...]) => T`，`T` 是数值类型 | 浮点在 f64 中从 +0 按顺序累加、舍入一次；整数与复数在自身类型中累加，溢出回绕；没有元素得 0：`[1, 2, 3]->sum` 是 6 |
| `mean(xs: T[...]) => T`，`T` 是浮点类型 | f64 中求和并相除，舍入一次；没有元素是故障 `InvalidArgument`：`[1.0, 2.0, 3.0, 4.0]->mean` 是 2.5 |
| `min(xs: T[...]) => T`、`max(xs: T[...]) => T`，`T` 有序 | 按 `math::min`、`math::max` 比较（NaN 传播，-0 小于 +0）；字符串按字节序，`false` 小于 `true`；没有元素是故障 `InvalidArgument` |
| `argmax(xs: T[...]) => int`、`argmin(xs: T[...]) => int` | 行主序的位置；有 NaN 时是第一个 NaN，并列取靠前的；没有元素是故障 `InvalidArgument`：`[3, 9, 2, 9]->argmax` 是 1 |

沿一个轴归约：同名函数带 `with` 参数 `axis`，结果少一维：

| 签名 | 说明 |
|---|---|
| `sum<axis: int, keepdims: bool = false>(xs: T[...]) => T[...]`，整数或浮点 | 沿 `axis` 求和，规则同整体求和；轴长为 0 时该位置得 0 |
| `mean<axis, keepdims>`（浮点）、`min<axis, keepdims>`、`max<axis, keepdims>`（整数或浮点） | 轴长为 0 是故障 `InvalidArgument` |
| `argmax<axis, keepdims>`、`argmin<axis, keepdims>` => `int[...]` | 沿轴的位置，次序同整体版本 |

轴从 0 数，负数或超出秩是故障 `InvalidArgument`。`keepdims: true` 保留该轴、长度为 1。

```camel
let m = [[1.0, 2.0], [3.0, 4.0]] as float[2, 2]
m->sum<0>           // [4.0, 6.0]
m->mean<1>          // [1.5, 3.5]
m->max              // 4.0
```

### 5.4 形状与字节

| 签名 | 说明 |
|---|---|
| `shape(xs: T[...]) => int[]` | 各维的长度 |
| `numel(xs: T[...]) => int` | 元素个数 |
| `dim<axis: int>(xs: T[...]) => int`，`T` 是数值类型 | 一个轴的长度；轴为负或超出秩是故障 `InvalidArgument`（与 `sum<axis>` 一致） |
| `to_bytes(xs: T[...]) => Bytes` | 元素按行主序的小端字节；`T` 是纯数据类型（`is_plain`），`panic` |

### 5.5 排序

排序只有 `sort`，返回新数组；秩 ≥ 2 时 `sort` 按行的字典序。排序稳定。数值的次序同 `min`、`max`：-0 小于 +0，NaN 排在数之后；字符串按字节序，`false` 小于 `true`。

| 签名 | 说明 |
|---|---|
| `argsort(keys: K[]) => int[]` | 按键升序的位置，键相等保持原来的先后；`K` 是数值、`bool`、`string`：`[30, 10, 20]->argsort` 是 `[1, 2, 0]` |
| `sort(xs: T[]) => T[]`，`T` 有序 | 升序：`[3, 1, 2]->sort` 是 `[1, 2, 3]`；`xs = xs->sort` 在旧值不再被用到时可以就地进行 |
| `sort_by<key: (x: T) => K>(xs: T[]) => T[]`，`K` 有序 | 按 `key(x)` 升序，键相等保持顺序；降序用取负的键：`['pear', 'fig', 'apple']->sort_by<func (w: string) => int { len(w) }>` 是 `['fig', 'pear', 'apple']` |
| `merge_sorted(xs: T[], ys: T[]) => T[]`，`T` 有序 | 含义是 `sort(concat(xs, ys))`；两个输入已经有序时一遍完成，代价 O(n + m)，输入无序时结果相同 |

## 6. `math`

标量数学。导入：`import { sqrt, pi } from math`。一个定义覆盖所有有这个运算的类型：浮点函数对 `f32`、`float`、`bf16`、`f16` 各写一次，交回所给的类型；数值类型之间不隐式转换：`sqrt(4)` 被拒绝，写 `sqrt(4.0)` 或 `sqrt(float(n))`。以下函数都是纯的；定义域之外得 IEEE 的结果（NaN 或无穷），不是故障。对数组逐元素用 `xs->map<sqrt>`，数组整体的逐元素函数在 `tensor`。

### 6.1 常量

| 名字 | 值 |
|---|---|
| `pi`、`e` | 圆周率、自然对数的底（`float`） |
| `inf`、`nan` | 正无穷（负无穷写 `-inf`）、NaN；NaN 不等于任何值，用 `is_nan` 判断 |

### 6.2 浮点函数

下表的函数都是 `f(x: T) => T`，`T` 是浮点类型，除非另写。

| 函数 | 含义与边界 |
|---|---|
| `sqrt` | 平方根；负数得 NaN，`sqrt(-0.0)` 是 -0 |
| `exp`、`expm1` | e 的 x 次方；`exp(x) - 1`，x 接近 0 时精确。`exp` 也接受复数 |
| `log`、`log2`、`log10`、`log1p` | 自然对数、以 2、10 为底的对数、`log(1 + x)`；`log(0.0)` 是 `-inf`，负数得 NaN |
| `pow(x: T, y: T)` | x 的 y 次方；`pow(0.0, 0.0)` 是 1，负 x 配小数 y 得 NaN |
| `hypot(x: T, y: T)` | `sqrt(x*x + y*y)`，平方不溢出 |
| `sin`、`cos`、`tan` | 弧度 |
| `asin`、`acos`、`atan` | 弧度；`asin`、`acos` 在 -1 至 1 之外得 NaN |
| `atan2(y: T, x: T)` | 点 (x, y) 的角，-pi 至 pi；注意 y 在前 |
| `sinh`、`cosh`、`tanh` | 双曲函数 |
| `erf`、`erfc` | 误差函数；`erfc(x)` 是 `1 - erf(x)`，x 大时不丢精度 |
| `floor`、`ceil`、`round`、`trunc` | 取整并仍交回浮点；`round` 半数远离零，`trunc` 向零 |
| `is_nan`、`is_inf`、`is_finite` => `bool` | 是 NaN、是正负无穷、既非 NaN 也非无穷 |

### 6.3 比较与符号

| 签名 | 说明 |
|---|---|
| `min(a: T, b: T) => T`、`max(a: T, b: T) => T`，`T` 有序 | 数值是 IEEE 754-2019 的 `minimum`、`maximum`：任一边是 NaN 得 NaN，-0 小于 +0；字符串按码点比较，前缀在先；`false` 小于 `true`：`min(3, 5)` 是 3 |
| `clamp(x: T, lo: T, hi: T) => T`，`T` 是实数类型 | 把 x 限制在 lo 与 hi 之间；NaN 的 x 仍是 NaN；`lo` 大于 `hi` 或边界是 NaN 是故障 `InvalidArgument`：`clamp(15, 0, 10)` 是 10 |
| `abs(x: T) => T`，`T` 是实数类型 | 绝对值；无符号数是自己，有符号的最小整数仍是它自己（取负回绕）；零的符号清掉 |
| `abs(z: c64) => f32`、`abs(z: c128) => float` | 复数的模 |
| `sign(x: T) => T`，`T` 是实数类型 | -1、0 或 1；零与 NaN 原样交回；无符号数是 1 或 0 |

### 6.4 复数

| 签名 | 说明 |
|---|---|
| `re(z: c64) => f32`、`re(z: c128) => float` | 实部：`re(3.0+4.0i)` 是 3.0 |
| `im(z)` | 虚部 |
| `conj(z: T) => T` | 共轭，虚部取负（包括零的符号） |

### 6.5 整数

| 签名 | 说明 |
|---|---|
| `gcd(a: T, b: T) => T`、`lcm(a: T, b: T) => T`，`T` 是整数类型 | 最大公约数、最小公倍数，都不为负；`gcd(0, 0)` 是 0，`lcm` 有一个参数为 0 时是 0；参数是该类型的最小整数、或 `lcm` 的结果放不下，是故障 `InvalidArgument`：`gcd(12, 18)` 是 6 |
| `bit_and(a: T, b: T)`、`bit_or(a, b)`、`bit_xor(a, b)` | 按位与、或、异或，`T` 是整数类型：`bit_and(12, 10)` 是 8 |
| `shl<count: int>(x: T) => T`、`shr<count: int>(x: T) => T` | 左移，丢出的位消失、补零；右移，有符号数是算术右移（`-8->shr<1>` 是 -4），无符号数是逻辑右移；`count` 为负或不小于位宽是故障 `InvalidArgument`：`1->shl<4>` 是 16 |
| `floor_div(a: T, b: T) => T`、`floor_mod(a: T, b: T) => T` | 向负无穷取整的商与余数（余数与除数同号）：`floor_div(-7, 2)` 是 -4，`floor_mod(-7, 2)` 是 1；除数为 0 是故障 `DivisionByZero`。`/`、`%` 向零取整 |

按位取反是一元 `~`。

## 7. `statistics`

浮点数组的描述统计。导入：`import { variance, median } from statistics`。每个函数取浮点元素类型（`float`、`f32`、`bf16`、`f16`）的数组并交回同一类型：元素在 f64 中计算、舍入一次；整数数组先转换，`float(xs)`。`mean` 在 `array`。

| 签名 | 说明 |
|---|---|
| `variance(xs: T[]) => T` | 样本方差，除数是 n - 1；少于两个元素是故障 `InvalidArgument`：`[1.0, 2.0, 3.0, 4.0]->variance` 约为 1.66667 |
| `stdev(xs: T[]) => T` | 样本标准差；少于两个元素是故障 `InvalidArgument` |
| `median(xs: T[]) => T` | 排序后居中的值，个数为偶数时取中间两个的平均；有 NaN 得 NaN；没有元素是故障 `InvalidArgument`：`[3.0, 1.0, 2.0]->median` 是 2.0 |
| `quantile<q: float>(xs: T[]) => T` | q 分位数，q 在 0 至 1 之间，在排序后位置 `q * (n - 1)` 两侧的元素之间线性插值；有 NaN 得 NaN；q 越界或没有元素是故障 `InvalidArgument`：`[1.0, 2.0, 3.0, 4.0, 5.0]->quantile<0.25>` 是 2.0 |

## 8. `random`

按键的随机数。导入：`import random`，写 `random::uniform`，或按名字引入。

**键是值，抽取是纯函数。** `Key = { hi: int, lo: int }`；抽取函数取一个键、交出数，同一个键在各设备与各调度下得到相同的位，什么也不读不改，所以优化可以共享、移动、批处理。要得到几个独立的流，派生键：`split(k)` 给两个，`fold_in(k, i)` 给第 i 个。一个键用于一次抽取，或用于派生别的键，不要两者都做。发生器是 Philox4x32-10；整数函数在各设备逐位相同，`normal` 用 `log`、`sqrt`、`cos`，遵守 `math` 的误差界，不逐位相同。

调用时键是流过的数据，形状与配置在尖括号里：`k->uniform::<f32>`、`k->randint<1, 7>`、`xs->shuffle<k>`。

### 8.1 键

| 签名 | 说明 |
|---|---|
| `key(seed: int) => Key` | 种子对应的键 |
| `fold_in(k: Key, i: int) => Key` | 从 `k` 派生的第 i 个键（i 从 0 起），同样的 `k`、`i` 总得同一个键；i 为负是故障 `InvalidArgument` |
| `split(k: Key) => (Key, Key)` | 派生两个独立的键，每次相同 |

### 8.2 抽取

| 签名 | 说明 |
|---|---|
| `uniform::<T>(k: Key) => T`，`T` 是浮点类型 | 0（含）至 1（不含）的均匀分布，精度是 `T` 自己的：`key(42)->uniform::<f32>` |
| `uniform::<T><shape: int[]>(k: Key) => T[...]` | 给定形状的数组，行主序第 i 个元素是 `fold_in(k, i)` 的标量 `uniform` |
| `normal::<T>(k: Key) => T`、`normal::<T><shape: int[]>(k: Key) => T[...]` | 均值 0、标准差 1 的正态分布（Box-Muller），数组版的元素规则同上 |
| `randint<low: int, high: int>(k: Key) => int` | `low`（含）至 `high`（不含）的均匀整数，无偏；`high` 不大于 `low` 或区间宽于 2^62 是故障 `InvalidArgument`：`key(42)->randint<1, 7>` |
| `permutation(k: Key, n: int) => int[]` | 0 至 n - 1 的随机排列；n 不为正得空数组 |
| `shuffle<k: Key>(xs: T[]) => T[]` | 随机顺序的新数组，含义是 `xs[permutation(k, len(xs))]` |
| `choice<k: Key>(xs: T[]) => T` | 均匀取一个元素；空数组是故障 `InvalidArgument` |
| `sample<k: Key, n: int>(xs: T[]) => T[]` | 不放回取 n 个；n 为负或大于元素个数是故障 `InvalidArgument` |

### 8.3 全局流

要不传键就取随机数，用全局资源 `rng`：

| 签名 | 效应 | 说明 |
|---|---|---|
| `seed(value: int) => void` | `uses var rng` | 从这个种子开始全局流：同一种子给出同一个键序列 |
| `next_key() => Key` | `uses [rng, var rng]` | 取全局流的下一个键，流前进一步：连续两次给两个键 |
| `rand() => float` | `uses [rng, var rng]` | 全局流上 0 至 1 的均匀数 |
| `randn() => float` | `uses [rng, var rng]` | 全局流上的标准正态数 |

不调用 `seed` 时流从种子 0 开始，所以每次运行相同。其余的函数是对 `next_key()` 的键调用带键的函数：`next_key()->randint<1, 7>`。

## 9. `types`

类型谓词与类型函数，是原则 7.6 的类型层库。导入：`import { is_float, ElementOf } from types`。谓词是普通函数，调用时写类型实参，结果在编译期定下，没有运行期的类型检查：`func f::<T>(x: T) => T when is_float::<T>()` 只适用于浮点类型。类型函数写在类型位置，`F<...>`。

### 9.1 类型谓词

`is_<性质>::<T>() => bool`；两个类型的比较是 `is_same::<T, U>()`。

| 谓词 | 为真的类型 |
|---|---|
| `is_same::<T, U>()` | `T` 与 `U` 是同一个类型（看身份，不看形状：`i32` 与 `int` 不同，同形的两个命名类型不同） |
| `is_integer` | 有符号与无符号整数（`i8`、`i16`、`i32`、`i64`/`int`、`u8`、`u16`、`u32`、`u64`） |
| `is_float` | `float`（64 位）、`f32`、`bf16`、`f16` |
| `is_complex` | `c64`、`c128` |
| `is_numeric` | 整数、浮点与复数 |
| `is_real` | 整数与浮点，不含复数 |
| `is_ordered` | 有全序的类型：数值（实数）、`string`、`bool` |
| `is_function` | 任何函数类型 |
| `is_array` | 任意秩的数组类型 |
| `is_nullable`、`is_fallible` | `U?`、`U!` |
| `is_map`、`is_set` | `Map<K, V>`、`Set<E>` |
| `is_string`、`is_bool` | `string`、`bool` |
| `is_plain` | 纯数据：数值、`bool`，以及字段全是纯数据的结构体与元组；字符串、数组、函数、`enum` 不是 |

```camel
is_numeric::<c64>()        // true
is_plain::<string>()       // false
is_same::<i32, int>()      // false
```

### 9.2 类型函数

| 类型函数 | 结果 |
|---|---|
| `PayloadOf<T>` | `U?` 或 `U!` 里的 `U`，其他类型被拒绝 |
| `KeyOf<T>`、`ValueOf<T>` | 映射的键类型与值类型；集合的元素类型是它的 `KeyOf`；其他类型被拒绝 |
| `ElementOf<T>` | 数组或集合的元素类型；其他类型被拒绝 |
| `WithElement<A, E>` | 数组类型 `A` 换成元素类型 `E`，维度与秩不变：`WithElement<int[2, 3], float>` 是 `float[2, 3]` |
| `ShapeOf<T>` | 类型写下的各维：`ShapeOf<float[2, 3]>` 是 `int[2]`，`ShapeOf<float[...]>` 是 `int[]`，数值标量是 `int[0]`；其他类型被拒绝 |
| `RowsOf<T>` | 第一维的元素是 `T` 的数组类型，前面多一个长度未知的维：`RowsOf<f32[3]>` 是 `f32[?, 3]`，`RowsOf<f32>` 是 `f32[]` |
| `ParamsOf<F>`、`WithOf<F>` | 函数类型的普通参数、`with` 参数，写成类型包（`...ParamsOf<F>`），`constas` 参数不在其中 |
| `FirstOf<P>`、`HeadOf<P>`、`RestOf<P>` | 类型包的第一个成员（`FirstOf` 是 `match type` 写成，`HeadOf` 是原语，答案相同）、其余成员；空包没有第一个成员 |
| `ResultOf<F>` | 函数类型的结果类型 |

`Tangent<T>`、`Pullback<F>`、`Gradient<F>`、`Jvp<F>` 等变换的类型函数属于程序变换，随各变换的参考。

## 10. `tree`

参数树的操作。导入：`import { tree_map, tree_fold } from tree`。树是嵌套的结构体与元组构成的值，其余都是叶子；叶子的规范顺序是字段声明的先后。声明处写 `#leaf`（`tag leaf on type`，写作 `tree::leaf`）的类型整体是一个叶子，不再往里走。树操作对任意形状通用，展开发生在编译期，运行期不检查类型。

| 签名 | 说明 |
|---|---|
| `tree_paths(t: T) => 同形状的树` | 每个叶子换成它的路径（字段名，元组下标，用点连接，根是空串）：`tree_paths({ a: 1, b: (2, 3) })` 是 `{ a: 'a', b: ('b.0', 'b.1') }` |
| `tree_map<f>(t: T, ...ts) => 同形状的树` | 对位取各棵树的叶子，作为实参调用 `f`，结果是 `t` 的形状；多棵树必须同形：`tree_map<func (x: int) => int { x + 1 }>({ a: 1, b: (2, 3) })` 是 `{ a: 2, b: (3, 4) }`；`f` 有效应时按叶子的规范顺序发生 |
| `tree_fold<f: (acc: R, leaf: A) => R>(t: T, init: R) => R` | 按叶子的规范顺序从左到右折叠：`tree_fold<func (acc: int, x: int) => int { acc + x }>({ a: 1, b: (2, 3) }, 0)` 是 6 |
| `tree_unzip(r: R, like: S)` | `r` 的每个叶子是 k 元组时，按 `like` 的叶子边界拆成 k 棵树，交出它们组成的元组：`tree_unzip({ a: (1, 2.0) }, { a: 0 })` 是 `({ a: 1 }, { a: 2.0 })` |
| `tree_leaves(t: T)` | 叶子按规范顺序组成的元组 |

这些函数是纯的，不会故障；函数 `f` 的效应就是整次调用的效应。
