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

## 20:55 分工改掉（决策者 `D-1202-251`）：两侧各有经手人，协调者这条车道撤销

- 决策者把这件事拆成两侧，**两侧都不归协调者的车道**：
  - **tiles 侧**（算子覆盖、反向区域上设备、驻留、C2 端到端与读数）——**负责人专派的一个 AI 在负责人主工作树上做**，任务书是 `fsh-dev` 的 `internal/plans/2026-12-02-tiles-ideal-state.cn.md`；
  - **核心侧**（库变换在函数已知时由 `std::macro` 展开、派生区域继承标签）——**决策者的开发子代理**做。
- 因此 `lane/tiles-backward-vjp-pullback` 这条**空枝不用再排车道，已删**（`8f7516485f`、`ahead=0`、无提交、无工作树占用、无存档标签）。
- **事项保留**（判据不变，仍以它记两侧的读数）；**"无人经手"这一行按此理解**：不是没人做，是经手人不在协调者的车道里。
- **HotSpot 移植（H1）不受影响**，仍在 `cap-probe` 的 `lane/claims-h1-hotspot`。

- 2026-12-03 07:40（协调者） **确定性两步判（`task-692`，`D-1202-430`）**：tiles 的算术与 plan **逐字节确定**、逐元素对标量参考 **0 差**；不逐字节的只有第 7 行 `benchmark` 的 77 个计时字段。**不开缺陷行**；用例整洁度一条归 `misc`（第 7 行把计时打进 stdout）。宿主需 `--devices 6`（0–5 被 VLLM 占，属环境）。落 `internal/backlog.md` 的 `C-1202-91`。
