# Focused manifest checks; creates synthetic sources and never launches Flycast.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../../tools/flycast/aot-sources.ps1')
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$testRoot = Join-Path $projectRoot ('private\recomp\layout-manifest-test-' + [Guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $testRoot | Out-Null
try {
    $main = Join-Path $testRoot 'live.cpp'
    $shard = Join-Path $testRoot 'live-unit-000.cpp'
    $manifest = Join-Path $testRoot 'live.json'
    Set-Content -LiteralPath $main -Value 'main'
    Set-Content -LiteralPath $shard -Value 'unit'
    $mainHash = (Get-FileHash -LiteralPath $main -Algorithm SHA256).Hash.ToLower()
    $shardHash = (Get-FileHash -LiteralPath $shard -Algorithm SHA256).Hash.ToLower()
    $record = @{ generated_sha256 = $mainHash; translation_units = @('live.cpp', 'live-unit-000.cpp')
        generated_files = @{ 'live.cpp' = $mainHash; 'live-unit-000.cpp' = $shardHash } }
    $record | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifest
    $sources = @(Get-AotSources $main)
    if ($sources.Count -ne 2) { throw 'Valid source list not loaded' }
    $build = @{ aot_sources = $sources; aot_manifest = $manifest
        aot_manifest_sha256 = (Get-FileHash -LiteralPath $manifest -Algorithm SHA256).Hash.ToLower() }
    Test-AotBuildSources $build
    function Assert-Rejected([scriptblock]$Action, [string]$Expected) {
        $caught = $null
        try { & $Action | Out-Null } catch { $caught = $_.Exception.Message }
        if (-not $caught -or $caught -notlike "*$Expected*") { throw "Expected rejection '$Expected', got '$caught'" }
    }
    Set-Content -LiteralPath $shard -Value 'modified unit'
    Assert-Rejected { Get-AotSources $main } 'differs from generation manifest'
    Assert-Rejected { Test-AotBuildSources $build } 'AOT source changed'
    Set-Content -LiteralPath $shard -Value 'unit'
    $record.translation_units = @('live.cpp', '../outside.cpp')
    $record | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifest
    Assert-Rejected { Get-AotSources $main } 'Unsafe AOT source filename'
    Assert-Rejected { Test-AotBuildSources $build } 'generation manifest changed'
    $record.translation_units = @('live.cpp', 'live.cpp')
    $record | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath $manifest
    Assert-Rejected { Get-AotSources $main } 'Invalid AOT source list'
    $staticMain = Join-Path $testRoot 'kernel.inc'
    $staticUnit = Join-Path $testRoot 'dispatch.cpp'
    Set-Content -LiteralPath $staticMain -Value 'split kernel'
    Set-Content -LiteralPath $staticUnit -Value 'dispatch'
    Set-Content -LiteralPath ($staticMain + '.sources.cmake') -Value 'set(F355_STATIC_PARTS dispatch.cpp)'
    $staticRecord = @{ schema = 1; files = @(@{ path = 'dispatch.cpp'; sha256 = (Get-FileHash -LiteralPath $staticUnit -Algorithm SHA256).Hash.ToLower() }) }
    $staticRecord | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $testRoot 'sources.json')
    $staticSources = @(Get-StaticSources $staticMain)
    if ($staticSources.Count -ne 4) { throw 'Static source/manifest/config identities not covered' }
    $staticBuild = @{ static_sources = $staticSources }
    Test-StaticBuildSources $staticBuild
    foreach ($name in @('expansion-000.cpp', 'expansion-dispatch.cpp', 'expansion-variants.cpp', 'driving-fast-000.cpp', 'driving-fast-dispatch.cpp', 'fp-extra.cpp')) {
        $extra = Join-Path $testRoot $name
        Set-Content -LiteralPath $extra -Value 'connected expansion'
        $staticRecord.files += @{ path = $name; sha256 = (Get-FileHash -LiteralPath $extra -Algorithm SHA256).Hash.ToLower() }
    }
    $staticRecord | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $testRoot 'sources.json')
    if (@(Get-StaticSources $staticMain).Count -ne 10) { throw 'Expansion/driving/FP sources not covered' }
    $staticRecord.files += $staticRecord.files[1]
    $staticRecord | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $testRoot 'sources.json')
    Assert-Rejected { Get-StaticSources $staticMain } 'Invalid static generated source list'
    $staticRecord.files = @($staticRecord.files[0])
    $staticRecord | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $testRoot 'sources.json')
    Set-Content -LiteralPath $staticUnit -Value 'changed'
    Assert-Rejected { Get-StaticSources $staticMain } 'differs from generation manifest'
    Assert-Rejected { Test-StaticBuildSources $staticBuild } 'Static generated source changed'
    Write-Output "Passed legacy/static/expansion manifests and eight integrity rejection checks"
} finally {
    $resolvedTest = [IO.Path]::GetFullPath($testRoot)
    $expectedParent = [IO.Path]::GetFullPath((Join-Path $projectRoot 'private/recomp'))
    if ((Split-Path $resolvedTest) -ne $expectedParent -or
        (Split-Path $resolvedTest -Leaf) -notmatch '^layout-manifest-test-[a-f0-9]{32}$') {
        throw 'Unsafe temporary fixture cleanup target.'
    }
    Remove-Item -LiteralPath $resolvedTest -Recurse -Force
}
