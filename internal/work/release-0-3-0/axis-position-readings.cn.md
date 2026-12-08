# 轴是位置：五条读数

这页记一件事：`lane/release-0-3-0-axis-is-a-position` 那条改动（“轴是位置”）的五条判据读数。
**读数是改后与改前两侧各一次**，不是只看改后。两侧的尖：

| 侧 | 尖 | 与 integration |
| --- | --- | --- |
| 改后 | `e6af2883b6b36041bbdd6733a4d636c59604205b` | 不在 integration 上（ahead 1） |
| 改前 | `99e5ddcdb6b4580965bcf18e47c6e2673670a7c0`（改后的父，也是两侧的 merge-base） | 在 integration 上 |

改动本身是 4 个文件 +18/−13：`src/stdlib/rewrite/module.cpp`（采样器：`sampledRank = 1 + sampleIndex % 3`、`lastPosition = (sampleIndex % 4) == 3`、`axis = lastPosition ? sampledRank - 1 : std::min<int64_t>(sampleIndex % 4, sampledRank - 1)`）、`src/stdlib/tensor.cml`（两处措辞）、`src/stdlib/tensor/kernels/reduce.h`（一处措辞）、`test/plans/feat/modules/rules.plan.toml`（`axes -1 0 1 2` → `axes 0 1 2`）。

## 跑法

两侧同一条命令形状，`-Build release`、`-Jobs 1`、`-QueueOnTreeLock`：

```
pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <侧> -Plan <plan> [-Entry <entry>] -Build release [-Backends all] -Jobs 1 -QueueOnTreeLock -SlotWaitSeconds 1800
```

`-Backends all` 用在“逐后端”与“全量”两条：这四条计划里的条目本身写着 `backends = [...]`，不给 `-Backends all` 只跑默认后端、其余记 `back end not selected`。

## 五条判据的结论

| # | 判据 | 结果 |
| --- | --- | --- |
| 1 | `rules.accuracy_check_compares_error`、`rules.accuracy_library_passes_the_check` 按名字仍红，且**同一诊断/同一断言** | **不符**：两侧同名红，但红在**不同断言**上——改前是“报告里没有那一行”，改后是“那一行在、被量到、读作 `refuted` 并给了反例点”（完整报告段见下） |
| 2 | `test/plans/feat/modules/rules.plan.toml` 全量：逐条 `N pass / M fail`，与改前比除那两条外不掉一条 | 相符：两侧都 `total 123 / pass 121 / fail 2`，110 条条目逐条比 **0 条不同** |
| 3 | `index_semantics -Entry declaration_evaluator`：改后与改前**相等** | 相符：两侧 `EVAL total` 一整行逐字段相同（`mismatches=317` 在两侧都是 317，但判据是“相等”，不是 317） |
| 4 | `vmap_layout_ops_are_batched_through_their_written_arguments` 四后端全绿 | 相符：`nvm`/`fvm`/`jit`/`prl` 四行 `[PASS]`，`total 4 / pass 4 / fail 0` |
| 5 | `stated_sum_axis_negative_axis_refused` `[PASS]` | **未读**：构建在 `tiles` 的可执行文件上链接失败，计划阶段没跑（见下） |

## 判据 1 的原样行（两侧）

改后：

```
[FAIL] rules.accuracy_check_compares_error                   86.72 ms
    softmax_matrix reads `refuted`, declared `sampled`: proposition error bound, evidence counterexample, the right side is worse at (tensor<f32> [2, 3] {111.551, -13.714, 279.874, 112.507, 1e-30, nan}, 0): its error 0.0306803 exceeds the left side's 0.0306793 (ratio 1.00003), coverage beyond translation coverage: the property is over a whole tensor
[FAIL] rules.accuracy_library_passes_the_check              103.56 ms
    array_log_softmax_of_softmax reads `refuted`, declared `sampled`: proposition error bound, evidence counterexample, the rewritten left side is less accurate at (tensor<f32> [3] {3.4e+38, 912.352, 0}, 0): its error inf exceeds the original's 0 (ratio inf), coverage beyond translation coverage: the property is over a whole tensor
```

改前：

```
[FAIL] rules.accuracy_check_compares_error                  170.42 ms
    the report has no row named accurate_log1p
[FAIL] rules.accuracy_library_passes_the_check              113.27 ms
    the report has no row named array_log_softmax_of_softmax
```

同一个条目名，红的位置换了：改前红在“报告里没有 `accurate_log1p` 这一行 / 没有 `array_log_softmax_of_softmax` 这一行”，改后红在“`softmax_matrix` / `array_log_softmax_of_softmax` 读作 `refuted`、声明是 `sampled`”，并给了反例点。**这不符合判据 1 的“同一诊断/同一断言”**，所以停手报，不自己解释过去。

## 判据 1 的完整报告段（同一 entry，两种红）

`stdout.txt` 是 `check` 的完整报告，从各次运行的 `fail/modules.rules/<entry>/stdout.txt` 取回（本机落在 `test/results/fetched/<run>/`，被 `.gitignore` 覆盖，不进仓）。

### `rules.accuracy_check_compares_error`

改后（run `20261209_060848_42992_i0nm`），`stdout.txt` 五行：

```
sampled accurate_log1p: proposition error bound, evidence samples 100, worst error ratio 0.193, fired 8 of 8, coverage beyond translation coverage: the element type 'float' is not translated yet (the floating theory is S3)
refuted worse_log1p: proposition error bound, evidence counterexample, the right side is worse at (1e-300): its error 1 exceeds the left side's 5e-301 (ratio 2.2518e+15), coverage beyond translation coverage: the element type 'float' is not translated yet (the floating theory is S3)
sampled softmax_vector: proposition error bound, evidence samples 100, worst error ratio 1, fired 8 of 8, shapes [3], axes 0, coverage beyond translation coverage: the property is over a whole tensor
refuted softmax_matrix: proposition error bound, evidence counterexample, the right side is worse at (tensor<f32> [2, 3] {111.551, -13.714, 279.874, 112.507, 1e-30, nan}, 0): its error 0.0306803 exceeds the left side's 0.0306793 (ratio 1.00003), coverage beyond translation coverage: the property is over a whole tensor
sampled softmax_axis2: proposition error bound, evidence samples 100, worst error ratio 0, fired 8 of 8, shapes [2, 2, 2], axes 0 1 2, coverage beyond translation coverage: the property is over a whole tensor
```

改前（run `20261209_064805_17056_vl4q`）：**`stdout.txt` 是 0 字节**，一行都没有。所以 verify 的第一条断言“报告里有 `accurate_log1p` 这一行”当场失败——改前这条 entry 什么都没量到。

### `rules.accuracy_library_passes_the_check`

改后（run `20261209_062002_11848_eavx`），`stdout.txt` 五行：

```
sampled float_log1p<f32>: proposition error bound, evidence samples 100, worst error ratio 0.201, fired 64 of 64, coverage beyond translation coverage: the element type 'f32' is not translated yet (the floating theory is S3)
sampled float_log1p<float>: proposition error bound, evidence samples 100, worst error ratio 0.269, fired 64 of 64, coverage beyond translation coverage: the element type 'float' is not translated yet (the floating theory is S3)
sampled float_expm1<f32>: proposition error bound, evidence samples 100, worst error ratio 0.201, fired 64 of 64, coverage beyond translation coverage: the element type 'f32' is not translated yet (the floating theory is S3)
sampled float_expm1<float>: proposition error bound, evidence samples 100, worst error ratio 0.233, fired 64 of 64, coverage beyond translation coverage: the element type 'float' is not translated yet (the floating theory is S3)
refuted array_log_softmax_of_softmax: proposition error bound, evidence counterexample, the rewritten left side is less accurate at (tensor<f32> [3] {3.4e+38, 912.352, 0}, 0): its error inf exceeds the original's 0 (ratio inf), coverage beyond translation coverage: the property is over a whole tensor
```

改前（run `20261209_070338_57372_liie`）只有前四行，逐字相同；**没有 `array_log_softmax_of_softmax` 这一行**，所以 verify 报“没有那一行”。

### 两种红的区别

- 改前：这两条 entry 的报告**没有量到**——一条 `stdout.txt` 空（0 字节），另一条少了 `array_log_softmax_of_softmax` 那一行。红是“缺行”。
- 改后：报告有行，而且被量的那两行读作 `refuted`，反例点逐字是 `(tensor<f32> [2, 3] {111.551, -13.714, 279.874, 112.507, 1e-30, nan}, 0)` 与 `(tensor<f32> [3] {3.4e+38, 912.352, 0}, 0)`。红是“量到了、判为反例”。
- 判词（Lead 的裁）：**名字没变 ⇒ 按发布闸不算新增红；但性质变了**（从“没被量到”变成“被量到且判为反例”），另立卡。
- 记这个判定的前提：四条报告的 run 名与文件名都写在上面；改前侧的 0 字节与四行报告是从改前树 `99e5ddcdb6` 的同一 entry 取回的，不是从别处推的。

## 判据 2 的原样行（两侧）

```
[SUMMARY] total: 123, pass: 121, fail: 2
```

两侧同一行、同一数（各按 110 个条目分组，9 个条目因 `backends` 有多行：`nvm,fvm` / `fvm,prl` / `nvm,fvm,prl` / `nvm,fvm,jit,prl`）。逐条目 `pass/fail` 两侧比，**0 条不同**。

## 判据 3 的原样行（两侧）

```
[FAIL] declaration_evaluator                                 119.21 ms
[stdout] EVAL total operators=31 cases=2570 agree=2253 faults=189 points=41925 unsound=0 mismatches=317 undeclared=0
[SUMMARY] total: 1, pass: 0, fail: 1
```

改前侧同一行逐字段相同（`mismatches=317` 也在改前侧）。判据是“改后与改前相等”，这一条成立。

## 判据 4 的原样行（改后）

```
[PASS] vmap_layout_ops_are_batched_through_their_written_arguments.nvm 180.54 ms
[PASS] vmap_layout_ops_are_batched_through_their_written_arguments.fvm 189.75 ms
[PASS] vmap_layout_ops_are_batched_through_their_written_arguments.jit 233.57 ms
[PASS] vmap_layout_ops_are_batched_through_their_written_arguments.prl 195.11 ms
[SUMMARY] total: 4, pass: 4, fail: 0
```

## 判据 5：未读

改后侧跑 `stated_sum_axis_negative_axis_refused` 时，构建在 `tiles` 的两个可执行文件上链接失败，计划阶段没跑：

```
FAILED: [code=1] src/stdlib/tiles/Release/tiles-plan-check
/home/zjwei/camel-eval/conda/envs/clang/bin/x86_64-conda-linux-gnu-ld: Release/libcamel.so: undefined reference to `OperatorGroup::indexAt(unsigned long, camel::core::type::FunctionType*, std::span<camel::core::type::StaticArg const, 18446744073709551615ul>) const'
ninja: build stopped: subcommand failed.
FAILED: [code=1] src/stdlib/tiles/Release/tiles-async-check
```

这个符号在这棵树里**一处都没有**（`git grep -n 'indexAt'` 在 `src`、`test` 下无命中），所以引用它的对象不是这棵树编出来的：同一构建 footprint（`f55bcf71a30a_promotion/145_1425_ge6af2883b6b`）在同一台宿主上被别的车道同时用一个较新的树写过。判据 4 那次同 footprint 的构建是干净的（先 `-Clean` 过一次），判据 5 这次又被写脏。**这是宿主构建目录的共享/竞态问题，不是改动本身**。

按 Lead 的裁定重试了一次（只一次）：先 `-Clean`（removed 388 MB），再一次同命令。结果同一个 footprint、同一个符号、同一对可执行文件、`BUILD_EXIT=1`（run `20261209_071032_25516_qppx`，build 32.7 s，只有链接那一步重跑）：

```
FAILED: [code=1] src/stdlib/tiles/Release/tiles-plan-check
/home/zjwei/camel-eval/conda/envs/clang/bin/x86_64-conda-linux-gnu-ld: Release/libcamel.so: undefined reference to `OperatorGroup::indexAt(unsigned long, camel::core::type::FunctionType*, std::span<camel::core::type::StaticArg const, 18446744073709551615ul>) const'
FAILED: [code=1] src/stdlib/tiles/Release/tiles-async-check
BUILD_EXIT=1
```

同一个诊断第二次出现，按 Lead 的判定停手，不许第三次。**判据 5 按“未读（构建竞态）”交回**，缺的这一条与原因由 Lead 写在合并卡上。这里只补两条踩坑，免得下一个人重走：

- `-Entry` 的 plan id 是 `stated_extents`，不是 `compile.stated_extents`（错写时 runner 报 `--entry matched no entry`）。
- 这条 entry 在 `slow` 层：要 `-Tier slow`，否则报 `named 1 entry not in the 'fast' layer`。工具默认 `fast`。

## 口径

- 两侧都是 release、`-Jobs 1`；读的宿主负载记录在日志里（`[load]` 行），负载高时工具自己会写“readings taken now are not comparable to quiet-host readings”——对 pass/fail 不改结论，对时间数字不作数。
- 判据 1 的“不符”是读数，不是解释：红的名字没变、位置变了，改后红在“读作 refuted 并给反例”，改前红在“报告没有那一行”。两者是不是同一缺陷下的两种表现，要人来裁。
- 判据 3 的 317 只作参照，不作判据：判据是两侧相等（这次恰好相等）。