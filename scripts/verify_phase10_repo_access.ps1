param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29414,
    [int]$TimeoutSeconds = 45
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase10_repo_access_$RunId"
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

function Get-RepoRejectLogLine {
    param(
        [string]$RepoId,
        [string]$OperatorNode,
        [string]$AccessType = "BROWSE"
    )

    $sql = @"
SELECT access_type, result_code, message
FROM ft_repo_access_log
WHERE repo_id='$RepoId'
  AND operator_node_id='$OperatorNode'
  AND access_type='$AccessType'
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
    Set-Content -LiteralPath (Join-Path $RepoRoot "owner-file.txt") -Value "owner-only repo content $RunId" -Encoding UTF8

    $ownerNode = "phase10-repo-owner-$RunId"
    $deniedNode = "phase10-repo-denied-$RunId"
    $repoName = "phase10-owner-only-$RunId"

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

    $clientEnv = @{
        "FILEAUTO_BROWSE_ROOTS" = $RunRoot
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$ownerNode", "--auto-repo-register", "--repo-name=$repoName", "--repo-path=$RepoRoot", "--repo-scope-type=OWNER", "--repo-scope-value=$ownerNode", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "owner.out") `
        -StdErrPath (Join-Path $LogRoot "owner.err") `
        -Environment $clientEnv | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "owner-only repo registration" -Condition {
        $line = Get-RepoLine -RepoName $repoName
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        return $fields.Count -ge 4 -and $fields[1] -eq $ownerNode -and $fields[2] -eq "OWNER" -and $fields[3] -eq "1"
    }

    $repoLine = Get-RepoLine -RepoName $repoName
    $repoFields = $repoLine -split "`t"
    $repoId = $repoFields[0]
    $deniedDownloadTarget = Join-Path $RunRoot "denied-download.txt"

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$deniedNode", "--auto-repo-list", "--repo-list-keyword=$repoName", "--auto-repo-browse", "--repo-id=$repoId", "--repo-browse-path=/", "--auto-repo-download", "--repo-download-path=/owner-file.txt", "--repo-download-target=$deniedDownloadTarget", "--auto-repo-delay-ms=800", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "denied.out") `
        -StdErrPath (Join-Path $LogRoot "denied.err") `
        -Environment $clientEnv | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "repo browse reject audit" -Condition {
        $line = Get-RepoRejectLogLine -RepoId $repoId -OperatorNode $deniedNode
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        return $fields.Count -ge 3 -and $fields[0] -eq "BROWSE" -and $fields[2] -like "*repo access denied*"
    }

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "repo download reject audit" -Condition {
        $line = Get-RepoRejectLogLine -RepoId $repoId -OperatorNode $deniedNode -AccessType "DOWNLOAD"
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        return $fields.Count -ge 3 -and $fields[0] -eq "DOWNLOAD" -and $fields[2] -like "*repo access denied*"
    }

    $deniedLog = Get-RepoRejectLogLine -RepoId $repoId -OperatorNode $deniedNode
    $deniedDownloadLog = Get-RepoRejectLogLine -RepoId $repoId -OperatorNode $deniedNode -AccessType "DOWNLOAD"
    $deniedOutPath = Join-Path $LogRoot "denied.out"
    $deniedErrPath = Join-Path $LogRoot "denied.err"
    $deniedOutput = ""
    if (Test-Path $deniedOutPath) {
        $deniedOutput += Get-Content -Raw -Encoding UTF8 -LiteralPath $deniedOutPath
    }
    if (Test-Path $deniedErrPath) {
        $deniedOutput += "`n"
        $deniedOutput += Get-Content -Raw -Encoding UTF8 -LiteralPath $deniedErrPath
    }
    if ($deniedOutput -notmatch "repo list total=0") {
        throw "Denied repo list did not return zero visible repos. Log: $(Join-Path $LogRoot "denied.out")"
    }
    if ($deniedOutput -notmatch "repo browse result=1403") {
        throw "Denied repo browse did not return permission error 1403. Log: $(Join-Path $LogRoot "denied.out")"
    }
    if ($deniedOutput -notmatch "transfer create result=1403") {
        throw "Denied repo download did not return permission error 1403. Log: $(Join-Path $LogRoot "denied.out")"
    }

    Write-Host "repo-access`t$repoLine`tdenied=$deniedLog`tdownload_denied=$deniedDownloadLog"
    Write-Host "Phase 10 repo access verification passed. Logs: $LogRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
