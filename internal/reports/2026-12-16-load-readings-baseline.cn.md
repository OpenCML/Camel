# S9 装载读数与基线：当前 CLI 与 standalone（Windows 工作站）

task-55（D-1216-37 ①，S9）。量具与四个程序在 A 笔，基线为本页所在笔，AST 记录在随后单独一笔；本页记录正式读数、主机与局部的口径限制。

## 结论

- **基线已取，两轮在噪声内。** 机器是安静工作站；`empty` 两轮过：`baseline` 35.87 / 33.27 ms，噪声 13.73% / 8.76%，两轮差 3.80%；form `a` 11.34 / 10.62 ms，两轮差 2.86%。`--write-baseline` 返回 0，`test/selection/load-baseline.json` 已写。
- **A 修订** `b4760e3517b0077ed80f0ea8260e3fc3b391a796`；Release 构建一次，`build-info.json`：`config=Release`、`dirty=false`、`revision=A`、`tree clean`。读数与构建同一提交。
- **增量构建量具（item 6）：** 已实现（`scripts/load-readings.mjs --incremental`）；`--incremental --dry-run` 通过：四个 probe（`ops`、`fastvm`、`module_source`、`graph`）append/restore，无构建、树干净。item 6 只在 form `c` 上有意义，本枝未取读数。
- **Linux 栏：缺（无安静 Linux 量读机器、Linux 量具未取、等机器）。** 没有用构建机或其他机器代量；本页的 Windows 读数不代替 Linux。
- **与 258 红表逐名比：** 本枝无计划文件/用例名改动（C 只重录 AST 金表 4 行），258 红表无适用差异（基准为同尖 `3e98e15e64b0d549ba40785e27e3b6d97bfc7f55`）。

## 机器、构建与命令

- 主机：`KOGLER-WORKSTATION`；CPU `Intel(R) Core(TM) i7-14700K`；28 logical / 20 physical cores；`Windows 11 Pro 10.0.26340`。
- 构建：工作站上 `npm run build`（唯一一次 Release），18:06:10 → 18:10:39 CST；`builtAt` 2026-12-16 10:10:38 UTC。
- 量读命令（工作树 `D:\Projects\Camel-wt\libcamel-s9`）：

```text
node scripts/load-readings.mjs --camel out\latest\bin\camel.exe --form baseline --form a \
  --rounds 2 --samples 21 --warmups 3 --anchor-runs 5 \
  --json test\results\load-readings\load-readings-A.json \
  --write-baseline test\selection\load-baseline.json
```

- 负载（Windows 无 `/proc/loadavg`，`load1` 缺，脚本按 `windowOf` 报 “the host reports no 1-minute load average, so this reading was not read against its load”；以 WMI 的 CPU 负载报）：正式轮 1 CPU 26% → 7%，轮 2 5% → 1%，anchor 漂移 5.90% / 1.04%。量前同一构建的空机预检（`empty`，3 热身 + 21 次 × 2 轮，anchor 5，临时脚本不在交付）两轮中位数 32.70 / 32.02 ms，差 2.20%，噪声 7.59%，anchor 漂移 0.54% / 0.16%，CPU 14% → 11% / 21% → 16%。
- 形态：`baseline` 是当前 CLI（`camel <program>`）；form `a` 由 `camel <file> std::cpp std::nop` 生成 C++，再用与 `camel-cpp` 相同的 `$CXX` 命令轴编译。四个程序的生成源都没有出现 `camel/standalone/bridge.h`（`bridged=false`），因此没有链接 `libcamel`。
- 四个程序放在特性目录：`test/cases/runtime/load/empty.cml`、`test/cases/modules/load/import_math.cml`、`test/cases/modules/load/import_nn.cml`、`test/cases/linear/load/fib.cml`；没有建 `test/cases/perf/load/`，也没有加计划条目。

## 读数（墙钟，中位数；比值除当轮 anchor；噪声 = max(IQR/median, 3%)）

```text
form      item          r1 ms    r1 ratio  r1 noise  r2 ms    r2 ratio  r2 noise  diff%    noise%   two-round
baseline   empty             35.87      0.2096     13.73%     33.27      0.2020      8.76%     3.80%    13.73%  ok
baseline   import_math       14.42      0.0843     20.24%     14.73      0.0894     19.72%     6.04%    20.24%  ok
baseline   import_nn          6.50      0.0380     69.08%      8.42      0.0511     34.02%    34.62%    69.08%  ok
baseline   first_nvm          0.63      0.0037   1008.69%     -0.07     -0.0004   5041.74%   948.07%  5041.74%  ok [near-zero]
baseline   first_fvm         -0.76     -0.0045    653.48%      0.83      0.0050    288.10%   213.01%   653.48%  ok [near-zero]
baseline   first_jit         -0.98     -0.0057    486.77%     -0.46     -0.0028    629.46%   107.41%   629.46%  ok [near-zero]
baseline   first_prl          3.22      0.0188    145.57%      3.08      0.0187    154.33%     0.70%   154.33%  ok [near-zero]
a          empty             11.34      0.0663     10.85%     10.62      0.0645      6.68%     2.86%    10.85%  ok
a          import_math       -0.21     -0.0012    607.37%      0.10      0.0006   1107.14%   302.90%  1107.14%  ok [near-zero]
a          import_nn         -0.17     -0.0010    815.36%      0.13      0.0008    719.06%   223.87%   815.36%  ok [near-zero]
```

`import_math` / `import_nn` 的读数是减 `empty` 的增量，`first_*` 是减 `std::nop` 的增量；`empty` 是绝对值。前四次执行器与 form `a` 的导入增量落在噪声下，**近零/低于计时分辨，相对噪声公式不适用**；表中仍按 §6.2 原文记绝对 ms、比值与相对噪声，未改口径。`baseline` 的 `import_nn` 未标近零（中位数 7.46 ms），两轮差 34.62% 在 69.08% 的噪声内。`nearZero` 的标记判据是“绝对值中位数 < 同轮 `empty` 的 IQR（进程启动的波动）”，它是标记，不是噪声公式；基线文件内有同一句 `note`。

内存（峰值常驻，中位数；字节）：

```text
form      program       r1 bytes     r2 bytes     diff%     limit      two-round
baseline   empty             23257088      23261184     0.02%    1.00 MiB  ok
baseline   import_math       34123776      34099200     0.07%    1.00 MiB  ok
baseline   import_nn         26726400      26693632     0.12%    1.00 MiB  ok
baseline   nop               22888448      22863872     0.11%    1.00 MiB  ok
baseline   nvm               23134208      23121920     0.05%    1.00 MiB  ok
baseline   fvm               23244800      23252992     0.04%    1.00 MiB  ok
baseline   jit               23240704      23257088     0.07%    1.00 MiB  ok
baseline   prl               32116736      32120832     0.01%    1.00 MiB  ok
baseline   fib               24088576      24084480     0.02%    1.00 MiB  ok
a          empty              4739072       4739072     0.00%    1.00 MiB  ok
a          import_math        4755456       4755456     0.00%    1.00 MiB  ok
a          import_nn          4751360       4751360     0.00%    1.00 MiB  ok
a          fib                4743168       4747264     0.09%    1.00 MiB  ok
```

`--time-phases`（与计时跑分开；中位数）：

```text
form      program       compiler_load (r1 / r2)      cmo_load (r1 / r2)               modules
baseline   empty         0.002 ms / 0.002 ms             - / -                             
baseline   import_math   0.002 ms / 0.002 ms             1.724 ms / 1.357 ms               math
baseline   import_nn     0.002 ms / 0.002 ms             5.157 ms / 3.870 ms               nn,tensor
```

原始 JSON：`test/results/load-readings/load-readings-A.json`（被 ignore，未提交；含每轮 raw 采样、anchor 起止、CPU 起止、命令与 `formABuilder`）。基线：`test/selection/load-baseline.json`（88,223 B，含两轮比值、内存字节、`twoRound`、`nearZero` 与原始轮次）。

## form `a` 与 `import_nn` 的口径

- 决策者已认：量具先走 `camel <file> std::cpp std::nop` + 同款 `$CXX`；`import_nn.cml` 用 `import nn` + `import tensor`，调 `tensor::sum(tensor::ones::<f32>([2, 2]))`。
- 现有 `std::cpp` 的 bridge 只带标量/字符串，form `a` 的 `import_nn` 没有真正的 nn 算子调用；它是 tensor 算子在转译时落到 standalone，`bridged=false`，没有模块装载。因此 form `a` 的 `import_math` / `import_nn` 是**近零增量**：-0.05 ms / -0.02 ms（中位数），比值 -0.0003 / -0.0001，相对噪声 1107% / 815%；这两项逐项标“近零/低于计时分辨，相对噪声公式不适用”。CLI 形态仍量到 `nn,tensor` 的 `cmo_load`（5.157 / 3.870 ms）。真正的 nn form `a` 算子另属一张卡（C-1216-32），不在本项。

## `camel-cpp` 产品缺陷（报告，不在本枝修）

- 位置：`src/tools/camel-cpp/main.cpp:92-96`；命令写为 `camel <file> [passes...] std::cpp > <file>.cpp`，没有追加 `std::nop`，于是 `std::cpp` 的手递给 `std::run` 自动执行，程序 stdout 落在生成的 `.cpp` 末尾。
- 最小复现：把 `test/cases/linear/load/fib.cml` 复制到临时目录，`camel-cpp <copy>/fib.cml -o <copy>/fib.exe`。结果 `fib.cpp` 第 92 行是 `832040`，clang++ 报 `fib.cpp:92:1: error: expected unqualified-id`，退出 1；`fib.cpp` 已含完整生成 C++（末尾 `832040` 为程序输出）。
- 已有卡：**C-1216-31**（另修，不在 S9 枝）；**C-1216-32**（bridge 张量支持，只记卡）。本枝量具用上面的两步法绕开，不改产品。

## 提交序与红表

- A = `b4760e3517`：四个程序、`scripts/load-readings.mjs`、`scripts/lib/load-reading-child.py`；构建与读数都取这个修订。
- B = 基线与本页（`internal/reports/README.md` 用生成器在新基上重跑，只加入本页一行）。
- C = 同一构建重录 `test/plans/feat/parse/golden/ast_hashes.txt`，只加这四个 `.cml` 的 AST 行（重录前后用 `camel-parsecheck` 只读确认：重录前 `4 missing`、`0 mismatch`/`0 gone`）。
- 258 红表：本枝无计划文件/用例名改动（C 只重录 AST 金表 4 行）；258 的 217 条红名逐名无适用差异（基准为同尖 `3e98e15e64b0d549ba40785e27e3b6d97bfc7f55`）。没有跑 plans 层（与负责人确认）。