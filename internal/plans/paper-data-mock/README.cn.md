# 论文表图的占位数据与列规格

这里是 CC 稿表图现在读的 12 个 CSV 的副本，以及生成它们的 `make_mock.py`。里面的数是为排版编的，不是测量，不得引用。用处只有两个：

- **列规格**：列名、列序以 CSV 表头为准；每列的含义与单位以 `make_mock.py` 里的注释为准，例如 perf-matrix 各列是秒，perf-startup 是毫秒，H2 是每段的秒数。冻结夜交出的同名 CSV 必须与这里逐列对得上（`internal/plans/2026-12-01-paper-data-contract.cn.md`）。
- **已有记录**：`records/` 下是归档仓库里两份原始记录的副本。`e3-summary-29ea0a011.md` 是 E3，`rewrite-native` 的 `same_graph_pct` 取自它的 function share iso 一列：fold 87.7、cse 95.2、dce 99.8，都是 plain 一行。`eval-readme.md` 的 E9 一节是 `stage-faults-roots` 的来源。两份都是旧树上的读数，冻结尖上要重读。

原件在归档仓库 `CC2027/paper/data/mock/` 与 `CC2027/eval/`，以原件为准；原件有改动时由决策者同步这里。
