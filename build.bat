@echo off
setlocal
cd /d "%~dp0"
echo ====================================================
echo Starting Tiny PDF Toolkit Build...
echo ====================================================
python build.py
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Build failed!
    pause
    exit /b %ERRORLEVEL%
)
echo ====================================================
echo Build Finished Successfully!
echo ====================================================
pause
