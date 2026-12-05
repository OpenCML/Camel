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

- 2026-12-04 05:20（协调者） **C2（图 8）当晚的结论：前向上设备、反向卡一条 shape 错（`D-1204-92`）**：
  - **五条流水线（`D-1204-90`，全部 `std::macro` 开头，`with_grad` 提升版程序 `four_stage_withgrad.cml`，200 步）**：C0 `std::macro std::fvm`、C1 `std::macro jit::compile std::fvm`、Rjit `std::macro std::jit` **全部 exit 0 且数值逐位相同** `1.2039867487005156 / 0.29990962848831626`；**C2 `std::macro jit::compile tiles::compile std::fvm` exit 1**、C3 走不到。
  - **C2 的三段三种结局**：`scalar` exit 0 但 `device cpu / kernels 0`（不调 `logits`）；**`eval` exit 0、`device cuda:0`、`device kernels 8`、`compiles 1`、`logits` 13 块 `body":"device"`**（两次运行 8/8 一致）；**`train` exit 1** — `error[RuntimeDiag::RuntimeError]: nn.sgd: sgd: gradient shape differs from its parameter.`（`--devices 0` 与 `--devices cpu` 同样、去掉 `jit::compile` 同样）⇒ **反向/更新 71 块全 host**。
  - **根因候选**：`tiles::compile` 对 macro 展开后的 jvp/transpose 图做 lower 时把梯度 shape 弄丢（不是设备问题）。**已派一条并行车道查根因**（13:30 前修好且 C2 在 GPU 窗里 `kernels>0` ⇒ 补测图 8 的 C2；修不好就照“未取到”）。
  - **census 在 macro 之后 `gap=7`**（`add_stated / full / matmul_stated / mul_stated / one_hot / sum_stated / where`）：macro 把规则**展开进程序自己的图**，所以“census 只数程序自己的图、跳过 `rulesets.*`”那条口径**做了也治不了**（缺口已不在 `rulesets.*` 图里）。改动存 `D:\Temp\census-scope.patch`、未提交；口径与缺口定版后再定。
  - **图 8 的写法（决策者 `D-1204-92` 定）**：C2 写**未取到** + 两条缺陷；C0/C1/Rjit 三条照用（逐位相同正是“改写没换算法”的证据）；正文允许一句“手写反向的同一训练步在设备上能跑（`kernels 4012`、RTX 4060 Ti）”作**存在性证据**，明确标“不是 `with_grad` 路线”、**不进图 8**。
  - **五条缺口卡 `C-1204-76` 按实测收敛为 2 个**（`tensor:full`、`tensor:one_hot`，只在 labels-CE 的 VJP 里）；`nn:sgd` 与 `nn:softmax_cross_entropy_labels` **已是设备算子**；`tensor:numel` 是 **static 不是缺口**。

- 2026-12-05 16:48（协调者） **`lane/d271-tiles-postfreeze` 判：已被接管的版本取代，不排合并，留档不删**（插件按“交回后等 19.6 小时”点名，四问作答）：① 它 8 笔里 **7 笔已在 integration 尖上**（`git cherry -v origin/integration 092c45e57e` 的 7 个 `-`，`patch-id` 逐笔相同、`range-diff` 打 `=`）；② 剩下 1 笔 `Let the HotSpot programme carry its stencil inputs as ordinary values`（`benchmarks/rq2/hotspot/hotspot.cml +20 −35`）**已由 `lane/tiles-backward-takeover @ 82c56d5caf` 带上**，并推到 `dm/review-tiles-postfreeze` 供决策者读；③ 决策者 `D-1205-021` 已读完 `dm/review-tiles-postfreeze @ 82c56d5caf` 判“可合，随下一批”；④ 因此**没有可合的东西**，原枝留档（不删：它属于负责人那边的 tiles 车道，删枝要经它）。合并后按 `D-016 ④` 读一次 `HotSpot` 第二步与 `MNIST` 设备计数，**只记账**；第二步若不再是 `0/0` 记缺陷卡归引擎、不回退程序。
