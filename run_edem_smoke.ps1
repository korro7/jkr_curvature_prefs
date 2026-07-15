[CmdletBinding()]
param(
    [string]$EdemRoot = $env:EDEM_SDK_DIR,
    [string]$CandidateDll,
    [string]$OutputRoot,
    [ValidateRange(1, 2147483647)]
    [int]$TimeoutMs = 60000
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = "Stop"

$repoRoot = [System.IO.Path]::GetFullPath($PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($CandidateDll)) {
    $CandidateDll = Join-Path $repoRoot "x64\Release\jkr_src_2010_10.dll"
}
if ([string]::IsNullOrWhiteSpace($OutputRoot)) {
    $OutputRoot = Join-Path $repoRoot ".verification"
}

function Resolve-Leaf {
    param([string]$Path, [string]$Description)
    if ([string]::IsNullOrWhiteSpace($Path) -or -not (Test-Path -LiteralPath $Path -PathType Leaf)) {
        throw "$Description does not exist: $Path"
    }
    return [System.IO.Path]::GetFullPath((Resolve-Path -LiteralPath $Path).Path)
}

function Resolve-Directory {
    param([string]$Path, [string]$Description)
    if ([string]::IsNullOrWhiteSpace($Path) -or -not (Test-Path -LiteralPath $Path -PathType Container)) {
        throw "$Description does not exist: $Path"
    }
    return [System.IO.Path]::GetFullPath((Resolve-Path -LiteralPath $Path).Path)
}

function Get-Sha256 {
    param([string]$Path)
    return (Get-FileHash -LiteralPath $Path -Algorithm SHA256).Hash
}

function Get-HashRecords {
    param([string[]]$Paths)
    $records = New-Object System.Collections.ArrayList
    foreach ($path in $Paths) {
        [void]$records.Add([ordered]@{
            path = [System.IO.Path]::GetFullPath($path)
            sha256 = Get-Sha256 -Path $path
        })
    }
    return @($records)
}

function Compare-HashRecords {
    param($Before, $After)
    $afterByPath = @{}
    foreach ($record in $After) {
        $afterByPath[$record.path] = $record.sha256
    }
    foreach ($record in $Before) {
        if (-not $afterByPath.ContainsKey($record.path) -or $afterByPath[$record.path] -ne $record.sha256) {
            return $false
        }
    }
    return $Before.Count -eq $After.Count
}

$edemRootPath = Resolve-Directory -Path $EdemRoot -Description "EDEM root"
$edemPathPrefix = $edemRootPath.TrimEnd('\') + '\'

function Get-EdemRootProcesses {
    $matches = New-Object System.Collections.ArrayList
    foreach ($process in Get-Process) {
        $processPath = $null
        try {
            $processPath = $process.Path
        } catch {
            $processPath = $null
        }
        if (-not [string]::IsNullOrWhiteSpace($processPath) -and
            $processPath.StartsWith($edemPathPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
            [void]$matches.Add($process)
        }
    }
    return @($matches)
}

$edemExe = Resolve-Leaf -Path (Join-Path $edemRootPath "bin\edem.exe") -Description "EDEM console executable"
$pluginDirectory = Resolve-Directory -Path (Join-Path $edemRootPath "lib\ContactModels") -Description "EDEM contact-model directory"
$deployedDll = Resolve-Leaf -Path (Join-Path $pluginDirectory "JKR.dll") -Description "deployed JKR DLL"
$deployedPreferences = Resolve-Leaf -Path (Join-Path $pluginDirectory "jkr_prefs.txt") -Description "deployed JKR preferences"
$legacyDll = Join-Path $pluginDirectory "JKR.pre-final-20260715.dll"
$legacyDllExists = Test-Path -LiteralPath $legacyDll -PathType Leaf
$candidatePath = Resolve-Leaf -Path $CandidateDll -Description "candidate JKR DLL"
$candidateSidecar = Resolve-Leaf -Path ([System.IO.Path]::ChangeExtension($candidatePath, ".sha256")) -Description "candidate SHA-256 sidecar"
$sourcePreferences = Resolve-Leaf -Path (Join-Path $repoRoot "jkr_prefs.txt") -Description "repository JKR preferences"
$timeoutRunner = Resolve-Leaf -Path (Join-Path $repoRoot "run_verifier_with_timeout.py") -Description "timeout runner"
$deckValidator = Resolve-Leaf -Path (Join-Path $repoRoot "validate_edem_smoke.py") -Description "EDEM smoke validator"
$edemParent = Split-Path -Parent $edemRootPath
$edemPython = Resolve-Leaf -Path (Join-Path $edemParent "common\python\python3.8\win64\python.exe") -Description "EDEM Python"
$edemPythonPath = Resolve-Directory -Path (Join-Path $edemRootPath "python") -Description "EDEM Python modules"
$systemPythonCommand = Get-Command python.exe -ErrorAction SilentlyContinue
if ($null -eq $systemPythonCommand) {
    $systemPythonCommand = Get-Command python -ErrorAction SilentlyContinue
}
if ($null -eq $systemPythonCommand) {
    throw "Python is required to enforce the EDEM wall-clock timeout."
}
$systemPython = $systemPythonCommand.Source

$recordedCandidateHash = ((Get-Content -Raw -LiteralPath $candidateSidecar) -split '\s+')[0].ToUpperInvariant()
if ($recordedCandidateHash -notmatch '^[0-9A-F]{64}$') {
    throw "Candidate SHA-256 sidecar is malformed: $candidateSidecar"
}
$candidateHash = Get-Sha256 -Path $candidatePath
if ($candidateHash -ne $recordedCandidateHash) {
    throw "Candidate DLL does not match its SHA-256 sidecar."
}

$existingEdemProcesses = @(Get-EdemRootProcesses)
if ($existingEdemProcesses.Count -gt 0) {
    $details = ($existingEdemProcesses | ForEach-Object { "$($_.ProcessName):$($_.Id)" }) -join ", "
    throw "Refusing to replace the plugin while EDEM-root processes are running: $details"
}

$seedFiles = @(
    (Resolve-Leaf -Path (Join-Path $repoRoot "111.dem") -Description "seed 111.dem"),
    (Resolve-Leaf -Path (Join-Path $repoRoot "111.dfg") -Description "seed 111.dfg"),
    (Resolve-Leaf -Path (Join-Path $repoRoot "111.efd") -Description "seed 111.efd"),
    (Resolve-Leaf -Path (Join-Path $repoRoot "111.ess") -Description "seed 111.ess"),
    (Resolve-Leaf -Path (Join-Path $repoRoot "111.ptf") -Description "seed 111.ptf"),
    (Resolve-Leaf -Path (Join-Path $repoRoot "edem_real_contact_verification\111_data\0.h5") -Description "seed timestep 0.h5")
)
$seedHashesBefore = @(Get-HashRecords -Paths $seedFiles)

$outputRootPath = [System.IO.Path]::GetFullPath($OutputRoot)
New-Item -ItemType Directory -Path $outputRootPath -Force | Out-Null
$runId = "edem-smoke-" + (Get-Date).ToUniversalTime().ToString("yyyyMMddTHHmmssfffZ") + "-$PID-" + [Guid]::NewGuid().ToString("N").Substring(0, 8)
$runDirectory = Join-Path $outputRootPath $runId
$runDataDirectory = Join-Path $runDirectory "111_data"
New-Item -ItemType Directory -Path $runDirectory | Out-Null
New-Item -ItemType Directory -Path $runDataDirectory | Out-Null
foreach ($seedFile in $seedFiles[0..4]) {
    Copy-Item -LiteralPath $seedFile -Destination (Join-Path $runDirectory ([System.IO.Path]::GetFileName($seedFile)))
}
Copy-Item -LiteralPath $seedFiles[5] -Destination (Join-Path $runDataDirectory "0.h5")

$runDeck = Join-Path $runDirectory "111.dem"
$solverLog = Join-Path $runDirectory "edem_smoke.log"
$solverStdout = Join-Path $runDirectory "solver.stdout.log"
$solverStderr = Join-Path $runDirectory "solver.stderr.log"
$validationJson = Join-Path $runDirectory "validation.json"
$validationStderr = Join-Path $runDirectory "validation.stderr.log"
$manifestPath = Join-Path $runDirectory "manifest.json"
$backupDirectory = Join-Path ([System.IO.Path]::GetTempPath()) ("jkr_edem_plugin_backup_" + $runId)
New-Item -ItemType Directory -Path $backupDirectory | Out-Null
$backupDll = Join-Path $backupDirectory "JKR.dll"
$backupPreferences = Join-Path $backupDirectory "jkr_prefs.txt"
$backupLegacyDll = Join-Path $backupDirectory "JKR.pre-final-20260715.dll"

$originalDllHash = Get-Sha256 -Path $deployedDll
$originalPreferencesHash = Get-Sha256 -Path $deployedPreferences
$originalLegacyHash = if ($legacyDllExists) { Get-Sha256 -Path $legacyDll } else { $null }
$sourcePreferencesHash = Get-Sha256 -Path $sourcePreferences
$edemExeHash = Get-Sha256 -Path $edemExe
$solverExitCode = $null
$validationExitCode = $null
$deployedCandidateHash = $null
$deployedPreferencesHash = $null
$restoredDllHash = $null
$restoredPreferencesHash = $null
$restoredLegacyHash = $null
$validationReport = $null
$errorMessage = $null
$restoreErrors = New-Object System.Collections.ArrayList
$requiredLogMarkers = [ordered]@{
    simulationWallTime = "Simulation Wall time"
    contactForce       = "calculate surface-geometry contact force"
    timestepConfig     = "CSolverPropertyHandler::perTimestepConfig()"
}
$logChecks = [ordered]@{}
$command = @(
    $edemExe,
    "--console",
    "-i", $runDeck,
    "--rewind",
    "--steps-total", "300",
    "--processors", "1",
    "--engine", "0",
    "--file-logger", $solverLog
)
$startedUtc = (Get-Date).ToUniversalTime().ToString("o")

try {
    Copy-Item -LiteralPath $deployedDll -Destination $backupDll
    Copy-Item -LiteralPath $deployedPreferences -Destination $backupPreferences
    if ($legacyDllExists) {
        Move-Item -LiteralPath $legacyDll -Destination $backupLegacyDll
    }

    Copy-Item -LiteralPath $candidatePath -Destination $deployedDll -Force
    Copy-Item -LiteralPath $sourcePreferences -Destination $deployedPreferences -Force
    $deployedCandidateHash = Get-Sha256 -Path $deployedDll
    $deployedPreferencesHash = Get-Sha256 -Path $deployedPreferences
    if ($deployedCandidateHash -ne $candidateHash) {
        throw "Deployed JKR.dll does not match the candidate DLL."
    }
    if ($deployedPreferencesHash -ne $sourcePreferencesHash) {
        throw "Deployed preferences do not match the repository preferences."
    }
    if ($legacyDllExists -and (Test-Path -LiteralPath $legacyDll)) {
        throw "The legacy JKR DLL remained inside the plugin scan directory."
    }

    $previousErrorAction = $ErrorActionPreference
    try {
        $ErrorActionPreference = "Continue"
        & $systemPython $timeoutRunner --timeout-ms $TimeoutMs -- $edemExe --console -i $runDeck --rewind --steps-total 300 --processors 1 --engine 0 --file-logger $solverLog 1> $solverStdout 2> $solverStderr
        $solverExitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previousErrorAction
    }
    if ($solverExitCode -ne 0) {
        throw "EDEM solver exited with code $solverExitCode."
    }
    if (-not (Test-Path -LiteralPath $solverLog -PathType Leaf) -or (Get-Item -LiteralPath $solverLog).Length -eq 0) {
        throw "EDEM did not create a non-empty solver log."
    }

    $solverLogText = Get-Content -Raw -LiteralPath $solverLog
    foreach ($entry in $requiredLogMarkers.GetEnumerator()) {
        $present = $solverLogText.Contains([string]$entry.Value)
        $logChecks[$entry.Key] = $present
        if (-not $present) {
            throw "EDEM solver log is missing required marker: $($entry.Value)"
        }
    }
    $forbiddenLogPattern = '(?i)(^|\W)(error|fatal|exception|nan|inf(?:inity)?)(\W|$)|failed to|unable to|license[^\r\n]*(fail|denied)'
    $logChecks["forbiddenPatternAbsent"] = $solverLogText -notmatch $forbiddenLogPattern
    if (-not $logChecks["forbiddenPatternAbsent"]) {
        throw "EDEM solver log contains an error, non-finite value, or license failure marker."
    }

    $previousPythonPath = $env:PYTHONPATH
    $previousNoBytecode = $env:PYTHONDONTWRITEBYTECODE
    $previousErrorAction = $ErrorActionPreference
    try {
        $env:PYTHONPATH = $edemPythonPath
        $env:PYTHONDONTWRITEBYTECODE = "1"
        $ErrorActionPreference = "Continue"
        & $edemPython $deckValidator $runDeck 1> $validationJson 2> $validationStderr
        $validationExitCode = $LASTEXITCODE
    } finally {
        $ErrorActionPreference = $previousErrorAction
        if ($null -eq $previousPythonPath) { Remove-Item Env:PYTHONPATH -ErrorAction SilentlyContinue } else { $env:PYTHONPATH = $previousPythonPath }
        if ($null -eq $previousNoBytecode) { Remove-Item Env:PYTHONDONTWRITEBYTECODE -ErrorAction SilentlyContinue } else { $env:PYTHONDONTWRITEBYTECODE = $previousNoBytecode }
    }
    if ($validationExitCode -ne 0) {
        throw "EDEMpy JKR output validation exited with code $validationExitCode."
    }
    $validationReport = Get-Content -Raw -LiteralPath $validationJson | ConvertFrom-Json
} catch {
    $errorMessage = $_.Exception.Message
} finally {
    foreach ($process in @(Get-EdemRootProcesses)) {
        try {
            $process.Kill()
            [void]$process.WaitForExit(5000)
        } catch {
            [void]$restoreErrors.Add("Unable to stop EDEM process $($process.Id): $($_.Exception.Message)")
        }
    }

    try {
        if (Test-Path -LiteralPath $backupDll -PathType Leaf) {
            Copy-Item -LiteralPath $backupDll -Destination $deployedDll -Force
        }
        if (Test-Path -LiteralPath $backupPreferences -PathType Leaf) {
            Copy-Item -LiteralPath $backupPreferences -Destination $deployedPreferences -Force
        }
        if ($legacyDllExists -and (Test-Path -LiteralPath $backupLegacyDll -PathType Leaf)) {
            Copy-Item -LiteralPath $backupLegacyDll -Destination $legacyDll -Force
        }
    } catch {
        [void]$restoreErrors.Add("Plugin restoration failed: $($_.Exception.Message)")
    }

    try {
        $restoredDllHash = Get-Sha256 -Path $deployedDll
        $restoredPreferencesHash = Get-Sha256 -Path $deployedPreferences
        if ($restoredDllHash -ne $originalDllHash) {
            [void]$restoreErrors.Add("Restored JKR.dll hash differs from the pre-smoke hash.")
        }
        if ($restoredPreferencesHash -ne $originalPreferencesHash) {
            [void]$restoreErrors.Add("Restored jkr_prefs.txt hash differs from the pre-smoke hash.")
        }
        if ($legacyDllExists) {
            $restoredLegacyHash = Get-Sha256 -Path $legacyDll
            if ($restoredLegacyHash -ne $originalLegacyHash) {
                [void]$restoreErrors.Add("Restored legacy JKR DLL hash differs from the pre-smoke hash.")
            }
        }
    } catch {
        [void]$restoreErrors.Add("Unable to verify restored plugin hashes: $($_.Exception.Message)")
    }
}

$seedHashesAfter = @(Get-HashRecords -Paths $seedFiles)
$seedInputsUnchanged = Compare-HashRecords -Before $seedHashesBefore -After $seedHashesAfter
if (-not $seedInputsUnchanged) {
    [void]$restoreErrors.Add("Repository seed inputs changed during the isolated smoke run.")
}
if ($restoreErrors.Count -gt 0) {
    $restoreText = @($restoreErrors) -join " | "
    if ([string]::IsNullOrWhiteSpace($errorMessage)) {
        $errorMessage = $restoreText
    } else {
        $errorMessage = $errorMessage + " | " + $restoreText
    }
}

$status = if ([string]::IsNullOrWhiteSpace($errorMessage) -and $solverExitCode -eq 0 -and $validationExitCode -eq 0) { "PASS" } else { "FAIL" }
$manifest = [ordered]@{
    schemaVersion             = 1
    runId                     = $runId
    status                    = $status
    startedUtc                = $startedUtc
    finishedUtc               = (Get-Date).ToUniversalTime().ToString("o")
    runDirectory              = [System.IO.Path]::GetFullPath($runDirectory)
    command                   = @($command)
    timeoutMs                 = $TimeoutMs
    solverExitCode            = $solverExitCode
    validationExitCode        = $validationExitCode
    edemExe                   = $edemExe
    edemExeSha256             = $edemExeHash
    candidateDll              = $candidatePath
    candidateDllSha256        = $candidateHash
    candidateSidecarSha256    = $recordedCandidateHash
    deployedCandidateSha256   = $deployedCandidateHash
    sourcePreferencesSha256   = $sourcePreferencesHash
    deployedPreferencesSha256 = $deployedPreferencesHash
    pluginBackupDirectory     = [System.IO.Path]::GetFullPath($backupDirectory)
    originalDllSha256         = $originalDllHash
    restoredDllSha256         = $restoredDllHash
    originalPreferencesSha256 = $originalPreferencesHash
    restoredPreferencesSha256 = $restoredPreferencesHash
    originalLegacyDllSha256   = $originalLegacyHash
    restoredLegacyDllSha256   = $restoredLegacyHash
    seedInputsUnchanged       = $seedInputsUnchanged
    seedHashesBefore          = @($seedHashesBefore)
    seedHashesAfter           = @($seedHashesAfter)
    logChecks                 = $logChecks
    validation                = $validationReport
    error                     = $errorMessage
}
$utf8NoBom = New-Object System.Text.UTF8Encoding($false)
[System.IO.File]::WriteAllText($manifestPath, (($manifest | ConvertTo-Json -Depth 8) + "`n"), $utf8NoBom)

Write-Host "EDEM smoke verification: $status"
Write-Host "Manifest: $manifestPath"
Write-Host "Candidate DLL SHA256: $candidateHash"
Write-Host "Restored DLL SHA256: $restoredDllHash"
if ($status -ne "PASS") {
    Write-Error $errorMessage -ErrorAction Continue
    exit 1
}
exit 0
