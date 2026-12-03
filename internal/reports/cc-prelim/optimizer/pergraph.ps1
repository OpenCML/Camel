$dir = 'D:\Temp\cc-eval\optimizer'
$enc = New-Object System.Text.UTF8Encoding($false)

# Per-function counts from the GIR DOT: a cluster per function, nested when a callee's graph is
# copied inside its caller (what inlining does). A node belongs to the innermost open cluster.
function Count-Graphs($path) {
    $lines = Get-Content $path
    $stack = @()
    $counts = [ordered]@{}
    foreach ($l in $lines) {
        if ($l -match 'subgraph\s+cluster_\w+\s*\{') {
            $stack += $null
            continue
        }
        if ($l -match '^\s*label="([^"]+)";') {
            if ($stack.Count -gt 0 -and $null -eq $stack[$stack.Count - 1]) { $stack[$stack.Count - 1] = $matches[1] }
            continue
        }
        if ($l -match '^\s*\}') { if ($stack.Count -gt 0) { $stack = $stack[0..($stack.Count - 2)] }; continue }
        $inner = $null
        for ($i = $stack.Count - 1; $i -ge 0; $i--) { if ($stack[$i]) { $inner = $stack[$i]; break } }
        if (-not $inner) { $inner = '(root)' }
        if (-not $counts.Contains($inner)) { $counts[$inner] = [pscustomobject]@{ graph = $inner; nodes = 0; edges = 0 } }
        if ($l -match '^\s*[A-Za-z]\w*\d*\s*\[label=') { $counts[$inner].nodes++ }
        elseif ($l -match '->') { $counts[$inner].edges++ }
    }
    return $counts.Values
}

$before = Count-Graphs (Join-Path $dir 'n3_before.dot')
$after = Count-Graphs (Join-Path $dir 'n3_after_inline.dot')
$rows = @()
foreach ($b in $before) {
    $a = $after | Where-Object graph -eq $b.graph
    $nodes = if ($a) { $a.nodes - $b.nodes } else { -$b.nodes }
    $edges = if ($a) { $a.edges - $b.edges } else { -$b.edges }
    $rows += [pscustomobject]@{ graph = $b.graph; nodes_before = $b.nodes; nodes_after = $(if ($a) { $a.nodes } else { 0 }); d_nodes = $nodes; edges_before = $b.edges; edges_after = $(if ($a) { $a.edges } else { 0 }); d_edges = $edges }
}
$json = @{ per_graph = $rows; question = 'g and h are the two callers of f; their clusters carry f inlined' } | ConvertTo-Json -Depth 5
[IO.File]::WriteAllText((Join-Path $dir 'n3_per_graph_delta.json'), $json, $enc)
$rows | ForEach-Object { '  ' + $_.graph.PadRight(8) + ' nodes ' + $_.nodes_before + ' -> ' + $_.nodes_after + ' (d=' + $_.d_nodes + ')   edges ' + $_.edges_before + ' -> ' + $_.edges_after + ' (d=' + $_.d_edges + ')' }