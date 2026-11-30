# 模块遍成为值

## 2026-11-30T14:42+08:00 协调者：从 `module-ref` 里切出来的一张卡

`lane-kinds-oper` 查清：`std::cxx::{inline,fold,algebra,saturate,cse,dce,order}` 这 7 个遍能当值能调，靠的是 `src/stdlib/std/builtin/executors/std_pass_call.cpp` 里的 `kPassCallUris` 与 `getStdProtocolOpsMap()`；而 `tiles::compile`/`tiles::census`/`graph::probe_handle` **连协议表都没有**（`git grep ProtocolOpsMap` 只有 `std/builtin/executors/*` 与 `std/builtin/modules/globals.cpp`）⇒ 让模块遍可调，要在 tiles / graph 各自模块的 C++ 里新开协议表入口，属别的车道的面。
本事项**不在** `module-ref` 那张卡的范围里（那张卡只做 `std::opt`/`std::nvm`/`std::macro` 三条 + 编译器侧条件化）。等 `module-ref` 落地、`std::opt` 那条链能写成 f->std::opt 之后再排。