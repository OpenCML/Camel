# spectral-norm（RQ1 用）

本目录是评估用的基准程序，不是产品代码：`benchmarks/` 不进 `src/`，不改变任何产品行为（决策者
`D-1128-207` ②）。

## 程序与参数

`model.cml` 把 CLBG spectral-norm 写成语言自己的写法：矩阵按 `1 / (((i+j)*(i+j+1)/2) + i + 1)` 现算，
`Av`、`Atv` 各写一遍，10 轮幂迭代，缓冲区**原地**写回。维数从命令行读：

```
camel benchmarks/rq1/spectral-norm/model.cml std::fvm --arg n=500
```

- 参数名：`n`，默认 `500`。
- 输出与参照同一格式：一行，谱范数，九位小数。

## 外部参照

| 语言 | 变体 | 来源 | sha256 |
|---|---|---|---|
| python3 | 8 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/spectralnorm-python3-8.html | `31D99D142C0599B51161553639F353F4C367BFC0ADC69EA3E8936DAF8142E6AD` |
| gpp | 1 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/spectralnorm-gpp-1.html | `EED12D8978FC9AECC9B00CE79C3A6EFAC97BA5A93AD9939B63AC25283895C46F` |
| node | 8 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/spectralnorm-node-8.html | `6F39BD7CCF485C101EA81949AA4295884BFB8952192987EC6B23AF8595704D30` |

- C++ 为什么退到 v1：v5–v7 引 `sched.h`（Linux 的 CPU 亲和性），在工作站（Windows MSVC 目标）编不过；
  v1 是能编的最新一版，因此 C++ 列偏慢——写进报告页。
- 编译（工作站 `clang++ 22.1.0-rc3`）：
  ```
  clang++ -O3 -std=c++20 -o spectralnorm.exe gpp-1.cpp
  ```
  运行：`./spectralnorm.exe 500`。

## 对拍（程序写对了的证据，不是计时）

| `--arg n=` | Camel | python3-8 | C++（gpp-1） |
|---|---|---|---|
| 20 | `1.273839841` | `1.273839841` | — |
| 100 | `1.274219991` | `1.274219991` | `1.274219991` |

`n=20` 与 `n=100` 两处与 python3-8 逐字相同（九位小数）；`n=100` 处 C++ 也同值。这不是计时，**不进
计时表**。

**三后端逐字节相同（已实测，正确性层，不受负载影响）**：同一命令 `--arg n=100` 在 `std::nvm`/`std::fvm`/`std::jit` 上输出相同 —— sha256 `74D5D52A4AA3B77C0C03553B476829A894351BE580ECB6919C74C6FBB0827F00`，11 字节（15 条 run 全部 `exit=0`）。

**记法**：上面这个 sha256 与字节数都按「输出**去掉末尾一个换行**（`0x0A`）」计；直接对整份输出文件算哈希会多一个字节（12）、与这里的记录对不上。

**两次复核分开记**：上一条是既有安装 `out/latest`（revision `d054ae0a4b`，`builtAt 2026-11-28T14:30Z`）上的读数。**尖构建复核（2026-11-29）**用的是 integration 尖 `8f4f068885` 的源码（本笔在其上只改 `benchmarks/` 与 `.gitattributes`，`src/` 一字未改；`out/latest/build-info.json` 的 `revision` 记的是本笔所在的提交）：同一命令 `--arg n=100` 在三个后端上**仍逐字节相同**，且与上一次**同值** —— sha256 `74D5D52A4AA3B77C0C03553B476829A894351BE580ECB6919C74C6FBB0827F00`，11 字节（15 条 run 全部 `exit=0`）。两次数值是两次读数，不合并；取数命令见 `benchmarks/rq1/README.cn.md`。
