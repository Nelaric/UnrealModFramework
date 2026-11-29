@rem Copyright (c) 2026 Nelaric Contributors
@echo off
setlocal DisableDelayedExpansion
set "UMF_HOST_TOOL="
if /i "%~1"=="guard" (
    set "UMF_HOST_TOOL=%~dp0build\ModBuildTool\ModBuildTool.exe"
    if defined UMF_MBT_EXECUTABLE set "UMF_HOST_TOOL=%UMF_MBT_EXECUTABLE%"
)
if /i "%~1"=="development" set "UMF_HOST_TOOL=%~dp0build\ModSDKTool\ModSDKTool.exe"
if not defined UMF_HOST_TOOL exit /b 1
if /i "%~1"=="guard" if defined UMF_MBT_ACTION_EXPORT if exist "%UMF_HOST_TOOL%" goto run
for %%T in (ModBuildTool ModHeaderTool ModSourceTool ModSDKTool) do (
    if not exist "%~dp0build\%%T\%%T.exe" goto setup
)
goto run

:setup
call "%~dp0Build.bat" --setup --jobs 4
if errorlevel 1 exit /b 1

:run
if /i "%~1"=="guard" (
    "%UMF_HOST_TOOL%" guard-ue-host --project "%~2"
) else (
    "%UMF_HOST_TOOL%" build-development --project "%~2" --engine "%~3"
)
exit /b %errorlevel%
