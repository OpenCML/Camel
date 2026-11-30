# 注释去过程痕迹时连带改到的工具与跑测器

## 2026-11-30T16:05+08:00 协调者：从 `traces-prose` 里拆出来的元层那半

`lane/traces-prose` 原本是一条"把注释里的日期/提交名改讲事实"的枝，实际 `diff --stat` 是 253 文件（+762/−539），其中 60 文件的改动在 `scripts/**`、`internal/tools/**`、`test/tools/**`、`test/runner.mjs`、`benchmarks/**`。按铁律 18，这部分归决策者。

处置（`D-1130-242`③）：拆成 `lane/traces-tools@9d10621c3a`（7 笔、60 文件）与散文枝 `lane/traces-prose@74f4cc37fc`（7 笔、193 文件，元层 0 文件，两检查器 rc 0）。**元层每笔都要归到一个有目的与读数的事项，归不上的作废；装车前逐笔标题与 `diff --stat` 发决策者过目。** 其中 `camel-remote.ps1` 那 52 行若是"加参数/改等待/改判据"就属归不上（铁律 18），等决策者裁定。