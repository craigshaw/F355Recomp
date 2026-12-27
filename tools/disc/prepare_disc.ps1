<# Verify a CHD and extract GDI/tracks into a new private directory. #>
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$ChdPath,
    [string]$OutputDirectory,
    [string]$ChdmanPath
)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
if (-not $OutputDirectory) { $OutputDirectory = Join-Path $projectRoot 'private\disc' }
if (-not $ChdmanPath) { $ChdmanPath = Join-Path $projectRoot '.tools\mame-0.289\chdman.exe' }
$ChdPath = (Resolve-Path -LiteralPath $ChdPath).Path
if (-not (Test-Path -LiteralPath $ChdmanPath -PathType Leaf)) { throw 'Run bootstrap_chdman.ps1 first.' }
if (Test-Path -LiteralPath $OutputDirectory) { throw 'Output directory already exists; choose a new directory.' }
New-Item -ItemType Directory -Path $OutputDirectory | Out-Null
$OutputDirectory = (Resolve-Path -LiteralPath $OutputDirectory).Path
& $ChdmanPath info -i $ChdPath 2>&1 | Tee-Object -FilePath (Join-Path $OutputDirectory 'chd-info.log')
if ($LASTEXITCODE -ne 0) { throw 'CHD inspection failed.' }
& $ChdmanPath verify -i $ChdPath 2>&1 | Tee-Object -FilePath (Join-Path $OutputDirectory 'chd-verify.log')
if ($LASTEXITCODE -ne 0) { throw 'CHD verification failed; extraction has not been attempted.' }
& $ChdmanPath extractcd -i $ChdPath -o (Join-Path $OutputDirectory 'disc.gdi') 2>&1 |
    Tee-Object -FilePath (Join-Path $OutputDirectory 'chd-extract.log')
if ($LASTEXITCODE -ne 0) { throw 'Disc extraction failed; partial output has been retained for diagnosis.' }
Write-Output "Extracted: $OutputDirectory"
