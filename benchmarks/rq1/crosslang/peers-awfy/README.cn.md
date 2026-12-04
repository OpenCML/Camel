# 跨语言对端的入库副本（AWFY / CLBG）

**这一目录是"发布件 + 规模常数"的副本，不是发布件本身。** 引用发布件时仍用钉点：
**AWFY `23a67e76d3`**（`benchmarks/Python`、`benchmarks/JavaScript`、`benchmarks/C++/src`）与
**CLBG 镜像 `1356528173`**（`clbg/`）。

## 为什么要有副本

表 2 的每一行有自己的规模，但两份发布件都把规模写成**源码常量**：

- AWFY 的 C++ `Permute` 里 `benchmark()` 固定 `permute(6)`、`new int32_t[6]`、`verify_result` 期望 `8660`，
  **根本不收 `n`**；它的 Python / JavaScript 同族也一样，规模不进命令；
- AWFY 的 C++ `Queens` 固定 `board 10`（`724` 个解）。

所以"行自己的规模"不能靠传参数得到，只能**带一份副本、只改规模常数**。这一批副本是 `peers-batch-final4`
那批（`D:\Temp\peers-scaled`）原样带进来的；`peer-diffs/` 是那批的 **19 个 diff（含 `driver.diff`）** 与
`ALL-PEER-DIFFS.diff`，记录的是**发布件 → 副本**这一步改了什么。

## 这一版副本的规模

| 行 | 发布件里的规模 | 这一版副本 | 解数（三语言一致，`verify_result` 通过） |
|---|---|---|---|
| A3 `queens` | `board 10` | **`board 12`** | **14200** |
| A4 `permute` | `permute(6)` | **`permute(9)`** | **6235301** |
| B2 `nbody` (JS) | `innerBenchmarkLoop(1)` / `250000` 两支 | **`33300` 一支**（`-0.16907779320736013`） | 与 `reference.py` 的 `-0.169077793` 对到第 9 位 |

差只有这些常数与随之变化的解数，逐行见 `SIZE-BUMP.diff`（3.5 KB）。**别把副本里的 `724`/`8660`/`69281` 当校验值**——
那是上一步规模的数；这一版的校验值是 14200 与 6235301。

## 两个 `package.json`

`benchmarks/JavaScript/package.json` 与 `clbg/JavaScript/package.json` 都是 `{"type": "commonjs"}`。
仓库根写的是 `"type": "module"`，而这两份发布件是 CommonJS（`require`/`exports`），没有这个作用域标记
Node 会把它们当 ESM 拒收（`ReferenceError: require is not defined in ES module scope`）。
**它只决定 Node 怎么读这些文件，没有改发布件一行。**

## 怎么用

```
node benchmarks/cc/paper-data/peer-timing.mjs --rows a3,a4 --reps 5 --warmup 1 \
     --refs benchmarks/rq1/crosslang/peers-awfy
```

注意：现尖的 runner 在这份副本上**只有 Node 一条路是通的**；CPython 与 clang 两条外部路径还有缺陷
（CPython 驱动没把发布件目录加进 `sys.path`，`from benchmark import Benchmark` 因而失败；clang 驱动编不过）。
读数页 `readings-1204/peers-scale/` 上的 A3/A4 三列，是用三个小 harness **从这份副本**量的，harness 与读数都写在
那一页的 meta 里；缺陷修好之后应当改用 runner 复读。

## 出处与许可

发布件的许可与版权声明随文件原样保留（AWFY: MIT, Stefan Marr 等；CLBG: 各自文件头）。副本只改规模常数。