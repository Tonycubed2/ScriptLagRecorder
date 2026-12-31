@echo off
rem Run from a Visual Studio x64 prompt. Mod Organizer's merged Data folder is imitated with junctions.
cd /d "%~dp0"
set F=0
set W=%TEMP%\slr_names_%RANDOM%
mkdir "%W%" || exit /b 1
cl /nologo /std:c++latest /permissive- /Zc:preprocessor /utf-8 /EHsc /DUNICODE /D_UNICODE /DNOMINMAX /DWIN32_LEAN_AND_MEAN /FI"%~dp0shim.h" names.cpp ..\..\src\ModNames.cpp ..\..\src\Lang.cpp /Fo"%W%\\" /Fe:"%W%\names.exe" || exit /b 1
cd /d "%W%"

echo CASE 1: MO2, MCM Recorder supplies SkyUI's scripts, SkyUI has its archive
mkdir "mods\SkyUI" "mods\MCM Recorder\Scripts"
copy /y "%~dp0skyui.bsa" "mods\SkyUI\SkyUI_SE.bsa" >nul
for %%s in (SKI_ConfigBase SKI_ConfigManager McmRecorder MyModMCM) do echo x>"mods\MCM Recorder\Scripts\%%s.pex"
mklink /J "mods\SkyUI\Scripts" "mods\MCM Recorder\Scripts" >nul
mkdir c1 & mklink /J c1\Data "mods\SkyUI" >nul
pushd c1 & ..\names.exe "SKI_ConfigBase=SkyUI mod menus (files from MCM Recorder)" "ski_configmanager=SkyUI mod menus (files from MCM Recorder)" "McmRecorder=MCM Recorder" "MyModMCM=MCM Recorder" "SKI_WidgetManager=SkyUI" "SKI_PlayerLoadGameAlias=SkyUI" "SKI_NotSkyUIs=not found" "nothere=not found" || set F=1
popd

echo CASE 2: MO2, SkyUI's own folder supplies loose scripts too
mkdir "mods2\SkyUI\Scripts" & copy /y "%~dp0skyui.bsa" "mods2\SkyUI\SkyUI_SE.bsa" >nul & echo x>"mods2\SkyUI\Scripts\SKI_ConfigBase.pex"
mkdir c2 & mklink /J c2\Data "mods2\SkyUI" >nul
pushd c2 & ..\names.exe "SKI_ConfigBase=SkyUI" "SKI_ConfigManager=SkyUI" || set F=1
popd

echo CASE 3: Vortex / manual, loose copies in Data over SkyUI's archive
mkdir c3\Data\Scripts & copy /y "%~dp0skyui.bsa" c3\Data\SkyUI_SE.bsa >nul
for %%s in (SKI_ConfigManager SKI_WidgetBase McmRecorder) do echo x>c3\Data\Scripts\%%s.pex
pushd c3 & ..\names.exe "SKI_ConfigManager=SkyUI mod menus (files from Data folder)" "SKI_WidgetBase=SkyUI (files from Data folder)" "SKI_ConfigBase=SkyUI_SE.bsa" "McmRecorder=Data folder (loose file)" || set F=1
popd

echo CASE 4: two archives hold SkyUI's scripts; Russian
mkdir c4\Data\SKSE\Plugins\ScriptLagRecorder\lang & copy /y "%~dp0skyui.bsa" c4\Data\SkyUI_SE.bsa >nul & copy /y "%~dp0skyui.bsa" c4\Data\Other.bsa >nul
copy /y "%~dp0..\..\lang\ru.txt" c4\Data\SKSE\Plugins\ScriptLagRecorder\lang\ru.txt >nul
pushd c4 & ..\names.exe "SKI_ConfigManager=?" "lang=ru" "SKI_ConfigBase=?" "SKI_WidgetBase=?" || set F=1
popd
if %F%==0 (echo NAMES TEST PASSED) else (echo NAMES TEST FAILED)
exit /b %F%
