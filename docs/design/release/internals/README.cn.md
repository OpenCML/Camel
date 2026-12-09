# 实现说明（internals）

改编译器、运行时与标准库的人看的实现说明：按代码模块每个模块一篇，写数据结构、各执行器的做法、不变量与模块之间的接口。设计与取舍在上一级目录的设计组，这里不重复。

| 文件 | 模块 | 内容 |
|---|---|---|
| [exec-plan.cn.md](exec-plan.cn.md) | `std/exec`、`kernel/runtime/exec_plan*` | 执行计划里有什么、谁建谁读、引用计数的行、共用的执行基础设施 |
| [nvm.cn.md](nvm.cn.md) | `std/nvm` | 参考执行器：走法、分支与尾调用的帧、对外入口 |
| [fvm.cn.md](fvm.cn.md) | `std/fvm` | 字节码的格式与指令、编译与链接、解释循环、窥孔优化、给别的调度器执行字节码 |
| [jit.cn.md](jit.cn.md) | `std/fvm/jit` | 机器码：无帧与有帧两种代码、编译管线、故障出口、与回收器的关系、何时编译 |
| [loops.cn.md](loops.cn.md) | `std/exec` 的 `loop_frame.h`、`loop_driver.h` | `LOOP`、`EACH` 在计划里的记录、三个事件、各后端怎样接 |
| [prl.cn.md](prl.cn.md) | `std/prl`、`std/exec` 的工作窃取池 | 并行调度：一份镜像、分叉点与分叉指令、记号与拿走、汇合、故障与早停、内存与计数 |
| [faults.cn.md](faults.cn.md) | `std/exec`、各后端的故障路径 | 同步的执行、失败值沿依赖传播、故障向外传、`try` 块的边界、递归上限 |
| [tail-calls.cn.md](tail-calls.cn.md) | 执行计划与各后端 | 尾调用的判据（只在计划里写一遍）与各后端的兑现 |
| [macro.cn.md](macro.cn.md) | `std/macro` | 宏调用的求值器：三层、一轮的次序、求值怎样执行、上限 |
| [streams.cn.md](streams.cn.md) | `std/exec` 的 `stream_runtime`、`std/prl` 的驻留执行 | 流的配方与活动、拉取协议、暂停与恢复、驻留执行 |
