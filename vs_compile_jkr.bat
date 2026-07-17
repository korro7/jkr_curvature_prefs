@echo off
setlocal EnableExtensions

if not defined EDEM_SDK_DIR (
    echo ERROR: EDEM_SDK_DIR is not set. Set it to the EDEM installation root that contains the src directory.
    exit /b 2
)

set "PROJECT_DIR=%~dp0"
set "SDK_SOURCE_DIR=%EDEM_SDK_DIR%\src"

if not exist "%SDK_SOURCE_DIR%\Api\ContactModels" (
    echo ERROR: EDEM_SDK_DIR does not contain src\Api\ContactModels: "%EDEM_SDK_DIR%"
    exit /b 3
)

if not defined JKR_OUTPUT_DIR set "JKR_OUTPUT_DIR=%PROJECT_DIR%x64\Release"
for %%I in ("%JKR_OUTPUT_DIR%") do set "OUTPUT_DIR=%%~fI"
if not defined JKR_DLL_NAME set "JKR_DLL_NAME=jkr_src_2010_10.dll"
for %%I in ("%JKR_DLL_NAME%") do set "JKR_DLL_BASENAME=%%~nxI"
for %%I in ("%JKR_DLL_NAME%") do set "JKR_IMPORT_LIB=%%~nI.lib"

if /I not "%JKR_DLL_NAME%"=="%JKR_DLL_BASENAME%" (
    echo ERROR: JKR_DLL_NAME must be a file name, not a path: "%JKR_DLL_NAME%"
    exit /b 4
)

if not exist "%OUTPUT_DIR%" mkdir "%OUTPUT_DIR%"
if errorlevel 1 (
    echo ERROR: Could not create output directory: "%OUTPUT_DIR%"
    exit /b 5
)

where cl >nul 2>nul
if errorlevel 1 (
    echo ERROR: cl.exe is not available. Run this script from a Visual Studio C++ developer command prompt.
    exit /b 6
)

where link >nul 2>nul
if errorlevel 1 (
    echo ERROR: link.exe is not available. Run this script from a Visual Studio C++ developer command prompt.
    exit /b 7
)

set "COMPILER_PATH="
for /f "delims=" %%I in ('where cl 2^>nul') do if not defined COMPILER_PATH set "COMPILER_PATH=%%I"
echo Using compiler: "%COMPILER_PATH%"

pushd "%OUTPUT_DIR%" >nul
if errorlevel 1 exit /b 8

set "COMPILE_FLAGS=/nologo /c /EHsc /O2 /DWIN32 /D_CRT_SECURE_NO_WARNINGS /I"%SDK_SOURCE_DIR%\Api\ContactModels" /I"%SDK_SOURCE_DIR%\Api\Core" /I"%SDK_SOURCE_DIR%\Misc" /I"%SDK_SOURCE_DIR%\Api\Help""

call :compile CJKR
set "BUILD_EXIT=%ERRORLEVEL%"
if not "%BUILD_EXIT%"=="0" goto :build_failed
call :compile JKR
set "BUILD_EXIT=%ERRORLEVEL%"
if not "%BUILD_EXIT%"=="0" goto :build_failed
call :compile CCohesionList
set "BUILD_EXIT=%ERRORLEVEL%"
if not "%BUILD_EXIT%"=="0" goto :build_failed
call :compile CGeometryCurvatureList
set "BUILD_EXIT=%ERRORLEVEL%"
if not "%BUILD_EXIT%"=="0" goto :build_failed
call :compile JkrCurvature
set "BUILD_EXIT=%ERRORLEVEL%"
if not "%BUILD_EXIT%"=="0" goto :build_failed

call link /nologo /DLL ^
    "%OUTPUT_DIR%\CJKR.obj" ^
    "%OUTPUT_DIR%\JKR.obj" ^
    "%OUTPUT_DIR%\CCohesionList.obj" ^
    "%OUTPUT_DIR%\CGeometryCurvatureList.obj" ^
    "%OUTPUT_DIR%\JkrCurvature.obj" ^
    /OUT:"%OUTPUT_DIR%\%JKR_DLL_NAME%" ^
    /IMPLIB:"%OUTPUT_DIR%\%JKR_IMPORT_LIB%"

set "BUILD_EXIT=%ERRORLEVEL%"
if not "%BUILD_EXIT%"=="0" goto :build_failed

popd >nul

if not exist "%OUTPUT_DIR%\%JKR_DLL_NAME%" (
    echo ERROR: Linker returned success but %JKR_DLL_NAME% was not created.
    exit /b 9
)

echo Built "%OUTPUT_DIR%\%JKR_DLL_NAME%"
exit /b 0

:compile
call cl %COMPILE_FLAGS% /Fo"%OUTPUT_DIR%\%~1.obj" "%PROJECT_DIR%%~1.cpp"
exit /b %ERRORLEVEL%

:build_failed
popd >nul
echo ERROR: JKR DLL build failed with exit code %BUILD_EXIT%.
exit /b %BUILD_EXIT%
