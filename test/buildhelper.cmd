@echo off
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
cd /d "%~dp0"
cl /nologo /std:c++20 /O2 /EHsc /DNOMINMAX /DWIN32_LEAN_AND_MEAN test.cpp ..\src\StackSampler.cpp /Fe:test.exe || exit /b 1
test.exe || exit /b 1
exit /b 0
