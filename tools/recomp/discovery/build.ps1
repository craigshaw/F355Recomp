[CmdletBinding()]
param([string]$PilotGenerated)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $projectRoot 'tools/cmake-cache.ps1')
$source = Join-Path $projectRoot 'third_party/dream-recomp'
$head = & git -c "safe.directory=$($source.Replace('\','/'))" -C $source rev-parse HEAD
if ($LASTEXITCODE -or $head -ne '51a148c7bf9191fa8593e707c4996cf887076b33') { throw 'Unexpected dream-recomp revision' }
& git -c "safe.directory=$($source.Replace('\','/'))" -C $source diff --quiet HEAD --
if ($LASTEXITCODE) { throw 'Modified upstream source' }
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vsRoot = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$cmake = Join-Path $vsRoot 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
$build = Join-Path $projectRoot 'build/recomp/static-analysis'
$output = Join-Path $projectRoot 'private/recomp/static-v1'
New-Item -ItemType Directory -Force $build, $output | Out-Null
$pilot = if ($PilotGenerated) { (Resolve-Path -LiteralPath $PilotGenerated).Path.Replace('\','/') } else { '' }
$target = if ($PilotGenerated) { 'static_pilot' } else { 'f355_analysis' }
Reset-RelocatedCMakeCache $build (Join-Path $projectRoot 'src/recompiler/discovery')
& $cmake -S (Join-Path $PSScriptRoot '../../../src/recompiler/discovery') -B $build -G 'Visual Studio 18 2026' -A x64 "-DDREAM_ROOT=$($source.Replace('\','/'))" "-DPILOT_GENERATED=$pilot" *> (Join-Path $output "$target-configure.log")
if ($LASTEXITCODE) { throw "Configure failed; see $output" }
& $cmake --build $build --config Release --target $target --parallel 4 *> (Join-Path $output "$target-build.log")
if ($LASTEXITCODE) { throw "Build failed; see $output" }
$exe = Join-Path $build "Release/$target.exe"
$sourceFiles = @((Join-Path $PSScriptRoot '../../../src/recompiler/discovery/CMakeLists.txt'))
if ($PilotGenerated) {
    $sourceFiles += @((Join-Path $PSScriptRoot '../../../tests/recompiler/dream_probe/runner.cpp'),
        (Join-Path $pilot 'mapping.cpp'), (Join-Path $pilot 'unit_0.cpp'),
        (Join-Path $source 'runtime/src/fenv.cpp'), (Join-Path $source 'runtime/src/sh4/fsca.cpp'),
        (Join-Path $source 'runtime/src/sh4/abi_bare.cpp'))
} else {
    $sourceFiles += @((Join-Path $PSScriptRoot '../../../src/recompiler/discovery/analysis.cpp'),
        (Join-Path $source 'translator/src/sh4/decoder.cpp'),
        (Join-Path $source 'translator/src/analysis/constprop.cpp'))
}
$identities = @($sourceFiles | ForEach-Object {
    @{ path = [IO.Path]::GetFullPath($_); sha256 = (Get-FileHash -LiteralPath $_ -Algorithm SHA256).Hash.ToLower() }
})
@{ upstream=$head; executable=$exe; executable_sha256=(Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLower(); sources=$identities } |
    ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $output "$target-build.json") -Encoding utf8
Write-Output (Join-Path $build "Release/$target.exe")
