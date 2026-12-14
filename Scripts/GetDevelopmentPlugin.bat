@rem Copyright (c) 2026 Nelaric Contributors
@echo off
setlocal DisableDelayedExpansion

for %%D in ("%~dp0..") do set "root=%%~fD"
set "source=%root%\UnrealPlugins\ModRuntime"
set "tools=%source%\Tools\build"
set "arch=%PROCESSOR_ARCHITECTURE%"
if defined PROCESSOR_ARCHITEW6432 set "arch=%PROCESSOR_ARCHITEW6432%"
if /i not "%arch%"=="AMD64" (
    echo Export requires Windows x64. 1>&2
    exit /b 1
)
set "vendor=%source%\Tools\ThirdParty"
set "package=Windows-x64"

if not exist "%source%\ModRuntime.uplugin" (
    echo ModRuntime.uplugin is missing from this checkout. 1>&2
    exit /b 1
)
if not exist "%tools%\ModTool\ModTool.exe" (
    echo Build ModTool with UnrealPlugins\ModRuntime\Tools\Build.bat first. 1>&2
    exit /b 1
)
if not exist "%vendor%\libclang\bin\libclang.dll" goto missing_dependency
if not exist "%vendor%\libclang\lib\clang\21\include\stddef.h" goto missing_dependency
if not exist "%vendor%\CMake\%package%\bin\cmake.exe" goto missing_dependency

set "dist=%source%\Intermediate\Dist"
set "output=%dist%\ModRuntime"
set "name=.ModRuntime-%RANDOM%-%RANDOM%"
set "plugin=%dist%\%name%"
set "previous=%dist%\%name%-previous"
set "previous_moved="
set "output_tools=%plugin%\Tools\build"
mkdir "%plugin%" || exit /b 1

robocopy "%source%" "%plugin%" /E /XD "%tools%" "%source%\Tools\.tool" "%vendor%\CMake" "%vendor%\libclang" "%source%\ThirdParty\Wasmtime\.cache" Binaries Intermediate Saved DerivedDataCache obj .vs .git .idea .vscode __pycache__ cmake-build-* /XF *.ubtplugin.csproj.props *.modsource-lock /R:0 /W:0 /NFL /NDL /NJH /NJS /NP
if errorlevel 8 exit /b 1
copy /y "%root%\LICENSE" "%plugin%\LICENSE" >nul || exit /b 1
copy /y "%root%\NOTICE.md" "%plugin%\NOTICE.md" >nul || exit /b 1

mkdir "%output_tools%\ModTool" || exit /b 1
copy /y "%tools%\ModTool\ModTool.exe" "%output_tools%\ModTool\ModTool.exe" >nul || exit /b 1
robocopy "%tools%\ModTool\Licenses" "%output_tools%\ModTool\Licenses" /E /R:0 /W:0 /NFL /NDL /NJH /NJS /NP
if errorlevel 8 exit /b 1
rem Keep the host dependencies at their checkout-relative paths.
set "output_vendor=%plugin%\Tools\ThirdParty"
robocopy "%vendor%\CMake\%package%" "%output_vendor%\CMake\%package%" /E /R:0 /W:0 /NFL /NDL /NJH /NJS /NP
if errorlevel 8 exit /b 1
robocopy "%vendor%\libclang" "%output_vendor%\libclang" /E /XF *.so *.dylib /R:0 /W:0 /NFL /NDL /NJH /NJS /NP
if errorlevel 8 exit /b 1
rem Ship each adapter next to ModRuntime and keep supplier SDKs out of the core plugin.
for /d %%P in ("%root%\Providers\ModDistribution*") do (
    if exist "%%~fP\%%~nxP.uplugin" (
        if not exist "%dist%\Providers\%%~nxP" mkdir "%dist%\Providers\%%~nxP" || exit /b 1
        copy /y "%%~fP\%%~nxP.uplugin" "%dist%\Providers\%%~nxP\" >nul || exit /b 1
        robocopy "%%~fP\Source" "%dist%\Providers\%%~nxP\Source" /E /XF *.modsource-lock /R:0 /W:0 /NFL /NDL /NJH /NJS /NP
        if errorlevel 8 exit /b 1
    )
)
if exist "%output%" (
    if not exist "%output%\ModRuntime.uplugin" (
        echo Cannot replace "%output%" because it is missing ModRuntime.uplugin. 1>&2
        exit /b 1
    )
    ren "%output%" "%name%-previous" || exit /b 1
    set "previous_moved=1"
)
ren "%plugin%" ModRuntime || (
    if defined previous_moved if not exist "%output%" ren "%previous%" ModRuntime
    exit /b 1
)
if defined previous_moved rmdir /s /q "%previous%"
echo "%output%"
exit /b 0

:missing_dependency
echo Restore the bundled CMake and libclang files under "%vendor%". 1>&2
exit /b 1
