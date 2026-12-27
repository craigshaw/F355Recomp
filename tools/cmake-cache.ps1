# Source moves invalidate CMake's absolute source-directory entry. Keep objects.
function Reset-RelocatedCMakeCache([string]$Build, [string]$Source) {
    $workspacePath = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
    $buildPath = [IO.Path]::GetFullPath($Build)
    $sourcePath = [IO.Path]::GetFullPath($Source)
    if (-not $buildPath.StartsWith((Join-Path $workspacePath 'build') + [IO.Path]::DirectorySeparatorChar) -or
        -not $sourcePath.StartsWith($workspacePath + [IO.Path]::DirectorySeparatorChar)) {
        throw 'CMake paths must be inside this workspace.'
    }
    $cache = Join-Path $buildPath 'CMakeCache.txt'
    if (Test-Path -LiteralPath $cache) {
        $homeLine = Get-Content -LiteralPath $cache | Where-Object { $_ -like 'CMAKE_HOME_DIRECTORY:INTERNAL=*' }
        if ($homeLine -and [IO.Path]::GetFullPath($homeLine.Split('=',2)[1]) -ne $sourcePath) {
            Remove-Item -LiteralPath $cache
        }
    }
}
