# nbody（RQ1 用）

本目录是评估用的基准程序，不是产品代码：`benchmarks/` 不进 `src/`，不改变任何产品行为（决策者
`D-1128-207` ②）。

## 程序与参数

`model.cml` 把 CLBG nbody 写成语言自己的写法：五个天体是五行 `float` 数组（x y z vx vy vz mass），
两两作用力与位置推进都**原地**写回行。步数从命令行读：

```
camel benchmarks/rq1/nbody/model.cml std::fvm --arg steps=200000
```

- 参数名：`steps`，默认 `200000`。
- 输出与参照同一格式：两行，系统初始与最终总能量，各九位小数。

## 外部参照

| 语言 | 变体 | 来源 | sha256 |
|---|---|---|---|
| python3 | 8 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/nbody-python3-8.html | `A25F83823FEEF993B8D964E83F62A408360B4DCBE936598495B4E8FF26FFF084` |
| gpp | 9 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/nbody-gpp-9.html | `76E70D526902E32D55F86601B0615A94CB8011F5A24A76962555FBDCAF96D061` |
| node | 8 | https://benchmarksgame-team.pages.debian.net/benchmarksgame/program/nbody-node-8.html | `762A16C9116C5B5FA447AC0D5E3DFBA9BBEE761B148AC7C2888FF00BDF328893` |

- 编译（C++ 变体，工作站 `clang++ 22.1.0-rc3`）：
  ```
  clang++ -O3 -std=c++20 -o nbody.exe gpp-9.cpp
  ```
  v9 用到 C++17 的 `template <auto ...>`，所以是 `-std=c++20`。运行：`./nbody.exe 200000`。

## 对拍（程序写对了的证据，不是计时）

Camel 与官方 python3-8 逐字相同（九位小数，两条步数各两个值）：

| `--arg steps=` | Camel（两行） | python3-8（两行） |
|---|---|---|
| 100 | `-0.169075164` / `-0.169050762` | `-0.169075164` / `-0.169050762` |
| 1000 | `-0.169075164` / `-0.169087605` | `-0.169075164` / `-0.169087605` |

这是"程序写对了"的唯一证据，**不进计时表**。

**三后端逐字节相同（已实测，正确性层，不受负载影响）**：同一命令 `--arg steps=1000` 在 `std::nvm`/`std::fvm`/`std::jit` 上输出相同 —— sha256 `CBDEEDD2B790D398EB454ED188B31171B464454F2318717098BFF702CDB93600`，25 字节（15 条 run 全部 `exit=0`）。

**记法**：上面这个 sha256 与字节数都按「输出**去掉末尾一个换行**（`0x0A`）」计；直接对整份输出文件算哈希会多一个字节（26）、与这里的记录对不上。

**两次复核分开记**：上一条是既有安装 `out/latest`（revision `d054ae0a4b`，`builtAt 2026-11-28T14:30Z`）上的读数。**尖构建复核（2026-11-29）**用的是 integration 尖 `8f4f068885` 的源码（本笔在其上只改 `benchmarks/` 与 `.gitattributes`，`src/` 一字未改；`out/latest/build-info.json` 的 `revision` 记的是本笔所在的提交）：同一命令 `--arg steps=1000` 在三个后端上**仍逐字节相同**，且与上一次**同值** —— sha256 `CBDEEDD2B790D398EB454ED188B31171B464454F2318717098BFF702CDB93600`，25 字节（15 条 run 全部 `exit=0`）。两次数值是两次读数，不合并；取数命令见 `benchmarks/rq1/README.cn.md`。
