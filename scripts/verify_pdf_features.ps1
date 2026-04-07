param(
    [int]$BenchmarkRows = 10000000,
    [int]$Port = 9140,
    [string]$ServerHost = "127.0.0.1",
    [string]$ServerExe = ".\bin\flexql-server.exe",
    [string]$ApiSmokeExe = ".\bin\api-smoke.exe",
    [string]$ConcurrencySmokeExe = ".\bin\concurrency-smoke.exe",
    [string]$BenchmarkExe = ".\bin\benchmark-flexql.exe"
)

$ErrorActionPreference = "Stop"

function Assert-ExecutableExists {
    param([string]$PathValue, [string]$Label)
    if (-not (Test-Path $PathValue)) {
        throw "$Label not found: $PathValue"
    }
}

function Invoke-TestWithServer {
    param(
        [string]$TestLabel,
        [string]$ServerPath,
        [string[]]$ServerArgs,
        [string]$TestPath,
        [string[]]$TestArgs
    )

    Write-Host "================================================"
    Write-Host "Running: $TestLabel"
    Write-Host "================================================"

    $server = Start-Process -FilePath $ServerPath -ArgumentList $ServerArgs -PassThru -WindowStyle Hidden
    Start-Sleep -Seconds 1

    try {
        & $TestPath @TestArgs
        if ($LASTEXITCODE -ne 0) {
            throw "$TestLabel failed with exit code $LASTEXITCODE"
        }
    }
    finally {
        if ($server -and -not $server.HasExited) {
            Stop-Process -Id $server.Id -Force
        }
    }
}

if ($BenchmarkRows -lt 1) {
    throw "BenchmarkRows must be at least 1."
}

Assert-ExecutableExists -PathValue $ServerExe -Label "Server executable"
Assert-ExecutableExists -PathValue $ApiSmokeExe -Label "API smoke executable"
Assert-ExecutableExists -PathValue $ConcurrencySmokeExe -Label "Concurrency smoke executable"
Assert-ExecutableExists -PathValue $BenchmarkExe -Label "Benchmark executable"

Invoke-TestWithServer `
    -TestLabel "API Smoke Test" `
    -ServerPath $ServerExe `
    -ServerArgs @($Port) `
    -TestPath $ApiSmokeExe `
    -TestArgs @($ServerHost, $Port)

Invoke-TestWithServer `
    -TestLabel "Concurrency Smoke Test" `
    -ServerPath $ServerExe `
    -ServerArgs @($Port) `
    -TestPath $ConcurrencySmokeExe `
    -TestArgs @($ServerHost, $Port)

Invoke-TestWithServer `
    -TestLabel "Benchmark + SQL Subset Test" `
    -ServerPath $ServerExe `
    -ServerArgs @($Port) `
    -TestPath $BenchmarkExe `
    -TestArgs @($BenchmarkRows, $ServerHost, $Port)

Write-Host ""
Write-Host "All PDF feature checks passed."
