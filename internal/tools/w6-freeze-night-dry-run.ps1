# W6 on the freeze night, walked as a checklist before anyone starts it.
#
# The freeze-night walk checks that every step of the night's plan can find its command, its
# script and its input. The plan puts the whole-corpus reading on the build host and says nothing
# about minutes: the buckets are a function of exit codes and output bytes, so the load on that
# machine cannot move them. What it leaves to the night is the *order* of the commands and what
# each one is supposed to leave behind. This tool is that order, checked without running anything:
# for every step it asks whether the command exists here, whether the script and the inputs it
# reads are in the tree, and whether the directory it writes into can be written. It starts no
# `camel`, it starts no corpus, it writes no file, and it reads no clock -- a dry run that measured
# something would be a reading in the freeze window, which is the one thing the plan reserves for
# the workstation.
#
# The list itself is the other half of this tool: `Get-W6Steps` is the command list, and the same
# steps written out as commands for the operator live beside the plan page; this tool only checks
# their inputs exist. Each step carries its `source`, and a step whose command the repository does
# not actually contain says so in `source` instead of inventing one; the dry run reports that field
# but cannot check it (a claim about prose is not a file).
#
# Exit codes
#   0  every step is ready
#   2  at least one step is missing something -- and, in a dry run, nothing was written either way
#   1  the tool itself failed (bad -Root, no such directory)
#
# Usage
#   pwsh -NoProfile -File internal/tools/w6-freeze-night-dry-run.ps1 -SelfTest
#   pwsh -NoProfile -File internal/tools/w6-freeze-night-dry-run.ps1 -Root <tree>
#   pwsh -NoProfile -File internal/tools/w6-freeze-night-dry-run.ps1 -Root <tree> -ProbeHost <host>
#
param(
    [string]$Root = '',
    [switch]$SelfTest,
    [switch]$Json,
    # Off by default: the dry run stays offline unless asked, so a cold ssh cannot make it look
    # like the commands are wrong.
    [string]$ProbeHost = ''
)

$ErrorActionPreference = 'Stop'

# The build-host line of the plan, in the order the night runs it. `repo` is what must be in the
# tree; `late` is what an earlier step of the same night produces (a dry run cannot demand it).
# `outdir` is the one directory the step writes into; empty when the step writes nowhere new.
function Get-W6Steps {
    @(
        [pscustomobject]@{
            id      = '1-driver-selftest'
            title   = 'W6 driver offline self-test'
            site    = 'workstation'
            command = 'pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -SelfTest'
            source  = 'internal/tools/w6-bucket-count.ps1:77 ([switch]$SelfTest); cc-eval-w6/2026-11-30/SUMMARY.cn.md:44 ("-SelfTest 用六条已知记录校验这套算术")'
            repo    = @('internal/tools/w6-bucket-count.ps1')
            late    = @()
            outdir  = ''
            product = 'stdout: "SELFTEST PASS: 6 records ..." and "SELFTEST PASS: 3 measured records ..."'
            judge   = 'both PASS lines present, exit 0; it proves the bucket arithmetic, not the corpus'
        },
        [pscustomobject]@{
            id      = '2-corpus-20'
            title   = 'W6 on twenty programs (the plan: 先 20 个程序自测)'
            site    = 'workstation drives host'
            command = 'pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote <user@host> -RemoteTree <tree on that host> -RemoteCamel <tree>/out/latest/bin/camel -Limit 20 -Nodes -CodeLines -RecordsOut <out>/w6-records-20.tsv'
            source  = 'internal/tools/w6-bucket-count.ps1:42 (the usage line: "-Limit 20 -Nodes -CodeLines") and :59-65 (the -Remote* and -Limit parameters) and :72 (-RecordsOut); freeze page 三.1 ("先 20 个程序自测，自测通过才全量") is the sentence, the script header carries the command'
            repo    = @('internal/tools/w6-bucket-count.ps1')
            late    = @()
            outdir  = 'out'
            product = 'bucket lines to stdout + w6-records-20.tsv (20 rows)'
            judge   = 'exit 0, "corpus:" and "enumerated:" both printed, and 20 rows in the records file'
        },
        [pscustomobject]@{
            id      = '3-corpus-full'
            title   = 'W6 full corpus (the reading)'
            site    = 'workstation drives host'
            command = 'pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote <user@host> -RemoteTree <tree on that host> -RemoteCamel <tree>/out/latest/bin/camel -RecordsOut <out>/w6-records-<stamp>.tsv'
            source  = 'internal/tools/w6-bucket-count.ps1:59-75; freeze page 三.1 ("自测通过才全量")'
            repo    = @('internal/tools/w6-bucket-count.ps1')
            late    = @()
            outdir  = 'out'
            product = 'the five bucket counts to stdout + w6-records-<stamp>.tsv (one row per program)'
            judge   = 'the five counts sum to the "corpus:" number, which equals the records rows; written down with the tree sha and build-info.json of the same date'
        },
        [pscustomobject]@{
            id      = '4-recount'
            title   = 'W6 buckets recounted from the records (no program run)'
            site    = 'workstation'
            command = 'pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Records <out>/w6-records-<stamp>.tsv'
            source  = 'internal/tools/w6-bucket-count.ps1:72 ([string]$Records, "only recounts; runs nothing")'
            repo    = @('internal/tools/w6-bucket-count.ps1')
            late    = @('<out>/w6-records-<stamp>.tsv')
            outdir  = ''
            product = 'the same five bucket counts to stdout, from the file alone'
            judge   = 'identical to step 3 bucket for bucket; a difference means the file and the run disagree'
        },
        [pscustomobject]@{
            id      = '5-two-sizes'
            title   = 'W6 sizes: graph nodes and lines of generated C++'
            site    = 'workstation drives host'
            command = 'pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote <user@host> -RemoteTree <tree on that host> -RemoteCamel <tree>/out/latest/bin/camel -Nodes -CodeLines -RecordsOut <out>/w6-sizes-<stamp>.tsv'
            source  = 'internal/tools/w6-bucket-count.ps1:12-24 (the -Nodes/-CodeLines header: camel <prog> <pipeline> std::stats std::cpp std::nop) and :67-69; SUMMARY.cn.md:30-31 (the two size totals)'
            repo    = @('internal/tools/w6-bucket-count.ps1')
            late    = @()
            outdir  = 'out'
            product = 'records with two size columns per side + the two totals to stdout'
            judge   = 'on the twenty programs of step 2 the same switches already reproduce the stored table line for line (SUMMARY.cn.md:22-31); this run is a new reading of every program, not a comparison'
        },
        [pscustomobject]@{
            id      = '6-whole-layer'
            title   = 'Whole-layer reading (-Plan test/plans -Tier all -Backends all)'
            site    = 'workstation drives host'
            command = 'pwsh -NoProfile -File internal/tools/camel-remote.ps1 -Path <tree> -Plan test/plans -Tier all -Backends all -Jobs 8 -QueueOnTreeLock -FetchFile summary.json -FromThisRun'
            source  = 'git history 62f5bf4b22dd:internal/reports/2026-12-03-freeze-night-plan.cn.md:43; internal/backlog.md:3596 (the usable shape); git history 62f5bf4b22dd:internal/reports/2026-12-01-daily-all-126f9065f2.cn.md:17 (the same command with -FetchFile) -- the first and last left the tree on 2026-12-05'
            repo    = @('internal/tools/camel-remote.ps1', 'test/plans')
            late    = @()
            outdir  = 'out'
            product = '[SUMMARY] total: N, pass:, fail: + [TREE] + the fetched summary.json'
            judge   = '[SUMMARY] present (a run without it is the -Tier all trap in backlog.md:3596), fail count compared name by name with red-baseline.tsv'
        },
        [pscustomobject]@{
            id      = '7-new-reds'
            title   = 'Which reds are new against the baseline'
            site    = 'workstation'
            command = '$red = @(Get-Content internal/reports/red-baseline.tsv | Where-Object { $_ -notmatch ''^#'' } | ForEach-Object { ($_ -split "`t")[0] }); Select-String -Path <run log> -Pattern ''^\[FAIL\] (\S+)'' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Where-Object { $red -notcontains $_ }'
            source  = 'git history 62f5bf4b22dd:internal/reports/red-baseline.tsv:1-4 (the header: one row per red, plan/test, tier, owner) and 62f5bf4b22dd:internal/reports/2026-12-03-freeze-night-plan.cn.md 三.3 ("与 red-baseline.tsv 逐名比；新增的才是新红") -- both left the tree on 2026-12-05; the page carries the rule, not a command: the one printed here is this tool''s suggestion, not a repo script'
            repo    = @('git history 62f5bf4b22dd:internal/reports/red-baseline.tsv')
            late    = @('<run log> of step 6')
            outdir  = ''
            product = 'the names the run failed that the baseline does not list'
            judge   = 'the list is empty, or every name on it has an owner and a page before the paper is written'
        }
    )
}

function Test-OutDirWritable {
    param([string]$Path)
    # Nothing is written: existence, the read-only attribute and free space are the three things a
    # dry run can see without creating a probe file.
    if (-not (Test-Path -LiteralPath $Path -PathType Container)) { return 'no such directory' }
    $item = Get-Item -LiteralPath $Path
    if ($item.Attributes -band [IO.FileAttributes]::ReadOnly) { return 'directory is read-only' }
    $drive = Get-PSDrive -Name ([IO.Path]::GetPathRoot($item.FullName).TrimEnd('\').TrimEnd(':'))
    if ($null -ne $drive -and $null -ne $drive.Free -and $drive.Free -le 0) { return 'drive has no free space' }
    return ''
}

# Walk the list. Returns one object per step: { id, ok, why (list of what is wrong), site }.
# `-CheckCommands` is false only under -SelfTest, so the self-test never depends on this machine.
function Invoke-W6DryRun {
    param(
        [Parameter(Mandatory = $true)][string]$Tree,
        [bool]$CheckCommands = $true,
        [string]$Host_ = ''
    )
    $steps = Get-W6Steps
    $out = @()
    foreach ($step in $steps) {
        $why = @()
        if ($CheckCommands) {
            $word = ($step.command -split '\s+')[0]
            # A snippet pasted into an open session (`$red = ...`) runs in pwsh too.
            if ($word.StartsWith('$')) { $word = 'pwsh' }
            if ($null -eq (Get-Command $word -ErrorAction SilentlyContinue)) {
                $why += "command not on this machine: $word"
            }
        }
        foreach ($f in $step.repo) {
            if (-not (Test-Path -LiteralPath (Join-Path $Tree $f))) { $why += "missing in the tree: $f" }
        }
        if ($step.outdir -ne '') {
            $bad = Test-OutDirWritable -Path (Join-Path $Tree $step.outdir)
            if ($bad -ne '') { $why += "output directory $($step.outdir): $bad" }
        }
        $out += [pscustomobject]@{
            id      = $step.id
            title   = $step.title
            site    = $step.site
            command = $step.command
            late    = $step.late
            ok      = ($why.Count -eq 0)
            why     = $why
        }
    }
    if ($Host_ -ne '') {
        $null = & ssh -o BatchMode=yes -o ConnectTimeout=8 $Host_ 'true' 2>&1
        $reachable = ($LASTEXITCODE -eq 0)
        foreach ($row in $out) { $row | Add-Member -NotePropertyName host -NotePropertyValue $(if ($reachable) { 'reachable' } else { 'NOT reachable' }) }
    }
    return $out
}

function Show-W6DryRun {
    param($Rows, [string]$Tree)
    $missing = @($Rows | Where-Object { -not $_.ok })
    Write-Host ("w6-freeze-night: {0} step(s), root {1}" -f $Rows.Count, $Tree)
    foreach ($row in $Rows) {
        $mark = if ($row.ok) { 'ready ' } else { 'MISS  ' }
        Write-Host ("  [{0}] {1,-18} {2}" -f $mark, $row.id, $row.title)
        Write-Host ("           on: {0}" -f $row.site)
        if ($null -ne $row.PSObject.Properties['host']) { Write-Host ("           host: {0}" -f $row.host) }
        foreach ($bad in $row.why) { Write-Host ("           reason: {0}" -f $bad) }
        if ($row.late.Count -gt 0) { Write-Host ("           produced earlier that night: {0}" -f (($row.late) -join ', ')) }
    }
    if ($missing.Count -eq 0) {
        Write-Host ("w6-freeze-night: {0} ready, 0 missing -- nothing was run and nothing was written" -f $Rows.Count)
    } else {
        Write-Host ("w6-freeze-night: {0} ready, {1} missing -- nothing was run and nothing was written" -f ($Rows.Count - $missing.Count), $missing.Count)
    }
    return $missing.Count
}

# The self-test: build a tree where every step is ready, walk it, then take one input away and
# walk it again. It must say 0 ready-and-missing the first time and name exactly that step the
# second, and neither walk may leave a file behind.
function Invoke-W6SelfTest {
    $failures = @()
    $tempRoot = Join-Path ([IO.Path]::GetTempPath()) ("w6-dryrun-selftest-{0}" -f $PID)
    if (Test-Path -LiteralPath $tempRoot) { Remove-Item -LiteralPath $tempRoot -Recurse -Force }
    try {
        $steps = Get-W6Steps
        $files = @()
        foreach ($step in $steps) {
            foreach ($f in $step.repo) { if ($files -notcontains $f) { $files += $f } }
            if ($step.outdir -ne '' -and $files -notcontains ($step.outdir + '/')) { $files += ($step.outdir + '/') }
        }
        foreach ($f in $files) {
            $path = Join-Path $tempRoot $f
            if ($f.EndsWith('/')) {
                $null = New-Item -ItemType Directory -Path $path -Force
            } else {
                $parent = Split-Path -Parent $path
                if (-not (Test-Path -LiteralPath $parent)) { $null = New-Item -ItemType Directory -Path $parent -Force }
                Set-Content -LiteralPath $path -Value 'placeholder' -NoNewline
            }
        }

        # 1. every step ready
        $before = @(Get-ChildItem -LiteralPath $tempRoot -Recurse -File -Force | ForEach-Object { $_.FullName })
        $rows = Invoke-W6DryRun -Tree $tempRoot -CheckCommands $false
        $after = @(Get-ChildItem -LiteralPath $tempRoot -Recurse -File -Force | ForEach-Object { $_.FullName })
        $missing = @($rows | Where-Object { -not $_.ok })
        if ($missing.Count -ne 0) { $failures += ("a complete tree still reports {0} missing: {1}" -f $missing.Count, (($missing | ForEach-Object { $_.id }) -join ', ')) }
        if ($before.Count -ne $after.Count) { $failures += ("the first walk wrote files: {0} before, {1} after" -f $before.Count, $after.Count) }
        if ($rows.Count -ne $steps.Count) { $failures += ("walked {0} step(s), the list has {1}" -f $rows.Count, $steps.Count) }
        Write-Host ("SELFTEST: complete tree -> {0} of {1} ready, exit 0, written 0" -f ($rows.Count - $missing.Count), $rows.Count)

        # 2. one input gone: exit 2, and it is that step that is named
        $victim = 'internal/tools/w6-bucket-count.ps1'
        Remove-Item -LiteralPath (Join-Path $tempRoot $victim) -Force
        $before2 = @(Get-ChildItem -LiteralPath $tempRoot -Recurse -File -Force | ForEach-Object { $_.FullName })
        $rows2 = Invoke-W6DryRun -Tree $tempRoot -CheckCommands $false
        $after2 = @(Get-ChildItem -LiteralPath $tempRoot -Recurse -File -Force | ForEach-Object { $_.FullName })
        $missing2 = @($rows2 | Where-Object { -not $_.ok })
        $named = @($missing2 | Where-Object { ($_.why -join ' ') -match [regex]::Escape($victim) })
        if ($named.Count -lt 1) { $failures += "a missing $victim named no step" }
        if ($missing2.Count -eq 0) { $failures += 'a missing input still reported every step ready' }
        if ($before2.Count -ne $after2.Count) { $failures += ("the second walk wrote files: {0} before, {1} after" -f $before2.Count, $after2.Count) }
        $stepsWithout = @($rows2 | Where-Object { $_.ok }).Count
        Write-Host ("SELFTEST: one input gone -> {0} step(s) missing (exit 2), exit 2, written 0" -f $missing2.Count)
        if ($stepsWithout -ne 0) {
            # steps that do not read that file stay ready -- that is the point of naming them
            Write-Host ("SELFTEST: the {0} step(s) that do not read it stay ready" -f $stepsWithout)
        }

        # 3. the judgement itself: exit 2 when anything is missing, exit 0 only when nothing is
        $code1 = if ($missing.Count -eq 0) { 0 } else { 2 }
        $code2 = if ($missing2.Count -eq 0) { 0 } else { 2 }
        if ($code1 -ne 0) { $failures += 'the complete-tree walk does not exit 0' }
        if ($code2 -ne 2) { $failures += 'the walk with a missing input does not exit 2' }
        Write-Host ("SELFTEST: exit codes 0 / 2 as declared ({0} / {1})" -f $code1, $code2)
    }
    finally {
        if (Test-Path -LiteralPath $tempRoot) { Remove-Item -LiteralPath $tempRoot -Recurse -Force }
    }

    if ($failures.Count -eq 0) {
        Write-Host 'SELFTEST PASS: the list is walked, a missing input is named and exits 2, and no walk writes a file'
        return 0
    }
    foreach ($f in $failures) { Write-Host ("SELFTEST FAIL: {0}" -f $f) }
    return 1
}

if ($SelfTest) {
    exit (Invoke-W6SelfTest)
}

if ($Root -eq '') {
    $Root = (git -C $PSScriptRoot rev-parse --show-toplevel 2>$null)
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($Root)) {
        Write-Host 'w6-freeze-night: not inside a git tree; pass -Root'
        exit 1
    }
}
if (-not (Test-Path -LiteralPath $Root -PathType Container)) {
    Write-Host ("w6-freeze-night: no such tree: {0}" -f $Root)
    exit 1
}

$rows = Invoke-W6DryRun -Tree $Root -Host_ $ProbeHost
if ($Json) {
    ConvertTo-Json -InputObject $rows -Depth 4
} else {
    $null = Show-W6DryRun -Rows $rows -Tree $Root
}
$missingCount = @($rows | Where-Object { -not $_.ok }).Count
if ($missingCount -gt 0) { exit 2 }
exit 0