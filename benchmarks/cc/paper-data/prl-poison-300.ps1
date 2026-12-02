# Produces the poison gate the paper's scheduler section quotes: the poisoned-handoff program run 300
# times under `std::prl`, every run's stdout compared against the one number the program must print,
# counting the runs that differ and the runs that exit non-zero.
# Quoted by: internal/reports/2026-12-02-merge-sort-threaded-criterion.cn.md (the 300/300 line).
# Needs: a built tree (its out\latest\bin\camel.exe) and --gc-check support in that binary; the run
# takes about a minute and a half of wall clock at one second per run.
# 开毒 300 次：每次必须打印 15729940。任何别的数/非零退出都记下来。
$ErrorActionPreference = 'Stop'
$t       = 'D:\Temp\prl-msort'
$Exe     = Join-Path $t 'out\latest\bin\camel.exe'
$HomeDir = Join-Path $t 'out\latest'
$Case    = Join-Path $t 'test\cases\stress\handoff_prl_poison.cml'
$Out     = 'D:\Temp\prl-worthy\poison'
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$want = '15729940'
$mask = 65535

$sw = [Diagnostics.Stopwatch]::StartNew()
$bad = New-Object System.Collections.Generic.List[object]
Write-Output ("[poison] start {0}  sha16={1}  camel={2}  300 runs of --gc-check poison std::prl" -f `
        (Get-Date -Format 'HH:mm:ss'), ((Get-FileHash $Exe -Algorithm SHA256).Hash).Substring(0, 16), `
        @(Get-Process -Name camel -ErrorAction SilentlyContinue).Count)
for ($i = 1; $i -le 300; ++$i) {
    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $Exe
    foreach ($a in @('--gc-check', 'poison', $Case, 'std::prl')) { $psi.ArgumentList.Add($a) }
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    $psi.WorkingDirectory = Split-Path -Parent $Exe
    $psi.Environment['CAMEL_HOME'] = $HomeDir
    $psi.Environment['PATH'] = (Join-Path $HomeDir 'libs') + ';' + (Join-Path $HomeDir 'bin') + ';' + $env:PATH
    $p = [System.Diagnostics.Process]::Start($psi)
    try { $p.ProcessorAffinity = [IntPtr][long]$mask } catch { }
    $o = $p.StandardOutput.ReadToEndAsync(); $e = $p.StandardError.ReadToEndAsync()
    if (-not $p.WaitForExit(600000)) { try { $p.Kill($true) } catch { } }
    $got = ($o.Result).Trim()
    if ($p.ExitCode -ne 0 -or $got -ne $want) {
        $bad.Add([pscustomobject]@{ run = $i; exit = $p.ExitCode; got = $got; err = ($e.Result).Trim() })
        Write-Output ("  [BAD] run {0} exit={1} got='{2}'" -f $i, $p.ExitCode, $got)
        $e.Result | Set-Content -LiteralPath (Join-Path $Out ("bad-{0}.err.txt" -f $i)) -Encoding utf8
    }
    if ($i % 25 -eq 0) {
        Write-Output ("  ... {0}/300  bad={1}  elapsed={2:N1}s" -f $i, $bad.Count, $sw.Elapsed.TotalSeconds)
    }
}
$sw.Stop()
Write-Output ("[poison] done {0}  runs=300  non_correct={1}  elapsed={2:N1}s" -f (Get-Date -Format 'HH:mm:ss'), $bad.Count, $sw.Elapsed.TotalSeconds)
if ($bad.Count -gt 0) { $bad | Export-Csv -LiteralPath (Join-Path $Out 'bad.csv') -NoTypeInformation -Encoding utf8 }