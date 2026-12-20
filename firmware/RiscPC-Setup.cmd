@echo off
setlocal
pushd "%~dp0" || exit /b 1
"Setup\runtime\python.exe" "Setup\bootdisc.py"
set "result=%ERRORLEVEL%"
popd
pause
exit /b %result%
