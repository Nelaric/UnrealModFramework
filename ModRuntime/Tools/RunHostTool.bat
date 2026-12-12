@rem Copyright (c) 2026 Nelaric Contributors
@echo off
setlocal DisableDelayedExpansion
set "installed=%~dp0build\ModTool\ModTool.exe"
set "tool=%installed%"
if "%~1 %~2"=="build capture-editor-inputs" goto witness
if "%~1 %~2"=="build record-editor-build" goto witness
if "%~1 %~2"=="build stage-host-sources" goto stage
if not "%~1 %~2"=="sdk build-author-sdk" exit /b 1
if not exist "%installed%" goto setup
goto run

:stage
if defined UMF_MOD_TOOL_EXECUTABLE set "tool=%UMF_MOD_TOOL_EXECUTABLE%"
if defined UMF_MBT_ACTION_EXPORT if exist "%tool%" goto run
if not exist "%installed%" goto setup
rem A tool-driven UBT build can already have the native tool open.
if "%UMF_NATIVE_TOOLS_READY%"=="1" goto run
call "%~dp0Build.bat" --target ModTool
if errorlevel 1 exit /b 1
goto run

:setup
call "%~dp0Build.bat" --setup
if errorlevel 1 exit /b 1

:run
"%tool%" %*
exit /b %errorlevel%

:witness
if defined UMF_SDK_CONTRACT_ROOT exit /b 0
if defined UMF_UBT_ANALYSIS exit /b 0
if defined UMF_MOD_TOOL_EXECUTABLE set "tool=%UMF_MOD_TOOL_EXECUTABLE%"
if not exist "%tool%" exit /b 0
goto run
