# tiles-backward

## 2026-12-02 19:30 立项（协调者）

- 缺口用一条命令数出来（`tiles` 自带的 census，功能读数不是时间读数）：
  `camel --devices 0 benchmarks\cc\paper-data\mlp-e-size-gpu.cml std::macro tiles::compile tiles::census --arg n=64`
  → `TILES_CENSUS ops=16 device=7 gap=9`；device 组 `tensor:add broadcast_like matmul mean multiply relu sum_to`，gap 组 `nn:sgd tensor:cast_like gt matmul_grad_lhs matmul_grad_rhs numel ones shape zeros`。
- 堵住"反向"的是 `tensor:matmul_grad_lhs` 与 `tensor:matmul_grad_rhs`（matmul 的 VJP 两半）：没有设备程序，于是 `TILES_PLACEMENT {"graph":"forward.pb","body":"host","host":43,...}` 整个前向落回 host，而 `forward.fwd` 是 `gpu-required`。
- 程序侧后果：`forward.pb` 在 host 时每步仍有 1 次搬运（`transfers:1`）⇒ "反向在 host"同时意味着每步一次 device→host 往返，与 RQ2 的 −17% 要写在一起。
- 根因与 ONNX 那 10 条、C2 反向在 host 是**同一件事**（`D-1202-223`）：库求导交回的是"运行期变换调用"（`transforms:jvp/split/transpose` 留在图里、入参出参都是函数），导出与 `tiles::compile` 看到的不是前向+反向的复合张量图。上游解法（库的变换在函数入参静态已知时由 `std::macro` 求值、翻译类遍只吃展开后的图）归决策者的开发子代理；本事项负责 **GPU/tiles 侧**：反向算子的设备程序补齐（`D-1202-223` ⑤）、以及 C2 两种写法的读数（④）。
- 判据也改了：`D-1202-220` 的原判据 ①~④ 保留，`D-1202-223` 的 ④⑤ 并入本事项：反向图里新出现的张量算子不再分"反向根因/边界"两种待遇，统一按普通算子覆盖补齐；补不了的逐个给"可以留在 host"的判据。

## 2026-12-02 19:52 两条记录

- D-1202-225（tiles 现状那页）**已由决策者撤回**：他改为自己派子代理读代码，GPU 车道不做那页。本事项只保留 D-1202-220 的判据与 D-1202-223 的 ④⑤。
- 工作树：lane/tiles-backward-vjp-pullback 从当时 origin/integration 起，**尚未切工作树**（代码明早写；今晚只交 census 缺口）。
