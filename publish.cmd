@echo off
rem Builds the Release version and publishes it to publish\Floofy: a folder with Floofy.exe, Qt
rem and the MSVC runtime that runs on a PC with nothing installed. Copy that folder to the
rem other PCs.
setlocal
set "ROOT=%~dp0"
set "OUT=%ROOT%publish\Floofy"

if not defined QTDIR (
    echo QTDIR is not set; point it at the Qt install, e.g. C:\Qt\Qt6.
    exit /b 1
)
if not defined VCPKG_ROOT (
    echo VCPKG_ROOT is not set; point it at the vcpkg checkout.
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

echo.
echo Published to %OUT%
exit /b 0

:failed
popd
echo.
echo Publish failed. If Floofy is running from this checkout, quit it and try again.
exit /b 1
