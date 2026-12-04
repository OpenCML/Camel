# Mixed resource reads on one parameter

The probe registers a synthetic operator with the resource accesses of `tiles:exec_block`. It reads an `Object` and the `Foreign` resource `tiles:device` through parameter 0 and writes `tiles:driver`. It checks signature widening, body inference, and the graph session's commit check. The probe needs only the built runtime library and matching source headers. It runs without CUDA or a model.

Run from the matching source checkout in PowerShell with `clang++` targeting MSVC. Point `CAMEL_HOME` to the matching installation and keep the executable outside the checkout.

```powershell
$repo = (Get-Location).Path
if (!$env:CAMEL_HOME) { $env:CAMEL_HOME = (Resolve-Path out/latest).Path }
$scratch = Join-Path ([System.IO.Path]::GetTempPath()) 'mixed-resource-repro'
New-Item -Path $scratch -ItemType Directory -Force | Out-Null
$env:PATH = "$env:CAMEL_HOME/libs;$env:CAMEL_HOME/lib;$env:PATH"
$headers = @(
    "-I$env:CAMEL_HOME/include"
    "-I$repo/src/kernel"
    "-I$repo/src/kernel/facts/include"
    "-I$repo/src/kernel/graph/include"
    "-I$repo/src/kernel/ops/include"
)
clang++ -std=c++23 -DNDEBUG @headers "$repo/test/probe/mixed_parameter_resources/repro.cpp" `
    "$env:CAMEL_HOME/libs/libcamel.lib" -o "$scratch/mixed_parameter_resources.exe"
if ($LASTEXITCODE -eq 0) {
    & "$scratch/mixed_parameter_resources.exe"
    "exit=$LASTEXITCODE"
}
```

When distinct reads collapse to one parameter entry, the probe prints the following lines and exits 1.

```text
widened signature covers both parameter uses: false
inferred body signature covers both parameter uses: false
```

The commit refuses the graph with this diagnostic.

```text
node 1 of graph 'mixed_resource_probe' (mixed_resource_probe:exec_block), in a graph whose type declares uses #0, var tiles::driver, makes an access the type does not cover (read tiles::device): the commit would publish a body that reaches past its own declared effect; the graph's signature changed at this commit: it declared uses #0 and now declares uses #0, var tiles::driver
```

Both signature operations should retain the `Object` and `Foreign` reads. With both reads covered, the probe should print `true` for each check followed by `commit accepted`, then exit 0. Move these checks into the resource regression suite when the defect is fixed and remove this probe.
