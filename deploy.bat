@echo off
REM deploy.bat - copy the built mod into the game, if the game is not running.
setlocal
set "BUILD=%~dp0build\tbs.dll"
set "TARGET=D:\Steam\steamapps\common\Subnautica2\Subnautica2\Binaries\Win64"

tasklist /FI "IMAGENAME eq Subnautica2-Win64-Test.exe" 2>nul | find /I "Subnautica2-Win64-Test.exe" >nul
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
