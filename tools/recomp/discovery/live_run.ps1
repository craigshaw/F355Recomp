# Structured output wrapper for the Python bounded-run validator.
[CmdletBinding()]
param(
    [string]$Label, [string]$StaticMode, [string]$Aot = 'off', [int]$OracleCycles = 1000000,
    [int]$OracleRepeat = 1, [string]$OracleSuite, [string]$RegionPlan, [string]$DiscPath,
    [string]$StaticPolicy = 'hybrid', [string]$StaticStart = '0', [long]$StaticLimit = 1000000,
    [int]$Frames = 120, [string]$FlashSeed, [string]$RtcSeed,
    [string]$MenuPlan, [string]$VmuSeed, [string]$Mode = 'Baseline', [string]$StaticDispatch = 'graph',
    [string]$StaticFast = 'off', [switch]$AllowIntro, [switch]$AudioDiagnostics,
    [int]$MenuHandoff = 0, [switch]$RecordInput
)
$ErrorActionPreference = 'Stop'
$result = & (Join-Path $PSScriptRoot '../../flycast/run.ps1') -Mode $Mode -Frames $Frames `
    -Label $Label -StaticMode $StaticMode -Aot $Aot -OracleCycles $OracleCycles -OracleRepeat $OracleRepeat `
    -OracleSuite $OracleSuite -RegionPlan $RegionPlan -DiscPath $DiscPath `
    -StaticPolicy $StaticPolicy -StaticStart $StaticStart -StaticLimit $StaticLimit -FlashSeed $FlashSeed -RtcSeed $RtcSeed `
    -MenuPlan $MenuPlan -MenuHandoff $MenuHandoff -RecordInput:$RecordInput -VmuSeed $VmuSeed -StaticDispatch $StaticDispatch -StaticFast $StaticFast -AllowIntro:$AllowIntro -AudioDiagnostics:$AudioDiagnostics -Wait -PassThru
$result | ConvertTo-Json -Compress
