@echo off
rem Opens the installer window (scripts\installer_gui.py). It needs Python 3.10 or newer from python.org.
cd /d "%~dp0"
where pyw >nul 2>nul && (start "" pyw -3 scripts\installer_gui.py & exit /b)
where pythonw >nul 2>nul && (start "" pythonw scripts\installer_gui.py & exit /b)
echo Python is needed. Get it from https://www.python.org/downloads/ and open this file again.
pause
