# 标准库参考：`tensor`、`nn`、`optim`

本页讲数组数值计算的三个模块：`tensor`（构造、运算、归约、矩阵乘）、`nn`（网络层与损失）、`optim`（优化器），末尾是一个完整的训练循环。全部导出及其签名见 [标准库签名表](camel-for-ai-stdlib-signatures.md)，分层与通用约定见 [stdlib.cn.md](stdlib.cn.md)，求导与批处理见 [stdlib-system.cn.md](stdlib-system.cn.md) 第 14 节。

## 0. 约定

- **没有单独的张量类型**：元素是数值的多维数组就是做计算的对象，类型写 `f32[n, d]`、`f32[...]`（任意秩）。下文说的"数组"都指它。
- **被处理的数组写在圆括号里；`axis`、目标形状、窗口这类配置按表中写法放在尖括号里**：`log_softmax<1>(m)`、`reshape<[n, -1]>(x)`。轴从 0 数起，没有负数轴。
- **元素类型不混用**：两个数组的元素类型必须相同，否则不通过编译，要写转换（`f32(x)`、`f64(x)`）。数字字面量取数组的元素类型；运行时算出来的标量类型不同时同样要转换（`scores * f32(s)`）。
- **广播**：逐元素运算的两个形状从末尾对齐，缺的维与长度为 1 的维展开。
- 运算返回新值。表中的函数除注明者外都是纯的。形状在编译期已知时，不相配在编译期报错；运行时才知道时是故障。

## 1. `tensor`

`import { reshape, softmax, sum, transpose } from tensor`，用到哪个名字导入哪个。

运算符 `+ - * / % ^`、比较与 `@` 直接写符号。`@` 是本模块的矩阵乘，用到它的单位要从 `tensor` 导入。

### 1.1 构造与形状

| 函数 | 结果 | 含义与失败 |
|---|---|---|
| `zeros::<T>(shape)`、`ones::<T>(shape)` | `T[...]` | 全 0、全 1；`shape` 是 `int[]`；元素类型写出来，或由所在位置的类型给出 |
| `full(shape, value)` | `T[...]` | 全部元素是 `value: T`，元素类型随 `value`：`full([2, 2], f32(0.5))` 是 `f32` |
| `eye::<T>(n)` | `T[...]` | n 阶单位阵 |
| `zeros_like(x)`、`ones_like(x)` | 与 `x` 同形同型 | 整数进整数出，`f32` 进 `f32` 出 |
| `one_hot(labels, classes)` | `f32[n, classes]` | `labels` 是一维整数数组；标签越界是故障 `IndexOutOfRange`，`classes` 为负是 `InvalidArgument` |
| `load_npy::<T>(path)` | `T[...]` | 读 `.npy`，`uses fs`；`T` 是 `f32`、`f64`、`i32`、`i64`、`bool`；文件缺失、损坏或元素类型不是 `T` 是故障 `RuntimeError` |
| `save_npy(x, path)` | `void` | 写 `.npy`，覆盖原文件，`uses var fs`；写不成是故障 `RuntimeError` |
| `shape(x)` | `int[]` | 各维长度 |
| `numel(x)` | `int` | 元素个数 |
| `dim<axis>(x)` | `int` | 一维的长度；轴越界是故障 `InvalidArgument` |
| `reshape<s>(x)` | 形状 `s` | 元素按行优先顺序不变；`s` 里可以有一个 `-1`，由元素个数补出；个数不符是失败 |
| `transpose(x)` | 交换最后两轴 | 一维数组变成列 |
| `permute<perm>(x)` | 按 `perm` 重排各轴 | `permute<[0, 2, 1, 3]>(x)` |
| `unsqueeze<axis>(x)` | 在 `axis` 处插入长度 1 的轴 | |
| `concat<axis>(a, b)` | 沿 `axis` 拼接 | 其余各维与元素类型要相同 |

切片用下标语法，沿轴切片也可以用前奏的 `slice(x, axis, start, end, step)`。

```camel
import { dim, ones, reshape, shape, transpose, zeros } from tensor

func main() sync {
    let x = reshape<[2, 3]>(f32(to_array(0 .. 6)))
    println(shape(transpose(x)))                   // [3, 2]
    println(reshape<[3, -1]>(x))
    println(dim<1>(x))                             // 3
    println(zeros::<f32>([2]) + ones::<f32>([2]))  // [1.0, 1.0]
}
```

### 1.2 逐元素

| 函数 | 元素类型 | 含义 |
|---|---|---|
| `add`、`subtract`、`multiply`、`divide`、`mod`、`pow`（即 `+ - * / % ^`） | 两边相同，结果同型 | 按广播逐元素；一边可以是标量 |
| `neg(x)`、`abs(x)`、`relu(x)` | 结果同型 | `relu` 是与 0 取大 |
| `exp`、`log`、`sqrt`、`rsqrt`、`sigmoid`、`tanh`、`gelu`、`erf`、`erfc` | `f32` 得 `f32`，`f64` 得 `f64`，整数得 `f32` | `rsqrt` 是平方根的倒数；定义域外按 IEEE 得 NaN 或无穷 |
| `maximum(a, b)`、`minimum(a, b)` | 两边相同 | 逐元素取大、取小，NaN 传播 |
| `where(cond, a, b)` | `a`、`b` 相同 | `cond` 是 `bool` 数组，真处取 `a`，假处取 `b`，三者广播 |
| `<`、`>`、`<=`、`>=`、`===`、`!==` | 两边相同，结果是 `bool` 数组 | 函数名是 `lt`、`gt`、`le`、`ge`、`strict_eq`、`strict_neq` |
| `!mask`（`not`） | `bool` | 逐元素取反 |

`==` 比较整个数组，交出一个 `bool`；逐元素相等写 `===`。

### 1.3 归约

| 函数 | 结果 | 含义与失败 |
|---|---|---|
| `sum(x)`、`mean(x)`、`max(x)`、`min(x)` | 元素类型的一个数 | 全部元素归约；要 `float` 写 `float(sum(x))` |
| `sum<axis>(x)`、`mean<axis>(x)`、`max<axis>(x)`、`min<axis>(x)` | 去掉该轴 | 写 `sum<axis, true>(x)` 则保留该轴、长度为 1 |
| `argmax(x)`、`argmin(x)` | `int` | 行优先顺序里的位置，并列取靠前的 |
| `argmax<axis>(x)`、`argmin<axis>(x)` | `int64` 数组 | 沿轴的位置 |

轴越界是故障 `RuntimeError`。`sum` 作用于零个元素得 0；其余几个作用于零个元素是故障 `InvalidArgument`。

```camel
import { argmax, mean, sum } from tensor

func main() sync {
    let x = [[1.0, 2.0], [3.0, 4.0]] as f32[2, 2]
    println(sum<0>(x))        // [4.0, 6.0]
    println(mean<1, true>(x)) // [[1.5], [3.5]]
    println(argmax<1>(x))     // [1, 1]
}
```

### 1.4 矩阵与线性

| 函数 | 结果 | 含义与失败 |
|---|---|---|
| `a @ b`、`matmul(a, b)` | 矩阵积 | 两边同为 `f32` 或同为 `f64`。形状规则同 NumPy：`[m, k] @ [k, n]` 得 `[m, n]`；一维操作数当行或列，结果里去掉那一维；更前面的维是批维，按广播对齐。内维不等是故障 `DimensionMismatch` |
| `linear(x, w)`、`linear(x, w, b)` | `x @ w + b` | 各数组同为 `f32` 或同为 `f64`。`w` 是 `[in, out]`，`b` 是 `[out]`，`x` 的最后一维是 `in`，结果最后一维是 `out`。形状不配是故障 `DimensionMismatch` |

```camel
import { linear, matmul, ones, shape, zeros } from tensor

func main() sync {
    let x = ones::<f32>([2, 4, 3])
    let w = ones::<f32>([3, 5])
    println(shape(x @ w))                               // [2, 4, 5]
    println(shape(matmul(x, w)))                        // [2, 4, 5]
    println(shape(linear(x, w, zeros::<f32>([5]))))     // [2, 4, 5]
}
```

### 1.5 按下标取值

| 写法 | 结果 |
|---|---|
| `x[i]`、`x[i, j]` | 第一维的第 `i` 个（矩阵的一行）、一个元素 |
| `x[.., j]`、`x[a..b]` | 第二维的第 `j` 个、第一维的切片 |
| `x[ids]`、`take(x, ids)` | 按整数数组 `ids` 取第一维的各项，重复的下标取多次 |

下标规则见 [expressions.cn.md](expressions.cn.md) 第 7.1 节。下标越界是故障；`take` 越界是故障 `RuntimeError`。

**每一行按自己的下标取一个元素**（语言模型里取目标词的对数概率）：用 `one_hot` 做掩码，沿行求和。这个写法可以求导。

```camel
import { log_softmax, one_hot, sum } from tensor

func main() sync {
    let logits = [[2.0, 1.0, 0.0], [0.0, 1.0, 2.0]] as f32[2, 3]
    let targets = [0, 2]
    let picked = sum<1>(log_softmax<1>(logits) * one_hot(targets, 3))  // [2]
    println(picked)
}
```

### 1.6 归一化与激活

| 函数 | 元素类型 | 含义与失败 |
|---|---|---|
| `softmax(x)`、`softmax<axis>(x)` | `f32` 或 `f64` | 不写轴时沿最后一轴；轴越界是失败 |
| `log_softmax(x)`、`log_softmax<axis>(x)` | `f32` 或 `f64` | 同上，取对数，数值稳定 |
| `layer_norm(x, gamma, beta)` | 三者同为 `f32` 或 `f64` | 沿 `gamma`、`beta` 覆盖的末尾各维归一化，再乘 `gamma`、加 `beta`；`eps` 默认 1e-5；末尾维不配是故障 `DimensionMismatch` |

`relu`、`gelu`、`sigmoid`、`tanh` 见 1.2。

### 1.7 求导与批处理

`grad`、`with_grad`、`vjp`、`jvp` 可以穿过下列运算：

- 算术与 `^`、`neg`、`abs`、`maximum`、`minimum`、`where`；
- `exp`、`log`、`sqrt`、`rsqrt`、`sigmoid`、`tanh`、`relu`、`gelu`、`erf`、`erfc`、`softmax`、`log_softmax`、`layer_norm`；
- `@`、`linear`、`sum`、`mean`、`max`、`min`；
- `reshape`、`unsqueeze`、`transpose`、`permute`、`concat`、`take`、下标与切片；
- `nn` 的 `embedding`、`softmax_cross_entropy`、`conv2d`、`max_pool2d`、`avg_pool2d`、`batch_norm_train`。

`vmap` 可以穿过 `+ - * /`、取负、`@`、`linear`、`softmax`、`log_softmax`、`layer_norm`、`where`、各归约与 `argmax`、`argmin`、`reshape`、`unsqueeze`、`transpose`、`permute`、`concat`、`dim`。

## 2. `nn`

`import { embedding, softmax_cross_entropy } from nn`。层的参数是普通的数组，放在自己的结构体里；线性层与归一化用 `tensor` 的 `linear`、`layer_norm`。

| 函数 | 结果 | 含义与失败 |
|---|---|---|
| `embedding(table, ids)` | `[n, d]` | `table` 是浮点数组 `[rows, d]`，`ids` 是长度 `n` 的一维整数数组，取 `table` 的各行；下标越界是故障 `RuntimeError`。多维的下标先用 `reshape` 拉平，结果再变回去 |
| `softmax_cross_entropy(logits, target)` | `float` | `logits` 是 `f32` 的 `[batch, classes]`。`target` 是长度 `batch` 的整数类别，或与 `logits` 同形同型的分布；结果是各行损失的平均。类别越界是故障 `IndexOutOfRange`；分布里有负数是失败。序列的 `[b, t, v]` 先变成 `[b*t, v]` |
| `conv2d<stride, padding>(x, w, b)` | `[N, O, OH, OW]` | 均为 `f32`：`x` 是 `[N, C, H, W]`，`w` 是 `[O, C, KH, KW]`，`b` 是 `[O]`；形状或窗口不配是失败 |
| `max_pool2d<kernel, stride, padding>(x)`、`avg_pool2d<kernel, stride, padding>(x)` | `[N, C, OH, OW]` | `f32`，方形窗口 |
| `batch_norm(x, mean, var, gamma, beta)` | 与 `x` 同形 | `f32`，推断用；`eps` 默认 1e-5 |
| `batch_norm_train(x, gamma, beta, running_mean, running_var)` | `(y, new_mean, new_var)` | `f32`，训练用；`momentum` 默认 0.1 |
| `save_params(params, dir)` | `void` | 把参数树里每个数组叶写成 `<dir>/<路径>.npy`，`uses var fs`；写不成是故障 `RuntimeError` |

`nn` 还导出单步优化算子 `sgd(params, grads, lr)`、`adam_state(params)`、`adam(params, grads, state, lr)`。训练循环用第 3 节的 `optim`；两个模块都有 `adam` 与 `sgd`，同一单位里都要用时给其中一个起别名（`import { adam as native_adam } from nn`）。

## 3. `optim`

`import { adam, constant, init, update } from optim`。

优化器是一个值，`init` 由参数建状态，`update` 走一步。参数是结构体与元组嵌套成的树，叶子是浮点数或浮点数组（类型写明元素类型，如 `f32[...]`）；梯度是 `with_grad` 或 `grad` 给出的同型的树。

| 函数 | 结果 | 含义 |
|---|---|---|
| `constant(rate)` | `(step: int) => float` | 固定学习率 |
| `linear_decay(peak, total, floor)` | 同上 | 线性从 `peak` 降到 `floor`，`total` 步之后保持 `floor` |
| `cosine_decay(peak, total, floor)` | 同上 | 余弦下降，其余同上 |
| `sgd(schedule)` | `Sgd` | `p - rate * g` |
| `adam(schedule, beta1, beta2, eps, decay)` | `Adam` | 默认 0.9、0.999、1e-8、0 |
| `adamw(schedule, beta1, beta2, eps, decay)` | `Adam` | 解耦权重衰减，`decay` 默认 0.01 |
| `init(opt, params)` | `SgdState` 或 `AdamState<P>` | 步数为 0，矩为零树 |
| `update(opt, params, grads, state)` | `(params, state)` | 步数加一，学习率取 `schedule(步数)`，步数从 1 数起 |

学习率是浮点数，写 `adam(constant(0.001))`；其余常数按名字给：`adam(constant(0.001), beta1: 0.5)`。

## 4. 一个完整的训练循环

一层单头因果自注意力，输入一段词号，预测每个位置的下一个词。要点：

- 模型是一个结构体，损失函数把它作为第一个 `with` 参数，`with_grad(loss)<m>(x, y)` 交出损失与同型的梯度。
- 参数与状态是 `loop` 的两个状态，`update` 的结果作下一轮的值。
- 随机初值用 `random` 模块（[stdlib-core.cn.md](stdlib-core.cn.md)）。

```camel
import { with_grad } from autodiff
import { embedding, softmax_cross_entropy } from nn
import { adam, constant, init, update } from optim
import { fold_in, key, normal } from random
import { full, layer_norm, linear, ones, reshape, shape, softmax, transpose, where, zeros } from tensor

type Model = {
    table: f32[...],
    wq: f32[...],
    wk: f32[...],
    wv: f32[...],
    gamma: f32[...],
    beta: f32[...],
    out: f32[...],
    bias: f32[...]
}

with <m: Model>
func loss(tokens: int[], targets: int[]) => float {
    let x = embedding(m.table, tokens)                          // [t, d]
    let q = x @ m.wq
    let k = x @ m.wk
    let v = x @ m.wv
    let t = len(tokens)
    let pos = to_array(0 .. t)
    let causal = reshape<[t, 1]>(pos) >= reshape<[1, t]>(pos)   // [t, t]
    let scores = (q @ transpose(k)) * 0.35                      // 约为 1 / sqrt(d)
    let masked = where(causal, scores, full(shape(scores), f32(-1000000000.0)))
    let h = layer_norm(x + softmax(masked) @ v, m.gamma, m.beta)
    return softmax_cross_entropy(linear(h, m.out, m.bias), targets)
}

func model_at(vocab: int, d: int) => Model {
    let root = key(0)
    return {
        table: fold_in(root, 0)->normal::<f32><shape: [vocab, d]> * 0.1,
        wq: fold_in(root, 1)->normal::<f32><shape: [d, d]> * 0.1,
        wk: fold_in(root, 2)->normal::<f32><shape: [d, d]> * 0.1,
        wv: fold_in(root, 3)->normal::<f32><shape: [d, d]> * 0.1,
        gamma: ones::<f32>([d]),
        beta: zeros::<f32>([d]),
        out: fold_in(root, 4)->normal::<f32><shape: [d, vocab]> * 0.1,
        bias: zeros::<f32>([vocab])
    }
}

func main() sync {
    let tokens = [1, 2, 3, 4]
    let targets = [2, 3, 4, 5]
    let opt = adam(constant(0.01))
    let model = model_at(16, 8)
    let loss_and_grad = with_grad(loss)
    let states = loop m = model, s = init(opt, model) for step in 0 .. 100 do {
        let (value, grads) = loss_and_grad<m>(tokens, targets)
        println(`step ${step}: ${value}`)
        let next = update(opt, m, grads, s)
        (next.0, next.1)
    }
    let done = states->last
    println(loss<done.0>(tokens, targets))
}
```
