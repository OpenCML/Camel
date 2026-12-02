# `rewrite-native` 的 `time_ratio` / `run_ratio`：配方（20:00 静窗照着填，不现场定）

- 页别：**配方**。表在 `internal/reports/cc-prelim/rewrite-native.csv`，两列 8 格现在都是 `absent: 待静窗`。
- 前提：源文件自 `9e423be3c5` 起未变（本枝重 base 时核对过：`9e423be3c5..e349f2837489` 只动两个文档页）⇒ 20:00 的窗口读数与 `9e423be3c5` 的计数格同一个树，但**二进制要当场重建**，并在 meta 里写当尖 sha 与二进制指纹。
- 只量计时，不量别的：计数格、`same_graph_pct` 都已填，本页不动它们。

## 一、口径（先定死，避免到点再议）

1. **表的语义**：`time_ratio` = 同一遍的 Camel 实现耗时 ÷ 它的 C++ 同遍耗时；`run_ratio` = 被这两遍分别优化过之后，**同一个程序跑起来的**耗时之比（Camel 侧 ÷ C++ 侧）。两者都是"≥1 表示 Camel 侧更慢"。
2. **计时器**：`--time-phases` 的相位桶（程序自己打的 `wall_ns`，不是两次 `now()` 相减；也不取整进程墙钟）。理由：契约第 3 条要不含编译/读入的区间，而这两个桶正好是"这一遍"与"这一次执行"。
3. **编译器要排除**：Camel 遍的**第一次**调用里含 `opt.cml` 的库编译（实测 `opt::cse` 首调 43.9 ms、二调 0.58 ms，同一个程序）。所以每侧**把同一遍调两次**，取**第二条** `name=pass, depth=0` 行作稳态时间；第一条只作 `first_call_ns` 单独记，**不进比值**。
4. **语料**：`test/cases/opt` 全量 247，取"基础运行返回 0"的 **209** 个（E3 分母口径），每 stage 只取它的 `plain` 格。
5. **不平均、不调和**：每格是**逐程序比值的中位数**；程序数一并写进 meta（`n_programs`）。
6. **`run_ratio` 的门槛**：程序自身的 `std::fvm` 桶中位数 **< 1 ms** 的不进（计时器分辨率压不住），meta 写 `n_below_threshold`。这一条是"落在噪声里"写明的形状，不是删数。
7. **绑核与重复**：`taskset -c 3`（单核），每程序每侧 `reps=7`，丢第一次预热，取中位数；整轮跑两遍，逐程序中位数若差 >10 % 则报 `spread`，不报平均值。

## 二、命令（原文；`$B` = 当尖 `out/latest/bin/camel`）

两个桶都在同一条命令里取：

```sh
# time_ratio：同一遍调两次，取第二条 pass 行
$B <prog> opt::fold   opt::fold   std::nop --time-phases 2> c.txt
$B <prog> std::cxx::fold std::cxx::fold std::nop --time-phases 2> n.txt
$B <prog> opt::cse    opt::cse    std::nop --time-phases 2> c.txt
$B <prog> std::cxx::cse  std::cxx::cse  std::nop --time-phases 2> n.txt
$B <prog> opt::dce    opt::dce    std::nop --time-phases 2> c.txt
$B <prog> std::cxx::dce values_only=true std::cxx::dce values_only=true std::nop --time-phases 2> n.txt
$B <prog> opt::inline opt::inline std::nop --time-phases 2> c.txt
$B <prog> std::cxx::inline std::cxx::inline std::nop --time-phases 2> n.txt

# run_ratio：一遍之后跑 fvm，取 std::fvm 行
$B <prog> opt::fold   std::fvm --time-phases 2> cr.txt
$B <prog> std::cxx::fold std::fvm --time-phases 2> nr.txt
# ...cse / dce(values_only=true) / inline 同上
```

取行：

```sh
grep '"name":"pass"' c.txt | grep '"depth":0' | grep '"detail":"opt::cse"' | tail -1
grep '"name":"pass"' cr.txt | grep '"depth":0' | grep '"detail":"std::fvm"' | tail -1
```

## 三、逐格怎么算（8 格）

| 格 | 分子 | 分母 | 聚合 |
|---|---|---|---|
| `fold` / `time_ratio` | 209 程序各取第二条 `detail=opt::fold` 行 | 各取第二条 `detail=std::cxx::fold` 行 | 逐程序比值的中位数 |
| `cse` / `time_ratio` | 同 `opt::cse` | 同 `std::cxx::cse` | 同上 |
| `dce` / `time_ratio` | 同 `opt::dce` | 同 `std::cxx::dce values_only=true` | 同上 |
| `inline` / `time_ratio` | 同 `opt::inline` | 同 `std::cxx::inline` | 同上 |
| `fold` / `run_ratio` | `<prog> opt::fold std::fvm` 的 `std::fvm` 桶 | `<prog> std::cxx::fold std::fvm` 的 `std::fvm` 桶 | 逐程序中位数之比的中位数（只收 ≥1 ms 的） |
| `cse` / `run_ratio` | `opt::cse` | `std::cxx::cse` | 同上 |
| `dce` / `run_ratio` | `opt::dce` | `std::cxx::dce values_only=true` | 同上 |
| `inline` / `run_ratio` | `opt::inline` | `std::cxx::inline` | 同上 |

## 四、进 meta 的字段（每格都带）

`tree`（当尖）、`binary`（sha256 前 16 位 + `builtAt`）、`command`（本节原文）、`n_programs`、`n_below_threshold`（只 `run_ratio`）、`reps`、`core`、`window_start` / `window_end`、`load_before` / `load_after` / `load_peak`、`spread`（第二轮的逐程序中位数最大相对差）、`instrument`（`--time-phases` 相位桶，`name=pass depth=0`，`std::fvm` 行为执行桶）。

## 五、到点只做三件事

1. `git pull` → `npm run build`（当尖），记下 `build-info.json` 的 sha 与指纹；
2. 按第二节跑 `209 × 4 × 2` 次（`time_ratio`）与 `209 × 4 × 2` 次（`run_ratio`），两轮；
3. 把 8 个数逐格写进 `rewrite-native.csv`，把第四节字段写进 meta，删掉对应行的 `absent:` 文本。