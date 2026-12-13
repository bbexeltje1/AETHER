@echo off
REM ---------------------------------------------------------------------------
REM  force-pull.bat -- get this checkout to the tip of a branch, without trusting
REM                   whatever state git's remote-tracking refs are in.
REM
REM  Motivation: "git pull" reported "Already up to date" while the working tree
REM  was 16 commits behind dev. A plain pull can only update from the
REM  remote-tracking ref, so if that ref is stale or missing it has nothing to do
REM  and truthfully says so. This script fetches the branch directly into a local
REM  ref, which cannot be confused that way, and then hard-resets onto it.
REM
REM  It discards uncommitted changes. Run it when your working tree has nothing
REM  you care about (check with "git status" first).
REM
REM      force-pull.bat            -> dev
REM      force-pull.bat dev        -> dev
REM      force-pull.bat some-branch
REM ---------------------------------------------------------------------------
setlocal EnableDelayedExpansion
cd /d "%~dp0"

set "BRANCH=%~1"
if not defined BRANCH set "BRANCH=dev"

echo.
echo ===========================================================================
echo   AETHER: force-pull
echo ===========================================================================
echo   branch : !BRANCH!
echo   repo   : %CD%
echo.

where git >nul 2>nul
if errorlevel 1 (
    echo [ERROR] git was not found on PATH.
    exit /b 1
)

echo [1/4] Fetching !BRANCH! directly (not via the tracking ref)...
git fetch origin "refs/heads/!BRANCH!:refs/remotes/origin/!BRANCH!" --force
if errorlevel 1 (
    echo.
    echo [ERROR] fetch failed. If this is an authentication problem, reconnect
    echo         GitHub in the browser and try again.
    exit /b 1
)

echo.
echo [2/4] Checking out !BRANCH!...
git checkout "!BRANCH!" 2>nul
if errorlevel 1 (
    git checkout -b "!BRANCH!" "origin/!BRANCH!"
    if errorlevel 1 (
        echo [ERROR] could not check out !BRANCH!.
        exit /b 1
    )
)

echo.
echo [3/4] Resetting to origin/!BRANCH! ...
git reset --hard "origin/!BRANCH!"
if errorlevel 1 (
    echo [ERROR] reset failed.
    exit /b 1
)

echo.
echo [4/4] Now at:
git --no-pager log --oneline -1
echo.
echo   If the line above does not mention the change you expected, the branch
echo   itself does not contain it and that is worth reporting.
echo.
echo   Next: run.bat
echo.
exit /b 0
