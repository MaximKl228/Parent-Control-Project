@echo off
rem Builds and runs the ThrdMng tests.
rem   run_tests.bat            build + run all tests
rem   run_tests.bat Event      build + run only tests whose name contains "Event"
rem You can double-click it too. The output goes to Tests\bin\.

setlocal
cd /d "%~dp0"

where cl >nul 2>nul
if not errorlevel 1 goto build

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" goto novs
for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -property installationPath`) do set "VSDIR=%%i"
if not exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" goto novs
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul

:build
if not exist bin mkdir bin
echo Building tests...
cl /nologo /std:c++latest /EHsc /W3 /Zi /MDd /I ..\Project ^
   TestMain.cpp EventTests.cpp ThreadMngTests.cpp ..\Project\ThredMng.cpp ^
   /Fo:bin\ /Fd:bin\ /Fe:bin\ThrdMngTests.exe
if errorlevel 1 (
    echo.
    echo BUILD FAILED - see the errors above.
    goto end
)

echo.
bin\ThrdMngTests.exe %*
goto end

:novs
echo Could not find Visual Studio's C++ compiler (cl.exe).
echo Open "Developer Command Prompt for VS 2022" and run this file from there.

:end
rem keep the window open when double-clicked
echo %cmdcmdline% | find /i "/c" >nul && pause
endlocal
