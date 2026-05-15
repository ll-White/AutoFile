param(
    [string]$DbHost = $env:FILEAUTO_DB_HOST,
    [string]$DbPort = $env:FILEAUTO_DB_PORT,
    [string]$DbUser = $env:FILEAUTO_DB_USER,
    [string]$DbPassword = $env:FILEAUTO_DB_PASSWORD,
    [string]$DbName = $env:FILEAUTO_DB_NAME,
    [string]$ServerHost = "127.0.0.1",
    [int]$BaseServerPort = 29410,
    [int]$TimeoutSeconds = 60,
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"

$ProjectRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$BuildRoot = Join-Path $ProjectRoot "build"

if ([string]::IsNullOrWhiteSpace($DbHost) -or
    [string]::IsNullOrWhiteSpace($DbUser) -or
    [string]::IsNullOrWhiteSpace($DbName)) {
    throw "Database options are required. Use -DbHost/-DbUser/-DbName or FILEAUTO_DB_* environment variables."
}
if ([string]::IsNullOrWhiteSpace($DbPort)) {
    $DbPort = "3306"
}
if (-not (Test-Path $BuildRoot)) {
    throw "Build directory not found: $BuildRoot"
}

$scenarios = @(
    @{ Name = "ack-retry"; Script = "verify_phase10_ack_retry.ps1"; PortOffset = 0; Timeout = $TimeoutSeconds },
    @{ Name = "reconnect-resume"; Script = "verify_phase10_reconnect_resume.ps1"; PortOffset = 1; Timeout = [Math]::Max($TimeoutSeconds, 60) },
    @{ Name = "checksum-fail"; Script = "verify_phase10_checksum_fail.ps1"; PortOffset = 2; Timeout = $TimeoutSeconds },
    @{ Name = "target-reject"; Script = "verify_phase10_target_reject.ps1"; PortOffset = 3; Timeout = $TimeoutSeconds },
    @{ Name = "repo-access"; Script = "verify_phase10_repo_access.ps1"; PortOffset = 4; Timeout = $TimeoutSeconds },
    @{ Name = "repo-download"; Script = "verify_phase10_repo_download.ps1"; PortOffset = 5; Timeout = [Math]::Max($TimeoutSeconds, 60) }
)

if (-not $SkipBuild) {
    Write-Host "Building FileAuto before Phase 10 verification..."
    cmake --build $BuildRoot
    if ($LASTEXITCODE -ne 0) {
        throw "cmake build failed"
    }
}

$startedAt = Get-Date
foreach ($scenario in $scenarios) {
    $scriptPath = Join-Path $PSScriptRoot $scenario.Script
    if (-not (Test-Path $scriptPath)) {
        throw "Verification script not found: $scriptPath"
    }

    $serverPort = $BaseServerPort + [int]$scenario.PortOffset
    Write-Host "Running Phase 10 verification: $($scenario.Name) on port $serverPort"
    $args = @(
        "-ExecutionPolicy", "Bypass",
        "-File", $scriptPath,
        "-DbHost", $DbHost,
        "-DbPort", $DbPort,
        "-DbUser", $DbUser,
        "-DbName", $DbName,
        "-ServerHost", $ServerHost,
        "-ServerPort", [string]$serverPort,
        "-TimeoutSeconds", [string]$scenario.Timeout
    )
    if (-not [string]::IsNullOrEmpty($DbPassword)) {
        $args += @("-DbPassword", $DbPassword)
    }

    & powershell @args
    if ($LASTEXITCODE -ne 0) {
        throw "Phase 10 verification failed: $($scenario.Name)"
    }
}

$elapsed = (Get-Date) - $startedAt
Write-Host ("Phase 10 full verification passed in {0:N1}s." -f $elapsed.TotalSeconds)
