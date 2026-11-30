# 06:00 的账（11-30）

读数所属尖端：`origin/integration = 162f721436`（本页落笔时）；全层日报读数的尖是 `develop = 887ea7f867`。

## 一、04:44 以后进了什么

`integration` 从 `887ea7f867` 起只进了文档与协调者的账：

| 笔 | 内容 |
| --- | --- |
| `e0da91357e` | `edit` 块的值类型从来不带效果（① 的页，`task-543`） |
| `d70eff9f4d` | `fannkuch` 在默认路径上跑不完，`n=2` 也是 |
| `18f7312ffb` | `task-374` 的改法单（四节：现状签名、要改三处、判据、四笔顺序） |
| `353b064e0d` | backlog 十六条"在做"的账（五条收掉、两条卡住、十一条补现状） |
| `162f721436` | void 图在 `exit` 处按**声明**的出口类型拒绝 |

代码一笔没进 —— 下面第二节就是为什么，以及现在的状态。

## 二、车 1 与车 2

- **车 1 第一版读数全绿，推送被拒**：`seat/batch125 = c54024cfeb`，`4545 例 / 2 红 / 0 新红`，但基是 `3b7cbfe0b6`，
  而 `integration` 在那 14 分钟里走了三笔 ⇒ `non-fast-forward`。按"不链式重试"的规矩没有重试。
- **车 1 第二版在跑**：基 `162f721436`，a7 取第 5 个尖 `4f3632a26d`，`cc-forward-backward = 39c9733a2d`，
  车 `seat/batch126 = f871c6a819`，五道闸全 0；读一次约 12–15 分钟（4545 例）。
- **车 2 还没上座位**：2 号位从 05:02 起在跑全层日报读数，是它挡住了车 2。改法：日读数今后只在**没有车等座位**时跑。

## 三、这一刻在飞

- 全层日报读数（`887ea7f867`，05:02 起）：**06:00 时仍在跑，已见 45 条 FAIL**，慢层长用例（`sorted_output.fvm` 237 s）把时间拉长。
  本页不先给数 —— 等它落，另出一张 `<date>-daily-all` 记录与逐名比。
- 合并对列（车 1 落地后按"一车多枝 + 前缀二分"起车 2）：`inline-variadic @ 63a7a28903`、`funcvalue-text @ 80e4f4da73b9`、
  `block-identity-case @ 9c8f7bd252d4`、`scheduler-pass-diagnostic @ 14359091bff0`（19 笔、族载体）、`each-reason-code @ 95194610b4`、
  `of-newest-first @ fdc15dd13ab1`、`memory-exhausted-says-reserved @ 9bfae631f304`、`phases-mean-golden @ dd27200dc5`、
  `onnx-run @ 3a3be592c8`、`export-model-one-road @ 5249c4770250`、`ssa-path @ c9fc06dd3f3b`、`stdlib-reds @ 6663a2d003`、
  `include-one-root @ bf77b93bfc`（末位：两处生成物要重生成）。

## 四、今夜推进的三个缺陷（都不是"看起来对"的结论）

1. **`fannkuch` 跑不完**：`std::nvm` 与 `std::fvm` **各自一条命令都超时** ⇒ 排除单侧执行器，指向建图侧，
   与用例头写的机制（同块里写 `count[rr]` 再读、读到写前的值）一致；现名 `DEFECT-nested-loop-array-write-read-stale`，
   旧名作废、不留别名；`n=2` 也跑不完，所以"`n=2` 逐字节不变"这条钉子作废。
2. **`find-race-lowering` 带出 2 条新红**：干净尖 `5/5`、枝尖 `3/2`；只错 `interval_loop` 那一段（期望 `0 3`、实际 `0 0`），
   而 while 那一段 `0 2` 成立。读 `f28d297b04` 的正文才知道那笔是"while 的同类缺陷的修复"，`intervalSpace` 那条路根本没接上
   `noteLoopStateWrite → head next-state`。修点在 `builder_control.cpp` 的 `intervalSpace` 分支。
3. **反向导出（C4）从崩溃走到第二道门**：139 的真因不是缺值，是**下标按槽号取而不是按列号**
   （槽 3 由序列承载、不占列 ⇒ 从槽 4 起每列错位一格 ⇒ 读到 `next` 之后的栈邻居）⇒ 一处 7 行的修；
   随后 `:struct/len_arr` 用"被承载数组的长度就是循环轮数"落地（轮数导出器早算过，不要 `Shape`+`Gather`）；
   现在前移到 body 里"收集状态绑到空值"那个端口。**模型仍未写出**，`1e-5` 的 ORT 比较本机做不了（宿主 python 无 numpy/onnx/onnxruntime）。

## 五、口径与规矩（这一夜改了的）

- `range-diff` 的 `<` **不是"已进尖"**：它是"新序列里没有这一笔"，成因三种（已在尖／被重写成新 sha／真丢），必须按 patch-id 与内容回答。
  实例：`4596d89bf2` 是换底前的旧 sha，尖上逐行命中 0、枝上 16。
- **"新增红"的许可证是"干净尖上同一个计划的读数"**；逐名比之前把红表读全（`pg93` 是四行，`pg94` 的红表只在 `d11e4cdfa1` 上）。
- 断言是"不满足就退出"，不是"打印一行继续"：`test "$(git rev-parse --abbrev-ref HEAD)" = "<枝>" || { echo STOPPED; exit 2; }`。
  两处新增到 `camel-lane` skill 的 §7⅞。