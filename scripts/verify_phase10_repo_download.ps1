param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29415,
    [int]$TimeoutSeconds = 60
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase10_repo_download_$RunId"
$LogRoot = Join-Path $RunRoot "logs"
$RepoRoot = Join-Path $RunRoot "owner_repo"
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
        $bytes[$i] = [byte](65 + (($i + 7) % 26))
    }
    [System.IO.File]::WriteAllBytes($Path, $bytes)
}

function Get-RepoLine {
    param([string]$RepoName)

    $sql = @"
SELECT repo_id, owner_node_id, scope_type, status
FROM ft_repo
WHERE repo_name='$RepoName'
ORDER BY id DESC
LIMIT 1;
"@
    $result = Invoke-Mysql $sql
    if ($result) {
        return [string]$result
    }
    return ""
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

function Get-RepoDownloadLogLine {
    param(
        [string]$RepoId,
        [string]$OperatorNode
    )

    $sql = @"
SELECT access_type, result_code, message
FROM ft_repo_access_log
WHERE repo_id='$RepoId'
  AND operator_node_id='$OperatorNode'
  AND access_type='DOWNLOAD'
ORDER BY id DESC
LIMIT 1;
"@
    $result = Invoke-Mysql $sql
    if ($result) {
        return [string]$result
    }
    return ""
}

try {
    New-Item -ItemType Directory -Force -Path $RunRoot, $LogRoot, $RepoRoot | Out-Null

    $ownerNode = "phase10-repo-dl-owner-$RunId"
    $downloadNode = "phase10-repo-dl-client-$RunId"
    $repoName = "phase10-download-all-$RunId"
    $fileName = "repo-file-$RunId.bin"
    $sourcePath = Join-Path $RepoRoot $fileName
    $targetPath = Join-Path $RunRoot "downloaded-$fileName"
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
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$ownerNode", "--auto-repo-register", "--repo-name=$repoName", "--repo-path=$RepoRoot", "--repo-scope-type=ALL", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "owner.out") `
        -StdErrPath (Join-Path $LogRoot "owner.err") `
        -Environment $clientEnv | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "repo registration" -Condition {
        $line = Get-RepoLine -RepoName $repoName
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        return $fields.Count -ge 4 -and $fields[1] -eq $ownerNode -and $fields[2] -eq "ALL" -and $fields[3] -eq "1"
    }

    $repoLine = Get-RepoLine -RepoName $repoName
    $repoFields = $repoLine -split "`t"
    $repoId = $repoFields[0]

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$downloadNode", "--auto-repo-download", "--repo-id=$repoId", "--repo-download-path=/$fileName", "--repo-download-target=$targetPath", "--transfer-mode=RELAY", "--transfer-chunk-size=1024", "--auto-repo-delay-ms=800", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "download.out") `
        -StdErrPath (Join-Path $LogRoot "download.err") `
        -Environment $clientEnv | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "repo download finished transfer" -Condition {
        $line = Get-LatestTransferLine -SourceNode $ownerNode -TargetNode $downloadNode -FileName $fileName
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        return $fields.Count -ge 3 -and $fields[1] -eq "FINISHED"
    }

    $transferLine = Get-LatestTransferLine -SourceNode $ownerNode -TargetNode $downloadNode -FileName $fileName
    $transferFields = $transferLine -split "`t"
    $transferId = $transferFields[0]
    $chunkSummary = Get-ChunkSummaryLine -TransferId $transferId
    $chunkFields = $chunkSummary -split "`t"
    if ($chunkFields.Count -lt 3 -or [int]$chunkFields[0] -lt 8 -or [int]$chunkFields[0] -ne [int]$chunkFields[1]) {
        throw "Unexpected chunk summary for ${transferId}: $chunkSummary"
    }

    $downloadLog = Get-RepoDownloadLogLine -RepoId $repoId -OperatorNode $downloadNode
    $downloadLogFields = $downloadLog -split "`t"
    if ($downloadLogFields.Count -lt 3 -or $downloadLogFields[0] -ne "DOWNLOAD" -or $downloadLogFields[2] -ne "ok") {
        throw "Unexpected repo download audit log for repo ${repoId}: $downloadLog"
    }

    if (-not (Test-Path $targetPath)) {
        throw "Downloaded file not found: $targetPath"
    }
    if (Test-Path "$targetPath.part") {
        throw "Unexpected temp part file remained: $targetPath.part"
    }
    $sourceHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $sourcePath).Hash
    $targetHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $targetPath).Hash
    if ($sourceHash -ne $targetHash) {
        throw "Downloaded file hash mismatch. source=$sourceHash target=$targetHash"
    }

    Write-Host "repo-download`t$repoLine`t$transferLine`tchunks=$chunkSummary`taudit=$downloadLog"
    Write-Host "Phase 10 repo download verification passed. Logs: $LogRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
