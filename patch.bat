@echo off
rem Writes everything in this folder that differs from the last commit into tolken.patch, new
rem files included. While there is no commit yet, that is the whole repository.
rem Apply it elsewhere with:  git apply --index tolken.patch
rem
rem Nothing is staged or committed here: the files are collected in a temporary index, so the
rem repository is left exactly as it was.
setlocal
pushd "%~dp0"
set "GIT_INDEX_FILE=%~dp0.git\patch-index"
if exist "%GIT_INDEX_FILE%" del "%GIT_INDEX_FILE%"

rem Compare with the last commit, or with git's empty tree while there is none.
set "BASE=HEAD"
git rev-parse --verify --quiet HEAD >nul || set "BASE=4b825dc642cb6eb9a060e54bf8d69288fbee4904"

git add -A && git diff --cached %BASE% --binary --output=floofy.patch
set "RESULT=%ERRORLEVEL%"

del "%GIT_INDEX_FILE%"
popd
if not "%RESULT%"=="0" exit /b %RESULT%
echo Wrote %~dp0tolken.patch
