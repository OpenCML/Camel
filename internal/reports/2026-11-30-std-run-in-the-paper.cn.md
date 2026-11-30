# CC 稿这一格：`std::run`

`std::run` 是"运行这个程序"的回退遍：写下的遍跑完、图还没变空时（一个遍都没写也是这样）交给它；它本身是调度遍，目标是 `.opencmlrc` 的 `passes.run`，未命名时是 `std::fvm`。目标是**非调度遍**时，必须在任何东西执行之前拒绝——程序的唯一效应从未发生，退出码非零，诊断同时点名 `passes.run` 与那个遍名。

三处引文：`src/stdlib/std.cml` 的 `run` 声明（注释写明 kernel 由 core 注册、它自己没有参数，参数属于它交付的那个遍）；`src/kernel/execute/pass.cpp:73` 注释里"the scheduling pass `std::run` stands for: 'run this program'"；`src/kernel/execute/pass.cpp:2382`、`:2409`、`:2420` 三处的拒绝诊断 `"`passes.run` names '{}', which is not a scheduling pass; …"`。

它今天成立，有读数：`test/plans/feat/compile/run_pass.plan.toml` 的 `run_is_a_pass` —— `[PASS] run_is_a_pass 802.29 ms`、`[SUMMARY] total: 1, pass: 1, fail: 0`、`BUILD_EXIT=0`，`[provenance] tip 4f665ceda1… | binary built 2026-11-30T08:33:54+08:00 | tier fast | jobs 2`。该用例的 C 段把三件事一起断言：拒绝、`stdout == ""`、`stderr` 同含 `passes.run` 与 `std::opt`。

这三条必须一起断言，这是这一格的方法论：只断言"退出码非零"，一个**先把程序跑完、再回头报错**的实现同样能过关，而那样"执行前拒绝"就已经不成立了；只有 `stdout` 为空这一条能把它排除。

边界一句：`741bf4b7f5` 删掉了诊断 `SchedulingPassCalled 0x000113`，不装回来。它删的理由不是"少了一条检查"，而是**调度遍就是一个遍**——诊断要记录的是"某个东西不是遍"，而不是"一个遍被当成了遍"。