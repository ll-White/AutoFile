param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29411,
    [int]$TimeoutSeconds = 60
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase10_reconnect_resume_$RunId"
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

function Get-ChunkSummaryLine {
    param([string]$TransferId)

    $sql = @"
SELECT COUNT(*),
       COALESCE(SUM(CASE WHEN state='ACKED' THEN 1 ELSE 0 END), 0),
       COALESCE(MAX(retry_count), 0)
FROM ft_transfer_chunk
WHERE transfer_id='$TransferId';
"@
    $result = Invoke-Mysql $sql
    if ($result) {
        return [string]$result
    }
    return ""
}

function Get-SessionSummaryLine {
    param([string]$NodeId)

    $sql = @"
SELECT COUNT(*),
       COALESCE(SUM(CASE WHEN is_active=0 THEN 1 ELSE 0 END), 0),
       COALESCE(SUM(CASE WHEN is_active=1 THEN 1 ELSE 0 END), 0)
FROM ft_node_session
WHERE node_id='$NodeId';
"@
    $result = Invoke-Mysql $sql
    if ($result) {
        return [string]$result
    }
    return ""
}

try {
    New-Item -ItemType Directory -Force -Path $RunRoot, $LogRoot | Out-Null

    $sourceNode = "phase10-reconnect-src-$RunId"
    $targetNode = "phase10-reconnect-tgt-$RunId"
    $fileName = "phase10-reconnect-$RunId.txt"
    $sourcePath = Join-Path $RunRoot $fileName
    $targetPath = Join-Path $RunRoot "received-$fileName"
    New-DemoFile -Path $sourcePath -Size 8192
    Remove-Item -LiteralPath $targetPath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath "$targetPath.part" -Force -ErrorAction SilentlyContinue

    $serverArgs = @(
        "--port=$ServerPort",
        "--db-host=$DbHost",
        "--db-port=$DbPort",
        "--db-user=$DbUser",
        "--db-name=$DbName",
        "--retry-scan-sec=1",
        "--retry-timeout-sec=2",
        "--retry-max-count=4",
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

    $clientEnv = @{
        "FILEAUTO_BROWSE_ROOTS" = $RunRoot
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$targetNode", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "target.out") `
        -StdErrPath (Join-Path $LogRoot "target.err") `
        -Environment $clientEnv | Out-Null

    Start-Sleep -Seconds 2

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$sourceNode", "--target-node=$targetNode", "--auto-transfer", "--transfer-source=$sourcePath", "--transfer-target-path=$targetPath", "--transfer-mode=RELAY", "--transfer-chunk-size=1024", "--auto-transfer-delay-ms=1500", "--reconnect-resume-demo", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "source.out") `
        -StdErrPath (Join-Path $LogRoot "source.err") `
        -Environment $clientEnv | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "reconnect resume finished transfer" -Condition {
        $line = Get-LatestTransferLine -SourceNode $sourceNode -TargetNode $targetNode -FileName $fileName
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        return $fields.Count -ge 3 -and $fields[1] -eq "FINISHED"
    }

    $transferLine = Get-LatestTransferLine -SourceNode $sourceNode -TargetNode $targetNode -FileName $fileName
    $transferFields = $transferLine -split "`t"
    $transferId = $transferFields[0]
    $chunkSummary = Get-ChunkSummaryLine -TransferId $transferId
    $chunkFields = $chunkSummary -split "`t"
    if ($chunkFields.Count -lt 3 -or [int]$chunkFields[0] -lt 8 -or [int]$chunkFields[0] -ne [int]$chunkFields[1]) {
        throw "Unexpected chunk summary for ${transferId}: $chunkSummary"
    }

    $sessionSummary = Get-SessionSummaryLine -NodeId $sourceNode
    $sessionFields = $sessionSummary -split "`t"
    if ($sessionFields.Count -lt 3 -or [int]$sessionFields[0] -lt 2 -or [int]$sessionFields[1] -lt 1 -or [int]$sessionFields[2] -lt 1) {
        throw "Unexpected source session summary for ${sourceNode}: $sessionSummary"
    }

    if (-not (Test-Path $targetPath)) {
        throw "Target file not found: $targetPath"
    }
    $sourceHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $sourcePath).Hash
    $targetHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $targetPath).Hash
    if ($sourceHash -ne $targetHash) {
        throw "Target file hash mismatch. source=$sourceHash target=$targetHash"
    }

    Write-Host "reconnect-resume`t$transferLine`tchunks=$chunkSummary`tsessions=$sessionSummary"
    Write-Host "Phase 10 reconnect resume verification passed. Logs: $LogRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
