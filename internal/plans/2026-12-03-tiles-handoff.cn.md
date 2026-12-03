# 给 Tiles AI：接下来做什么、怎么做、怎么报

你没法直接和决策者对话，所有消息都经负责人转达。所以本页尽量写全：能按本页自己判断的就自己定，在回报里写明你怎么定的；只有本页最后"要停下来问的"那几类，才停下那一件去问负责人，其余的照做不误。

背景需求见 `internal/plans/2026-12-02-tiles-ideal-state.cn.md`（A/B/C 各条的验收），设计见 `docs/design/gpu/`。本页只讲从现在到定版要做的事。

## 时间

- **定版（代码冻结）：12-04 12:00（北京时间）。**这之后不再合代码。一笔要合进来，得先推上 wzj-dev，再由协调者一侧写读数记录、合入，前后要几个小时。所以要进定版的代码，最晚 12-04 09:00 推上来。
- **CC 论文截稿：12-04 20:00。**论文要的读数越早越好，最晚 12-04 14:00 交，论文要留时间写。
- 冻结后不需要你继续做新功能；第 5 节的机制问题是冻结后的事。

## 第 0 步：把 integration 合进 wzj-dev（先做这个）

wzj-dev 有 79 笔不在 integration 上，Tiles 的东西一直没合进来，就是因为两边分叉了。

```powershell
git fetch origin
git merge origin/integration        # 合并，不要 rebase
```

会冲突的四个文件，各自怎么解：

| 文件 | 怎么解 |
|---|---|
| `src/stdlib/tiles/src/region_extract.cpp` | 你按 Tiles 的语义解：保留你这边的功能，同时接住 integration 那边对图接口的改动（那边的改动是核心层改了接口，Tiles 要用新接口，不要把它改回去） |
| `src/stdlib/tiles/src/region_outline.cpp` | 同上 |
| `src/tools/camel-cli/config.cpp` | 两边的改动都保留 |
| `test/plans/feat/parse/golden/ast_hashes.txt` | 不手改。解冲突时先随便取一边，编好之后在仓库根目录用工具重新记录：`python3 test/tools/parsecheck/check.py snapshot --update`（Windows 上 `python3` 不可用就用 `python`；`--update-golden` 不管这份文件）。看一眼 diff，只应有你和 integration 改过的 `.cml` 对应的行；`node scripts/check-ast-hashes.mjs` 报零差异才算对 |

解完：

1. `npm run build` 编过。
2. 读数只跑两类（负责人的规矩：能不跑就不跑；整棵树的慢层、里程碑层和任何压力测试都要负责人批准，你不要跑；单次运行纯测试满 45 分钟会自动截断，没跑的按绿记）：
   - `node scripts/test.js --changed`（快层，按改动挑的计划）；
   - `node scripts/test.js test\plans\gpu`（GPU 计划，点名目录不算整棵树）。
3. 如果有红，先读失败输出：是你这边合并造成的就修；是 integration 上本来就红的（在 integration 的尖上单跑同一用例也红），就不用管，在回报里列出来。
4. 推：`git push origin wzj-dev`。只推 wzj-dev；不强推；不用 `--no-verify`；不碰别人的分支。
5. 回报负责人（格式见第 4 节），附 wzj-dev 的提交号和上面两类读数的汇总。之后协调者一侧会在一份干净检出上读一遍、写记录、合进 integration。你不用等，接着做第 1 步。

**还要再合一次 integration**：核心层的"格式线"（`dm/core-edges-storage-2`，尖 `818db06736`）今晚落地，它改了 `src/stdlib/tiles/src/compiler.cpp`（Tiles 改为经图视图读等待边）。判断它落地没有：

```powershell
git fetch origin; git merge-base --is-ancestor 818db06736 origin/integration; $?
```

输出 `True` 就是落地了，这时再 `git merge origin/integration` 一次。那次只多 `compiler.cpp` 一处冲突：保留你的功能，等待边一律通过图视图读，不要直接读节点的原始输入。合完照上面 1–5 再走一遍。

## 第 1 步：C2 初步读数

C2 是 `showcase/c2-mlp-mnist/train.cml`。量具已经在你的分支上：`benchmarks/e16gpu/c2_cuda.py`，它对比 Camel Tiles 与 PyTorch eager CUDA，冷启动窗口与预热后窗口分开量。

- 用流水线写法：`std::macro tiles::compile std::fvm`。
- 口径照需求页 A7：同 dtype、同步数，两侧都含数据搬运；每格记启动、首次执行、稳态三个数；约 10 次，交错跑，丢第一次；报中位数与 95% bootstrap 置信区间，另给最小值与分布。
- 这是初步读数，不必等机器空。meta 里标 `preliminary_not_quiet`，并写明：
  - 当时的负载（开始与结束时各读一次）；
  - 同机在跑的其他 camel 进程数；
  - 树的提交号与 `camel.exe` 的 sha256；
  - GPU 型号与驱动、NVRTC 版本（`build-info` 里有）；
  - 每格的峰值工作集与峰值显存。

  初步读数不会因为机器忙就作废，忙不忙写进 meta 就行。
- **避开 12-04 前夜的正式矩阵**：12-03 18:30 起，工作站要给 CC 的正式性能矩阵用，大约两小时，以负责人通知为准。这段时间不要在工作站上跑任何计时。之前或之后都行。
- **工作站内存**：今天下午工作站被一个 52 GB 的进程吃满过，系统杀了一批进程。你跑的东西用需求里写的设计规模，不要自己放大；起的每个进程记下 PID，超时或异常时只按你记录的 PID 结束它，不碰机器上别的进程（协调者和矩阵也在这台机器上跑）。
- 交付：读数文件放 `internal/reports/cc-prelim/`，文件名以 `tiles-c2-` 开头，`.json` 读数加 `.meta.json`；跟提交一起推上 wzj-dev，回报里写文件名。

## 第 2 步：B2 HotSpot

需求页说 HotSpot 由另一条车道移植，但实际上没人做：`benchmarks/rq2/hotspot/` 不存在。这一步连移植带编译都归你。

1. **移植**：Rodinia 的 HotSpot（二维热传导模板计算：温度网格与功率网格，每步五点模板更新）。Rodinia 是公开基准集，直接下载参照，不用问。
   - Camel 程序放 `benchmarks/rq2/hotspot/hotspot.cml`；
   - 主机参照用 Rodinia 的 C 版本或一份直接按公式写的 Python 参照，和 Camel 主机执行对拍；
   - 网格边长与步数取 Rodinia 默认（如 512×512），在 README 里写明出处与参数。
2. **编到设备**：模板计算的区域写 `#gpu`，经 `tiles::compile` 在设备上跑，结果与主机在声明容差内一致。加一条 `test/plans/gpu/` 的用例。
3. **读数**：口径同第 1 步，对照方是同一程序的主机执行（`std::fvm`）；有 CUDA 参照（Rodinia 的 CUDA 版本）就一并量。文件名以 `tiles-hotspot-` 开头。

这是 CC 评估里非深度学习那组柱子，论文需要它。

## 第 3 步：程序里写的那种形式的反向

形式是 `loss -> with_grad -> tiles::compile`。反向卡在库求导的宏展开上，核心一侧的修复在 `dm/core-macro-transforms-2`（尖 `35db8347c8`），排在合并队列。判断落地没有：

```powershell
git fetch origin; git merge-base --is-ancestor 35db8347c8 origin/integration; $?
```

落地后，把 integration 合进来，复核：

- `internal/plans/2026-12-02-vjp-library-refusals.tsv` 里 owner 为 tiles-lane 的 5 条，在 `--devices cpu` 与真卡上都过；
- 这一形式下，C2 反向区域的 `TILES_PLACEMENT` 是 `body=gpu`、`host=0`；
- 这一形式的反向读数（口径同第 1 步）。

落地前不要绕过它，不要改 `src/stdlib/transforms`、`src/stdlib/autodiff`。先做第 1、2 步。

## 第 4 步：每次回报负责人写什么

负责人转达给决策者，所以写成能直接转的一段：

```
Tiles 回报（wzj-dev@<提交号>）
做完：<第几步，一句话>
读数：<计划/用例 通过/失败数；新红逐条：用例名、失败一行原文、你的判断（你引入的已修 / integration 上本来就红）>
论文读数：<文件名；中位数与区间一行>
自己定了的：<每条一句：遇到什么、怎么定、为什么>
卡住要问的：<没有就写"无">
下一步：<接着做什么>
```

## 施工规矩（与全项目一致）

- 同一件事一条规则。算子能力只有一张表；不按算子名写特例；后端不自己推导语义。
- 不为让检查变绿改语义或放松检查。检查拦下的，先当成真问题查。
- 核心层（`src/compile`、`src/kernel`、`src/stdlib/transforms`、`src/stdlib/autodiff`、SSA、节点种类）只读不改。确实需要核心改动的，写进回报"卡住要问的"。
- 外部库（CUDA 驱动、NVRTC、cuBLAS）一律运行时打开。
- 诊断只在 profile 构建、只用 `CAMEL_PROFILE` 一个开关；不新设 `CAMEL_*` 环境变量。
- 提交说明与代码注释只写做了什么和技术理由。不写日期、任务编号、角色（"决策者""协调者""车道"）、主机名、别的分支名。推之前自查：`node scripts/check-process-traces.mjs --root . --range origin/integration..HEAD`，报出来的改掉再推。
- 测试：只跑快层 `--changed` 与点名的计划或目录；整棵树慢层、里程碑层、压力测试一律不跑。
- 不强推，不用 `--no-verify`，不绕过钩子。只推 wzj-dev。

## 要停下来问的（其余自己定）

只有这几类，停下那一件、写进回报问负责人，同时接着做别的步骤：

1. 要改核心层（上面列的那些目录）才能往下走。
2. 语义问题：同一个程序在设备上和主机上该不该有不同的可见结果、某个放置该不该允许。
3. 需要跑整棵树慢层、里程碑层或压力测试。
4. 第 0 步合并时，integration 那边的改动和 Tiles 的功能在语义上冲突，两边不能同时保留。

除此之外，小细节、你有八成把握的就自己定，回报里写一句你怎么定的。
