# 第 11 章 · 和外界打交道

第 10 章讲了效应与顺序的规则。这一章换个角度：你已经会用 Python 写读文件、发请求、开子进程、做事务，在 Camel 里同样的事怎么写？每个场景先给 Python 的惯常写法，再给 Camel 的写法，最后说区别在哪。

先记住两句话，后面八个场景都是它们的变化：

- **和外界的往来是流。** 读文件的行、网络上的消息、子进程的输出是流进来的数据；写文件、发送是消费一条流。流有自己的一生（第 9 章）：有人要才往下走，不再被要就停，流完就结束。文件与连接的打开和关闭跟着流走，由运行时持有，你的代码里没有 `open` 与 `close`。
- **在本地改、最后一次交出去，写成 `edit` 块。** 块头取一份本地的副本，块里随便改，块尾才对外界写一次。

## 1. 统计文件单词数

Python：

```python
with open('data.txt') as f:
    n = sum(len(line.split()) for line in f)
```

Camel：

```camel
let n = fs::read_lines('data.txt')->fold<func (n, l) { n + len(split(l)) }, 0>
```

`fs::read_lines` 交出一条 `string!..`，`fold` 把它折成一个数。区别在于关闭由谁负责：Python 里要靠 `with` 保证文件关上；Camel 里文件随流走，读完这条流就关，折到一半不再需要（比如换成 `->first`）也会关，所以没有"忘了关"的写法。打开失败时，流的第一个位置就是那个错误，`fold` 的结果随之是错误值，按第 8 章的办法处理。

## 2. 逐行处理大文件，写到另一个文件

Python：

```python
with open('in.txt') as src, open('out.txt', 'w') as dst:
    for line in src:
        if line.strip():
            dst.write(line.upper())
```

Camel：

```camel
let r = fs::write_lines<'out.txt'>(fs::read_lines('in.txt')->filter<not_blank>->map<upper>)    // void!
```

整条管道每次只在内存里放一行，大文件不需要装进数组。`fs::write_lines` 消费这条流，流写完、数据落盘之后才交出值；类型是 `void!`，落盘失败（磁盘满、没权限）就是这个错误值，不是一个半路抛出的异常。区别在于"写完了吗"有一个明确的值可以问：`r` 是 `void` 才算成功，没人看它也不会静默吞掉，因为写是效应，会照常执行（第 10 章）。

## 3. 训练循环：每步追加日志，最后存检查点

Python：

```python
with open('log.txt', 'a') as log:
    for batch in batches:
        params, loss = train_step(params, batch)
        log.write(f'{loss}\n')
save('ckpt.bin', params)
```

Camel：

```camel
func train(init: Params, batches: Batch[]) => Params {
    let params = batches->fold<func (p, b) {
        let step = train_step(p, b)        // (新参数, 损失)
        fs::append_text<'log.txt'>(`${step.1}\n`)
        step.0
    }, init>
    save<'ckpt.bin'>(params)
    return params
}
```

（`save` 是把参数写成检查点文件的库函数。）`train_step` 仍是纯函数：它只算新参数与损失，不碰文件。写日志的 `fs::append_text` 写 `fs`，写同一个资源的访问按书写顺序发生，所以每一步的日志按步的先后追加，检查点一定在最后一条日志之后，所以 `train` 不需要 `sync`。区别在于顺序从哪里来：Python 的顺序来自"语句一句句执行"，Camel 里是资源规则保证对 `fs` 的写有序，而纯的部分（`train_step`）仍然可以自由安排。

## 4. 并发请求几个地址

Python：

```python
import asyncio, aiohttp

async def fetch_all(urls):
    async with aiohttp.ClientSession() as s:
        return await asyncio.gather(*(get(s, u) for u in urls))

# 最先成功的
done = await asyncio.wait(tasks, return_when=asyncio.FIRST_COMPLETED)
```

Camel：

```camel
// 全要，结果按 urls 的位置排
let pages = each for u in urls do net::fetch(u)

// 最先成功的：谁先回来先看谁，取第一个成功的
let first_ok = (each arrived for u in urls->stream do net::fetch(u))->find<is_ok>
```

`each` 的各轮彼此独立，可以同时进行，结果按位置排好，所以第一行就是"并发取所有"。第二行把 `arrived` 写在头上：结果按完成的先后排，`find<is_ok>` 取第一个成功的，拿到之后其余还没开始的请求不再开始（流只推进到被要到的位置）。区别在于 Camel 没有 `async`/`await`：函数不分"同步的"和"异步的"两种，等待网络回复不占执行单元，是否同时进行由 `each` 这一处写法决定，不用染到每个调用者身上。

## 5. 网络服务

Python：

```python
async def handle(reader, writer):
    while data := await reader.readline():
        writer.write(data.upper())
        await writer.drain()
    writer.close()

server = await asyncio.start_server(handle, '0.0.0.0', 8080)
await server.serve_forever()
```

Camel：

```camel
each arrived for c in net::listen(8080) do send_all(c, c.incoming->map<upper>)
```

这一行里每个部分都有来历：

- `net::listen(8080)` 交出的是**一条不会结束的连接流**：每来一个连接，流里多一个元素。
- `each` 对每个元素开一轮，轮里 `send_all` 把"进来的消息变成大写"这条流发回去。每个连接一到就开一轮，**不等别的轮**；不同连接并发，同一连接里的消息按流的位置有序。
- **必须写 `arrived`。** 不写时结果按位置交出，第 k 个连接的结果要等前面所有连接都结束才能交出，一条长连接就会挡住后面的，这就是队头阻塞。写了 `arrived`，结束的轮立刻离开。编译器对"迭代空间永不结束、结果又按位置交出"的写法会给警告，提示你加上它。
- 正在等输入的连接不占执行单元，只占一点内存；同时开的轮数的上限只数正在计算的轮，所以它不是"最大连接数"。要限制连接数，写在库函数里。

库里的 `serve(port, handler)` 就是这一行：`serve(8080, func (c) { send_all(c, c.incoming->map<upper>) })`。区别在于服务端的并发不是另一套机制，它就是"对一条不会结束的流写 `each arrived`"，同第 4 节是同一个构造。

## 6. 转账事务

Python：

```python
with db.transaction() as t:
    a = t.get('alice')
    if a < amount:
        raise ValueError('Insufficient')
    t.set('alice', a - amount)
    t.set('bob', t.get('bob') + amount)
# 出异常时 with 负责回滚
```

Camel：

```camel
let r = try {
    edit t from db {
        let a = t.get('alice')
        if a < amount then fail('Insufficient', 'balance too low')
        t.set('alice', a - amount)
        t.set('bob', t.get('bob') + amount)
    }
}
```

`edit t from db { … }` 的意思是：块头从 `db` 解冻出一份本地的草稿 `t`（它不是 `db` 本身，所以写 `from`，不写 `=`），块里读和改的都是它，块尾冻结一次、提交给外界。提交是对数据库唯一的写。所以块里出了故障（这里是 `fail`），提交依赖块里的值，拿不到，就不执行；数据库从头到尾没被写过，**不需要回滚**。`try` 把故障变成错误值 `r`。提交本身也可能失败：别人在这期间改了你读过的数据，提交冲突，同样得到错误值，重试或放弃由你决定。

区别在于回滚由谁承担：Python 里是 `with` 的收尾动作在出异常时撤销已做的事；Camel 里没有"已做的事"，块里的修改都落在本地副本上，外界只在最后被碰一次。块里的 `t`（草稿）出不了块：把它返回或放进外面的变量是编译错误；块里 `t` 总指最新的版本，每次修改交出下一个版本，由编译器接上。块头可以是任何提供了解冻与冻结的类型：数据库、要整份替换的文件、图的草稿（第 13 章）都是它的实例。

块里怎么改，看草稿是什么。这里的 `t` 是数据库的事务，是一个句柄，所以对它调用操作（`t.set(k, v)`），不写成 `=`：`=` 只表示"这个名字指向这个值"，句柄不是值。来源是引用 `T&` 时，草稿是引用里的状态，是一个普通的值，块里就用 `=` 与路径赋值：

<!-- camel-snippet: fragment: the source is a reference; edit from a reference and its one-statement form -->

```camel
let c = ref({ x: 1, y: 2 })
edit d from c {
    d.x = 3                // 草稿是值：用 `=`
    d.y = d.x + 1
}
c.x := 5                   // 只有一句的 edit：`c.x := 5` 就是 `edit d from c { d.x = 5 }`
```

赋值只能单独成句，没有值，不能嵌在表达式里；要用那个值，就用名字。

## 7. 拼一个大字符串

Python：

```python
parts = []
for x in xs:
    parts.append(fmt(x))
s = ''.join(parts)
```

Camel：

```camel
let s = (each for x in xs do fmt(x))->join
```

没有 `parts` 这个可变缓冲，也没有 `append` 的先后问题：`each` 交出每一轮格式化的结果，按位置排好，`join` 把它们接起来。各轮的 `fmt` 彼此独立，还可以同时算。区别在于 Camel 里"拼"是对一串值的一次归并，不是对一个盒子的反复修改；真要在本地攒一个缓冲再一次交出，也有对应的库类型，用的是第 6 节的 `edit` 块。

## 8. 和子进程一问一答

Python：

```python
p = subprocess.Popen(['repl'], stdin=PIPE, stdout=PIPE, text=True)
state = init
for out in p.stdout:
    p.stdin.write(next_cmd(state, out) + '\n')
    p.stdin.flush()
    state = step(state, out)
code = p.wait()
```

Camel：

```camel
let p = process::spawn('repl')
let final = (loop s = init for out in p.output do {
    send(p, next_cmd(s, out))
    step(s, out)
})->last
let code = p.exit                      // int!
```

`p.output` 是子进程输出的流，`loop` 每读到一条输出就把下一句命令发过去，状态 `s` 在循环里一轮轮携带（第 6 章）。`p` 是一个可以共享的外部对象，类型由库用命名的引用类型（`type X&`）声明，用到的地方只写名字（`p: X`）：可以传给函数、放进结构体，类型会记着握着它；对它的发送按书写顺序。不再有人用它时，运行时结束子进程，所以不用写 `terminate` 与 `wait`；需要退出码时读 `p.exit`，是一个 `int!` 值。区别在于 Python 里"循环、状态、收尾"是三件要自己管的事，Camel 里循环携带状态，收尾由运行时负责。

## 要留意的地方

**带效应的流被两处消费会跑两遍。** 一条流被几处消费，每一处各自驱动一遍生产者（第 9 章）；生产者带效应（读网络、读文件、发请求），就会真的做两次。

```camel
let rs = (each for u in urls->stream do net::fetch(u))
let ok = rs->filter<is_ok>->collect
let bad = rs->filter<is_failed>->collect     // 又发了一遍请求
```

办法是先 `->collect` 成数组再用，或者把要做的事直接写在循环体里（日志就在循环体里 `append_text`，不另开一个消费者）。

**拿着外部对象时，传对象本身，不要只传路径字符串。** 临时目录、子进程这类外部对象，最后一个持有者放手之后运行时才释放它。如果你只把它的路径字符串传下去，运行时看到没有人再持有对象，可能提前把它释放掉，后面的代码再用路径就找不到东西了。把对象本身传下去，它就一直被持有。

```camel
let dir = fs::make_temp_dir()
let dir_path = path_of(dir)
let r = process(dir)        // 好：dir 在 process 用完之前一直被持有
let r2 = process(dir_path)   // 当心：只传了路径字符串，dir 可能已被释放
```

## 在图上

- 来源和去处都是对外部资源的普通访问：读文件的来源读 `fs`，写文件的去处写 `fs`，按第 10 章的规则排序；读与读不冲突，所以两个读文件的来源可以同时推进。
- 打开发生在流被第一次要的时候，关闭发生在流结束或不再被用到的时候；描述符与套接字由运行时持有，所以图上没有"关闭"节点。
- `edit` 块在图上是一个解冻节点、块里的一串本地访问、一个冻结节点；外界只被冻结节点写。冻结依赖块体的值，块里出故障或块不再被用到时，冻结不执行。

## 练习

1. 把第 2 节的管道改成同时写两个输出文件：长度不超过 80 的行写到 `short.txt`，其余写到 `long.txt`。想一想，两条 `write_lines` 之间需要 `sync` 吗？
2. 写一个回声服务，对每个连接，把进来的每条消息原样加上前缀 `echo: ` 发回去。再想想：如果去掉 `arrived`，一个连着不断开的客户端会让别的客户端怎样？
