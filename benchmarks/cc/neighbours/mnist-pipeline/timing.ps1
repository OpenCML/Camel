# Time the two neighbour programmes in one window, alternating, on one pinned P core.
#
# Every child runs on core 14 (`/affinity 0x4000`) at High priority, with the thread environment
# pinned to one thread; the JAX programme is started with `--xla_force_host_platform_device_count`
# untouched (it is a CPU build anyway) and the PyTorch programme calls `torch.set_num_threads(1)`.
#
#   pwsh -File timing.ps1 -Rounds 5
#
# It prints one row per (round, framework) and then the median per shape, so a reader can rebuild
# the table on the page without trusting the transcript.

param(
    [int]$Rounds = 5,
    [string]$Worktree = 'D:\Projects\Camel-wt\neighbour-pipeline',
    [string]$JaxPython = 'D:\Temp\venvs\d169-jax\Scripts\python.exe',
    [string]$TorchPython = 'G:\DevEnvs\ml-cu130\Scripts\python.exe'
)

$ErrorActionPreference = 'Stop'
$env:MNIST_DATA = 'G:\Temp\mnist\data'
$env:OMP_NUM_THREADS = '1'
$env:OPENBLAS_NUM_THREADS = '1'
$env:MKL_NUM_THREADS = '1'
$env:NUMEXPR_NUM_THREADS = '1'
$env:XLA_FLAGS = '--xla_cpu_multi_thread_eigen=false intra_op_parallelism_threads=1'

$jax = Join-Path $Worktree 'benchmarks\cc\neighbours\mnist-pipeline\jax\pipeline.py'
$torch = Join-Path $Worktree 'benchmarks\cc\neighbours\mnist-pipeline\pytorch\pipeline.py'
$log = Join-Path $env:TEMP 'neighbour-timing'
New-Item -ItemType Directory -Force -Path $log | Out-Null

function Invoke-Pinned([string]$exe, [string]$script, [string]$tag) {
    $out = Join-Path $log "$tag.out.txt"
    $err = Join-Path $log "$tag.err.txt"
    $cmd = 'cmd /c start "" /affinity 0x4000 /high /wait /b "' + $exe + '" "' + $script + '" --step 0'
    $proc = Start-Process -FilePath 'cmd.exe' -ArgumentList '/c', $cmd -WindowStyle Hidden -Wait -PassThru `
        -RedirectStandardOutput $out -RedirectStandardError $err
    $lines = Get-Content $out -ErrorAction SilentlyContinue | Where-Object { $_ -match '^TIMED ' }
    return @{ exit = $proc.ExitCode; lines = $lines; stderr = (Get-Content $err -ErrorAction SilentlyContinue) }
}

$rows = @()
for ($r = 1; $r -le $Rounds; $r++) {
    $load = [math]::Round((Get-Counter '\Processor(_Total)\% Processor Time' -SampleInterval 1 -MaxSamples 1).CounterSamples[0].CookedValue, 1)
    Write-Output ("round {0} load {1}" -f $r, $load)
    foreach ($arm in @(@{ n = 'jax'; p = $JaxPython; s = $jax }, @{ n = 'torch'; p = $TorchPython; s = $torch })) {
        $res = Invoke-Pinned $arm.p $arm.s ("{0}-r{1}" -f $arm.n, $r)
        foreach ($line in $res.lines) {
            $parts = $line -split '\s+'
            $rows += [pscustomobject]@{ round = $r; framework = $arm.n; shape = $parts[1]; ms = [double]$parts[2] }
            Write-Output ("  {0} {1} {2} ms" -f $arm.n, $parts[1], $parts[2])
        }
        if ($res.exit -ne 0) {
            Write-Output ("  {0} round {1} exited {2}" -f $arm.n, $r, $res.exit)
            $res.stderr | Select-Object -First 6 | ForEach-Object { Write-Output ("    " + $_) }
        }
    }
}

Write-Output ''
Write-Output 'median per shape:'
$rows | Group-Object shape | ForEach-Object {
    $values = $_.Group.ms | Sort-Object
    $mid = $values[[int][math]::Floor(($values.Count - 1) / 2)]
    Write-Output ("  {0} {1} ms  (n={2})" -f $_.Name, [math]::Round($mid, 3), $values.Count)
}

$csv = Join-Path $log 'timing.csv'
$rows | Export-Csv -Path $csv -NoTypeInformation -Encoding UTF8
Write-Output ("rows written to {0}" -f $csv)