[CmdletBinding()]
param(
    [string]$DiscPath,
    [ValidateSet('Trace', 'Baseline', 'Play', 'Coverage')][string]$Mode = 'Coverage',
    [ValidateRange(0, 1000000)][int]$Frames = 900,
    [string]$Label = 'boot',
    [string]$VmuSeed,
    [string]$FlashSeed,
    [string]$RtcSeed,
    [string]$ControllerSeed,
    [string]$OracleSuite,
    [string]$RegionPlan,
    [string]$MenuPlan,
    [ValidateRange(0, 1000000)][int]$MenuHandoff = 0,
    [switch]$RecordInput,
    [switch]$AllowIntro,
    [switch]$GameWidescreen,
    [ValidateSet('off', 'shadow', 'native')][string]$FileMode = 'off',
    [switch]$FileAudit,
    [ValidateSet('off', 'shadow', 'native')][string]$InputMode = 'off',
    [ValidateSet('off', 'shadow', 'native')][string]$SaveMode = 'off',
    [string]$ProfileName,
    [switch]$AudioDiagnostics,
    [ValidateSet('off', 'shadow', 'commit')][string]$Aot = 'off',
    [ValidateSet('on', 'off')][string]$AotBlocks = 'on',
    [ValidateSet('on', 'off')][string]$AotUnits = 'on',
    [ValidateRange(1, 1000000)][int]$OracleCycles = 1000000,
    [ValidateSet('off', 'host', 'ram')][string]$StaticMode = 'off',
    [ValidateSet('hybrid', 'strict')][string]$StaticPolicy = 'hybrid',
    [ValidateSet('graph', 'instruction')][string]$StaticDispatch = 'graph',
    [ValidateSet('off', 'on')][string]$StaticFast = 'off',
    [ValidatePattern('^(0x[0-9a-fA-F]{1,8}|[0-9]{1,10})$')][string]$StaticStart = '0',
    [ValidateRange(1, 200000000000)][long]$StaticLimit = 1000000,
    [ValidateRange(1, 10000)][int]$OracleRepeat = 1,
    [switch]$Visible,
    [switch]$Wait,
    [switch]$PassThru
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'aot-sources.ps1')
if ($OracleSuite -and $Mode -ne 'Baseline') { throw 'OracleSuite requires Baseline interpreter mode.' }
if ($OracleSuite) { $OracleSuite = (Resolve-Path -LiteralPath $OracleSuite).Path }
if ($RegionPlan -and ($Mode -ne 'Baseline' -or $OracleSuite)) { throw 'RegionPlan requires Baseline mode without OracleSuite.' }
if ($RegionPlan) { $RegionPlan = (Resolve-Path -LiteralPath $RegionPlan).Path }
if ($MenuPlan) { $MenuPlan = (Resolve-Path -LiteralPath $MenuPlan).Path }
if (($MenuHandoff -or $RecordInput) -and -not $MenuPlan) { throw 'Input handoff/recording requires an explicit MenuPlan.' }
if ($RecordInput -and -not $MenuHandoff) { throw 'RecordInput requires MenuHandoff.' }
if ($Frames -and $MenuHandoff -ge $Frames) { throw 'MenuHandoff must be before the bounded exit.' }
if ($Aot -ne 'off' -and $Mode -notin @('Baseline','Trace')) { throw 'AOT requires interpreter Baseline or Trace mode.' }
if ($StaticMode -ne 'off' -and $Mode -notin @('Baseline','Trace')) { throw 'Static pilot requires interpreter mode.' }
if ($StaticPolicy -eq 'strict' -and ($StaticMode -eq 'off' -or $Aot -ne 'off')) { throw 'Strict static execution requires the pilot on and legacy AOT off.' }
if ($GameWidescreen -and ($Mode -ne 'Baseline' -or $StaticMode -ne 'host' -or $StaticPolicy -ne 'strict' -or $OracleSuite -or $RegionPlan)) {
    throw 'Game widescreen requires -Mode Baseline -StaticMode host -StaticPolicy strict without an oracle or region plan.'
}
if ($OracleRepeat -gt 1 -and -not $OracleSuite) { throw 'OracleRepeat requires a suite.' }
$projectRoot = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$FileMode = $FileMode.ToLowerInvariant()
$InputMode = $InputMode.ToLowerInvariant()
$SaveMode = $SaveMode.ToLowerInvariant()
$useSaves = $SaveMode -ne 'off'
if ($useSaves -and ($InputMode -ne 'native' -or !$VmuSeed)) {
    throw 'Native saves require native controller input and an initialized VMU seed.'
}
if ($ProfileName) {
    if ($SaveMode -ne 'native') { throw 'Persistent profiles require -SaveMode native.' }
    $Wait = $true
    $profiles = Join-Path $PSScriptRoot 'save_profile.py'
}
$useInput = $InputMode -ne 'off'
if ($useInput) {
    if ($FileMode -ne 'native' -or (!$MenuPlan -and (!$ProfileName -or $AllowIntro)) -or $ControllerSeed) {
        throw 'Native input requires native files, standard port A and either a plan or profile with automatic intro skip.'
    }
    if ($InputMode -eq 'shadow' -and $MenuHandoff) { throw 'Input shadow needs a full replay plan.' }
}
$useFiles = $FileMode -ne 'off'
if ($FileAudit -and -not $useFiles) { throw 'FileAudit requires shadow or native files.' }
$fileIndex = ''
$fileHash = $null
$usaHash = 'c12c97d60cb6f34f24ad457353b4ca6ce7a0e897ea1bf91aeb6cb0ee22689c05'
if ($useFiles) {
    if ($Mode -ne 'Baseline' -or $StaticMode -ne 'host' -or $StaticPolicy -ne 'strict' -or
        $StaticStart -ne '0xac008300' -or $OracleSuite -or $RegionPlan) {
        throw 'File service requires strict Baseline host execution from 0xac008300.'
    }
    if ($FileMode -eq 'native' -and $DiscPath) { throw 'Native mode uses the imported files only.' }
    $fileIndex = Join-Path $projectRoot 'private/native-files/usa-v1/F355.files'
    if (-not (Test-Path -LiteralPath $fileIndex)) { throw 'Run python -B tools/disc/native_files.py prepare first.' }
    & python -B (Join-Path $projectRoot 'tools/disc/native_files.py') verify | Write-Host
    if ($LASTEXITCODE) { throw 'Native file verification failed.' }
    $fileHash = (Get-FileHash -LiteralPath $fileIndex -Algorithm SHA256).Hash.ToLower()
}
if ($FileMode -eq 'native') { $DiscPath = $fileIndex }
elseif (-not $DiscPath) { $DiscPath = Join-Path $projectRoot 'chd\F355 Challenge - Passione Rossa (USA).chd' }
$disc = (Resolve-Path -LiteralPath $DiscPath).Path
$discHash = (Get-FileHash -LiteralPath $disc -Algorithm SHA256).Hash.ToLower()
if (($GameWidescreen -or $useFiles) -and $FileMode -ne 'native' -and $discHash -ne $usaHash) {
    throw 'This build requires the audited USA MK-0100 disc.'
}
$hostBuild = Join-Path $projectRoot $(if ($useSaves) { 'build\flycast-saves' } elseif ($useInput) { 'build\flycast-input' } elseif ($useFiles) { 'build\flycast-files' } elseif ($GameWidescreen) { 'build\flycast-wide' } else { 'build\flycast' })
$exe = Join-Path $hostBuild 'Release\flycast.exe'
if (-not (Test-Path -LiteralPath $exe)) { throw 'Run tools\flycast\build.ps1 first.' }
$executableHash = (Get-FileHash -LiteralPath $exe -Algorithm SHA256).Hash.ToLower()
if ($StaticMode -ne 'off') {
    $staticBuild = Get-Content -LiteralPath (Join-Path $hostBuild 'research-build.json') -Raw | ConvertFrom-Json
    if ($useFiles -and -not $staticBuild.native_files) { throw 'Rebuild with -NativeFiles.' }
    if ($useInput -and -not $staticBuild.native_input) { throw 'Rebuild with -NativeInput.' }
    if ($useSaves -and -not $staticBuild.native_saves) { throw 'Rebuild with -NativeSaves.' }
    if ($GameWidescreen -and -not $staticBuild.game_widescreen) { throw 'Rebuild with -GameWidescreen.' }
    Test-StaticBuildSources $staticBuild
    if (-not $staticBuild.static_source -or $staticBuild.executable_sha256 -ne $executableHash -or
        $staticBuild.static_source_sha256 -ne (Get-FileHash -LiteralPath $staticBuild.static_source -Algorithm SHA256).Hash.ToLower()) {
        throw 'Static source/executable identity is missing or stale; rebuild with -StaticSource.'
    }
}
if ($Aot -ne 'off') {
    $built = Get-Content -LiteralPath (Join-Path $projectRoot 'build\flycast\research-build.json') -Raw | ConvertFrom-Json
    if ($built.static_only) { throw 'This executable excludes legacy AOT; build without -StaticOnly to use it.' }
    Test-AotBuildSources $built
    if (-not $built.aot_source -or $built.executable_sha256 -ne $executableHash -or
        $built.aot_source_sha256 -ne (Get-FileHash -LiteralPath $built.aot_source -Algorithm SHA256).Hash.ToLower()) {
        throw 'AOT source/executable manifest is missing or stale; rebuild with -AotSource.'
    }
    if ($built.fp_source -and $built.fp_source_sha256 -ne (Get-FileHash -LiteralPath $built.fp_source -Algorithm SHA256).Hash.ToLower()) {
        throw 'External FP generated source is stale; rebuild.'
    }
}
if ($Label -notmatch '^[a-zA-Z0-9_-]+$') { throw 'Label may contain only letters, numbers, underscore and dash.' }
$runId = '{0}-{1}-{2}' -f ([DateTime]::UtcNow.ToString('yyyyMMddTHHmmssfffZ')), $Mode.ToLower(), $Label
$outputDir = Join-Path $projectRoot "private\traces\$runId"
$runtimeDir = Join-Path $projectRoot "private\flycast\$runId"
New-Item -ItemType Directory $outputDir, $runtimeDir | Out-Null
$flashSeedHash = $null
if ($FlashSeed) {
    $FlashSeed = (Resolve-Path -LiteralPath $FlashSeed).Path
    if ((Get-Item -LiteralPath $FlashSeed).Length -ne 131072) { throw 'Flash seed must be a complete Dreamcast NVRAM file.' }
    $flashSeedHash = (Get-FileHash -LiteralPath $FlashSeed -Algorithm SHA256).Hash.ToLower()
    $flashDataDir = Join-Path $runtimeDir 'data'
    New-Item -ItemType Directory -Force $flashDataDir | Out-Null
    Copy-Item -LiteralPath $FlashSeed -Destination (Join-Path $flashDataDir 'dc_nvmem.bin')
}
# Each run owns its settings/VMUs; optionally copy an initialized VMU seed.
$seedManifest = @()
if ($VmuSeed) {
    $seedDir = (Resolve-Path -LiteralPath $VmuSeed).Path
    $seedFiles = @(Get-ChildItem -LiteralPath $seedDir -File | Where-Object { $_.Name -match '(^|_)vmu_save_[A-D][12]\.bin$' })
    if ($seedFiles.Count -eq 0) { throw 'VmuSeed must be a closed run data directory containing VMU .bin files.' }
    if ($seedFiles | Where-Object Length -NE 131072) { throw 'A VMU seed is incomplete; close its Flycast run normally first.' }
    $dataDir = Join-Path $runtimeDir 'data'
    New-Item -ItemType Directory -Force $dataDir | Out-Null
    foreach ($seedFile in $seedFiles) {
        Copy-Item -LiteralPath $seedFile.FullName -Destination (Join-Path $dataDir $seedFile.Name)
        $seedManifest += @{ name = $seedFile.Name; sha256 = (Get-FileHash -LiteralPath $seedFile.FullName -Algorithm SHA256).Hash.ToLower() }
    }
    if ($useSaves) {
        foreach ($name in 'MK-0100_vmu_save_A1.bin','vmu_save_A2.bin') {
            if (!(Test-Path -LiteralPath (Join-Path $dataDir $name))) { throw "Missing initialized card $name" }
        }
    }
    if ($ProfileName) {
        & python -B $profiles checkout $ProfileName $outputDir $dataDir | Write-Host
        if ($LASTEXITCODE) { throw 'Unable to open the save profile.' }
        foreach ($entry in $seedManifest) {
            $entry.sha256 = (Get-FileHash -LiteralPath (Join-Path $dataDir $entry.name)).Hash.ToLower()
        }
    }
}
$config = @'
[config]
Dynarec.Enabled = no
UseReios = yes
Dreamcast.Region = 1
Dreamcast.Broadcast = 0
Dreamcast.Cable = 3
Dreamcast.Language = 1
Dreamcast.AutoLoadState = no
Dreamcast.AutoSaveState = no
pvr.rend = 2
rend.ThreadedRendering = yes
rend.ShowFPS = yes
FetchBoxart = no
Debug.GDBEnabled = no
Sh4Clock = 200

[log]
LogToFile = yes
LogToConsole = no
Verbosity = 3
'@
if ($GameWidescreen) {
    $config = $config.Replace('[log]', @'
rend.WideScreen = no
rend.SuperWideScreen = no
rend.ScreenStretching = 100
[log]
'@)
}
$config | Set-Content -LiteralPath (Join-Path $runtimeDir 'emu.cfg') -Encoding utf8
if ($Mode -in @('Play', 'Coverage')) {
    $config.Replace('Dynarec.Enabled = no', 'Dynarec.Enabled = yes') | Set-Content -LiteralPath (Join-Path $runtimeDir 'emu.cfg') -Encoding utf8
}
if ($ControllerSeed) {
    & python (Join-Path $PSScriptRoot 'copy_controller_settings.py') $ControllerSeed $runtimeDir | Write-Host
    if ($LASTEXITCODE -ne 0) { throw 'Could not copy controller settings' }
}
# Finish identity reads before launch so they cannot compete with startup.
$launcherHash = (Get-FileHash -LiteralPath $PSCommandPath -Algorithm SHA256).Hash.ToLower()
$menuPlanHash = if ($MenuPlan) { (Get-FileHash -LiteralPath $MenuPlan -Algorithm SHA256).Hash.ToLower() } else { $null }
$regionPlanHash = if ($RegionPlan) { (Get-FileHash -LiteralPath $RegionPlan -Algorithm SHA256).Hash.ToLower() } else { $null }
$oracleSuiteHash = if ($OracleSuite) { (Get-FileHash -LiteralPath $OracleSuite -Algorithm SHA256).Hash.ToLower() } else { $null }
$oldRuntime = $env:F355_RUNTIME_DIR
$oldTrace = $env:F355_TRACE_DIR
$oldFrames = $env:F355_MAX_FRAMES
$oldCoverage = $env:F355_COVERAGE_DIR
$oldRun = $env:F355_RUN_DIR
$oldOracle = $env:F355_ORACLE_SUITE
$oldRegion = $env:F355_REGION_PLAN
$oldAot = $env:F355_AOT_MODE
$oldBlocks = $env:F355_AOT_BLOCKS
$oldUnits = $env:F355_AOT_UNITS
$oldCycles = $env:F355_ORACLE_CYCLES
$oldStatic = $env:F355_STATIC_MODE
$oldRepeat = $env:F355_ORACLE_REPEAT
$oldPolicy = $env:F355_STATIC_POLICY
$oldStart = $env:F355_STATIC_START
$oldLimit = $env:F355_STATIC_LIMIT
$oldRtcSeed = $env:F355_RTC_SEED
$oldMenu = $env:F355_MENU_PLAN
$oldMenuHandoff = $env:F355_MENU_HANDOFF
$oldRecordInput = $env:F355_RECORD_INPUT
$oldAllowIntro = $env:F355_ALLOW_INTRO
$oldDispatch = $env:F355_STATIC_DISPATCH
$oldFast = $env:F355_STATIC_FAST
$oldAudioDiagnostics = $env:F355_AUDIO_DIAGNOSTICS
$oldGameWidescreen = $env:F355_GAME_WIDESCREEN
$oldFileMode = $env:F355_FILE_MODE
$oldFileIndex = $env:F355_FILE_INDEX
$oldFileAudit = $env:F355_FILE_AUDIT
$oldInputMode = $env:F355_INPUT_MODE
$oldInputAudit = $env:F355_INPUT_AUDIT
$oldSaveMode = $env:F355_SAVE_MODE
$oldSaveAudit = $env:F355_SAVE_AUDIT
try {
    $env:F355_SAVE_MODE = $SaveMode
    $env:F355_SAVE_AUDIT = if ($useSaves -and ($FileAudit -or $ProfileName)) { '1' } else { '0' }
    $env:F355_INPUT_MODE = $InputMode
    $env:F355_INPUT_AUDIT = if ($useInput -and $FileAudit) { '1' } else { '0' }
    $env:F355_FILE_MODE = $FileMode
    $env:F355_FILE_INDEX = $fileIndex
    $env:F355_FILE_AUDIT = if ($FileAudit) { '1' } else { '0' }
    $env:F355_GAME_WIDESCREEN = if ($GameWidescreen) { '1' } else { '0' }
    $env:F355_RUNTIME_DIR = $runtimeDir
    $env:F355_TRACE_DIR = if ($Mode -eq 'Trace') { $outputDir } else { '' }
    $env:F355_MAX_FRAMES = [string]$Frames
    $env:F355_COVERAGE_DIR = if ($Mode -eq 'Coverage') { $outputDir } else { '' }
    $env:F355_RUN_DIR = $outputDir
    $env:F355_ORACLE_SUITE = $OracleSuite
    $env:F355_REGION_PLAN = $RegionPlan
    $env:F355_AOT_MODE = $Aot
    $env:F355_AOT_BLOCKS = $AotBlocks
    $env:F355_AOT_UNITS = $AotUnits
    $env:F355_ORACLE_CYCLES = "$OracleCycles"
    $env:F355_STATIC_MODE = $StaticMode
    $env:F355_ORACLE_REPEAT = "$OracleRepeat"
    $env:F355_STATIC_POLICY = $StaticPolicy
    $env:F355_STATIC_START = $StaticStart
    $env:F355_STATIC_LIMIT = "$StaticLimit"
    $env:F355_RTC_SEED = $RtcSeed
    $env:F355_MENU_PLAN = $MenuPlan
    $env:F355_MENU_HANDOFF = [string]$MenuHandoff
    $env:F355_RECORD_INPUT = if ($RecordInput) { '1' } else { '0' }
    $env:F355_ALLOW_INTRO = if ($AllowIntro) { '1' } else { '0' }
    $env:F355_STATIC_DISPATCH = $StaticDispatch
    $env:F355_STATIC_FAST = $StaticFast
    $env:F355_AUDIO_DIAGNOSTICS = if ($AudioDiagnostics) { '1' } else { '0' }
    $windowStyle = if ($Visible) { 'Normal' } else { 'Hidden' }
    $launchedUtc = [DateTime]::UtcNow.ToString('o')
    $process = Start-Process -FilePath $exe -ArgumentList ('"' + $disc + '"') -WorkingDirectory $outputDir -WindowStyle $windowStyle -PassThru
} finally {
    $env:F355_FILE_MODE = $oldFileMode
    $env:F355_FILE_INDEX = $oldFileIndex
    $env:F355_FILE_AUDIT = $oldFileAudit
    $env:F355_INPUT_MODE = $oldInputMode
    $env:F355_INPUT_AUDIT = $oldInputAudit
    $env:F355_SAVE_MODE = $oldSaveMode
    $env:F355_SAVE_AUDIT = $oldSaveAudit
    $env:F355_GAME_WIDESCREEN = $oldGameWidescreen
    $env:F355_RUNTIME_DIR = $oldRuntime
    $env:F355_TRACE_DIR = $oldTrace
    $env:F355_MAX_FRAMES = $oldFrames
    $env:F355_COVERAGE_DIR = $oldCoverage
    $env:F355_RUN_DIR = $oldRun
    $env:F355_ORACLE_SUITE = $oldOracle
    $env:F355_REGION_PLAN = $oldRegion
    $env:F355_AOT_MODE = $oldAot
    $env:F355_AOT_BLOCKS = $oldBlocks
    $env:F355_AOT_UNITS = $oldUnits
    $env:F355_ORACLE_CYCLES = $oldCycles
    $env:F355_STATIC_MODE = $oldStatic
    $env:F355_ORACLE_REPEAT = $oldRepeat
    $env:F355_STATIC_POLICY = $oldPolicy
    $env:F355_STATIC_START = $oldStart
    $env:F355_STATIC_LIMIT = $oldLimit
    $env:F355_RTC_SEED = $oldRtcSeed
    $env:F355_MENU_PLAN = $oldMenu
    $env:F355_MENU_HANDOFF = $oldMenuHandoff
    $env:F355_RECORD_INPUT = $oldRecordInput
    $env:F355_ALLOW_INTRO = $oldAllowIntro
    $env:F355_STATIC_DISPATCH = $oldDispatch
    $env:F355_STATIC_FAST = $oldFast
    $env:F355_AUDIO_DIAGNOSTICS = $oldAudioDiagnostics
}
@{
    mode = $Mode; frame_limit = $Frames; pid = $process.Id; launched_utc = $launchedUtc
    disc = $disc; disc_sha256 = $discHash
    file_mode = $FileMode; file_index_sha256 = $fileHash; file_audit = [bool]$FileAudit
    input_mode = $InputMode; input_audit = [bool]($useInput -and $FileAudit)
    save_mode = $SaveMode; save_audit = [bool]($useSaves -and ($FileAudit -or $ProfileName)); profile_name = $ProfileName
    source_disc_sha256 = $(if ($useFiles) { $usaHash } else { $discHash })
    executable = $exe; executable_sha256 = $executableHash
    launcher_sha256 = $launcherHash
    runtime = $runtimeDir; output = $outputDir; bios = 'Flycast HLE (Reios)'
    cpu = $(if ($Mode -in @('Play', 'Coverage')) { 'SH-4 dynarec' } elseif ($StaticMode -ne 'off') { "SH-4 static pilot $StaticMode, $StaticPolicy policy, ratio 1" } elseif ($Aot -ne 'off') { "SH-4 AOT $Aot with interpreter fallback, ratio 1" } else { 'SH-4 interpreter, ratio 1' })
    vmu_seed = $VmuSeed; initial_vmus = $seedManifest
    flash_seed = $FlashSeed; flash_seed_sha256 = $flashSeedHash
    rtc_seed = $RtcSeed
    static_dispatch = $StaticDispatch
    static_fast = $StaticFast
    audio_diagnostics = [bool]$AudioDiagnostics
    controller_seed = $ControllerSeed
    oracle_suite = $OracleSuite
    region_plan = $RegionPlan
    menu_plan = $MenuPlan
    menu_handoff = $MenuHandoff
    record_input = [bool]$RecordInput
    intro_skip = $(if ($MenuPlan) { 'explicit_plan' } elseif ($StaticMode -ne 'off' -and -not $AllowIntro) { 'automatic' } else { 'off' })
    menu_plan_sha256 = $menuPlanHash
    aot_mode = $Aot
    aot_blocks = $AotBlocks
    aot_units = $AotUnits
    oracle_cycles = $OracleCycles
    static_mode = $StaticMode
    game_widescreen = [bool]$GameWidescreen
    static_policy = $StaticPolicy
    static_start = $StaticStart
    static_limit = $StaticLimit
    static_source_sha256 = $(if ($StaticMode -ne 'off') { $staticBuild.static_source_sha256 } else { $null })
    oracle_repeat = $OracleRepeat
    aot_source = $(if ($Aot -ne 'off') { $built.aot_source } else { $null })
    aot_source_sha256 = $(if ($Aot -ne 'off') { $built.aot_source_sha256 } else { $null })
    aot_manifest_sha256 = $(if ($Aot -ne 'off') { $built.aot_manifest_sha256 } else { $null })
    fp_source_sha256 = $(if ($Aot -ne 'off') { $built.fp_source_sha256 } else { $null })
    fp_upstream = $(if ($Aot -ne 'off') { $built.fp_upstream } else { $null })
    region_plan_sha256 = $regionPlanHash
    oracle_suite_sha256 = $oracleSuiteHash
} | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $outputDir 'run.json') -Encoding utf8
if (-not $PassThru) {
    Write-Output "PID: $($process.Id)"
    Write-Output "Output: $outputDir"
    Write-Output "Runtime: $runtimeDir"
}
if ($Wait) {
    $process.WaitForExit()
    @{ exit_code = $process.ExitCode; ended_utc = [DateTime]::UtcNow.ToString('o') } | ConvertTo-Json | Set-Content -LiteralPath (Join-Path $outputDir 'process-exit.json') -Encoding utf8
    if (-not $PassThru) { Write-Output "Exit code: $($process.ExitCode)" }
    if ($ProfileName) {
        & python -B $profiles publish $ProfileName $outputDir | Write-Host
        if ($LASTEXITCODE) { throw "Save publication failed. The isolated run is at $outputDir" }
    }
}
if ($PassThru) { [pscustomobject]@{ Pid = $process.Id; Output = $outputDir; Runtime = $runtimeDir; ExitCode = $(if ($Wait) { $process.ExitCode } else { $null }) } }
