@echo off
REM ===========================================================================
REM  AETHER: OUTPOST -- build, test and run in one step (Windows)
REM
REM  Double-click this file, or run it from a terminal:
REM      run.bat
REM
REM  It will:
REM    1. find CMake and a C++ compiler
REM    2. configure and build Release into build\win
REM    3. run the test suite (5 suites, ~290 cases)
REM    4. play the simulation for 10 minutes of world time and print a report
REM    5. render five reference frames of the outpost into output\
REM    6. open two of them and keep this window open with a summary
REM
REM  There is no game window yet: rendering is offline to PNG (see ROADMAP.md).
REM  "Running the game" today means the fixed-step world simulation plus frames.
REM
REM  Everything is vendored, so no network access is needed after git pull.
REM  Delete build\win at any point to force a clean rebuild.
REM ===========================================================================
setlocal EnableDelayedExpansion
cd /d "%~dp0"

set "BUILD_DIR=build\win"
set "OUT_DIR=output"
set "EXE=%BUILD_DIR%\bin\AetherGame.exe"
set "FAILED=0"

echo.
echo ===========================================================================
echo   AETHER: OUTPOST -- build and test
echo ===========================================================================
echo   repo    : %CD%
echo   build   : %BUILD_DIR%
echo   output  : %OUT_DIR%
echo.

REM ---------------------------------------------------------------------------
REM 1. CMake must exist before anything else is worth doing.
REM ---------------------------------------------------------------------------
set "CMAKE_VER="
for /f "delims=" %%v in ('cmake --version 2^>nul') do (
    if not defined CMAKE_VER set "CMAKE_VER=%%v"
)
if not defined CMAKE_VER (
    echo [ERROR] CMake was not found on PATH.
    echo.
    echo   Install it, then close this window and run run.bat again:
    echo       winget install -e --id Kitware.CMake
    echo.
    echo   Or download from https://cmake.org/download/ and tick
    echo   "Add CMake to the system PATH".
    echo.
    pause
    exit /b 1
)
echo   CMake    : %CMAKE_VER%

REM ---------------------------------------------------------------------------
REM 2. Choose a generator.
REM    Visual Studio 2022 is preferred because it needs no preconfigured shell.
REM    If it is absent but an MSVC environment is already active, use Ninja.
REM ---------------------------------------------------------------------------
set "VS2022_DIR=%ProgramFiles%\Microsoft Visual Studio\2022"
set "CFG_GEN_ARGS="
set "USE_VS=0"
if exist "%VS2022_DIR%" set "USE_VS=1"

if "%USE_VS%"=="1" (
    echo   Compiler : Visual Studio 2022, x64
    echo.
    echo            If configure fails with "could not find any instance of Visual
    echo            Studio", the C++ workload is missing. Open Visual Studio
    echo            Installer, choose Modify, and tick "Desktop development with C++".
) else (
    where cl >nul 2>&1
    if errorlevel 1 (
        echo.
        echo [ERROR] No C++ compiler found.
        echo.
        echo   Neither Visual Studio 2022 with the C++ workload nor an MSVC
        echo   environment is available. The simplest fix:
        echo.
        echo       winget install -e --id Microsoft.VisualStudio.2022.BuildTools
        echo.
        echo   In the installer tick "Desktop development with C++", then close
        echo   this window and run run.bat again.
        echo.
        pause
        exit /b 1
    )
    echo   Compiler : MSVC via Ninja, Release
)

REM ---------------------------------------------------------------------------
REM 3. Configure
REM ---------------------------------------------------------------------------
echo.
echo [1/5] Configuring...
if "%USE_VS%"=="1" (
    call :do_configure -G "Visual Studio 17 2022" -A x64
) else (
    call :do_configure -G Ninja -DCMAKE_BUILD_TYPE=Release
)
if errorlevel 1 goto :fail_configure

REM ---------------------------------------------------------------------------
REM 4. Build
REM ---------------------------------------------------------------------------
echo.
echo [2/5] Building... ^(the first build takes a few minutes; later runs are incremental^)
cmake --build "%BUILD_DIR%" --config Release --parallel
if errorlevel 1 goto :fail_build
if not exist "%EXE%" goto :fail_build

REM ---------------------------------------------------------------------------
REM 5. Test
REM ---------------------------------------------------------------------------
echo.
echo [3/5] Running the tests...
ctest --test-dir "%BUILD_DIR%" -C Release --output-on-failure
if errorlevel 1 (
    echo.
    echo [WARNING] Some tests failed. The game still runs, but please report the
    echo           output above -- that is a real bug.
    set "FAILED=1"
)

REM ---------------------------------------------------------------------------
REM 6. Play the simulation. 600 s of world time = 36 000 fixed steps, which shows
REM    weather transitions, solar output falling off and the battery filling.
REM ---------------------------------------------------------------------------
echo.
echo [4/5] Simulating 600 s of world time...
echo.
"%EXE%" --simulate 600
if errorlevel 1 (
    echo [WARNING] The simulation run reported a failure.
    set "FAILED=1"
)

REM ---------------------------------------------------------------------------
REM 7. Render frames. The renderer is pure CPU code: no GPU or display needed.
REM ---------------------------------------------------------------------------
echo.
echo [5/5] Rendering frames into %OUT_DIR% ...
if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
call :render clear  --dust 0.00 --daylight 0.85
call :render storm  --dust 0.50 --daylight 0.62
call :render sunset --dust 0.08 --daylight 0.18
call :render ground --dust 0.15 --daylight 0.78 --ground-view
call :render debug  --dust 0.00 --daylight 0.85 --debug-draw

REM ---------------------------------------------------------------------------
REM 8. Summary and open the frames
REM ---------------------------------------------------------------------------
echo.
echo ===========================================================================
if "%FAILED%"=="1" (
    echo   BUILD OK  --  SOME TESTS FAILED ^(see the output above^)
) else (
    echo   BUILD OK  --  ALL TESTS PASSED
)
echo ===========================================================================
echo.
echo   Frames written:
for %%f in ("%OUT_DIR%\outpost_*.png") do echo       %%~ff
echo.
echo   Simulation report:   %EXE% --simulate 600
echo   Custom render:       %EXE% --render my.png --dust 0.8 --daylight 0.3 --width 1920 --height 1080
echo   All options:         %EXE% --help
echo.
echo   Opening the clear and sunset frames...
if exist "%OUT_DIR%\outpost_clear.png"  start "" "%OUT_DIR%\outpost_clear.png"
if exist "%OUT_DIR%\outpost_sunset.png" start "" "%OUT_DIR%\outpost_sunset.png"
echo.
echo   Press any key to close this window.
pause >nul
exit /b %FAILED%

REM ---------------------------------------------------------------------------
REM :do_configure [generator args...]
REM The generator arguments arrive in %*, so quoted values with spaces survive
REM intact. One cmake invocation, no nested-quote guessing.
REM ---------------------------------------------------------------------------
:do_configure
cmake -S . -B "%BUILD_DIR%" %* -DAETHER_BUILD_TESTS=ON -DAETHER_BUILD_EDITOR=OFF -DAETHER_BUILD_TOOLS=OFF
exit /b %errorlevel%

REM ---------------------------------------------------------------------------
REM :render ^<name^> [flags...]   writes %OUT_DIR%\outpost_^<name^>.png
REM ---------------------------------------------------------------------------
:render
set "R_NAME=%~1"
set "R_FLAGS=%~2 %~3 %~4 %~5 %~6 %~7"
"%EXE%" --render "%OUT_DIR%\outpost_%R_NAME%.png" --simulate 60 %R_FLAGS% >nul 2>&1
if errorlevel 1 (
    echo    - %R_NAME%: FAILED
    echo      run this to see why:
    echo        "%EXE%" --render "%OUT_DIR%\outpost_%R_NAME%.png" --simulate 60 %R_FLAGS%
) else (
    echo    - %R_NAME%: %OUT_DIR%\outpost_%R_NAME%.png
)
exit /b 0

REM ---------------------------------------------------------------------------
:fail_configure
echo.
echo [ERROR] CMake could not configure the project. The reason is above.
echo         If the build folder is stale or half-written, wipe it and retry:
echo             rmdir /s /q %BUILD_DIR%
echo.
pause
exit /b 1

REM ---------------------------------------------------------------------------
:fail_build
echo.
echo [ERROR] The build failed. The compiler error is above.
echo         A clean rebuild fixes most stale-cache problems:
echo             rmdir /s /q %BUILD_DIR%
echo.
pause
exit /b 1
