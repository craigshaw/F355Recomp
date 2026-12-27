# Shared manifest validation for build/run. No source globs: retired shards cannot
# silently enter a build. All filenames must stay directly inside the output.
function Get-StaticSources([string]$Source) {
    if (-not $Source) { return @() }
    $directory = Split-Path $Source
    $manifest = Join-Path $directory 'sources.json'
    $paths = @($Source)
    if (Test-Path -LiteralPath ($Source + '.sources.cmake')) {
        $record = Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json
        $seen = @{}
        foreach ($entry in $record.files) {
            $name = [IO.Path]::GetFileName($entry.path)
            if ($name -cnotmatch '^(units-[0-9]{3}|expansion-([0-9]{3}|dispatch|variants)|driving-fast-([0-9]{3}|dispatch)|slots|dispatch|fast|fp-extra)\.cpp$' -or $seen.ContainsKey($name)) {
                throw 'Invalid static generated source list'
            }
            $seen[$name] = $true
            $path = Join-Path $directory $name
            if ((Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLower() -ne $entry.sha256) {
                throw "Static shard differs from generation manifest: $name"
            }
            $paths += $path
        }
        $paths += @($manifest, ($Source + '.sources.cmake'))
    }
    foreach ($path in $paths) {
        @{ file = $path; sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLower() }
    }
}

function Test-StaticBuildSources($Build) {
    foreach ($source in $Build.static_sources) {
        if ((Get-FileHash -LiteralPath $source.file -Algorithm SHA256).Hash.ToLower() -ne $source.sha256) {
            throw "Static generated source changed; rebuild: $($source.file)"
        }
    }
}

function Get-AotSources([string]$Source) {
    if (-not $Source) { return @() }
    $directory = Split-Path $Source
    $manifest = Join-Path $directory 'live.json'
    $names = @([IO.Path]::GetFileName($Source))
    if (Test-Path -LiteralPath $manifest) {
        $record = Get-Content -LiteralPath $manifest -Raw | ConvertFrom-Json
        if ($record.generated_sha256 -ne (Get-FileHash -LiteralPath $Source -Algorithm SHA256).Hash.ToLower()) {
            throw 'Main AOT source differs from generation manifest'
        }
        if ($record.translation_units) {
            $names = @($record.translation_units)
            if ($names.Count -ne @($names | Select-Object -Unique).Count -or
                [IO.Path]::GetFileName($Source) -notin $names) { throw 'Invalid AOT source list' }
            foreach ($name in $names) {
                if ($name -cnotmatch '^live(?:-unit-[0-9]{3})?\.cpp$') { throw 'Unsafe AOT source filename' }
                $path = Join-Path $directory $name
                if (-not $record.generated_files.$name -or
                    (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLower() -ne $record.generated_files.$name) {
                    throw "AOT source differs from generation manifest: $name"
                }
            }
        }
    }
    foreach ($name in $names) {
        $path = Join-Path $directory $name
        @{ file = $path; sha256 = (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLower() }
    }
}

function Test-AotBuildSources($Build) {
    if ($Build.aot_manifest -and
        (Get-FileHash -LiteralPath $Build.aot_manifest -Algorithm SHA256).Hash.ToLower() -ne $Build.aot_manifest_sha256) {
        throw 'AOT generation manifest changed; rebuild.'
    }
    foreach ($source in $Build.aot_sources) {
        if ((Get-FileHash -LiteralPath $source.file -Algorithm SHA256).Hash.ToLower() -ne $source.sha256) {
            throw "AOT source changed; rebuild: $($source.file)"
        }
    }
}
