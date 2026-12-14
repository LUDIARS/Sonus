@echo off
rem Revisor verification: configure and build Release (clang-cl when installed) with the tool's
rem UI-independent core (SND_BUILD_TOOL_CORE; the Tela UI is not built) and run every ctest.
rem Usage: scripts\verify.cmd   (builds into build-verify\ at the repository root)
setlocal
set "ROOT=%~dp0.."
set "BUILD=%ROOT%\build-verify"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (echo verify: vswhere.exe not found & exit /b 1)
for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if not defined VSDIR (echo verify: MSVC C++ tools not found & exit /b 1)
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1

set "CC_ARGS="
if exist "%ProgramFiles%\LLVM\bin\clang-cl.exe" set "CC_ARGS=-DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl"
if defined CC_ARGS set "PATH=%ProgramFiles%\LLVM\bin;%PATH%"

git -C "%ROOT%" submodule update --init third_party/opus || exit /b 1
cmake -S "%ROOT%" -B "%BUILD%" -G Ninja -DCMAKE_BUILD_TYPE=Release -DSND_BUILD_TOOL_CORE=ON %CC_ARGS% || exit /b 1
cmake --build "%BUILD%" || exit /b 1
ctest --test-dir "%BUILD%" -j8 --timeout 600 --output-on-failure || exit /b 1
