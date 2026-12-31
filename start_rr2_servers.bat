@echo off
setlocal enabledelayedexpansion
title RR2 (Rec Room 2) Servers - localhost launcher
cd /d "%~dp0"

echo ============================================
echo   RR2 (Rec Room 2) Servers - localhost
echo ============================================
echo.

set "MISSING="

rem ---- Node.js (gateway server, TypeScript) ----
where node >nul 2>nul
if errorlevel 1 (
    echo [WARN] Node.js not found - gateway server will be skipped.
    set "MISSING=!MISSING! node"
) else (
    echo [OK] Node.js found. Installing gateway deps if needed...
    if not exist "gateway-server\node_modules" (
        pushd gateway-server
        call npm install
        popd
    )
    start "RR2 Gateway (TypeScript) :8080" cmd /k "cd /d %~dp0gateway-server && npm start"
)

rem ---- Python (matchmaking service) ----
where python >nul 2>nul
if errorlevel 1 (
    echo [WARN] Python not found - matchmaking service will be skipped.
    set "MISSING=!MISSING! python"
) else (
    echo [OK] Python found.
    start "RR2 Matchmaking (Python) :5000" cmd /k "cd /d %~dp0matchmaking && python matchmaking.py"
)

rem ---- .NET (stats service, C#) ----
where dotnet >nul 2>nul
if errorlevel 1 (
    echo [WARN] .NET SDK not found - stats service will be skipped.
    set "MISSING=!MISSING! dotnet"
) else (
    echo [OK] .NET found.
    start "RR2 Stats (C#) :6000" cmd /k "cd /d %~dp0stats-service && dotnet run"
)

rem ---- C++ physics server: compile once, then run ----
if not exist "physics-server\rr2-physics.exe" (
    where g++ >nul 2>nul
    if errorlevel 1 (
        echo [WARN] g++ not found - physics server skipped ^(install MinGW-w64 or Build Tools^).
        set "MISSING=!MISSING! g++"
    ) else (
        echo [OK] Compiling physics server ^(C++^)...
        pushd physics-server
        g++ -std=c++17 -O2 -o rr2-physics.exe physics_server.cpp -lws2_32
        popd
    )
)
if exist "physics-server\rr2-physics.exe" (
    start "RR2 Physics (C++) :9000" cmd /k "cd /d %~dp0physics-server && rr2-physics.exe"
)

rem ---- C heartbeat daemon: compile once, then run ----
if not exist "heartbeat\rr2-heartbeat.exe" (
    where gcc >nul 2>nul
    if errorlevel 1 (
        echo [WARN] gcc not found - heartbeat daemon skipped ^(install MinGW-w64^).
        set "MISSING=!MISSING! gcc"
    ) else (
        echo [OK] Compiling heartbeat daemon ^(C^)...
        pushd heartbeat
        gcc -O2 -o rr2-heartbeat.exe heartbeat_server.c -lws2_32
        popd
    )
)
if exist "heartbeat\rr2-heartbeat.exe" (
    start "RR2 Heartbeat (C) :9500" cmd /k "cd /d %~dp0heartbeat && rr2-heartbeat.exe"
)

echo.
echo ============================================
echo   All available RR2 services are starting.
echo   Gateway:    ws://localhost:8080
echo   Physics:    tcp://localhost:9000
echo   Matchmaking: http://localhost:5000
echo   Stats:      http://localhost:6000
echo   Heartbeat:  udp://localhost:9500
echo ============================================
if defined MISSING echo   Skipped due to missing tools:!MISSING!
echo.
echo Close each window (or press Ctrl+C in it) to stop that service.
pause
