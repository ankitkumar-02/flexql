@echo off
setlocal

echo.
echo ================================================
echo   FlexQL Build Script for Visual Studio (MSVC)
echo ================================================
echo.

REM ---- Check that cl.exe is available ----
where cl >nul 2>&1
if %ERRORLEVEL% NEQ 0 (
    echo ERROR: cl.exe not found!
    echo.
    echo Please run this script from the
    echo "Developer Command Prompt for VS"
    echo NOT from the regular cmd or PowerShell.
    echo.
    echo How to find it:
    echo   Press Windows key -^> search for:
    echo   "Developer Command Prompt"
    echo.
    pause
    exit /b 1
)

REM ---- Ensure output/runtime folders exist ----
if not exist bin mkdir bin
if not exist build mkdir build
if not exist config mkdir config
if not exist scripts mkdir scripts
if not exist tests mkdir tests
if not exist data mkdir data
if not exist data\tables mkdir data\tables
if not exist data\indexes mkdir data\indexes
if not exist data\wal mkdir data\wal

REM ---- Collect all source files ----
set INCLUDE_DIRS=/I include\common /I include\network /I include\parser /I include\query /I include\storage /I include\index /I include\cache /I include\expiration /I include\concurrency /I include\utils

set SERVER_SOURCES=^
    src\network\network.cpp ^
    src\storage\storage.cpp ^
    src\cache\cache.cpp ^
    src\expiration\expiration.cpp ^
    src\index\index.cpp ^
    src\parser\parser.cpp ^
    src\query\query.cpp ^
    src\server\server.cpp

set CLIENT_SOURCES=^
    src\network\network.cpp ^
    src\parser\parser.cpp ^
    src\client\flexql.cpp ^
    src\client\client.cpp

set API_TEST_SOURCES=^
    src\network\network.cpp ^
    src\parser\parser.cpp ^
    src\client\flexql.cpp ^
    tests\api_smoke.cpp

set CONCURRENCY_TEST_SOURCES=^
    src\network\network.cpp ^
    src\parser\parser.cpp ^
    src\client\flexql.cpp ^
    tests\concurrency_smoke.cpp

set BENCHMARK_SOURCES=^
    src\network\network.cpp ^
    src\parser\parser.cpp ^
    src\client\flexql.cpp ^
    tests\benchmark_flexql.cpp

REM ---- Compile Server ----
echo [1/4] Compiling FlexQL Server...
echo.
cl /EHsc /std:c++17 /O2 /W3 ^
    %INCLUDE_DIRS% ^
    %SERVER_SOURCES% ^
    /Fe:bin\flexql-server.exe ^
    ws2_32.lib

if %ERRORLEVEL% NEQ 0 (
    echo.
    echo *** Server compilation FAILED ***
    echo Look at the errors above and let me know what they say.
    pause
    exit /b 1
)

echo.
echo [OK] Server compiled: bin\flexql-server.exe
echo.

REM ---- Compile Client ----
echo [2/4] Compiling FlexQL Client...
echo.
cl /EHsc /std:c++17 /O2 /W3 ^
    %INCLUDE_DIRS% ^
    %CLIENT_SOURCES% ^
    /Fe:bin\flexql-client.exe ^
    ws2_32.lib

if %ERRORLEVEL% NEQ 0 (
    echo.
    echo *** Client compilation FAILED ***
    echo Look at the errors above and let me know what they say.
    pause
    exit /b 1
)

echo.
echo [OK] Client compiled: bin\flexql-client.exe

echo.
echo [3/4] Compiling FlexQL API Smoke Test...
echo.
cl /EHsc /std:c++17 /O2 /W3 ^
    %INCLUDE_DIRS% ^
    %API_TEST_SOURCES% ^
    /Fe:bin\api-smoke.exe ^
    ws2_32.lib

if %ERRORLEVEL% NEQ 0 (
    echo.
    echo *** API smoke test compilation FAILED ***
    pause
    exit /b 1
)

echo.
echo [OK] API smoke test compiled: bin\api-smoke.exe

echo.
echo [4/5] Compiling FlexQL Benchmark Runner...
echo.
cl /EHsc /std:c++17 /O2 /W3 ^
    %INCLUDE_DIRS% ^
    %BENCHMARK_SOURCES% ^
    /Fe:bin\benchmark-flexql.exe ^
    ws2_32.lib

if %ERRORLEVEL% NEQ 0 (
    echo.
    echo *** Benchmark runner compilation FAILED ***
    pause
    exit /b 1
)

echo.
echo [OK] Benchmark runner compiled: bin\benchmark-flexql.exe

echo.
echo [5/5] Compiling FlexQL Concurrency Smoke Test...
echo.
cl /EHsc /std:c++17 /O2 /W3 ^
    %INCLUDE_DIRS% ^
    %CONCURRENCY_TEST_SOURCES% ^
    /Fe:bin\concurrency-smoke.exe ^
    ws2_32.lib

if %ERRORLEVEL% NEQ 0 (
    echo.
    echo *** Concurrency smoke test compilation FAILED ***
    pause
    exit /b 1
)

echo.
echo [OK] Concurrency smoke test compiled: bin\concurrency-smoke.exe

echo.
echo ================================================
echo   BUILD SUCCESSFUL!
echo ================================================
echo.
echo HOW TO RUN:
echo.
echo   Step 1 - Open a terminal, go to this folder, run:
echo            bin\flexql-server.exe
echo.
echo   Step 2 - Open ANOTHER terminal, go to this folder, run:
echo            bin\flexql-client.exe 127.0.0.1 9000
echo.
echo   Step 3 - Try these commands in the client:
echo.
echo     CREATE TABLE STUDENT(ID INT PRIMARY KEY NOT NULL, NAME VARCHAR(50) NOT NULL);
echo     INSERT INTO STUDENT VALUES(1,'Alice');
echo     INSERT INTO STUDENT VALUES(2,'Bob');
echo     SELECT * FROM STUDENT;
echo     SELECT * FROM STUDENT WHERE ID = 1;
echo     .exit
echo.
echo   Step 4 - Automatic benchmark/test run:
echo            powershell -ExecutionPolicy Bypass -File scripts\benchmark.ps1 -Rows 10000000
echo.
echo   Step 5 - Full PDF feature verification:
echo            powershell -ExecutionPolicy Bypass -File scripts\verify_pdf_features.ps1 -BenchmarkRows 10000000
echo.
pause
endlocal
