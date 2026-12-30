@echo off
rem Run from an x64 Native Tools prompt of Visual Studio (MSVC, Windows SDK, MASM).
setlocal
cd /d "%~dp0"
if not exist build mkdir build
ml64 /nologo /c /Fobuild\publish.obj src\publish.asm
if errorlevel 1 exit /b 1
set "flags=/nologo /std:c++17 /EHsc /O2 /MT /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /W3 /Isdk /Isrc"
cl %flags% tests\tests.cpp build\publish.obj /Fobuild\tests.obj user32.lib psapi.lib xinput9_1_0.lib /Febuild\tests.exe
if errorlevel 1 exit /b 1
build\tests.exe
if errorlevel 1 exit /b 1
cl %flags% /LD src\DroneLock.cpp build\publish.obj /Fobuild\DroneLock.obj user32.lib psapi.lib xinput9_1_0.lib /link /implib:build\DroneLock.lib /out:build\DroneLock.asi
