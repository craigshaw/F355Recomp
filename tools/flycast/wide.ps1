# Replay the recorded route, drive from the countdown, or capture and verify the cycle.
[CmdletBinding()]
param(
    [ValidateSet('Replay', 'Drive', 'Check', 'Play')][string]$Mode = 'Replay',
    [ValidateSet('off', 'native', 'shadow')][string]$FileMode = 'off',
    [ValidateSet('off', 'native', 'shadow')][string]$InputMode = 'off',
    [ValidateSet('off', 'native', 'shadow')][string]$SaveMode = 'off',
    [string]$ProfileName,
    [string]$SaveShadowTrace,
    [switch]$OriginalAspect,
    [string]$ShadowTrace,
    [string]$InputShadowTrace
)

$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$static = Join-Path $root 'private/recomp/static-v1'
$cycle = Join-Path $static 'race-cycle'
$seed = Join-Path $root 'private/flycast/20261002T132501719Z-play-controller-prerun'
$useSaves = $SaveMode -ne 'off'
if ($ProfileName -and $Mode -ne 'Play') { throw 'Use -Mode Play for a persistent profile. Replays always use fresh cards.' }
if ($Mode -eq 'Play') {
    if (!$ProfileName -or $SaveMode -ne 'native') { throw 'Play requires -SaveMode native -ProfileName <name>.' }
}
if ($SaveShadowTrace -and ($Mode -ne 'Check' -or $SaveMode -ne 'native')) {
    throw 'SaveShadowTrace requires -Mode Check -SaveMode native.'
}
if ($useSaves) {
    if ($PSBoundParameters.ContainsKey('InputMode') -and $InputMode -ne 'native') {
        throw 'The save build uses native input.'
    }
    $InputMode = 'native'
}
$useInput = $InputMode -ne 'off'
if ($useInput) {
    if ($PSBoundParameters.ContainsKey('FileMode') -and $FileMode -ne 'native') {
        throw 'The input build uses native files.'
    }
    $FileMode = 'native'
    if ($Mode -eq 'Drive' -and $InputMode -eq 'shadow') { throw 'Input shadow requires replay.' }
}
if ($InputShadowTrace -and ($Mode -ne 'Check' -or $InputMode -ne 'native')) {
    throw 'InputShadowTrace requires -Mode Check -InputMode native.'
}
$options = @{
    GameWidescreen = -not $OriginalAspect
    FileMode = $FileMode
    InputMode = $InputMode
    SaveMode = $SaveMode
    ProfileName = $ProfileName
    Mode = 'Baseline'
    StaticMode = 'host'
    StaticPolicy = 'strict'
    StaticFast = 'on'
    StaticStart = '0xac008300'
    StaticLimit = 200000000000
    FlashSeed = Join-Path $static 'main-loop/console-flash.bin'
    VmuSeed = Join-Path $seed 'data'
    RtcSeed = '0x905f0000'
    Label = "wide-$Mode"
    Frames = 25310
    Visible = $Mode -ne 'Check'
}
if ($ShadowTrace -and ($Mode -ne 'Check' -or $FileMode -ne 'native')) {
    throw 'ShadowTrace requires -Mode Check -FileMode native.'
}
if ($OriginalAspect -and $FileMode -eq 'off') { throw 'OriginalAspect is for file-service comparisons.' }
if ($FileMode -ne 'off') {
    $options.Label = "files-$FileMode-$Mode"
    $options.FileAudit = $Mode -eq 'Check'
}
if ($useInput) { $options.Label = "input-$InputMode-$Mode" }
if ($useSaves) { $options.Label = "saves-$SaveMode-$Mode" }
switch ($Mode) {
    Play {
        $options.Frames = 0
        Write-Host 'Take control after the intro skip. Use Save Game on A1, wait for confirmation and close the game normally.'
    }
    Replay { $options.MenuPlan = Join-Path $cycle 'sdl-startup-full-pacing-20261011/pacing-plan.bin' }
    Drive {
        $options.MenuPlan = Join-Path $cycle 'recording-menu.bin'
        $options.MenuHandoff = 3961
        if (!$useInput) { $options.ControllerSeed = $seed }
        Write-Host 'Take control at the Motegi countdown. An uncovered path will stop strict execution.'
    }
    Check {
        $options.MenuPlan = Join-Path $cycle 'sdl-startup-correctness-20261011/input-plan.bin'
        $options.Wait = $true
        $options.PassThru = $true
    }
}
$build = if ($useSaves) { 'flycast-saves' } elseif ($useInput) { 'flycast-input' } elseif ($FileMode -eq 'off') { 'flycast-wide' } else { 'flycast-files' }
if (-not (Test-Path -LiteralPath (Join-Path $root "build/$build/Release/flycast.exe"))) {
    $feature = if ($useSaves) { '-NativeSaves' }
        elseif ($useInput) { '-NativeInput' }
        elseif ($FileMode -ne 'off') { '-NativeFiles' }
        else { '-GameWidescreen' }
    throw "Build the research host first with tools/flycast/build.ps1 $feature -StaticOnly -StaticSource <kernel.inc> -AotSource <live.cpp>"
}
$result = & (Join-Path $PSScriptRoot 'run.ps1') @options
if ($Mode -ne 'Check') {
    $result
    return
}
Write-Host "Capture directory $($result.Output)"
if ($result.ExitCode -ne 0) { throw "Widescreen replay exited with $($result.ExitCode)" }
if ($FileMode -eq 'off') {
    & python -B (Join-Path $root 'tools/recomp/hybrid_check.py') --wide $result.Output
} else {
    $paths = @($result.Output)
    if ($ShadowTrace) { $paths += @('--shadow', $ShadowTrace) }
    if ($useInput) {
        if ($InputShadowTrace) { $paths += @('--input-shadow', $InputShadowTrace) }
        if ($useSaves) {
            if ($SaveShadowTrace) { $paths += @('--save-shadow', $SaveShadowTrace) }
            & python -B (Join-Path $root 'tests/flycast/check_saves.py') @paths
        } else {
            & python -B (Join-Path $root 'tests/flycast/check_controller.py') @paths
        }
    } else {
        & python -B (Join-Path $root 'tests/flycast/check_files.py') @paths
    }
}
if ($LASTEXITCODE -ne 0) { throw 'Replay comparison failed.' }
