# Runs the two autodiff programs and writes D:\Temp\cc-eval\lib-compare\deriv.csv
# (one row per timed sample) plus the raw stdout of every run under raw\.
$out = 'D:\Temp\cc-eval\lib-compare'
$raw = Join-Path $out 'raw'
New-Item -ItemType Directory -Force $raw | Out-Null
$exe = 'D:\Projects\Camel\out\latest\bin\camel.exe'
$env:CAMEL_HOME = 'D:\Projects\Camel\out\latest'
$env:PATH = "$env:CAMEL_HOME\bin;$env:PATH"

function Load-Now {
    $cpu = (Get-Counter '\Processor(_Total)\% Processor Time' -MaxSamples 2 -ErrorAction SilentlyContinue |
        Select-Object -ExpandProperty CounterSamples | Measure-Object -Property CookedValue -Average).Average
    if ($null -eq $cpu) { return 'n/a' }
    return [string]::Format([cultureinfo]::InvariantCulture, '{0:F1}%', $cpu)
}

$rows = New-Object System.Collections.Generic.List[object]
$runs = @(
    @{ leg = 'forward+gradient'; backend = 'std::fvm'; file = 'ad_fvm.cml'; passes = @('std::fvm') },
    @{ leg = 'forward+gradient'; backend = '#jit (jit::compile std::jit)'; file = 'ad_jit.cml'; passes = @('jit::compile', 'std::jit') }
)

$log = New-Object System.Collections.Generic.List[string]
[void]$log.Add('load_before=' + (Load-Now))

foreach ($r in $runs) {
    for ($k = 1; $k -le 3; $k++) {
        $tag = ($r.backend -replace '[^A-Za-z0-9]', '_')
        $stdoutPath = Join-Path $raw ("deriv-{0}-run{1}.stdout.txt" -f $tag, $k)
        $stderrPath = Join-Path $raw ("deriv-{0}-run{1}.stderr.txt" -f $tag, $k)
        $phasesPath = Join-Path $raw ("deriv-{0}-run{1}.time-phases.txt" -f $tag, $k)
        $argv = @("--time-phases=$phasesPath") + @((Join-Path $out $r.file)) + $r.passes
        $p = Start-Process -FilePath $exe -ArgumentList $argv -PassThru -NoNewWindow `
            -RedirectStandardOutput $stdoutPath -RedirectStandardError $stderrPath
        # Peak working set: the process is short, so poll it while it runs (the exit-time handle
        # does not answer PeakWorkingSet64 here).
        $peak = 0
        while (-not $p.HasExited) {
            $proc = Get-Process -Id $p.Id -ErrorAction SilentlyContinue
            if ($proc) {
                try { if ($proc.PeakWorkingSet64 -gt $peak) { $peak = $proc.PeakWorkingSet64 } } catch { }
            }
            Start-Sleep -Milliseconds 5
        }
        $p.WaitForExit()
        if ($peak -eq 0) { $peak = $p.PeakWorkingSet64 }
        $peakMb = [math]::Round($peak / 1MB, 3)
        $lines = Get-Content $stdoutPath
        foreach ($line in $lines) {
            if ($line -match '^FWD_NS (\d+) (\S+) (\d+)$') {
                $rows.Add([pscustomobject]@{ backend = $r.backend; leg = 'forward'; run = $k; sample = [int]$Matches[1]; ns = [int]$Matches[3]; value = $Matches[2] })
            }
            elseif ($line -match '^GRAD_NS (\d+) (\S+) (\d+)$') {
                $rows.Add([pscustomobject]@{ backend = $r.backend; leg = 'gradient'; run = $k; sample = [int]$Matches[1]; ns = [int]$Matches[3]; value = $Matches[2] })
            }
            elseif ($line -match '^AD ') { [void]$log.Add(('{0} run{1}: {2}' -f $r.backend, $k, $line)) }
            elseif ($line -match '^RESID_COORD ') { [void]$log.Add(('{0} run{1}: {2}' -f $r.backend, $k, $line)) }
            elseif ($line -match '^RESID ') { [void]$log.Add(('{0} run{1}: {2}' -f $r.backend, $k, $line)) }
        }
        [void]$log.Add(('{0} run{1}: exit={2} peak_ws_mb={3}' -f $r.backend, $k, $p.ExitCode, $peakMb))
        [void]$log.Add(('{0} run{1}: cmd={3} {4}' -f $r.backend, $k, $exe, ((@((Join-Path $out $r.file)) + $r.passes) -join ' '), '--time-phases=' + $phasesPath))
    }
}

[void]$log.Add('load_after=' + (Load-Now))

$rows | Export-Csv -Path (Join-Path $out 'deriv.csv') -NoTypeInformation -Encoding utf8
$log | Set-Content -Path (Join-Path $out 'deriv.runlog.txt') -Encoding utf8

'  === 汇总:'
$rows | Group-Object backend, leg | ForEach-Object {
    $ns = $_.Group.ns | Sort-Object
    $med = $ns[[int][math]::Floor($ns.Count / 2)]
    '   {0,-32} n={1} median_ns={2} min={3} max={4}' -f $_.Name, $ns.Count, $med, $ns[0], $ns[$ns.Count - 1]
}
'  === runlog:'
$log | ForEach-Object { '   '+$_ }
