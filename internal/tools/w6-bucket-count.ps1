# The bucket counts: the corpus run twice, once through the Lang optimization passes and once through
# the C++ ones, and each program sorted into a bucket by its exit codes and output bytes -- plus, when
# asked, two sizes (the graph's node count and the lines of C++ `std::cpp` generates).
#
# The corpus is every `.cml` program under `test/cases`, `benchmarks` and `examples`: 4433 programs in
# the tree this was written against. The count is always what the run enumerated, never a number
# carried over. Each program is sorted: both sides reach the end and print the same bytes, both reach
# the end and print different bytes, both are refused by the front end with the same diagnostic, one
# side times out, or one side stops some other way. That split is a function of exit codes and output
# bytes only -- no time is read, printed or compared (a build host's clock is not a reading).
#
# Each program is run twice, once with the Lang side's pipeline and once with the C++ side's:
#
#   camel <prog> opt::fold opt::cse opt::dce opt::inline std::nvm
#   camel <prog> std::cxx::fold std::cxx::cse std::cxx::dce std::cxx::inline std::nvm
#
# `-Nodes` and `-CodeLines` add the two sizes beside the buckets: the graph's node count and the line
# count of the C++ `std::cpp` generates, one pair for each side. One more run per side produces both,
# so either switch measures both:
#
#   camel <prog> <that side's pipeline> std::stats std::cpp std::nop
#
# `std::stats` prints one `GRAPH_STATS {json}` line, whose `nodes` is the count; the lines after it are
# `std::cpp`'s, counted with `wc -l`. `std::nop` is not decoration: without a pass after `std::cpp`
# the graph is still there when the command line ends, so the fallback pass runs the program and its
# own printed output lands inside the source you are counting -- two lines of output in a 349-line
# file read as 351. With `std::nop` the count is the C++ source and nothing else, which is the
# definition the two sizes were first read with: it reproduces the stored per-program table line for
# line.
#
# `std::cpp` refuses some graphs it cannot translate (a value of a type it has no C++ shape for), so
# the two sizes do not fail together: the node count is read from the stats line printed before the
# refusal, and a refused translation counts zero lines -- a program with nodes and no source is a
# real reading, not a program that was not measured.
#
# `-Camel` names the binary (default `out/latest/bin/camel` under `-Root`). `-Remote` runs the pairs
# over one ssh call on a host that has the tree at `-RemoteTree` and a `camel` at `-RemoteCamel`, for
# the case the corpus is too big to run where pwsh lives; the classification happens here either way,
# from the records the run prints.
#
#   pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -SelfTest
#   pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Limit 20 -Nodes -CodeLines
#   pwsh -NoProfile -File internal/tools/w6-bucket-count.ps1 -Remote <user@host> `
#       -RemoteTree <tree on that host> -RemoteCamel <tree>/out/latest/bin/camel -Nodes -CodeLines
#
# A record is `path<TAB>rc1<TAB>rc2<TAB>same-bytes<TAB>same-diagnostic`, and, when the two sizes were
# measured, four more fields: `lang-nodes<TAB>cxx-nodes<TAB>lang-code-lines<TAB>cxx-code-lines`. A
# record whose side could not be compiled has its node count empty and its line count 0 -- the run
# produced nothing to count -- and `-Records` reads records of either width, reporting the sizes only
# when the records carry them.
#
# Exit codes: 0 the buckets were counted; 2 the corpus or the binary could not be read.

[CmdletBinding()]
param(
    [string]$Root = '',
    [string]$Camel = '',
    # `user@host`; when set, the corpus is run there over one ssh call instead of here.
    [string]$Remote = '',
    [string]$RemoteTree = '',
    [string]$RemoteCamel = '',
    # Empty reads the corpus directories from `test/tools/corpora.txt`; a list here would be a
    # second copy that drifts from the tree and reads a moved directory as an empty one.
    [string[]]$Corpus = @(),
    [int]$TimeoutSeconds = 20,
    # 0 reads the whole corpus; a number keeps the first n programs (a smoke run).
    [int]$Limit = 0,
    # Add the graph's node count for each side to the records (and to the summary).
    [switch]$Nodes,
    # Add the line count of each side's `std::cpp` output to the records (and to the summary).
    [switch]$CodeLines,
    # Classify records printed earlier instead of running anything
    # (`path<TAB>rc1<TAB>rc2<TAB>same-bytes<TAB>same-diagnostic`, optionally four more fields).
    [string]$Records = '',
    # Write the records this run took, so a count can be re-counted (and the non-identical ones
    # named) without running the corpus again.
    [string]$RecordsOut = '',
    # The classifier on records whose answer is known: the same arithmetic the buckets are.
    [switch]$SelfTest
)

$ErrorActionPreference = 'Stop'

$measure = ($Nodes -or $CodeLines)

# One record: the two exit codes, whether the two outputs are byte-identical, and whether the two
# diagnostics are the same text. The buckets are read from those three facts and nothing else.
function Get-Bucket([string]$Record) {
    $parts = $Record -split "`t"
    if ($parts.Count -lt 5) { return 'malformed' }
    $rc1 = [int]$parts[1]
    $rc2 = [int]$parts[2]
    $same = $parts[3] -eq '1'
    $diag = $parts[4] -eq '1'
    if ($rc1 -eq 124 -or $rc2 -eq 124) { return 'timeout' }
    if ($rc1 -eq 0 -and $rc2 -eq 0) { return $(if ($same) { 'identical' } else { 'different' }) }
    if ($rc1 -ne 0 -and $rc2 -ne 0 -and $diag) { return 'refused-same-diagnostic' }
    return 'other'
}

function Get-Counts([string[]]$RecordsIn) {
    $counts = [ordered]@{
        identical                 = 0
        different                 = 0
        'refused-same-diagnostic' = 0
        timeout                   = 0
        other                     = 0
        malformed                 = 0
    }
    foreach ($record in $RecordsIn) {
        $bucket = Get-Bucket $record
        $counts[$bucket] = $counts[$bucket] + 1
    }
    $total = ($counts.Values | Measure-Object -Sum).Sum
    return [pscustomobject]@{ Counts = $counts; Total = $total }
}

# The two sizes, summed over the records that carry them. A record of five fields has none, and an
# empty node field is a side that did not compile: it is not a zero and is not summed.
function Get-Measures([string[]]$RecordsIn) {
    $sum = @{ langNodes = 0; cxxNodes = 0; langLines = 0; cxxLines = 0 }
    $withNodes = 0
    $withLines = 0
    foreach ($record in $RecordsIn) {
        $parts = $record -split "`t"
        if ($parts.Count -lt 9) { continue }
        if ($parts[5] -ne '') { $sum.langNodes += [int]$parts[5]; $withNodes++ }
        if ($parts[6] -ne '') { $sum.cxxNodes += [int]$parts[6] }
        if ($parts[7] -ne '') { $sum.langLines += [int]$parts[7]; $withLines++ }
        if ($parts[8] -ne '') { $sum.cxxLines += [int]$parts[8] }
    }
    return [pscustomobject]@{ Sum = $sum; WithNodes = $withNodes; WithLines = $withLines }
}

function Write-Counts($result) {
    $rows = $result.Counts
    $shown = @(
        @{ Key = 'identical'; Text = 'both sides print the same bytes' }
        @{ Key = 'different'; Text = 'both sides finish and print different bytes' }
        @{ Key = 'refused-same-diagnostic'; Text = 'both sides refused by the front end, same diagnostic' }
        @{ Key = 'timeout'; Text = 'one side reached the timeout' }
        @{ Key = 'other'; Text = 'one side stopped some other way' }
        @{ Key = 'malformed'; Text = 'a record that was not of the shape above' })
    Write-Host ''
    Write-Host ('{0,-28} {1,6}' -f 'bucket', 'count')
    Write-Host ('{0,-28} {1,6}' -f ('-' * 28), ('-' * 6))
    foreach ($row in $shown) {
        if ($rows[$row.Key] -gt 0) { Write-Host ('{0,-28} {1,6}   {2}' -f $row.Key, $rows[$row.Key], $row.Text) }
    }
    Write-Host ('{0,-28} {1,6}' -f 'total', $result.Total)
    Write-Host ''
    Write-Host 'no time was read, printed or compared: the buckets are exit codes and output bytes only.'
}

function Write-Measures($result) {
    if ($result.WithNodes -eq 0 -and $result.WithLines -eq 0) { return }
    $sum = $result.Sum
    Write-Host ''
    Write-Host ('{0,-18} {1,10} {2,10}   {3}' -f 'size', 'Lang', 'C++', 'over')
    Write-Host ('{0,-18} {1,10} {2,10}' -f ('-' * 18), ('-' * 10), ('-' * 10))
    if ($result.WithNodes -gt 0) {
        Write-Host ('{0,-18} {1,10} {2,10}   {3} program(s) that compiled' -f 'graph nodes', ('{0:N0}' -f $sum.langNodes), ('{0:N0}' -f $sum.cxxNodes), $result.WithNodes)
    }
    if ($result.WithLines -gt 0) {
        Write-Host ('{0,-18} {1,10} {2,10}   {3} program(s) that compiled' -f 'code lines', ('{0:N0}' -f $sum.langLines), ('{0:N0}' -f $sum.cxxLines), $result.WithLines)
    }
    Write-Host ''
    Write-Host 'code lines are the lines of `std::cpp` output (`wc -l`), the program not run (a `std::nop` closes the pipeline).'
}

# The one extra run each side needs for the two sizes: `std::stats` prints the node count and
# `std::cpp` the source, and `std::nop` keeps the fallback pass from running the program into the
# source we are counting. A translation `std::cpp` refuses still leaves the stats line behind, so the
# node count survives it; the lines are zero then, because no source was written.
function Read-Measures([string]$Path, [int]$Rc) {
    $text = [IO.File]::ReadAllText($Path)
    $m = [regex]::Match($text, '"nodes"\s*:\s*(\d+)')
    if (-not $m.Success) { return [pscustomobject]@{ Nodes = ''; Lines = 0 } }
    if ($Rc -ne 0) { return [pscustomobject]@{ Nodes = $m.Groups[1].Value; Lines = 0 } }
    # `std::stats` prints exactly one line; the newlines after it are `std::cpp`'s lines, and a
    # trailing newline is one line, exactly as `wc -l` counts it.
    $lines = ([regex]::Matches($text, "`n")).Count - 1
    return [pscustomobject]@{ Nodes = $m.Groups[1].Value; Lines = $lines }
}

if ($SelfTest) {
    # Six records whose answer is in the definition: one per bucket, plus a pair that is refused for
    # two different reasons (which is `other`, not a shared diagnostic).
    $selfRecords = @(
        "a.cml`t0`t0`t1`t1"
        "b.cml`t0`t0`t0`t1"
        "c.cml`t1`t1`t0`t1"
        "d.cml`t124`t1`t0`t0"
        "e.cml`t0`t1`t0`t0"
        "f.cml`t1`t1`t0`t0"
    )
    $result = Get-Counts $selfRecords
    $expected = [ordered]@{ identical = 1; different = 1; 'refused-same-diagnostic' = 1; timeout = 1; other = 2; malformed = 0 }
    $bad = @()
    foreach ($key in $expected.Keys) { if ($result.Counts[$key] -ne $expected[$key]) { $bad += "$key=$($result.Counts[$key]) (want $($expected[$key]))" } }
    if ($result.Total -ne 6) { $bad += "total=$($result.Total) (want 6)" }
    # The four size fields: two programs that compiled, and one that did not (empty node count, and
    # zero lines, which is not the same thing as a program of no nodes).
    $selfMeasured = @(
        "g.cml`t0`t0`t1`t1`t187`t234`t349`t325"
        "h.cml`t0`t0`t1`t1`t8`t6`t76`t54"
        "i.cml`t1`t1`t0`t1`t`t`t0`t0"
    )
    $m = Get-Measures $selfMeasured
    if ($m.WithNodes -ne 2) { $bad += "measured=$($m.WithNodes) (want 2)" }
    if ($m.Sum.langNodes -ne 195) { $bad += "langNodes=$($m.Sum.langNodes) (want 195)" }
    if ($m.Sum.cxxNodes -ne 240) { $bad += "cxxNodes=$($m.Sum.cxxNodes) (want 240)" }
    if ($m.Sum.langLines -ne 425) { $bad += "langLines=$($m.Sum.langLines) (want 425)" }
    if ($m.Sum.cxxLines -ne 379) { $bad += "cxxLines=$($m.Sum.cxxLines) (want 379)" }
    if ($bad.Count -gt 0) {
        Write-Host ('SELFTEST FAIL: ' + ($bad -join ', '))
        exit 1
    }
    Write-Host 'SELFTEST PASS: 6 records -- 1 identical, 1 different, 1 refused the same way, 1 timeout, 2 other'
    Write-Host 'SELFTEST PASS: 3 measured records -- nodes 195 / 240, code lines 425 / 379, 2 of 3 compiled'
    exit 0
}

if ([string]::IsNullOrWhiteSpace($Root)) {
    $Root = (git rev-parse --show-toplevel 2>$null)
    if ($LASTEXITCODE -ne 0 -or [string]::IsNullOrWhiteSpace($Root)) {
        Write-Host 'w6-bucket-count: not inside a git tree; pass -Root'
        exit 2
    }
}
$Root = (Resolve-Path -LiteralPath $Root).Path

# The corpus directories are read from their one list (`test/tools/corpora.txt`, one path per line,
# `#` comments): a copy of the list here drifted from the tree, named a directory that had already
# moved, found nothing under it, and counted that nothing. A directory in the list that is not there
# stops the run and is named; an empty corpus is never an answer.
$corporaFile = Join-Path $Root 'test/tools/corpora.txt'
if ($Corpus.Count -eq 0) {
    if (-not (Test-Path -LiteralPath $corporaFile -PathType Leaf)) {
        Write-Host "w6-bucket-count: no corpus list at $corporaFile"
        exit 2
    }
    $Corpus = @(
        Get-Content -LiteralPath $corporaFile |
            ForEach-Object { $_.Trim() } |
            Where-Object { $_ -and -not $_.StartsWith('#') }
    )
    if ($Corpus.Count -eq 0) {
        Write-Host "w6-bucket-count: $corporaFile names no directory"
        exit 2
    }
}
$missingCorpus = @($Corpus | Where-Object { -not (Test-Path -LiteralPath (Join-Path $Root $_) -PathType Container) })
if ($missingCorpus.Count -gt 0) {
    foreach ($dir in $missingCorpus) { Write-Host "w6-bucket-count: corpus directory '$dir' is not there" }
    exit 2
}

$taken = @()
# How many programs the corpus enumeration found, when the run could say: a record per program is
# what the buckets are about, so a run that took fewer records than there are programs has not
# counted the corpus and must not be quoted as if it had.
$corpusCount = 0
if (-not [string]::IsNullOrWhiteSpace($Records)) {
    if (-not (Test-Path -LiteralPath $Records)) { Write-Host "w6-bucket-count: no such records file: $Records"; exit 2 }
    $taken = Get-Content -LiteralPath $Records
} elseif (-not [string]::IsNullOrWhiteSpace($Remote)) {
    if ([string]::IsNullOrWhiteSpace($RemoteTree) -or [string]::IsNullOrWhiteSpace($RemoteCamel)) {
        Write-Host 'w6-bucket-count: -Remote needs -RemoteTree and -RemoteCamel'
        exit 2
    }
    $limitArg = if ($Limit -gt 0) { '| head -n ' + $Limit } else { '' }
    $measureArg = if ($measure) { '1' } else { '0' }
    $bashLines = @(
        'set -u'
        'cd @@TREE@@'
        'list=$(mktemp)'
        'find @@CORPUS@@ -name ''*.cml'' -type f 2>/dev/null @@LIMIT@@ > "$list"'
        'printf ''CORPUSCOUNT\t%s\n'' "$(wc -l < "$list")"'
        'while IFS= read -r f; do'
        '  o1=$(mktemp); o2=$(mktemp); e1=$(mktemp); e2=$(mktemp)'
        '  timeout @@TIMEOUT@@ @@CAMEL@@ "$f" opt::fold opt::cse opt::dce opt::inline std::nvm >"$o1" 2>"$e1" </dev/null; r1=$?'
        '  timeout @@TIMEOUT@@ @@CAMEL@@ "$f" std::cxx::fold std::cxx::cse std::cxx::dce std::cxx::inline std::nvm >"$o2" 2>"$e2" </dev/null; r2=$?'
        '  if cmp -s "$o1" "$o2"; then same=1; else same=0; fi'
        '  if cmp -s "$e1" "$e2"; then diag=1; else diag=0; fi'
        '  if [ @@MEASURE@@ -eq 1 ]; then'
        '    m1=$(mktemp); m2=$(mktemp)'
        '    timeout @@TIMEOUT@@ @@CAMEL@@ "$f" opt::fold opt::cse opt::dce opt::inline std::stats std::cpp std::nop >"$m1" 2>/dev/null </dev/null; q1=$?'
        '    timeout @@TIMEOUT@@ @@CAMEL@@ "$f" std::cxx::fold std::cxx::cse std::cxx::dce std::cxx::inline std::stats std::cpp std::nop >"$m2" 2>/dev/null </dev/null; q2=$?'
        '    mn1=""; mn2=""; ml1=0; ml2=0'
        '    s1=$(grep -o ''"nodes":[0-9]*'' "$m1" | head -n 1)'
        '    if [ -n "$s1" ]; then'
        '      mn1=${s1#*:}'
        '      if [ "$q1" -eq 0 ]; then ml1=$(( $(wc -l < "$m1") - 1 )); fi'
        '    fi'
        '    s2=$(grep -o ''"nodes":[0-9]*'' "$m2" | head -n 1)'
        '    if [ -n "$s2" ]; then'
        '      mn2=${s2#*:}'
        '      if [ "$q2" -eq 0 ]; then ml2=$(( $(wc -l < "$m2") - 1 )); fi'
        '    fi'
        '    printf ''%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\t%s\n'' "$f" "$r1" "$r2" "$same" "$diag" "$mn1" "$mn2" "$ml1" "$ml2"'
        '    rm -f "$m1" "$m2"'
        '  else'
        '    printf ''%s\t%s\t%s\t%s\t%s\n'' "$f" "$r1" "$r2" "$same" "$diag"'
        '  fi'
        '  rm -f "$o1" "$o2" "$e1" "$e2"'
        'done < "$list"'
        'rm -f "$list"'
    )
    $bash = ($bashLines -join "`n")
    $bash = $bash.Replace('@@TREE@@', "'" + $RemoteTree + "'").
        Replace('@@CAMEL@@', "'" + $RemoteCamel + "'").
        Replace('@@TIMEOUT@@', $TimeoutSeconds.ToString()).
        Replace('@@CORPUS@@', ($Corpus -join ' ')).
        Replace('@@LIMIT@@', $limitArg).
        Replace('@@MEASURE@@', $measureArg)
    # The script crosses as one base64 command line: a shell reading it on stdin would see the
    # carriage returns a PowerShell pipe adds and report a syntax error on a line that is empty.
    $encoded = [Convert]::ToBase64String([System.Text.Encoding]::UTF8.GetBytes($bash))
    $remoteLines = @(& ssh $Remote ("echo " + $encoded + " | base64 -d | bash"))
    if ($LASTEXITCODE -ne 0) { Write-Host 'w6-bucket-count: the remote run failed'; exit 2 }
    foreach ($line in $remoteLines) {
        if ($line -match '^CORPUSCOUNT\t(\d+)$') { $corpusCount = [int]$Matches[1]; continue }
        if ($line -match "`t") { $taken += $line }
    }
} else {
    if ([string]::IsNullOrWhiteSpace($Camel)) { $Camel = Join-Path $Root 'out/latest/bin/camel' }
    if (-not (Test-Path -LiteralPath $Camel)) { Write-Host "w6-bucket-count: no camel at $Camel"; exit 2 }
    $files = @()
    foreach ($dir in $Corpus) {
        # Every directory here was checked against the tree above; a walk that came back empty
        # because the directory had moved is the defect this run is arranged not to have.
        $full = Join-Path $Root $dir
        $files += @(Get-ChildItem -LiteralPath $full -Filter '*.cml' -Recurse -File -ErrorAction SilentlyContinue | ForEach-Object { $_.FullName })
    }
    if ($Limit -gt 0) { $files = @($files | Select-Object -First $Limit) }
    if ($files.Count -eq 0) { Write-Host 'w6-bucket-count: no .cml under the corpus directories'; exit 2 }
    $corpusCount = $files.Count
    $scratch = Join-Path ([System.IO.Path]::GetTempPath()) ('w6-bucket-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $scratch -Force | Out-Null
    # The programs run with an empty stdin: one that reads it would otherwise take whatever the
    # corpus loop was reading, or wait on a console that is not there.
    $emptyIn = Join-Path $scratch 'stdin'
    [IO.File]::WriteAllText($emptyIn, '')
    try {
        foreach ($file in $files) {
            $rel = $file.Substring($Root.Length).TrimStart('\', '/')
            $o1 = Join-Path $scratch 'o1'; $o2 = Join-Path $scratch 'o2'
            $e1 = Join-Path $scratch 'e1'; $e2 = Join-Path $scratch 'e2'
            $p1 = Start-Process -FilePath $Camel -ArgumentList @($file, 'opt::fold', 'opt::cse', 'opt::dce', 'opt::inline', 'std::nvm') -RedirectStandardInput $emptyIn -RedirectStandardOutput $o1 -RedirectStandardError $e1 -WindowStyle Hidden -PassThru -Wait
            $p2 = Start-Process -FilePath $Camel -ArgumentList @($file, 'std::cxx::fold', 'std::cxx::cse', 'std::cxx::dce', 'std::cxx::inline', 'std::nvm') -RedirectStandardInput $emptyIn -RedirectStandardOutput $o2 -RedirectStandardError $e2 -WindowStyle Hidden -PassThru -Wait
            $same = if ((Get-FileHash $o1).Hash -eq (Get-FileHash $o2).Hash) { 1 } else { 0 }
            $diag = if ((Get-FileHash $e1).Hash -eq (Get-FileHash $e2).Hash) { 1 } else { 0 }
            if ($measure) {
                $m1 = Join-Path $scratch 'm1'; $m2 = Join-Path $scratch 'm2'
                $q1 = Start-Process -FilePath $Camel -ArgumentList @($file, 'opt::fold', 'opt::cse', 'opt::dce', 'opt::inline', 'std::stats', 'std::cpp', 'std::nop') -RedirectStandardInput $emptyIn -RedirectStandardOutput $m1 -RedirectStandardError $e1 -WindowStyle Hidden -PassThru -Wait
                $q2 = Start-Process -FilePath $Camel -ArgumentList @($file, 'std::cxx::fold', 'std::cxx::cse', 'std::cxx::dce', 'std::cxx::inline', 'std::stats', 'std::cpp', 'std::nop') -RedirectStandardInput $emptyIn -RedirectStandardOutput $m2 -RedirectStandardError $e2 -WindowStyle Hidden -PassThru -Wait
                $mn1 = ''; $mn2 = ''; $ml1 = 0; $ml2 = 0
                $r = Read-Measures $m1 $q1.ExitCode; $mn1 = $r.Nodes; $ml1 = $r.Lines
                $r = Read-Measures $m2 $q2.ExitCode; $mn2 = $r.Nodes; $ml2 = $r.Lines
                $taken += ("{0}`t{1}`t{2}`t{3}`t{4}`t{5}`t{6}`t{7}`t{8}" -f $rel, $p1.ExitCode, $p2.ExitCode, $same, $diag, $mn1, $mn2, $ml1, $ml2)
            } else {
                $taken += ("{0}`t{1}`t{2}`t{3}`t{4}" -f $rel, $p1.ExitCode, $p2.ExitCode, $same, $diag)
            }
        }
    } finally {
        Remove-Item -LiteralPath $scratch -Recurse -Force -ErrorAction SilentlyContinue
    }
}

if (-not [string]::IsNullOrWhiteSpace($RecordsOut)) {
    [IO.File]::WriteAllLines($RecordsOut, @($taken), (New-Object System.Text.UTF8Encoding($false)))
}
$result = Get-Counts $taken
Write-Host ("corpus:          {0} program(s)" -f $result.Total)
if ($corpusCount -gt 0 -and $result.Total -ne $corpusCount) {
    Write-Host ("enumerated:      {0} program(s)  -- {1} more than the run took a record for" -f $corpusCount, ($corpusCount - $result.Total))
    Write-Host 'w6-bucket-count: the count is not the corpus''s; the buckets above are of the records only'
    exit 2
}
Write-Counts $result
Write-Measures (Get-Measures $taken)
exit 0