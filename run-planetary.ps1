<#
  run-planetary.ps1 -- build and launch the planetary sandbox on Windows.

  The planetary frontend is NOT built by run.bat, which builds the excavator game.
  This script exists so that is one command instead of remembering four CMake flags.

  Usage, from the repository root:
      powershell -ExecutionPolicy Bypass -File .\run-planetary.ps1

  Options:
      -BuildDir <path>   default build\planetary
      -Tests             also build and run the test suites first
      -Clean             delete the build directory first

  Requirements, which this script checks but does not install:
    * Visual Studio 2022 Build Tools (or the IDE) with
      "Desktop development with C++"
    * the Vulkan SDK, with glslangValidator on PATH
    * CMake 3.24 or newer

  It uses the "Visual Studio 17 2022" generator rather than Ninja so that MSVC is
  located by CMake itself, with no need for a vcvars environment.
#>

[CmdletBinding()]
param(
    [string]$BuildDir = "build\planetary",
    [switch]$Tests,
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

function Fail($message, $hint) {
    Write-Host ""
    Write-Host "[ERROR] $message" -ForegroundColor Red
    if ($hint) {
        Write-Host ""
        Write-Host $hint
    }
    Write-Host ""
    exit 1
}

# ---------------------------------------------------------------------------
# Preconditions
# ---------------------------------------------------------------------------
if (-not (Test-Path "CMakeLists.txt")) {
    Fail "This script must be run from the repository root." `
         "  cd <wherever you cloned AETHER>; then run the script again."
}

$cmake = Get-Command cmake -ErrorAction SilentlyContinue
if (-not $cmake) {
    # A fresh winget install does not update the current session's PATH.
    $fallback = Join-Path $env:ProgramFiles "CMake\bin\cmake.exe"
    if (Test-Path $fallback) {
        $cmake = $fallback
    } else {
        Fail "CMake was not found." @"
  Install it, then open a new terminal and run this script again:
      winget install -e --id Kitware.CMake
"@
    }
}

$glslang = Get-Command glslangValidator -ErrorAction SilentlyContinue
if (-not $glslang) {
    Fail "glslangValidator was not found on PATH." @"
  The planetary frontend compiles GLSL to SPIR-V at build time, so it needs the
  Vulkan SDK. Install it, then open a NEW terminal so PATH refreshes:
      winget install -e --id KhronosGroup.VulkanSDK
  If it is already installed, add its Bin directory to PATH, for example:
      C:\VulkanSDK\<version>\Bin
"@
}

Write-Host ""
Write-Host "AETHER planetary sandbox" -ForegroundColor Cyan
Write-Host "  repo    : $((Get-Location).Path)"
Write-Host "  build   : $BuildDir"
Write-Host "  cmake   : $($cmake.Source)"
Write-Host "  glslang : $($glslang.Source)"
Write-Host ""

# ---------------------------------------------------------------------------
# Configure and build
# ---------------------------------------------------------------------------
if ($Clean -and (Test-Path $BuildDir)) {
    Write-Host "[clean] removing $BuildDir"
    Remove-Item -Recurse -Force $BuildDir
}

# Warnings-as-errors is deliberately off: this script is for playing the sandbox,
# not for gating a commit. The ci preset turns it on.
& $cmake.Source -S . -B $BuildDir -G "Visual Studio 17 2022" -A x64 `
    -DAETHER_BUILD_PLANETARY_APP=ON `
    -DAETHER_BUILD_TESTS=ON
if ($LASTEXITCODE -ne 0) {
    Fail "CMake could not configure the project." @"
  If the build folder was made by a different compiler, wipe it and retry:
      powershell -ExecutionPolicy Bypass -File .\run-planetary.ps1 -Clean
"@
}

Write-Host ""
Write-Host "[build] AetherPlanetaryGame" -ForegroundColor Cyan
& $cmake.Source --build $BuildDir --config Release --target AetherPlanetaryGame
if ($LASTEXITCODE -ne 0) { Fail "The build failed. The compiler error is above." }

if ($Tests) {
    Write-Host ""
    Write-Host "[test] building and running the suites" -ForegroundColor Cyan
    & $cmake.Source --build $BuildDir --config Release
    if ($LASTEXITCODE -ne 0) { Fail "The test build failed." }
    foreach ($suite in @("Core", "Physics", "Renderer", "Assets", "Game")) {
        $exe = Get-ChildItem -Path $BuildDir -Recurse -Filter "AetherTests_$suite.exe" |
            Select-Object -First 1
        if (-not $exe) { Fail "Test executable AetherTests_$suite.exe was not produced." }
        Write-Host "--- $suite"
        & $exe.FullName
        if ($LASTEXITCODE -ne 0) { Fail "AetherTests_$suite reported failures." }
    }
}

# ---------------------------------------------------------------------------
# Launch
# ---------------------------------------------------------------------------
# The console and the multi-config generators put the binary in different places,
# so find it rather than hard-coding a path.
$app = Get-ChildItem -Path $BuildDir -Recurse -Filter "AetherPlanetaryGame.exe" |
    Select-Object -First 1
if (-not $app) {
    Fail "AetherPlanetaryGame.exe was not produced by the build." `
         "  Check that -DAETHER_BUILD_PLANETARY_APP=ON was accepted; see the configure output above."
}

Write-Host ""
Write-Host "[run] $($app.FullName)" -ForegroundColor Cyan
Write-Host "      Ship : hold right mouse to look, W/A/S/D to fly, Q/E down/up, Shift to boost."
Write-Host "      Walk : F to land and walk, V to swap first/third person, F or Esc to board."
Write-Host "      Close the window to return here."
Write-Host ""
& $app.FullName
exit $LASTEXITCODE
