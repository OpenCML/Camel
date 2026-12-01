# D-1201-110 N1：训练链（a、b、c 三项；d 未做）

构建机、不计时。树 **`a238be3135`**（`origin/integration`，另加 2 个未跟踪文件：下面 a 的程序与探针计划 `test/plans/probe/n1.plan.toml`）。
机器：构建机 `/home/zjwei/camel-work/cond-262`，`camel` sha256 `ced90534d256`（built 2026-12-01T16:50:43+08:00）。
层与后端：`-Plan test/plans/probe/n1.plan.toml -Tier slow -Jobs 2`；`std::fvm`、`std::nvm` 与 RQ2 的 C0/C1/C2/C3 各自在下面写明。

**总览**：4 条探针全部 PASS（`[SUMMARY] total: 4, pass: 4, fail: 0`）。整条链每一步都“提交成功、没被拒”——**没有任何一步被拒**。

---

## a. 对 loss 施加 `opt::cse` 前后，`with_grad` 的梯度在同一输入上

程序：`benchmarks/cc/n1a_grad_after_cse.cml`（未跟踪）。损失里同一个表达式写成两遍
（`xs() @ w + b` 与再次 `xs() @ w + b`），正是公共子表达式遍该合并的形状；两份梯度都用
`autodiff::with_grad` 在同一组参数上取，然后逐元素比，分母下限取 `1e-12`。

命令原文：
```
camel benchmarks/cc/n1a_grad_after_cse.cml std::fvm
camel benchmarks/cc/n1a_grad_after_cse.cml std::nvm
```

| 后端 | loss（未 cse） | loss（cse 后） | 梯度 w 最大相对误差 | 梯度 b 最大相对误差 | 比较元素数 |
|---|---|---|---|---|---|
| `std::fvm` | 7.464375019073486 | 7.464375019073486 | **0.0** | **0.0** | 12 |
| `std::nvm` | 7.464375019073486 | 7.464375019073486 | **0.0** | **0.0** | 12 |

原文（两后端同一行）：
```
CAMEL_N1 a loss_plain=7.464375019073486 loss_cse=7.464375019073486 grad_w_max_rel=0.0 grad_b_max_rel=0.0 compared=12
```
**读法**：`opt::cse` 在这一步上**逐位不改梯度**（不是"在容差内相等"——差值就是 0）。

---

## b. 带 `jit::compile` 与 `tiles::compile` 的完整训练，对照不做这两步

用的是仓库自己的两个驱动，不另写量具：
`benchmarks/rq2/four_stage_check.py`（C0/C2/C3）与 `benchmarks/rq2/c1_jit_invoke.py`（C0/C1，一轮）。
两者比较用的都是同一个 `compare_dirs`。

命令原文：
```
python3 benchmarks/rq2/four_stage_check.py --camel <camel> --out <dir>
python3 benchmarks/rq2/c1_jit_invoke.py --camel <camel> --out <dir> --rounds 1 --max-delta 100 --max-peak 100
```
（后者 `--max-delta/--max-peak` 放宽：此项只要“两条臂是否一致”，墙钟不是本题的主体，构建机的窗口也不净。）

**C1 = `std::macro jit::compile std::jit hot_threshold=0`（`#jit` 在 `section_scalar` 上）**

| 段 | C0 exit | C1 exit | C1 值 |
|---|---|---|---|
| read | 0 | 0 | samples=256 features=16 labels=256 w1=512 w2=128 x_sum=2215.0764 y_sum=198.0 |
| scalar | 0 | 0 | features=16 mean_of_means=0.5407902 mean_of_stds=1.5072826 |
| train | 0 | 0 | loss_first=1.2039867487005156 loss_last=0.29990962848831626 |
| eval | 0 | 0 | loss=0.29990962848831626 logits_sum=-192.71596 logits_mean=-0.18819918 |

一致性（RQ2 现有规则：`compare_dirs` 报 `same` / 差多少）：
```
C1_ROUND 1 consistent params_vs_C0=same max_abs_diff=0.000e+00 logits_vs_C0=same max_abs_diff=0.000e+00
C1_INVOKE 1 reuse=1 refused=0 jit_exec=yes
```
⇒ **一致，最大误差 0.000e+00**；且 `jit_exec=yes`、`reuse=1`、`refused=0` 说明 C1 那一臂**真的走了
`jit:exec` 并复用了准备好的版本**，不是"标了 `#jit` 但没生效"。

**C2 = `std::macro tiles::compile std::fvm`（`#gpu` 在 `logits` 上）**

| 段 | C0 exit | C2 exit | C2 值 |
|---|---|---|---|
| read / scalar / train / eval | 0 | 0 | 与 C0 逐字段相同（见上文 C0 行；`C2 all 0  all four sections exited 0`）|

一致性：
```
C2 train 0 params_vs_C0=same max_abs_diff=0.000e+00
C2 eval  0 logits_vs_C0=same max_abs_diff=0.000e+00
```
另有两行只说明"在哪跑、值没变"，**不是失败**（脚本本身因此退 1）：
- `C2_cpu eval 0` —— 只用主机跑 evaluation，值与 C0 相同；
- `C2_device0eval 1` —— 本机没有 CUDA 卡（`the evaluation section on CUDA ordinal 0`）；
- `C2_compileeval 1` —— `tiles::compile accepted the marked body (no GpuScopeUnsupported)`，编译形态只在内存里，无 `.cubin`/`.ptx`。

⇒ **C1、C2 与 C0 都一致，最大误差 0.000e+00**。

---

## c. 训练好的网络经 `onnx::model` 导出交 ORT 运行

同一驱动 `four_stage_check.py` 的 C3 行（导出 `eval` 段的前向，ONNX Runtime 从 Python 侧驱动）：

```
[rq2] C3 eval 0 logits_vs_C0=same max_abs_diff=0.000e+00 ORT inputs=['input'] shape=[256, 4]
```
⇒ **一致，最大误差 0.000e+00**；ORT 这一侧确实跑起来了（`inputs=['input']`、`shape=[256, 4]`）。
注：脚本自己写明"language 还没有 ONNX 运行侧，这一行由 Python 驱动"，所以 ORT 的比较是在 Python 里做的，
原生一侧是 C0 的 `eval` 段。

---

## 交付字段（逐项）

| 项 | 命令原文 | 后端与层 | 树 | 机器 |
|---|---|---|---|---|
| a | `camel benchmarks/cc/n1a_grad_after_cse.cml std::fvm` / `std::nvm` | `-Tier slow`，fvm 与 nvm | `a238be3135` (+2 未跟踪) | 构建机 |
| b(C1) | `python3 benchmarks/rq2/c1_jit_invoke.py --camel <camel> --out <dir> --rounds 1 --max-delta 100 --max-peak 100` | `-Tier slow`；C1 的遍：`std::macro jit::compile std::jit hot_threshold=0` | 同上 | 构建机 |
| b(C2)+c | `python3 benchmarks/rq2/four_stage_check.py --camel <camel> --out <dir>` | `-Tier slow`；C0/C2/C3 | 同上 | 构建机 |

## d. 第二次运行用入口 `--arg` 绑定训练好的权重 ⇒ `std::opt` 特化 ⇒ 再施加 `rewrite<[matmul_int8]>`

三步，`-Jobs 1` 顺序跑（三步都 PASS，没有一步被拒）：
1. `camel benchmarks/cc/n1d_save_weight.cml std::fvm` —— 三次玩具梯度步（`q_a1_inline_capture.cml`
   的 `train`）把权重训练出来，`save_npy` 写到 `benchmarks/artifacts/rq2/n1d_w.npy`；
   训练出的权重是 `[[1.2187, 2.5103], [3.0729, 4.6561]]`（`0.9^3 = 0.729` 的残差，与手算一致）。
2. `camel benchmarks/cc/q_e_pass.cml --arg w=benchmarks/artifacts/rq2/n1d_w.npy ${case} std::opt std::fvm` —— 原生；
3. 同上再加 `q_e_pass::quantize`（程序里 `export func quantize::<F>`，body 是 `f->rewrite<[matmul_int8]>`，
   `main` 带 `#[change_precision]`）—— 量化。

`--arg` 的作用正是"绑定成常量"：`q_e_pass.cml` 的头写明 `--arg` 是"以 `w` 的值作为常量实参、
从根图对 `main` 发起一次调用"，所以 `main` 自己的图里 `w` 仍是 PORT，**只有在 `std::opt` 特化之后**
`main` 的那份拷贝里才握着常量——rule 看到常量才可能改写。输入取自时钟（`float(now() - now())`），
乘积折不掉。

两次打印的矩阵：
```
native  [[2.7551494188785552, 4.838348802995682], [6.450474999999999, 9.939775000000001]]
quant   [[2.749665065879334,  4.821079326875191], [6.461713582677166, 9.93545748031496]]
```

| 元素 | 绝对差 | 相对差 |
|---|---|---|
| (0,0) | 5.484e-3 | 1.99e-3 |
| (0,1) | **1.727e-2** | **3.57e-3** |
| (1,0) | 1.124e-2 | 1.74e-3 |
| (1,1) | 4.318e-3 | 4.34e-4 |

**最大绝对误差 1.726948e-2，最大相对误差 3.569e-3。**

**界（按规则自己的声明写，不自推）**：`src/stdlib/rulesets/int8.cml:14` 写"每个元素的误差至多是
`s / 2`"，`:17` 写 `s = max(|w|) / levels`，`:69` 写 `levels` 的默认值 `127.0`（int8 的正半轴）。
本次 `max(|w|) = 4.6561` ⇒ `s = 0.036662205`，**`s/2 = 0.018331102`**。
实测最大绝对误差 `1.726948e-2` **落在 `s/2` 之内**（是它的 94.2%）。规则没有为"点积长度的累加"
另立一个界，所以这里只报它声明的这一条，不另推。

**与 RQ3 待测量化精度合成一条读数**：同一套界（`s/2`，`s = max|w|/127`）在 RQ3 的
`rulesets.int8` 计量上也成立；本节给的是"特化后的常量权重"这一路，RQ3 给的是"权重量化后整表推理"
那一路，两条共用同一个界，读数可以并排。

---

## 还没做

- **N2**（`vmap`/`reinterp` 批处理正确性：程序数/样本数/最大误差，至少一个数据相关循环或分支的程序；
  能做就对 JAX）与 **N3**（同一 pass 两种用法：命令行一次、程序内一次，比图同构与运行结果）未开始。
---

## 结论段：`--arg` 的"两步特化"（比数字本身重要）

`--arg` **不**把权重变成 `main` 图里的常量：它是"以 `w` 的值作为常量实参、从根图对 `main` 发起一次
调用"（`benchmarks/cc/q_e_pass.cml:1-5` 原文），所以在 `main` 自己的图里 `w` 仍然是 **PORT**。
`rewrite<[matmul_int8]>` 看到常量才有可能改写 ⇒ 它**必须**排在 `std::opt` 之后：特化把 `main` 的
那份拷贝握上常量，rule 才在该拷贝上命中。两步缺一不可：
1. `--arg` ⇒ 根图给的常量实参；
2. `std::opt` ⇒ 特化出"握着常量"的那份拷贝。
这也是 d 这一步为什么用 `--arg` 而不是在程序里写权重字面量：字面量在 `main` 的图里本来就是常量，
证明不了"训练好的运行期权重"这一路。
