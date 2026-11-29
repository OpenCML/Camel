# 「卡被别人的进程占着」该不该报成 `PassInternalError`

**状态**：待裁（语言作者或决策者一句话；**裁定前 `src/`、`registry.tsv`、诊断生成物一个字节不改**）。

写这页的直接原因：`internal/reports/2026-11-29-three-readings-that-say-there-is-no-gpu.cn.md` 的第三层。
与另一页（`…should-available-mean-the-device-is-missing-or-the-device-is-busy.cn.md`）分开的原因：
那一页问**能力查询怎么答**，这一页问**失败怎么归类、怎么措辞**——两个可以独立裁的决定。

## 1 现象（读数原文）

宿主实跑（`camel <case> std::nvm`，run `20261129_165534_70276_j9r4`，`-FetchFile … -FromThisRun` 取回 565 字节）：

```
():?:?: [Error]: Pass 'std::nvm' failed with an internal error: CUDA device 0 has no free memory for a context
(CUDA_ERROR_OUT_OF_MEMORY); another process is using it -- see nvidia-smi, or name another ordinal with --devices.
The pass gave up without a diagnostic of its own: it built or was given a graph it cannot handle, which is a defect
of the compiler rather than of the program. Try the pipeline without this pass or with the passes in another order,
and report the program together with the pass list. (name=RuntimeDiag::PassInternalError, code=0x0400000C)
```

**两半分别来自两处，而且各自都正确**：

- 前半句的事实来自 `src/stdlib/tiles/src/cuda_backend.cpp:268-276`：`cuDevicePrimaryCtxRetain` 返回
  `CUDA_ERROR_OUT_OF_MEMORY` ⇒ 抛出 *「CUDA device 0 has no free memory for a context…」*，注释（`:269-271`）
  写明目的：*「Saying so keeps a report from reading as a broken driver or a build without a card.」*
- 后半句的类别与劝告来自 `src/kernel/diagnostics/registry.tsv:494`
  （`runtime	PassInternalError	0x00000C	error`，正文 *「…which is a defect of the compiler rather than of the
  program… report the program together with the pass list」*）。

⇒ **事实被正确地算出来了，信封是错的**：这是**宿主上另一个租户占着卡**，不是编译器缺陷。
一句话的真相配了一条"请报 bug"的建议。

## 2 为什么它落到 pass 层（一条链，四跳）

下面每一跳都是**单独正确**的；错在第二跳的"类型"与第四跳的"兜底"合起来：

1. **抛出的是普通 `std::runtime_error`**：`cuda_backend.cpp:272`。同文件里另外两种失败都用了专用类——
   `:217/:234` 用 `DeviceUnavailable`、`:218` 用 `BackendUnavailable`——**只有"被占"这一种是裸的 `runtime_error`**。
2. **`deviceKernel` 只接 `BackendUnavailable`**：`src/stdlib/tiles/src/module.cpp:594-601`，
   `catch (const BackendUnavailable &e) { return td::makeError("DeviceUnavailable", …); }`
   ⇒ 裸 `runtime_error` 不被接住，**穿过算子边界**。
3. **`checked()` 也接不到它**：`module.cpp:59-92` 把 `DeviceUnavailable`⇒`DeviceUnavailable`、
   `UnsupportedComputation`⇒`GraphNoDeviceProgram`、`BackendUnavailable`⇒`DeviceNotSelected`、
   其他 `std::exception`⇒`RuntimeError`——**但第 2 跳已经把它放过算子边界**，所以这些映射一个都没用上。
4. **pass 边界兜底**：越过算子的异常被报成 `PassInternalError`（`registry.tsv:494`），于是出现"编译器缺陷"。

**关键一点**：类别表里**并不是没有归处**。`registry.tsv:560-565` 已经有
`runtime	DeviceNotSelected	0x0001AB	error	No device to run '{0}' on: {1}.`，它的注释原文是
*「A run that selected no device at all（`--devices cpu`, or no `--devices` on a machine whose driver the back end
cannot use）while the operator needs one」* ⇒ **"什么都没点名、而操作需要一台设备"这个形状，表里已经有一行**。
而 `module.cpp:82-87` 正是把 `BackendUnavailable` 接到它上面（注释：*「Also a capability miss: this run has no
device to serve the operator with」*）。

⇒ 本页的问题因此比"要不要新造一个类别"更窄：**"被占"该不该算进那一行**。

## 3 两条路

### (i) 新增一个类别（「设备被占」）

- 形状：`runtime.h` 加枚举、`registry.tsv` 加一行（新号段）+ 生成物（`examples.tsv`、诊断页、`--diag-format`
  样本）跟着长；`cuda_backend.cpp:272` 改抛专用异常，`deviceKernel`/`checked` 各加一条 `catch`。
- 代价：动**诊断注册表与其生成链**（有 `--check` 的链）；好处是机器可判（脚本能问"是不是设备被占"，不用抓字符串）。
- 风险：类别表是语义面；把"宿主此刻的状态"做成诊断类别，等于把**一个不稳定、无 owner 的环境事故**写进语言的面。

### (ii) 换类 + 改措辞：让它走现成的 `DeviceNotSelected`

- 形状（**一处的改动**）：`cuda_backend.cpp:272-275` 把 `std::runtime_error` 换成 `BackendUnavailable`
  （`capability.h:14-17`，纯类型，无新字段）。此后：
  - `available()` 仍然是 `false`（`cuda.cpp:620-622` 接的就是 `std::exception`，行为不变）；
  - `device()` 不再穿边界，而是按 `module.cpp:601-…` 回答**错误值** `DeviceUnavailable`（`tiles.cml:43` 的
    `@fails` 承诺正是它）；
  - 需要设备的地方由 `module.cpp:82-87` 报成 `RuntimeDiag::DeviceNotSelected`（`0x0001AB`），
    **"a defect of the compiler rather than of the program" 与 "report the program together with the pass list"
    两句自动消失**。
- 另外要动的一处**文字**：`capability.h:4` 的自述 "Capability misses are dispatch decisions; compiler/runtime
  faults are not." 与 `:35-37` 对 `DeviceUnavailable` 的界定（只为点名设备）要把"被占"说进去，
  否则代码与注释打架。
- 代价：`BackendUnavailable` 的语义被扩了一格（"这台机器此刻不能服务我"而不是"这台机器没有"），这是**一个措辞
  决定**，但它落在注释里、不落在类别表里。
- 收益：**用户不再被送去报一个不存在的 bug**；且 `DeviceNotSelected` 的正文已经写着正确的修法
  （"Name a device this machine has, or drop the operator that needs one"）。

## 4 默认（协调位的，不是定论）

**取 (ii)**，理由：**措辞错比类别错更贵——它会把用户送去报一个不存在的 bug**。
事实（卡被占）已经被底层正确地算出来并写成人话，问题只是"用哪个信封"；而现成的信封就在表里（`0x0001AB`），
连修法都写好了。若作者认为"环境状态"值得机器可判，(i) 可以在此之上再加，不必先做。

### 4.1 (ii) 之后用户会看到什么（**仍有一处半真，记在这里**）

换类后用户看到的是 `RuntimeDiag::DeviceNotSelected`，正文模板（`registry.tsv:565`）是
`No device to run '{0}' on: {1}.`，`{1}` 会是那句「CUDA device 0 has no free memory for a context…」。
⇒ **它比 `PassInternalError` 好得多**（不再劝人报编译器缺陷、不再说"编译器缺陷"），
**但仍然不说"被占"**——它说「没有设备可跑」，而事实是「有 8 台设备，其中默认的那台被别人占着」。
**要不要让用户直接读到"被占"这两个字**，是本页 (i)/(ii) 之间还没裁的那部分，**不属于"换类"这一笔**；
换类只解决"信封类别"，不解决"信封上的措辞"。

## 5 裁定前不改什么

`src/`（含 `cuda_backend.cpp`、`registry.tsv`、`capability.h`、`module.cpp`）、诊断生成物、计划、探针、
`known_fail` 全部零改动；本页与另一页都只是读数与选项。

## 6 一句话

**同一条失败被两个正确的模块各处理了一半：底层把事实说清楚了，上层把事实归错了类；合起来读，是
「请把程序和 pass 列表报给编译器作者」——而真正该做的是等另一个进程把卡放开，或者换一张卡。**
**更细一层：`registry.tsv:560-565` 早就写着"什么都没点名、而操作需要设备"该报 `DeviceNotSelected`；
这条被占的路径只是没走到那一行。**
## 答复（决策者，2026-11-29）

不该。"卡被别的进程占着"是运行环境的状态，不是编译器缺陷，报成 `PassInternalError` 并劝人报 bug 是错的信封。病在产出处：`cuda_backend.cpp` 对这一种失败抛了裸的 `std::runtime_error`，而同文件的另外两种失败都用了专用类，于是它越过了算子边界，落到遍的兜底。

不新造类别。"被占"与"没有设备"让程序做的是同一件事（换一台、退回 CPU），区别只在原因，原因已经写在那句话里。修法：这里抛 `DeviceUnavailable`，消息就用现成的那句（`CUDA device 0 has no free memory for a context …; another process is using it -- see nvidia-smi, or name another ordinal with --devices`），由 `deviceKernel` 与 `checked()` 照现有映射交回错误值。顺带一条规则：算子里的环境失败一律变成错误值或运行时诊断，越过算子边界的只应是真的缺陷；`PassInternalError` 这条兜底不动。

验收：在卡被占的宿主上，那条用例得到的是 `DeviceUnavailable` 的错误值（`match` 接得住），stderr 里没有 "internal error" 与 "report the program"。
