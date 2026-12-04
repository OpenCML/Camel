# RQ1 · `std::cpp` 列：`programs.tsv` 全部 16 行，plain 与 `+opt`

prelim-not-quiet（`load1` 0–91，机器是共享的；逐次 `load1` 都在 `cpp-column-raw.csv` 里）。

## 这一列的“时间”是哪一段

**`metric = work`**：`std::cpp` 把程序翻成 C++ 源码，`main-body.mjs` 给这份生成源码插桩，编出来跑时
`CAMEL_TIME=1` 打一行 `camel-time exec_ns=`——**那就是程序 `main` 体里这段工作的 `time::timed` 区间**，
不是整进程墙钟。表中每个数都是这个 `exec_ms`。

**命令（逐字）**

```
plain  : camel <program> std::cpp --time-phases=<json>
+opt   : camel <program> std::opt std::cpp --time-phases=<json>
读一格 : benchmarks/rq1/matrix/run_cell.ps1 -Backend cpp -Size bench -Reps 1   （每格调 5 次）
```

**每格 5 次**：中位 + min–max 见下表；160 次逐条（含 `load1`、`startup_ms`、`wall_ms`、`compile_ms`）在 `cpp-column-raw.csv`。

## 装（逐字）

```
revision       f555af72e116656057da9d51fd55aca1002e489b
config         Release        dirty  false
camel --version Camel v0.2.50 (Build 17df7db35fc5_promotion/130_776_gf555af72e1)
camel.exe      sha256 97A9F3280297D7D0DAB1F9711A48D52A56D4B6D9F27A88A6C83E98B7AB71B9EF
libcamel.dll   sha256 E1560542443485B1B197A357E8122D9138B4A5C7C1989189A30B67E1C14074BF
机器           工作站 i7-14700K（20 物理核 / 28 逻辑核），绑核 0x0FFF5555，High 优先级，
               生成程序用 clang（G:\DevEnvs\LLVM）以 -std=c++20 -O2 -ffp-contract=off 编
窗口           2026-12-04 09:21:10 – 09:29:5x（工作站本地时间），32 格同一窗口
```

## 表：16 行 × 2 列（单位 ms，`work`）

| 行 | 名称 | opt | 中位 | min–max | `load1` 最大 |
|---|---|---|---|---|---|
| `a1` | fib | 0 | **7.3** | 7.2–8 | 82 |
| `a1` | fib | 1 | **8.2** | 8.2–8.4 | 65 |
| `a2` | binary-trees | 0 | **18.8** | 18.6–20.6 | 85 |
| `a2` | binary-trees | 1 | **18.5** | 18.1–18.8 | 85 |
| `a3` | queens | 0 | **14.1** | 14–20.4 | 56 |
| `a3` | queens | 1 | **14.2** | 14.1–15.6 | 51 |
| `a4` | permute | 0 | **7.6** | 7.4–9 | 88 |
| `a4` | permute | 1 | **7** | 7–7.3 | 91 |
| `b1` | mandelbrot | 0 | **16.3** | 15.9–16.7 | 80 |
| `b1` | mandelbrot | 1 | **16** | 15.7–16.6 | 77 |
| `b2` | nbody | 0 | **13.3** | 12.8–13.9 | 79 |
| `b2` | nbody | 1 | **13.5** | 13.5–14.8 | 74 |
| `b3` | spectral-norm | 0 | **2.1** | 2.1–2.3 | 68 |
| `b3` | spectral-norm | 1 | **2.1** | 2.1–3.9 | 34 |
| `b4` | sieve | 0 | **28.9** | 28.2–52.2 | 54 |
| `b4` | sieve | 1 | **29.2** | 28.5–29.9 | 48 |
| `c0` | markov-chain | 0 | **9** | 5.7–9.7 | 51 |
| `c0` | markov-chain | 1 | **6.2** | 5.7–8.8 | 48 |
| `c1` | monte-carlo | 0 | **10.3** | 10.1–18.7 | 63 |
| `c1` | monte-carlo | 1 | **6.6** | 6.5–6.8 | 35 |
| `c2` | mandelbrot-rows | 0 | **11.5** | 11.3–12 | 30 |
| `c2` | mandelbrot-rows | 1 | **16.9** | 11.2–19.2 | 55 |
| `c4` | pfib | 0 | **16.6** | 8.3–18.9 | 57 |
| `c4` | pfib | 1 | **7.5** | 7.1–16.4 | 68 |
| `c3` | kfold | 0 | **11.6** | 11.2–11.9 | 38 |
| `c3` | kfold | 1 | **11.8** | 8.1–12.7 | 64 |
| `d1` | mlp-2048 | 0 | **拒收** | — | 62 |
| `d1` | mlp-2048 | 1 | **拒收** | — | 60 |
| `d2` | image-pipeline | 0 | **拒收** | — | 56 |
| `d2` | image-pipeline | 1 | **拒收** | — | 51 |
| `d3` | mlp-64 | 0 | **拒收** | — | 43 |
| `d3` | mlp-64 | 1 | **拒收** | — | 51 |

**D 行（`d1`/`d2`/`d3`）按 `D-1204-118` 进表，`metric=work`**：旧表 `internal/reports/cc-prelim/rq1m7/perf-matrix-ci.csv`
的 D 行是**含启动的整进程墙钟**（例如 `D2 nvm 71.5 ms`），与这里的 `work` 是**两个量**，**不能并排**——
meta 里记作 `old_wall_clock_does_not_compare`，这里不并列任何旧值。

## 拒收（照实写，原文诊断）

| 行 | 两条设置 | 原文诊断 |
|---|---|---|
| `d1` mlp-2048 | opt 0 与 opt 1 全部拒收（各 5 次） | `error[RuntimeDiag::TranslationRefused]: Translation pass 'std::cpp' refused the graph: an anonymous function uses the operator 'autodiff:with_grad' on a value of type '<m: Mlp> (x: f32[...]) => float pure'; which has no translation in std::cpp yet.` |
| `d2` image-pipeline | 同上 | `… function 'main' uses the operator 'tensor:eye'; whose result of type 'f32[28; 28]' has no translation in std::cpp yet.` |
| `d3` mlp-64 | 同上 | 与 `d1` 同一条诊断 |

**拒收不当缺陷圆，也不留在空白**：表中写“拒收”，诊断原文进 `note` 列与 meta；没有从别的后端借数、没有估算。

## 判据（`criterion_not`）

1. 数是**工作段**（`time::timed`），**从不**是整进程墙钟；也**从不**与 `rq1m7/perf-matrix-ci.csv` 的墙钟数相除或并排。
2. 拒收的格写“拒收 + 原文诊断”，**不留空、不估、不借别的后端**。
3. 窗口**不安静**（`load1` 0–91），逐次 `load1` 留档，读者自己看得见。
