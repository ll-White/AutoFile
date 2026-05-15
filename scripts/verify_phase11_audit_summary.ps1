param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$SummaryScript = Join-Path $PSScriptRoot "show_phase11_audit_summary.ps1"
$RunId = Get-Date -Format "yyyyMMddHHmmss"
$NodePrefix = "phase11-audit-$RunId"

if ([string]::IsNullOrWhiteSpace($DbHost) -or
    [string]::IsNullOrWhiteSpace($DbUser) -or
    [string]::IsNullOrWhiteSpace($DbName)) {
    throw "Database options are required. Use -DbHost/-DbUser/-DbName or FILEAUTO_DB_* environment variables."
}
if ([string]::IsNullOrWhiteSpace($DbPort)) {
    $DbPort = "3306"
}
if (-not (Test-Path $SummaryScript)) {
    throw "Audit summary script not found: $SummaryScript"
}

$Mysql = (Get-Command mysql -ErrorAction Stop).Source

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

$sourceNode = "$NodePrefix-source"
$targetNode = "$NodePrefix-target"
$requestId = "$NodePrefix-request"
$repoId = "$NodePrefix-repo"
$taskId = "$NodePrefix-task"
$transferId = "$NodePrefix-transfer"

Invoke-Mysql @"
INSERT INTO ft_command_log (request_id, session_id, from_node_id, to_node_id, msg_type, cmd, result_code, message, body_json)
VALUES
('$requestId-cmd-ok', '', '$sourceNode', '$targetNode', 'CMD', 'NODE_REGISTER_REQ', '0', 'ok', '{"body":{"auth":{"token":"<redacted>"}}}'),
('$requestId-cmd-fail', '', '$sourceNode', '$targetNode', 'CMD', 'TRANSFER_CREATE_REQ', '1404', 'transfer permission denied', '{}');

INSERT INTO ft_browse_log (request_id, operator_node_id, target_node_id, browse_type, browse_path, result_code, message)
VALUES
('$requestId-browse-ok', '$sourceNode', '$targetNode', 'LIST', '/', '0', 'ok'),
('$requestId-browse-fail', '$sourceNode', '$targetNode', 'LIST', '/denied', '1404', 'browse path is not allowed');

INSERT INTO ft_repo_access_log (repo_id, operator_node_id, access_type, request_id, access_path, result_code, message)
VALUES
('$repoId', '$sourceNode', 'BROWSE', '$requestId-repo-ok', '/', '0', 'ok'),
('$repoId', '$sourceNode', 'DOWNLOAD', '$requestId-repo-fail', '/denied.txt', '1403', 'repo access denied');

INSERT INTO ft_transfer_task (task_id, transfer_id, source_node_id, target_node_id, route_mode, route_path, route_hops_json, file_name, file_size, chunk_size, status, error_message)
VALUES
('$taskId-ok', '$transferId-ok', '$sourceNode', '$targetNode', 'RELAY', '', '[]', 'audit-ok.txt', 1, 1024, 'FINISHED', ''),
('$taskId-fail', '$transferId-fail', '$sourceNode', '$targetNode', 'RELAY', '', '[]', 'audit-fail.txt', 1, 1024, 'FAILED', 'audit failure');
"@

$summaryArgs = @{
    DbHost = $DbHost
    DbPort = $DbPort
    DbUser = $DbUser
    DbName = $DbName
    SinceHours = 24
    NodePrefix = $NodePrefix
    Json = $true
}
if (-not [string]::IsNullOrEmpty($DbPassword)) {
    $summaryArgs.DbPassword = $DbPassword
}

$summaryText = & $SummaryScript @summaryArgs
if ($LASTEXITCODE -ne 0) {
    throw "audit summary script failed"
}

$summary = $summaryText | ConvertFrom-Json

if ($summary.commands.total -ne 2 -or $summary.commands.failed -ne 1 -or $summary.commands.redacted_registers -ne 1) {
    throw "unexpected command summary: $summaryText"
}
if ($summary.browse.total -ne 2 -or $summary.browse.failed -ne 1) {
    throw "unexpected browse summary: $summaryText"
}
if ($summary.repo_access.total -ne 2 -or $summary.repo_access.failed -ne 1) {
    throw "unexpected repo access summary: $summaryText"
}
if ($summary.transfers.total -ne 2 -or $summary.transfers.finished -ne 1 -or $summary.transfers.failed -ne 1) {
    throw "unexpected transfer summary: $summaryText"
}

$textArgs = @{
    DbHost = $DbHost
    DbPort = $DbPort
    DbUser = $DbUser
    DbName = $DbName
    SinceHours = 24
    NodePrefix = $NodePrefix
}
if (-not [string]::IsNullOrEmpty($DbPassword)) {
    $textArgs.DbPassword = $DbPassword
}

$textSummary = & $SummaryScript @textArgs
$textSummaryJoined = $textSummary -join "`n"
if ($textSummaryJoined -notmatch "commands total=2 failed=1 redacted_registers=1" -or
    $textSummaryJoined -notmatch "transfers total=2 finished=1 failed=1") {
    throw "unexpected text summary: $textSummaryJoined"
}

Write-Host "Phase 11 audit summary verification passed. node_prefix=$NodePrefix project_root=$ProjectRoot"
