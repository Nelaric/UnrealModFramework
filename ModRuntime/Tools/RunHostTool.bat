@rem Copyright (c) 2026 Nelaric Contributors
@echo off
setlocal DisableDelayedExpansion
set "unified=%~dp0build\ModTool\ModTool.exe"
set "tool=%unified%"
set "group="
if /i "%~1"=="guard" set "group=build"
if /i "%~1"=="guard" if defined UMF_MBT_EXECUTABLE set "tool=%UMF_MBT_EXECUTABLE%"
if /i "%~1"=="development" set "group=sdk"
if /i "%~1"=="build-author-sdk" set "group=sdk"
if /i "%~1"=="editor-sdk-task" set "group=build"
if /i "%~1"=="capture-editor-inputs" goto witness
if /i "%~1"=="record-editor-build" goto witness
if not defined group exit /b 1
if /i "%~1"=="guard" if defined UMF_MBT_ACTION_EXPORT if exist "%tool%" goto run
if not exist "%unified%" goto setup
if /i not "%~1"=="guard" goto run
rem A tool-driven UBT build can already have the native tool open.
if "%UMF_NATIVE_TOOLS_READY%"=="1" goto run
call "%~dp0Build.bat" --target ModRuntimeUHTTools
if errorlevel 1 exit /b 1
goto run

:setup
call "%~dp0Build.bat" --setup
if errorlevel 1 exit /b 1

:run
for %%T in ("%tool%") do if /i not "%%~nxT"=="ModTool.exe" set "group="
if /i "%~1"=="guard" (
    "%tool%" %group% stage-ue-host-sources --project "%~2" --target "%~3" --platform "%~4" --configuration "%~5"
) else if /i "%~1"=="editor-sdk-task" (
    "%tool%" %group% editor-sdk-task --task "%~2"
) else if /i "%~1"=="build-author-sdk" (
    "%tool%" %group% build-author-sdk --project "%~2" --engine "%~3"
) else (
    "%tool%" %group% build-development --project "%~2" --engine "%~3"
)
exit /b %errorlevel%


:witness
if defined UMF_SDK_CONTRACT_ROOT exit /b 0
if defined UMF_UBT_ANALYSIS exit /b 0
if not exist "%tool%" set "tool=%~dp0build\ModBuildTool\ModBuildTool.exe"
if defined UMF_MBT_EXECUTABLE set "tool=%UMF_MBT_EXECUTABLE%"
if not exist "%tool%" exit /b 0
for %%T in ("%tool%") do if /i "%%~nxT"=="ModTool.exe" set "group=build"
"%tool%" %group% %~1 --project "%~2" --engine "%~3" --target "%~4" --platform "%~5" --configuration "%~6"
exit /b %errorlevel%
