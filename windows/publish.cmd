@echo off
rem Builds the Release version and publishes it to publish\Floofy: a folder with Floofy.exe, Qt
rem and the MSVC runtime that runs on a PC with nothing installed. Also packs that folder into
rem publish\floofy_<date>_<time>.7z, to copy to the other PCs.
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI\"
set "OUT=%ROOT%publish\Floofy"
set "SEVENZIP=%ProgramFiles%\7-Zip\7z.exe"

if not defined QTDIR (
    echo QTDIR is not set; point it at the Qt install, e.g. C:\Qt\Qt6.
    exit /b 1
)
if not defined VCPKG_ROOT (
    echo VCPKG_ROOT is not set; point it at the vcpkg checkout.
    exit /b 1
)
if not exist "%SEVENZIP%" (
    echo 7-Zip is not installed; "%SEVENZIP%" was not found.
    exit /b 1
)

pushd "%ROOT%"
if not exist "build\CMakeCache.txt" cmake --preset windows || goto :failed
cmake --build --preset deploy || goto :failed
popd

rem Mirror, so files from an older publish do not linger. Robocopy reports success as 0-7.
robocopy "%ROOT%build\deploy\Floofy" "%OUT%" /MIR /NFL /NDL /NJH /NJS /NP >nul
if errorlevel 8 (
    echo Could not copy the files to %OUT%.
    exit /b 1
)

rem A launcher for the published folder. Written here because the mirror above removes
rem whatever the build did not produce.
> "%OUT%\run.cmd" (
    echo @echo off
    echo rem Starts Floofy from this folder. Arguments are passed on, e.g.  run.cmd --profile test
    echo start "" "%%~dp0Floofy.exe" %%*
)

rem From PowerShell, as the format of %%DATE%% and %%TIME%% depends on the Windows language.
for /f %%t in ('powershell -NoProfile -Command "Get-Date -Format yyyyMMdd_HHmmss"') do set "ARCHIVE=%ROOT%publish\floofy_%%t.7z"
"%SEVENZIP%" a -bso0 -bsp0 "%ARCHIVE%" "%OUT%"
if errorlevel 1 (
    echo Could not create %ARCHIVE%.
    exit /b 1
)

echo.
echo Published to %OUT%
echo Packed into %ARCHIVE%
exit /b 0

:failed
popd
echo.
echo Publish failed. If Floofy is running from this checkout, quit it and try again.
exit /b 1
