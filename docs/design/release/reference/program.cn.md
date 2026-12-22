# 程序、入口与故障的出口

本篇规定程序由什么组成、入口 `main`、命令行实参、退出与资源上限。语句、表达式与模块的规则见各自的篇。

## 1. 程序的组成

- 每个源文件是一个模块，由声明组成（[modules.cn.md](modules.cn.md)）。顶层只有声明：

  ```
  program : (decl ';'?)* EOF
  decl    : importDecl | exportDecl | namespaceDecl | usingNamespaceDecl
          | tagDecl | resourceDecl | dataDecl | funcDecl | typeDecl | ruleDecl | factDecl
  ```

- 各声明的文法与规则：导入与导出见 [modules.cn.md](modules.cn.md)，`let` 与函数见 [statements.cn.md](statements.cn.md) 与 [expressions.cn.md](expressions.cn.md)，`type` 见 [types.cn.md](types.cn.md)，`tag` 见 [tags.cn.md](tags.cn.md)，`resource` 见 [evaluation.cn.md](evaluation.cn.md)，`rule` 与 `fact` 见 [graph.cn.md](graph.cn.md)。

## 2. 入口 `main`

- 入口是入口模块里名为 `main` 的函数，与别的函数一样是一张子图，可以带参数、有返回值；被导入的模块里叫 `main` 的函数是普通函数。
- **`main` 的参数是程序的输入**：运行时在命令行上用 `--arg 名字=值` 给出；缺少是带位置的错误，不用零或默认值代替。值按参数声明的类型读取，整数与浮点按声明的宽度读取（`i32` 装不下的值被拒绝并说明类型与范围）；复数写成复数字面量。导出时参数是模型的输入，求梯度时是可以求导的量。
- **`main` 是普通函数，程序本身没有结果，只产出效应**（原则 10.6）：返回值就是这个函数的值，不论什么类型意思都相同；运行程序时，驱动程序在边界上接在 `main` 后面一次输出效应，把返回值写到标准输出，文字与 `println` 相同（`--result 文件` 改写到文件）。返回 `void` 什么都不写。
- **退出码**只由 `process::exit(code)` 给出，不调用就是 0；没被处理的错误值与故障给非零。
- **返回类型是 `T!` 时**：成功值按 `T` 处理；没有被处理的错误值到达出口，打印到标准错误，位置是错误值里记录的产生处，退出码为 1。

```camel
// camel greet.cml --arg name=Camel --arg times=2
func main(name: string, times: int) sync {
    println(`Hello, ${name}! x${times}`)
}
```

## 3. 故障、退出与上限

- **故障使程序带源码位置终止**，退出码为 1；终止之前先清理：刷新输出，释放外部资源，已释放资源的终结在退出之前做完。故障之前已经产生的输出照常写出。故障不是错误值，`!!` 接不住；`try` 块的出口把起源在块里的故障变成错误值（`errors.cn.md` 第 6 节）。
- **`exit(n)`** 立即结束程序，退出码为 `n`；在 `try` 块里照样结束程序。
- **递归深度**：尾位置的调用不占栈帧，尾递归可以任意深（直接写的与经函数值的一样）。非尾递归同时打开的调用数有上限，默认 1000，超过是故障 `MaxRecursionDepthExceeded`，用 `--max-recursion-depth <n>` 调整；计数包括经函数值的调用，默认值与计法在各后端相同，并行调度器同样计数。
- **其他上限**：单张图没有容量上限；单个节点的输入个数不超过 65535，超出是资源极限，带位置报告；内存耗尽是 `MemoryExhausted`。资源极限不转换成错误值。
- **诊断一律写到标准错误**，每条只写一次，知道位置就带位置；位置里的路径是命令行上写的那个写法，同一份源码在哪台机器上都给出同一段诊断。

## 4. 遍与流水线

程序由命令行上的遍序列处理，规则见 [graph.cn.md](graph.cn.md) 第 2 节：一个遍都没写时运行 `.opencmlrc` 的默认流水线，跑完图还没变空交给 `std::run`。调度遍交回空图之后写的遍不运行，驱动程序给警告 `PassesNeverRun`。
