@echo off
REM ===========================================================================
REM  AETHER: OUTPOST -- build, test and run in one step (Windows)
REM
REM  Double-click this file, or run it from a terminal:
REM      run.bat
REM
REM  It will:
REM    1. find CMake and an MSVC x64 toolset
REM    2. configure and build Release into build\win
REM    3. run the test suite (5 suites, ~290 cases)
REM    4. play the simulation for 10 minutes of world time and print a report
REM    5. render five reference frames of the outpost into output\
REM    6. build the INTERACTIVE excavation game and launch it, if requested
REM
REM  The playable game is AetherExcavationChallenge: a real window with a main
REM  menu, options, an excavator and first/third person views. It is not built by
REM  default because it fetches SDL3 from GitHub once on the first configure, so
REM  it needs network access then. Ask for it explicitly:
REM
REM      run.bat PLAY        (or: run.bat PLAY=1)
REM
REM  AetherGame itself has no window: its rendering is offline to PNG.
REM
REM  The default build is fully vendored: no network access after git pull.
REM  Only PLAY=1 fetches SDL3, once, on its first configure.
REM  Delete build\win at any point to force a clean rebuild.
REM
REM  Environment hooks (diagnostics and the repository's own tests):
REM    AETHER_DRY_RUN=1    stop after toolset detection and print what was found
REM    AETHER_VSWHERE      use this vswhere.exe instead of the default location
REM    FIX_NO_PAUSE=1      exit instead of waiting for a keypress
REM    FIX_EXPECT_TOOLSET  fail unless detection settles on this cl.exe path
REM ===========================================================================
setlocal EnableDelayedExpansion
cd /d "%~dp0"

set "BUILD_DIR=build\win"
set "PLAY_BUILD_DIR=build\win-play"
set "OUT_DIR=output"
set "EXE=%BUILD_DIR%\bin\AetherGame.exe"
set "PLAY_EXE=%PLAY_BUILD_DIR%\bin\AetherExcavationChallenge.exe"
set "FAILED=0"

REM PLAY also builds and launches the playable game. It is a separate build
REM folder because it needs SDL3 and is a different configuration; keeping it
REM apart means the default build stays SDL-free.
REM
REM cmd.exe splits arguments on "=", so "run.bat PLAY=1" arrives as %~1=PLAY and
REM %~2=1 -- a test against "PLAY=1" can never match. Iterating over %* keeps the
REM whole token and accepts both "run.bat PLAY" and "run.bat PLAY=1".
set "WANT_PLAY=0"
for %%a in (%*) do (
    if /i "%%~a"=="PLAY"     set "WANT_PLAY=1"
    if /i "%%~a"=="PLAY=1"   set "WANT_PLAY=1"
    if /i "%%~a"=="--play"   set "WANT_PLAY=1"
)
if "%AETHER_PLAY%"=="1" set "WANT_PLAY=1"

REM Captured here, outside any block: referencing %ProgramFiles(x86)% directly
REM inside a parenthesised block makes cmd fail with "was unexpected at this
REM time", because of the unescaped closing parenthesis in the variable name.
set "PF86=%ProgramFiles(x86)%"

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
REM 2. Find an MSVC x64 toolset.
REM
REM    vswhere is the authoritative source: it enumerates full Visual Studio
REM    installations and standalone Build Tools, wherever they live, and reports
REM    which components are installed. Testing for a directory such as
REM    %ProgramFiles%\Microsoft Visual Studio\2022 is not sufficient: Build Tools
REM    install under Program Files (x86), and either kind of installation can
REM    exist without the C++ workload.
REM
REM    Both layers are used: vswhere to find the installation, and the presence
REM    of cl.exe to prove it can actually compile for x64.
REM ---------------------------------------------------------------------------
set "VSWHERE=%PF86%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" set "VSWHERE=%ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe"
REM Overridable so the detection logic can be exercised with a stub on a machine
REM without Visual Studio (see Tests\Windows\TestRunBatDetection.ps1).
if defined AETHER_VSWHERE set "VSWHERE=%AETHER_VSWHERE%"
set "VSQ_RESULT="
set "VSQ_FILE=%TEMP%\aether_vswhere.txt"
set "VSQ_CMD="
set "VSQ_BASE="
set "VSQ_REQ="
set "VSQ_PROPS="
set "VS_INSTALL="
set "VS_IS_BT="
set "VC_CL="
set "USE_VS=0"
if exist "%VSQ_FILE%" del "%VSQ_FILE%" >nul 2>&1

if not exist "%VSWHERE%" goto :no_vswhere
call :detect_toolset
if errorlevel 1 exit /b 1
if "%USE_VS%"=="1" goto :toolset_found

REM No usable Visual Studio: fall back to an MSVC environment that is already
REM active, for example a "Developer Command Prompt for VS 2022" window.
where cl >nul 2>&1
if errorlevel 1 goto :fail_no_toolset
echo   Toolset  : MSVC x64 from the current environment ^(Ninja^)
goto :toolset_chosen

:toolset_found
echo   Toolset  : MSVC x64
echo   Instance : %VS_INSTALL%
if "%VS_IS_BT%"=="1" echo              ^(standalone Build Tools^)
echo   MSVC     : %VC_CL%

:toolset_chosen

REM A hook for the repository's tests: assert which compiler was picked.
if defined FIX_EXPECT_TOOLSET (
    if /i not "%VC_CL%"=="%FIX_EXPECT_TOOLSET%" (
        echo [TEST FAILURE] expected toolset "%FIX_EXPECT_TOOLSET%"
        echo                   detected "%VC_CL%"
        exit /b 3
    )
    echo   ^(toolset matches FIX_EXPECT_TOOLSET^)
)

REM AETHER_DRY_RUN stops here: useful for checking detection without building.
if "%AETHER_DRY_RUN%"=="1" (
    echo.
    echo   dry run: detection finished, nothing was configured or built.
    echo.
    exit /b 0
)

REM ---------------------------------------------------------------------------
REM 3. Configure
REM ---------------------------------------------------------------------------
echo.
echo [1/5] Configuring...
REM CMAKE_GENERATOR_INSTANCE pins the exact installation, so a machine with both
REM the IDE and Build Tools configures against the instance detected above
REM instead of whichever one CMake happens to pick.
if "%USE_VS%"=="1" (
    call :do_configure -G "Visual Studio 17 2022" -A x64 -DCMAKE_GENERATOR_INSTANCE="%VS_INSTALL%"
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
REM 8. The playable game, only when asked for. Kept in a subroutine and in its
REM    own build folder: turning on AETHER_BUILD_INTERACTIVE changes what CMake
REM    fetches, and the split keeps the default build free of SDL. The first
REM    configure needs network access: SDL3 is downloaded at a pinned tag.
REM    A subroutine rather than an inline block on purpose -- the generator
REM    argument carries the detected instance path, and a path containing
REM    parentheses would break cmd's block parser (see the PF86 note above).
REM ---------------------------------------------------------------------------
if "%WANT_PLAY%"=="1" call :play

REM ---------------------------------------------------------------------------
REM 9. Summary and open the frames
REM ---------------------------------------------------------------------------
echo.
echo ===========================================================================
if "%FAILED%"=="1" (
    echo   BUILD OK  --  SOME CHECKS FAILED ^(see the output above^)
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
if "%WANT_PLAY%"=="1" (
    echo   Play the game:       %PLAY_EXE%
) else (
    echo   Build + play game:  run.bat PLAY=1
)
echo.
echo   Opening the clear and sunset frames...
if exist "%OUT_DIR%\outpost_clear.png"  start "" "%OUT_DIR%\outpost_clear.png"
if exist "%OUT_DIR%\outpost_sunset.png" start "" "%OUT_DIR%\outpost_sunset.png"
echo.
if "%FIX_NO_PAUSE%"=="1" exit /b %FAILED%
echo   Press any key to close this window.
pause >nul
exit /b %FAILED%

REM ===========================================================================
REM  Subroutines
REM ===========================================================================

REM ---------------------------------------------------------------------------
REM :capture
REM
REM  Runs the vswhere command line held in VSQ_CMD, writing stdout to VSQ_FILE,
REM  then reads the first line back into VSQ_RESULT.
REM
REM  Redirection instead of a for /f is deliberate: the executable path and the
REM  version range both contain characters cmd.exe treats specially -- the
REM  parentheses in "Program Files (x86)" and "[17.0,18.0)". A quoted direct
REM  invocation passes them through literally, whereas a for /f backquote line
REM  would need nested quoting that is easy to get subtly wrong.
REM ---------------------------------------------------------------------------
:capture
set "VSQ_RESULT="
!VSQ_CMD! > "%VSQ_FILE%" 2>nul
if not exist "%VSQ_FILE%" exit /b 0
set /p VSQ_RESULT=<"%VSQ_FILE%"
exit /b 0

REM ---------------------------------------------------------------------------
REM :detect_toolset
REM
REM  Sets VS_INSTALL (installation root), VC_CL (path to x64 cl.exe) and
REM  VS_IS_BT (1 for standalone Build Tools). USE_VS=1 on success.
REM  Returns 1 only when an installation exists but cannot compile for x64;
REM  returns 0 with USE_VS=0 when nothing at all was found, so the caller can
REM  fall back to an already-active developer environment.
REM
REM  Why not just probe a directory: vswhere's -products option defaults to
REM  Community, Professional and Enterprise, so a Build Tools installation is
REM  silently omitted unless it is asked for explicitly. Build Tools also install
REM  to Program Files (x86) by default and can be placed anywhere with
REM  --installPath, so a hard-coded path cannot be relied upon. vswhere reads the
REM  installer's own state instead.
REM
REM  Candidates are tried in a fixed order so the result is predictable when
REM  several installations coexist:
REM    1. full Visual Studio 2022 IDE (Community / Professional / Enterprise)
REM    2. standalone Visual Studio 2022 Build Tools
REM    3. any 17.x product reporting the x64 C++ toolset component
REM  Every candidate must also satisfy -requires <VC.Tools.x86.x64>, so an
REM  installation without the C++ compiler is never selected.
REM ---------------------------------------------------------------------------
:detect_toolset
set "VS_INSTALL="
set "VS_IS_BT="
set "VC_CL="
set "USE_VS=0"
set "VSQ_BASE="%VSWHERE%" -nologo -latest -version "[17.0,18.0)""
set "VSQ_REQ=-requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64"
set "VSQ_PROPS=-property installationPath"

REM -- 1. Full Visual Studio 2022 IDE with the x64 C++ toolset.
set "VSQ_CMD=!VSQ_BASE! -products Microsoft.VisualStudio.Product.Community Microsoft.VisualStudio.Product.Professional Microsoft.VisualStudio.Product.Enterprise !VSQ_REQ! !VSQ_PROPS!"
call :capture
if defined VSQ_RESULT set "VS_INSTALL=!VSQ_RESULT!"

REM -- 2. Standalone Build Tools.
if not defined VS_INSTALL (
    set "VSQ_CMD=!VSQ_BASE! -products Microsoft.VisualStudio.Product.BuildTools !VSQ_REQ! !VSQ_PROPS!"
    call :capture
    if defined VSQ_RESULT set "VS_INSTALL=!VSQ_RESULT!"
)

REM -- 3. Any 17.x product reporting the C++ toolset component.
if not defined VS_INSTALL (
    set "VSQ_CMD=!VSQ_BASE! -products * !VSQ_REQ! !VSQ_PROPS!"
    call :capture
    if defined VSQ_RESULT set "VS_INSTALL=!VSQ_RESULT!"
)

if not defined VS_INSTALL exit /b 0

REM Reject a pre-2022 installation if the machine also has one: every VS2022
REM instance path contains the "\2022\" segment and older versions do not.
REM Substring matching is used rather than a pipe into find, because the exit
REM code of a piped command is lost inside a parenthesised block.
set "VS_IS2022="
if not "!VS_INSTALL:\2022\=!"=="!VS_INSTALL!" set "VS_IS2022=1"
if not defined VS_IS2022 exit /b 0

REM -- 3b. Report the kind of installation from its real product id instead of
REM        assuming it, so "(standalone Build Tools)" is only printed when true.
set "VSQ_CMD=!VSWHERE! -nologo -latest -products * !VSQ_REQ! -property productId"
call :capture
set "VS_IS_BT=0"
if /i "!VSQ_RESULT!"=="Microsoft.VisualStudio.Product.BuildTools" set "VS_IS_BT=1"

REM -- 4. Verify the compiler exists, not just the installation. vswhere can
REM       locate cl.exe directly; -requires already constrains the instance to
REM       one that carries the x64 toolset, which is what makes this meaningful.
set "VSQ_CMD=!VSWHERE! -nologo -latest !VSQ_REQ! -find VC\Tools\MSVC\*\bin\Hostx64\x64\cl.exe"
call :capture
if defined VSQ_RESULT (
    set "VC_CL=!VSQ_RESULT!"
    set "USE_VS=1"
    exit /b 0
)

REM -- 5. Fall back to the newest toolset directory inside the instance.
set "VC_VER="
for /f "usebackq delims=" %%V in (`dir /b /ad /o-n "!VS_INSTALL!\VC\Tools\MSVC" 2^>nul`) do if not defined VC_VER set "VC_VER=%%V"
if defined VC_VER (
    if exist "!VS_INSTALL!\VC\Tools\MSVC\!VC_VER!\bin\Hostx64\x64\cl.exe" (
        set "VC_CL=!VS_INSTALL!\VC\Tools\MSVC\!VC_VER!\bin\Hostx64\x64\cl.exe"
        set "USE_VS=1"
        exit /b 0
    )
)

REM -- 6. The installation exists but has no x64 compiler.
echo.
echo [ERROR] Found a Visual Studio 2022 installation without an x64 C++ compiler:
echo           !VS_INSTALL!
echo.
echo   The "Desktop development with C++" workload is not installed for it.
echo   Open Visual Studio Installer, choose Modify on that installation, tick
echo   "Desktop development with C++" and apply. Then run run.bat again.
echo   See Docs\BUILD_WINDOWS.md.
echo.
exit /b 1

REM ---------------------------------------------------------------------------
REM :play -- configure, build and launch the interactive excavation game.
REM  Sets FAILED=1 on a build failure so the exit code reflects it, but a
REM  missing network on the first configure is only a warning: the rest of the
REM  script (tests, simulation, frames) has already succeeded at this point.
REM ---------------------------------------------------------------------------
:play
echo.
echo [play] Configuring the interactive game in %PLAY_BUILD_DIR% ...
call :do_play_configure
if errorlevel 1 (
    echo.
    echo [WARNING] Could not configure the interactive game.
    echo           The first configure downloads SDL3 from GitHub, so this step
    echo           needs network access. Everything else above still succeeded.
    exit /b 1
)
echo [play] Building AetherExcavationChallenge...
cmake --build "%PLAY_BUILD_DIR%" --config Release --parallel --target AetherExcavationChallenge
if errorlevel 1 (
    echo [WARNING] The interactive game failed to build ^(see the compiler output above^).
    set "FAILED=1"
    exit /b 1
)
if not exist "%PLAY_EXE%" (
    echo [WARNING] Built, but the executable was not found at:
    echo           %PLAY_EXE%
    set "FAILED=1"
    exit /b 1
)
echo.
echo [play] Launching the game.
echo        Main menu: BEGIN EXCAVATION.
echo        WASD move / drive, SPACE scoop, Q dump, E enter or exit,
echo        C first or third person, ESC pause.
echo        Close the game window to return here.
echo.
start "" /wait "%PLAY_EXE%"
exit /b 0

REM ---------------------------------------------------------------------------
REM :do_play_configure -- one cmake invocation, generator chosen by detection.
REM ---------------------------------------------------------------------------
:do_play_configure
if "%USE_VS%"=="1" (
    cmake -S . -B "%PLAY_BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 -DCMAKE_GENERATOR_INSTANCE="%VS_INSTALL%" -DAETHER_BUILD_INTERACTIVE=ON -DAETHER_BUILD_TESTS=OFF -DAETHER_BUILD_EDITOR=OFF -DAETHER_BUILD_TOOLS=OFF
) else (
    cmake -S . -B "%PLAY_BUILD_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DAETHER_BUILD_INTERACTIVE=ON -DAETHER_BUILD_TESTS=OFF -DAETHER_BUILD_EDITOR=OFF -DAETHER_BUILD_TOOLS=OFF
)
exit /b %errorlevel%

REM ---------------------------------------------------------------------------
REM :do_configure [generator args...]
REM The generator arguments arrive in %*, so quoted values containing spaces
REM survive intact. One cmake invocation, no nested-quote guessing.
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

REM ===========================================================================
REM  Failure paths
REM ===========================================================================

REM ---------------------------------------------------------------------------
REM :no_vswhere -- the Visual Studio Installer is absent, so neither the IDE nor
REM Build Tools has ever been installed on this machine.
REM ---------------------------------------------------------------------------
:no_vswhere
echo.
echo [ERROR] The Visual Studio Installer was not found, so no MSVC toolset is
echo         available. Expected it at one of:
echo           %PF86%\Microsoft Visual Studio\Installer\vswhere.exe
echo           %ProgramFiles%\Microsoft Visual Studio\Installer\vswhere.exe
echo.
echo   Install the Build Tools ^(smallest option, includes the compiler^):
echo       winget install -e --id Microsoft.VisualStudio.2022.BuildTools
echo.
echo   Tick "Desktop development with C++" in the installer, then close this
echo   window and run run.bat again. See Docs\BUILD_WINDOWS.md.
echo.
if "%FIX_NO_PAUSE%"=="1" exit /b 1
pause
exit /b 1

REM ---------------------------------------------------------------------------
REM :fail_no_toolset -- vswhere exists but reported nothing usable, and no
REM developer environment is active in this window.
REM ---------------------------------------------------------------------------
:fail_no_toolset
echo.
echo [ERROR] No MSVC x64 C++ compiler found.
echo.
echo   Neither Visual Studio 2022 nor the standalone Build Tools were found with
echo   the "Desktop development with C++" workload. Two options:
echo.
echo     a^) Install the Build Tools:
echo          winget install -e --id Microsoft.VisualStudio.2022.BuildTools
echo        Tick "Desktop development with C++" during installation.
echo.
echo     b^) If a toolset is installed, open "Developer Command Prompt for VS 2022"
echo        and run run.bat from there.
echo.
echo   See Docs\BUILD_WINDOWS.md.
echo.
if "%FIX_NO_PAUSE%"=="1" exit /b 1
pause
exit /b 1

REM ---------------------------------------------------------------------------
:fail_configure
echo.
echo [ERROR] CMake could not configure the project. The reason is above.
echo.
echo   If the build folder was created by a different compiler or generator,
echo   configure cannot reuse it. Wipe it and retry:
echo       rmdir /s /q %BUILD_DIR%
echo.
if "%FIX_NO_PAUSE%"=="1" exit /b 1
pause
exit /b 1

REM ---------------------------------------------------------------------------
:fail_build
echo.
echo [ERROR] The build failed. The compiler error is above.
echo         A clean rebuild fixes most stale-cache problems:
echo             rmdir /s /q %BUILD_DIR%
echo.
if "%FIX_NO_PAUSE%"=="1" exit /b 1
pause
exit /b 1
