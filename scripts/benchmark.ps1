param(
    [int]$Rows = 10000000,
    [int]$Port = 9100,
    [int]$BatchSize = 0,
    [string]$ServerHost = "127.0.0.1",
    [string]$ServerExe = ".\bin\flexql-server.exe",
    [string]$BenchmarkExe = ".\bin\benchmark-flexql.exe",
    [string]$LogFile = ".\data\benchmark-results.txt"
)

$ErrorActionPreference = "Stop"

if ($Rows -lt 1) {
    throw "Rows must be at least 1."
}

if ($BatchSize -lt 0) {
    throw "BatchSize must be >= 0."
}

if (-not (Test-Path $ServerExe)) {
    throw "Server executable not found: $ServerExe"
}

if (-not (Test-Path $BenchmarkExe)) {
    throw "Benchmark executable not found: $BenchmarkExe"
}

$logDir = Split-Path -Parent $LogFile
if ($logDir -and -not (Test-Path $logDir)) {
    New-Item -ItemType Directory -Force -Path $logDir | Out-Null
}

$server = Start-Process -FilePath $ServerExe -ArgumentList $Port -PassThru -WindowStyle Hidden
Start-Sleep -Seconds 1

try {
    $benchArgs = @($Rows, $ServerHost, $Port)
    if ($BatchSize -gt 0) {
        $benchArgs += $BatchSize
    }

    & $BenchmarkExe @benchArgs 2>&1 | Tee-Object -FilePath $LogFile
    $exitCode = $LASTEXITCODE
    exit $exitCode
}
finally {
    if ($server -and -not $server.HasExited) {
        Stop-Process -Id $server.Id -Force
    }
}
