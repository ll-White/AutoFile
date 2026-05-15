param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [int]$SinceHours = 24,
    [string]$NodePrefix = "",
    [switch]$Json
)

$ErrorActionPreference = "Stop"

if ([string]::IsNullOrWhiteSpace($DbHost) -or
    [string]::IsNullOrWhiteSpace($DbUser) -or
    [string]::IsNullOrWhiteSpace($DbName)) {
    throw "Database options are required. Use -DbHost/-DbUser/-DbName or FILEAUTO_DB_* environment variables."
}
if ([string]::IsNullOrWhiteSpace($DbPort)) {
    $DbPort = "3306"
}
if ($SinceHours -le 0) {
    throw "SinceHours must be greater than 0."
}

$Mysql = (Get-Command mysql -ErrorAction Stop).Source

function Escape-Sql {
    param([string]$Value)
    if ($null -eq $Value) {
        return ""
    }
    return $Value -replace "\\", "\\\\" -replace "'", "''"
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

function Get-CountLine {
    param([string]$Sql)

    $result = Invoke-Mysql $Sql
    if ($result) {
        return [string]$result
    }
    return ""
}

function Convert-CountLine {
    param(
        [string]$Line,
        [string[]]$Names
    )

    $values = @()
    if (-not [string]::IsNullOrWhiteSpace($Line)) {
        $values = $Line -split "`t"
    }

    $map = [ordered]@{}
    for ($i = 0; $i -lt $Names.Count; ++$i) {
        $value = 0
        if ($i -lt $values.Count -and -not [string]::IsNullOrWhiteSpace($values[$i])) {
            $value = [int64]$values[$i]
        }
        $map[$Names[$i]] = $value
    }
    return $map
}

$escapedPrefix = Escape-Sql $NodePrefix
$commandNodeFilter = ""
$browseNodeFilter = ""
$repoNodeFilter = ""
$transferNodeFilter = ""
if (-not [string]::IsNullOrWhiteSpace($NodePrefix)) {
    $likeValue = "$escapedPrefix%"
    $commandNodeFilter = " AND (from_node_id LIKE '$likeValue' OR to_node_id LIKE '$likeValue')"
    $browseNodeFilter = " AND (operator_node_id LIKE '$likeValue' OR target_node_id LIKE '$likeValue')"
    $repoNodeFilter = " AND operator_node_id LIKE '$likeValue'"
    $transferNodeFilter = " AND (source_node_id LIKE '$likeValue' OR target_node_id LIKE '$likeValue')"
}

$hours = [Math]::Max(1, $SinceHours)

$commandLine = Get-CountLine @"
SELECT COUNT(*),
       COALESCE(SUM(CASE WHEN result_code NOT IN ('', '0') THEN 1 ELSE 0 END), 0),
       COALESCE(SUM(CASE WHEN cmd='NODE_REGISTER_REQ' AND body_json LIKE '%<redacted>%' THEN 1 ELSE 0 END), 0)
FROM ft_command_log
WHERE created_at >= DATE_SUB(NOW(), INTERVAL $hours HOUR)$commandNodeFilter;
"@

$browseLine = Get-CountLine @"
SELECT COUNT(*),
       COALESCE(SUM(CASE WHEN result_code NOT IN ('', '0') THEN 1 ELSE 0 END), 0)
FROM ft_browse_log
WHERE created_at >= DATE_SUB(NOW(), INTERVAL $hours HOUR)$browseNodeFilter;
"@

$repoLine = Get-CountLine @"
SELECT COUNT(*),
       COALESCE(SUM(CASE WHEN result_code NOT IN ('', '0') THEN 1 ELSE 0 END), 0)
FROM ft_repo_access_log
WHERE created_at >= DATE_SUB(NOW(), INTERVAL $hours HOUR)$repoNodeFilter;
"@

$transferLine = Get-CountLine @"
SELECT COUNT(*),
       COALESCE(SUM(CASE WHEN status='FINISHED' THEN 1 ELSE 0 END), 0),
       COALESCE(SUM(CASE WHEN status IN ('FAILED', 'CANCELED', 'EXPIRED') THEN 1 ELSE 0 END), 0)
FROM ft_transfer_task
WHERE created_at >= DATE_SUB(NOW(), INTERVAL $hours HOUR)$transferNodeFilter;
"@

$summary = [ordered]@{
    since_hours = $hours
    node_prefix = $NodePrefix
    commands = Convert-CountLine -Line $commandLine -Names @("total", "failed", "redacted_registers")
    browse = Convert-CountLine -Line $browseLine -Names @("total", "failed")
    repo_access = Convert-CountLine -Line $repoLine -Names @("total", "failed")
    transfers = Convert-CountLine -Line $transferLine -Names @("total", "finished", "failed")
}

if ($Json) {
    $summary | ConvertTo-Json -Depth 4
    return
}

Write-Output "FileAuto audit summary since_hours=$($summary.since_hours) node_prefix=$($summary.node_prefix)"
Write-Output "commands total=$($summary.commands.total) failed=$($summary.commands.failed) redacted_registers=$($summary.commands.redacted_registers)"
Write-Output "browse total=$($summary.browse.total) failed=$($summary.browse.failed)"
Write-Output "repo_access total=$($summary.repo_access.total) failed=$($summary.repo_access.failed)"
Write-Output "transfers total=$($summary.transfers.total) finished=$($summary.transfers.finished) failed=$($summary.transfers.failed)"
