[CmdletBinding()]
param(
    [string]$Generator = 'Visual Studio 18 2026',
    [ValidateRange(1, 64)][int]$Jobs = 8,
    [string]$AotSource = '',
    [string]$StaticSource = '',
    [switch]$StaticOnly,
    [switch]$GameWidescreen,
    [switch]$NativeFiles,
    [switch]$NativeInput,
    [switch]$NativeSaves,
    [switch]$Standalone,
    [switch]$NativeUnit,
    [switch]$MachineTest,
    [switch]$Reference
)
$ErrorActionPreference = 'Stop'
if (($NativeUnit -or $MachineTest -or $Reference) -and !$Standalone) {
    throw 'Use -Standalone with -NativeUnit, -MachineTest or -Reference.'
}
if ($Reference -and ($NativeUnit -or $MachineTest)) { throw 'Choose either the game or the reference.' }
if ($Standalone -and !$Reference) {
    if ($StaticSource -or $AotSource) { throw 'Use -Reference for a custom research generation.' }
    # -NativeUnit remains a compatibility spelling for the default game.
    $params = @()
    if ($PSBoundParameters.ContainsKey('Jobs')) { $params += @('--jobs', $Jobs) }
    if ($MachineTest) { $params += '--machine-only' }
    & python -B (Join-Path $PSScriptRoot 'build_game.py') @params
    if ($LASTEXITCODE) { throw 'Standalone build failed.' }
    return
}
$buildStarted = [DateTime]::UtcNow
. (Join-Path $PSScriptRoot 'aot-sources.ps1')
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$sourceRoot = Join-Path $projectRoot 'third_party\flycast'
if ($Standalone) {
    $NativeSaves = $true
    $StaticOnly = $true
    if (!$StaticSource) { $StaticSource = Join-Path $projectRoot 'private/recomp/static-v1/saved-lap-v1/generated/kernel.inc' }
    if (!$AotSource) { $AotSource = Join-Path $projectRoot 'private/recomp/live-v8-split/live.cpp' }
}
if ($NativeSaves) { $NativeInput = $true }
if ($NativeInput) { $NativeFiles = $true }
if ($NativeFiles) { $GameWidescreen = $true } # Also supports the original aspect at run time.
$buildRoot = Join-Path $projectRoot $(if ($Standalone) { 'build\F355-Reference' } elseif ($NativeSaves) { 'build\flycast-saves' } elseif ($NativeInput) { 'build\flycast-input' } elseif ($NativeFiles) { 'build\flycast-files' } elseif ($GameWidescreen) { 'build\flycast-wide' } else { 'build\flycast' })
if ($GameWidescreen -and (-not $StaticOnly -or -not $StaticSource)) {
    throw 'The widescreen build requires -StaticOnly and -StaticSource.'
}
$pin = Get-Content (Join-Path $PSScriptRoot 'upstream.json') -Raw | ConvertFrom-Json
if ($AotSource) { $AotSource = (Resolve-Path -LiteralPath $AotSource).Path }
if ($StaticSource) { $StaticSource = (Resolve-Path -LiteralPath $StaticSource).Path }
# Reject an invalid generation before spending time compiling it.
$staticSources = @(Get-StaticSources $StaticSource)
$aotSources = @(Get-AotSources $AotSource)
$aotManifest = $(if ($AotSource -and (Test-Path -LiteralPath (Join-Path (Split-Path $AotSource) 'live.json'))) { Join-Path (Split-Path $AotSource) 'live.json' } else { '' })
$fpSource = ''; $dreamRoot = ''; $fpRecord = $null
if ($AotSource -and (Test-Path -LiteralPath (Join-Path (Split-Path $AotSource) 'fp.json'))) {
    $fpRecord = Get-Content -LiteralPath (Join-Path (Split-Path $AotSource) 'fp.json') -Raw | ConvertFrom-Json
    $fpSource = Join-Path (Split-Path $AotSource) 'fp-generated.cpp'
    if ((Get-FileHash -LiteralPath $fpSource -Algorithm SHA256).Hash.ToLower() -ne $fpRecord.generated_sha256) { throw 'External FP source changed' }
    $dreamRoot = Join-Path $projectRoot 'third_party/dream-recomp'
    $fpHead = & git -c "safe.directory=$($dreamRoot.Replace('\','/'))" -C $dreamRoot rev-parse HEAD
    if ($LASTEXITCODE -or $fpHead -ne $fpRecord.upstream) { throw 'Wrong external FP runtime revision' }
    & git -c "safe.directory=$($dreamRoot.Replace('\','/'))" -C $dreamRoot diff --quiet HEAD --
    if ($LASTEXITCODE) { throw 'Modified external FP runtime source' }
}

function Invoke-Checked([string]$Program, [string[]]$Arguments) {
    & $Program @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Program failed ($LASTEXITCODE)" }
}

if (-not (Test-Path -LiteralPath $sourceRoot)) {
    throw 'Initialize dependencies with tools/bootstrap.ps1 first.'
}
$gitArgs = @('-c', "safe.directory=$($sourceRoot.Replace('\','/'))", '-C', $sourceRoot)
$head = & git @gitArgs rev-parse HEAD
$expected = (& git -c "safe.directory=$($projectRoot.Replace('\','/'))" -C $projectRoot ls-files -s -- third_party/flycast).Split(' ')[1]
if ($LASTEXITCODE -or $head -ne $expected) { throw 'Flycast differs from the pinned submodule revision.' }
& git @gitArgs diff --quiet HEAD --
if ($LASTEXITCODE) { throw 'Commit/review Flycast integration changes before building.' }

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vsRoot) { throw 'Visual Studio C++ Build Tools are required.' }
$cmake = Join-Path $vsRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
if (-not (Test-Path -LiteralPath $cmake)) { throw 'Install the CMake component in Visual Studio Build Tools.' }
New-Item -ItemType Directory -Force $buildRoot | Out-Null
$configureArgs = @('-S', $sourceRoot, '-B', $buildRoot, '-G', $Generator, '-A', 'x64',
    '-DUSE_VULKAN=OFF', '-DUSE_DX9=OFF', '-DUSE_DX11=ON', '-DUSE_OPENGL=ON',
    '-DUSE_HOST_SDL=OFF', '-DUSE_LUA=OFF', '-DUSE_BREAKPAD=OFF',
    "-DENABLE_GDB_SERVER=$(if ($Standalone) { 'OFF' } else { 'ON' })", '-DENABLE_LOG=ON', '-DCMAKE_POLICY_VERSION_MINIMUM=3.5',
    "-DF355_AOT_SOURCE=$($AotSource.Replace('\','/'))",
    "-DF355_AOT_SOURCES=$(($aotSources | ForEach-Object { $_.file.Replace('\','/') }) -join ';')",
    "-DF355_INTEGRATION_ROOT=$($projectRoot.Replace('\','/'))/src/runtime/flycast",
    "-DF355_AOT_JOBS=$Jobs", "-DF355_STATIC_SOURCE=$($StaticSource.Replace('\','/'))",
    "-DF355_STATIC_ONLY=$(if ($StaticOnly) { 'ON' } else { 'OFF' })",
    "-DF355_FP_SOURCE=$($fpSource.Replace('\','/'))", "-DF355_DREAM_ROOT=$($dreamRoot.Replace('\','/'))")
if ($GameWidescreen) { $configureArgs += '-DF355_GAME_WIDESCREEN=ON' }
if ($NativeFiles) { $configureArgs += '-DF355_NATIVE_FILES=ON' }
if ($NativeInput) { $configureArgs += '-DF355_NATIVE_INPUT=ON' }
if ($NativeSaves) { $configureArgs += '-DF355_NATIVE_SAVES=ON' }
if ($Standalone) { $configureArgs += '-DF355_STANDALONE=ON' }
$configureStamp = Join-Path $buildRoot 'research-configure.json'
$configureJson = ConvertTo-Json -InputObject $configureArgs -Compress
$configured = $false
# CMake's build-system check still handles changed CMake files. Avoid explicitly
# reconfiguring identical arguments, which refreshes Flycast's build timestamp.
if (-not (Test-Path -LiteralPath (Join-Path $buildRoot 'CMakeCache.txt')) -or
    -not (Test-Path -LiteralPath $configureStamp) -or
    (Get-Content -LiteralPath $configureStamp -Raw).Trim() -ne $configureJson) {
    & $cmake @configureArgs *> (Join-Path $buildRoot 'configure.log')
    if ($LASTEXITCODE -ne 0) { throw "Configure failed; see $buildRoot\configure.log" }
    Set-Content -LiteralPath $configureStamp -Value $configureJson -Encoding utf8
    $configured = $true
}
$compileStarted = [DateTime]::UtcNow
$exe = Join-Path $buildRoot $(if ($Standalone) { 'Release\F355.exe' } else { 'Release\flycast.exe' })
$beforeExecutable = $(if (Test-Path -LiteralPath $exe) { (Get-Item -LiteralPath $exe).LastWriteTimeUtc.Ticks } else { 0 })
$beforeObjects = @{}
Get-ChildItem -LiteralPath $buildRoot -Filter '*.obj' -File -Recurse | ForEach-Object { $beforeObjects[$_.FullName] = $_.LastWriteTimeUtc.Ticks }
& $cmake --build $buildRoot --config Release --parallel $Jobs *> (Join-Path $buildRoot 'build.log')
if ($LASTEXITCODE -ne 0) { throw "Build failed; see $buildRoot\build.log" }
$compileFinished = [DateTime]::UtcNow
$changedObjects = @(Get-ChildItem -LiteralPath $buildRoot -Filter '*.obj' -File -Recurse | Where-Object {
    $beforeObjects[$_.FullName] -ne $_.LastWriteTimeUtc.Ticks
} | ForEach-Object { [IO.Path]::GetRelativePath($buildRoot, $_.FullName) })
$sourcePaths = @($PSScriptRoot, (Join-Path $projectRoot 'src/runtime/flycast'))
if ($GameWidescreen) { $sourcePaths += (Join-Path $projectRoot 'src/runtime/presentation') }
if ($NativeFiles) { $sourcePaths += (Join-Path $projectRoot 'src/runtime/files') }
if ($NativeInput) { $sourcePaths += (Join-Path $projectRoot 'src/runtime/input') }
if ($NativeSaves) { $sourcePaths += (Join-Path $projectRoot 'src/runtime/saves') }
if ($Standalone) {
    foreach ($component in 'app', 'boot', 'cpu', 'maple') {
        $sourcePaths += (Join-Path $projectRoot "src/runtime/$component")
    }
}
$sourceHashes = Get-ChildItem $sourcePaths -File -Recurse | Where-Object { $_.FullName -notmatch '__pycache__' } | ForEach-Object {
    @{ file = [IO.Path]::GetRelativePath($projectRoot, $_.FullName); sha256 = (Get-FileHash -LiteralPath $_.FullName -Algorithm SHA256).Hash.ToLower() }
}
@{
    schema = 2; maintained_root = $projectRoot; integration = $head; upstream = $pin.commit; built_utc = [DateTime]::UtcNow.ToString('o'); generator = $Generator
    executable = $exe; executable_sha256 = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLower()
    configure_arguments = $configureArgs; maintained_files = @($sourceHashes)
    aot_source = $AotSource
    static_source = $StaticSource
    static_only = [bool]$StaticOnly
    game_widescreen = [bool]$GameWidescreen
    native_files = [bool]$NativeFiles
    native_input = [bool]$NativeInput
    native_saves = [bool]$NativeSaves
    standalone = [bool]$Standalone
    static_sources = $staticSources
    static_source_sha256 = $(if ($StaticSource) { (Get-FileHash -LiteralPath $StaticSource -Algorithm SHA256).Hash.ToLower() } else { $null })
    aot_sources = $aotSources
    aot_manifest = $aotManifest
    aot_manifest_sha256 = $(if ($aotManifest) { (Get-FileHash -LiteralPath $aotManifest -Algorithm SHA256).Hash.ToLower() } else { $null })
    aot_source_sha256 = $(if ($AotSource) { (Get-FileHash -LiteralPath $AotSource -Algorithm SHA256).Hash.ToLower() } else { $null })
    fp_source = $fpSource; fp_source_sha256 = $(if ($fpSource) { $fpRecord.generated_sha256 } else { $null })
    fp_upstream = $(if ($fpSource) { $fpRecord.upstream } else { $null })
    timings = @{ configured = $configured; compile_link_seconds = ($compileFinished - $compileStarted).TotalSeconds
        total_seconds = ([DateTime]::UtcNow - $buildStarted).TotalSeconds; changed_objects = $changedObjects
        executable_written = $beforeExecutable -ne (Get-Item -LiteralPath $exe).LastWriteTimeUtc.Ticks }
} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $buildRoot 'research-build.json') -Encoding utf8
Write-Output "Built $exe"
