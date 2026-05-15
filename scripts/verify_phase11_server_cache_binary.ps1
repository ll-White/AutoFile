param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29422,
    [int]$TimeoutSeconds = 45
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase11_server_cache_binary_$RunId"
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
        Start-Sleep -Milliseconds 300
    }
    throw "Timed out waiting for $Description"
}

function Get-TransferLine {
    param([string]$FileName)

    $safeFileName = $FileName.Replace("'", "''")
    $sql = @"
SELECT transfer_id, status, IFNULL(error_message, '')
FROM ft_transfer_task
WHERE file_name='$safeFileName'
ORDER BY id DESC
LIMIT 1
"@
    $result = Invoke-Mysql $sql
    if ($result) {
        return ($result | Select-Object -First 1)
    }
    return ""
}

try {
    New-Item -ItemType Directory -Force -Path $RunRoot, $LogRoot | Out-Null
    $sourceNode = "phase11-bin-src-$RunId"
    $targetNode = "phase11-bin-dst-$RunId"
    $sourcePath = Join-Path $RunRoot "server-cache-binary-source.dat"
    $targetPath = Join-Path $RunRoot "server-cache-binary-target.dat"
    $bytes = New-Object byte[] 8192
    for ($i = 0; $i -lt $bytes.Length; $i++) {
        $bytes[$i] = [byte](($i * 17) % 251)
    }
    [System.IO.File]::WriteAllBytes($sourcePath, $bytes)

    $serverOut = Join-Path $LogRoot "server.out"
    $serverErr = Join-Path $LogRoot "server.err"
    Start-CapturedProcess `
        -FilePath $ServerExe `
        -Arguments @(
            "--port=$ServerPort",
            "--db-host=$DbHost",
            "--db-port=$DbPort",
            "--db-user=$DbUser",
            "--db-password=$DbPassword",
            "--db-name=$DbName",
            "--cache-cleanup-sec=30"
        ) `
        -WorkingDirectory $RunRoot `
        -StdOutPath $serverOut `
        -StdErrPath $serverErr | Out-Null
    Start-Sleep -Seconds 1

    $targetEnv = @{
        "FILEAUTO_BROWSE_ROOTS" = $RunRoot
    }
    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$targetNode", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "target.out") `
        -StdErrPath (Join-Path $LogRoot "target.err") `
        -Environment $targetEnv | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "target node session" -Condition {
        $safeNode = $targetNode.Replace("'", "''")
        $line = Invoke-Mysql "SELECT session_id FROM ft_node_session WHERE node_id='$safeNode' AND is_active=1 ORDER BY id DESC LIMIT 1"
        -not [string]::IsNullOrWhiteSpace($line)
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$sourceNode", "--target-node=$targetNode", "--auto-transfer", "--transfer-source=$sourcePath", "--transfer-target-path=$targetPath", "--transfer-mode=SERVER_CACHE", "--transfer-chunk-size=1024", "--auto-transfer-delay-ms=800", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "source.out") `
        -StdErrPath (Join-Path $LogRoot "source.err") | Out-Null

    $fileName = Split-Path $sourcePath -Leaf
    Wait-Until -TimeoutSec $TimeoutSeconds -Description "SERVER_CACHE binary transfer finished" -Condition {
        $line = Get-TransferLine -FileName $fileName
        if ([string]::IsNullOrWhiteSpace($line)) {
            return $false
        }
        $fields = $line -split "`t"
        return $fields.Count -ge 2 -and $fields[1] -eq "FINISHED"
    }

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "target file" -Condition {
        Test-Path $targetPath
    }

    $sourceHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $sourcePath).Hash
    $targetHash = (Get-FileHash -Algorithm SHA256 -LiteralPath $targetPath).Hash
    if ($sourceHash -ne $targetHash) {
        throw "Hash mismatch: source=$sourceHash target=$targetHash"
    }

    Wait-Until -TimeoutSec 5 -Description "binary server cache upload log" -Condition {
        $serverLog = ""
        if (Test-Path $serverOut) {
            $serverLog += Get-Content -LiteralPath $serverOut -Raw -ErrorAction SilentlyContinue
        }
        if (Test-Path $serverErr) {
            $serverLog += Get-Content -LiteralPath $serverErr -Raw -ErrorAction SilentlyContinue
        }
        $serverLog -match "recv bin cmd=SERVER_CACHE_UPLOAD_CHUNK"
    }

    Wait-Until -TimeoutSec 5 -Description "binary server cache ack logs" -Condition {
        $serverLog = ""
        if (Test-Path $serverOut) {
            $serverLog += Get-Content -LiteralPath $serverOut -Raw -ErrorAction SilentlyContinue
        }
        if (Test-Path $serverErr) {
            $serverLog += Get-Content -LiteralPath $serverErr -Raw -ErrorAction SilentlyContinue
        }
        $sourceLog = ""
        $sourceOut = Join-Path $LogRoot "source.out"
        $sourceErr = Join-Path $LogRoot "source.err"
        if (Test-Path $sourceOut) {
            $sourceLog += Get-Content -LiteralPath $sourceOut -Raw -ErrorAction SilentlyContinue
        }
        if (Test-Path $sourceErr) {
            $sourceLog += Get-Content -LiteralPath $sourceErr -Raw -ErrorAction SilentlyContinue
        }
        ($serverLog -match "recv bin cmd=SERVER_CACHE_DOWNLOAD_ACK") -and
            ($sourceLog -match "recv bin cmd=SERVER_CACHE_UPLOAD_ACK")
    }

    $transferLine = Get-TransferLine -FileName $fileName
    Write-Host "server-cache-binary`t$transferLine`tsha256=$sourceHash"
    Write-Host "Phase 11 SERVER_CACHE binary verification passed. Logs: $LogRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
