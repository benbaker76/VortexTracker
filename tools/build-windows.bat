@echo off
rem Builds the tracker with Visual Studio 2022 (x64) and Ninja into build-win\.
rem   tools\build-windows.bat [path\to\slint\install]
rem Without an argument it looks for the prebuilt static Slint beside this
rem repository's sibling checkouts, else lets CMake fetch and build Slint.
setlocal
set ROOT=%~dp0..
set SLINT=%~1
if "%SLINT%"=="" if exist "D:\Projects\GitHub\slint\install\v1.19.0\windows-x64-static" set SLINT=D:\Projects\GitHub\slint\install\v1.19.0\windows-x64-static
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
set PREFIX=
if not "%SLINT%"=="" set PREFIX=-DCMAKE_PREFIX_PATH=%SLINT%
cmake -G Ninja -S "%ROOT%" -B "%ROOT%\build-win" -DCMAKE_BUILD_TYPE=Release %PREFIX% || exit /b 1
cmake --build "%ROOT%\build-win" --target VortexTracker || exit /b 1
echo.
echo Built: %ROOT%\build-win\app\VortexTracker.exe
