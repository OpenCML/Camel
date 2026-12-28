# 第 12 章 · 模块与库

到上一章为止，代码都写在一个文件里。真实的程序要用别人写好的东西：读一个文件、切开一段文本、把结果写成 JSON。这一章讲怎么把代码分到多个文件、标准库里有什么，然后把一个词频统计的小工具写完。

## 一个文件就是一个模块

不需要 `module` 声明：一个 `.cml` 文件就是一个模块，模块名就是文件名，`geometry.cml` 是模块 `geometry`。要让外面看得见，就写 `export`：

```camel
// geometry.cml
import { sqrt } from math

export type Vec = { x: float, y: float }

export func hypot(v: Vec) => float {
    return sqrt(v.x * v.x + v.y * v.y)
}

export func area(w: float, h: float) => float {
    return w * h
}
```

`export` 写在 `func`、`type`、`let` 等声明之前，也可以写成 `export { a, b }` 列出已声明的名字。导出的非泛型函数必须写返回类型：它的签名就是模块的接口，导入方读的是声明，不读函数体。

用它的一侧有几种导入写法：

```camel
import { sqrt, floor } from math     // 只引入列出的名字：sqrt(...)
import { hypot, Vec } from geometry
import geometry                      // 引入模块本身：geometry::area(...)
import geometry as g                 // 起别名：g::area(...)
import { find as str_find } from str // 改名引入，原名在本模块不可见

func main() {
    let v: Vec = { x: 3.0, y: 4.0 }
    println(hypot(v))                 // 5.0
    println(geometry::area(2.0, 5.0)) // 10.0
}
```

- 写模块名限定（`geometry::area`）名字撞车时更安全，读代码的人也不必回头找 `area` 是哪里来的。
- 两个导入带来同名的东西，是编译错误，不会静默取其一。名字的优先级只有一条：局部 > 本模块 > 按名字导入的 > `using namespace` 带来的 > 内建。
- 模块在子目录里时，导入写点分路径：`import nn.layers` 找到 `nn/layers.cml`。
- 导入先在模块自己的目录里找，再找 `-I` 给出的目录和 `CAMEL_PACKAGES` 列出的目录，最后是随 Camel 安装的标准库。查找只看被导入方的位置，不看谁在导入，所以一个库无论被谁导入，都解析到同一个文件。
- 模块可以互相导入：互相导入的一组模块一起编译，函数可以互相调用。

## 模块顶层只有声明

模块顶层写的是声明：函数、类型、顶层的 `let`、命名空间、导入与导出。**导入不执行任何代码。**

- 顶层没有 `var`，顶层的值也不能写外部资源，打印、写文件要放在 `main` 或别的函数里；读可以：`let cfg = fs::read_text('config.json')` 是一个普通的顶层值，有人用到才读。
- 顶层的值按依赖求值，与书写顺序无关，`let area = pi * r * r` 可以写在 `let pi` 之前；只在有人用到、在 `main` 开始之前才算。成环是编译错误。
- 命名空间是名字里的路径：`namespace Config { export let limit = 10 }`，别处写 `模块::Config::limit`。

```camel
// counter.cml
let step = 2
export func bump(n: int) => int { return n + step }

// main.cml
import counter
let step = 1000                      // 与 counter 的 step 无关
func main() => int { return counter::bump(0) }   // 2
```

一个函数用到的顶层值，按"模块 + 名字"绑定，不按名字在调用处查找，所以别人有同名的值也不会顶替它。

只有入口模块的 `main` 是程序的入口；被导入模块里叫 `main` 的函数是普通函数。`main` 可以带参数：`camel tool.cml --arg path=words.txt` 按参数声明的类型读值。

## 标准库就是一套模块

`math`、`str`、`fs`、`json`、`array`、`random`、`time` 等都是随 Camel 发布的模块，写法与你自己写的模块完全一样。这一章用到三个：

- `fs`：`path->read_text` 读一个文本文件（失败是错误值），`text->write_text<path>` 写一个。
- `str`：`split<' '>` 按分隔符切开，`to_lower`、`trim` 整理单词。
- `json`：`encode(value)` 把值写成一行 JSON，`decode(text)` 读一段 JSON，得到自描述的 `Json` 类型；坏的文本是错误值，不是故障。

标准库有几条一致的约定，学会一次处处适用：

- 被处理的值是普通参数，其余是 `with` 参数：`'a,b'->split<','>`、`xs->take<3>`。
- 映射与集合的操作返回新值，不设就地的版本。
- `string` 保证是合法的 UTF-8，下标与长度按码点计；字节序列用 `Bytes`，两者之间显式编码与解码。
- 同样的值写成的文字在各平台上是相同的字节。

用 C++ 写的原生库同样是普通模块：导入它、调用它，与导入 Camel 写的库没有区别。

## 把词频统计写完

读文件、切开、计数、写出，四件事接起来：

```camel
// wordcount.cml
import { read_text } from fs
import { split, to_lower, trim } from str
import { encode } from json

func words_of(text: string) => string[] {
    return text->split<' '>->map<func (w) { to_lower(trim(w)) }>->filter<func (w) { w != '' }>
}

func tally(words: string[]) => Map<string, int> {
    return words->fold<func (acc: Map<string, int>, w: string) => Map<string, int> {
        acc->put<w, (acc[w] ?? 0) + 1>
    }, [] as Map<string, int>>
}

func main(path: string) {
    let words = words_of(path->read_text !! '')
    let counts = tally(words)
    println(len(words))
    println(encode(counts))
}
```

对一份内容是 `The quick brown fox jumps over the lazy dog the fox` 的文本文件（词都以空格隔开），运行：

```bash
camel wordcount.cml --arg path=words.txt
```

```text
11
{"brown":1,"dog":1,"fox":2,"jumps":1,"lazy":1,"over":1,"quick":1,"the":3}
```

读进来、算出来、写出去，三步就是全部。类型、函数、分支、数组、映射、失败处理各就各位之后，剩下的只是把它们接起来。

## 在图上

- 导入是编译期的事：图上没有"模块边界"。用到的函数被解析成调用节点，名字来自哪个文件不影响图的形状。
- `export` 只是可见性，不产生任何运行时的东西。
- 一个编译单位就是一个模块：编一个模块只依赖它自己与它导入的模块；编好的结果可以缓存，命中缓存时输出与诊断和不用缓存完全一样。

## 练习

把工具包成 `tally_file(path: string)`：给它一个路径，它给出词频映射。在 `main` 里再打印不同词的个数和出现最多的词 `the` 的次数。
