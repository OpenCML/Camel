# promotion-132 的 23 条红：宿主的 stdout / stderr 原文

每条一个目录，`stdout.txt` 与 `stderr.txt` 是宿主 fail 目录里那两份原件，**逐字节拷回、未改、未截断**（46 份，核对 46/46 一致）。断言型用例的 `verify_stdout.txt` / `verify_stderr.txt` 只在宿主读到、未拷。

- 来源 run：`tangshan88`、`/home/zjwei/camel-work/prl-parallel-bisect-child/test/results/log/20261204_222043_3088_u34z`
- 晋级：`2026-12-04-promotion-132`（tip `abc404a133dd`），名单见 `../2026-12-04-promotion-132-reds.tsv`，归组见 `../2026-12-04-promotion-132-reds-by-cause.cn.md`
- 拷回时的点名读：尖 `3e91963926`、Release、`tangshan88`；23 条**全部仍红**（0 条已绿）
- `0 B` 的那一份是该用例不产出该流，不是拷贝失败

目录名里的序号对应归组表里的行序。
