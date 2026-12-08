@echo off
REM deploy.bat - copy the built mod into the game, if the game is not running.
REM
REM The game directory is resolved in this order:
REM   1. %SN2_DIR%      - the Binaries\Win64 folder itself
REM   2. %SN2_GAME_DIR% - the install root (the folder holding version.json)
REM   3. tools\gamepaths.py - Steam library discovery across all drives
REM
REM So either set SN2_GAME_DIR once, or let the script find Steam by itself.
setlocal enabledelayedexpansion

set "BUILD=%~dp0build\tbs.dll"
set "TARGET="
set "PY=%~dp0tools\gamepaths.py"

if defined SN2_DIR (
    if exist "%SN2_DIR%\Subnautica2-Win64-Test.exe" (
        set "TARGET=%SN2_DIR%"
    ) else (
        echo ERROR: SN2_DIR is set but holds no Subnautica2-Win64-Test.exe:
        echo          %SN2_DIR%
        exit /b 1
    )
) else if defined SN2_GAME_DIR (
    if exist "%SN2_GAME_DIR%\Subnautica2\Binaries\Win64\Subnautica2-Win64-Test.exe" (
        set "TARGET=%SN2_GAME_DIR%\Subnautica2\Binaries\Win64"
    ) else (
        echo ERROR: SN2_GAME_DIR is set but holds no Subnautica2 install:
        echo          %SN2_GAME_DIR%
        exit /b 1
    )
) else (
    for /f "usebackq tokens=1,* delims=:" %%A in (`python "%PY%" 2^>nul ^| findstr /b /c:"game dir"`) do (
        set "TARGET=%%B"
        set "TARGET=!TARGET:~1!"
    )
)

if not defined TARGET (
    echo ERROR: Subnautica 2 install not found.
    echo        Set SN2_GAME_DIR to the install root, e.g.
    echo          set SN2_GAME_DIR=C:\Program Files ^(x86^)\Steam\steamapps\common\Subnautica2
    echo        or SN2_DIR to the Binaries\Win64 folder.
    exit /b 1
)

if not exist "%BUILD%" (
    echo ERROR: %BUILD% is missing. Build first:
    echo          cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
    echo          cmake --build build
    exit /b 1
)

tasklist /FI "IMAGENAME eq Subnautica2-Win64-Test.exe" /NH 2>nul | findstr /I "Subnautica2-Win64-Test.exe" >nul
if not errorlevel 1 (
    echo ERROR: the game is still running. Close it first.
    exit /b 1
)

copy /Y "%BUILD%" "%TARGET%\tbs.dll" >nul
if errorlevel 1 (
    echo ERROR: copy failed.
    exit /b 1
)
echo Deployed to %TARGET%\tbs.dll
del "%TARGET%\sn2minimap.log" 2>nul
echo Log cleared.
endlocal
