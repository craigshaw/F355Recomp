[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../../..'))
. (Join-Path $root 'tools/cmake-cache.ps1')
$upstream = Join-Path $root 'third_party/dream-recomp'
$head = & git -c "safe.directory=$($upstream.Replace('\','/'))" -C $upstream rev-parse HEAD
if ($LASTEXITCODE -or $head -ne '51a148c7bf9191fa8593e707c4996cf887076b33') { throw 'Unexpected dream-recomp revision' }
& git -c "safe.directory=$($upstream.Replace('\','/'))" -C $upstream diff --quiet HEAD --
if ($LASTEXITCODE) { throw 'Modified dream-recomp source' }
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$cmake = Join-Path $vs 'Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe'
$build = Join-Path $root 'build/recomp/dream-fp-emitter'
New-Item -ItemType Directory -Force $build, (Join-Path $root 'private/recomp') | Out-Null
Reset-RelocatedCMakeCache $build (Join-Path $root 'src/recompiler/dream_probe')
& $cmake -S (Join-Path $PSScriptRoot '../../../src/recompiler/dream_probe') -B $build -G 'Visual Studio 18 2026' -A x64 "-DDREAM_ROOT=$($upstream.Replace('\','/'))" *> (Join-Path $root 'private/recomp/dream-fp-emitter-configure.log')
if ($LASTEXITCODE) { throw 'FP emitter configure failed' }
& $cmake --build $build --config Release --target f355_fp_emit --parallel 4 *> (Join-Path $root 'private/recomp/dream-fp-emitter-build.log')
if ($LASTEXITCODE) { throw 'FP emitter build failed' }
$emitter = Join-Path $build 'Release/f355_fp_emit.exe'
$emitterSources = @('src/recompiler/dream_live/emit.cpp', 'src/recompiler/dream_probe/CMakeLists.txt', 'tools/recomp/dream_live/build_emitter.ps1', 'tools/cmake-cache.ps1') | ForEach-Object {
    $sourcePath = Join-Path $root $_
    @{ path = $sourcePath; sha256 = (Get-FileHash -LiteralPath $sourcePath -Algorithm SHA256).Hash.ToLower() }
}
@{ schema = 1; upstream = $head; executable = $emitter;
   executable_sha256 = (Get-FileHash -LiteralPath $emitter -Algorithm SHA256).Hash.ToLower();
   sources = @($emitterSources)
} | ConvertTo-Json -Depth 5 | Set-Content -LiteralPath (Join-Path $build 'build.json') -Encoding utf8
Write-Output (Join-Path $build 'Release/f355_fp_emit.exe')
