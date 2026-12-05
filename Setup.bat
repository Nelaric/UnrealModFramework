@rem Copyright (c) 2026 Nelaric Contributors
@echo off
setlocal DisableDelayedExpansion
call "%~dp0ModRuntime\Tools\Build.bat" --setup %*
exit /b %errorlevel%
