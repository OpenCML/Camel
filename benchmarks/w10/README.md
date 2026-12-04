# W10

`gen_w10.mjs` writes the program W10 measures; `run_w10.ps1` runs it into `w10-throughput.csv` and
`w10-throughput-raw.csv`; `summarize_w10.ps1` folds the samples into `w10-rates.csv`. All three
write under `-Out`, which for the reading is `docsgen/w10-throughput/` (the CSVs and `reading-*.cn.md`).
The samples the summarizer reads back are kept in `benchmarks/w10/data/`, so its default `-Dir` is
the tree's own data and not a report directory; run it from the repository root, since `-Dir` is
resolved against the run's working directory.

`run_w10.ps1` is a Windows harness -- `powercfg`, `Win32_Processor`, `camel.exe` -- so a Linux host
cannot run it. The counts are the judgement: `Run`'s `visited`, `rewrites`, `rounds`, `erased`.
`seconds` belongs to whatever machine took it, so a build-host reading of it is not a reading.