@rem Copyright (c) 2026 Nelaric Contributors
@echo off
setlocal DisableDelayedExpansion
set "UMF_HOST_TOOL="
if /i "%~1"=="guard" (
    set "UMF_HOST_TOOL=%~dp0build\ModBuildTool\ModBuildTool.exe"
    if defined UMF_MBT_EXECUTABLE set "UMF_HOST_TOOL=%UMF_MBT_EXECUTABLE%"
)
if /i "%~1"=="development" set "UMF_HOST_TOOL=%~dp0build\ModSDKTool\ModSDKTool.exe"
if /i "%~1"=="build-author-sdk" set "UMF_HOST_TOOL=%~dp0build\ModSDKTool\ModSDKTool.exe"
if /i "%~1"=="editor-sdk-task" set "UMF_HOST_TOOL=%~dp0build\ModBuildTool\ModBuildTool.exe"
if /i "%~1"=="capture-editor-inputs" goto witness
if /i "%~1"=="record-editor-build" goto witness
if not defined UMF_HOST_TOOL exit /b 1
if /i "%~1"=="guard" if defined UMF_MBT_ACTION_EXPORT if exist "%UMF_HOST_TOOL%" goto run
for %%T in (ModBuildTool ModHeaderTool ModSourceTool ModSDKTool) do (
    if not exist "%~dp0build\%%T\%%T.exe" goto setup
)
if /i not "%~1"=="guard" goto run
rem A tool-driven UBT build can already have ModBuildTool.exe open.
if "%UMF_NATIVE_TOOLS_READY%"=="1" goto run
call "%~dp0Build.bat" --jobs 4
if errorlevel 1 exit /b 1
goto run

:setup
call "%~dp0Build.bat" --setup --jobs 4
if errorlevel 1 exit /b 1

:run
if /i "%~1"=="guard" (
    "%UMF_HOST_TOOL%" stage-ue-host-sources --project "%~2" --target "%~3" --platform "%~4" --configuration "%~5"
) else if /i "%~1"=="editor-sdk-task" (
    "%UMF_HOST_TOOL%" editor-sdk-task --task "%~2"
) else if /i "%~1"=="build-author-sdk" (
    "%UMF_HOST_TOOL%" build-author-sdk --project "%~2" --engine "%~3"
) else (
    "%UMF_HOST_TOOL%" build-development --project "%~2" --engine "%~3"
)
exit /b %errorlevel%


:witness
if defined UMF_SDK_CONTRACT_ROOT exit /b 0
if defined UMF_UBT_ANALYSIS exit /b 0
set "UMF_HOST_TOOL=%~dp0build\ModBuildTool\ModBuildTool.exe"
if defined UMF_MBT_EXECUTABLE set "UMF_HOST_TOOL=%UMF_MBT_EXECUTABLE%"
if not exist "%UMF_HOST_TOOL%" exit /b 0
"%UMF_HOST_TOOL%" %~1 --project "%~2" --engine "%~3" --target "%~4" --platform "%~5" --configuration "%~6"
exit /b %errorlevel%
