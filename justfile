# Build automation for T27 and ScintillaWinUiPort.
#
# Requires a Visual Studio 2026 (VS18) Developer shell (msbuild on PATH);
# `release` / `package-*` / `bundle` require MSIS 3.x (`msis` on PATH).

set windows-shell := ["cmd.exe", "/c"]

solution := "t27.slnx"

# Native solution platform: ARM64 on ARM64 hardware, x64 otherwise.
# An x64 build of just itself runs emulated on ARM64 and sees PROCESSOR_ARCHITECTURE=AMD64,
# so PROCESSOR_IDENTIFIER ("ARMv8 ...") is checked as well.
_arch := env_var_or_default("PROCESSOR_ARCHITECTURE", "AMD64")
_cpu := env_var_or_default("PROCESSOR_IDENTIFIER", "")
platform := if _arch == "ARM64" { "ARM64" } else if _cpu =~ "^ARM" { "ARM64" } else { "x64" }

# Default: show available recipes.
default:
    @just --list

# Restore NuGet packages for the solution.
restore: _require-devshell
    msbuild {{solution}} /t:Restore /nologo /v:minimal

# Build configuration (default: Debug) for target platform (default: native).
build configuration="Debug" target_platform=platform:
    @just _msbuild {{configuration}} {{target_platform}} Build

# Rebuild configuration (default: Debug) for target platform (default: native).
rebuild configuration="Debug" target_platform=platform:
    @just _msbuild {{configuration}} {{target_platform}} Rebuild

# Build Release for both x64 and ARM64.
build-release:
    @just _msbuild Release x64 Build
    @just _msbuild Release ARM64 Build

# Build and launch T27.
run configuration="Debug" target_platform=platform: (build configuration target_platform)
    start "" "bin\{{target_platform}}\{{configuration}}\T27.exe"

# Build and launch T27 with high-resolution performance/event logging to temp\t27_perf.log.
run-log configuration="Release" target_platform=platform: (build configuration target_platform)
    start "" "bin\{{target_platform}}\{{configuration}}\T27.exe" --log temp\t27_perf.log

# Build and run the automated GUI self-test (including 100 MB async ILoader benchmark).
selftest configuration="Release" target_platform=platform: (build configuration target_platform)
    if exist temp\selftest.log del /f /q temp\selftest.log
    start /wait "" "bin\{{target_platform}}\{{configuration}}\T27.exe" --selftest --selftest-log "temp\selftest.log"
    if not exist temp\selftest.log (echo ERROR: selftest did not produce temp\selftest.log & exit /b 1)
    type "temp\selftest.log"
    findstr /C:"SELFTEST RESULT: PASS" temp\selftest.log >nul || exit /b 1

# --- Packaging (MSIS 3.x -> x64/ARM64 MSIs + multi-arch bundle) -------------

# Build the full release: x64 + ARM64 MSIs and the multi-arch bundle .exe in dist\.
release version="0.1.0": (package-all version) (bundle version)

# Build both per-architecture MSIs.
package-all version="0.1.0": (package-x64 version) (package-arm64 version)

# Build the x64 MSI into dist\.
package-x64 version="0.1.0": (_stage "x64" "x64") (_package "t27-x64.msis" version)

# Build the ARM64 MSI into dist\.
package-arm64 version="0.1.0": (_stage "ARM64" "arm64") (_package "t27-arm64.msis" version)

# Build the multi-architecture bundle .exe into dist\ (requires both MSIs built first).
bundle version="0.1.0":
    msis /SET:PRODUCT_VERSION={{version}} /BUILD setup\setup-bundle.msis

# Clean generated build and packaging output.
clean:
    if exist bin rmdir /s /q bin
    if exist temp rmdir /s /q temp
    if exist dist rmdir /s /q dist

# --- internal machinery (hidden from `just --list`) -------------------------

# Fail early with a clear message when not run from a VS 2026 Developer shell.
[private]
_require-devshell:
    @if not "%VisualStudioVersion%"=="18.0" (echo. & echo ERROR: This needs a Visual Studio 2026 Developer shell. & echo Open "Developer Command Prompt for VS 2026" or "Developer PowerShell for VS 2026", then retry. & echo Expected VisualStudioVersion=18.0 but found "%VisualStudioVersion%". & exit /b 1)

# Run MSBuild for one configuration/platform.
[private]
_msbuild configuration platform target="Build": _require-devshell
    msbuild {{solution}} /restore /t:{{target}} /p:Configuration={{configuration}} /p:Platform={{platform}} /m /nologo /v:minimal

# Stage one architecture's Release payload (runtime files in dist\stage\<arch>, PDBs in dist\symbols\<arch>).
[private]
_stage msbuild_platform stage_arch: (_msbuild "Release" msbuild_platform "Build")
    if exist dist\stage\{{stage_arch}} rmdir /s /q dist\stage\{{stage_arch}}
    if exist dist\symbols\{{stage_arch}} rmdir /s /q dist\symbols\{{stage_arch}}
    mkdir dist\stage\{{stage_arch}}
    mkdir dist\symbols\{{stage_arch}}
    robocopy bin\{{msbuild_platform}}\Release dist\stage\{{stage_arch}} /E /XF *.pdb *.lib *.exp *.ilk *.iobj *.ipdb *.winmd /NFL /NDL /NJH /NJS >nul & if errorlevel 8 exit /b 1
    copy /y bin\{{msbuild_platform}}\Release\T27.pdb dist\symbols\{{stage_arch}}\ >nul

# Run MSIS 3.x to build a standalone per-arch MSI.
[private]
_package manifest version:
    msis /SET:PRODUCT_VERSION={{version}} /BUILD /STANDALONE setup\{{manifest}}
