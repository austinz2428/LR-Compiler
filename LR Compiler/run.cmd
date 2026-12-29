@ECHO OFF
REM Builds LR_Compiler.exe and runs it. Anything typed after run.cmd is passed on.
cd /d "%~dp0"

where g++ >nul 2>nul
if %ERRORLEVEL% EQU 0 (
    set CXX=g++
) else (
    set CXX=python -m ziglang c++
)

ECHO Compiling
%CXX% -std=c++17 -O2 -s -o LR_Compiler.new.exe LR_Compiler.cpp lr.cpp
if %ERRORLEVEL% NEQ 0 (
    ECHO.
    ECHO The build failed. It needs g++, or the compiler from: pip install ziglang
    exit /b 1
)
move /y LR_Compiler.new.exe LR_Compiler.exe >nul

.\LR_Compiler.exe %*
