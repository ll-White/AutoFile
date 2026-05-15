param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29514,
    [string]$AuthToken = "phase11-config-token",
    [int]$TimeoutSeconds = 30
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase11_config_file_$RunId"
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

function Invoke-CapturedProcessAndWait {
    param(
        [string]$FilePath,
        [string[]]$Arguments,
        [string]$WorkingDirectory,
        [string]$StdOutPath,
        [string]$StdErrPath,
        [hashtable]$Environment = @{},
        [int]$TimeoutSec = 10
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
    if (-not $process.WaitForExit($TimeoutSec * 1000)) {
        $process.Kill()
        $process.WaitForExit()
        throw "process did not exit within $TimeoutSec seconds: $FilePath $($psi.Arguments)"
    }

    $stdout = $process.StandardOutput.ReadToEnd()
    $stderr = $process.StandardError.ReadToEnd()
    Set-Content -LiteralPath $StdOutPath -Value $stdout -Encoding UTF8
    Set-Content -LiteralPath $StdErrPath -Value $stderr -Encoding UTF8
    return [pscustomobject]@{
        ExitCode = $process.ExitCode
        Output = $stdout
        Error = $stderr
    }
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

function Assert-ConfigTemplate {
    param(
        [string]$Path,
        [string]$ExpectedProfile
    )

    if (-not (Test-Path $Path)) {
        throw "config template not found: $Path"
    }
    $template = Get-Content -Raw -Encoding UTF8 -LiteralPath $Path | ConvertFrom-Json
    if ($null -eq $template.server -or $null -eq $template.client) {
        throw "config template must contain server and client sections: $Path"
    }
    if ($null -eq $template.server.db -or $null -eq $template.server.retry) {
        throw "server config template must contain db and retry sections: $Path"
    }
    if ([string]::IsNullOrWhiteSpace($template.server.auth_token) -or
        [string]::IsNullOrWhiteSpace($template.client.auth_token)) {
        throw "config template must define server/client auth_token: $Path"
    }
    if ($template.server.auth_token -ne $template.client.auth_token) {
        throw "server/client auth_token must match in template: $Path"
    }
    if ([int]$template.server.ack_protocol_version -lt 1) {
        throw "server ack_protocol_version must be positive in template: $Path"
    }
    if ($null -eq $template.client.capabilities -or
        -not ($template.client.capabilities -contains "browse") -or
        -not ($template.client.capabilities -contains "repo")) {
        throw "client capabilities template must include browse and repo: $Path"
    }
    if ($null -eq $template.client.browse_roots -or $template.client.browse_roots.Count -lt 1) {
        throw "client browse_roots template must contain at least one root: $Path"
    }
    if ($ExpectedProfile -eq "production" -and $template.client.auto_connect) {
        throw "production config template must not auto-connect by default: $Path"
    }
}

try {
    New-Item -ItemType Directory -Force -Path $RunRoot, $LogRoot | Out-Null

    $templatePath = Join-Path $ProjectRoot "scripts\fileauto.config.example.json"
    Assert-ConfigTemplate -Path $templatePath -ExpectedProfile "example"
    Assert-ConfigTemplate -Path (Join-Path $ProjectRoot "scripts\config\fileauto.config.dev.json") -ExpectedProfile "dev"
    Assert-ConfigTemplate -Path (Join-Path $ProjectRoot "scripts\config\fileauto.config.production.json") -ExpectedProfile "production"

    $missingConfigPath = Join-Path $RunRoot "missing.config.json"
    $missingConfigResult = Invoke-CapturedProcessAndWait `
        -FilePath $ServerExe `
        -Arguments @("--config=$missingConfigPath") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "invalid-missing-server.out") `
        -StdErrPath (Join-Path $LogRoot "invalid-missing-server.err")
    if ($missingConfigResult.ExitCode -ne 2 -or $missingConfigResult.Error -notlike "*open config failed*") {
        throw "missing server config did not fail with expected error"
    }

    $badJsonPath = Join-Path $RunRoot "bad-json.config.json"
    Set-Content -LiteralPath $badJsonPath -Value "{ `"server`": " -Encoding UTF8
    $badJsonResult = Invoke-CapturedProcessAndWait `
        -FilePath $ClientExe `
        -Arguments @("--config=$badJsonPath") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "invalid-json-client.out") `
        -StdErrPath (Join-Path $LogRoot "invalid-json-client.err")
    if ($badJsonResult.ExitCode -ne 2 -or $badJsonResult.Error -notlike "*parse config failed*") {
        throw "malformed client config did not fail with expected error"
    }

    $missingSectionPath = Join-Path $RunRoot "missing-section.config.json"
    @{ client = @{ host = $ServerHost; port = $ServerPort } } |
        ConvertTo-Json -Depth 4 |
        Set-Content -LiteralPath $missingSectionPath -Encoding UTF8
    $missingSectionResult = Invoke-CapturedProcessAndWait `
        -FilePath $ServerExe `
        -Arguments @("--config=$missingSectionPath") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "invalid-section-server.out") `
        -StdErrPath (Join-Path $LogRoot "invalid-section-server.err")
    if ($missingSectionResult.ExitCode -ne 2 -or $missingSectionResult.Error -notlike "*config section missing: server*") {
        throw "missing server config section did not fail with expected error"
    }

    $nodeId = "phase11-config-node-$RunId"
    $browseRoot = Join-Path $RunRoot "browse-root"
    New-Item -ItemType Directory -Force -Path $browseRoot | Out-Null
    Set-Content -LiteralPath (Join-Path $browseRoot "visible.txt") -Value "phase11-config-file" -Encoding UTF8

    $configPath = Join-Path $RunRoot "fileauto.config.json"
    $config = [ordered]@{
        server = [ordered]@{
            port = $ServerPort
            auth_token = $AuthToken
            cache_cleanup_sec = 30
            db = [ordered]@{
                host = $DbHost
                port = [int]$DbPort
                user = $DbUser
                password = $DbPassword
                name = $DbName
            }
            retry = [ordered]@{
                scan_sec = 1
                timeout_sec = 1
                max_count = 2
                batch_limit = 20
            }
        }
        client = [ordered]@{
            host = $ServerHost
            port = $ServerPort
            node_id = $nodeId
            auth_token = $AuthToken
            capabilities = @("browse", "upload", "download", "relay", "repo")
            browse_roots = @($browseRoot)
            auto_connect = $true
            no_demo_transfer = $true
            no_repo_demo_flow = $true
        }
    }
    $config | ConvertTo-Json -Depth 6 | Set-Content -LiteralPath $configPath -Encoding UTF8

    Start-CapturedProcess `
        -FilePath $ServerExe `
        -Arguments @("--config=$configPath") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "server.out") `
        -StdErrPath (Join-Path $LogRoot "server.err") | Out-Null

    Start-Sleep -Seconds 3

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @("--config=$configPath") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "client.out") `
        -StdErrPath (Join-Path $LogRoot "client.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "config file node session" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$nodeId' AND is_active=1;") -ge 1
    }

    $registerBody = Get-Scalar "SELECT body_json FROM ft_command_log WHERE cmd='NODE_REGISTER_REQ' AND body_json LIKE '%$nodeId%' ORDER BY id DESC LIMIT 1;"
    if ([string]::IsNullOrWhiteSpace($registerBody)) {
        throw "register command log not found"
    }
    if ($registerBody -notlike '*<redacted>*') {
        throw "register command log did not redact config auth token"
    }
    if ($registerBody -like "*$AuthToken*") {
        throw "register command log leaked config auth token"
    }
    $registerJson = $registerBody | ConvertFrom-Json
    $actualBrowseRoots = @($registerJson.body.node.browse_roots)
    $expectedBrowseRoot = [System.IO.Path]::GetFullPath($browseRoot)
    if ($actualBrowseRoots.Count -ne 1) {
        throw "configured browse_roots should replace default current directory. actual=$($actualBrowseRoots -join ',')"
    }
    $actualBrowseRoot = [System.IO.Path]::GetFullPath([string]$actualBrowseRoots[0])
    if ($actualBrowseRoot -ne $expectedBrowseRoot) {
        throw "register command log did not contain only configured browse root. expected=$expectedBrowseRoot actual=$actualBrowseRoot"
    }

    $clientLogs = ""
    foreach ($path in @((Join-Path $LogRoot "client.out"), (Join-Path $LogRoot "client.err"))) {
        if (Test-Path $path) {
            $clientLogs += Get-Content -Raw -Encoding UTF8 -LiteralPath $path
        }
    }
    if ($clientLogs -like "*$AuthToken*") {
        throw "client logs leaked config auth token"
    }

    Write-Host "Phase 11 config file verification passed. node=$nodeId config=$configPath run_root=$RunRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
