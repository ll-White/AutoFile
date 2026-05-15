param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$ServerPort = 29512,
    [int]$TimeoutSeconds = 30
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$RunRoot = Join-Path $BuildRoot "phase11_permission_matrix_$RunId"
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
        [string]$StdErrPath
    )

    $psi = New-Object System.Diagnostics.ProcessStartInfo
    $psi.FileName = $FilePath
    $psi.Arguments = ($Arguments | ForEach-Object { Quote-Arg $_ }) -join " "
    $psi.WorkingDirectory = $WorkingDirectory
    $psi.UseShellExecute = $false
    $psi.RedirectStandardOutput = $true
    $psi.RedirectStandardError = $true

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

function Get-Scalar {
    param([string]$Sql)

    $result = Invoke-Mysql $Sql
    if ($result) {
        return [string]$result
    }
    return ""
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

function Read-LogText {
    param([string]$Name)

    $text = ""
    $outPath = Join-Path $LogRoot "$Name.out"
    $errPath = Join-Path $LogRoot "$Name.err"
    if (Test-Path $outPath) {
        $text += Get-Content -Raw -Encoding UTF8 -LiteralPath $outPath
    }
    if (Test-Path $errPath) {
        $text += "`n"
        $text += Get-Content -Raw -Encoding UTF8 -LiteralPath $errPath
    }
    return $text
}

try {
    New-Item -ItemType Directory -Force -Path $RunRoot, $LogRoot | Out-Null

    $noBrowseNode = "phase11-no-browse-$RunId"
    $noRepoNode = "phase11-no-repo-$RunId"
    $noUploadSourceNode = "phase11-no-upload-source-$RunId"
    $noUploadTargetNode = "phase11-no-upload-target-$RunId"
    $noDownloadSourceNode = "phase11-no-download-source-$RunId"
    $noDownloadTargetNode = "phase11-no-download-target-$RunId"
    $pathOwnerNode = "phase11-path-owner-$RunId"
    $pathRequesterNode = "phase11-path-requester-$RunId"
    $noUploadSourcePath = Join-Path $RunRoot "no-upload-source.txt"
    $noUploadTargetPath = Join-Path $RunRoot "no-upload-target.txt"
    $noDownloadSourcePath = Join-Path $RunRoot "no-download-source.txt"
    $noDownloadTargetPath = Join-Path $RunRoot "no-download-target.txt"
    $tenantRepoName = "phase11-tenant-repo-$RunId"
    $tenantOwnerNode = "phase11-tenant-owner-$RunId"
    $tenantAllowedNode = "phase11-tenant-allowed-$RunId"
    $tenantDeniedNode = "phase11-tenant-denied-$RunId"
    $tenantRepoRoot = Join-Path $RunRoot "tenant-repo"
    $gatewayRepoName = "phase11-gateway-repo-$RunId"
    $gatewayOwnerNode = "phase11-gateway-owner-$RunId"
    $gatewayAllowedNode = "phase11-gateway-allowed-$RunId"
    $gatewayDeniedNode = "phase11-gateway-denied-$RunId"
    $gatewayRepoRoot = Join-Path $RunRoot "gateway-repo"
    $whitelistRepoName = "phase11-whitelist-repo-$RunId"
    $whitelistOwnerNode = "phase11-whitelist-owner-$RunId"
    $whitelistAllowedNode = "phase11-whitelist-allowed-$RunId"
    $whitelistDeniedNode = "phase11-whitelist-denied-$RunId"
    $whitelistRepoRoot = Join-Path $RunRoot "whitelist-repo"
    Set-Content -LiteralPath $noUploadSourcePath -Value "phase11 no upload source" -Encoding UTF8
    Set-Content -LiteralPath $noDownloadSourcePath -Value "phase11 no download target" -Encoding UTF8
    New-Item -ItemType Directory -Force -Path $tenantRepoRoot, $gatewayRepoRoot, $whitelistRepoRoot | Out-Null
    Set-Content -LiteralPath (Join-Path $tenantRepoRoot "tenant-file.txt") -Value "phase11 tenant repo file" -Encoding UTF8
    Set-Content -LiteralPath (Join-Path $gatewayRepoRoot "gateway-file.txt") -Value "phase11 gateway repo file" -Encoding UTF8
    Set-Content -LiteralPath (Join-Path $whitelistRepoRoot "whitelist-file.txt") -Value "phase11 whitelist repo file" -Encoding UTF8

    $serverArgs = @(
        "--port=$ServerPort",
        "--db-host=$DbHost",
        "--db-port=$DbPort",
        "--db-user=$DbUser",
        "--db-name=$DbName",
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
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$noBrowseNode", "--capabilities=repo,upload,download,relay", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "no-browse.out") `
        -StdErrPath (Join-Path $LogRoot "no-browse.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "browse denied audit" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_browse_log WHERE operator_node_id='$noBrowseNode' AND result_code='1404' AND message='browse permission denied';") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$pathOwnerNode", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "path-owner.out") `
        -StdErrPath (Join-Path $LogRoot "path-owner.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "path owner online" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$pathOwnerNode' AND is_active=1;") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$pathRequesterNode", "--target-node=$pathOwnerNode", "--auto-browse-list", "--browse-target=$pathOwnerNode", "--browse-path=$ProjectRoot", "--auto-browse-delay-ms=800", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "path-requester.out") `
        -StdErrPath (Join-Path $LogRoot "path-requester.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "browse path denied audit" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_browse_log WHERE operator_node_id='$pathRequesterNode' AND target_node_id='$pathOwnerNode' AND result_code='1404' AND message='browse path is not allowed';") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$noRepoNode", "--capabilities=browse,upload,download,relay", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "no-repo.out") `
        -StdErrPath (Join-Path $LogRoot "no-repo.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "repo register denied command log" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_command_log WHERE cmd='REPO_REGISTER_REQ' AND from_node_id='$noRepoNode' AND result_code='1404' AND message='repo register permission denied';") -ge 1
    }

    $repoCount = [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo WHERE owner_node_id='$noRepoNode' AND status=1;")
    if ($repoCount -ne 0) {
        throw "node without repo capability should not register repositories, actual=$repoCount"
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$noUploadTargetNode", "--capabilities=browse,upload,download,relay", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "no-upload-target.out") `
        -StdErrPath (Join-Path $LogRoot "no-upload-target.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "no upload target online" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$noUploadTargetNode' AND is_active=1;") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$noUploadSourceNode", "--capabilities=browse,download,relay,repo", "--target-node=$noUploadTargetNode", "--auto-transfer", "--transfer-source=$noUploadSourcePath", "--transfer-target-path=$noUploadTargetPath", "--transfer-mode=RELAY", "--transfer-chunk-size=1024", "--auto-transfer-delay-ms=800", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "no-upload-source.out") `
        -StdErrPath (Join-Path $LogRoot "no-upload-source.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "source upload denied command log" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_command_log WHERE cmd='TRANSFER_CREATE_REQ' AND from_node_id='$noUploadSourceNode' AND result_code='1404' AND message='transfer permission denied: source upload denied';") -ge 1
    }

    $noUploadTaskCount = [int](Get-Scalar "SELECT COUNT(*) FROM ft_transfer_task WHERE source_node_id='$noUploadSourceNode' AND target_node_id='$noUploadTargetNode' AND file_name='no-upload-source.txt';")
    if ($noUploadTaskCount -ne 0) {
        throw "node without upload capability should not create transfer tasks, actual=$noUploadTaskCount"
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$noDownloadTargetNode", "--capabilities=browse,upload,relay,repo", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "no-download-target.out") `
        -StdErrPath (Join-Path $LogRoot "no-download-target.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "no download target online" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$noDownloadTargetNode' AND is_active=1;") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$noDownloadSourceNode", "--capabilities=browse,upload,download,relay,repo", "--target-node=$noDownloadTargetNode", "--auto-transfer", "--transfer-source=$noDownloadSourcePath", "--transfer-target-path=$noDownloadTargetPath", "--transfer-mode=RELAY", "--transfer-chunk-size=1024", "--auto-transfer-delay-ms=800", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "no-download-source.out") `
        -StdErrPath (Join-Path $LogRoot "no-download-source.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "target download denied command log" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_command_log WHERE cmd='TRANSFER_CREATE_REQ' AND from_node_id='$noDownloadSourceNode' AND result_code='1404' AND message='transfer permission denied: target download denied';") -ge 1
    }

    $noDownloadTaskCount = [int](Get-Scalar "SELECT COUNT(*) FROM ft_transfer_task WHERE source_node_id='$noDownloadSourceNode' AND target_node_id='$noDownloadTargetNode' AND file_name='no-download-source.txt';")
    if ($noDownloadTaskCount -ne 0) {
        throw "node without download capability should not receive transfer tasks, actual=$noDownloadTaskCount"
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$tenantOwnerNode", "--auto-repo-register", "--repo-name=$tenantRepoName", "--repo-path=$tenantRepoRoot", "--repo-scope-type=TENANT", "--repo-scope-value=tenant-a", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "tenant-owner.out") `
        -StdErrPath (Join-Path $LogRoot "tenant-owner.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "tenant repo registration" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo WHERE owner_node_id='$tenantOwnerNode' AND repo_name='$tenantRepoName' AND scope_type='TENANT' AND scope_value='tenant-a' AND status=1;") -ge 1
    }

    $tenantRepoId = Get-Scalar "SELECT repo_id FROM ft_repo WHERE owner_node_id='$tenantOwnerNode' AND repo_name='$tenantRepoName' ORDER BY id DESC LIMIT 1;"

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$tenantAllowedNode", "--auto-repo-list", "--repo-list-keyword=$tenantRepoName", "--auto-repo-browse", "--repo-id=$tenantRepoId", "--repo-browse-path=/", "--auto-repo-delay-ms=3000", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "tenant-allowed.out") `
        -StdErrPath (Join-Path $LogRoot "tenant-allowed.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "tenant allowed node online" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$tenantAllowedNode' AND is_active=1;") -ge 1
    }
    Invoke-Mysql "UPDATE ft_node SET tenant_code='tenant-a' WHERE node_id='$tenantAllowedNode';"

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "tenant allowed browse audit" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo_access_log WHERE repo_id='$tenantRepoId' AND operator_node_id='$tenantAllowedNode' AND access_type='BROWSE' AND result_code='0';") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$tenantDeniedNode", "--auto-repo-list", "--repo-list-keyword=$tenantRepoName", "--auto-repo-browse", "--repo-id=$tenantRepoId", "--repo-browse-path=/", "--auto-repo-delay-ms=3000", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "tenant-denied.out") `
        -StdErrPath (Join-Path $LogRoot "tenant-denied.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "tenant denied node online" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$tenantDeniedNode' AND is_active=1;") -ge 1
    }
    Invoke-Mysql "UPDATE ft_node SET tenant_code='tenant-b' WHERE node_id='$tenantDeniedNode';"

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "tenant denied browse audit" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo_access_log WHERE repo_id='$tenantRepoId' AND operator_node_id='$tenantDeniedNode' AND access_type='BROWSE' AND result_code='1403' AND message='repo access denied';") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$gatewayOwnerNode", "--auto-repo-register", "--repo-name=$gatewayRepoName", "--repo-path=$gatewayRepoRoot", "--repo-scope-type=ROOT_GATEWAY", "--repo-scope-value=gateway-a", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "gateway-owner.out") `
        -StdErrPath (Join-Path $LogRoot "gateway-owner.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "root gateway repo registration" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo WHERE owner_node_id='$gatewayOwnerNode' AND repo_name='$gatewayRepoName' AND scope_type='ROOT_GATEWAY' AND scope_value='gateway-a' AND status=1;") -ge 1
    }

    $gatewayRepoId = Get-Scalar "SELECT repo_id FROM ft_repo WHERE owner_node_id='$gatewayOwnerNode' AND repo_name='$gatewayRepoName' ORDER BY id DESC LIMIT 1;"

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$gatewayAllowedNode", "--auto-repo-list", "--repo-list-keyword=$gatewayRepoName", "--auto-repo-browse", "--repo-id=$gatewayRepoId", "--repo-browse-path=/", "--auto-repo-delay-ms=3000", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "gateway-allowed.out") `
        -StdErrPath (Join-Path $LogRoot "gateway-allowed.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "root gateway allowed node online" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$gatewayAllowedNode' AND is_active=1;") -ge 1
    }
    Invoke-Mysql "UPDATE ft_node SET root_gateway_id='gateway-a' WHERE node_id='$gatewayAllowedNode';"

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "root gateway allowed browse audit" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo_access_log WHERE repo_id='$gatewayRepoId' AND operator_node_id='$gatewayAllowedNode' AND access_type='BROWSE' AND result_code='0';") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$gatewayDeniedNode", "--auto-repo-list", "--repo-list-keyword=$gatewayRepoName", "--auto-repo-browse", "--repo-id=$gatewayRepoId", "--repo-browse-path=/", "--auto-repo-delay-ms=3000", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "gateway-denied.out") `
        -StdErrPath (Join-Path $LogRoot "gateway-denied.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "root gateway denied node online" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_node_session WHERE node_id='$gatewayDeniedNode' AND is_active=1;") -ge 1
    }
    Invoke-Mysql "UPDATE ft_node SET root_gateway_id='gateway-b' WHERE node_id='$gatewayDeniedNode';"

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "root gateway denied browse audit" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo_access_log WHERE repo_id='$gatewayRepoId' AND operator_node_id='$gatewayDeniedNode' AND access_type='BROWSE' AND result_code='1403' AND message='repo access denied';") -ge 1
    }

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "tenant repo list visibility" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_command_log WHERE from_node_id IN ('$tenantAllowedNode', '$tenantDeniedNode') AND cmd='REPO_LIST_REQ' AND result_code='0';") -ge 2
    }
    Wait-Until -TimeoutSec $TimeoutSeconds -Description "root gateway repo list visibility" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_command_log WHERE from_node_id IN ('$gatewayAllowedNode', '$gatewayDeniedNode') AND cmd='REPO_LIST_REQ' AND result_code='0';") -ge 2
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$whitelistOwnerNode", "--auto-repo-register", "--repo-name=$whitelistRepoName", "--repo-path=$whitelistRepoRoot", "--repo-scope-type=WHITELIST", "--repo-scope-value=$whitelistAllowedNode", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "whitelist-owner.out") `
        -StdErrPath (Join-Path $LogRoot "whitelist-owner.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "whitelist repo registration" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo WHERE owner_node_id='$whitelistOwnerNode' AND repo_name='$whitelistRepoName' AND scope_type='WHITELIST' AND scope_value='$whitelistAllowedNode' AND status=1;") -ge 1
    }

    $whitelistRepoId = Get-Scalar "SELECT repo_id FROM ft_repo WHERE owner_node_id='$whitelistOwnerNode' AND repo_name='$whitelistRepoName' ORDER BY id DESC LIMIT 1;"

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$whitelistAllowedNode", "--auto-repo-list", "--repo-list-keyword=$whitelistRepoName", "--auto-repo-browse", "--repo-id=$whitelistRepoId", "--repo-browse-path=/", "--auto-repo-delay-ms=3000", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "whitelist-allowed.out") `
        -StdErrPath (Join-Path $LogRoot "whitelist-allowed.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "whitelist allowed browse audit" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo_access_log WHERE repo_id='$whitelistRepoId' AND operator_node_id='$whitelistAllowedNode' AND access_type='BROWSE' AND result_code='0';") -ge 1
    }

    Start-CapturedProcess `
        -FilePath $ClientExe `
        -Arguments @($ServerHost, [string]$ServerPort, "--auto-connect", "--node-id=$whitelistDeniedNode", "--auto-repo-list", "--repo-list-keyword=$whitelistRepoName", "--auto-repo-browse", "--repo-id=$whitelistRepoId", "--repo-browse-path=/", "--auto-repo-delay-ms=3000", "--no-demo-transfer", "--no-repo-demo-flow") `
        -WorkingDirectory $RunRoot `
        -StdOutPath (Join-Path $LogRoot "whitelist-denied.out") `
        -StdErrPath (Join-Path $LogRoot "whitelist-denied.err") | Out-Null

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "whitelist denied browse audit" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_repo_access_log WHERE repo_id='$whitelistRepoId' AND operator_node_id='$whitelistDeniedNode' AND access_type='BROWSE' AND result_code='1403' AND message='repo access denied';") -ge 1
    }

    Wait-Until -TimeoutSec $TimeoutSeconds -Description "whitelist repo list visibility" -Condition {
        [int](Get-Scalar "SELECT COUNT(*) FROM ft_command_log WHERE from_node_id IN ('$whitelistAllowedNode', '$whitelistDeniedNode') AND cmd='REPO_LIST_REQ' AND result_code='0';") -ge 2
    }

    Write-Host "Phase 11 permission matrix verification passed. no_browse=$noBrowseNode path_requester=$pathRequesterNode no_repo=$noRepoNode no_upload=$noUploadSourceNode no_download=$noDownloadTargetNode tenant_repo=$tenantRepoId gateway_repo=$gatewayRepoId whitelist_repo=$whitelistRepoId run_root=$RunRoot"
}
finally {
    foreach ($process in $Processes) {
        if ($process -and -not $process.HasExited) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
}
