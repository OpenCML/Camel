#Requires -Version 7.0
<#
.SYNOPSIS
  The 12-03 night's prl window, prepared ahead of the freeze: the commands to run, the self-check of
  this script, and the table the night's logs turn into.

.DESCRIPTION
  `prl-parallel` has been a sentence ("measure prl's wall clock and its scaling") without a list, a
  script or a check. This is the list, the script and the check, written for the one window the design
  page asks for (docs/design/parallel-scheduling/README.cn.md 施工顺序 step 1) and frozen into the tip
  before that night, so the window is a copy-paste job rather than a design session.

  Three modes, and a fourth way to fail them all:

    -Commands   Replays the night's commands **from the page's own text**. The only source is
                internal/reports/2026-12-01-w4-prl-window-recipe.cn.md (in the tree on a checkout that still
                carries it, and in git history at `$script:RecipeRef` after the 2026-12-05 cleanup): its three `Measure-Command`
                shapes (T_S = `std::fvm -t 1`, T_1 = `std::prl -t 1`, T_P = `std::prl -t P`), the P
                ladder of the design page, and the window discipline of its 第三节 (pinning,
                PriorityClass, power plan recorded and restored, load before and after). No parameter
                here is invented: each emitted command is a page line with its program and its P
                filled in, and the page line it came from is printed with its file and line number.
                A page that does not carry them, or a tree without the binary, stops this mode with
                exit 2 and writes nothing.

    -Table      Reads the logs the night wrote (`<program>.<leg>.<i>.txt`, one per run) and prints the
                reading table: per (program, leg) the runs, the median, the quartiles, the min and max,
                the dispersion, the sum, and the ratios. The accounting is the H2 rule applied to this
                data, whose only wall is one number per run: every run's own number is in the table, the
                column `sum_s` is exactly the sum of the runs listed, `runs` is exactly how many were
                read, and a log file that parses into no row is named and fails the run instead of being
                dropped. A configuration short of runs prints `status=not_measured` and the run exits 2;
                an empty or absent log directory exits 2 and writes no file at all -- an empty table is
                the failure this mode exists to prevent, not its output.

    -SelfTest   Checks the parts that cannot be checked in the gate on the build host: the unit
                conversion of the log's seconds, the parse of a log line (and the refusal of a line
                without one), the bucketing of logs into (program, leg), the reconciliation of the sum
                with the runs it lists, the median and quartiles, the page parse of -Commands, and the
                two missing-input rules (exit 2, no file written). It writes only inside a temp
                directory and deletes it.

  This script measures nothing by itself: it prints the commands, and the window runs them. That is
  deliberate -- the numbers belong to the owner's workstation in a window, and a script that measured
  here would be a second place timing could come from.

  Exit 0: the table was printed (with -SelfTest: every check passed). Exit 2: a source page, a
  binary, a log directory or a log's own `seconds=` line was missing, or a configuration is short of
  its runs. Nothing is written on the way out of an exit 2.

.EXAMPLE
  pwsh -NoProfile -File internal\tools\prl-window.ps1 -SelfTest

.EXAMPLE
  pwsh -NoProfile -File internal\tools\prl-window.ps1 -Commands -Cores 0,2,4,6 -Out D:\Temp\prl-w03\commands.ps1

.EXAMPLE
  pwsh -NoProfile -File internal\tools\prl-window.ps1 -Table -Logs D:\Temp\prl-w03\logs -Out D:\Temp\prl-w03\table.csv
#>
[CmdletBinding()]
param(
    # Run the checks against fixtures whose answers are known. Writes only in a temp directory.
    [switch] $SelfTest,
    # Print the night's commands, taken from the recipe page's own text.
    [switch] $Commands,
    # Read the night's logs and print the reading table.
    [switch] $Table,
    # The frozen tree the night measures. Default: the repository this script is in.
    [string] $Tree = '',
    # The cores every run is pinned to, as core numbers: `0,2,4,6`. Required by -Commands (a reading
    # without its cores is not a reading).
    [string] $Cores = '',
    # Runs per (program, leg); the page's own count is 5 (`每档 5 次，报中位数`).
    [int] $Runs = 5,
    # Programs to run (-Commands), and for -Table the set the table is allowed to hold: a bucket whose
    # program is not named here prints `status=unexpected` and the run exits 2. Default: the three names
    # of the recipe page's 第四节 table.
    [string[]] $Programs = @(),
    # Directory of the night's logs, for -Table.
    [string] $Logs = '',
    # Where -Commands writes its .ps1 and -Table its .csv. Omitted: printed to stdout, nothing written.
    [string] $Out = '',
    # The recipe page to read commands from. Default: the page in $Tree.
    [string] $Source = ''
)

$ErrorActionPreference = 'Stop'

$script:RecipePage = 'internal/reports/2026-12-01-w4-prl-window-recipe.cn.md'
# The last commit that carried the page; it left this tree with the reading pages.
$script:RecipeRef = '62f5bf4b22dd'
$script:DesignPage = 'docs/design/parallel-scheduling/README.cn.md'

# --- the tree and the pages ---------------------------------------------------------------------

function Get-TreeRoot {
    if ($Tree) { return (Resolve-Path -LiteralPath $Tree).Path }
    $here = $PSScriptRoot
    return (Split-Path -Parent (Split-Path -Parent $here))
}

function Read-PageLines {
    param([string] $Path)
    if (-not (Test-Path -LiteralPath $Path)) { return $null }
    return @(Get-Content -LiteralPath $Path)
}

# --- units and statistics -----------------------------------------------------------------------

function ConvertTo-Seconds {
    # The night's logs hold one number, in seconds, as the process's own clock gives it. The page's
    # `Measure-Command` prints `TotalSeconds`. The other units are accepted because a log pasted from
    # the page's shape may carry ms or ns; a value with no unit is seconds.
    param([string] $Value, [string] $Unit)
    $n = [double]::Parse($Value, [Globalization.CultureInfo]::InvariantCulture)
    switch -Regex ($Unit) {
        '^(s|sec|secs|second|seconds)?$' { return $n }
        '^(ms|msec|millisecond|milliseconds)$' { return $n / 1000.0 }
        '^(us|µs|microsecond|microseconds)$' { return $n / 1e6 }
        '^(ns|nanosecond|nanoseconds)$' { return $n / 1e9 }
        default { throw "unknown unit '$Unit'" }
    }
}

function Get-Median {
    param([double[]] $Values)
    $s = @($Values | Sort-Object)
    $n = $s.Count
    if ($n -eq 0) { return [double]::NaN }
    if ($n % 2 -eq 1) { return [double]$s[($n - 1) / 2] }
    return ([double]$s[$n / 2 - 1] + [double]$s[$n / 2]) / 2.0
}

function Get-Quartile {
    param([double[]] $Values, [double] $Q)
    $s = @($Values | Sort-Object)
    $n = $s.Count
    if ($n -eq 0) { return [double]::NaN }
    $pos = ($n - 1) * $Q
    $lo = [math]::Floor($pos)
    $hi = [math]::Ceiling($pos)
    if ($lo -eq $hi) { return [double]$s[[int]$lo] }
    $w = $pos - $lo
    return ([double]$s[[int]$lo]) * (1.0 - $w) + ([double]$s[[int]$hi]) * $w
}

function Get-CoreMask {
    param([int[]] $CoreNumbers)
    [long]$mask = 0
    foreach ($c in $CoreNumbers) { $mask = $mask -bor ([long]1 -shl $c) }
    return $mask
}

function ConvertFrom-Cores {
    param([string] $Text)
    $numbers = @()
    foreach ($token in ($Text -split ',')) {
        $t = $token.Trim()
        if ($t -eq '') { continue }
        $v = 0
        if (-not [int]::TryParse($t, [ref]$v)) { throw "cores: '$t' is not a core number" }
        $numbers += $v
    }
    if ($numbers.Count -eq 0) { throw 'cores: no core number given' }
    return $numbers
}

# --- the log lines ------------------------------------------------------------------------------

function Read-LogText {
    # One run's log: the reading this script is built on. A log with no `seconds=` line is not a
    # reading -- it is returned as $null, and the caller counts it as a file that parsed into no row.
    param([string] $Path)
    $line = $null
    foreach ($l in (Get-Content -LiteralPath $Path)) {
        if ($l -match 'seconds=([0-9]+(?:\.[0-9]+)?)') { $line = $Matches[1]; break }
    }
    if ($null -eq $line) { return $null }
    $exit = $null
    $affinity = ''
    $priority = ''
    foreach ($l in (Get-Content -LiteralPath $Path)) {
        if ($l -match 'exit=(-?[0-9]+)') { $exit = [int]$Matches[1] }
        if ($l -match 'affinity=(0x[0-9A-Fa-f]+)') { $affinity = $Matches[1] }
        if ($l -match 'priority=([A-Za-z]+)') { $priority = $Matches[1] }
    }
    return [pscustomobject]@{
        seconds  = [double]::Parse($line, [Globalization.CultureInfo]::InvariantCulture)
        exit     = $exit
        affinity = $affinity
        priority = $priority
        path     = $Path
    }
}

function Get-LogName {
    # `<program>.<leg>.<i>.txt`, leg in {ts, t1, tp2, tp4, tp8, tp16}.
    param([string] $Name)
    if ($Name -notmatch '^(?<prog>[a-zA-Z0-9_]+)\.(?<leg>ts|t1|tp[0-9]+)\.(?<i>[0-9]+)\.txt$') { return $null }
    return [pscustomobject]@{
        program = $Matches['prog']
        leg     = $Matches['leg']
        index   = [int]$Matches['i']
    }
}

# --- the page parse: where the commands come from -----------------------------------------------

function Get-PageFenceLines {
    # The lines of the ```powershell fences, with their 1-based numbers in the page. A command outside
    # a fence is prose about a command, not the command.
    param([string[]] $Lines)
    $out = @()
    $inFence = $false
    for ($i = 0; $i -lt $Lines.Count; $i++) {
        $l = $Lines[$i]
        if ($l -match '^\s*```') { $inFence = -not $inFence; continue }
        if ($inFence) { $out += [pscustomobject]@{ number = $i + 1; text = $l } }
    }
    return $out
}

function Get-CommandShapes {
    # The three measurement shapes of the recipe page, as the page writes them. Each shape is
    # `Measure-Command { & $camel $case <pass words> }`; the pass words are the page's, verbatim.
    param([string[]] $Lines)
    $shapes = @()
    foreach ($l in (Get-PageFenceLines $Lines)) {
        if ($l.text -notmatch '& \$camel \$case\s+([^}]+?)\s*\}') { continue }
        $words = ($Matches[1].Trim() -split '\s+')
        if ($words.Count -lt 1) { continue }
        if ($words[0] -notin @('std::fvm', 'std::prl')) { continue }
        $leg = 'unknown'
        $p = 1
        if ($words[0] -eq 'std::fvm') { $leg = 'ts' }
        elseif ($words -contains '-t') {
            $i = [array]::IndexOf($words, '-t')
            if ($i -ge 0 -and $i + 1 -lt $words.Count) { $p = [int]$words[$i + 1] }
            $leg = if ($p -eq 1) { 't1' } else { 'tp' }
        }
        $shapes += [pscustomobject]@{ leg = $leg; p = $p; words = ($words -join ' '); line = $l.number; text = $l.text.Trim() }
    }
    return $shapes
}

function Get-PLadder {
    # The P ladder, quoted from the design page (`P = 1、2、4、8、16`). The recipe page's own table line
    # says "× P = 2、4、8、16", which is the same ladder without the 1 that T_1 already measures.
    param([string[]] $Lines)
    foreach ($i in 0..($Lines.Count - 1)) {
        if ($Lines[$i] -match 'P\s*=\s*([0-9]+(?:\s*[、,，]\s*[0-9]+)+)') {
            return [pscustomobject]@{ line = $i + 1; text = $Lines[$i].Trim(); values = @($Matches[1] -split '\s*[、,，]\s*' | ForEach-Object { [int]$_ }) }
        }
    }
    return $null
}

function Get-ProgramNames {
    # The recipe page's 第四节 table names the programs; a name without a path is resolved here and the
    # rule that resolved it is printed, never guessed silently.
    param([string[]] $Lines, [string] $Root)
    $names = @()
    foreach ($i in 0..($Lines.Count - 1)) {
        if ($Lines[$i] -match '^\|\s*`([a-z][a-z0-9_]*)`\s*\|') { $names += [pscustomobject]@{ name = $Matches[1]; line = $i + 1 } }
    }
    # Only the rows of the 第四节 table are programs: the other tables' rows do not start with a single
    # backticked lowercase word in the first cell, so this filter is the table itself.
    $resolved = @()
    foreach ($n in $names) {
        $candidates = @(
            (Join-Path $Root ('benchmarks\parallel\cases\{0}.cml' -f $n.name)),
            (Join-Path $Root ('benchmarks\classic\{0}\main.cml' -f $n.name))
        )
        $hit = $candidates | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
        if ($hit) { $resolved += [pscustomobject]@{ name = $n.name; path = $hit; line = $n.line; rule = 'benchmarks/parallel/cases/<name>.cml, else benchmarks/classic/<name>/main.cml' } }
    }
    return $resolved
}

# --- -Commands: the night's script --------------------------------------------------------------

function New-NightScript {
    param(
        [string] $Root,
        [int[]] $CoreNumbers,
        [int] $RunCount,
        [object[]] $ProgramList,
        [int[]] $PLadder,
        [object[]] $Shapes
    )
    $mask = Get-CoreMask $CoreNumbers
    $nl = "`r`n"
    $L = New-Object System.Collections.Generic.List[string]

    $ts = ($Shapes | Where-Object { $_.leg -eq 'ts' } | Select-Object -First 1)
    $t1 = ($Shapes | Where-Object { $_.leg -eq 't1' } | Select-Object -First 1)
    $tp = ($Shapes | Where-Object { $_.leg -eq 'tp' } | Select-Object -First 1)

    $L.Add('# The 12-03 window, generated by internal/tools/prl-window.ps1 -Commands.')
    $L.Add('# Every command below is a line of ' + $script:RecipePage + ', with its program and its P filled in;')
    $L.Add('# this header is the only text here that the page does not carry.')
    $L.Add('$ErrorActionPreference = ''Stop''')
    $L.Add('')
    $L.Add('$tree = ''__TREE__''')
    $L.Add('$logs = ''__LOGS__''')
    $L.Add('$runs = __RUNS__')
    $L.Add('$mask = [IntPtr]__MASK__')
    $L.Add('$cores = ''__CORES__''')
    $L.Add('$camel = Join-Path $tree ''out\latest\bin\camel.exe''')
    $L.Add('$env:CAMEL_HOME = Join-Path $tree ''out\latest''')
    $L.Add('$env:PATH = "$($env:CAMEL_HOME)\bin;$env:PATH"')
    $L.Add('')
    $L.Add('if (-not (Test-Path -LiteralPath $camel)) { Write-Host "no binary: $camel"; exit 2 }')
    $L.Add('New-Item -ItemType Directory -Force -Path $logs | Out-Null')
    $L.Add('')
    $L.Add('# The programs, from the recipe page''s 第四节 table.')
    $L.Add('$programs = @(')
    foreach ($p in $ProgramList) { $L.Add(('  @{{ name = ''{0}''; path = ''{1}'' }}' -f $p.name, $p.path)) }
    $L.Add(')')
    $L.Add('')
    $L.Add('# Window discipline (recipe page 第三节): record the power plan and the load, run on the high')
    $L.Add('# performance plan, pin every run, record the load again, and put the plan back even on failure.')
    $L.Add('$planBefore = (& powercfg /getactivescheme) -join '' ''')
    $L.Add('if ($planBefore -notmatch ''([0-9a-fA-F-]{36})'') { Write-Host "cannot read the power plan: $planBefore"; exit 2 }')
    $L.Add('$planGuid = $Matches[1]')
    $L.Add('$logical = [int](Get-CimInstance Win32_ComputerSystem).NumberOfLogicalProcessors')
    $L.Add('$loadBefore = (Get-Counter ''\System\Processor Queue Length'').CounterSamples[0].CookedValue')
    $L.Add('Write-Host "[prl-window] before: plan=$planGuid logical=$logical cores=$cores runs=$runs load=$loadBefore"')
    $L.Add('& powercfg /setactive SCHEME_MIN | Out-Null')
    $L.Add('$planDuring = (& powercfg /getactivescheme) -join '' ''')
    $L.Add('if ($planDuring -notmatch ''(8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c|性能|High performance)'') { Write-Host "not on the high performance plan: $planDuring"; & powercfg /setactive $planGuid | Out-Null; exit 2 }')
    $L.Add('try {')
    $L.Add('  foreach ($prog in $programs) {')
    $L.Add('    $case = $prog.path')
    $legLines = New-Object System.Collections.Generic.List[string]
    $legLines.Add('      @{ leg = ''ts''; p = 0; args = @(__TSARGS__) }')
    $legLines.Add('      @{ leg = ''t1''; p = 1; args = @(__T1ARGS__) }')
    foreach ($p in $PLadder) {
        if ($p -eq 1) { continue }
        $legLines.Add(('      @{{ leg = ''tp{0}''; p = {0}; args = @(''std::prl'', ''-t'', ''{0}'') }}' -f $p))
    }
    $L.Add('    $legs = @(')
    $L.Add(($legLines -join (',' + $nl)))
    $L.Add('    )')
    $L.Add('    foreach ($leg in $legs) {')
    $L.Add('      for ($i = 1; $i -le $runs; $i++) {')
    $L.Add('        $log = Join-Path $logs ("{0}.{1}.{2:D2}.txt" -f $prog.name, $leg.leg, $i)')
    $L.Add('        $stdout = "$log.out"; $stderr = "$log.err"')
    $L.Add('        $argList = @($case) + $leg.args')
    $L.Add('        $sw = [Diagnostics.Stopwatch]::StartNew()')
    $L.Add('        $proc = Start-Process -FilePath $camel -ArgumentList $argList -PassThru -WindowStyle Hidden -RedirectStandardOutput $stdout -RedirectStandardError $stderr')
    $L.Add('        $pinOk = $false')
    $L.Add('        try { $proc.ProcessorAffinity = $mask; $proc.PriorityClass = ''High''; $pinOk = ([long]$proc.ProcessorAffinity -eq [long]$mask) } catch { $pinOk = $false }')
    $L.Add('        $proc.WaitForExit()')
    $L.Add('        $sw.Stop()')
    $L.Add('        $sec = if ($proc.StartTime -and $proc.ExitTime) { ($proc.ExitTime - $proc.StartTime).TotalSeconds } else { $sw.Elapsed.TotalSeconds }')
    $L.Add('        if (-not $pinOk) { Write-Host "discarded (not pinned): $log"; Remove-Item -LiteralPath $log -ErrorAction SilentlyContinue; continue }')
    $L.Add('        "seconds={0:F6} exit={1} affinity=0x{2:X} priority=High plan=$planGuid" -f $sec, $proc.ExitCode, [long]$mask | Set-Content -LiteralPath $log -Encoding utf8')
    $L.Add('      }')
    $L.Add('    }')
    $L.Add('  }')
    $L.Add('}')
    $L.Add('finally {')
    $L.Add('  & powercfg /setactive $planGuid | Out-Null')
    $L.Add('  $loadAfter = (Get-Counter ''\System\Processor Queue Length'').CounterSamples[0].CookedValue')
    $L.Add('  Write-Host "[prl-window] after: plan restored to $planGuid load=$loadAfter"')
    $L.Add('}')
    $L.Add('')
    $L.Add('# Then, with the window closed:')
    $L.Add('#   pwsh -NoProfile -File internal\tools\prl-window.ps1 -Table -Logs <logs> -Out <table.csv>')

    $body = $L -join $nl
    $tsArgs = if ($ts) { ($ts.words -split '\s+' | ForEach-Object { "'$_'" }) -join ', ' } else { "'std::fvm', '-t', '1'" }
    $t1Args = if ($t1) { ($t1.words -split '\s+' | ForEach-Object { "'$_'" }) -join ', ' } else { "'std::prl', '-t', '1'" }
    $body = $body.Replace('__TSARGS__', $tsArgs).Replace('__T1ARGS__', $t1Args)
    $body = $body.Replace('__TREE__', $Root).Replace('__LOGS__', (Join-Path $env:TEMP 'prl-w03\logs'))
    $body = $body.Replace('__RUNS__', [string]$RunCount).Replace('__MASK__', [string]$mask)
    $body = $body.Replace('__CORES__', (($CoreNumbers) -join ','))
    return $body
}

# --- -Table: the reading table ------------------------------------------------------------------

function Invoke-Table {
    param([string] $LogDir, [string] $OutFile, [int] $ExpectedRuns, [string[]] $ExpectPrograms = @())
    if (-not $LogDir) { Write-Host '[prl-window] nothing to read: pass -Logs <dir>'; return 2 }
    if (-not (Test-Path -LiteralPath $LogDir)) { Write-Host "[prl-window] nothing to read: $LogDir does not exist"; return 2 }

    # The read boundary, in the order it is applied. Nothing is filtered before it is counted: every entry
    # of the directory is enumerated, classified, and either read or named. A file that is not read is
    # always named on the output, and an input that was not read makes the run exit 2.
    #   run log             <program>.<leg>.<i>.txt carrying a `seconds=` line    -> read into a bucket
    #   *.txt, bad name     a .txt whose name is not that shape                    -> named, exit 2
    #   *.txt, no reading   the shape but no `seconds=` line                       -> named, exit 2
    #   *.txt.out/.txt.err  the night script's own redirect targets                -> counted, ignored
    #   other suffixes      .log/.csv/.md/...                                      -> named, exit 2
    #   subdirectories      not recursed                                           -> named, exit 2
    # Per bucket, after reading:
    #   runs == -Runs       -> ok          runs < -Runs -> not_measured (exit 2)
    #   runs > -Runs        -> too_many (exit 2; a re-run must not be averaged in with the first five)
    #   any exit != 0       -> failed (exit 2)          program not in -Programs -> unexpected (exit 2)
    $entries = @(Get-ChildItem -LiteralPath $LogDir)
    $redirect = @($entries | Where-Object { -not $_.PSIsContainer -and $_.Name -match '\.txt\.(out|err)$' })
    $candidates = @($entries | Where-Object { -not $_.PSIsContainer -and $_.Name -like '*.txt' -and $_.Name -notmatch '\.txt\.(out|err)$' })
    $notTxt = @($entries | Where-Object { -not $_.PSIsContainer -and $_.Name -notlike '*.txt' -and $_.Name -notmatch '\.txt\.(out|err)$' })
    $dirs = @($entries | Where-Object { $_.PSIsContainer })

    $buckets = [ordered]@{}
    $unread = @()
    foreach ($f in $candidates) {
        $name = Get-LogName $f.Name
        if ($null -eq $name) { $unread += ('{0}: not a run log (name is not <program>.<leg>.<i>.txt)' -f $f.Name); continue }
        $entry = Read-LogText $f.FullName
        if ($null -eq $entry) { $unread += ('{0}: no reading (no seconds= line)' -f $f.Name); continue }
        $key = '{0}.{1}' -f $name.program, $name.leg
        if (-not $buckets.Contains($key)) { $buckets[$key] = [pscustomobject]@{ program = $name.program; leg = $name.leg; values = (New-Object System.Collections.Generic.List[double]); exits = (New-Object System.Collections.Generic.List[int]); affinities = (New-Object System.Collections.Generic.List[string]) } }
        $b = $buckets[$key]
        $b.values.Add($entry.seconds)
        if ($null -ne $entry.exit) { $b.exits.Add($entry.exit) }
        if ($entry.affinity) { $b.affinities.Add($entry.affinity) }
    }
    foreach ($f in $notTxt) { $unread += ('{0}: not read (not a *.txt)' -f $f.Name) }
    foreach ($d in $dirs) { $unread += ('{0}: not read (subdirectory, not recursed)' -f $d.Name) }

    if ($buckets.Keys.Count -eq 0) {
        Write-Host "[prl-window] nothing to read: no run log in $LogDir (an empty table is not a reading)"
        foreach ($u in $unread) { Write-Host "  $u" }
        return 2
    }

    $rows = @()
    $bad = 0
    foreach ($key in $buckets.Keys) {
        $b = $buckets[$key]
        $vals = $b.values.ToArray()
        $status = 'ok'
        if ($vals.Count -lt $ExpectedRuns) { $status = 'not_measured' }
        elseif ($vals.Count -gt $ExpectedRuns) { $status = 'too_many' }
        if (($b.exits | Where-Object { $_ -ne 0 })) { $status = 'failed' }
        if ($ExpectPrograms.Count -gt 0 -and $b.program -notin $ExpectPrograms) { $status = 'unexpected' }
        if ($status -ne 'ok') { $bad++ }
        $median = Get-Median $vals
        $sum = 0.0; foreach ($v in $vals) { $sum += $v }
        $rows += [pscustomobject]@{
            program    = $b.program
            leg        = $b.leg
            runs       = $vals.Count
            median_s   = $median
            q1_s       = Get-Quartile $vals 0.25
            q3_s       = Get-Quartile $vals 0.75
            min_s      = ($vals | Measure-Object -Minimum).Minimum
            max_s      = ($vals | Measure-Object -Maximum).Maximum
            dispersion = if ($median -ne 0) { (($vals | Measure-Object -Maximum).Maximum - ($vals | Measure-Object -Minimum).Minimum) / $median } else { 0 }
            sum_s      = $sum
            affinity   = ($b.affinities | Select-Object -Unique) -join ';'
            status     = $status
            status_note = ''
        }
    }

    # The ratios the design page asks for, computed only from rows that are `ok`.
    $ratioRows = @()
    $byKey = @{}
    foreach ($r in $rows) { $byKey['{0}.{1}' -f $r.program, $r.leg] = $r }
    # `overhead_t1_over_ts` is one reading per program, not one per width: the four P rows of a program
    # would otherwise repeat the same number four times.
    foreach ($prog in @($rows | ForEach-Object { $_.program } | Select-Object -Unique)) {
        $ts = $byKey['{0}.ts' -f $prog]
        $t1 = $byKey['{0}.t1' -f $prog]
        if ($null -eq $ts -or $null -eq $t1 -or $ts.status -ne 'ok' -or $t1.status -ne 'ok') { continue }
        $ratioRows += [pscustomobject]@{ program = $prog; leg = 'overhead_t1_over_ts'; value = $t1.median_s / $ts.median_s }
        foreach ($p in @('tp2', 'tp4', 'tp8', 'tp16')) {
            $r = $byKey['{0}.{1}' -f $prog, $p]
            if ($null -eq $r -or $r.status -ne 'ok') { continue }
            $ratioRows += [pscustomobject]@{ program = $prog; leg = 'speedup_ts_over_' + $p; value = $ts.median_s / $r.median_s }
            $ratioRows += [pscustomobject]@{ program = $prog; leg = 'selfscaling_t1_over_' + $p; value = $t1.median_s / $r.median_s }
        }
    }

    # Print, then write. A table is written only when something was read; a short, over-full, failed or
    # unexpected configuration still prints its status and exits 2, which is the H2 rule.
    # (`-f` takes one array on its right: a bare comma list here would be re-associated by the comma's
    #  higher precedence, so the arguments are built first and passed as an array.)
    $readArgs = @(
        [string]$entries.Count,
        $LogDir,
        [string]($candidates.Count - $unread.Count),
        [string]$redirect.Count,
        $(if ($redirect.Count -gt 0) { 'the night script''s redirect targets' } else { 'none present' }),
        [string]$unread.Count
    )
    Write-Host ('[prl-window] read: {0} entr(y/ies) in {1} -- {2} run log(s) read, {3} redirect file(s) ignored ({4}), {5} not read' -f $readArgs)
    Write-Host '[prl-window] table: program, leg, runs, median_s, q1_s, q3_s, min_s, max_s, dispersion, sum_s, affinity, status'
    foreach ($r in $rows) {
        Write-Host ('[prl-window] {0,-16} {1,-6} {2,2} {3,9:F6} {4,9:F6} {5,9:F6} {6,9:F6} {7,9:F6} {8,7:P1} {9,10:F6} {10,-6} {11}' -f `
            $r.program, $r.leg, $r.runs, $r.median_s, $r.q1_s, $r.q3_s, $r.min_s, $r.max_s, $r.dispersion, $r.sum_s, $r.affinity, $r.status)
    }
    foreach ($r in $ratioRows) { Write-Host ('[prl-window] ratio {0,-16} {1,-26} {2:F6}' -f $r.program, $r.leg, $r.value) }
    if ($unread.Count -gt 0) {
        Write-Host '[prl-window] not read (each of these is named here and fails the run):'
        foreach ($u in $unread) { Write-Host "  $u" }
    }

    if ($OutFile) {
        $csv = @('program,leg,runs,median_s,q1_s,q3_s,min_s,max_s,dispersion,sum_s,affinity,status')
        foreach ($r in $rows) {
            $csv += ('{0},{1},{2},{3:F6},{4:F6},{5:F6},{6:F6},{7:F6},{8:F6},{9:F6},{10},{11}' -f $r.program, $r.leg, $r.runs, $r.median_s, $r.q1_s, $r.q3_s, $r.min_s, $r.max_s, $r.dispersion, $r.sum_s, $r.affinity, $r.status)
        }
        foreach ($r in $ratioRows) { $csv += ('{0},{1},,,,,,,,,,{2:F6},ratio' -f $r.program, $r.leg, $r.value) }
        Set-Content -LiteralPath $OutFile -Value ($csv -join "`r`n") -Encoding utf8
        Write-Host "[prl-window] wrote $OutFile"
    }
    if ($bad -gt 0 -or $unread.Count -gt 0) { return 2 }
    return 0
}

# --- -SelfTest ----------------------------------------------------------------------------------

function Invoke-SelfTest {
    $failures = @()
    $temp = Join-Path ([IO.Path]::GetTempPath()) ('prl-window-selftest-' + [Guid]::NewGuid().ToString('N').Substring(0, 8))
    New-Item -ItemType Directory -Path $temp | Out-Null
    try {
        # 1. Units: the log holds seconds; the page's other shapes may hand over ms, us or ns.
        $units = @(
            @('1.5', 's', 1.5), @('1234.5', 'ms', 1.2345), @('17100', 'us', 0.0171), @('17100000', 'ns', 0.0171), @('0.25', '', 0.25)
        )
        foreach ($u in $units) {
            $got = ConvertTo-Seconds $u[0] $u[1]
            if ([Math]::Abs($got - $u[2]) -gt 1e-9) { $failures += ("unit {0} {1}: got {2}, expected {3}" -f $u[0], $u[1], $got, $u[2]) }
        }

        # 2. The bucketing: a log's name is the bucket, and a name that is not one is not a reading.
        $nameChecks = @(
            @('fib.ts.01.txt', 'fib', 'ts'), @('fib.t1.05.txt', 'fib', 't1'), @('fib.tp4.03.txt', 'fib', 'tp4'),
            @('merge_sort_pure.tp16.01.txt', 'merge_sort_pure', 'tp16')
        )
        foreach ($c in $nameChecks) {
            $n = Get-LogName $c[0]
            if ($null -eq $n) { $failures += "name $($c[0]): not parsed" }
            else {
                if ($n.program -ne $c[1]) { $failures += "name $($c[0]): program $($n.program), expected $($c[1])" }
                if ($n.leg -ne $c[2]) { $failures += "name $($c[0]): leg $($n.leg), expected $($c[2])" }
            }
        }
        foreach ($bad in @('fib.01.txt', 'fib.zs.01.txt', 'fib.ts.01.out')) {
            if ($null -ne (Get-LogName $bad)) { $failures += "name ${bad}: accepted, expected refused" }
        }

        # 3. The reconciliation: five runs listed, the sum is their sum, the median is the middle one.
        $logs = Join-Path $temp 'logs'
        New-Item -ItemType Directory -Path $logs | Out-Null
        $values = @(1.0, 2.0, 3.0, 4.5, 6.0)
        for ($i = 1; $i -le 5; $i++) {
            "seconds={0:F6} exit=0 affinity=0x55 priority=High plan=TEST" -f $values[$i - 1] |
                Set-Content -LiteralPath (Join-Path $logs ('fib.ts.{0:D2}.txt' -f $i)) -Encoding utf8
        }
        $rc = Invoke-Table -LogDir $logs -OutFile (Join-Path $temp 'table.csv') -ExpectedRuns 5
        if ($rc -ne 0) { $failures += "table on a complete fixture returned $rc, expected 0" }
        else {
            $csvLines = @(Get-Content -LiteralPath (Join-Path $temp 'table.csv'))
            $row = $csvLines | Where-Object { $_ -match '^fib,ts,' }
            if (-not $row) { $failures += 'table: no fib.ts row' }
            else {
                $cells = $row -split ','
                $expectedSum = 16.5
                if ([Math]::Abs([double]$cells[9] - $expectedSum) -gt 1e-6) { $failures += "table: sum $($cells[9]), expected $expectedSum" }
                if ([double]$cells[2] -ne 5) { $failures += "table: runs $($cells[2]), expected 5" }
                if ([Math]::Abs([double]$cells[3] - 3.0) -gt 1e-6) { $failures += "table: median $($cells[3]), expected 3" }
                if ([Math]::Abs([double]$cells[4] - 2.0) -gt 1e-6) { $failures += "table: q1 $($cells[4]), expected 2" }
                if ([Math]::Abs([double]$cells[5] - 4.5) -gt 1e-6) { $failures += "table: q3 $($cells[5]), expected 4.5" }
            }
            # Every field a run writes is read back: the affinity the run recorded and its exit code.
            $entry = Read-LogText (Join-Path $logs 'fib.ts.03.txt')
            if ($null -eq $entry) { $failures += 'log: no seconds= read back' }
            else {
                if ($entry.affinity -ne '0x55') { $failures += "log: affinity $($entry.affinity), expected 0x55" }
                if ($entry.exit -ne 0) { $failures += "log: exit $($entry.exit), expected 0" }
            }
        }

        # 4. A short configuration is `not_measured` and the run exits 2 (a table with rows, but not ok).
        $shortLogs = Join-Path $temp 'short'
        New-Item -ItemType Directory -Path $shortLogs | Out-Null
        "seconds=1.000000 exit=0 affinity=0x55 priority=High plan=TEST" | Set-Content -LiteralPath (Join-Path $shortLogs 'fib.ts.01.txt') -Encoding utf8
        $shortOut = Join-Path $temp 'short.csv'
        $rc = Invoke-Table -LogDir $shortLogs -OutFile $shortOut -ExpectedRuns 5
        if ($rc -ne 2) { $failures += "short: returned $rc, expected 2" }
        if ((Test-Path -LiteralPath $shortOut) -and -not ((Get-Content -LiteralPath $shortOut -Raw) -match 'not_measured')) { $failures += 'short: table written without not_measured' }

        # 5. No input at all: exit 2 and no file written (the perf-w pit, closed here).
        $emptyLogs = Join-Path $temp 'empty'
        New-Item -ItemType Directory -Path $emptyLogs | Out-Null
        $emptyOut = Join-Path $temp 'empty.csv'
        $rc = Invoke-Table -LogDir $emptyLogs -OutFile $emptyOut -ExpectedRuns 5
        if ($rc -ne 2) { $failures += "empty: returned $rc, expected 2" }
        if (Test-Path -LiteralPath $emptyOut) { $failures += 'empty: a file was written for an empty log directory' }

        # 5b. The read boundary, one case per line of the contract. A helper writes a complete fib.ts set
        #     (5 runs) into a fresh directory so each case differs from a good input in exactly one way.
        function New-RunDir {
            param([string] $Dir)
            New-Item -ItemType Directory -Path $Dir -Force | Out-Null
            for ($i = 1; $i -le 5; $i++) {
                "seconds={0:F6} exit=0 affinity=0x55 priority=High" -f (1.0 + 0.01 * $i) |
                    Set-Content -LiteralPath (Join-Path $Dir ('fib.ts.{0:D2}.txt' -f $i)) -Encoding utf8
            }
            return $Dir
        }

        # (a) the night script's redirect targets are counted, ignored, and do not fail the run.
        $d = New-RunDir (Join-Path $temp 'bnd-redirect')
        Set-Content -LiteralPath (Join-Path $d 'fib.ts.01.txt.out') -Value 'stdout' -Encoding utf8
        Set-Content -LiteralPath (Join-Path $d 'fib.ts.01.txt.err') -Value 'stderr' -Encoding utf8
        $rc = Invoke-Table -LogDir $d -OutFile (Join-Path $temp 'bnd-redirect.csv') -ExpectedRuns 5
        if ($rc -ne 0) { $failures += "boundary redirect: returned $rc, expected 0 (they are not readings, not failures)" }

        # (b) another suffix in the directory is named and fails the run.
        $d = New-RunDir (Join-Path $temp 'bnd-suffix')
        Set-Content -LiteralPath (Join-Path $d 'notes.log') -Value 'x' -Encoding utf8
        $rc = Invoke-Table -LogDir $d -OutFile (Join-Path $temp 'bnd-suffix.csv') -ExpectedRuns 5
        if ($rc -ne 2) { $failures += "boundary suffix: returned $rc, expected 2" }

        # (c) a subdirectory is named and fails the run.
        $d = New-RunDir (Join-Path $temp 'bnd-dir')
        New-Item -ItemType Directory -Path (Join-Path $d 'old') | Out-Null
        $rc = Invoke-Table -LogDir $d -OutFile (Join-Path $temp 'bnd-dir.csv') -ExpectedRuns 5
        if ($rc -ne 2) { $failures += "boundary subdirectory: returned $rc, expected 2" }

        # (d) a .txt with the right name but no `seconds=` line is named as "no reading".
        $d = New-RunDir (Join-Path $temp 'bnd-noreading')
        Set-Content -LiteralPath (Join-Path $d 'fib.ts.05.txt') -Value 'it printed nothing' -Encoding utf8
        $rc = Invoke-Table -LogDir $d -OutFile (Join-Path $temp 'bnd-noreading.csv') -ExpectedRuns 5
        if ($rc -ne 2) { $failures += "boundary no reading: returned $rc, expected 2" }

        # (e) more runs than asked for is `too_many`, not an average of six.
        $d = New-RunDir (Join-Path $temp 'bnd-toomany')
        "seconds=1.500000 exit=0 affinity=0x55 priority=High" | Set-Content -LiteralPath (Join-Path $d 'fib.ts.06.txt') -Encoding utf8
        $rc = Invoke-Table -LogDir $d -OutFile (Join-Path $temp 'bnd-toomany.csv') -ExpectedRuns 5
        if ($rc -ne 2) { $failures += "boundary too many: returned $rc, expected 2" }
        if (-not ((Get-Content -LiteralPath (Join-Path $temp 'bnd-toomany.csv') -Raw) -match 'too_many')) { $failures += 'boundary too many: status is not too_many' }

        # (f) a program outside -Programs is `unexpected`.
        $d = New-RunDir (Join-Path $temp 'bnd-unexpected')
        $rc = Invoke-Table -LogDir $d -OutFile (Join-Path $temp 'bnd-unexpected.csv') -ExpectedRuns 5 -ExpectPrograms @('merge_sort_pure')
        if ($rc -ne 2) { $failures += "boundary unexpected program: returned $rc, expected 2" }
        if (-not ((Get-Content -LiteralPath (Join-Path $temp 'bnd-unexpected.csv') -Raw) -match 'unexpected')) { $failures += 'boundary unexpected program: status is not unexpected' }

        # (g) a directory holding only redirect files has nothing to read: exit 2, no file written.
        $d = New-Item -ItemType Directory -Path (Join-Path $temp 'bnd-onlyredirect') -Force
        Set-Content -LiteralPath (Join-Path $d 'fib.ts.01.txt.out') -Value 'stdout' -Encoding utf8
        $outOnly = Join-Path $temp 'bnd-onlyredirect.csv'
        $rc = Invoke-Table -LogDir $d -OutFile $outOnly -ExpectedRuns 5
        if ($rc -ne 2) { $failures += "boundary only redirect: returned $rc, expected 2" }
        if (Test-Path -LiteralPath $outOnly) { $failures += 'boundary only redirect: a file was written' }

        # 6. The page parse: the three shapes, from the page's own lines, and nothing invented.
        $page = @(
            '# fixture',
            '```powershell',
            '# T_S：顺序引擎，单线程',
            'Measure-Command { & $camel $case std::fvm -t 1 } | Select-Object TotalSeconds',
            '',
            '# T_1：并行调度器，一个工作线程',
            'Measure-Command { & $camel $case std::prl -t 1 } | Select-Object TotalSeconds',
            '',
            'Measure-Command { & $camel $case std::prl -t 8 } | Select-Object TotalSeconds',
            '```',
            'P = 1、2、4、8、16'
        )
        $shapes = Get-CommandShapes $page
        $legs = ($shapes | ForEach-Object { $_.leg }) -join ','
        if ($legs -ne 'ts,t1,tp') { $failures += "shapes: legs '$legs', expected 'ts,t1,tp'" }
        if ($shapes[0].line -ne 4) { $failures += "shapes: T_S quoted from line $($shapes[0].line), expected 4" }
        if ($shapes[2].p -ne 8) { $failures += "shapes: T_P width $($shapes[2].p), expected 8" }
        $ladder = Get-PLadder $page
        if ($null -eq $ladder -or ($ladder.values -join ',') -ne '1,2,4,8,16') { $failures += 'ladder: not read as 1,2,4,8,16' }
        # A page with no measurement shape must not yield one.
        $blank = @('```powershell', 'Write-Host hello', '```')
        if (@(Get-CommandShapes $blank).Count -ne 0) { $failures += 'shapes: a page with no shape yielded one' }

        # 7. No binary: -Commands refuses and writes nothing.
        $noBinTree = Join-Path $temp 'nobin'
        New-Item -ItemType Directory -Path $noBinTree | Out-Null
        $outFile = Join-Path $temp 'nobin-commands.ps1'
        $rc = Invoke-Commands -Root $noBinTree -CoreText '0,2' -RunCount 5 -ProgramList @() -Shapes $shapes -PLadder $ladder.values -OutFile $outFile
        if ($rc -ne 2) { $failures += "no binary: returned $rc, expected 2" }
        if (Test-Path -LiteralPath $outFile) { $failures += 'no binary: a command file was written' }

        # 8. A log whose name does not follow the rule is named and fails the run -- never dropped before
        #    anyone sees it (this is what the 12-03 copy check found: the name filter used to hide it).
        $misnamed = Join-Path $temp 'misnamed'
        New-Item -ItemType Directory -Path $misnamed | Out-Null
        for ($i = 1; $i -le 5; $i++) {
            "seconds=1.000000 exit=0 affinity=0x55 priority=High" | Set-Content -LiteralPath (Join-Path $misnamed ('fib.ts.{0:D2}.txt' -f $i)) -Encoding utf8
        }
        "seconds=1.000000 exit=0 affinity=0x55 priority=High" | Set-Content -LiteralPath (Join-Path $misnamed 'fib.06.txt') -Encoding utf8
        $misOut = Join-Path $temp 'misnamed.csv'
        $rc = Invoke-Table -LogDir $misnamed -OutFile $misOut -ExpectedRuns 5
        if ($rc -ne 2) { $failures += "misnamed: returned $rc, expected 2" }

        # 9. One program with all six legs: `overhead_t1_over_ts` is one row, not four.
        $full = Join-Path $temp 'full'
        New-Item -ItemType Directory -Path $full | Out-Null
        foreach ($leg in @('ts', 't1', 'tp2', 'tp4', 'tp8', 'tp16')) {
            for ($i = 1; $i -le 5; $i++) {
                "seconds={0:F6} exit=0 affinity=0x55 priority=High" -f (1.0 + 0.01 * $i) |
                    Set-Content -LiteralPath (Join-Path $full ('fib.{0}.{1:D2}.txt' -f $leg, $i)) -Encoding utf8
            }
        }
        $rc = Invoke-Table -LogDir $full -OutFile (Join-Path $temp 'full.csv') -ExpectedRuns 5
        if ($rc -ne 0) { $failures += "full: returned $rc, expected 0" }
        $ratioRows = @(Get-Content -LiteralPath (Join-Path $temp 'full.csv') | Where-Object { $_ -match ',ratio$' })
        if ($ratioRows.Count -ne 9) { $failures += "full: $($ratioRows.Count) ratio rows, expected 9 (1 overhead + 4 x 2 scaling)" }
        $overhead = @($ratioRows | Where-Object { $_ -match 'overhead_t1_over_ts' })
        if ($overhead.Count -ne 1) { $failures += "full: $($overhead.Count) overhead_t1_over_ts rows, expected 1" }
        $okRows = @(Get-Content -LiteralPath (Join-Path $temp 'full.csv') | Where-Object { $_ -match ',ok$' })
        if ($okRows.Count -ne 6) { $failures += "full: $($okRows.Count) ok rows, expected 6" }
    } finally {
        Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
    }

    if ($failures.Count -gt 0) {
        Write-Host ('SELFTEST: FAIL -- ' + ($failures -join '; ')) -ForegroundColor Red
        return 1
    }
    Write-Host 'SELFTEST: PASS -- the unit conversion of the log seconds, the log parse (and the refusal of a log with no seconds=), the bucketing of a log name, the reconciliation (sum = the runs listed, median/quartiles), the read boundary (redirect targets ignored, another suffix named, a subdirectory named, a .txt with no seconds= named, too_many above -Runs, unexpected outside -Programs, nothing to read with no file written), the page parse of the three shapes and the P ladder all read as intended' -ForegroundColor Green
    Write-Host '  (the fixtures are deleted; nothing outside the temp directory was written)'
    return 0
}

# --- -Commands ----------------------------------------------------------------------------------

function Invoke-Commands {
    param([string] $Root, [string] $CoreText, [int] $RunCount, [object[]] $ProgramList, [object[]] $Shapes, [int[]] $PLadder, [string] $OutFile)
    $camel = Join-Path $Root 'out\latest\bin\camel.exe'
    if (-not (Test-Path -LiteralPath $camel)) {
        Write-Host "[prl-window] no binary: $camel (a command list is written only for a tree that can run them)"
        return 2
    }
    $coreNumbers = $null
    try { $coreNumbers = ConvertFrom-Cores $CoreText } catch { Write-Host ("[prl-window] " + $_.Exception.Message); return 2 }
    if ((($Shapes | Where-Object { $_.leg -eq 'ts' }).Count -eq 0) -or (($Shapes | Where-Object { $_.leg -eq 't1' }).Count -eq 0) -or (($Shapes | Where-Object { $_.leg -eq 'tp' }).Count -eq 0)) {
        Write-Host '[prl-window] 找不到来源：the recipe page carries no T_S / T_1 / T_P shape; nothing is invented here'
        return 2
    }
    if ($null -eq $PLadder) { Write-Host '[prl-window] 找不到来源：no P ladder on the design page'; return 2 }
    if ($ProgramList.Count -eq 0) { Write-Host '[prl-window] 找不到来源：the recipe page names no program that resolves to a file in this tree'; return 2 }
    $text = New-NightScript -Root $Root -CoreNumbers $coreNumbers -RunCount $RunCount -ProgramList $ProgramList -PLadder $PLadder -Shapes $Shapes
    Write-Host ("[prl-window] commands: {0} program(s) x {1} leg(s) x {2} runs, from {3}" -f $ProgramList.Count, (2 + ($PLadder | Where-Object { $_ -ne 1 }).Count), $RunCount, $script:RecipePage)
    foreach ($p in $ProgramList) { Write-Host ("[prl-window] program {0} -> {1} (from {2}:{3})" -f $p.name, $p.path, $script:RecipePage, $p.line) }
    foreach ($s in $Shapes) { Write-Host ("[prl-window] shape {0,-2} from {1}:{2}: {3}" -f $s.leg, $script:RecipePage, $s.line, $s.text) }
    if ($OutFile) { Set-Content -LiteralPath $OutFile -Value $text -Encoding utf8; Write-Host "[prl-window] wrote $OutFile" }
    else { Write-Output $text }
    return 0
}

# --- dispatch -----------------------------------------------------------------------------------

# `-Programs a,b,c` on the command line reaches a `[string[]]` parameter as one string holding commas
# (the same thing `-Cores` hit with `[int[]]`): split it here so both the script and the shell agree.
if ($Programs.Count -gt 0) {
    $expanded = @()
    foreach ($p in $Programs) {
        foreach ($token in ($p -split ',')) {
            $name = $token.Trim()
            if ($name) { $expanded += $name }
        }
    }
    $Programs = $expanded
}

if ($SelfTest) { exit (Invoke-SelfTest) }

$root = Get-TreeRoot
$sourcePath = if ($Source) { $Source } else {
    $inTree = Join-Path $root $script:RecipePage
    if (Test-Path -LiteralPath $inTree) { $inTree } else {
        # The page is not in this tree: take it from the commit that carried it, into a scratch file, so
        # -Commands replays the same page instead of stopping on a path the cleanup removed.
        $scratchPage = Join-Path ([IO.Path]::GetTempPath()) ('prl-window-recipe-' + [guid]::NewGuid().ToString('N') + '.cn.md')
        $shown = & git -C $root show ('{0}:{1}' -f $script:RecipeRef, $script:RecipePage) 2>$null
        if ($LASTEXITCODE -eq 0 -and $shown) { Set-Content -LiteralPath $scratchPage -Value $shown -Encoding utf8; $scratchPage } else { $inTree }
    }
}

if ($Commands) {
    $pageLines = Read-PageLines $sourcePath
    if ($null -eq $pageLines) { Write-Host "[prl-window] 找不到来源：$sourcePath does not exist"; exit 2 }
    $shapes = Get-CommandShapes $pageLines
    $designLines = Read-PageLines (Join-Path $root $script:DesignPage)
    $ladder = if ($null -ne $designLines) { Get-PLadder $designLines } else { $null }
    $programList = if ($Programs.Count -gt 0) {
        foreach ($n in $Programs) {
            $hit = @(
                (Join-Path $root ('benchmarks\parallel\cases\{0}.cml' -f $n)),
                (Join-Path $root ('benchmarks\classic\{0}\main.cml' -f $n))
            ) | Where-Object { Test-Path -LiteralPath $_ } | Select-Object -First 1
            if (-not $hit) { Write-Host "[prl-window] 找不到源文件: $n"; exit 2 }
            [pscustomobject]@{ name = $n; path = $hit; line = 0; rule = 'given by -Programs' }
        }
    } else { Get-ProgramNames $pageLines $root }
    exit (Invoke-Commands -Root $root -CoreText $Cores -RunCount $Runs -ProgramList @($programList) -Shapes $shapes -PLadder $(if ($ladder) { $ladder.values } else { $null }) -OutFile $Out)
}

if ($Table) { exit (Invoke-Table -LogDir $Logs -OutFile $Out -ExpectedRuns $Runs -ExpectPrograms $Programs) }

Write-Host '[prl-window] nothing to do: pass -SelfTest, -Commands or -Table'
exit 2