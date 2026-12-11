@echo off
rem Build XI on Anything for the New 3DS and put it on an SD card. Double-click
rem it for the window, or run it from a terminal with tools\setup_3ds.py's
rem options (--help). Needs Python 3.12 or newer.
setlocal
cd /d "%~dp0..\.."

set PY=
py -3.12 -c "" >nul 2>&1 && set PY=py -3.12
if not defined PY py -3 -c "import sys; sys.exit(sys.version_info < (3, 12))" >nul 2>&1 && set PY=py -3
if not defined PY python -c "import sys; sys.exit(sys.version_info < (3, 12))" >nul 2>&1 && set PY=python
if not defined PY (
    echo This setup needs Python 3.12 or newer, which is not installed.
    where winget >nul 2>&1 && (
        choice /m "Install Python 3.12 now (with winget, Windows' own installer)"
        if not errorlevel 2 (
            call winget install -e --id Python.Python.3.12 --accept-package-agreements --accept-source-agreements
            py -3.12 -c "" >nul 2>&1 && set PY=py -3.12
            if exist "%LOCALAPPDATA%\Programs\Python\Python312\python.exe" set PY="%LOCALAPPDATA%\Programs\Python\Python312\python.exe"
        )
    )
)
if not defined PY (
    echo Install Python 3.12 or newer from https://www.python.org/downloads/
    echo ^(tick "Add python.exe to PATH" in its installer^), then run this again.
    set STATUS=1
    goto end
)

rem A double-click opens the window through pythonw, so no console stays
rem behind it. With options, or without tkinter, it runs in this console.
rem "call" keeps for /f from stripping the quotes of a quoted PY.
if "%~1"=="" (
    %PY% -c "import tkinter" >nul 2>&1 && (
        for /f "delims=" %%w in ('call %PY% -c "import sys, os; print(os.path.join(os.path.dirname(sys.executable), 'pythonw.exe'))"') do (
            if exist "%%w" (
                start "" "%%w" tools\setup_3ds_gui.py
                exit /b 0
            )
        )
    )
)
%PY% tools\setup_3ds.py %*
set STATUS=%ERRORLEVEL%

:end
echo %CMDCMDLINE% | find /i "/c" >nul && (echo. & pause)
exit /b %STATUS%
