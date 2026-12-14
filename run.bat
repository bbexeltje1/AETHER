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
REM    4. optionally simulate 10 minutes of world time and report  (SIM)
REM    5. optionally render five reference frames into output\    (RENDER)
REM    6. launch the game window
REM
REM  The game is AetherExcavationChallenge: a real window with a main menu,
REM  options, an excavator and first/third person views. It is built by default.
REM
REM  Steps 4 and 5 are off by default, so a plain run goes straight to playing:
REM
REM      run.bat RENDER      also write five reference PNGs into output\
REM      run.bat SIM         also simulate 600 s of world time and report
REM
REM  The flags combine, and "RENDER=1" is accepted as well as "RENDER". cmd.exe
REM  splits arguments on "=", so the flags are read from %* rather than tested
REM  against %~1, which could never match "RENDER=1". PLAY is still accepted and
REM  does nothing extra: the game is no longer opt-in.
REM
REM  The first configure fetches SDL3 from GitHub at a pinned tag and caches it in
REM  build\win\_deps; that is the only step needing network access. Everything
REM  else is vendored. Delete build\win at any point to force a clean rebuild.
REM
REM  AetherGame is built alongside the game and has no window: it is the headless
REM  simulation and offline PNG renderer that CI uses.
REM
REM  Environment hooks (diagnostics and the repository's own tests):
REM    AETHER_DRY_RUN=1    stop after toolset detection and print what was found
REM    AETHER_RENDER=1     same as passing RENDER
REM    AETHER_VSWHERE      use this vswhere.exe instead of the default location
REM    FIX_NO_PAUSE=1      exit instead of waiting for a keypress
REM    FIX_NO_RETRY=1      fail immediately instead of offering a retry
REM    FIX_EXPECT_TOOLSET  fail unless detection settles on this cl.exe path
REM ===========================================================================

setlocal EnableDelayedExpansion
cd /d "%~dp0"

set "BUILD_DIR=build\win"
set "OUT_DIR=output"
set "EXE=%BUILD_DIR%\bin\AetherGame.exe"
set "PLAY_EXE=%BUILD_DIR%\bin\AetherExcavationChallenge.exe"
set "FAILED=0"
set "BUILD_JOBS="

REM Flags, read from %*: cmd.exe splits arguments on "=", so "RENDER=1"
REM arrives as %~1=RENDER and %~2=1, and a test against "RENDER=1" could
REM never match. Iterating %* keeps whole tokens, so "RENDER" and "RENDER=1"
REM both work. PLAY is accepted for compatibility: the game is the default.
set "WANT_RENDER=0"
set "WANT_SIM=0"
for %%a in (%*) do (
    if /i "%%~a"=="RENDER"   set "WANT_RENDER=1"
    if /i "%%~a"=="RENDER=1" set "WANT_RENDER=1"
    if /i "%%~a"=="SIM"      set "WANT_SIM=1"
    if /i "%%~a"=="SIM=1"    set "WANT_SIM=1"
)
if "%AETHER_RENDER%"=="1" set "WANT_RENDER=1"
if "%AETHER_DRYRUN%"=="1" set "AETHER_DRY_RUN=1"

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
REM ---------------------------------------------------------------------------
REM 0. Is this checkout actually up to date?
REM
REM    A stale working tree is the most confusing failure this script can have:
REM    it builds and tests perfectly, then launches an old game, or an old run.bat
REM    that only renders PNGs and still reports success. That happened for real,
REM    so it is checked and reported up front rather than discovered later.
REM
REM    It warns rather than fails: a detached HEAD, or a clone with no working
REM    fetch, should still be able to build.
REM ---------------------------------------------------------------------------
set "STALE=0"
set "GIT_BRANCH="
set "GIT_UPSTREAM="
set "GIT_BEHIND="
for /f "delims=" %%b in ('git rev-parse --abbrev-ref HEAD 2^>nul') do set "GIT_BRANCH=%%b"
if not defined GIT_BRANCH goto :git_check_done
if /I "%GIT_BRANCH%"=="HEAD" goto :git_check_done
for /f "delims=" %%r in ('git rev-parse --abbrev-ref "@{u}" 2^>nul') do set "GIT_UPSTREAM=%%r"
if not defined GIT_UPSTREAM goto :git_check_done
for /f "delims=" %%c in ('git rev-list --count "HEAD..%GIT_UPSTREAM%" 2^>nul') do set "GIT_BEHIND=%%c"
if not defined GIT_BEHIND goto :git_check_done
if "%GIT_BEHIND%"=="0" goto :git_check_done
set "STALE=1"
echo.
echo   ===========================================================================
echo   [WARNING] THIS CHECKOUT IS STALE - %GIT_BEHIND% commit(s) behind %GIT_UPSTREAM%.
echo   ===========================================================================
echo   branch   : %GIT_BRANCH%
echo   upstream : %GIT_UPSTREAM%
echo.
echo   Anything built from here lacks the latest fixes. A stale tree builds and
echo   tests perfectly and then launches an old game, which is very hard to tell
echo   apart from a real bug.
echo.
echo   Fix it with:
echo       git fetch origin
echo       git reset --hard origin/%GIT_BRANCH%
echo.
echo   reset --hard is suggested on purpose. If a plain "git pull" says "Already
echo   up to date" while commits are missing, the remote-tracking refs are wrong
echo   and fetch plus reset repairs them. It discards uncommitted work, so commit
echo   or stash anything you want to keep first.
echo   ===========================================================================
echo.
:git_check_done

echo [1/5] Configuring...
REM :do_configure picks the generator from USE_VS, so the generator argument
REM is written down in exactly one place. The retry path calls the same
REM subroutine instead of repeating it: duplicating that invocation is how the
REM two spellings drifted apart before.
call :do_configure
if errorlevel 1 (
    call :ask_retry "CMake configure failed" || goto :fail_configure
    call :do_configure
    if errorlevel 1 goto :fail_configure
)

REM ---------------------------------------------------------------------------
REM 4. Build
REM ---------------------------------------------------------------------------
echo.
echo [2/5] Building the game and the tests... ^(the first build takes a few minutes; later runs are incremental^)
REM BUILD_JOBS comes from CMake, which sized it for this machine; several
REM translation units pull in Jolt and miniaudio and need ~1 GB each to compile.
call :read_build_jobs
cmake --build "%BUILD_DIR%" --config Release --parallel %BUILD_JOBS%
if errorlevel 1 (
    call :ask_retry "Build failed" || goto :fail_build
    cmake --build "%BUILD_DIR%" --config Release --parallel %BUILD_JOBS%
    if errorlevel 1 goto :fail_build
)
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
REM 6. Optional simulation report. 600 s of world time = 36 000 fixed steps,
REM    which shows weather transitions, solar output falling off, battery fill.
REM ---------------------------------------------------------------------------
if "!WANT_SIM!"=="1" (
    echo.
    echo [4/5] Simulating 600 s of world time...
    echo.
    "%EXE%" --simulate 600
    if errorlevel 1 (
        echo [WARNING] The simulation run reported a failure.
        set "FAILED=1"
    )
) else (
    echo.
    echo [4/5] Simulation report skipped ^(add SIM to include it^).
)

REM ---------------------------------------------------------------------------
REM 7. Optional frames. The software renderer is pure CPU code: no GPU needed.
REM    Off by default, so a normal run goes straight to the game window.
REM ---------------------------------------------------------------------------
if "%WANT_RENDER%"=="1" (
    echo.
    echo [5/5] Rendering frames into %OUT_DIR% ...
    if not exist "%OUT_DIR%" mkdir "%OUT_DIR%"
    call :render clear  --dust 0.00 --daylight 0.85
    call :render storm  --dust 0.50 --daylight 0.62
    call :render sunset --dust 0.08 --daylight 0.18
    call :render ground --dust 0.15 --daylight 0.78 --ground-view
    call :render debug  --dust 0.00 --daylight 0.85 --debug-draw
) else (
    echo.
    echo [5/5] Reference frames skipped ^(add RENDER to write them^).
)

REM ---------------------------------------------------------------------------
REM 8. Launch the game. The build in step 2 already produced it, so this only
REM    starts the window and waits for it to close. It is a subroutine so that
REM    a failure inside it cannot break out of the surrounding flow.
REM ---------------------------------------------------------------------------
call :play

REM ---------------------------------------------------------------------------
REM 9. Summary
REM ---------------------------------------------------------------------------
echo.
echo ===========================================================================
if "%FAILED%"=="1" (
    echo   SOME CHECKS FAILED ^(see the output above^)
) else (
    echo   ALL TESTS PASSED
)
echo ===========================================================================
echo.
echo   Game             : %PLAY_EXE%
echo   Run it again     : run.bat
echo   With PNG frames  : run.bat RENDER
echo   With sim report  : run.bat SIM
echo.
if "%WANT_RENDER%"=="1" (
    echo   Frames written:
    for %%f in ("%OUT_DIR%\outpost_*.png") do echo       %%~ff
    echo.
    echo   Opening the clear and sunset frames...
    if exist "%OUT_DIR%\outpost_clear.png"  start "" "%OUT_DIR%\outpost_clear.png"
    if exist "%OUT_DIR%\outpost_sunset.png" start "" "%OUT_DIR%\outpost_sunset.png"
    echo.
)
REM No keypress here on purpose: whoever ran this asked for a build and a game,
REM not for permission to leave. tidy.bat can chain this script safely.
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
REM The game is built by the main build above: AETHER_BUILD_GAME defaults to ON.
REM This only confirms the binary exists and starts it.
if not exist "%PLAY_EXE%" (
    echo.
    echo [WARNING] The game executable was not found at:
    echo           %PLAY_EXE%
    echo           The build above should have produced it. If AETHER_BUILD_GAME
    echo           was switched off, rebuild without that override.
    set "FAILED=1"
    exit /b 1
)
echo.
echo [play] Launching the game.
echo        Main menu: BEGIN EXCAVATION.
echo        WASD move / drive, SPACE scoop, Q dump, E enter or exit,
echo        C first or third person, ESC pause.
echo        F3 diagnostics overlay, F4 console summaries, F5 full report.
echo        Close the game window to return here.
echo.
REM /B keeps the game's stdout in the PowerShell window that launched run.bat.
start "" /B /wait "%PLAY_EXE%"
exit /b 0
REM ---------------------------------------------------------------------------
REM :ask_retry "what failed" -- offer a retry: 0 to retry, 1 to give up.
REM  Only offered when somebody can answer. FIX_NO_RETRY=1 (used by this
REM  repository's own tests) fails at once, and so does a script with no stdin.
REM ---------------------------------------------------------------------------
:ask_retry
if "%FIX_NO_RETRY%"=="1" exit /b 1
if "%FIX_NO_PAUSE%"=="1" exit /b 1
echo.
echo [failed] %~1
set "RETRY_ANSWER="
set /p "RETRY_ANSWER=Retry? [y/N] "
if /i "!RETRY_ANSWER!"=="y"   exit /b 0
if /i "!RETRY_ANSWER!"=="yes" exit /b 0
exit /b 1

REM ---------------------------------------------------------------------------
REM :read_build_jobs -- take the parallel job count CMake computed.
REM  Configure is already done at the points this is called, so the cache exists.
REM  Falls back to 2, which is what CI uses, if anything is missing.
REM ---------------------------------------------------------------------------
:read_build_jobs
set "BUILD_JOBS=2"
if not exist "%BUILD_DIR%\CMakeCache.txt" exit /b 0
for /f "usebackq tokens=1,2 delims==" %%x in (`findstr /b /c:"AETHER_BUILD_JOBS:" "%BUILD_DIR%\CMakeCache.txt"`) do (
    if not "%%y"=="" set "BUILD_JOBS=%%y"
)
exit /b 0


REM ---------------------------------------------------------------------------
REM :do_configure -- configure BUILD_DIR with the generator found above.
REM  The only place the generator argument is written down. The retry path
REM  calls this again rather than repeating the invocation: duplicating it is
REM  how the two spellings drifted apart before.
REM ---------------------------------------------------------------------------
:do_configure
REM CMAKE_GENERATOR_INSTANCE pins the exact installation, so a machine with
REM both the IDE and Build Tools configures against the instance detected
REM earlier instead of whichever one CMake happens to pick.
if "%USE_VS%"=="1" (
    cmake -S . -B "%BUILD_DIR%" -G "Visual Studio 17 2022" -A x64 -DCMAKE_GENERATOR_INSTANCE="%VS_INSTALL%" -DAETHER_BUILD_TESTS=ON
) else (
    cmake -S . -B "%BUILD_DIR%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DAETHER_BUILD_TESTS=ON
)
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