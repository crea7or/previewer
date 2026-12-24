@echo off
rem Turns the previewer off for the current user.
setlocal
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -ExecutionPolicy Bypass -File "%~dp0register.ps1" -Remove %*
set "result=%errorlevel%"
rem Started by a double-click: keep the window open so the result can be read.
echo "%cmdcmdline:"=%" | "%SystemRoot%\System32\find.exe" /i "%~nx0" >nul && pause
exit /b %result%
