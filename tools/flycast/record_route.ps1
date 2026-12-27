# Reach the validated Motegi route, then record a player-controlled race cycle.
[CmdletBinding()]
param([ValidateRange(4001, 60000)][int]$Frames = 60000)
$ErrorActionPreference = 'Stop'
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
Push-Location $projectRoot
try {
    @'
import json,sys
from pathlib import Path
sys.path.insert(0,'src/recompiler/discovery')
from menu import plan_bytes
out=Path('private/recomp/static-v1/race-cycle');out.mkdir(parents=True,exist_ok=True)
goal=json.loads(Path('config/driving-goal.json').read_text())
actions=[dict(a,flags=0) for a in goal['actions'] if a['frame']<=3960]
(out/'recording-menu.bin').write_bytes(plan_bytes(actions))
'@ | python -B -
    if ($LASTEXITCODE -ne 0) { throw 'Could not prepare recorded menu route' }
    Write-Host 'Menus are automatic. Take control at the race countdown, complete all four laps, continue through the resulting screens, and start a second Motegi race.'
    Write-Host 'Drive the second race for at least 10 seconds, then close the Flycast window normally. Do not reset, load a state or fast-forward.'
    $seed = Join-Path $projectRoot 'private/flycast/20261002T132501719Z-play-controller-prerun'
    Write-Host 'Recording uses strict native execution with interpreter-exact guest timing. A missing translation stops safely and retains the partial recording.'
    $run = & (Join-Path $PSScriptRoot 'run.ps1') -Mode Baseline -Visible -Frames $Frames `
        -StaticMode host -StaticPolicy strict -StaticFast on -StaticStart 0xac010000 -StaticLimit 200000000000 `
        -Label race-cycle-recording -MenuPlan private/recomp/static-v1/race-cycle/recording-menu.bin `
        -MenuHandoff 3961 -RecordInput -ControllerSeed $seed -VmuSeed (Join-Path $seed 'data') `
        -FlashSeed private/recomp/static-v1/main-loop/console-flash.bin -RtcSeed 0x905f0000 -Wait -PassThru
    if ($run.ExitCode -ne 0) { throw "Recording run failed; retained at $($run.Output)" }
    $native = Get-Content -LiteralPath (Join-Path $run.Output 'static-report.json') -Raw | ConvertFrom-Json
    if (-not $native.complete -or -not $native.armed -or $native.policy -ne 'strict' -or $native.stop -or $native.stale -or $native.declined) {
        throw "Native recording stopped before completion. Partial controls and the exact boundary are retained at $($run.Output)."
    }
    $route = Join-Path $projectRoot ('private/recomp/static-v1/race-cycle/recorded-' + (Split-Path $run.Output -Leaf) + '.json')
    & python -B (Join-Path $PSScriptRoot 'input_recording.py') (Join-Path $run.Output 'controller-recording.jsonl') --output $route
    if ($LASTEXITCODE -ne 0) { throw "Capture retained at $($run.Output); conversion requires inspection" }
    Write-Host "Recorded route: $route"
    Write-Host 'Strict recording completed with zero game-instruction interpreter fallback. Replay, completion review and performance acceptance are still required.'
} finally { Pop-Location }
