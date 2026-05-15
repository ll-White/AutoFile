param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29412,
    [int]$TimeoutSeconds = 45
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase10_checksum_fail_$RunId"
$LogRoot = Join-Path $RunRoot "logs"
$ServerExe = Join-Path $ProjectRoot "FileAutoServer\bin\FileAutoServer.exe"
$ClientExe = Join-Path $ProjectRoot "FileAutoClient\bin\FileAutoClient.exe"

if ([string]::IsNullOrWhiteSpace($DbHost) -or
    [string]::IsNullOrWhiteSpace($DbUser) -or
    [string]::IsNullOrWhiteSpace($DbName)) {
    throw "Database options are required. Use -DbHost/-DbUser/-DbName or FILEAUTO_DB_* environment variables."
}
if ([string]::IsNullOrWhiteSpace($DbPort)) {
    $DbPort = "3306"
}
if (-not (Test-Path $ServerExe)) {
    throw "FileAutoServer.exe not found: $ServerExe"
}
if (-not (Test-Path $ClientExe)) {
    throw "FileAutoClient.exe not found: $ClientExe"
}

$Mysql = (Get-Command mysql -ErrorAction Stop).Source
$Processes = New-Object System.Collections.Generic.List[System.Diagnostics.Process]

function Quote-Arg {
    param([string]$Value)
    if ($null -eq $Value) {
        return '""'
    }
    return '"' + ($Value -replace '\\', '\\' -replace '"', '\"') + '"'
}

function Start-CapturedProcess {
    param(
        [string]$FilePath,
        [string[]]$Arguments,
        [string]$WorkingDirectory,
        [string]$StdOutPath,
        [string]$StdErrPath,
        [hashtable]$Environment = @{}
    )

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FilePath
    $psi.Arguments = ($Arguments | ForEach-Object { Quote-Arg $_ }) -join " "
    $psi.WorkingDirectory = $WorkingDirectory
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true
    foreach ($key in $Environment.Keys) {
        $psi.EnvironmentVariables[$key] = [string]$Environment[$key]
    }

    $process = New-Object System.Diagnostics.Process
    $process.StartInfo = $psi
    [void]$process.Start()
    $process.BeginOutputReadLine()
    $process.BeginErrorReadLine()
    Register-ObjectEvent -InputObject $process -EventName OutputDataReceived -Action {
        if ($EventArgs.Data) {
            Add-Content -LiteralPath $Event.MessageData -Value $EventArgs.Data -Encoding UTF8
        }
    } -MessageData $StdOutPath | Out-Null
    Register-ObjectEvent -InputObject $process -EventName ErrorDataReceived -Action {
        if ($EventArgs.Data) {
            Add-Content -LiteralPath $Event.MessageData -Value $EventArgs.Data -Encoding UTF8
        }
    } -MessageData $StdErrPath | Out-Null
    $Processes.Add($process)
    return $process
}

function Invoke-Mysql {
    param([string]$Sql)

    $args = @(
        "--host=$DbHost",
        "--port=$DbPort",
        "--user=$DbUser",
        "--batch",
        "--raw",
        "--skip-column-names",
        $DbName,
        "-e",
        $Sql
    )
    $previousMysqlPwd = $env:MYSQL_PWD
    if (-not [string]::IsNullOrEmpty($DbPassword)) {
        $env:MYSQL_PWD = $DbPassword
    }
    try {
        & $Mysql @args
        if ($LASTEXITCODE -ne 0) {
            throw "mysql query failed: $Sql"
        }
    }
    finally {
        if ($null -eq $previousMysqlPwd) {
            Remove-Item Env:\MYSQL_PWD -ErrorAction SilentlyContinue
        } else {
            $env:MYSQL_PWD = $previousMysqlPwd
        }
    }
}

function Wait-Until {
    param(
        [scriptblock]$Condition,
        [int]$TimeoutSec,
        [string]$Description
    )

    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        if (& $Condition) {
            return
        }
        Start-Sleep -Seconds 1
    }
    throw "Timeout waiting for $Description"
}

function New-DemoFile {
    param(
        [string]$Path,
        [int]$Size
    )

    $bytes = New-Object byte[] $Size
    for ($i = 0; $i -lt $Size; ++$i) {
        $bytes[$i] = [byte](65 + ($i % 26))
    }
    [System.IO.File]::WriteAllBytes($Path, $bytes)
}

function Get-LatestTransferLine {
    param(
        [string]$SourceNode,
        [string]$TargetNode,
        [string]$FileName
    )

    $sql = @"
SELECT transfer_id, status, error_message
FROM ft_transfer_task
WHERE source_node_id='$SourceNode'
  AND target_node_id='$TargetNode'
  AND file_name='$FileName'
ORDER BY id DESC
LIMIT 1;
"@
    $result = Invoke-Mysql $sql
    if ($result) {
        return [string]$result
    }
    return ""
}

function Get-LatestCacheLine {
    param([string]$TransferId)

    $sql = @"
SELECT status
FROM ft_server_cache_file
WHERE transfer_id='$TransferId'
ORDER BY id DESC
LIMIT 1;
"@
    $result = Invoke-Mysql $sql
    if ($result) {
        return [string]$result
    }
    return ""
}

function Invoke-Scenario {
    param(
        [string]$Name,
        [string]$TransferMode,
        [string]$ExpectedError
    )

    $scenarioRoot = Join-Path $RunRoot $Name
    $sourceNode = "phase10-$Name-src-$RunId"
    $targetNode = "phase10-$Name-tgt-$RunId"
    $fileName = "phase10-$Name-$RunId.txt"
    $sourcePath = Join-Path $scenarioRoot $fileName
    $targetPath = Join-Path $scenarioRoot "received-$fileName"
    New-Item -ItemType Directory -Force -Path $scenarioRoot | Out-Null
    New-DemoFile -Path $sourcePath -Size 4096
    Remove-Item -LiteralPath $targetPath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath "$targetPath.part" -Force -ErrorAction SilentlyContinue

    $clientEnv = @{
        "FILEAUTO_BROWSE_ROOTS" = $scenarioRoot
    }
    $sourceClientEnv = [hashtable]$clientEnv.Clone()
    $sourceClientEnv["FILEAUTO_TEST_CHECKSUM_FAIL"] = "1"

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$targetNode", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $scenarioRoot `
        -StdOutPath (Join-Path $LogRoot "$Name-target.out") `
        -StdErrPath (Join-Path $LogRoot "$Name-target.err") `
        -Environment $clientEnv | Out-Null

    Start-Sleep -Seconds 2

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$sourceNode", "--target-node=$targetNode", "--auto-transfer", "--transfer-source=$sourcePath", "--transfer-target-path=$targetPath", "--transfer-mode=$TransferMode", "--transfer-chunk-size=1024", "--auto-transfer-delay-ms=1500", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $scenarioRoot `
        -StdOutPath (Join-Path $LogRoot "$Name-source.out") `
        -StdErrPath (Join-Path $LogRoot "$Name-source.err") `
        -Environment $sourceClientEnv | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "$Name checksum failure" -Condition {
        $line = Get-LatestTransferLine -SourceNode $sourceNode -TargetNode $targetNode -FileName $fileName
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        return $fields.Count -ge 3 -and $fields[1] -eq "FAILED" -and $fields[2] -like "*$ExpectedError*"
    }

    $finalLine = Get-LatestTransferLine -SourceNode $sourceNode -TargetNode $targetNode -FileName $fileName
    $finalFields = $finalLine -split "`t"
    if ($TransferMode -eq "SERVER_CACHE") {
        $cacheLine = Get-LatestCacheLine -TransferId $finalFields[0]
        $cacheFields = $cacheLine -split "`t"
        if ($cacheFields.Count -lt 1 -or $cacheFields[0] -ne "FAILED") {
            throw "Unexpected cache line for $Name transfer_id=$($finalFields[0]): $cacheLine"
        }
        Write-Host "$Name`t$finalLine`tcache=$cacheLine"
    } else {
        Write-Host "$Name`t$finalLine"
    }
}

try {
    New-Item -ItemType Directory -Force -Path $RunRoot, $LogRoot | Out-Null

    $serverArgs = @(
        "--port=$ServerPort",
        "--db-host=$DbHost",
        "--db-port=$DbPort",
        "--db-user=$DbUser",
        "--db-name=$DbName",
        "--retry-scan-sec=1",
        "--retry-timeout-sec=1",
        "--retry-max-count=2",
        "--retry-batch-limit=16",
        "--cache-cleanup-sec=30"
    )
    if (-not [string]::IsNullOrEmpty($DbPassword)) {
        $serverArgs += "--db-password=$DbPassword"
    }

    Start-CapturedProcess `
        -FilePath $ServerExe `
        -Arguments $serverArgs `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "server.out") `
        -StdErrPath (Join-Path $LogRoot "server.err") | Out-Null

    Start-Sleep -Seconds 3

    Invoke-Scenario -Name "relay-checksum-fail" -TransferMode "RELAY" -ExpectedError "checksum mismatch"
    Invoke-Scenario -Name "cache-upload-checksum-fail" -TransferMode "SERVER_CACHE" -ExpectedError "checksum mismatch"

    Write-Host "Phase 10 checksum failure verification passed. Logs: $LogRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
