<#
.SYNOPSIS
    Verifies the MSVC toolset detection in run.bat without needing Visual Studio.

.DESCRIPTION
    run.bat normally calls vswhere to find Visual Studio or Build Tools. This
    test replaces vswhere with a stub (via the AETHER_VSWHERE hook) that reports
    whichever installation a scenario describes, then runs the real detection
    code from run.bat and checks what it decided.

    Faking vswhere is the point: it makes the logic testable on any machine,
    including CI runners with no Visual Studio, and it can simulate installations
    that are awkward to reproduce by hand -- Build Tools under Program Files
    (x86), an IDE and Build Tools together, or an installation missing the C++
    workload.

    The stub answers the three query shapes run.bat uses:
        -products <ids> -property installationPath    which installation exists
        -find VC\Tools\MSVC\*\bin\Hostx64\x64\cl.exe   whether cl.exe exists

.PARAMETER KeepTemp
    Keep the temporary scenario directory for inspection.

.EXAMPLE
    powershell -ExecutionPolicy Bypass -File Tests\Windows\TestRunBatDetection.ps1
#>
[CmdletBinding()]
param(
    [switch]$KeepTemp
)

$ErrorActionPreference = 'Stop'

$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$runBat   = Join-Path $repoRoot 'run.bat'
if (-not (Test-Path $runBat)) { throw "run.bat not found at $runBat" }

# ---------------------------------------------------------------------------
# cmd.exe does not strip a UTF-8 BOM. With one, the first line becomes
# "<BOM>@echo off", which cmd reports as "'@echo' is not recognized" and the
# echo suppression silently never applies. Cheap to assert, expensive to debug.
# ---------------------------------------------------------------------------
$runBatBytes = [System.IO.File]::ReadAllBytes($runBat)
if ($runBatBytes.Length -ge 3 -and
    $runBatBytes[0] -eq 0xEF -and $runBatBytes[1] -eq 0xBB -and $runBatBytes[2] -eq 0xBF) {
    Write-Host 'BOM check: run.bat starts with a UTF-8 BOM' -ForegroundColor Red
    throw 'run.bat must not start with a UTF-8 BOM: cmd.exe does not strip it'
}
if ($runBatBytes[0] -ne 0x40) { # '@'
    throw 'run.bat must start with "@echo off"'
}
Write-Host 'BOM check: run.bat has no BOM' -ForegroundColor Green

# Paths shaped exactly like real installations, so the test proves run.bat
# handles the Program Files (x86) case a plain directory check would miss.
$btRoot  = 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools'
$ideRoot = 'C:\Program Files\Microsoft Visual Studio\2022\Community'
$toolset = 'VC\Tools\MSVC\14.44.35207\bin\Hostx64\x64\cl.exe'
$btCl    = "$btRoot\$toolset"
$ideCl   = "$ideRoot\$toolset"

$tempRoot = Join-Path ([System.IO.Path]::GetTempPath()) `
                ("aether-detect-" + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory -Path $tempRoot | Out-Null

# ---------------------------------------------------------------------------
# The vswhere stub. $rest rather than $Args: $Args is an automatic variable of
# type [object[]] and declaring a [string[]] parameter with that name is a
# binding error, which would make every query return nothing and mask the bug.
# ---------------------------------------------------------------------------
$stubSource = @'
$rest = @($args | ForEach-Object { [string]$_ })
$cfg = @{}
foreach ($line in Get-Content (Join-Path $PSScriptRoot 'scenario.env')) {
    if ($line -match '^([A-Z_]+)=(.*)$') { $cfg[$Matches[1]] = $Matches[2] }
}
$joined = $rest -join ' '

if ($joined -match '-find') {
    if ($cfg['CL_EXE']) { Write-Output $cfg['CL_EXE'] }
    exit 0
}

# productId is reported separately so run.bat can label the installation
# accurately instead of assuming "not an IDE, therefore Build Tools".
if ($joined -match '-property\s+productId') {
    if ($joined -match 'Product\.BuildTools') {
        if ($cfg['BT_INSTALL']) { Write-Output 'Microsoft.VisualStudio.Product.BuildTools' }
    } else {
        if ($cfg['IDE_INSTALL']) { Write-Output 'Microsoft.VisualStudio.Product.Community' }
    }
    exit 0
}
if ($joined -match '-products\s+\*') {
    if ($cfg['ANY_INSTALL']) { Write-Output $cfg['ANY_INSTALL'] }
    exit 0
}
if ($joined -match 'Product\.BuildTools') {
    if ($cfg['BT_INSTALL']) { Write-Output $cfg['BT_INSTALL'] }
    exit 0
}
if ($joined -match 'Product\.Community') {
    if ($cfg['IDE_INSTALL']) { Write-Output $cfg['IDE_INSTALL'] }
    exit 0
}
exit 0
'@

Set-Content -Path (Join-Path $tempRoot 'vswhere-stub.ps1') -Value $stubSource -Encoding UTF8

# A .cmd shim so run.bat can invoke the stub as a plain executable, the same way
# it invokes the real vswhere.
$shimPath = Join-Path $tempRoot 'vswhere.cmd'
Set-Content -Path $shimPath -Encoding ASCII -Value @'
@echo off
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0vswhere-stub.ps1" %*
'@

# ---------------------------------------------------------------------------
# Scenarios: what the faked machine looks like, and what run.bat must conclude.
# ---------------------------------------------------------------------------
$scenarios = @(
    @{
        Name             = 'Build Tools only, under Program Files (x86)'
        BT_INSTALL       = $btRoot
        IDE_INSTALL      = ''
        ANY_INSTALL      = $btRoot
        CL_EXE           = $btCl
        ExpectToolset    = $btCl
        ExpectBuildTools = $true
    },
    @{
        Name             = 'Full Visual Studio IDE only'
        BT_INSTALL       = ''
        IDE_INSTALL      = $ideRoot
        ANY_INSTALL      = $ideRoot
        CL_EXE           = $ideCl
        ExpectToolset    = $ideCl
        ExpectBuildTools = $false
    },
    @{
        Name             = 'IDE and Build Tools both installed'
        BT_INSTALL       = $btRoot
        IDE_INSTALL      = $ideRoot
        ANY_INSTALL      = $ideRoot
        CL_EXE           = $ideCl
        # The IDE is preferred so the result is order-independent.
        ExpectToolset    = $ideCl
        ExpectBuildTools = $false
    },
    @{
        Name             = 'Installation present, C++ workload missing'
        BT_INSTALL       = $btRoot
        IDE_INSTALL      = ''
        ANY_INSTALL      = $btRoot
        CL_EXE           = ''
        # Must fail loudly instead of half-working at configure time.
        ExpectToolset    = $null
        ExpectBuildTools = $false
    },
    @{
        Name             = 'No Visual Studio installed at all'
        BT_INSTALL       = ''
        IDE_INSTALL      = ''
        ANY_INSTALL      = ''
        CL_EXE           = ''
        ExpectToolset    = $null
        ExpectBuildTools = $false
    },
    # cmd.exe splits arguments on '=', so 'run.bat RENDER=1' arrives as RENDER
    # and 1. Both spellings must enable the optional step; a regression here is
    # silent, because run.bat would just skip the step and report success.
    # The game itself is launched unconditionally now, so there is no PLAY flag
    # to test; what matters is that the optional steps stay off unless asked for.
    @{
        Name                  = 'no arguments skips the optional steps'
        BT_INSTALL            = $btRoot
        IDE_INSTALL           = ''
        ANY_INSTALL           = $btRoot
        CL_EXE                = $btCl
        ExpectToolset         = $btCl
        ExpectBuildTools      = $true
        ExpectRender          = $false
        RunArgs               = @()
    },
    @{
        Name                  = 'RENDER enables the frames'
        BT_INSTALL            = $btRoot
        IDE_INSTALL           = ''
        ANY_INSTALL           = $btRoot
        CL_EXE                = $btCl
        ExpectToolset         = $btCl
        ExpectBuildTools      = $true
        ExpectRender          = $true
        RunArgs               = @('RENDER')
    },
    @{
        Name                  = 'RENDER=1 enables the frames'
        BT_INSTALL            = $btRoot
        IDE_INSTALL           = ''
        ANY_INSTALL           = $btRoot
        CL_EXE                = $btCl
        ExpectToolset         = $btCl
        ExpectBuildTools      = $true
        ExpectRender          = $true
        RunArgs               = @('RENDER=1')
    },
    @{
        Name                  = 'playable game is always built, never gated'
        BT_INSTALL            = $btRoot
        IDE_INSTALL           = ''
        ANY_INSTALL           = $btRoot
        CL_EXE                = $btCl
        ExpectToolset         = $btCl
        ExpectBuildTools      = $true
        ExpectGameAlways      = $true
        RunArgs               = @()
    }
)

$failures = 0
Write-Host ''
Write-Host 'AETHER run.bat -- MSVC toolset detection' -ForegroundColor Cyan
Write-Host ('=' * 74)

foreach ($scenario in $scenarios) {
    @(
        "BT_INSTALL=$($scenario.BT_INSTALL)"
        "IDE_INSTALL=$($scenario.IDE_INSTALL)"
        "ANY_INSTALL=$($scenario.ANY_INSTALL)"
        "CL_EXE=$($scenario.CL_EXE)"
    ) | Set-Content -Path (Join-Path $tempRoot 'scenario.env') -Encoding ASCII

    $env:AETHER_VSWHERE = $shimPath
    $env:AETHER_DRY_RUN = '1'
    $env:FIX_NO_PAUSE   = '1'
    # run.bat offers 'Retry? [y/N]' after a failed step. A test has nobody to
    # answer, so it must fail immediately instead of waiting on stdin.
    $env:FIX_NO_RETRY   = '1'
    if ($scenario.ExpectToolset) {
        $env:FIX_EXPECT_TOOLSET = $scenario.ExpectToolset
    } else {
        Remove-Item Env:FIX_EXPECT_TOOLSET -ErrorAction SilentlyContinue
    }

    # Run the batch file directly. No cmd /c wrapper: redirecting a batch file's
    # output through "cmd /c" mangles the quoting of paths containing spaces.
    $output = if ($scenario.RunArgs) { (& $runBat @($scenario.RunArgs) 2>&1 | Out-String) }
              else { (& $runBat 2>&1 | Out-String) }
    $exit   = $LASTEXITCODE

    $ok = if ($scenario.ExpectToolset) { $exit -eq 0 } else { $exit -ne 0 }
    if ($ok) {
        Write-Host ("  PASS  {0}" -f $scenario.Name) -ForegroundColor Green
    } else {
        Write-Host ("  FAIL  {0}  (exit {1})" -f $scenario.Name, $exit) -ForegroundColor Red
        $failures++
    }

    if ($scenario.ExpectToolset) {
        if ($output -notmatch [regex]::Escape($scenario.ExpectToolset)) {
            Write-Host '        expected cl.exe path was not reported' -ForegroundColor Red
            $failures++
        }
        $reportedBt = $output -match 'standalone Build Tools'
        if ($reportedBt -ne $scenario.ExpectBuildTools) {
            Write-Host ("        Build Tools label: expected {0}, reported {1}" -f `
                        $scenario.ExpectBuildTools, $reportedBt) -ForegroundColor Red
            $failures++
        }
        # The installation the generator will be pinned to must be the detected one.
        $expectedRoot = if ($scenario.BT_INSTALL -and $scenario.ExpectBuildTools) { $scenario.BT_INSTALL }
                        else { $scenario.IDE_INSTALL }
        if ($output -notmatch [regex]::Escape($expectedRoot)) {
            Write-Host ("        expected instance not reported: {0}" -f $expectedRoot) -ForegroundColor Red
            $failures++
        }
    } else {
        # A "workload missing" case must explain the fix, not just fail.
        if ($scenario.BT_INSTALL -and $output -notmatch 'Desktop development with C\+\+') {
            Write-Host '        missing guidance for the C++ workload' -ForegroundColor Red
            $failures++
        }
    }

    # A dry run still gets far enough to print the step plan, so the effect of
    # the flags is observable without building anything.
    if ($null -ne $scenario.ExpectRender) {
        # 'Reference frames skipped' vs 'Rendering frames into output'.
        $rendering = $output -match 'Rendering frames into'
        if ($rendering -ne $scenario.ExpectRender) {
            Write-Host ("        RENDER: expected {0}, reported {1}" -f `
                        $scenario.ExpectRender, $rendering) -ForegroundColor Red
            $failures++
        }
    }
    if ($scenario.ExpectGameAlways) {
        # The game must not be hidden behind a flag any more: the old script
        # printed 'Build + play game: run.bat PLAY=1', which is exactly the
        # behaviour that made people think the game was unavailable.
        if ($output -match 'PLAY=1' -or $output -match 'PLAY') {
            Write-Host '        the game is still gated behind a PLAY flag' -ForegroundColor Red
            $failures++
        }
    }

    if ($VerbosePreference -ne 'SilentlyContinue') {
        Write-Host $output -ForegroundColor DarkGray
    }
}

# ---------------------------------------------------------------------------
# Real installation on this machine, when there is one.
# ---------------------------------------------------------------------------
$realVswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
if (-not (Test-Path $realVswhere)) {
    $realVswhere = "$env:ProgramFiles\Microsoft Visual Studio\Installer\vswhere.exe"
}

Write-Host ''
if (Test-Path $realVswhere) {
    Write-Host 'Real installation on this machine:' -ForegroundColor Cyan
    $detected = & $realVswhere -nologo -latest -products * `
                    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
                    -property installationPath
    if ($detected) {
        Write-Host "  instance: $detected"
        $cl = & $realVswhere -nologo -latest -products * `
                  -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
                  -find $toolset
        if ($cl) {
            Write-Host "  cl.exe  : $cl" -ForegroundColor Green
        } else {
            Write-Host '  cl.exe  : NOT FOUND -- the C++ workload is missing' -ForegroundColor Red
            $failures++
        }
    } else {
        Write-Host '  no 17.x installation with the C++ workload' -ForegroundColor Yellow
    }
} else {
    Write-Host 'No Visual Studio Installer here; the real-installation check was' -ForegroundColor Yellow
    Write-Host 'skipped. The simulated scenarios above still ran.' -ForegroundColor Yellow
}

Write-Host ''
if ($failures -eq 0) {
    Write-Host 'ALL DETECTION CHECKS PASSED' -ForegroundColor Green
} else {
    Write-Host ("{0} CHECK(S) FAILED" -f $failures) -ForegroundColor Red
}

Remove-Item Env:AETHER_VSWHERE, Env:AETHER_DRY_RUN, Env:FIX_NO_PAUSE -ErrorAction SilentlyContinue
Remove-Item Env:FIX_NO_RETRY -ErrorAction SilentlyContinue
Remove-Item Env:FIX_EXPECT_TOOLSET -ErrorAction SilentlyContinue
if (-not $KeepTemp) {
    Remove-Item -Recurse -Force $tempRoot -ErrorAction SilentlyContinue
} else {
    Write-Host "Temp files kept at $tempRoot"
}

exit $(if ($failures -eq 0) { 0 } else { 1 })
