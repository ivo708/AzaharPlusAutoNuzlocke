@echo off
setlocal
cd /d "%~dp0"
set "CMAKE=C:\Program Files\CMake\bin\cmake.exe"

if not exist "%CMAKE%" (
    echo No se encuentra CMake en "%CMAKE%".
    pause
    exit /b 1
)

tasklist /fi "imagename eq devenv.exe" | find /i "devenv.exe" >nul
if not errorlevel 1 (
    echo Cierra Visual Studio antes de regenerar la solucion.
    pause
    exit /b 1
)

if exist "build\CMakeCache.txt" del /q "build\CMakeCache.txt"
if exist "build\CMakeFiles" rmdir /s /q "build\CMakeFiles"

"%CMAKE%" -S . -B build -G "Visual Studio 17 2022"
if errorlevel 1 (
    echo.
    echo Error al regenerar la solucion.
    pause
    exit /b 1
)

echo.
echo Solucion regenerada: %~dp0build\citra.sln
pause
exit /b 0