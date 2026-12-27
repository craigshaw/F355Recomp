# Initialize exactly the source revisions recorded by the parent repository.
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..'))
& git -c "safe.directory=$($projectRoot.Replace('\','/'))" -C $projectRoot submodule update --init -- third_party/flycast third_party/dream-recomp
if ($LASTEXITCODE) { throw 'Source dependency initialization failed.' }
$flycastRoot = Join-Path $projectRoot 'third_party/flycast'
$pin = Get-Content (Join-Path $PSScriptRoot 'flycast/upstream.json') -Raw | ConvertFrom-Json
& git -c "safe.directory=$($flycastRoot.Replace('\','/'))" -C $flycastRoot submodule update --init --recursive --depth 1 --jobs 6 -- @($pin.submodules)
if ($LASTEXITCODE) { throw 'Flycast device dependency initialization failed.' }
Write-Output 'Pinned compiler and hardware-host dependencies are ready.'
