@echo off
REM deploy.bat - copy the built plugin into the game's mods\ directory.
REM
REM This is a thin wrapper around tools\deploy.py so double-clicking still
REM works. The real work (game discovery, the running-process guard, copying
REM mod.json alongside the DLL) lives there.
REM
REM Python matters here: a bare "python" on this machine resolves to the
REM Microsoft Store stub, which exits immediately and silently. tools\deploy.py
REM finds the real interpreter through gamepaths.py, but bat cannot import
REM Python, so we probe the same known location first.
setlocal

set "PY="
if exist "C:\Users\HP\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe" (
    set "PY=C:\Users\HP\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe"
) else (
    where python >nul 2>nul && set "PY=python"
)

if not defined PY (
    echo ERROR: no usable Python found.
    exit /b 1
)

"%PY%" "%~dp0tools\deploy.py" %*
exit /b %errorlevel%
