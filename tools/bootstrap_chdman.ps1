<# Download the pinned official MAME archive and extract only chdman and notices. #>
[CmdletBinding()]
param([string]$SevenZipPath)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
$archiveUrl = 'https://github.com/mamedev/mame/releases/download/mame0289/mame0289b_x64.exe'
$expectedSha256 = 'a1aa7912168c9d1b05e611906bc21b8b9be3935822aead36d12a1da363150b7d'
$downloadDirectory = Join-Path $projectRoot '.tools\downloads'
$toolDirectory = Join-Path $projectRoot '.tools\mame-0.289'
$archivePath = Join-Path $downloadDirectory 'mame0289b_x64.exe'
if (-not $SevenZipPath) {
    $command = Get-Command 7z.exe -ErrorAction SilentlyContinue
    if ($command) { $SevenZipPath = $command.Source }
    elseif (Test-Path -LiteralPath "$env:ProgramFiles\7-Zip\7z.exe") {
        $SevenZipPath = "$env:ProgramFiles\7-Zip\7z.exe"
    }
    else { throw 'Supply -SevenZipPath with an existing 7z.exe path.' }
}
if (-not (Test-Path -LiteralPath $SevenZipPath -PathType Leaf)) { throw '7z.exe was not found.' }
New-Item -ItemType Directory -Force -Path $downloadDirectory | Out-Null
if (-not (Test-Path -LiteralPath $archivePath)) {
    Invoke-WebRequest $archiveUrl -OutFile $archivePath
}
$actualSha256 = (Get-FileHash -LiteralPath $archivePath -Algorithm SHA256).Hash.ToLowerInvariant()
if ($actualSha256 -ne $expectedSha256) { throw "Archive SHA-256 mismatch: $archivePath" }
& $SevenZipPath x $archivePath "-o$toolDirectory" 'chdman.exe' 'COPYING' 'docs\legal\*' -y
if ($LASTEXITCODE -ne 0) { throw '7-Zip extraction failed.' }
$chdmanPath = Join-Path $toolDirectory 'chdman.exe'
if (-not (Test-Path -LiteralPath $chdmanPath)) { throw 'Archive did not contain chdman.exe.' }
Write-Output "Ready: $chdmanPath"
