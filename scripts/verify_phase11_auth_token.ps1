param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29511,
    [string]$AuthToken = "phase11-auth-token",
    [string]$BadAuthToken = "phase11-bad-token",
    [int]$TimeoutSeconds = 30
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase11_auth_token_$RunId"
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

function Get-Scalar {
    param([string]$Sql)

    $result = Invoke-Mysql $Sql
    if ($result) {
        return [string]$result
    }
    return ""
}

try {
    New-Item -ItemType Directory -Force -Path $RunRoot, $LogRoot | Out-Null

    $badNode = "phase11-auth-bad-$RunId"
    $goodNode = "phase11-auth-good-$RunId"

    $serverArgs = @(
        "--port=$ServerPort",
        "--db-host=$DbHost",
        "--db-port=$DbPort",
        "--db-user=$DbUser",
        "--db-name=$DbName",
        "--auth-token=$AuthToken",
        "--retry-scan-sec=1",
        "--retry-timeout-sec=1",
        "--retry-max-count=2",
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

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$badNode", "--auth-token=$BadAuthToken", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "bad-client.out") `
        -StdErrPath (Join-Path $LogRoot "bad-client.err") | Out-Null

    Start-Sleep -Seconds 4

    $badSessionCount = [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$badNode';")
    if ($badSessionCount -ne 0) {
        throw "bad token should not create node session, actual=$badSessionCount"
    }

    $badLogJson = Get-Scalar "SELECT body_json FROM ft_command_log WHERE cmd='NODE_REGISTER_REQ' AND body_json LIKE '%$badNode%' ORDER BY id DESC LIMIT 1;"
    if ([string]::IsNullOrWhiteSpace($badLogJson)) {
        throw "bad token register command log not found"
    }
    if ($badLogJson -notlike '*<redacted>*') {
        throw "register command log did not redact token"
    }
    if ($badLogJson -like "*$BadAuthToken*" -or $badLogJson -like "*$AuthToken*") {
        throw "register command log leaked auth token"
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$goodNode", "--auth-token=$AuthToken", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "good-client.out") `
        -StdErrPath (Join-Path $LogRoot "good-client.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "valid token node session" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$goodNode' AND is_active=1;") -ge 1
    }

    $goodLogJson = Get-Scalar "SELECT body_json FROM ft_command_log WHERE cmd='NODE_REGISTER_REQ' AND body_json LIKE '%$goodNode%' ORDER BY id DESC LIMIT 1;"
    if ($goodLogJson -notlike '*<redacted>*') {
        throw "valid register command log did not redact token"
    }
    if ($goodLogJson -like "*$AuthToken*") {
        throw "valid register command log leaked auth token"
    }

    Write-Host "Phase 11 auth token verification passed. bad_node=$badNode good_node=$goodNode run_root=$RunRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
