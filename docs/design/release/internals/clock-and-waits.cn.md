# 时钟与等待：到达表

## 为什么

语言规定"等待是时钟的到达"（原则 3.3，`../evaluation/concurrency.cn.md`）：`time::until(t)` 的值在时钟到 `t` 时到达，只保证不早于 `t`；等待之后的事靠依赖排在它后面；不同轮里的等待可以重叠；测试时可以换成虚拟时钟，使带等待的测试不花真实时间、结果确定。要落实这几条，等待不能是调用者自己安排的一次睡眠——那样两个等待无法共享一次到达，虚拟时钟无处接入，能在等待处停下的调度器也没有办法"先放下这个节点，到了再继续"。

所以运行时持有等待：**一个等待是一张表里的一项**，谁需要等，就把时刻交给表；读时钟（`now()`）与等待读同一个钟。这张表叫到达表（`ArrivalTable`）。

## 1. 数据结构

`src/kernel/include/camel/core/arrival_table.h`、`src/kernel/core/arrival_table.cpp`。

- **归属**：一张表属于一个 `Context`（`Context::arrivalTable()`），时钟随表。一个进程里两个上下文有两张表，互不看见对方的等待；表随上下文销毁。一个上下文同一时间只跑一个程序；两个线程在同一张表上等不是支持的用法（每个等待本身仍是独立的值）。
- **项**（`Entry`）：截止时刻、到达时刻、是否已取走、是否阻塞型、编号、到达回调、阻塞型等待者睡在上面的条件变量。表按截止时刻升序持有项。
- **两种等待**：
  - `waitFor(deadline)`：阻塞型。调用线程睡在项上，直到表取走它，返回取走时的时刻。截止时刻已在钟的后面，立即返回当前时刻（承诺只是答案不早于截止）。
  - `registerWait(deadline, onArrival)`：回调型，给能在节点处停下的调度器。返回一个**不复用**的 `WaitId`（表正在停止时返回 `kNoWait`）；到达时在驱动线程（真实时间）或调用 `advanceVirtualClock` 的线程（虚拟时间）上调一次 `onArrival(arrival)`。回调不得阻塞：它只记下到达并让续行变为可运行。截止时刻已在钟的后面，回调在 `registerWait` 返回之前就被调用。
  - `forget(id)`：撤销还没被取走的项，之后不回调、不写结果、后继不会就绪；项已被取走则什么也不做。与到达在表的锁下线性化。
- **钟**：`now()` 是整个运行读的唯一的钟——真实时间下是 epoch 起的秒数，虚拟时间下是虚拟钟的值。表的驱动线程睡到最早的真实时间截止，一次读钟取走所有到期的项，所以到达不会早于截止，重叠的等待共享同一次到达。驱动线程由第一次需要它的等待启动，构造表不启动线程；最外层的运行结束时线程退出，表仍可复用，下一次运行重新启动一个。
- **虚拟钟**：从 `0.0` 开始，只在调度器已没有可运行的节点时由它调用 `advanceVirtualClock()` 前进到最早的截止时刻，并取走那一刻到期的所有回调项，返回取走数（没有持有的等待则为 0）。它只在调度器线程上调，不得在回调里调。虚拟模式下驱动线程只等模式变化。
- **运行的钟模式**：`beginRun(virtualClock)`、`endRun()`，由栈对象 `ClockRunScope` 包住一次运行。嵌套的作用域共享最外层运行的模式——一个调度遍把图交给另一个遍（回退到别的后端）时，后者读同一个上下文的表，不重新起钟。`endRun` 清掉还没取走的项：回调被丢弃，阻塞型等待者以运行结束的时刻作答并被唤醒，保证没有线程睡在一张将被销毁的表上。上下文的析构走同一条路径，并等所有真实时间的等待者离开 `waitFor`。
- **读数**：`held()`、`stats()`（持有数与到达数），给测试看一个等待确实经过了表而不是绕过它。

## 2. 算子怎样接到表上

- **`time::now`** 读 `ctx.arrivalTable().now()`；按外部资源的规则，读时钟是写（`src/stdlib/time.cml` 里 `now` 与 `until` 都写 `uses var clock`，不合并、不折叠）。`strftime`、`strptime` 是纯的，只在 UTC 下转换，同一时刻在每台机器上得到同样的文字。
- **`time::until(t)`** 的内核是阻塞型：`waitFor` 之前先建一个 `mm::BlockingWaitScope`，告诉回收器这个线程在等，不能在它身后做会被它卡住的回收；时刻不是有限数时抛 `InvalidArgument`。
- **到达的声明**：能停下的调度器不该阻塞线程，它需要"这个节点在等什么"而不执行内核。算子的语义事实 `arrivesLater`（`src/kernel/include/camel/core/operator_semantics.h`）说"这个调用不在写的地方作答，节点在表取走到达时才完成"；与它配套的**到达钩子** `ArrivalHook`（`src/kernel/include/camel/core/arrival_request.h`，`OperatorTable::arrivalHook`）从调用的实参直接形成请求 `ArrivalRequest{deadline}`，不跑内核，实参有问题时抛的故障与内核会抛的相同。声明 `arrivesLater` 却不挂钩子的算子，不能被在等待处停下的调度器运行；挂钩子却不声明的，这些调度器忽略它（保守的方向）。事实缺失读作"不延后"：把普通算子当作等待而停下，会在图上永远等不到到达。
- **编译期**：建图器在发现"没有任何东西用到一个等待"时发警告（等待的值既不是函数体的结果，也没有被用到、也不在 `sync` 里：这样的等待不会执行）。判据读 `OperatorTable::arrivesLater`，不读算子名字（`src/compile/src/gir/builder_diagnostics.cpp`）。

## 3. 各后端

- **`std::nvm`**：一次执行一个节点，阻塞型的 `waitFor`；虚拟钟下没有别的可运行节点，`waitFor` 把钟直接推到截止时刻。
- **`std::fvm`**：`std::run` 的默认目标。单线程根调用可以在等待处停下而不是阻塞线程：编译字节码时 `emitWaits` 给声明了 `arrivesLater` 的 `OPER` 指令打等待标记（`src/stdlib/std/fvm/compile.h`、`bytecode.h`）；解释循环遇到有标记的指令，调 `invokeArrivalHook` 取请求，把现场（根帧、当前帧、pc、栈深度、嵌套调用基）存进一个 `WaitActivation`，`registerWait`，回调把它置为"已到达"并唤醒。钩子不给请求或表拒绝登记（`kNoWait`）时回退到阻塞的内核，并在剖析构建里计数。`hosted.cpp` 的 `waitForHostedWait` 处理"被别的调度器托管的字节码"遇到等待：虚拟时钟下前进钟并断言确实取走了这一项（没有可运行的对应者是内部错误），真实时间下等条件变量。
- **`std::prl`**：多个工作线程并发执行。交给字节码的部分（`src/stdlib/std/prl/handoff.cpp`）把 `virtualClock()` 与 `allowWait` 一起传下去；只有单个工作线程时允许字节码在等待处停下（`callHosted` 返回"在等"，调用方用 `waitForHostedWait` 等到达），多个工作线程时等待由内核阻塞所在的工作线程，其余工作线程照常取任务。
- **`std::exec` 的结构化路径**：区域内一个节点一口气算到值，不能"结束一个节点、稍后完成它"，所以含 `arrivesLater` 算子的图被它拒绝（`src/stdlib/std/exec/plan_regions.cpp`，拒绝的句子点名那个算子），改走逐节点的路径。
- 每个调度遍（`RuntimeGraphSchedulePass`，`src/kernel/include/camel/execute/pass/runtime_sched.h`）读遍的参数 `clock`（`"real"` 或 `"virtual"`，声明在 `src/stdlib/std.cml`），并在运行开始时开一个 `ClockRunScope(context_->arrivalTable(), virtualClock())`。

## 4. 不变式

- 一个运行只有一个钟，`now()` 与所有等待读它；
- 到达不早于截止；重叠的等待共享一次取走；
- 表只在持有锁时改动，回调在锁外调用且不得阻塞；
- 虚拟钟只在调度器无可运行节点时前进，前进后取走的项就是"前进到的时刻上到期的全部"；
- 运行结束时表里不留项，没有线程睡在表上；
- 一个调度器要在等待处停下，必须同时有 `arrivesLater` 事实与到达钩子。
