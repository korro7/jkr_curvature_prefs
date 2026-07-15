[CmdletBinding()]
param(
    [string]$EdemSdkDir = $env:EDEM_SDK_DIR,
    [string]$VerificationRoot,
    [string]$VcVarsAll,
    [ValidateRange(1, 2147483647)]
    [int]$VerifierTimeoutMs = 30000
)

Set-StrictMode -Version 2.0
$ErrorActionPreference = "Stop"

$repoRoot = [System.IO.Path]::GetFullPath($PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($VerificationRoot)) {
    $VerificationRoot = Join-Path $repoRoot ".verification"
}
$VerificationRoot = [System.IO.Path]::GetFullPath($VerificationRoot)

function Resolve-ExistingDirectory {
    param(
        [string]$Path,
        [string]$Description
    )

    if ([string]::IsNullOrWhiteSpace($Path) -or -not (Test-Path -LiteralPath $Path -PathType Container)) {
        throw "$Description does not exist: $Path"
    }
    return [System.IO.Path]::GetFullPath((Resolve-Path -LiteralPath $Path).Path)
}

function Resolve-VcVarsAll {
    param([string]$RequestedPath)

    $candidates = New-Object System.Collections.Generic.List[string]
    if (-not [string]::IsNullOrWhiteSpace($RequestedPath)) {
        $candidates.Add($RequestedPath)
    }
    if (-not [string]::IsNullOrWhiteSpace($env:VS140COMNTOOLS)) {
        $candidates.Add((Join-Path $env:VS140COMNTOOLS "..\..\VC\vcvarsall.bat"))
    }
    if (-not [string]::IsNullOrWhiteSpace(${env:ProgramFiles(x86)})) {
        $candidates.Add((Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio 14.0\VC\vcvarsall.bat"))
    }
    if (-not [string]::IsNullOrWhiteSpace($env:ProgramFiles)) {
        $candidates.Add((Join-Path $env:ProgramFiles "Microsoft Visual Studio 14.0\VC\vcvarsall.bat"))
    }

    foreach ($candidate in $candidates) {
        if (Test-Path -LiteralPath $candidate -PathType Leaf) {
            return [System.IO.Path]::GetFullPath((Resolve-Path -LiteralPath $candidate).Path)
        }
    }

    throw "Visual Studio vcvarsall.bat was not found. Pass -VcVarsAll or install the VS2015 C++ tools."
}

function ConvertTo-ProcessArgument {
    param([AllowEmptyString()][string]$Value)

    if ($Value.Length -eq 0) {
        return '""'
    }
    if ($Value -notmatch '[\s"]') {
        return $Value
    }

    $escaped = $Value -replace '(\\*)"', '$1$1\"'
    $escaped = $escaped -replace '(\\+)$', '$1$1'
    return '"' + $escaped + '"'
}

function Write-Utf8NoBom {
    param(
        [string]$Path,
        [AllowEmptyString()][string]$Content
    )

    $encoding = New-Object System.Text.UTF8Encoding($false)
    [System.IO.File]::WriteAllText($Path, $Content, $encoding)
}

function Write-BatchFile {
    param(
        [string]$Path,
        [string[]]$Lines
    )

    Write-Utf8NoBom -Path $Path -Content (($Lines -join "`r`n") + "`r`n")
}

$commands = New-Object System.Collections.ArrayList

function Invoke-LoggedProcess {
    param(
        [string]$Name,
        [string]$FilePath,
        [string[]]$Arguments,
        [string]$WorkingDirectory,
        [string]$StdoutLog,
        [string]$StderrLog,
        [string]$RawArguments
    )

    $argumentText = if ($PSBoundParameters.ContainsKey("RawArguments")) {
        $RawArguments
    } else {
        (($Arguments | ForEach-Object { ConvertTo-ProcessArgument $_ }) -join " ")
    }
    $displayCommand = (ConvertTo-ProcessArgument $FilePath) + " " + $argumentText
    $startedUtc = (Get-Date).ToUniversalTime().ToString("o")

    $startInfo = New-Object System.Diagnostics.ProcessStartInfo
    $startInfo.FileName = $FilePath
    $startInfo.Arguments = $argumentText
    $startInfo.WorkingDirectory = $WorkingDirectory
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true

    $process = New-Object System.Diagnostics.Process
    $process.StartInfo = $startInfo
    if (-not $process.Start()) {
        throw "Unable to start command: $displayCommand"
    }

    $stdoutTask = $process.StandardOutput.ReadToEndAsync()
    $stderrTask = $process.StandardError.ReadToEndAsync()
    $process.WaitForExit()
    $stdout = $stdoutTask.Result
    $stderr = $stderrTask.Result
    $exitCode = $process.ExitCode
    $process.Dispose()

    Write-Utf8NoBom -Path $StdoutLog -Content $stdout
    Write-Utf8NoBom -Path $StderrLog -Content $stderr

    $record = [ordered]@{
        name        = $Name
        command     = $displayCommand
        startedUtc  = $startedUtc
        finishedUtc = (Get-Date).ToUniversalTime().ToString("o")
        exitCode    = $exitCode
        stdoutLog   = [System.IO.Path]::GetFullPath($StdoutLog)
        stderrLog   = [System.IO.Path]::GetFullPath($StderrLog)
    }
    [void]$commands.Add($record)

    return [pscustomobject]@{
        ExitCode = $exitCode
        Stdout   = $stdout
        Stderr   = $stderr
    }
}

function Invoke-LoggedBatch {
    param(
        [string]$Name,
        [string]$BatchPath,
        [string]$WorkingDirectory,
        [string]$StdoutLog,
        [string]$StderrLog
    )

    $commandInterpreter = if ([string]::IsNullOrWhiteSpace($env:ComSpec)) { "cmd.exe" } else { $env:ComSpec }
    $rawArguments = '/d /s /c ""{0}""' -f $BatchPath
    return Invoke-LoggedProcess `
        -Name $Name `
        -FilePath $commandInterpreter `
        -WorkingDirectory $WorkingDirectory `
        -StdoutLog $StdoutLog `
        -StderrLog $StderrLog `
        -RawArguments $rawArguments
}

$sdkPath = Resolve-ExistingDirectory -Path $EdemSdkDir -Description "EDEM SDK root"
$contactModelHeaders = Join-Path $sdkPath "src\Api\ContactModels"
if (-not (Test-Path -LiteralPath $contactModelHeaders -PathType Container)) {
    throw "EDEM SDK root does not contain src\Api\ContactModels: $sdkPath"
}

$vcVarsPath = Resolve-VcVarsAll -RequestedPath $VcVarsAll
$pythonCommand = Get-Command python.exe -ErrorAction SilentlyContinue
if ($null -eq $pythonCommand) {
    $pythonCommand = Get-Command python -ErrorAction SilentlyContinue
}
if ($null -eq $pythonCommand) {
    throw "python.exe is required to run run_verifier_with_timeout.py."
}
$pythonPath = $pythonCommand.Source

$buildScript = Join-Path $repoRoot "vs_compile_jkr.bat"
$timeoutRunner = Join-Path $repoRoot "run_verifier_with_timeout.py"
$preferenceFile = Join-Path $repoRoot "jkr_prefs.txt"
foreach ($requiredFile in @($buildScript, $timeoutRunner, $preferenceFile)) {
    if (-not (Test-Path -LiteralPath $requiredFile -PathType Leaf)) {
        throw "Required pipeline input does not exist: $requiredFile"
    }
}

New-Item -ItemType Directory -Path $VerificationRoot -Force | Out-Null
$runId = (Get-Date).ToUniversalTime().ToString("yyyyMMddTHHmmssfffZ") + "-$PID-" + [Guid]::NewGuid().ToString("N").Substring(0, 8)
$runDirectory = Join-Path $VerificationRoot $runId
$buildDirectory = Join-Path $runDirectory "plugin"
$verifierDirectory = Join-Path $runDirectory "verifiers"
$logDirectory = Join-Path $runDirectory "logs"
$scriptDirectory = Join-Path $runDirectory "commands"
foreach ($directory in @($runDirectory, $buildDirectory, $verifierDirectory, $logDirectory, $scriptDirectory)) {
    New-Item -ItemType Directory -Path $directory | Out-Null
}

$manifestPath = Join-Path $runDirectory "manifest.json"
$dllPath = Join-Path $buildDirectory "jkr_src_2010_10.dll"
$startedUtc = (Get-Date).ToUniversalTime().ToString("o")
$pipelineExitCode = 0
$pipelineError = $null
$compilerPath = $null
$compilerVersion = $null
$verifierResults = New-Object System.Collections.ArrayList

$gitCommit = "unknown"
$gitDirty = $true
try {
    $commitOutput = & git.exe -C $repoRoot rev-parse HEAD 2>$null
    if ($LASTEXITCODE -eq 0) {
        $gitCommit = ($commitOutput | Select-Object -First 1).Trim()
    }
    $statusOutput = & git.exe -C $repoRoot status --porcelain --untracked-files=all 2>$null
    if ($LASTEXITCODE -eq 0) {
        $gitDirty = @($statusOutput).Count -gt 0
    }
} catch {
    # Git metadata remains explicit but unknown if git is unavailable.
}

try {
    $toolchainBatch = Join-Path $scriptDirectory "toolchain.cmd"
    Write-BatchFile -Path $toolchainBatch -Lines @(
        "@echo off",
        "setlocal",
        ('call "{0}" amd64 >nul' -f $vcVarsPath),
        "if errorlevel 1 exit /b %errorlevel%",
        "where cl.exe",
        "if errorlevel 1 exit /b %errorlevel%",
        "cl.exe 2>&1",
        "exit /b 0"
    )
    $toolchainResult = Invoke-LoggedBatch `
        -Name "toolchain-probe" `
        -BatchPath $toolchainBatch `
        -WorkingDirectory $runDirectory `
        -StdoutLog (Join-Path $logDirectory "toolchain.stdout.log") `
        -StderrLog (Join-Path $logDirectory "toolchain.stderr.log")
    if ($toolchainResult.ExitCode -ne 0) {
        $pipelineExitCode = $toolchainResult.ExitCode
        throw "Visual C++ toolchain probe failed with exit code $($toolchainResult.ExitCode)."
    }
    $compilerPathMatch = [regex]::Match($toolchainResult.Stdout, '(?im)^[A-Z]:\\[^\r\n]*\\cl\.exe\s*$')
    if ($compilerPathMatch.Success) {
        $compilerPath = $compilerPathMatch.Value.Trim()
    }
    $compilerVersionMatch = [regex]::Match($toolchainResult.Stdout, '\b\d{2}\.\d{2}\.\d+(?:\.\d+)?\b')
    if ($compilerVersionMatch.Success) {
        $compilerVersion = $compilerVersionMatch.Value.Trim()
    }

    $pluginBuildBatch = Join-Path $scriptDirectory "clean_build_plugin.cmd"
    Write-BatchFile -Path $pluginBuildBatch -Lines @(
        "@echo off",
        "setlocal",
        ('call "{0}" amd64 >nul' -f $vcVarsPath),
        "if errorlevel 1 exit /b %errorlevel%",
        ('set "EDEM_SDK_DIR={0}"' -f $sdkPath),
        ('set "JKR_OUTPUT_DIR={0}"' -f $buildDirectory),
        'set "JKR_DLL_NAME=jkr_src_2010_10.dll"',
        ('call "{0}"' -f $buildScript),
        "exit /b %errorlevel%"
    )
    $buildResult = Invoke-LoggedBatch `
        -Name "clean-build-plugin" `
        -BatchPath $pluginBuildBatch `
        -WorkingDirectory $buildDirectory `
        -StdoutLog (Join-Path $logDirectory "clean-build-plugin.stdout.log") `
        -StderrLog (Join-Path $logDirectory "clean-build-plugin.stderr.log")
    if ($buildResult.ExitCode -ne 0) {
        $pipelineExitCode = $buildResult.ExitCode
        throw "Clean plugin build failed with exit code $($buildResult.ExitCode)."
    }
    if (-not (Test-Path -LiteralPath $dllPath -PathType Leaf)) {
        $pipelineExitCode = 1
        throw "Build returned success but the isolated DLL was not created: $dllPath"
    }

    $verifierDefinitions = @(
        [ordered]@{
            id     = "final"
            source = "verify_final_jkr.cpp"
            exe    = "verify_final_jkr.exe"
        },
        [ordered]@{
            id     = "contact_radius"
            source = "verify_contact_radius.cpp"
            exe    = "verify_contact_radius.exe"
        },
        [ordered]@{
            id     = "plugin_configuration"
            source = "verify_jkr_setup.cpp"
            exe    = "verify_plugin_configuration.exe"
        }
    )

    foreach ($definition in $verifierDefinitions) {
        $sourcePath = Join-Path $repoRoot $definition.source
        if (-not (Test-Path -LiteralPath $sourcePath -PathType Leaf)) {
            $pipelineExitCode = 1
            throw "Verifier source does not exist: $sourcePath"
        }

        $exePath = Join-Path $verifierDirectory $definition.exe
        $objectPath = Join-Path $verifierDirectory ($definition.id + ".obj")
        $compileBatch = Join-Path $scriptDirectory ("compile_" + $definition.id + ".cmd")
        Write-BatchFile -Path $compileBatch -Lines @(
            "@echo off",
            "setlocal",
            ('call "{0}" amd64 >nul' -f $vcVarsPath),
            "if errorlevel 1 exit /b %errorlevel%",
            ('pushd "{0}"' -f $verifierDirectory),
            ('cl.exe /nologo /EHsc /O2 /MD /GR /DWIN32 /D_CRT_SECURE_NO_WARNINGS /I"{0}\src\Api\ContactModels" /I"{0}\src\Api\Core" /I"{0}\src\Misc" /I"{0}\src\Api\Help" /Fo"{1}" /Fe"{2}" "{3}"' -f $sdkPath, $objectPath, $exePath, $sourcePath),
            "set BUILD_RESULT=%errorlevel%",
            "popd",
            "exit /b %BUILD_RESULT%"
        )
        $compileResult = Invoke-LoggedBatch `
            -Name ("compile-" + $definition.id) `
            -BatchPath $compileBatch `
            -WorkingDirectory $verifierDirectory `
            -StdoutLog (Join-Path $logDirectory ("compile-" + $definition.id + ".stdout.log")) `
            -StderrLog (Join-Path $logDirectory ("compile-" + $definition.id + ".stderr.log"))
        if ($compileResult.ExitCode -ne 0) {
            $pipelineExitCode = $compileResult.ExitCode
            throw "Verifier compilation failed for $($definition.id) with exit code $($compileResult.ExitCode)."
        }
        if (-not (Test-Path -LiteralPath $exePath -PathType Leaf)) {
            $pipelineExitCode = 1
            throw "Compiler returned success but verifier was not created: $exePath"
        }
        $definition["path"] = $exePath
    }

    foreach ($definition in $verifierDefinitions) {
        $verifyResult = Invoke-LoggedProcess `
            -Name ("verify-" + $definition.id) `
            -FilePath $pythonPath `
            -Arguments @(
                $timeoutRunner,
                "--timeout-ms",
                $VerifierTimeoutMs.ToString(),
                "--",
                $definition.path,
                $dllPath,
                $preferenceFile
            ) `
            -WorkingDirectory $runDirectory `
            -StdoutLog (Join-Path $logDirectory ("verify-" + $definition.id + ".stdout.log")) `
            -StderrLog (Join-Path $logDirectory ("verify-" + $definition.id + ".stderr.log"))

        $verifierStatus = if ($verifyResult.ExitCode -eq 0) { "PASS" } else { "FAIL" }
        [void]$verifierResults.Add([ordered]@{
            id       = $definition.id
            path     = [System.IO.Path]::GetFullPath($definition.path)
            exitCode = $verifyResult.ExitCode
            status   = $verifierStatus
        })
        if ($verifyResult.ExitCode -ne 0 -and $pipelineExitCode -eq 0) {
            $pipelineExitCode = $verifyResult.ExitCode
        }
    }
} catch {
    $pipelineError = $_.Exception.Message
    if ($pipelineExitCode -eq 0) {
        $pipelineExitCode = 1
    }
} finally {
    $dllSize = $null
    $dllSha256 = $null
    if (Test-Path -LiteralPath $dllPath -PathType Leaf) {
        $dllItem = Get-Item -LiteralPath $dllPath
        $dllSize = $dllItem.Length
        $dllSha256 = (Get-FileHash -LiteralPath $dllPath -Algorithm SHA256).Hash
    }

    $manifest = [ordered]@{
        schemaVersion = 1
        runId         = $runId
        status        = if ($pipelineExitCode -eq 0) { "PASS" } else { "FAIL" }
        exitCode      = $pipelineExitCode
        startedUtc    = $startedUtc
        finishedUtc   = (Get-Date).ToUniversalTime().ToString("o")
        runDirectory  = [System.IO.Path]::GetFullPath($runDirectory)
        gitCommit     = $gitCommit
        gitDirty      = $gitDirty
        sdkPath       = $sdkPath
        toolchain     = [ordered]@{
            architecture    = "x64"
            vcVarsAll       = $vcVarsPath
            compilerPath    = $compilerPath
            compilerVersion = $compilerVersion
        }
        dllPath       = [System.IO.Path]::GetFullPath($dllPath)
        dllSize       = $dllSize
        dllSha256     = $dllSha256
        verifierTimeoutMs = $VerifierTimeoutMs
        verifiers     = @($verifierResults)
        commands      = @($commands)
        error         = $pipelineError
    }
    Write-Utf8NoBom -Path $manifestPath -Content (($manifest | ConvertTo-Json -Depth 8) + "`n")
}

$statusText = if ($pipelineExitCode -eq 0) { "PASS" } else { "FAIL" }
Write-Host "Verification pipeline: $statusText"
Write-Host "Manifest: $manifestPath"
if (Test-Path -LiteralPath $dllPath -PathType Leaf) {
    Write-Host "DLL SHA256: $((Get-FileHash -LiteralPath $dllPath -Algorithm SHA256).Hash)"
}
if (-not [string]::IsNullOrWhiteSpace($pipelineError)) {
    Write-Error $pipelineError -ErrorAction Continue
}
exit $pipelineExitCode
