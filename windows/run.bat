@echo off
rem Builds the Windows version and starts it. "run.bat build" only builds, and "run.bat test" tests the surface detection and the terrain.
rem Needs the Android SDK folder in ANDROID_HOME, or in G:\Android\Sdk, with the NDK and CMake that
rem the headset app uses, and Visual Studio or its Build Tools with C++.
setlocal
if "%ANDROID_HOME%"=="" set "ANDROID_HOME=G:\Android\Sdk"
set "NDK=%ANDROID_HOME%\ndk\29.0.14206865"
set "TOOLS=%ANDROID_HOME%\cmake\3.31.6\bin"
set "OUT=%~dp0build"
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VS="

for /f "usebackq delims=" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if "%VS%"=="" echo Visual Studio with C++ was not found.& goto failed
call "%VS%\VC\Auxiliary\Build\vcvars64.bat" >nul || goto failed

"%TOOLS%\cmake.exe" -S "%~dp0." -B "%OUT%" -G Ninja -DCMAKE_MAKE_PROGRAM="%TOOLS%\ninja.exe" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DANDROID_NDK="%NDK:\=/%" || goto failed
if /i "%1"=="test" goto test
"%TOOLS%\cmake.exe" --build "%OUT%" || goto failed
if /i not "%1"=="build" start "" "%OUT%\TerrainDemo.exe"
exit /b 0

:test
"%TOOLS%\cmake.exe" --build "%OUT%" --target TerrainTests SurfaceTests || goto failed
"%OUT%\SurfaceTests.exe" || exit /b 1
"%OUT%\TerrainTests.exe"
exit /b %errorlevel%

:failed
echo.
echo The build failed.
if "%1"=="" pause
exit /b 1
