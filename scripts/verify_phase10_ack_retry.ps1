param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29410,
    [int]$AckProtocolVersion = 1,
    [int]$TimeoutSeconds = 45
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase10_ack_retry_$RunId"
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
SELECT t.transfer_id, t.status, t.error_message, c.state, c.retry_count
FROM ft_transfer_task t
LEFT JOIN ft_transfer_chunk c ON c.transfer_id=t.transfer_id AND c.chunk_index=0
WHERE t.source_node_id='$SourceNode'
  AND t.target_node_id='$TargetNode'
  AND t.file_name='$FileName'
ORDER BY t.id DESC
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
        [string]$TargetExtraFlag,
        [string]$ExpectedStatus,
        [int]$ExpectedMinRetryCount,
        [hashtable]$ExtraTargetEnvironment = @{},
        [string]$ExpectedAckCommandLogMessage = "",
        [string]$ExpectedAckTransport = ""
    )

    $expectedPayloadFormat = "header_json_envelope"
    if ($AckProtocolVersion -ge 2) {
        $expectedPayloadFormat = "structured_payload_v2"
    }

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
    foreach ($key in $ExtraTargetEnvironment.Keys) {
        $clientEnv[$key] = [string]$ExtraTargetEnvironment[$key]
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$targetNode", "--no-demo-transfer", "--no-repo-demo-flow", $TargetExtraFlag) `
        -WorkingDirectory $scenarioRoot `
        -StdOutPath (Join-Path $LogRoot "$Name-target.out") `
        -StdErrPath (Join-Path $LogRoot "$Name-target.err") `
        -Environment $clientEnv | Out-Null

    Start-Sleep -Seconds 2

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$sourceNode", "--target-node=$targetNode", "--auto-transfer", "--transfer-source=$sourcePath", "--transfer-target-path=$targetPath", "--transfer-mode=RELAY", "--transfer-chunk-size=1024", "--auto-transfer-delay-ms=1500", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $scenarioRoot `
        -StdOutPath (Join-Path $LogRoot "$Name-source.out") `
        -StdErrPath (Join-Path $LogRoot "$Name-source.err") `
        -Environment $clientEnv | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "$Name transfer status $ExpectedStatus" -Condition {
        $line = Get-LatestTransferLine -SourceNode $sourceNode -TargetNode $targetNode -FileName $fileName
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        if ($fields.Count -lt 5) {
            return $false
        }
        return $fields[1] -eq $ExpectedStatus -and [int]$fields[4] -ge $ExpectedMinRetryCount
    }

    $finalLine = Get-LatestTransferLine -SourceNode $sourceNode -TargetNode $targetNode -FileName $fileName

    if (-not [string]::IsNullOrWhiteSpace($ExpectedAckCommandLogMessage)) {
        $safeTargetNode = $targetNode.Replace("'", "''")
        $safeMessage = $ExpectedAckCommandLogMessage.Replace("'", "''")
        $ackLogCount = Invoke-Mysql "SELECT COUNT(*) FROM ft_command_log WHERE from_node_id='$safeTargetNode' AND cmd='FILE_CHUNK_ACK' AND message='$safeMessage'"
        if ([int]$ackLogCount -le 0) {
            throw "$Name expected FILE_CHUNK_ACK command log message '$ExpectedAckCommandLogMessage'"
        }
    }

    $targetOut = Join-Path $LogRoot "$Name-target.out"
    $targetErr = Join-Path $LogRoot "$Name-target.err"
    $readTargetLog = {
        $content = ""
        if (Test-Path $targetOut) {
            $content += Get-Content -LiteralPath $targetOut -Raw -ErrorAction SilentlyContinue
        }
        if (Test-Path $targetErr) {
            $content += Get-Content -LiteralPath $targetErr -Raw -ErrorAction SilentlyContinue
        }
        return $content
    }
    Wait-Until -TimeoutSec 15 -Description "$Name ACK protocol log" -Condition {
        $log = & $readTargetLog
        $log -match "register success" -and
            $log -match "ack_protocol_version=$AckProtocolVersion" -and
            $log -match "legacy_json_ack_remove_in_protocol_version=2" -and
            $log -match "binary_ack_payload_format=$expectedPayloadFormat"
    }
    $targetLog = & $readTargetLog
    if ($targetLog -notmatch "ack_protocol_version=$AckProtocolVersion" -or
        $targetLog -notmatch "legacy_json_ack_remove_in_protocol_version=2" -or
        $targetLog -notmatch "binary_ack_payload_format=$expectedPayloadFormat") {
        throw "$Name expected ACK protocol version, legacy removal version and payload format in target log"
    }
    if (-not [string]::IsNullOrWhiteSpace($ExpectedAckTransport) -and
        $targetLog -notmatch "ack_transport=$ExpectedAckTransport") {
        throw "$Name expected ack_transport=$ExpectedAckTransport in target log"
    }

    Write-Host "$Name`t$finalLine"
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
        "--cache-cleanup-sec=30",
        "--ack-protocol-version=$AckProtocolVersion"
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

    if ($AckProtocolVersion -ge 2) {
        Invoke-Scenario -Name "ack-v2-binary" -TargetExtraFlag "" -ExpectedStatus "FINISHED" -ExpectedMinRetryCount 0 -ExpectedAckCommandLogMessage "received binary" -ExpectedAckTransport "binary_frame"
        Invoke-Scenario -Name "ack-v2-legacy-json-rejected" -TargetExtraFlag "" -ExpectedStatus "FAILED" -ExpectedMinRetryCount 2 -ExtraTargetEnvironment @{ "FILEAUTO_TEST_LEGACY_JSON_ACK" = "1" } -ExpectedAckCommandLogMessage "legacy JSON ACK is rejected by ACK protocol version 2" -ExpectedAckTransport "binary_frame"
    } else {
        Invoke-Scenario -Name "ack-retry" -TargetExtraFlag "--retry-demo" -ExpectedStatus "FINISHED" -ExpectedMinRetryCount 1 -ExpectedAckCommandLogMessage "received binary" -ExpectedAckTransport "binary_frame"
        Invoke-Scenario -Name "ack-retry-fail" -TargetExtraFlag "--retry-fail-demo" -ExpectedStatus "FAILED" -ExpectedMinRetryCount 2
        Invoke-Scenario -Name "legacy-json-ack" -TargetExtraFlag "" -ExpectedStatus "FINISHED" -ExpectedMinRetryCount 0 -ExtraTargetEnvironment @{ "FILEAUTO_TEST_LEGACY_JSON_ACK" = "1" } -ExpectedAckCommandLogMessage "received" -ExpectedAckTransport "binary_frame"
        Invoke-Scenario -Name "negotiated-legacy-json-ack" -TargetExtraFlag "" -ExpectedStatus "FINISHED" -ExpectedMinRetryCount 0 -ExtraTargetEnvironment @{ "FILEAUTO_TEST_DISABLE_BINARY_ACK" = "1" } -ExpectedAckCommandLogMessage "received" -ExpectedAckTransport "legacy_json"
    }

    Write-Host "Phase 10 ACK retry verification passed. Logs: $LogRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
