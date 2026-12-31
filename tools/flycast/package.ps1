# Assemble a private Windows installation from the verified USA import.
[CmdletBinding()]
param(
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9 _-]{0,55}$')][string]$Name = 'F355-Game',
    [string]$BuildDir,
    [switch]$NativeUnit,
    [switch]$Reuse,
    [switch]$ImportOnFirstRun
)
if ($NativeUnit -and !$PSBoundParameters.ContainsKey('Name')) { $Name = 'F355-Native' }
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$target = Join-Path $root "private/$Name"
$existing = Test-Path -LiteralPath $target
if ($existing -and (!$Reuse -or $ImportOnFirstRun)) { throw "Choose a fresh folder. Already exists at $target" }
$source = Join-Path $root 'private/native-files/usa-v1'
$index = Join-Path $source 'F355.files'
if ((Get-FileHash -LiteralPath $index).Hash -ne '7c47c68617342e6d5589352cf6313acdedbd9304187214768136952165442acd') {
    throw 'Prepare the USA file installation first.'
}
if (!$BuildDir) { $BuildDir = Join-Path $root 'build/Game' }
$exe = (Resolve-Path -LiteralPath (Join-Path $BuildDir 'Release/F355.exe')).Path
$record = Get-Content -LiteralPath (Join-Path $BuildDir 'F355.json') -Raw | ConvertFrom-Json
if ((Get-FileHash -LiteralPath $exe).Hash -ne $record.sha256) { throw 'Rebuild the standalone game before packaging.' }
$vswhere = Join-Path ([Environment]::GetFolderPath('ProgramFilesX86')) 'Microsoft Visual Studio/Installer/vswhere.exe'
$vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
$redist = Get-ChildItem -LiteralPath (Join-Path $vs 'VC/Redist/MSVC') -Directory |
    Where-Object { $_.Name -match '^\d+\.\d+\.\d+$' } | Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
$libs = Get-ChildItem -LiteralPath (Join-Path $redist.FullName 'x64') -Directory |
    Where-Object { $_.Name -match '^Microsoft\.VC\d+\.(CRT|OpenMP)$' } | Get-ChildItem -File |
    Where-Object { $_.Name -in 'msvcp140.dll','vcruntime140.dll','vcruntime140_1.dll','vcomp140.dll' }
if (@($libs).Count -ne 4) { throw 'Missing Visual C++ x64 runtime libraries.' }

# Repeated Game builds may reuse a matching installation, never repair or
# replace one in place. Player saves, recordings and settings stay untouched.
if ($existing) {
    foreach ($file in @($exe) + @($libs.FullName)) {
        $installed = Join-Path $target (Split-Path -Leaf $file)
        if (!(Test-Path -LiteralPath $installed -PathType Leaf) -or
            (Get-FileHash -LiteralPath $installed).Hash -ne (Get-FileHash -LiteralPath $file).Hash) {
            throw "Different or missing file at $installed. Use a new -Name."
        }
    }
    & python -B (Join-Path $root 'tools/disc/native_files.py') verify --files (Join-Path $target 'game')
    if ($LASTEXITCODE) { throw 'Existing installation failed verification. Use a new -Name.' }
    & (Join-Path $BuildDir 'src/runtime/media_test.exe') verify $target (Join-Path $target 'game/system')
    if ($LASTEXITCODE) { throw 'Existing system files failed verification. Use a new -Name.' }
    return
}

$private = Join-Path $root 'private'
$stage = New-Item -ItemType Directory -Path (Join-Path $private ("package-" + [guid]::NewGuid()))
try {
    foreach ($lib in $libs) { Copy-Item -LiteralPath $lib.FullName -Destination $stage.FullName }
    $program = Join-Path $stage.FullName 'F355.exe'
    Copy-Item -LiteralPath $exe -Destination $program
    if ($ImportOnFirstRun) {
        Copy-Item -LiteralPath (Join-Path $root 'recomplauncher.json') -Destination $stage.FullName
        $setup = New-Item -ItemType Directory -Path (Join-Path $stage.FullName 'setup')
        Copy-Item -LiteralPath $index -Destination $setup.FullName
    } else {
        $process = Start-Process -FilePath $program -ArgumentList '--install-files',("`"$source`"") `
            -WindowStyle Hidden -Wait -PassThru
        if ($process.ExitCode -ne 0 -or !(Test-Path -LiteralPath (Join-Path $stage.FullName 'game/system'))) {
            throw 'Installation failed. Check the USA files with python -B tools/disc/native_files.py verify.'
        }
    }
    [IO.Directory]::Move($stage.FullName, $target)
} finally {
    if ($stage.Parent.FullName -eq $private -and (Test-Path -LiteralPath $stage.FullName)) {
        Remove-Item -LiteralPath $stage.FullName -Recurse -Force
    }
}
Write-Output "Ready at $target\F355.exe"
