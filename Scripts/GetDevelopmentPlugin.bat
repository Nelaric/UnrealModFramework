@rem Copyright (c) 2026 Nelaric Contributors
@echo off
setlocal DisableDelayedExpansion

for %%D in ("%~dp0..") do set "root=%%~fD"
set "source=%root%\UnrealPlugins\ModFramework"
set "tools=%source%\Tools\build"
set "arch=%PROCESSOR_ARCHITECTURE%"
if defined PROCESSOR_ARCHITEW6432 set "arch=%PROCESSOR_ARCHITEW6432%"
if /i not "%arch%"=="AMD64" (
    echo Export requires Windows x64. 1>&2
    exit /b 1
)
set "vendor=%source%\Tools\ThirdParty"
set "package=Windows-x64"

if not exist "%source%\ModFramework.uplugin" (
    echo ModFramework.uplugin is missing from this checkout. 1>&2
    exit /b 1
)
if not exist "%tools%\ModTool\ModTool.exe" (
    echo Build ModTool with UnrealPlugins\ModFramework\Tools\Build.bat first. 1>&2
    exit /b 1
)
if not exist "%vendor%\libclang\bin\libclang.dll" goto missing_dependency
if not exist "%vendor%\libclang\lib\clang\21\include\stddef.h" goto missing_dependency
if not exist "%vendor%\CMake\%package%\bin\cmake.exe" goto missing_dependency

set "dist=%source%\Intermediate\Dist"
set "name=.ModFramework-%RANDOM%-%RANDOM%"
set "stage=%dist%\%name%"
set "plugin=%stage%\ModFramework"
set "extension=ModExtensions_Distribution"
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
robocopy "%root%\UnrealPlugins\%extension%" "%stage%\%extension%" /E /XD Binaries Intermediate Saved DerivedDataCache obj .vs .git .idea .vscode __pycache__ cmake-build-* /XF *.modsource-lock /R:0 /W:0 /NFL /NDL /NJH /NJS /NP
if errorlevel 8 exit /b 1
copy /y "%root%\LICENSE" "%stage%\%extension%\LICENSE" >nul || exit /b 1
copy /y "%root%\NOTICE.md" "%stage%\%extension%\NOTICE.md" >nul || exit /b 1

for %%P in (ModFramework %extension%) do (
    if not exist "%stage%\%%P\%%P.uplugin" (
        echo Missing %%P.uplugin in the staged plugin. 1>&2
        exit /b 1
    )
    if exist "%dist%\%%P" if not exist "%dist%\%%P\%%P.uplugin" (
        echo Cannot replace "%dist%\%%P" because it is missing %%P.uplugin. 1>&2
        exit /b 1
    )
)
call :publish ModFramework || exit /b 1
call :publish %extension% || exit /b 1
rmdir "%stage%"
exit /b 0

:publish
set "output=%dist%\%~1"
set "previous=%stage%\previous-%~1"
if exist "%output%" move "%output%" "%previous%" >nul || exit /b 1
move "%stage%\%~1" "%output%" >nul || (
    if exist "%previous%" if not exist "%output%" move "%previous%" "%output%" >nul
    exit /b 1
)
if exist "%previous%" rmdir /s /q "%previous%"
echo "%output%"
exit /b 0

:missing_dependency
echo Restore the bundled CMake and libclang files under "%vendor%". 1>&2
exit /b 1
