@echo off
setlocal
pushd "%~dp0" || exit /b 1
"Setup\runtime\python.exe" -B "Setup\editors.py"
set "result=%ERRORLEVEL%"
popd
pause
exit /b %result%
