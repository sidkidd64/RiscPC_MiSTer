@echo off
setlocal
pushd "%~dp0" || exit /b 1
"Setup\runtime\python.exe" "Setup\bootdisc.py" --editor
set "result=%ERRORLEVEL%"
popd
pause
exit /b %result%
