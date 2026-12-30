@echo off
rem Starts Floofy from this checkout (Release build; builds it the first time).
rem After changing the code, rebuild with: cmake --build --preset release
rem Arguments are passed on, e.g.  run.cmd --profile test
rem
rem For another PC, make a folder that needs nothing installed:
rem   cmake --build --preset deploy     ->  build\deploy\Floofy
setlocal
for %%I in ("%~dp0..") do set "ROOT=%%~fI\"
set "EXE=%ROOT%build\Release\Floofy.exe"

if not defined QTDIR (
    echo QTDIR is not set; point it at the Qt install, e.g. C:\Qt\Qt6.
    exit /b 1
)

if not exist "%EXE%" (
    pushd "%ROOT%"
    cmake --preset windows && cmake --build --preset release
    popd
    if not exist "%EXE%" exit /b 1
)

set "PATH=%QTDIR%\bin;%PATH%"
start "" "%EXE%" %*
