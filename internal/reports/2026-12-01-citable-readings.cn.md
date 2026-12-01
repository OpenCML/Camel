# 论文可复现性 · 可引读数清单

**怎么读这张表**：一行的数只有在**树 + 命令 + 产物**三样都齐时才可引；缺一件的在"备注"里写明缺什么，**缺的不得进正文**。每行的数只属于它那一格的树与口径（跨树不比秒数；计数类除外，计数换机器必须逐位相同）。

**维护**：本页由审计车道（`D-1201-095/096/098` 系列判据）维护；重读时机 = 每次 `origin/integration` 前进到发布候选、或论文定稿日前一次。计数类随树重算，性能类只在工作站净场窗口重读。

## A 计数类（静态或单次运行即可复算，不涉计时，跨机器必须逐位相同）

| 事项 | 数（含单位） | 树 | 命令（可复制） | 产物路径 | 备注 |
|---|---|---|---|---|---|
| G1 求导库规模 | **39 文件 / 36,210 行**（`autodiff/` 子树 10 / 6,483） | `3819d4fde9` | `{ git ls-files -- src/stdlib/autodiff; echo src/stdlib/{autodiff,vjp}.cml; echo src/stdlib/rulesets/{jvp,transpose}.cml; git ls-files -- src/stdlib/transforms \| grep -E 'jvp\|split\|transpose'; } \| sort -u`，再逐文件 `awk 'END{print NR}'` 求和 | 宿主 `/tmp/reweigh-20261201/g1-files.txt`（39 行清单） | 只数文本；行数必须用 `awk NR`（含末行无换行），`wc -l` 会少 11 |
| G2 量化 + ONNX 规模 | 量化 **1 / 72**；ONNX **22 / 15,164** | `3d2cd2625a` | 量化 `git show 3d2cd2625a:src/stdlib/rulesets/int8.cml \| awk 'END{print NR}'`；ONNX `{ echo onnx.cml; git ls-tree -r --name-only 3d2cd2625a -- src/stdlib/onnx; }` 后逐文件 `awk NR` 求和 | 仓内 `internal/reports/2026-12-01-paper-numbers-audit.cn.md:49-59` | 与当尖 `09678ed8e8` 的 22 / 15,822 不同：**行数漂移、文件数不变**，引用必须带树 |
| G3 饱和优化器规模 | **25 文件 / 8,274 行**（C++ 21 / 6,667 ＋ cml 4 / 1,607） | `3d2cd2625a` | `git ls-tree -r --name-only 3d2cd2625a -- src/stdlib/std/cxx/opt \| grep -vE '/(defun\|devirtualize\|specialize)/'` ＋ `opt/rules/rewrite/laws.cml`，逐文件 `awk NR` | 仓内 `internal/reports/2026-12-02-paper-number-provenance.cn.md`（V3 一节） | 按 `D-1201-058 ⑧` 的清单；旧值 19 / 8,526 不可复现，不再引 |
| F1/F2 两路重写逐字段 | p1 **45/17**、p2 **55/25**、p3 **36/13** 全 `IDENTICAL`；`svm` **115**；`spectral_norm` **415/208/601**（nodes/opers/edges） | `3819d4fde9` | `node benchmarks/cc/perf-w/w8-field-equality.mjs --bin $CAMEL_HOME/bin/camel` | 宿主 `/tmp/reweigh-20261201/w8-field-equality.csv` | 12 个 `GRAPH_STATS` 字段全等；`svm`/`spectral_norm` 仍在 `rewrite::extract` 失败（失败本身也是读数） |
| H1 模块运行时算子 | **27 模块 / 456 个运行时算子**（`math 96`、`tensor 110`、`graph 70`、`json 37`、`rewrite 18`、`onnx 5`、`tiles 12`） | `3819d4fde9` | `node benchmarks/cc/perf-w/w9-module-operators.mjs --bin $CAMEL_HOME/bin/camel` | 宿主 `/tmp/reweigh-20261201/w9-module-operators.csv` | 旧 455；差的那 1 个在 `tiles`（11→12），模块数不变 |
| J1 大数组字面量节点数 | 10,000 元素字面量只折成 **5 节点 / 2 算子**（够不到 10k 档） | `3819d4fde9` | `node benchmarks/cc/perf-w/w10-gt10k.mjs --bin $CAMEL_HOME/bin/camel --shape literal --target 10000 --budget 120` | 宿主 `/tmp/reweigh-20261201/gt10k-literal.out`、`.err` | **命令现 rc=1**（脚本拒写"够不到档"的表），数只在 stdout 的 `nodes=5`；CSV 不再生成 |
| M1 `model_run_mlp` 五数 | **−1.65 / −1.65 / −1.65 / 0.0 / 0.0**；stdout **43 B** | `3819d4fde9` | `node test/tools/run-tests.mjs --tier debug --jobs 1 test/plans/probe/onnx_model_run.plan.toml` | 宿主树 `test/results/log/20261201_152955_692511/pass/probe.onnx_model_run/model_run_mlp/stdout.txt` | 只引这五数与 43 B；条目耗时是构建机读数，**不引** |
| I1 匹配/改写四档计数 | visited/rewrites/rounds：40→**80/40/2**；400→**800/400/2**；3000→**6000/3000/2**；6000→**12000/6000/2**（erased 同 `visited`） | `3819d4fde9` | `for N in 40 400 3000 6000; do node benchmarks/w10/gen_w10.mjs --nodes $N --rounds 1 --out /tmp/w10-$N; $CAMEL_HOME/bin/camel /tmp/w10-$N/w10_target.cml std::fvm \| grep W10-RUN; done` | 宿主 `/tmp/reweigh-20261201/w10-{40,400,3000,6000}/` | 与仓内 `docsgen/w10-throughput/w10-viewedit-counts.csv` 逐格相等；**40 档随规模变**，不得当"与规模无关" |
| Q1 晋级全树快层 | **total 5053 / pass 5029 / fail 1**（另 skip 21、known 2；`jobs 8`、`test/plans` 整树） | `1eac75ba21` | `node test/tools/run-tests.mjs --tier fast --jobs 8 test/plans` | 仓内 `internal/reports/2026-12-01-promotion-104.record.json`（红表与时长表同目录） | 唯一红是基线；闸门那两次读数不引（见 §C） |

## B 性能类（区间制：只引程序内 `time::now()` 框住的被测部分；工作站净场窗口、绑核 0-15、High、电源自报）

| 事项 | 数（含单位） | 树 | 命令（可复制） | 产物路径 | 备注 |
|---|---|---|---|---|---|
| 三棵树 `merge_sort` 并行度 | v0.2.0 **1.01×**（`prl` 9.66 s vs `nvm -t1` 9.76 s）；10-14 **4.30×**（2.11 vs 9.08）；"今日尖" **0.377×**（1.1221 vs 0.4225） | `edac8477aa` / `42d4603427` / **今日尖缺 sha** | 各自 `camel <该树自己的 test/cases/para/core/merge_sort.cml> std::nvm -t 1` 与 `… std::prl`，5 次中位（1e8、叶 1e6）；今日尖用 `benchmarks/parallel/cases/merge_sort_blocks_timed.cml` | 仓内 `internal/work/perf/history.md`（三棵树对照一节） | **今日尖那一行缺树名** ⇒ 引它前须补 sha（`D-1201-096` 的 004 正在 `ced1e67dc8` 上重读，回来后替换）；v0.2.0 的 `prl` 不并行，不能当 5× 出处 |
| `mc_pi` 并行度（区间制，**未复核**） | 区间 **4.58×**（`fvm -t 1` 0.2053 s 对 `prl -t 8` 0.0448 s，5 次中位，`load 32–38`） | `7b059ae1c0`（`mc_pi_timed.cml`） | `camel benchmarks/parallel/cases/mc_pi_timed.cml std::fvm -t 1` / `… std::prl -t 8` | 宿主 `/tmp/` 那次窗口（本页 D 类第 3 条） | **窗口不静（60 s 均值 27–67%），本轮标"不可比"**；静窗复核回来才可引 |
| shuffle 卡片排序 | CPU **1.42 → 0.74 s（1.92×）**、峰值 RSS **294 → 263 MB（−10.6%）**（两腿同树同窗的 A/B 对；`14099e116f` 换底后只做"改后"复核：0.72–0.77 s / 262.6–263.1 MB，噪声内一致） | `perf-shuffle @ ce8f1bbc27`（base `72a02f4f5f`） | `cd ~/camel-work/jgir-accesses; CAMEL_HOME=$PWD/out/latest; /usr/bin/time -f 'WALL %e USER %U SYS %S MAXRSS %M' ./out/latest/bin/camel -t 1 /tmp/fx/fx_shuffle.cml std::fvm --arg n=8000000`（夹具 `fx_shuffle.cml` 只做 shuffle：`seed(1)` 后 `(0 .. n)->shuffle<next_key()>`，153 字节，**不在仓库里**） | 仓内 `internal/work/perf/history.md`（shuffle 第一步一节） | CPU = `/usr/bin/time` 的 `%U+%S`（**整个进程**，含起动与编译 ⇒ 同页"只抽签 0.37 s 底座"是必要的对照）；每腿 4 次取中位；改前腿是把 `random/operators.cpp` 临时退回 `HEAD~1` 重编、测完还原（分支不动）⇒ 同树同窗的一对 |
| 宽度表（`handoff_prl_poison`） | 默认 600 次 **1.0%**（Wilson 0.5–2.2%）；`-t 4` 1.0%；`-t 8` **23.0%**；`-t 12` **48.0%**；`-t 16` 46.0%；`-t 24` 36.0% | 尖 `47f62504f4`，binary sha256 前 16 `be205aa09663ec6c` | `camel --gc-check poison [-t N] test/cases/stress/handoff_prl_poison.cml std::prl` | 宿主 `~/camel-work/bh-width/width-runs.tsv` | 单点百分比必须同时写**尖 + binary sha256 + 宽度来源**；145 个错值里 135 个是静默错值 |

## C 不得引用（附替换口径）

| 不引的数 | 为什么 | 替换口径 |
|---|---|---|
| W6 语料 `4433` | 那是 W6 页那棵树的语料；同一命令在 `09678ed8e8` 上是 **4579** | 写"4579 个 `.cml`（`09678ed8e8`）"，或标"数出自 W6 页、今天无法复跑" |
| `21.7%`（默认宽度失败率） | 旧尖单点；本尖 600 次是 **1.0%** | 用宽度表那一行（带尖与 sha256） |
| W2 的三个秒数（3.54–3.65 / 3.56–3.80 / 7.39 s） | 构建机、`load 32–46`，跨跑不可比；7.39 s 是尖峰 | 只写"改前/改后区间不可分"，不给秒数 |
| W3、W5、W7、W11 四行 | 缺口径 / 未做 / 前提已证伪 | 不出数；W11 明写"不做" |
| G4 规则条数 `37+6` | `+6` 在 `laws.cml`/`rewrite.cml` 数到 0，口径没找到 | 只引 **203 / 1 / 27 / 37**（`3d2cd2625a`） |
| N1 §3-3 fannkuch 超时 | 今天重跑给的是"已终止"，不是超时 | 写"修前超时；今天已终止（带树）" |
| §3-4 的 `1295 / 64` | 随树漂；当尖 `09678ed8e8` 是 **1282 / 59** | 用 1282/59，并同时写树 |
| 闸门 `5053 / 5049 / 5048` 里除 Q1 外的两次 | 与晋级同一条命令的另两次读数，重复记账 | 只引 Q1 那一行 |
| `mc_pi` 的 `2.31× / 2.33×`（`prl -t8`/`-t16` 对 `fvm -t1`） | **旧墙钟口径**（`internal/reports/2026-12-01-prl-window-readings.cn.md`），`D-1201-099` 已作废墙钟判据 | 只用区间制（§B `mc_pi_timed`），或等静窗复核 |
| M1 的 `425.24 ms` | 构建机读数（`load 52.7→65.04`） | 只引五数与 43 B |
| 一切**整程序墙钟**加速比（`2.05×`、`2.06×`、`0.67×`、`2.3×`、`2.28–2.93×`） | `D-1201-099` 已作废墙钟判据 | 一律换成区间制（§B 前两行），或写"整进程秒仅备查" |

## D 还缺的四件套（不硬凑，逐条给出补法）

1. **三棵树对照的"今日尖"没有 sha** ⇒ 由 `D-1201-096` 的 004 在 `ced1e67dc8` 上重读后回填（同一命令、同一窗口），这一行在回填前只引 v0.2.0 与 10-14 两格。
2. **shuffle 那行的命令行原文缺** ⇒ 补"夹具路径 + CPU 计时方法（进程 CPU 而非墙钟）"即可入表，由该车道补。
3. **`mc_pi 4.58×` 追不到树与命令** ⇒ 正文不用它；等静窗复核（带树、带命令）后再决定。
4. **W1 系（a1/b4 三后端 ms）的产物在宿主 scratch** ⇒ 要进稿须把 CSV 摘进 `internal/reports/`，由决策者批。