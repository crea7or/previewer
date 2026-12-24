@echo off
rem Builds the project; it's short
setlocal
set NAME=if this is text
if not exist "%~dp0dist" mkdir "%~dp0dist"
for %%i in (*.cpp) do call :build %%~nxi 1
if %ERRORLEVEL% neq 0 goto failed
exit /b 0
:: another comment
:failed
echo Failed: %NAME% ^& more > nul
