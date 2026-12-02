@echo off
setlocal

rem Locate dockermake.bat in an immediate child directory of this script.
rem Example: Downloads\nugget\dockermake.bat when this script is in Downloads.

set "DOCKERMAKE="
for /d %%D in ("%~dp0*") do (
    if not defined DOCKERMAKE if exist "%%~fD\dockermake.bat" set "DOCKERMAKE=%%~fD\dockermake.bat"
)

if not defined DOCKERMAKE (
    echo ERROR: Could not find dockermake.bat in any folder directly inside:
    echo "%~dp0"
    echo.
    echo Expected something like: "%~dp0nugget\dockermake.bat"
    exit /b 1
)

where docker >nul 2>nul
if errorlevel 1 (
    echo ERROR: Docker was not found in PATH.
    echo Install Docker Desktop, start it, and try again.
    exit /b 1
)

for %%F in ("%DOCKERMAKE%") do set "REPOROOT=%%~dpF"
pushd "%REPOROOT%"
if errorlevel 1 (
    echo ERROR: Could not enter repository directory.
    exit /b 1
)

call "%DOCKERMAKE%" -C openbios OPENBIOS_SHELL=shello
set "BUILD_EXIT=%ERRORLEVEL%"
popd
exit /b %BUILD_EXIT%
