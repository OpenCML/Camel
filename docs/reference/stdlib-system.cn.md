# 标准库参考（二）：系统、数据与图操作

本篇给查标准库公开接口与契约的人：每个函数写清签名、纯度与资源、失败时的行为、一个最小例子。约定的理由见 `docs/design/modules/stdlib.cn.md`（字符串、`Json`、集合、调用风格、输出）、`docs/design/modules/libraries.cn.md`（库怎样组织）与原则 3.3、3.6、12.1、11.2、11.3、8.8、14.5；语言本身的规则见同目录的 `evaluation.cn.md`、`errors.cn.md`、`graph.cn.md`。本篇收：`time`、`fs`、`io`、`process`、`env`、`json`、`hash`、`re`、`state`、`debug`、`this`，以及与图操作有关的 `graph`、`rewrite`、`transforms`、`autodiff`。领域库不在本篇。

## 0. 约定

### 0.1 写法

签名写成 `名字<with 参数>(普通参数) => 结果`，后面跟纯度或资源子句。

- **被处理的值是普通参数，配置是 `with` 参数**（原则 14.5）：`path->read_text`、`text->write_text<'out.txt'>`、`'a,b'->split<','>`。两个参数地位对等时都是普通参数（`merge(m1, m2)`）。
- **没有函数体的声明是原子算子**，签名后写 `from 'uri'` 指出实现；其余都是用 Camel 写的库函数。参考只写接口，不区分两者。
- **位置**：字符串的位置与长度按码点计；文件的偏移与大小按字节计，文件接口分文本（`string`，UTF-8）与二进制（`Bytes`）两套，之间只经 `bytes::encode`、`bytes::decode` 相接。
- **时刻与时长**：时刻是 `float`，自 1970-01-01 00:00 UTC 起的秒数，带小数；时长是秒数的 `float`。

### 0.2 资源与纯度

- 标出 `pure`：可以读任何资源、不写任何资源，结果只取决于实参（以及它读到的版本）；没标 `pure` 的写出所用的资源：`uses r` 只读，`uses var r` 只写，既读又写的写 `uses [r, var r]`，多项用方括号（`evaluation.cn.md` 第 6.6 节）。
- **改变外界的"读"既是读也是写**：读时钟、从标准输入取走内容（`input` 等）依赖之前对这个资源的写，自己也是一次写，同一函数体内按书写顺序，不合并、不因没人用结果而删除。
- `console`、`fs`、`clock`、`env`、`heap` 默认可见；`process`、`debug::channel`、`graph`、`spelling` 由各自的模块声明。
- 引用类型（`T&`）的每个值是一个独立的资源，操作的签名写 `uses 形参名`。
- 访问方式有三种：读、写、原子更新；写的规律（`unordered`、`idempotent`、`overwriting`）属于执行这次写的操作，见各函数。

### 0.3 错误与故障的分工

按原则 3.6：**调用方能合理处理的失败是错误值 `T!`**（文件不存在、权限、坏的 JSON 文本、不合法的正则字面量来自外部时）；**调用方写错了的失败是故障**（负数的大小、非正的周期、不是正则的模式字面量），故障沿调用栈传播，在 `try` 或进程出口处理（`errors.cn.md`）。**可能没有值的是 `T?`**。错误值的类别（`NotFound`、`PermissionDenied` 等）是错误值的种类名，用 `match` 取到。

表中"失败"一栏写法：`T!(种类)` 是错误值，`故障 种类` 是故障，`T?` 为空时返回 `null`；没有这一栏内容的函数不会失败。

### 0.4 标准库的通用约定

- **操作返回新值，不就地改**（原则 14.5）；排序只有 `sort`。
- **同样的值写成的文字在各平台上是相同的字节**：不写 `\r\n`；目录列表按名字的字节序。
- **字符串插值用反引号**：`` `step ${i}: loss ${l:.4f}` ``。

## 1. `time`：时钟、等待与计时

`import { now, sleep, timed } from time`，或写 `time::now()`。时刻与文字的互换只用 UTC，同一时刻在各机器上给出同样的文字。

### 1.1 读时钟与等待

| 函数 | 资源 | 失败 | 含义 |
|---|---|---|---|
| `now() => float` | `uses [clock, var clock]` | 无 | 当前时刻。读时钟既是读也是写：两次调用是两次访问，不合并，也不因结果没人用而删除 |
| `until(t: float) => float` | `uses clock` | 故障 `InvalidArgument`（`t` 不是数） | 等到时钟到 `t` 才到达，交回到达时的时刻（不早于 `t`）。等待由运行时持有，不占执行单元；不同轮里的等待可以重叠 |
| `sleep(seconds: float) => void` | `uses [clock, var clock]`；函数体是 `sync` 块 | 故障 `InvalidArgument`（不是数） | `until(now() + seconds)`。负的时长表示已经过去的时刻，开始即结束；写在它之后、碰 `clock` 的语句排在这次等待之后，别的语句要排在它之后，把调用写在 `sync` 块里（`evaluation.cn.md` 第 10.2 节） |
| `ticks(seconds: float) => float..` | `uses [clock, var clock]` | 故障 `InvalidArgument`（`seconds` 不是正数，在造流时报） | 时钟流。第一次被拉取的时刻记为 `t0`，第 k 个元素在时钟到 `t0 + k·seconds` 时到达，值是这个计划时刻；消费者慢于周期时，错过的时刻丢掉不补发。流不会自己结束，用 `->first`、取前几个、不再拉取或 `with_timeout` 停下 |

```camel
let t = until(now() + 0.05)        // 50 毫秒之后到达
sleep(0.1)
let three = ticks(1.0)->take<3>->collect    // 三个整秒的计划时刻
```

等待只在到达的那一刻访问时钟。等待之后的事靠已有依赖排在它之后：用到达的值、写在 `sync` 块里，或对时钟流写 `loop`；一次没有被任何东西用到的等待不执行，编译器给警告。

### 1.2 计时

```camel
timed::<T, R>(f: (x: T) => R uses var clock, x: T) => (R, float)     // uses [clock, var clock]
timed::<R>(f: () => R uses var clock) => (R, float)                  // 无实参的形式
```

运行一次 `f(x)`（或 `f()`），交回结果与耗时（秒）。形参类型写的是 `uses var clock`，所以传纯函数时那次调用仍是时钟上的一次写：这次调用不会被提前算掉、挪走或合并，并在设备上等计算完成。用两次 `now()` 相减给纯计算计时不可靠，用 `timed`。`f` 出的故障原样沿调用位置传播。

```camel
let (y, seconds) = timed(func (x: int) => int { return x * x }, 7)   // (49, 0.000002)
let (z, s2)      = timed(func () => int { return 6 * 7 })            // (42, ...)
```

### 1.3 时刻与文字

| 函数 | 纯度 | 失败 | 含义 |
|---|---|---|---|
| `strftime<format: string>(timestamp: float) => string` | `pure` | 故障 `TimeFormatFailed`（时刻超出日历范围，或格式给不出文字） | 按 strftime 格式写成 UTC 文字 |
| `strptime<format: string>(text: string) => float!` | `pure` | `float!(ParseError)`（文字不符格式，或时刻超出日历范围） | 按 strptime 格式读出时刻，各字段按 UTC |

```camel
0.0->strftime<'%Y-%m-%d'>                          // '1970-01-01'
'1970-01-02'->strptime<'%Y-%m-%d'> !! 0.0          // 86400.0
```

## 2. `fs`：文件系统

`import { read_text, write_text } from fs`。文件接口写 `fs` 这个资源：查询与读文件 `uses fs`，写与改变目录结构 `uses var fs`。对 `fs` 的访问按书写顺序；写随所在的函数体或分支执行，读只在结果被用到或写在 `sync` 块里时才执行。相对路径从工作目录（`env::get_cwd`）起算。文件系统可以拒绝的（没有这个文件、权限、磁盘满）是错误值，其种类说明原因；错误的实参（负数的大小）是故障。

路径在读时是被处理的数据（`'notes.txt'->read_text`），在写时是写者的配置（`text->write_text<'out/log.txt'>`），所以 `write_text<'out/log.txt'>` 本身就是写那个文件的函数。

错误值的种类：`NotFound`（路径上什么都没有）、`PermissionDenied`、`IOError`（路径是目录、写失败，包括磁盘满，及其他原因）、`EncodingError`（内容不是合法的 UTF-8）、`AlreadyExists`。

### 2.1 读

| 函数 | 资源 | 失败 |
|---|---|---|
| `read_text(path: string) => string!` | `uses fs` | `NotFound`、`PermissionDenied`、`IOError`、`EncodingError` |
| `read_bytes(path: string) => Bytes!` | `uses fs` | `NotFound`、`PermissionDenied`、`IOError` |
| `read_chunk<offset: int, size: int>(path: string) => Bytes!` | `uses fs` | 故障 `InvalidArgument`（`offset` 或 `size` 为负）；错误值同 `read_bytes` |
| `read_lines(path: string) => string!..` | `uses fs` | 每个位置可以是错误值，种类同 `read_text` |

`read_text` 是 `read_bytes` 之后 `bytes::decode`，整个文件的文字。`read_chunk` 从字节偏移 `offset` 起读至多 `size` 字节：到文件尾时不足，在或过文件尾时为空；大文件分段读就是 `offset` 递增的 `read_chunk`。

```camel
let text = 'notes.txt'->read_text !! ''          // 读不到按空文字
let head = 'notes.txt'->read_chunk<0, 16> !! encode('')
let lines = 'notes.txt'->read_lines->collect
```

### 2.2 写

| 函数 | 资源 | 失败 |
|---|---|---|
| `write_text<path: string, via_temp: bool = false>(content: string) => void!` | `uses var fs` | `PermissionDenied`、`IOError` |
| `write_bytes<path: string, via_temp: bool = false>(content: Bytes) => void!` | `uses var fs` | 同上 |
| `append_text<path: string>(content: string) => void!` | `uses var fs` | 同上 |
| `append_bytes<path: string>(content: Bytes) => void!` | `uses var fs` | 同上 |
| `write_lines<path: string>(lines: string.. uses fs) => void!` | `uses var fs` | 同上 |

- `write_*` 整个替换文件内容，文件及其上级目录不存在时创建。`via_temp: true` 时先写同目录下的临时文件再改名覆盖，读者看到的是旧内容或新内容，不会看到写到一半的。
- `append_*` 加到文件末尾，文件及其上级目录不存在时创建。
- `read_lines` 交出按行切开的流：用 `read_text` 读入整个文件后按 `str::lines` 切成行，文件在交出第一行前已经关闭；每个位置可以是错误值，种类同 `read_text`。
- `write_lines` 消费一条流：先建空文件，每读到一行就追加该行和 `\n`（最后一行也有），流写完且数据落盘之后才交出值。
- 文本写出的字节在各平台相同（UTF-8，不转换换行）。
- 这些写没有声明可交换的规律（`unordered`、`idempotent`、`overwriting` 都不满足），所以同一个 `fs` 上的写按书写顺序发生，一次写做完才轮到下一次（`evaluation.cn.md` 第 6.3 节）。

```camel
'done'->write_text<'out/log.txt'>
'one more line\n'->append_text<'out/log.txt'>
encode('abc')->write_bytes<'payload.bin', via_temp: true>
stream(['a', 'b'])->write_lines<'out/lines.txt'>
```

### 2.3 查询

| 函数 | 资源 | 失败 | 含义 |
|---|---|---|---|
| `exists(path: string) => bool` | `uses fs` | 无 | 路径上有没有东西；不能查看的路径（无权搜索的目录）按不存在 |
| `is_file(path: string) => bool` | `uses fs` | 无 | 是否普通文件 |
| `is_dir(path: string) => bool` | `uses fs` | 无 | 是否目录 |
| `file_size(path: string) => int!` | `uses fs` | `NotFound`、`PermissionDenied`、`IOError` | 文件的字节数 |
| `list_dir(path: string) => string[]!` | `uses fs` | `NotFound`、`PermissionDenied`、`IOError`（不是目录） | 目录里各项的名字（不带路径），按名字的字节序；不含 `.` 与 `..` |

### 2.4 创建与删除

| 函数 | 资源 | 失败 | 含义 |
|---|---|---|---|
| `mkdir(path: string) => void!` | `uses var fs` | `AlreadyExists`、`NotFound`（上级目录不存在）、`PermissionDenied`、`IOError` | 建一层目录；上级必须存在，目录必须不存在 |
| `mkdirs(path: string) => void!` | `uses var fs` | `AlreadyExists`（路径上是文件）、`PermissionDenied`、`IOError` | 建目录及缺的上级；已有的目录不算错，可重复调用 |
| `remove(path: string) => void!` | `uses var fs` | `NotFound`、`PermissionDenied`、`IOError`（路径是目录） | 删文件或符号链接；目录（空的也算）是错误，路径不存在是错误而不是静默成功 |
| `remove_dir(path: string) => void!` | `uses var fs` | `NotFound`、`PermissionDenied`、`IOError`（不是目录，或目录非空） | 删一个空目录；不递归 |

## 3. `io`：终端的键盘一侧

`import { input } from io`。写终端是前奏的 `print`、`println`、`eprintln`；本模块是读：已经敲下、尚未读走的内容、按键本身与原始模式。取走输入是改变外界的读，对 `console` 既是读也是写；与 `console` 上别的访问按书写顺序。

| 函数 | 资源 | 失败 | 含义 |
|---|---|---|---|
| `input(prompt: string) => string` | `uses [console, var console]` | 无 | 把提示写到标准输出，读标准输入的一整行，不含行尾 |
| `has_input() => bool` | `uses console` | 无 | 有没有按键在等着读 |
| `get_chars(max: int) => string` | `uses [console, var console]` | 故障 `InvalidArgument`（`max` 为负） | 取走在等着的输入的至多 `max` 个字符，没有时是空文字；按码点计，一个字符整个读出 |
| `get_char() => string?` | `uses [console, var console]` | 无 | 下一个字符，没有时是 `null` |
| `clear_input_buffer() => void` | `uses [console, var console]` | 无 | 丢弃在等着的输入 |
| `set_terminal_raw_mode(enabled: bool) => void!` | `uses var console` | `NotATerminal`（要开而标准输入不是终端：管道、文件）、`IOError` | 开或关原始模式（按键一个个到达、不回显）；关总是成功；程序结束时自动退出原始模式 |

```camel
let name = input('name: ')
let c = get_char() ?? ''
```

## 4. `process`：进程与机器

`import { exit } from process`。时长一律是秒（`float`）；终端属于 `io`，环境属于 `env`，等待属于 `time`。

```camel
export resource process
```

| 函数 | 资源 | 失败 | 含义 |
|---|---|---|---|
| `exit(code: int) => never` | `uses var *` | 无 | 把已缓冲的输出写完、释放外部资源之后以 `code` 结束程序。写完输出、释放资源就是写每一个资源，所以书写在它之前的访问都先做完，不用写 `sync`；它永不返回，所以书写在它之后的访问轮不到执行。类型是底类型 `never`（原则 3.6） |
| `user_name() => string!` | `uses process` | `NotFound`（系统没有这个用户的名字） | 进程所属用户的名字 |
| `cpu_count() => int` | `uses process` | 无 | 硬件线程数，至少 1 |

```camel
if broken then exit(2)
let who = user_name() !! 'unknown'
```

## 5. `env`：环境变量与工作目录

`import { get_env } from env`。两个函数都读资源 `env`，所以调用不会被合并或折叠：变量的值是调用时它的值。

| 函数 | 资源 | 失败 | 含义 |
|---|---|---|---|
| `get_env(name: string) => string?` | `uses env` | 未设置时 `null` | 环境变量的值；设成空文字的给空文字，不是 `null` |
| `get_cwd() => string!` | `uses env` | `NotFound`（工作目录已被删）、`PermissionDenied` | 当前工作目录，相对路径的起点 |

```camel
let home = 'HOME'->get_env ?? ''
```

## 6. `json`：自描述的 JSON

`import { decode, encode } from json`。`Json` 是内容的形状只在运行时才知道的 JSON 值，模块提供这个类型。`Json` 的访问器给出确定类型的值。本模块的函数都是 `pure`。

### 6.1 读入与写出

| 函数 | 失败 | 含义 |
|---|---|---|
| `decode(text: string) => Json!` | `Json!(JsonParseError)`（不是 JSON，消息给出位置与开头）、`Json!(JsonTooDeep)`（嵌套超过 10000 层，消息给出越界括号的行列） | 读出 JSON 文本描述的值 |
| `decode_as::<T>(source: string) => T!`；`decode_as::<T>(source: Json) => T!` | `T!(JsonTypeError)`（JSON 是别的类型，消息给出不符之处的路径）、`T!(JsonParseError)`、`T!(JsonTooDeep)`；故障 `InvalidArgument`（给的 `Json` 里没有文档，即失败的 `Json!` 的槽位） | 直接读成类型 `T`，`T` 中标成 `Json` 的部分接受任何内容。`T` 写在调用处或取自结果去处（`let cfg: Config! = text->decode_as`）。`T` 必须有 JSON 形式（见下），否则调用处编译期拒绝 |
| `encode<indent: int? = null>(value: T) => string` | 故障 `InvalidArgument`（`indent` 为负） | 写成 JSON 文本，默认一行；给了 `indent` 就每层缩进这么多个空格。映射按键序，结构体按类型里字段的次序，所以同一个值给同一段文字。`T` 必须有 JSON 形式 |

**有 JSON 形式的类型**：数值、`bool`、`string`、`null`、`Json`、`T?`（`T` 有则有）；数组、集合是元素的 JSON 数组；元组是各成员的 JSON 数组；结构体与键为 `string` 的映射是 JSON 对象。函数、张量、`T!` 没有。

```camel
[1, 2]->encode                       // '[1,2]'
[1, 2]->encode<indent: 2>            // '[\n  1,\n  2\n]'
decode_as::<Map<string, int>>('{"a": 1}')    // {a: 1}
```

### 6.2 访问器

访问器的被处理值是普通参数，键或下标是 `with` 参数，所以可以链式书写：`decode(text)->get<key: 'port'>->as_int`。

| 函数 | 结果 | 含义 |
|---|---|---|
| `kind(j: Json) => string` | 故障 `InvalidArgument`（`j` 里没有文档） | `'null'`、`'bool'`、`'int'`、`'float'`、`'string'`、`'array'` 或 `'object'` |
| `is_null(j: Json) => bool` | 同 `kind` | 是不是 JSON 的 `null` |
| `get<key: string>(j) => Json?` | 不是对象、没有这个成员或 `j` 本身是 `null` 时为 `null` | 对象的成员 |
| `get<key: int>(j) => Json?` | 不是数组、下标越界或 `j` 本身是 `null` 时为 `null` | 数组的元素 |
| `as_bool(j) => bool?` | 别的种类为 `null` | 持有的 `bool` |
| `as_int(j) => int?` | 别的种类为 `null`（带小数的数不是 `int`） | 持有的整数 |
| `as_float(j) => float?` | 别的种类为 `null` | 持有的数，整数也接受 |
| `as_string(j) => string?` | 别的种类为 `null` | 持有的字符串 |
| `as_array(j) => Json[]?` | 别的种类为 `null` | JSON 数组的元素 |
| `as_object(j) => Map<string, Json>?` | 别的种类为 `null` | JSON 对象的成员，按名字 |

**一个访问器有四种被处理值的形式**：`Json`、`Json?`、`Json!`、`Json?!`，结果依次是 `R?`、`R?`、`R?!`、`R?!`（`R` 是上表给出的 `Json`、`bool`、`int` 等）：缺的部分是 `null`，解析失败的错误值原样沿链传下去，在链尾用一个 `!!` 或 `??` 收尾。错误在最外层，所以先用 `!!` 处理错误、再用 `??` 处理缺失。

```camel
(decode('{"port": 80}')->get<key: 'port'>->as_int ?? 0) !! -1       // 80
(decode('[5, 6]')->get<key: 1>->as_int ?? 0) !! -1                  // 6
```

## 7. `hash`：摘要

`import { sha256 } from hash`。摘要算在字节上，文字的摘要是它 UTF-8 字节的摘要，同一个文字与它的编码在各平台上摘要相同。摘要写成小写十六进制。

| 函数 | 纯度 | 含义 |
|---|---|---|
| `sha256(data: Bytes) => string` | `pure` | SHA-256，64 位小写十六进制 |
| `sha256(text: string) => string` | `pure` | `text` 的 UTF-8 字节的 SHA-256 |

```camel
sha256('abc')    // 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'
```

## 8. `re`：正则表达式

`import { find, find_all, replace } from re`。ECMAScript 语法，作用在字符串上；位置是码点下标（`text[m.start, m.end>` 就是 `m.text`）。被处理的文字是普通参数，模式是 `with` 参数（它决定是哪个函数）。**模式不是正则表达式是调用处遇到的故障 `RegexInvalid`**，与下标越界同类；来自外界的模式先经 `validate`。

```camel
export type Match = { start: int, end: int, text: string, groups: (string?)[] }
```

`start`、`end` 是码点下标（不含 `end`）；`groups` 按左括号的次序给出捕获组，没有参与匹配的组是 `null`。

| 函数 | 纯度 | 失败 | 含义 |
|---|---|---|---|
| `validate(pattern: string) => string!` | `pure` | `string!(RegexInvalid)` | 模式本身（当它是正则表达式时） |
| `find<pattern: string, start: int = 0>(text: string) => Match?` | `pure` | 故障 `RegexInvalid`；没有匹配为 `null` | 从 `start` 起第一个匹配 |
| `has_match<pattern: string>(text: string) => bool` | `pure` | 故障 `RegexInvalid` | 文字中任何位置匹配与否 |
| `find_all<pattern: string>(text: string) => Match[]` | `pure` | 故障 `RegexInvalid` | 从左到右不重叠的全部匹配；空匹配之后搜索前进一个码点 |
| `replace_with<pattern: string, by: (m: Match) => string>(text: string) => string` | `pure`（`by` 为纯时） | 故障 `RegexInvalid` | 每个匹配换成 `by` 对它算出的文字 |
| `replace<pattern: string, new: string>(text: string) => string` | `pure` | 故障 `RegexInvalid` | 每个匹配换成文字 `new`，`new` 按字面取 |
| `split<pattern: string>(text: string) => string[]` | `pure` | 故障 `RegexInvalid` | 匹配之间的各段；没有匹配时是一段，即整个文字 |

```camel
'room 42'->find<'[0-9]+', 6> != null                      // true
'a1b22'->find_all<'[0-9]+'>->map<func (m: Match) => string { m.text }>    // ['1', '22']
'a1b22'->replace<'[0-9]+', '#'>                           // 'a#b#'
'a1b22c'->split<'[0-9]+'>                                 // ['a', 'b', 'c']
```

## 9. `state`：`T&`

`import { ref, get, set } from state`。`T&` 是句柄类型：一份状态，和指向它的引用（句柄）。句柄是值，闭包可以捕获它、在造它的调用返回之后继续持有；两个句柄指向同一份状态时读到同一个内容。语言里没有被闭包捕获的 `var`，要在调用之外保留的状态就用引用（原则 3.5）。

- **每个值一个资源**：两次 `ref` 造的是两份状态，两者上的操作之间没有顺序，除非写在同一个 `sync` 块里；同一个引用上的操作按书写顺序。
- **内容是任何不含引用的类型**：引用的状态里不放引用——直接放、放进含引用的值、放捕获了引用的闭包都不行——因为状态靠数指向它们的句柄回收，互相装着句柄的状态计数永远不归零。在声明与写入处逐层检查：类型本身、字段、元素、变体的数据、函数的形参与结果、闭包的捕获，拒绝时报编译错误；被拒的例子与改写法见 `evaluation.cn.md` 第 7 节。值里含引用照常可以，只是不能存进另一份引用的状态。
- 不逃出函数、没有读者的引用的写不计入写的次数，可以删。被求导的函数里自己创建的引用可以求导；函数之外也持有的引用带诊断拒绝。
- 引用之间不比较，不能复制成第二份状态。

| 函数 | 资源 | 含义 |
|---|---|---|
| `ref::<T>(v: T) => T&` | 无 | 新状态，装着 `v`，交回引用；是一个新的资源 |
| `get::<T>(r: T&) => T` | `uses r` | 状态的内容；读不会失败（引用只经 `ref(v)` 造出，状态总有值） |
| `set::<T>(r: T&, v: T) => T` | `uses var r`，写的规律 `overwriting` | 把 `v` 写进状态，交回 `v`；引用本身不换 |
| `update::<T>(r: T&, f: (x: T) => T) => T` | `uses [r, var r]`（读、调用 `f`、写三步） | 把 `f(内容)` 写进状态，交回新内容。**不是原子的**：`each` 的各轮同时更新一份状态会丢更新 |
| `fetch_add::<T>(r: T&, n: T) => T` | `uses [r, var r]`，原子 | 内容加 `n`，交回加之前的内容。`T` 是整数或浮点；整数溢出回绕，与 `+` 相同 |
| `set_if_null::<T>(r: T?&, v: T) => bool` | `uses [r, var r]`，原子 | 内容是 `null` 时写入 `v`，交回有没有写；几个调用争一份空状态，恰有一个交回 `true`，状态保留那一个的值 |
| `compare_and_set::<T>(r: T&, expected: T, new: T) => bool` | `uses [r, var r]`，原子 | 内容按 `==` 等于 `expected` 时换成 `new`，交回有没有换。读、算、写循环到它交回 `true` 就不丢更新。`T` 是数值、`bool` 或 `string`，其他类型在调用处编译期拒绝 |

三个原子操作各自在一次访问里完成读与写，只收值，不收函数。原子操作在同一函数里与别的访问按书写顺序；在 `each` 的不同轮之间，一个原子操作与自己不冲突，当且仅当它与自己可交换、且交回值不依赖资源此前的状态或没有被用到（`evaluation.cn.md` 第 9 节）。几次访问要连成一个整体用 `do atomic`。

```camel
let count = ref(0)
each for x in xs do fetch_add(count, 1)          // 不会丢
let first = ref::<int?>(null)
set_if_null(first, 7)                            // true：这一次写进去了
let ok = compare_and_set(count, 3, 4)            // 内容是 3 才换成 4
```

## 10. `debug`：观察通道

`import { print } from debug`，调用写 `debug::print(x)`。调试观察是写在程序自己的输出之外的：程序的输出是前奏的 `print`、`println`（写 `console`，交回 `void`），观察是 `debug::print`（写 `debug::channel`，交回被观察的值）。

```camel
export resource channel observed
```

`debug::channel` 是 `observed` 资源：只有写，写满足擦除。语义上这次写什么都没做：不进任何函数的资源集、不产生顺序、不影响 `pure`，差分比较输出时不比它；实现上它是调试者要看的输出，挂在出口 `GATE` 上，遍可以挪动它、不能删除或把两次合成一次。它是被动的：只在所在区域本来就要执行、值输入都已算出时才执行，从不使一个计算被执行。它与 `console` 上的输出之间没有先后保证。`observed` 不能被读。

| 函数 | 资源 | 含义 |
|---|---|---|
| `print::<T>(x: T) => T` | 写 `debug::channel` | 把 `x` 与调用所在的位置（`[文件:行]`）写到标准错误，交回 `x`；位置由编译器填，程序不写 |
| `print<fmt: string>(x: T) => T` | 写 `debug::channel` | 同上，值按格式说明写出 |
| `print::<T>(s: T..) => T..` | 写 `debug::channel` | 观察一条流：消费者每拉一个元素就写一个，原样交下去，不收集 |

- 因为交回 `x`，所以能串在管道里：`x->debug::print->f`，写在纯函数里也不改变函数的类型。
- 格式化失败不改变程序的任何结果：往观察通道写一行说明，值照原样交回，不产生故障。
- 求导时它是恒等；批处理下打印整批的值。
- 数组实参取值形式，整个数组写一次。

```camel
let y = x->debug::print->f
stream([1, 2])->debug::print->collect     // 写出 1 与 2，结果 [1, 2]
```

## 11. `this`

`import { zen } from this`。

| 函数 | 纯度 | 含义 |
|---|---|---|
| `zen() => string` | `pure` | Camel 之禅的文字，来自仓库里的 `ZEN` 文件，内建进模块 |

## 12. `graph`：读图与改图

图操作只写在两处：规则、`edit`（`graph.cn.md` 第 5 节）。本模块是它们用的接口：句柄类型、读图的查询与改图的算子。图与节点是不可变的值；读图是普通的函数调用，`edit` 在草稿上改并交出新函数，原函数不变。`import { nodes, replace } from graph`。

### 12.1 句柄与资源

- 句柄类型：`Graph`、`Node<T>`（不带实参的 `Node` 是值类型未知的节点；`Value` 是它的别名）、`Region`、`TypeRef`、`Op`、`Tag`、`NodeKind`、`RegionKind`、`Effects`；`Draft<F>` 是 `edit` 块为类型 `F` 的函数打开的草稿，可以像 `Graph` 一样读与改。同一个函数的图里的句柄之间用 `==`、`!=` 比较。
- **草稿与它的派生引用出不了块**：不能作为块的值、存到块外，或被离开块的闭包带走。
- **图内部的身份不出作用域，块外读图只交出事实**：`Node<T>`（规则形参）与 `edit` 里的 `Node of Graph` 是同一个作用域内的节点身份类型，`T` 是它交出的值的类型；节点、区域、匹配只活在规则与 `edit` 块里。块外读图仍是带 `uses graph` 的普通函数调用、不要块，收函数值，交回普通的值——算子名、形状、个数、效应、可否自由安排等事实，不带节点身份（下表中收 `Graph` 或函数值、交回数、布尔、文字的查询：`size`、`recursive`、`effects`、`name` 等）；返回节点或匹配的查询（`nodes`、`inputs`、`users`、`matches` 等）只在块里与规则里用，作用在块的草稿上。`graph` 是只读资源，下面的查询都是 `uses graph`（推出，调用处一般不写）；读图不产生顺序、不影响 `pure`，只在类型里标出"结果取决于函数怎么写"。**读拼写**（创建编号、名字、源码位置、显示文本）是对只读资源 `spelling` 的访问，下表标作 `uses spelling`。
- 默认的查询按规范顺序给出，规范顺序只由图的结构定出，与节点的创建顺序无关。

```camel
export resource graph readonly
export resource spelling readonly
export type Interval<T> = { lo: T, hi: T }
```

### 12.2 根查询

| 函数 | 含义 |
|---|---|
| `nodes(d: Graph) => Node[]` | 图的全部节点，规范顺序（从出口与各区域的外部访问沿数据边与同步边按端口顺序走，其余让编号表最小）；只在出口可达之外的纯计算排在可达的之后 |
| `nodes_before_edits(d) => Node[]` | 草稿打开时那张图的节点，按那张图的规范顺序 |
| `graphs(d) => Graph[]` | 草稿里的全部图，`d` 在内：这个函数直接或间接调用的每一张图 |
| `params(d) => Node[]` | 参数端口，按声明的次序 |
| `exit(d) => Node?` | 图交出值的节点；交出 `void` 的图没有这样的节点，给出 `null` |
| `size(g: Graph) => int` | 图的节点数（整个函数体） |
| `recursive(g: Graph) => bool`；`recursive(n: Node) => bool` | 图（或调用、函数节点的被调函数的图）能不能到达它自己 |
| `effects(g) => Effects` | 运行一次这张图除了算出值还做什么（外部访问、写变量等） |
| `name(g) => string` | 图的名字，`uses spelling` |
| `creation_id(h) => int` | 图、节点或算子创建时的编号，`uses spelling`；`id(n: Node) => int` 是节点在 `nodes` 给出的次序里的规范编号，草稿里的节点没有规范顺序，问它是错误 |

### 12.3 节点查询

**连接**

| 函数 | 含义 |
|---|---|
| `inputs(n) => Node[]` | 以普通输入取其值的节点，按端口顺序 |
| `with_inputs(n) => Node[]` | 以 `with` 输入取其值的节点 |
| `sync_inputs(n) => Node[]` | 因同步块连成一条链而必须先于 `n` 的节点 |
| `order_inputs(n) => Node[]` | 因用同一资源而必须先于 `n` 的节点（顺序边） |
| `users(n) => Node[]` | 以任何种类的输入读 `n` 的节点，每个一次 |
| `value_users(n) => Node[]` | 读 `n` 的值的节点（普通或 `with` 输入） |
| `reaches(a, b) => bool` | `b` 是不是由 `a` 算出：有没有一条从 `a` 到 `b` 的路径 |
| `ungated(n) => Node` | 穿过 `GATE` 链之后传下去的值 |
| `alive(n) => bool` | `n` 还在不在它的图里（草稿里替换或删除了的节点已不在） |

**种类、算子与类型**

| 函数 | 含义 |
|---|---|
| `kind(n) => NodeKind` | 节点的种类 |
| `op(n) => Op?` | 运算节点的算子，别的节点是 `null`；`op_name(o: Op) => string` 是算子的 URI |
| `type_of(n) => TypeRef?`；`type_name(t) => string` | 节点值的类型；类型按程序的写法 |
| `callee(n) => Graph?` | 调用或函数节点命名的图，别的是 `null` |
| `sequence_use(n: Node) => string`；`sequence_use::<F>(f: F) => string` | 读一个读者向序列要什么：`last`、`last_or`、`count`、`first` 或 `none`。无体算子按算子声明回答，函数值和调用按其图所属程序的 `core.sequenceUse` 事实回答，不看读者的名字 |
| `subscript_form(n: Node) => string` | 节点的算子是哪一种下标形：`index` 是 `t[i]`，`slice` 是 `t[a..b:s]`，`range` 是 `range(a, b, s)`，别的节点和没有声明形的算子都是 `none`。形是算子的声明，从算子记录读，不看样子拼名字 |
| `is_constant(n) => bool`；`constant::<T>(n) => T?` | 是不是常量；常量的值（数、`bool`、字符串），不是常量为 `null` |
| `constant_bytes(n) => int`；`bit_pattern(n) => int?` | 常量的字节数；标量浮点常量的位模式 |
| `region_of(n) => Region`；`region_kind(r) => RegionKind`；`region_parent(r) => Region?` | 节点所在的最内层区域；区域的种类（`Root`、`Arm`、`LoopCond`、`LoopBody` 等）；上一层区域，函数体（区域 0）是 `null` |
| `control_regions(n) => int[]` | 节点所处的控制区域的编号，升序 |
| `shape_text(n) => string?`；`shape_dims(n) => (int?)[]?` | 值的形状（文字，或各维的数值长度，未知的维是 `null`） |
| `range::<T>(n: Node<T>) => Interval<T>`；`range(n: Node<Range>) => Interval<int>` | 标量值的区间（`T` 为 `int`、`i32`、`float`、`f32`）；`Range` 值命名的整数区间 |
| `permissions(n) => int`；`tags(n) => string[]` | 程序授予节点的数值许可（位集）；节点上写着的属性文字，按属性名的次序 |
| `relative_cost(n) => float` | 节点跑一次的相对代价，只算它自己 |
| `show(n) => string` | 一行文字：编号、种类、算子、类型，`uses spelling` |
| `origin(n) => int` | 节点的源码来源编号，不知道时 0，`uses spelling` |

**算子的性质**（遍据此决定能对一个节点做什么）

| 函数 | 含义 |
|---|---|
| `is_pure(n)` | 是不是算子声明为纯的运算节点 |
| `may_be_recomputed(n)` | 遍能不能自己算出它的值、把它当值 |
| `may_be_rearranged(n)` | 遍能不能把它放到任何位置：丢掉、挪动、与相同的合并 |
| `may_fault(n)` | 运行它会不会在写出的位置产生故障 |
| `fresh_result(n)` | 算子是否把结果只交给持有者，作为程序可以原地改的存储 |
| `is_anchor(n)` | 是不是图的锚点（出口、输出、返回，或分支臂的末端） |
| `is_written_slot(n)`、`reads_written_slot(n)` | 值是否可被原地写（传给 `var` 形参）；读两次是否可能读到两个值 |
| `attributes_merge(a, b)` | 两个节点的属性能否合成一个 |
| `foldable(n)` | 是不是遍可以换成常量的纯运算 |

以上都返回 `bool`。

**声明与标签**

| 函数 | 含义 |
|---|---|
| `declaration_tags(g: Graph) => Tag[]`；`declaration_tags(n: Node) => Tag[]` | 函数声明上写的标签；对调用或函数节点是被调函数的标签 |
| `tag_name(t) => string`；`tag_graphs(t) => Graph[]` | 标签的名字（`jvp`、`vjp`）；标签的实参命名的图，按写的次序 |
| `rule_of(g: Graph, name: string) => Graph?` | 声明为变换 `name`（`jvp`、`transpose`、`vjp`）写的规则，没有为 `null` |

### 12.4 改图的算子

只在 `edit` 块里使用，作用在块的草稿上；一块里任何一步失败整份放弃，块尾提交，提交检查见 `graph.cn.md` 第 5.4 节。

| 函数 | 含义 | 失败 |
|---|---|---|
| `replace(old: Node, new: Node) => void` | 把同一张图里的 `new` 放到 `old` 的位置，`old` 被移除；只改接读者，`new` 上游对 `old` 的读不改接 | 提交检查失败时整块失败 |
| `erase(n: Node) => void` | 删去没人读它的值的节点 | 有人读，或要删的是出口等锚点：整块失败 |
| `eval(n: Node) => Node?` | 对常量实参求值纯算子，交出持有结果的节点；不能求则 `null` | 无 |
| `order(before: Node, after: Node) => void` | 加一条顺序：两者都执行时 `before` 先于 `after` | 成环时整块失败 |
| `inline::<G>(at: Node, fn: G, ...args) => Node` | 把函数值 `fn` 的体拼进 `at` 所在的区域，交出代表结果的节点 | 同上 |
| `inline_call(at: Node) => Node` | 展开调用 `at`：把它命名的函数的体拼进来 | 同上 |
| `callee_is_self(at: Node) => bool` | 调用 `at` 是不是命名被编辑的图自己（递归调用） | 无 |
| `outline(ns: Node[]) => Node` | 把一组节点收成一个函数，原处放一个对它的调用，交出调用节点 | 同上 |
| `fuse(consumer: Node) => Node?` | 把 for 循环与作为它迭代空间的流式循环融合；不能融合为 `null` | 无 |
| `add_param(like: Node) => Node` | 给草稿的图加一个形参，交出端口节点 | 同上 |
| `add_constant::<T>(g: Graph, value: T) => Node` | 把一个值（数、`bool`、字符串）加进图的静态值，交出持有它的节点 | 同上 |
| `merge_attributes(kept: Node, other: Node) => bool` | 遍要把两个节点合成一个时合并它们的属性，`kept` 保留；能合并交回 `true` | 无 |

- 带多种写法的函数上，只能添写法、并类、去掉多余写法；删值、新增访问、删写、改接别处、加顺序在那里没有定义，当场失败，提示先 `extract`。
- **对外部访问只能点名删除**：由所在区域出口的 `GATE` 用到，清理碰不到。

### 12.5 比较两个函数

`check_pass_boundary::<F>(before: F, after: F) => F!`：显式地比较遍前后的两个函数，查资源与访问的先后是否保持，保持则交回 `after`，不保持是错误值。提交检查只管图是否良构、效应是否在声明之内、冲突是否有序；遍保持了什么由这个比较或库自己的契约检查。

## 13. `rewrite`：重写引擎与它的记录

`import { rewrite, saturate, extract, fixpoint, optional, first } from rewrite`。**遍是函数 `(f: F) => F!`**，规则集与选项是 `with` 参数；规则集是普通的 `Rule[]`，一律显式交出（`f->rewrite<rules>`），写下一条规则、导入一个模块都不改变任何遍做什么。`rewrite`、`run`、`saturate`、`extract` 与 C++ 写的优化遍共用一个重写核心。失败的规则（左边匹配不上、`when` 为假、右边实例化不出来）是这一处不适用，不是遍失败；`why_not` 说出原因。`seq` 不在 `rewrite` 模块里：它只在 `rules` 模块里，按规则集阶段调度（见 13.3.1）。

```camel
export func simplify::<F>(p: F) => F! when is_function::<F>() { return p->rewrite<[sub_self, fold_scales]> }
```

### 13.1 类型

| 类型 | 含义 |
|---|---|
| `Rule` | 规则，一个值，引擎对函数施加它；`rule` 声明（`graph.cn.md` 第 3 节）定义它 |
| `Run<F>` | `{ result: F, rewrites: int, rounds: int, visited: int, erased: int, fixpoint: bool, seconds: float, proof: Proof? }`：一次施加产出的函数、用了几次改写、几轮（最后一轮什么都没改即到不动点）、匹配器访问了几个节点、因没人读而删了几个、最后一轮是否到不动点、用时（秒）；`proof` 是请求了记录时的归因记录，否则 `null` |
| `Proof` | 在给定规则与所选守卫之下的推导记录，不是语义等价的证明 |
| `Verdict` | `enum { Proved, Refuted, Sampled }` |
| `Proposition` | `enum { Equality, RealEquality, ErrorBound }`：不需要许可的规则是 `Equality`；要了 `reassociate` 或 `contract` 的是 `RealEquality`（实数上相等，特殊值上逐位相等）；要了 `refine_accuracy` 或 `change_precision` 的是 `ErrorBound` |
| `CheckRow` | `{ rule, instance, verdict, proposition, evidence, reason, coverage, detail }`：一条规则（或一个泛型规则的实例）的一行；`evidence` 是 `solver`、`samples <n>`、`counterexample` 或 `none`；`reason` 说明不是反例时为什么是这个判决；`coverage` 说明翻译层把规则读成了什么命题 |
| `CheckReport` | `{ rows: CheckRow[] }`，每条规则或每个实例一行，按规则集的次序 |
| `Match<rule>`、`Match<[rule, …]>` | 规则的形参组成的记录（`root` 是匹配的根，`result` 是实例化后的右边）；多条规则时是各规则一个变体的 `enum` |

### 13.2 遍

| 函数 | 含义 |
|---|---|
| `rewrite<rules, …>(f: F) => F!` | 单向地施加规则到不动点，交出改写后的函数 |
| `saturate<rules, rounds: int = 6, strict, protect_order, protect_faults, ordered>(f: F) => F!` | 连重排的规则一起用，至多 `rounds` 轮，交出带着找到的全部写法的函数；`extract` 从中挑 |
| `extract<cost: (n: Node) => float>(f: F) => F!` | 为每个有几种写法的值挑总代价最小的一种；总代价是所选的每个可达节点的价格之和，每个节点计一次（读了两次的值只计一次）。`cost` 读节点的算子、操作数的形状与算子记录，不按名字判 |
| `run<rules, rounds: int = 16, strict, explain: bool = false, protect_order, protect_faults, ordered, by>(f: F) => Run<F>!` | 即 `rewrite`，把轮数与代价显式带出来 |

**共同的选项**（`with` 参数）：

- `strict: bool = false`：只用逐位成立的浮点规则。
- `protect_order: bool = true`：守住"位置不由程序丢弃"的计算（带顺序边、有东西在等它、值被原地写的）。
- `protect_faults: bool = true`：守住可能出故障的计算，不做局部删除。两者都不决定外部访问或活过调用的变量的最终写能否删：这些由图持有，任何选择都不能删它们（原则 11.1）。
- `ordered: bool = false`：嵌套模式节点都保持位置，条件失败也不触发操作数交换；默认还会找声明过的可交换与精确可结合的另一种写法。
- 这些选项不关掉结构检查，也不证明整个程序等价。

**`rewrite` 另有**：

- `score`、`charge`、`key`、`budget`：候选在实例化右边之后度量，`score` 按值降序排候选（默认相等），`charge` 是它花的预算（默认 1），`key` 相同的候选只在第一个被选时花预算（默认各用各的），`budget` 是各轮合计的预算（`-1` 不限）。预算只计轮数与节点数，不提供按时间截断；用完交回已达到的状态，不报错。
- `by: (n: Node) => float`：同一个根上不同规则碰撞、每个候选只添一种写法时，按结果的总价比（每个可达节点计一次），价相同取靠前的规范形式；没有 `by` 的碰撞是错误。
- `at: Match<rules>[]`：只在 `matches` 取出的这些根上改写，按匹配的规范顺序；已被前面的施加改掉的匹配跳过；匹配只活在 `edit` 块里、出不了块，所以 `at` 只在同一个块里用，不会把一版上的匹配用到另一版上；空集什么都不施加，交回原函数。

`run` 的 `explain: true` 打开归因记录，之后 `explain`、`explain_all`、`why_not` 才能读它；不要求时不付任何代价。

**失败**：`F!(RuleInvalid)`（规则编不过）、`F!(RuleTwoWay)`（规则被用在它不允许的方向上）。

```camel
let f = func (x: int) => int { x + 0 }
let g = f->rewrite<[int_add_zero]> !! f             // g(3) 是 3
let s = f->saturate<[int_add_zero], rounds: 20> !! f
let h = s->extract<size_cost> !! s
```

### 13.3 在块里挑与施加

| 函数 | 含义 |
|---|---|
| `matches<rules: Rule[]>(d: Graph) => Match<rules>[]`；`matches<rules: Rule>(d)` | 草稿 `d` 里规则的全部匹配，每个带根与绑定，按根的规范顺序、再按绑定排；值里是块的句柄（图内部的身份），出不了块，交给同一个块里的 `rewrite<rules, at: …>` |
| `apply<rules: Rule[]>(n: Node) => bool`；`apply<rules: Rule[], by: (n: Node) => float>(n)`；`apply<rules: Rule>(n)` | 在 `edit` 块的节点 `n`（它当前的写法）上把规则施加一次，交回是否生效；取第一个有效的规范候选的第一个绑定；碰撞由 `by` 定，没有 `by` 而有几种添加的写法是错误；不匹配、条件为假、或施加被拒绝时草稿不变，交回 `false` |

### 13.3.1 策略组合子

策略就是遍，组合子是普通的高阶函数：参数是遍，交回遍；写法见 `graph-editing/application.cn.md` 第 8 节。`seq` 不是这样的组合子：它是 `rules` 模块里按规则集阶段调度的函数，保留它自己的 `Rule[][]` 签名；`rules::first` 与这里的策略 `first` 同名，但一个是规则集调度，一个是遍的组合子。

| 函数 | 含义 |
|---|---|
| `seq<stages: Rule[][], rounds: int = 16, strict: bool = false>(f: F) => Run<F>!`（`rules` 模块） | 规则集的阶段依次各做至多 `rounds` 轮、每阶段到不动点；一个阶段失败则整个序列失败；交回 `Run` |
| `fixpoint<t, n: int>(f: F) => F!` | 反复执行 `t` 直到图不再变化，至多 `n` 轮 |
| `optional<t>(f: F) => F!` | 匹配就用、不匹配原样交回：`t` 成功就交回它的结果，失败（错误值）就交回 `f` |
| `first<t1, t2>(f: F) => F!` | 先试 `t1`，失败再试 `t2`；这里的 `first` 是遍的组合子，`rules::first` 是规则集调度 |
| `within<pred: (n: Node) => bool, t>(f: F) => F!` | `t` 只作用于满足 `pred` 的节点所在的区域 |

```camel
import { simplify } from rules
let f = func (x: int) => int { x + 0 }
let atomic = f->fixpoint<simplify, 8>
let kept = f->optional<simplify>
let retried = f->first<simplify, simplify>
```

### 13.4 检验

```camel
rules->check<samples: int = 100, seed: int = 0>() => CheckReport
rules->check<samples, seed>(over: F) => CheckReport          // over 是函数，其图里出现的类型也被检验
check_text(r: CheckReport) => string
```

用 `seed` 抽样检验规则：每行有实例、判决、命题、证据或原因。**判决只有 `proved`、`refuted`、`sampled`**；没有求解器的构建只给 `sampled` 与 `refuted`，从不给 `proved`。一条规则的样本流跟着规则的身份（名字与实例的类型元组），不跟它在 `rules` 里的位置，所以同一条规则在任何调用里抽到同样的样本。泛型规则在算子组登记过的类型上检验。检验不了的规则不给判决，写"未检验（原因）"，不得入库；`refuted` 的规则不得留在库里。`check_text` 把报告按固定格式写成每行一个的文字。`coverage_table`（`let` 值，`string`）是翻译层覆盖范围的文字：它翻译的宽度（`int`、`i32`）、列在设计里但尚未翻译的（`float`、`f32`、`bf16`、`f16`）、它翻译的算子、整数除法与取余怎么办，以及规则的条件还不是前提。

### 13.5 读一次施加

这些函数读 `run` 的结果，且在 `explain: true` 时才有数据；否则交回 `NoAttribution`。

| 函数 | 失败 | 含义 |
|---|---|---|
| `explain<a: Node, b: Node>(r: Run<F>) => Proof!` | `NoAttribution`；`InvalidArgument`（别的函数的值）；`NoChain`（没有改写把两者连起来） | 连接 `a`、`b` 的最短改写链 `a ~> … ~> b`：只这条链，每行点名规则与是否倒着用；等长的几条按改写发生的次序都写 |
| `explain_all(r: Run<F>) => Proof!` | `NoAttribution`；`InvalidArgument` | 这次施加做的每一次改写，按次序，每条点名规则、轮次、图、匹配的、产出的、被删的节点 |
| `why_not<rule: Rule, v: Node>(r: Run<F>) => string!` | `NoAttribution`；`InvalidArgument` | 规则为什么没在 `v` 触发：左边第一处匹配不上的位置、模式要的值与程序里的值；缺的许可；或条件为假与它读到的值。触发了的就这么说 |

### 13.6 读规则

| 函数 | 含义 |
|---|---|
| `rule_name(r: Rule) => string` | 规则的名字 |
| `rule_two_way(r: Rule) => bool` | 是否也能从右往左用 |
| `rule_needs(r: Rule) => int` | 它要先有几次改写才能触发 |
| `rule_consts(r: Rule) => int` | 它给函数加几个常量 |

## 14. `transforms` 与 `autodiff`：程序变换

变换是"函数到函数的函数"：接收一个函数值，交出新函数，类型随之改变；原函数不变。三个图算子 `reinterp`、`split`、`transpose` 各处理一次调用、分支、循环、闭包与效应，`grad`、`vjp`、`jvp`、`vmap` 是库里用 Camel 写的、建在它们之上的组合（原则 12.1；设计见 `docs/design/transforms/`）。变换标 `#macro`：参数在图上已可用时由 `std::macro` 提前做，否则在求值时做；同一个变换配同一个规则集作用在同一张图上只做一次，交出的函数只执行那张已建好的图。调用三个图算子是对只读资源 `graph` 的一次访问。

变换与调用分两步写：`let step = with_grad(loss)`，循环里 `step<m>(x, y)`。

### 14.1 图算子

`import { reinterp, split, transpose } from transforms`。

| 函数 | 含义 | 拒绝 |
|---|---|---|
| `reinterp<H>(f: F)` | 把 `f` 里每个原语换成规则集 `H` 给它的含义，结构节点照原形递归（顺向映射）；类型由 `H` 的 `Lift` 给出 | 原语在 `H` 里没有规则；同一规则集里同一个原语有两条规则（定义处编译错误） |
| `split(f: F)` | 拆成"现在能算的"与"读残差的"两半：前一半 `x ↦ (y, lin)`，`lin` 是后一半捕获了这次调用的残差后的闭包，类型里没有残差。后一半读到的前一半的值都作为残差越过切口，只有贴了 `#recompute` 的地方重算 | 函数值的实参在变换时代码未知；函数之外也持有的引用 |
| `transpose(f: F) => Transpose<F>` | 把对输入线性的函数反过来：交出的函数接结果的余切，答每个参数一份余切（没有切空间的参数没有余切），原函数的每个参数另留一个值端口，排在余切之后 | 没有转置规则的原语（在建图时） |

`Transpose<F>` 等类型只由 `F` 决定，是标准库里用 Camel 写的类型函数。变换出来的函数声明原函数的资源，效应按原顺序恰好执行一次。

### 14.2 求导：`autodiff`

`import { grad, with_grad, vjp, stop_gradient } from autodiff`；`jvp` 与 `vmap` 在 `transforms`（`import { jvp, vmap } from transforms`）。**切空间按类型逐个定**：浮点与复数是它自己的类型；整数、`bool` 是它自己的类型，离散值的导数为零；`string` 与函数没有切空间；结构体、元组每个字段都有时才有，是各字段的切空间组成的同样结构；数组是元素的切空间组成的同形数组。**给用户的梯度与参数同型**：参数树里的整数计数器得到同类型的零。

| 函数 | 结果类型 | 含义 |
|---|---|---|
| `jvp(f: F)` | `Lift<F>` | 前向：接 `f` 的各参数，再接它们各自的切向，答 `(值, 切向)`；`jvp(f)(2.0, 1.0)` 是 `f(2.0)` 连同 `f` 在 2 处沿方向 1 的导数。`with` 参数原样保留，是常量，切向为零 |
| `vjp(f: F)` | `Vjp<F>` | 反向：`vjp(f)<with>(x)` 交出 `(y, pullback)`，`pullback(ct)` 答 `f` 每个普通参数一份余切，次序同 JAX；一个参数的函数也答一元的元组 |
| `grad(f: F)` | `Gradient<F>` | 对 `f` 的**第一个 `with` 参数**（权重）求导，其余 `with` 参数当常量，普通参数是数据；调用写法与 `f` 相同，`grad(loss)<m>(x, y)` 答与 `m` 同型的梯度 |
| `with_grad(f: F)` | `ValueAndGradient<F>` | 一次前向得到 `(值, 梯度)` |
| `grad(f, has_aux: true)`、`with_grad(f, has_aux: true)` | 见下 | 结果是 `(值, aux)` 的函数：只对第一个成员求导，`aux` 原样带回 |
| `stop_gradient::<T>(x: T) => T` | `pure` | 恒等；它的规则说切向为零：值照常往下流，导数在这里截断 |

- `has_aux` 是 `constas has_aux: bool` 参数，它的值决定结果的类型：`grad(f, has_aux: true)` 答 `(梯度, aux)`，`with_grad(f, has_aux: true)` 答 `((值, aux), 梯度)`，次序同 JAX；`false` 就是普通形式。
- `grad` 的种子：结果是浮点标量时为 1；结果是离散值时梯度为零；结果是数组或结构体时没有"那一个"种子，用 `vjp` 自己给余切。
- **拒绝**（编译期，说明原因）：函数没有 `with` 参数；第一个 `with` 参数是 `var`；第一个 `with` 参数没有切空间；`with` 参数写成参数包或是 `constas`；参数树里有 `string` 或函数叶（点出叶子的路径）；依赖参数却没有梯度通道的连续值。
- **对数据求导**：用 lambda 把数据变成第一个 `with` 参数；求导的是 `with` 绑定的那一个，不是某个位置。
- **嵌套**：`grad(grad(f))`、Hessian、`jvp(vjp(f))`、`vmap(grad(f))` 都是普通写法；两层的切向在结构上分开，不会混淆扰动。嵌套 k 层图约增长到 2^k 倍。
- 用重算换内存是标签 `#recompute`（贴在函数声明或块上），不是变换。
- 例：

  ```camel
  let slope = grad(func <w: float>(x: float) { w * x })
  slope<3.0>(2.0)                                           // 2.0
  with_grad(func <w: float>(x: float) { w * x })<3.0>(2.0)  // (6.0, 2.0)
  let (y, pullback) = vjp(func (x: float) { x * x })(3.0)   // y = 9.0；pullback(1.0) 是 (6.0)
  ```

### 14.3 批处理：`vmap`

`import { jvp, vmap } from transforms`。`vmap(f: F) => Vmap<F>`：每个普通参数与结果前面多一维，`with` 参数在各行之间共享（映射数据、共享权重）。常量与捕获的值不带批，在原语处与带批的值相遇时由规则广播。

- 条件不带批的分支：条件原样保留，各臂分别批处理。条件带批：两条臂都纯时两臂都算、逐元素选；任一臂有效应就点名拒绝。
- 循环：先试把各轮互不冲突、又不写资源（或不会故障且已知终止）的 `LOOP` 改成 `EACH`；条件带批时，跑到最慢的一行结束，已结束的行状态不再写回；循环体有效应就点名拒绝。
- 缺规则的原语点名拒绝，从不按猜测批处理。

```camel
let batched = vmap(func (x: f32) { x * 2.0 })
```

### 14.4 用户自己的规则

函数自己的规则贴成声明上的标签：`#jvp(r)`、`#transpose(r)`、`#vjp(r)`（相当于 JAX 的 `custom_jvp`、`custom_vjp`），变换用标签给的规则，不进函数体；只贴了 `#vjp` 的函数只有反向。变换只在显式交给它的规则集里查规则。有函数体的函数不进规则集：变换进入它的函数体。
