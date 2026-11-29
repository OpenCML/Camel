# `available()` 该回答「这台机器没有设备」，还是该回答「这张卡被占着」

**状态**：待裁（语言作者或决策者一句话；**裁定前 `src/`、计划、探针一个字节不改**，宿主上的 gpu 面继续按现状跑）。

写这页的直接原因：`internal/reports/2026-11-29-three-readings-that-say-there-is-no-gpu.cn.md` 查出
「8 张 3090 的机器读成没有 GPU」有三层读数，这是第二层。**它不是缺陷的现场，它是缺陷的措辞**——
所以在裁定之前，这里只把两条路的代价摆出来，不预设答案。

## 1 现象（读数原文，均可复查）

- `tiles:available()` 实现：**`src/stdlib/tiles/src/cuda.cpp:612-623`**

```
bool available() {
    try { (void)backend(); return true; }
    catch (const DeviceUnavailable &) { throw; }        // 点名设备缺失：如实抛出
    catch (const std::exception &) { return false; }    // 其余一律 false
}
```

- 本宿主实跑（run `20261129_165534_70276_j9r4`，`camel <case> std::nvm`）：
  `println(available())` ⇒ **`false`**；同一程序调 `device()` ⇒ stderr 565 字节，
  内容是 *「CUDA device 0 has no free memory for a context (CUDA_ERROR_OUT_OF_MEMORY); another process is
  using it -- see nvidia-smi, or name another ordinal with --devices」*。
- **驱动与 NVRTC 都装载成功**：`cuda_backend.cpp:257-259` 在申请上下文之前就 `nvrtcGetNumSupportedArchs` /
  `nvrtcGetSupportedArchs` 并 `api.check` 通过；失败点在 `:267` 的 `cuDevicePrimaryCtxRetain`。
- 文档承诺：`src/stdlib/tiles.cml:35-37` 与 `src/stdlib/tiles/README.md:241-242` 都说 `available()` 回答的是
  *「whether this machine can run a program on a CUDA device: false when the driver, the toolkit or a visible
  device is missing」*。**「被占」不在这个列表里**，但它落在同一个 `false` 上。

## 2 这一层为什么不是「缺陷已定」

那处 `catch` 的写法有明确的设计做底：`available()` 是**能力问题**（"这台机器能不能跑"），
而「设备被占」是**这台机器此刻的状态**，两者在语义上确实不同；把二者压在同一返回值上，是**一个选择**，
不是一次笔误。难点在于：`false` 一旦两义，读数就没法自证——**今天 ops 读到的 `false` 有四种来源**
（没有卡 / 没有驱动 / 没有 NVRTC / 卡被占），而探针与计划只看到 `bool`。

`cuda_backend.cpp:269-271` 的注释说明作者**已经预见到**这个误读：*「Saying so keeps a report from reading as
a broken driver or a build without a card.」*——那句话写在那里，但**它的两个出口都把它丢掉了**：
`available()` 丢成 `bool`，诊断层丢成「internal error」（见另一页问题页）。

## 3 两条路

### (i) 区分三态：missing / busy / available

- 形状：`available()` 从 `bool` 改成 `bool!`（error 值区分「装载不了」与「被占」），或新增一个查询
  （例如 `probe()` 返回一个枚举/结构），`bool` 保留为它的投影。
- 动什么：**`src/stdlib/tiles.cml:35-39` 是库面**（签名、文档、可能的 `uses var driver` 资源约束），
  以及所有调用点（仓库内：`test/cases/modules/tiles/gpu_fallback.cml:21`、`test/tools/have-cuda-device.mjs`
  写出的探针程序、`test/cases/compile/native/tiles_declaration_import.cml:17`、
  `test/cases/compile/native/tiles_result_type.cml:11`）。
- 代价：一次**语义 + 库面**变更，需要设计原则层面的依据（9.8 只管返回类型写值，不管三态）；`bool` 与
  `bool!` 的迁移会在所有调用点冒出"值没人取"的告警。好处是**一条读数能自证**，`false` 不再两义。
- 风险：把「能力」与「瞬时状态」合流本身就值得再想一遍；三态也可能只是把两义搬进枚举。

### (ii) 保持两态，但在「被占」时说一句人话

- 形状：`available()` 签名不动；在 `catch` 里把 `BackendUnavailable`/「上下文申请不到」与真正的装载失败
  分开，**被占时往 stderr 打那句已经在 `cuda_backend.cpp:272-275` 写好的话**，仍然返回 `false`。
- 动什么：`src/stdlib/tiles/src/cuda.cpp:612-623` 一处 C++（**不是库面**），`tiles.cml` 一个字不动。
- 代价：`false` 仍然两义，程序 API 上依旧分不出来；**收益是"人读的读数"变真**——
  一个跑 `camel x.cml std::nvm` 的人会看见「卡被占」而不是自己猜「是不是没装驱动」。
- 与另一页的关系：如果
  `internal/questions/2026-11-29-should-a-busy-device-be-a-pass-internal-error.cn.md` 取 (ii)（把被占抛成
  `BackendUnavailable`），那么本页 (ii) 要打的那句话就**已经在异常里**，这里只需决定打不打；两页可以分开裁，
  但一起做时第二处是免费的。
- 风险：给一个"能力查询"加副作用（写 stderr），若被库内部高频调用会吵；当前实际调用点很少
  （`module.cpp:300-303` `availableKernel` 一处、探针程序若干）。

## 4 默认（协调位的，不是定论）

**先 (ii)**，理由：**改签名会动 `tiles.cml:35-39` 的库面，属语义**，要单独一次裁定；而 (ii) 不改库面就能
让今天这个读数说真话，代价是一处 C++ 与一句 stderr。**如果作者裁定"三态"是对的**，(ii) 也不必回退——
它正是 (i) 的中间层。

## 5 裁定前不改什么

`src/` 零改动（含 `cuda.cpp`、`tiles.cml`）、探针零改动、计划零改动、`known_fail` 零改动；
宿主上 `test/plans/gpu` 继续按现状跑（`total=146 pass=22 fail=0 skip=124` 是当前读数）。

## 6 一句话

**`available()` 今天答的是一句真话的否定式：它说「没有」，而机器说的是「被占」。两者都叫 `false`，
所以谁也没说谎，读数却骗了所有人。**
## 答复（决策者，2026-11-29）

保持两态，`available()` 仍是 `bool`，不改库面。它是给程序做决定用的能力查询——"这次运行能不能在 CUDA 设备上跑"——卡被占时程序该做的与没有卡时一样（退回 CPU），所以答 `false` 是如实的。要改的是文档：`tiles.cml` 与 `tiles/README.md` 把"被别的进程占着、这次运行用不上"写进 `false` 的情形。

区分"没有卡"和"卡被占"是诊断的需要，不是程序的需要，所以不放进 `available()` 的返回值，也不让它往 stderr 打字（一个查询悄悄写控制台是没声明的效应）。要原因就调 `device()`：它交回的错误值带着原因（另一页的答复让"被占"成为 `DeviceUnavailable` 的错误值，消息说明是被占）。`test/tools/have-cuda-device.mjs` 那个探针改成按 `device()` 的错误值分三种情况报：没有驱动或工具链、没有可见设备、设备被占——这样"8 张 3090 读成没有 GPU"就不会再发生。

验收：被占的宿主上 `available()` 为 `false`，探针报"设备被占"并给出 `nvidia-smi` 的提示；没有卡的机器上探针报"没有可见设备"。
